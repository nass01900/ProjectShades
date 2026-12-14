#include "features/native_capture_fx.h"
#include "data/capture_natives.h"
#include "engine/inline_hook.h"
#include "engine/scene_log.h"
#include "engine/sig_scan.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_set>
#include <utility>

namespace shades::features::native_capture {
namespace {

namespace E = shades::engine;
namespace SL = shades::engine::scene_log;

constexpr int      kSlots    = 704;
constexpr int      kMaxCells = 16;
constexpr int      kBlob     = 64;      // bytes copied from a struct argument
constexpr uint32_t kRing     = 8192;
constexpr size_t   kMaxSeen  = 20000;   // different calls written to the log per recording
static_assert(shades::data::kCapNativeCount <= kSlots, "more capture natives than hook slots");

using ThunkFn = uint64_t (*)(void*);

// The native call context the game hands to every handler: { u64* args, u64* result, i32 argCount }.
struct NativeCtx { uint64_t* args; uint64_t* result; int32_t argc; };

struct Slot {
    E::inline_hook::Hook hook;
    void* volatile       orig = nullptr;   // trampoline, set before the jump goes live
    bool                 tried = false;
};

struct Ev {
    std::atomic<uint32_t> ready{ 0 };      // 0 while being written, else sequence + 1
    uint16_t idx = 0;
    uint8_t  cells = 0;
    uint8_t  blobAt = 0xFF;                // which cell the blob was read from
    uint64_t a[kMaxCells]{};
    uint64_t res = 0;
    uint8_t  blob[kBlob]{};
};

Slot                  g_slots[kSlots];
std::atomic<bool>     g_on{ false };       // detours record
volatile LONG         g_inflight = 0;
Ev                    g_ring[kRing];
std::atomic<uint32_t> g_head{ 0 };

// Script thread only.
bool     g_want = false;
int      g_installCursor = 0;
int      g_hooked = 0;
uint32_t g_tail = 0;
uint64_t g_calls = 0, g_dropped = 0;
uint32_t g_perNative[kSlots]{};
uint16_t g_linesPer[kSlots]{};        // log lines written per native (capped, so one busy call cannot use up the log)
constexpr uint16_t kLinesPerNative = 400;
std::unordered_set<uint64_t> g_seen;

// ---------------------------------------------------------------- game threads

__declspec(noinline) bool grab(void* ctxRaw, int n, Ev& e) {
    __try {
        const NativeCtx* ctx = static_cast<const NativeCtx*>(ctxRaw);
        if (!ctx || ctx->argc < 0 || !ctx->args) return false;   // a negative count is the "which native are you" query
        const char* sig = shades::data::kCapNatives[n].sig;
        int cells = 0;
        while (sig[cells] && cells < kMaxCells && cells < ctx->argc) { e.a[cells] = ctx->args[cells]; ++cells; }
        e.cells = static_cast<uint8_t>(cells);
        e.idx = static_cast<uint16_t>(n);
        for (int i = 0; i < cells; ++i) {
            if (sig[i] != 'p') continue;
            const uint8_t* p = reinterpret_cast<const uint8_t*>(e.a[i]);
            if (reinterpret_cast<uintptr_t>(p) < 0x10000ull) break;
            std::memcpy(e.blob, p, kBlob);
            e.blobAt = static_cast<uint8_t>(i);
            break;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

__declspec(noinline) void push(void* ctxRaw, Ev& e) {
    __try {
        const NativeCtx* ctx = static_cast<const NativeCtx*>(ctxRaw);
        if (ctx->result) e.res = *ctx->result;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        e.res = 0;
    }
    const uint32_t seq = g_head.fetch_add(1, std::memory_order_acq_rel);
    Ev& d = g_ring[seq % kRing];
    d.ready.store(0, std::memory_order_release);
    d.idx = e.idx; d.cells = e.cells; d.blobAt = e.blobAt; d.res = e.res;
    std::memcpy(d.a, e.a, sizeof(d.a));
    std::memcpy(d.blob, e.blob, sizeof(d.blob));
    d.ready.store(seq + 1, std::memory_order_release);
}

template <int N>
uint64_t detour(void* ctx) {
    _InterlockedIncrement(&g_inflight);
    const ThunkFn orig = reinterpret_cast<ThunkFn>(g_slots[N].orig);
    uint64_t r;
    if (g_on.load(std::memory_order_acquire)) {
        Ev e;
        const bool got = grab(ctx, N, e);
        r = orig(ctx);
        if (got) push(ctx, e);
    } else {
        r = orig(ctx);
    }
    _InterlockedDecrement(&g_inflight);
    return r;
}

template <size_t... I>
std::array<void*, sizeof...(I)> makeDetours(std::index_sequence<I...>) {
    return { reinterpret_cast<void*>(&detour<static_cast<int>(I)>)... };
}
const std::array<void*, kSlots> kDetours = makeDetours(std::make_index_sequence<kSlots>{});

// ---------------------------------------------------------------- script thread

// How many bytes of a handler's start can be moved: pushes, `sub rsp, n`, `cmp dword [rcx+10h], 0`, `mov rsi, rcx`,
// then the `js` to the hash block. Returns the hook length and which tail it ends with (0 none, 2 short, 6 near).
bool hookShape(const uint8_t* b, size_t have, size_t& len, int& tail) {
    size_t n = 0;
    for (;;) {
        if (n + 8 > have) return false;
        if (b[n] >= 0x50 && b[n] <= 0x57) { n += 1; continue; }
        if (b[n] == 0x41 && b[n + 1] >= 0x50 && b[n + 1] <= 0x57) { n += 2; continue; }
        if (b[n] == 0x48 && b[n + 1] == 0x83 && b[n + 2] == 0xEC) { n += 4; continue; }
        if (b[n] == 0x48 && b[n + 1] == 0x81 && b[n + 2] == 0xEC) { n += 7; continue; }
        if (b[n] == 0x83 && b[n + 1] == 0x79 && b[n + 2] == 0x10 && b[n + 3] == 0x00) { n += 4; continue; }
        if (b[n] == 0x48 && b[n + 1] == 0x89 && b[n + 2] == 0xCE) { n += 3; continue; }
        break;
    }
    if (n >= 14 && n <= 24) { len = n; tail = 0; return true; }
    if (b[n] >= 0x70 && b[n] <= 0x7F && n + 2 >= 14) { len = n + 2; tail = 2; return true; }
    if (b[n] == 0x0F && b[n + 1] >= 0x80 && b[n + 1] <= 0x8F && n + 6 >= 14 && n <= 24) { len = n + 6; tail = 6; return true; }
    return false;
}

bool carriesHash(uintptr_t at, uint64_t native) {
    static uint8_t buf[0x700];
    size_t got = sizeof(buf);
    while (got >= 0x100 && !E::safeReadBytes(at, buf, got)) got /= 2;
    if (got < 0x100) return false;
    uint8_t needle[10] = { 0x48, 0xB9 };
    std::memcpy(needle + 2, &native, sizeof(native));
    for (size_t i = 0; i + sizeof(needle) <= got; ++i)
        if (buf[i] == 0x48 && std::memcmp(buf + i, needle, sizeof(needle)) == 0) return true;
    return false;
}

void installOne(int i) {
    const auto& cn = shades::data::kCapNatives[i];
    Slot& sl = g_slots[i];
    sl.tried = true;
    if (sl.hook.installed) return;
    const uintptr_t base = E::mainModule().base;
    if (!base) return;
    const uintptr_t target = base + cn.rva;
    uint8_t pro[40]{};
    if (!E::safeReadBytes(target, pro, sizeof(pro))) { SL::event("CAPTURE", "skip %s: not readable", cn.name); return; }
    if (!carriesHash(target, cn.hash)) { SL::event("CAPTURE", "skip %s: other game build (hash not at its address)", cn.name); return; }
    size_t len = 0; int tail = 0;
    if (!hookShape(pro, sizeof(pro), len, tail)) {
        SL::event("CAPTURE", "skip %s: start of the function not recognised (%02X %02X %02X %02X)", cn.name, pro[0], pro[1], pro[2], pro[3]);
        return;
    }
    const char* err = nullptr;
    const bool ok = tail == 0 ? E::inline_hook::install(sl.hook, cn.name, target, pro, len, kDetours[i], &sl.orig, &err)
                  : tail == 2 ? E::inline_hook::installJccTail(sl.hook, cn.name, target, pro, len, kDetours[i], &sl.orig, &err)
                              : E::inline_hook::installJccNearTail(sl.hook, cn.name, target, pro, len, kDetours[i], &sl.orig, &err);
    if (ok) ++g_hooked;
    else SL::event("CAPTURE", "skip %s: %s", cn.name, err ? err : "hook failed");
}

bool removeAll() {
    g_on.store(false, std::memory_order_release);
    bool all = true;
    for (auto& sl : g_slots) {
        if (!sl.hook.installed) continue;
        if (E::inline_hook::remove(sl.hook)) --g_hooked;
        else all = false;
    }
    return all;
}

void writeEvent(const Ev& e) {
    const auto& cn = shades::data::kCapNatives[e.idx];
    char line[640];
    int n = std::snprintf(line, sizeof(line), "%s(", cn.name);
    for (int i = 0; i < e.cells && n < static_cast<int>(sizeof(line)) - 40; ++i) {
        const uint32_t lo = static_cast<uint32_t>(e.a[i]);
        if (cn.sig[i] == 'v') {
            const uint32_t hi = static_cast<uint32_t>(e.a[i] >> 32);
            float x, y; std::memcpy(&x, &lo, 4); std::memcpy(&y, &hi, 4);
            n += std::snprintf(line + n, sizeof(line) - n, "%s%.2f, %.2f", i ? ", " : "", x, y);
        } else if (cn.sig[i] == 'f') { float f; std::memcpy(&f, &lo, 4); n += std::snprintf(line + n, sizeof(line) - n, "%s%.2f", i ? ", " : "", f); }
        else if (cn.sig[i] == 'p') n += std::snprintf(line + n, sizeof(line) - n, "%sstruct", i ? ", " : "");
        else if (lo < 100000u) n += std::snprintf(line + n, sizeof(line) - n, "%s%u", i ? ", " : "", lo);
        else n += std::snprintf(line + n, sizeof(line) - n, "%s0x%08X", i ? ", " : "", lo);
    }
    n += std::snprintf(line + n, sizeof(line) - n, ") -> %lld", static_cast<long long>(static_cast<int32_t>(e.res)));
    bool text = e.blobAt != 0xFF;
    int textLen = 0;
    for (; text && textLen < kBlob && e.blob[textLen]; ++textLen) if (e.blob[textLen] < 0x20 || e.blob[textLen] > 0x7E) text = false;
    if (text && textLen >= 3 && textLen < kBlob) {
        n += std::snprintf(line + n, sizeof(line) - n, "  text: \"%s\"", reinterpret_cast<const char*>(e.blob));
    } else if (e.blobAt != 0xFF && n < static_cast<int>(sizeof(line)) - (kBlob * 2 + 16)) {
        n += std::snprintf(line + n, sizeof(line) - n, "  struct:");
        for (int k = 0; k < kBlob; ++k) n += std::snprintf(line + n, sizeof(line) - n, (k % 4) == 0 ? " %02X" : "%02X", e.blob[k]);
    }
    SL::event("CAPTURE", "%s", line);
}

void drain() {
    const uint32_t head = g_head.load(std::memory_order_acquire);
    if (head - g_tail > kRing) { g_dropped += (head - g_tail) - kRing; g_tail = head - kRing; }
    while (g_tail != head) {
        Ev& s = g_ring[g_tail % kRing];
        if (s.ready.load(std::memory_order_acquire) != g_tail + 1) { if (head - g_tail < 4) break; ++g_tail; ++g_dropped; continue; }
        Ev e;
        e.idx = s.idx; e.cells = s.cells; e.blobAt = s.blobAt; e.res = s.res;
        std::memcpy(e.a, s.a, sizeof(e.a));
        std::memcpy(e.blob, s.blob, sizeof(e.blob));
        const bool whole = s.ready.load(std::memory_order_acquire) == g_tail + 1;
        ++g_tail;
        if (!whole || e.idx >= shades::data::kCapNativeCount) { ++g_dropped; continue; }
        ++g_calls;
        ++g_perNative[e.idx];
        // One log line per different call: the native, its handle / hash arguments and the struct it was given.
        uint64_t key = 1469598103934665603ull ^ e.idx;
        const char* sig = shades::data::kCapNatives[e.idx].sig;
        for (int i = 0; i < e.cells; ++i) if (sig[i] == 'i') key = (key ^ static_cast<uint32_t>(e.a[i])) * 1099511628211ull;
        if (e.blobAt != 0xFF) for (int k = 0; k < 32; ++k) key = (key ^ e.blob[k]) * 1099511628211ull;
        if (g_linesPer[e.idx] < kLinesPerNative && g_seen.size() < kMaxSeen && g_seen.insert(key).second) { ++g_linesPer[e.idx]; writeEvent(e); }
    }
}

void summary() {
    SL::event("CAPTURE", "recording ended: %llu calls, %zu different, %llu missed", static_cast<unsigned long long>(g_calls),
              g_seen.size(), static_cast<unsigned long long>(g_dropped));
    for (int i = 0; i < shades::data::kCapNativeCount; ++i)
        if (g_perNative[i]) SL::event("CAPTURE", "  %6u x %s", g_perNative[i], shades::data::kCapNatives[i].name);
}

} // namespace

void tick(bool& want) {
    if (want && !g_want) {
        g_want = true;
        g_installCursor = 0;
        g_calls = g_dropped = 0;
        std::memset(g_perNative, 0, sizeof(g_perNative));
        std::memset(g_linesPer, 0, sizeof(g_linesPer));
        g_seen.clear();
        g_tail = g_head.load(std::memory_order_acquire);
        for (auto& sl : g_slots) sl.tried = false;
        g_on.store(true, std::memory_order_release);
        SL::event("CAPTURE", "recording started: %d calls to hook", shades::data::kCapNativeCount);
    } else if (!want && g_want) {
        g_want = false;
        drain();
        const bool clean = removeAll();
        summary();
        if (!clean) { E::inline_hook::pinModule(); SL::event("CAPTURE", "some hooks could not be taken out; they pass calls straight through"); }
    }
    if (!g_want) return;
    // A few hooks per tick: each one pauses the game's threads for a moment.
    for (int k = 0; k < 6 && g_installCursor < shades::data::kCapNativeCount; ++k) {
        installOne(g_installCursor++);
        if (g_installCursor == shades::data::kCapNativeCount)
            SL::event("CAPTURE", "%d of %d calls hooked", g_hooked, shades::data::kCapNativeCount);
    }
    drain();
}

void status(char* out, size_t outLen) {
    if (!out || !outLen) return;
    if (!g_want) { std::snprintf(out, outLen, "Off"); return; }
    std::snprintf(out, outLen, "Recording: %d of %d hooked, %llu calls, %zu different", g_hooked, shades::data::kCapNativeCount,
                  static_cast<unsigned long long>(g_calls), g_seen.size());
}

void shutdown() {
    const bool was = g_want;
    g_want = false;
    if (was) drain();
    const bool clean = removeAll();
    if (was) summary();
    if (!clean) { E::inline_hook::pinModule(); return; }
    for (int i = 0; i < 1000 && g_inflight != 0; ++i) Sleep(1);
    if (g_inflight != 0) E::inline_hook::pinModule();
}

void emergencyUnhook() {
    g_on.store(false, std::memory_order_release);
    for (auto& sl : g_slots) if (sl.hook.installed && !E::inline_hook::remove(sl.hook)) E::inline_hook::pinModule();
    if (g_inflight != 0) E::inline_hook::pinModule();
}

} // namespace shades::features::native_capture
