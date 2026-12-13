#include "features/vehicle_part_guard.h"
#include "engine/inline_hook.h"
#include "engine/scene_log.h"
#include "engine/sig_scan.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace shades::features::partguard {
namespace {

namespace SL = shades::engine::scene_log;

// RelinkSkeletonPiece(piece, owner, bone, arg4), game_scarlett_master 1.0.2.1 (image b99f876b). Layout read from
// the disassembly:
//   piece+0x10 -> +0x30 = table of 0x16-byte rows, word at row+6 = the row's bone in the owner
//   piece+0x28 / +0x2A  = first / end row of the copy loop (words), piece+0x2C = row index (word)
//   piece+0x68          = destination rows (16 bytes each)
//   owner+0x120         = source object: word +0x28 = its first bone, +0x68 = its rows (16 bytes each)
constexpr uintptr_t kRvaRelink = 0x026919B0;
constexpr uint8_t kRelinkPrologue[18] = {
    0x56, 0x57,                                            // push rsi / push rdi
    0x48, 0x81, 0xEC, 0xD8, 0x00, 0x00, 0x00,              // sub rsp, 0xD8
    0xC5, 0x78, 0x29, 0x84, 0x24, 0xC0, 0x00, 0x00, 0x00   // vmovaps [rsp+0xC0], xmm8
};

using RelinkFn = uintptr_t (*)(uintptr_t, uintptr_t, uint32_t, uint32_t);

engine::inline_hook::Hook g_hook;
void* volatile        g_orig = nullptr;
volatile LONG         g_inflight = 0;
std::atomic<uint32_t> g_skipped{ 0 };   // copy loop switched off (bad index)
std::atomic<uint32_t> g_caught{ 0 };    // fault inside the game function, caught
std::atomic<int32_t>  g_lastOff{ 0 };
bool     g_tried = false;
uint32_t g_loggedSkipped = 0, g_loggedCaught = 0;

// ExpandPartTree(item, outItems, slotSet, outExtras, worklist): walks a fitted part and everything it depends on.
// It appends to three fixed arrays that live on its caller's stack (GAME+0x5506140: 256 items, 512 slots, 256
// extras) and never checks their capacity. Array header: dword capacity, dword count, then the entries.
// Load crash 2026-12-12 22:38 (GAME+0x381947D, save written with a Random Build 2.0 car on it): the slot set
// reached ~534 of 512 entries and overwrote the caller's saved registers. The guard refuses a part (and the
// parts under it) once an array is nearly full, so the car is built without those extra pieces.
constexpr uintptr_t kRvaExpand = 0x01240290;
constexpr uint8_t kExpandPrologue[19] = {
    0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,   // push r15 / r14 / r13 / r12
    0x56, 0x57, 0x55, 0x53,                            // push rsi / rdi / rbp / rbx
    0x48, 0x81, 0xEC, 0xC8, 0x00, 0x00, 0x00           // sub rsp, 0xC8
};
// One call appends at most one item, and one slot plus one slot/extra per property of the part.
constexpr uint32_t kSlotMargin = 24, kExtraMargin = 24, kItemMargin = 1;

using ExpandFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

engine::inline_hook::Hook g_expandHook;
void* volatile        g_expandOrig = nullptr;
std::atomic<uint32_t> g_trimmed{ 0 };      // parts refused because an array was nearly full
std::atomic<uint32_t> g_trimSlots{ 0 };    // slot count when the last one was refused
uint32_t g_loggedTrimmed = 0;

// True when the array at `arr` has fewer than `margin` free entries. Unreadable or odd headers count as "fine":
// the game's own behaviour is kept for anything that does not look like these arrays.
bool nearlyFull(uintptr_t arr, uint32_t margin, uint32_t* countOut) {
    __try {
        if (!arr) return false;
        const uint32_t cap = *reinterpret_cast<const uint32_t*>(arr);
        const uint32_t cnt = *reinterpret_cast<const uint32_t*>(arr + 4);
        if (cap == 0 || cap > 0x10000u) return false;
        if (countOut) *countOut = cnt;
        return cnt + margin > cap;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// UpdateSkeletonPiece(piece, a2, entity, a4): per-frame refresh of an attached skeleton piece from its owner's
// bone rows. It reads `count` rows starting at the piece's baked owner bone (same table word as RelinkSkeletonPiece)
// through GAME+0x1DC1FA0, which copies min(count, ownerRows - bone) rows: when the bone is past the end of the
// owner's rows that is negative, and the copy runs off the thread's stack.
// Crashes 2026-12-12 22:37 and 23:40 (VCRUNTIME140 memcpy called from GAME+0x269989C), both a fraction of a second
// after a second Random Build 2.0 on the same car: the car's skeleton had just been rebuilt with fewer bones.
//   entity+0x170 -> +0x118 = owner skeleton: int32 +0x13C = row count, +0x140 = rows
constexpr uintptr_t kRvaUpdate = 0x02699360;
constexpr uint8_t kUpdatePrologue[19] = {
    0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54,   // push rbp / r15 / r14 / r13 / r12
    0x56, 0x57, 0x53,                                        // push rsi / rdi / rbx
    0x48, 0x81, 0xEC, 0xE8, 0x00, 0x00, 0x00                 // sub rsp, 0xE8
};
using UpdateFn = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);

engine::inline_hook::Hook g_updateHook;
void* volatile        g_updateOrig = nullptr;
std::atomic<uint32_t> g_poseSkipped{ 0 };
std::atomic<int32_t>  g_poseBone{ 0 }, g_poseRows{ 0 };
uint32_t g_loggedPose = 0;

// True when the piece's baked owner bone does not fit the owner's rows as they are now.
bool updateIsBad(uintptr_t piece, uintptr_t entity, int32_t* boneOut, int32_t* rowsOut) {
    __try {
        if (!piece || !entity) return false;
        const uintptr_t comp = *reinterpret_cast<const uintptr_t*>(entity + 0x170);
        if (!comp) return false;
        const uintptr_t owner = *reinterpret_cast<const uintptr_t*>(comp + 0x118);
        if (!owner) return false;
        const uint16_t first = *reinterpret_cast<const uint16_t*>(piece + 0x28);
        const uint16_t end   = *reinterpret_cast<const uint16_t*>(piece + 0x2A);
        const uintptr_t meta  = *reinterpret_cast<const uintptr_t*>(piece + 0x10);
        const uintptr_t table = *reinterpret_cast<const uintptr_t*>(meta + 0x30);
        const uint16_t  row   = *reinterpret_cast<const uint16_t*>(piece + 0x2C);
        const int32_t bone = *reinterpret_cast<const uint16_t*>(table + static_cast<uintptr_t>(row) * 0x16 + 6);
        const int32_t rows = *reinterpret_cast<const int32_t*>(owner + 0x13C);
        *boneOut = bone;
        *rowsOut = rows;
        return end < first || rows < 0 || bone > rows;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

uintptr_t updateDetour(uintptr_t piece, uintptr_t a2, uintptr_t entity, uintptr_t a4) {
    _InterlockedIncrement(&g_inflight);
    uintptr_t r = 0;
    int32_t bone = 0, rows = 0;
    if (updateIsBad(piece, entity, &bone, &rows)) {
        // Leave the piece as it is this frame; it catches up once the game has rebuilt it for the new skeleton.
        g_poseBone.store(bone, std::memory_order_relaxed);
        g_poseRows.store(rows, std::memory_order_relaxed);
        g_poseSkipped.fetch_add(1, std::memory_order_relaxed);
    } else {
        r = reinterpret_cast<UpdateFn>(g_updateOrig)(piece, a2, entity, a4);
    }
    _InterlockedDecrement(&g_inflight);
    return r;
}

// CopySkeletonRows(rowCount, rows, dst, first, n): the helper behind the crash above. The game's version copies
// min(n, rowCount - first) rows and never checks that number for being negative, so a `first` past the end turns
// into a huge copy. Five routines call it (GAME+0x1C73270, 0x1C84EA0, 0x1DC1CC0, 0x2699360, 0x38E2DE0), each with a
// stack buffer of n rows. The detour replaces it outright: same copy when the range is good, and rows it cannot
// take from the source are zeroed instead of being left as whatever was on the stack.
constexpr uintptr_t kRvaCopyRows = 0x01DC1FA0;
constexpr uint8_t kCopyRowsPrologue[18] = {
    0x4C, 0x89, 0xC0,               // mov rax, r8
    0x44, 0x8B, 0x44, 0x24, 0x28,   // mov r8d, [rsp+0x28]
    0x44, 0x29, 0xC9,               // sub ecx, r9d
    0x41, 0x39, 0xC8,               // cmp r8d, ecx
    0x41, 0x0F, 0x4C, 0xC8          // cmovl ecx, r8d
};

engine::inline_hook::Hook g_copyHook;
void* volatile        g_copyOrig = nullptr;   // not called: the detour does the whole job
std::atomic<uint32_t> g_copyClamped{ 0 };
std::atomic<int32_t>  g_copyFirst{ 0 }, g_copyRows{ 0 };
uint32_t g_loggedCopy = 0;

void copyRowsSeh(const uint8_t* src, uint8_t* dst, size_t bytes, size_t total) {
    __try {
        if (bytes) std::memcpy(dst, src, bytes);
        if (total > bytes) std::memset(dst + bytes, 0, total - bytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

uint8_t* copyRowsDetour(int32_t rowCount, const uint8_t* rows, uint8_t* dst, uint32_t first, int32_t n) {
    _InterlockedIncrement(&g_inflight);
    const int64_t avail = static_cast<int64_t>(rowCount) - static_cast<int64_t>(first);
    int64_t take = n < avail ? n : avail;
    if (take < 0) {
        take = 0;
        g_copyFirst.store(static_cast<int32_t>(first), std::memory_order_relaxed);
        g_copyRows.store(rowCount, std::memory_order_relaxed);
        g_copyClamped.fetch_add(1, std::memory_order_relaxed);
    }
    if (dst && n > 0 && rows)
        copyRowsSeh(rows + static_cast<size_t>(first) * 16, dst, static_cast<size_t>(take) * 16, static_cast<size_t>(n) * 16);
    _InterlockedDecrement(&g_inflight);
    return dst;
}

uintptr_t expandDetour(uintptr_t item, uintptr_t outItems, uintptr_t slotSet, uintptr_t outExtras, uintptr_t work) {
    _InterlockedIncrement(&g_inflight);
    uintptr_t r = 0;
    uint32_t slots = 0;
    if (nearlyFull(slotSet, kSlotMargin, &slots) || nearlyFull(outExtras, kExtraMargin, nullptr) ||
        nearlyFull(outItems, kItemMargin, nullptr)) {
        g_trimSlots.store(slots, std::memory_order_relaxed);
        g_trimmed.fetch_add(1, std::memory_order_relaxed);
    } else {
        r = reinterpret_cast<ExpandFn>(g_expandOrig)(item, outItems, slotSet, outExtras, work);
    }
    _InterlockedDecrement(&g_inflight);
    return r;
}

// True when the copy loop would read outside the source rows. Any fault while looking counts as "bad".
bool copyIsBad(uintptr_t piece, uintptr_t owner, int32_t* offOut) {
    __try {
        const uint16_t first = *reinterpret_cast<const uint16_t*>(piece + 0x28);
        const uint16_t end   = *reinterpret_cast<const uint16_t*>(piece + 0x2A);
        if (first >= end) return false;   // the loop does not run
        const uintptr_t src = *reinterpret_cast<const uintptr_t*>(owner + 0x120);
        if (!src) return false;           // the game's own problem, not ours to change
        const uintptr_t meta  = *reinterpret_cast<const uintptr_t*>(piece + 0x10);
        const uintptr_t table = *reinterpret_cast<const uintptr_t*>(meta + 0x30);
        const uint16_t  row   = *reinterpret_cast<const uint16_t*>(piece + 0x2C);
        const int32_t bone = *reinterpret_cast<const uint16_t*>(table + static_cast<uintptr_t>(row) * 0x16 + 6);
        const int32_t base = *reinterpret_cast<const uint16_t*>(src + 0x28);
        const int32_t off  = bone - base;
        *offOut = off;
        if (off < 0) return true;
        const uintptr_t rows = *reinterpret_cast<const uintptr_t*>(src + 0x68);
        // First and last row the loop will read must be readable memory.
        volatile uint8_t probe = *reinterpret_cast<const uint8_t*>(rows + (static_cast<uintptr_t>(off) + first) * 16);
        probe = *reinterpret_cast<const uint8_t*>(rows + (static_cast<uintptr_t>(off) + end - 1) * 16 + 15);
        (void)probe;
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

uintptr_t callSeh(RelinkFn orig, uintptr_t piece, uintptr_t owner, uint32_t bone, uint32_t a4, bool* faulted) {
    __try {
        return orig(piece, owner, bone, a4);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER
                                                                 : EXCEPTION_CONTINUE_SEARCH) {
        *faulted = true;
        return 0;
    }
}

// Writes the loop's end row; false if the piece is not writable.
bool setEndRow(uintptr_t piece, uint16_t v) {
    __try {
        *reinterpret_cast<uint16_t*>(piece + 0x2A) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uintptr_t relinkDetour(uintptr_t piece, uintptr_t owner, uint32_t bone, uint32_t a4) {
    _InterlockedIncrement(&g_inflight);
    const RelinkFn orig = reinterpret_cast<RelinkFn>(g_orig);   // set before the jump went live
    int32_t off = 0;
    bool faulted = false;
    uintptr_t r = 0;
    if (piece && owner && copyIsBad(piece, owner, &off)) {
        // Run everything except the copy loop: with end == first the loop is skipped, then put the end back.
        uint16_t first = 0, end = 0;
        bool have = engine::safeReadBytes(piece + 0x28, &first, sizeof(first)) &&
                    engine::safeReadBytes(piece + 0x2A, &end, sizeof(end));
        if (have && setEndRow(piece, first)) {
            r = callSeh(orig, piece, owner, bone, a4, &faulted);
            setEndRow(piece, end);
        }
        g_lastOff.store(off, std::memory_order_relaxed);
        g_skipped.fetch_add(1, std::memory_order_relaxed);
    } else {
        r = callSeh(orig, piece, owner, bone, a4, &faulted);
    }
    if (faulted) g_caught.fetch_add(1, std::memory_order_relaxed);
    _InterlockedDecrement(&g_inflight);
    return r;
}

constexpr uintptr_t kRvaNodePool = 0x098CC210;      // pointer to the pool: +0xC capacity, +0x10 in use (dwords)
constexpr uintptr_t kRvaPreloadCount = 0x08FE688C;  // dword: entries in the preload table
DWORD g_poolNext = 0;
int   g_poolStep = -1, g_poolPreStep = -1;

bool readPoolsSeh(uintptr_t base, int* used, int* cap, int* pre) {
    __try {
        const uintptr_t pool = *reinterpret_cast<const uintptr_t*>(base + kRvaNodePool);
        if (pool < 0x10000) return false;
        *cap  = *reinterpret_cast<const int32_t*>(pool + 0xC);
        *used = *reinterpret_cast<const int32_t*>(pool + 0x10);
        *pre  = *reinterpret_cast<const int32_t*>(base + kRvaPreloadCount);
        return *cap > 0 && *used >= 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void poolGauge() {
    const DWORD now = GetTickCount();
    if (static_cast<int32_t>(now - g_poolNext) < 0) return;
    g_poolNext = now + 2000;
    int used = 0, cap = 0, pre = 0;
    if (!gamePools(&used, &cap, &pre)) return;
    const int step = static_cast<int>(static_cast<int64_t>(used) * 20 / cap);   // 5 % steps
    const int preStep = pre / 250;
    if (step == g_poolStep && preStep == g_poolPreStep) return;
    const bool first = g_poolStep < 0;
    g_poolStep = step; g_poolPreStep = preStep;
    SL::event("PARTGUARD", "%s: node pool %d of %d in use (%d%%), %d part asset(s) held by preload%s",
              first ? "game pools at start" : "game pools", used, cap,
              static_cast<int>(static_cast<int64_t>(used) * 100 / cap), pre,
              used >= cap - cap / 10 ? " - NEARLY FULL, the game stops when this pool runs out" : "");
}

} // namespace

bool gamePools(int* nodesUsed, int* nodesCap, int* preloaded) {
    const auto& mod = engine::mainModule();
    int u = 0, c = 0, p = 0;
    if (!mod.base || mod.size <= kRvaNodePool + 8 || !readPoolsSeh(mod.base, &u, &c, &p)) return false;
    if (nodesUsed) *nodesUsed = u;
    if (nodesCap) *nodesCap = c;
    if (preloaded) *preloaded = p;
    return true;
}

void tick() {
    poolGauge();
    if (!g_tried) {
        g_tried = true;
        const auto& mod = engine::mainModule();
        const char* err = nullptr;
        if (!mod.base || mod.size <= kRvaRelink + sizeof(kRelinkPrologue)) {
            SL::event("PARTGUARD", "not installed: the game image was not found");
        } else if (!engine::inline_hook::install(g_hook, "RelinkSkeletonPiece", mod.base + kRvaRelink, kRelinkPrologue,
                                                 sizeof(kRelinkPrologue), reinterpret_cast<void*>(&relinkDetour),
                                                 &g_orig, &err)) {
            SL::event("PARTGUARD", "not installed: %s", err ? err : "the hook could not be installed");
        } else {
            SL::event("PARTGUARD", "installed on GAME+0x26919B0 (foreign-part bone copy guard)");
        }
        err = nullptr;
        if (mod.base && mod.size > kRvaExpand + sizeof(kExpandPrologue)) {
            if (!engine::inline_hook::install(g_expandHook, "ExpandPartTree", mod.base + kRvaExpand, kExpandPrologue,
                                              sizeof(kExpandPrologue), reinterpret_cast<void*>(&expandDetour),
                                              &g_expandOrig, &err))
                SL::event("PARTGUARD", "part tree guard not installed: %s", err ? err : "the hook could not be installed");
            else
                SL::event("PARTGUARD", "installed on GAME+0x1240290 (part tree overflow guard)");
        }
        err = nullptr;
        if (mod.base && mod.size > kRvaUpdate + sizeof(kUpdatePrologue)) {
            if (!engine::inline_hook::install(g_updateHook, "UpdateSkeletonPiece", mod.base + kRvaUpdate, kUpdatePrologue,
                                              sizeof(kUpdatePrologue), reinterpret_cast<void*>(&updateDetour),
                                              &g_updateOrig, &err))
                SL::event("PARTGUARD", "piece update guard not installed: %s", err ? err : "the hook could not be installed");
            else
                SL::event("PARTGUARD", "installed on GAME+0x2699360 (skeleton piece update guard)");
        }
        err = nullptr;
        if (mod.base && mod.size > kRvaCopyRows + sizeof(kCopyRowsPrologue)) {
            if (!engine::inline_hook::install(g_copyHook, "CopySkeletonRows", mod.base + kRvaCopyRows, kCopyRowsPrologue,
                                              sizeof(kCopyRowsPrologue), reinterpret_cast<void*>(&copyRowsDetour),
                                              &g_copyOrig, &err))
                SL::event("PARTGUARD", "row copy fix not installed: %s", err ? err : "the hook could not be installed");
            else
                SL::event("PARTGUARD", "installed on GAME+0x1DC1FA0 (skeleton row copy, negative size fixed)");
        }
    }
    const uint32_t sk = g_skipped.load(std::memory_order_relaxed);
    const uint32_t ca = g_caught.load(std::memory_order_relaxed);
    if (sk != g_loggedSkipped) {
        // First few in full, then every 50th, so a part that trips it every frame cannot flood the log.
        if (sk <= 8 || sk / 50 != g_loggedSkipped / 50)
            SL::event("PARTGUARD", "blocked a bad bone copy (index offset %d) - %u so far; this crashed the game before",
                      static_cast<int>(g_lastOff.load(std::memory_order_relaxed)), sk);
        g_loggedSkipped = sk;
    }
    const uint32_t tr = g_trimmed.load(std::memory_order_relaxed);
    if (tr != g_loggedTrimmed) {
        if (g_loggedTrimmed == 0 || tr / 200 != g_loggedTrimmed / 200)
            SL::event("PARTGUARD", "a vehicle has too many part slots for the game (%u when stopped): left out %u extra "
                      "piece(s) so far; this crashed the game on load before",
                      g_trimSlots.load(std::memory_order_relaxed), tr);
        g_loggedTrimmed = tr;
    }
    const uint32_t ps = g_poseSkipped.load(std::memory_order_relaxed);
    if (ps != g_loggedPose) {
        if (g_loggedPose == 0 || ps / 500 != g_loggedPose / 500)
            SL::event("PARTGUARD", "skipped a piece update whose bone %d is past the owner's %d rows - %u so far; this "
                      "crashed the game before (memcpy off the stack)",
                      static_cast<int>(g_poseBone.load(std::memory_order_relaxed)),
                      static_cast<int>(g_poseRows.load(std::memory_order_relaxed)), ps);
        g_loggedPose = ps;
    }
    const uint32_t cc = g_copyClamped.load(std::memory_order_relaxed);
    if (cc != g_loggedCopy) {
        if (g_loggedCopy == 0 || cc / 500 != g_loggedCopy / 500)
            SL::event("PARTGUARD", "stopped a skeleton row copy starting at row %d of %d - %u so far; the game's own "
                      "code would have copied a negative size here",
                      static_cast<int>(g_copyFirst.load(std::memory_order_relaxed)),
                      static_cast<int>(g_copyRows.load(std::memory_order_relaxed)), cc);
        g_loggedCopy = cc;
    }
    if (ca != g_loggedCaught) {
        if (ca <= 8 || ca / 50 != g_loggedCaught / 50)
            SL::event("PARTGUARD", "caught a fault inside the game's bone relink - %u so far", ca);
        g_loggedCaught = ca;
    }
}

void shutdown() {
    if (!g_hook.installed && !g_expandHook.installed && !g_updateHook.installed && !g_copyHook.installed) return;
    bool removed = false;
    for (int i = 0; i < 5 && !removed; ++i) {
        removed = (!g_hook.installed || engine::inline_hook::remove(g_hook)) &&
                  (!g_expandHook.installed || engine::inline_hook::remove(g_expandHook)) &&
                  (!g_updateHook.installed || engine::inline_hook::remove(g_updateHook)) &&
                  (!g_copyHook.installed || engine::inline_hook::remove(g_copyHook));
        if (!removed) Sleep(2);
    }
    if (!removed) {
        engine::inline_hook::pinModule();   // a jump still points here: keep this module mapped
        SL::event("PARTGUARD", "could not take the hook out (the menu stays loaded)");
        return;
    }
    for (int i = 0; i < 1000 && g_inflight != 0; ++i) Sleep(1);
    if (g_inflight != 0) engine::inline_hook::pinModule();
    Sleep(5);   // the few instructions after the counter drops
    SL::event("PARTGUARD", "hook removed");
}

void emergencyUnhook() {
    bool all = true;
    if (g_hook.installed) all = engine::inline_hook::remove(g_hook) && all;
    if (g_expandHook.installed) all = engine::inline_hook::remove(g_expandHook) && all;
    if (g_updateHook.installed) all = engine::inline_hook::remove(g_updateHook) && all;
    if (g_copyHook.installed) all = engine::inline_hook::remove(g_copyHook) && all;
    if (!all) engine::inline_hook::pinModule();
}

} // namespace shades::features::partguard
