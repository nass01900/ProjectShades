// Hardware write watch - see hw_watch.h.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include "engine/hw_watch.h"

#include <atomic>

namespace shades::engine::hw_watch {
namespace {

constexpr int kMaxHits = 32;
Hit                g_hits[kMaxHits];
std::atomic<int>   g_nHits{0};
volatile LONG      g_lock = 0;
uintptr_t          g_addrs[4] = {};
int                g_count = 0;
uintptr_t          g_textLo = 0, g_textHi = 0;
volatile bool      g_armed = false;
PVOID              g_veh = nullptr;

LONG CALLBACK onException(EXCEPTION_POINTERS* e) {
    if (!e || !e->ExceptionRecord || e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    const DWORD64 dr6 = c->Dr6;
    if (g_count <= 0) return EXCEPTION_CONTINUE_SEARCH;   // never armed: not ours
    int slot = -1;
    for (int i = 0; i < g_count; ++i)
        if (dr6 & (1ull << i)) { slot = i; break; }
    // Dr6 not filled in: while armed, a single-step can only be our watch (nothing else in the game uses them)
    if (slot < 0 && g_armed && (dr6 & 0xF) == 0 && (c->EFlags & 0x100) == 0) slot = 0;
    if (slot < 0) return EXCEPTION_CONTINUE_SEARCH;       // not one of ours
    c->Dr6 = 0;
    if (!g_armed) return EXCEPTION_CONTINUE_EXECUTION;    // a late hit after disarm
    // record (spin lock, no allocation)
    while (InterlockedCompareExchange(&g_lock, 1, 0) != 0) YieldProcessor();
    const uintptr_t rip = (uintptr_t)c->Rip;
    int n = g_nHits.load(std::memory_order_relaxed), found = -1;
    for (int i = 0; i < n; ++i) if (g_hits[i].rip == rip && g_hits[i].slot == slot) { found = i; break; }
    if (found >= 0) ++g_hits[found].count;
    else if (n < kMaxHits) {
        Hit& h = g_hits[n];
        h = Hit{};
        h.rip = rip; h.tid = GetCurrentThreadId(); h.slot = slot; h.count = 1;
        // never read past this thread's own stack (a shallow thread has fewer than 96 slots above Rsp)
        const uintptr_t* sp = reinterpret_cast<const uintptr_t*>(c->Rsp);
        const uintptr_t* top = reinterpret_cast<const uintptr_t*>(reinterpret_cast<const NT_TIB*>(NtCurrentTeb())->StackBase);
        for (int i = 0; i < 96 && sp + i < top && h.nstack < 6; ++i) {
            const uintptr_t v = sp[i];
            if (v >= g_textLo && v < g_textHi) h.stack[h.nstack++] = v;
        }
        g_nHits.store(n + 1, std::memory_order_release);
    }
    InterlockedExchange(&g_lock, 0);
    return EXCEPTION_CONTINUE_EXECUTION;
}

// Sets (or clears) our debug registers on every thread of the process except this one. Nothing is allocated
// while a thread is suspended (it may hold the heap lock).
int applyAll(bool on) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    const DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    int done = 0;
    DWORD64 mask = 0, bits = 0;
    for (int i = 0; i < g_count; ++i) {
        mask |= (3ull << (i * 2)) | (0xFull << (16 + i * 4));
        bits |= (1ull << (i * 2)) | (1ull << (16 + i * 4)) | (2ull << (18 + i * 4));   // local enable, write, 8 bytes
    }
    if (Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!th) continue;
            if (SuspendThread(th) != (DWORD)-1) {
                CONTEXT c{};
                c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
                if (GetThreadContext(th, &c)) {
                    if (on) {
                        for (int i = 0; i < g_count; ++i) (&c.Dr0)[i] = g_addrs[i];
                        c.Dr7 = (c.Dr7 & ~mask) | bits;
                    } else {
                        for (int i = 0; i < g_count; ++i) if ((&c.Dr0)[i] == g_addrs[i]) (&c.Dr0)[i] = 0;
                        c.Dr7 &= ~mask;
                    }
                    if (SetThreadContext(th, &c)) ++done;
                }
                ResumeThread(th);
            }
            CloseHandle(th);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    return done;
}

} // namespace

int arm(const uintptr_t* addrs, int count, uintptr_t textLo, uintptr_t textHi) {
    if (g_armed || !addrs || count <= 0) return 0;
    if (count > 4) count = 4;
    for (int i = 0; i < count; ++i) if (!addrs[i] || (addrs[i] & 7)) return 0;
    if (!g_veh) g_veh = AddVectoredExceptionHandler(1, onException);
    if (!g_veh) return 0;
    g_count = count;
    for (int i = 0; i < 4; ++i) g_addrs[i] = i < count ? addrs[i] : 0;
    g_textLo = textLo; g_textHi = textHi;
    g_nHits.store(0);
    g_armed = true;
    const int n = applyAll(true);
    if (n == 0) g_armed = false;
    return n;
}

void disarm() {
    if (!g_armed) return;
    g_armed = false;
    applyAll(false);
}

bool armed() { return g_armed; }

int hits(Hit* out, int max) {
    while (InterlockedCompareExchange(&g_lock, 1, 0) != 0) YieldProcessor();
    const int n = g_nHits.load();
    int k = 0;
    for (; k < n && k < max; ++k) out[k] = g_hits[k];
    InterlockedExchange(&g_lock, 0);
    return k;
}

void shutdown() {
    disarm();
    if (g_veh) { RemoveVectoredExceptionHandler(g_veh); g_veh = nullptr; }
}

} // namespace shades::engine::hw_watch
