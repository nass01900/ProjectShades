#include "engine/inline_hook.h"
#include "engine/sig_scan.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>

#include <cstring>

namespace shades::engine::inline_hook {
namespace {

constexpr size_t kJmpLen    = 14;      // FF 25 00 00 00 00 <absolute 64-bit address>
constexpr int    kMaxThreads = 4096;

// Static storage: nothing here may touch the heap while other threads are suspended (one of them could
// hold the heap lock).
DWORD  g_ids[kMaxThreads];
HANDLE g_frozen[kMaxThreads];
int    g_frozenCount = 0;

void writeJmp(uint8_t* at, uintptr_t dest) {
    at[0] = 0xFF; at[1] = 0x25; at[2] = 0; at[3] = 0; at[4] = 0; at[5] = 0;
    std::memcpy(at + 6, &dest, sizeof(dest));
}

void thaw() {
    for (int i = 0; i < g_frozenCount; ++i) {
        ResumeThread(g_frozen[i]);
        CloseHandle(g_frozen[i]);
    }
    g_frozenCount = 0;
}

// Suspends every other thread of this process. Thread ids are listed first, then suspended.
bool freezeOthers() {
    g_frozenCount = 0;
    const DWORD pid = GetCurrentProcessId();
    const DWORD self = GetCurrentThreadId();
    int idCount = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 te{};
    te.dwSize = sizeof(te);
    bool overflow = false;
    if (Thread32First(snap, &te)) {
        do {
            if (te.dwSize >= FIELD_OFFSET(THREADENTRY32, th32OwnerProcessID) + sizeof(te.th32OwnerProcessID) &&
                te.th32OwnerProcessID == pid && te.th32ThreadID != self) {
                if (idCount >= kMaxThreads) { overflow = true; break; }
                g_ids[idCount++] = te.th32ThreadID;
            }
            te.dwSize = sizeof(te);
        } while (Thread32Next(snap, &te));
    }
    CloseHandle(snap);
    if (overflow) return false;

    for (int i = 0; i < idCount; ++i) {
        HANDLE t = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, g_ids[i]);
        if (!t) continue;   // thread already gone
        if (SuspendThread(t) == static_cast<DWORD>(-1)) { CloseHandle(t); continue; }
        g_frozen[g_frozenCount++] = t;
    }
    // SuspendThread is asynchronous; reading the context waits until each thread has really stopped.
    for (int i = 0; i < g_frozenCount; ++i) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        GetThreadContext(g_frozen[i], &c);
    }
    return true;
}

// Any suspended thread whose next instruction is in [from, from + len) continues at the same offset from `to`.
void moveThreads(uintptr_t from, size_t len, uintptr_t to) {
    for (int i = 0; i < g_frozenCount; ++i) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(g_frozen[i], &c)) continue;
        if (c.Rip >= from && c.Rip < from + len) {
            c.Rip = to + (c.Rip - from);
            SetThreadContext(g_frozen[i], &c);
        }
    }
}

// Removal: a suspended thread inside the trampoline continues at the matching place in the game code. For a
// plain hook the copy is the prologue plus a jump back, so the offset is the same. For a Jcc-tail hook the copy is
// [prologue without the Jcc][near Jcc][jump back][jump to the Jcc target] (see installJccTail).
void moveThreadsBack(const Hook& h) {
    const uintptr_t t = reinterpret_cast<uintptr_t>(h.tramp);
    for (int i = 0; i < g_frozenCount; ++i) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        if (!GetThreadContext(g_frozen[i], &c)) continue;
        uintptr_t to = 0;
        if (!h.jccDest) {
            if (c.Rip >= t && c.Rip < t + h.len + kJmpLen) to = h.target + (c.Rip - t);
        } else {
            const size_t nearJcc = h.len - (h.jccLen ? h.jccLen : 2);   // offset of the Jcc in both copies
            const size_t back = nearJcc + 6;                             // the copy's jump back to target + len
            if (c.Rip >= t && c.Rip <= t + nearJcc) to = h.target + (c.Rip - t);   // the copy's Jcc maps to the original one
            else if (c.Rip >= t + back && c.Rip < t + back + kJmpLen) to = h.target + h.len;
            else if (c.Rip >= t + back + kJmpLen && c.Rip < t + back + 2 * kJmpLen) to = h.jccDest;
        }
        if (to) {
            c.Rip = to;
            SetThreadContext(g_frozen[i], &c);
        }
    }
}

bool writeCode(uintptr_t at, const void* src, size_t n) {
    DWORD old = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(at), n, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(reinterpret_cast<void*>(at), src, n);
    DWORD unused = 0;
    VirtualProtect(reinterpret_cast<void*>(at), n, old, &unused);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(at), n);
    return true;
}

void buildPatch(uint8_t* patch, uintptr_t detour, size_t len) {
    writeJmp(patch, detour);
    for (size_t i = kJmpLen; i < len; ++i) patch[i] = 0x90;   // never executed; threads inside are moved
}

} // namespace

namespace {

bool installImpl(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
                 void* detour, void* volatile* origOut, const char** err, int jccTail) {   // 0 none, 2 short Jcc, 6 near Jcc
    auto fail = [&](const char* e) { if (err) *err = e; return false; };
    if (h.installed) return true;
    if (!target || !expect || !detour || !origOut || len < kJmpLen || len > sizeof(h.original))
        return fail("bad hook arguments");
    if (jccTail == 2 && (expect[len - 2] < 0x70 || expect[len - 2] > 0x7F))
        return fail("the prologue does not end with a short conditional jump");
    if (jccTail == 6 && (len > 30 || expect[len - 6] != 0x0F || expect[len - 5] < 0x80 || expect[len - 5] > 0x8F))
        return fail("the prologue does not end with a near conditional jump");

    uint8_t cur[sizeof(h.original)]{};
    if (!safeReadBytes(target, cur, len)) return fail("the game function is not readable");
    if (std::memcmp(cur, expect, len) != 0)
        return fail("the game code is not what this hook expects (other game build, or another mod hooked it)");

    if (!h.tramp) {
        h.tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!h.tramp) return fail("no memory for the trampoline");
    }
    uintptr_t jccDest = 0;
    if (!jccTail) {
        std::memcpy(h.tramp, cur, len);
        writeJmp(h.tramp + len, target + len);
        FlushInstructionCache(GetCurrentProcess(), h.tramp, len + kJmpLen);
    } else {
        // [len-2 copied bytes][0F 8x rel32 -> +14][jmp target+len][jmp jccDest]  (len + 32 <= 64 bytes)
        // near form: [len-6 copied bytes][0F 8x rel32 -> +14][jmp target+len][jmp jccDest]  (len + 28 <= 64 bytes)
        const size_t n = len - static_cast<size_t>(jccTail);
        if (jccTail == 2) {
            jccDest = target + len + static_cast<uintptr_t>(static_cast<intptr_t>(static_cast<int8_t>(cur[len - 1])));
        } else {
            int32_t rel32 = 0;
            std::memcpy(&rel32, cur + len - 4, sizeof(rel32));
            jccDest = target + len + static_cast<uintptr_t>(static_cast<intptr_t>(rel32));
        }
        std::memcpy(h.tramp, cur, n);
        h.tramp[n]     = 0x0F;
        h.tramp[n + 1] = jccTail == 2 ? static_cast<uint8_t>(0x80 + (cur[n] - 0x70)) : cur[n + 1];
        const int32_t rel = static_cast<int32_t>(kJmpLen);   // skip the jump back
        std::memcpy(h.tramp + n + 2, &rel, sizeof(rel));
        writeJmp(h.tramp + n + 6, target + len);
        writeJmp(h.tramp + n + 6 + kJmpLen, jccDest);
        FlushInstructionCache(GetCurrentProcess(), h.tramp, n + 6 + 2 * kJmpLen);
    }
    *origOut = h.tramp;
    MemoryBarrier();

    uint8_t patch[sizeof(h.original)]{};
    buildPatch(patch, reinterpret_cast<uintptr_t>(detour), len);

    if (!freezeOthers()) { thaw(); return fail("could not pause the game's threads"); }
    // Check again with every other thread stopped: nothing may have changed the bytes in between.
    bool ok = std::memcmp(reinterpret_cast<const void*>(target), expect, len) == 0 && writeCode(target, patch, len);
    if (ok) moveThreads(target, len, reinterpret_cast<uintptr_t>(h.tramp));
    thaw();
    if (!ok) return fail("could not write the jump into the game code");

    std::memcpy(h.original, cur, len);
    h.name = name ? name : "";
    h.target = target;
    h.detour = reinterpret_cast<uintptr_t>(detour);
    h.len = len;
    h.jccDest = jccDest;
    h.jccLen = static_cast<size_t>(jccTail);
    h.installed = true;
    return true;
}

} // namespace

bool install(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
             void* detour, void* volatile* origOut, const char** err) {
    return installImpl(h, name, target, expect, len, detour, origOut, err, 0);
}

bool installJccTail(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
                    void* detour, void* volatile* origOut, const char** err) {
    return installImpl(h, name, target, expect, len, detour, origOut, err, 2);
}

bool installJccNearTail(Hook& h, const char* name, uintptr_t target, const uint8_t* expect, size_t len,
                        void* detour, void* volatile* origOut, const char** err) {
    return installImpl(h, name, target, expect, len, detour, origOut, err, 6);
}

bool remove(Hook& h) {
    if (!h.installed) return true;
    uint8_t patch[sizeof(h.original)]{};
    buildPatch(patch, h.detour, h.len);
    if (!freezeOthers()) { thaw(); return false; }
    const bool ours = std::memcmp(reinterpret_cast<const void*>(h.target), patch, kJmpLen) == 0;
    const bool ok = ours && writeCode(h.target, h.original, h.len);
    // Threads in the copied prologue go back to the same instruction in the game; one at the copy's
    // jump-back goes to target + len, which is the same thing.
    if (ok) moveThreadsBack(h);
    thaw();
    if (ok) h.installed = false;
    return ok;
}

bool applyPatches(const CodePatch* patches, size_t count, const uintptr_t (*avoid)[2], size_t avoidCount,
                  bool* busy, const char** err) {
    auto fail = [&](const char* e) { if (err) *err = e; return false; };
    if (busy) *busy = false;
    if (!patches || count == 0 || (avoidCount && !avoid)) return fail("bad code patch arguments");
    for (size_t i = 0; i < count; ++i) {
        const CodePatch& p = patches[i];
        if (!p.at || p.len == 0 || p.len > sizeof(p.from)) return fail("bad code patch");
        uint8_t cur[sizeof(p.from)]{};
        if (!safeReadBytes(p.at, cur, p.len)) return fail("the game code is not readable");
        if (std::memcmp(cur, p.from, p.len) != 0) return fail("the game code is not what this patch expects");
    }

    if (!freezeOthers()) { thaw(); return fail("could not pause the game's threads"); }
    // A thread stopped inside an avoid range (or one whose position cannot be read) would run old and new bytes.
    for (int t = 0; t < g_frozenCount && avoidCount; ++t) {
        CONTEXT c{};
        c.ContextFlags = CONTEXT_CONTROL;
        bool inside = !GetThreadContext(g_frozen[t], &c);
        for (size_t k = 0; k < avoidCount && !inside; ++k) inside = c.Rip >= avoid[k][0] && c.Rip < avoid[k][1];
        if (inside) {
            thaw();
            if (busy) *busy = true;
            return fail("a game thread is inside the code to patch");
        }
    }
    // Check again with every other thread stopped: nothing may have changed the bytes in between.
    bool same = true;
    for (size_t i = 0; i < count && same; ++i)
        same = std::memcmp(reinterpret_cast<const void*>(patches[i].at), patches[i].from, patches[i].len) == 0;
    if (!same) { thaw(); return fail("the game code changed"); }
    size_t done = 0;
    while (done < count && writeCode(patches[done].at, patches[done].to, patches[done].len)) ++done;
    if (done < count) {   // put back what was written, so the code is never half patched
        for (size_t i = 0; i < done; ++i) writeCode(patches[i].at, patches[i].from, patches[i].len);
        thaw();
        return fail("could not write the game code");
    }
    thaw();
    return true;
}

void pinModule() {
    static bool pinned = false;
    if (pinned) return;
    HMODULE m = nullptr;
    pinned = GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                reinterpret_cast<LPCWSTR>(&pinModule), &m) != 0;
}

} // namespace shades::engine::inline_hook
