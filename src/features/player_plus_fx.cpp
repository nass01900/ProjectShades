// Player+ - see player_plus_fx.h. Ported 2026-12-12 from Kerosene 0.11.0-alpha (MIT): heat.cpp (Gamen0ut, PR #58/#62),
// firstperson.cpp (fields and call found by ChuangHoward902/first-person-native, MIT), asplayer.cpp, animals.cpp.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/player_plus_fx.h"
#include "features/give_weapons_fx.h"
#include "data/give_weapons_table.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "engine/world_pools.h"
#include "engine/model_key.h"
#include "engine/native_firewall.h"
#include "engine/sig_scan.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
namespace SS = shades::engine;
using shvi::Ped;
using shvi::Vec3;
using shvi::Guid;

namespace shades::features::player_plus {
namespace {

constexpr uint32_t kPeStamp = 0x6AF783D4u;
constexpr uint32_t kImageSize = 0x0B06D000u;

bool peek(uintptr_t a, void* out, size_t n) {
    if (a < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
template <class T> bool rd(uintptr_t a, T& v) { return peek(a, &v, sizeof(T)); }

// 0 not this build, 1 build 1.0.2.1
int buildIs1021() {
    static int s = -1;
    if (s >= 0) return s;
    s = 0;
    const uintptr_t base = R::gameBase();
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!base || !rd(base + 0x3C, pe) || pe < 0x40 || pe > 0x1000 || !rd(base + pe + 8, stamp) || !rd(base + pe + 0x18 + 0x38, size)) return s;
    s = stamp == kPeStamp && size == kImageSize ? 1 : 0;
    if (!s) SL::event("PLAYERPLUS", "game build %08X / size %08X is not 1.0.2.1: Heat Clear and Game First Person stay off", stamp, size);
    return s;
}

std::string asiDir() {
    HMODULE hm = nullptr;
    char path[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&asiDir), &hm) && GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
        std::string d(path);
        const size_t slash = d.find_last_of("\\/");
        if (slash != std::string::npos) { d.resize(slash + 1); return d; }
    }
    return "scripts\\";
}

// ============================================================================================
//  Heat Clear
// ============================================================================================
namespace heat {
constexpr uint32_t kTiers[6] = { 0xDCE6E966u, 0xB846A9F9u, 0x79899614u, 0x622EEB4Eu, 0x5D81EFFBu, 0x9326A70Cu };
constexpr uint32_t kTierTag = 0x6B1418B5u;              // the dword after the tier
constexpr size_t kPairOff = 0xC0, kTierOff = 0xD0, kRecordSize = 0xD8;
constexpr size_t kFaceFrom = 0x10, kFaceTo = 0x30;      // hair, face, hat, glasses: the appearance icon
constexpr size_t kOutfitFrom = 0x30, kOutfitTo = 0x3C;  // shirt, trousers: the clothing icon
constexpr size_t kCarFrom = 0x70, kCarTo = 0x78;        // the vehicle model the police saw, and a hash after it
constexpr uintptr_t kScanFrom = 0x10000, kScanTo = 0x200000000ull;  // below 8 GB: where every record seen was
constexpr size_t kChunk = 0x10000;
constexpr int kMaxRecords = 32, kMaxHits = 64;

bool isTier(uint32_t v) { for (uint32_t t : kTiers) if (t == v) return true; return false; }
int tierOf(uint32_t v) { for (int i = 0; i < 6; ++i) if (kTiers[i] == v) return i + 1; return 0; }

bool swap32(uintptr_t at, uint32_t want, uint32_t put) {
    __try {
        return uint32_t(InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(at), LONG(put), LONG(want))) == want;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int scanChunk(uintptr_t p, size_t len, uint32_t* hits, int maxHits) {
    int n = 0;
    __try {
        const uint32_t* d = reinterpret_cast<const uint32_t*>(p);
        for (size_t i = 0; i + 1 < len / 4 && n < maxHits; i += 2)
            if (d[i + 1] == kTierTag && isTier(d[i])) hits[n++] = uint32_t(i * 4);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
    return n;
}
bool region(uintptr_t at, uintptr_t* end, bool* search) {
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof mi)) return false;
    *end = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
    *search = mi.State == MEM_COMMIT && mi.Type == MEM_PRIVATE && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) &&
              !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
    return *end > at;
}
bool isRecord(uintptr_t r, uint32_t* tier = nullptr) {
    uint8_t b[kRecordSize];
    if (r < kScanFrom || !peek(r, b, sizeof b)) return false;
    uint32_t head[2], pair[2], t = 0, tag = 0;
    std::memcpy(head, b, 8);
    std::memcpy(pair, b + kPairOff, 8);
    std::memcpy(&t, b + kTierOff, 4);
    std::memcpy(&tag, b + kTierOff + 4, 4);
    if (head[1] != 1 || head[0] == 0 || head[0] > 255 || pair[0] != pair[1] || pair[0] == 0 || pair[0] > 255 || tag != kTierTag || !isTier(t))
        return false;
    if (tier) *tier = t;
    return true;
}
int level(uintptr_t r) { uint32_t t = 0; return isRecord(r, &t) ? tierOf(t) : 0; }

struct Part { size_t from, to; uint32_t saved[8]; bool hidden; };
struct Rec {
    uintptr_t at;
    Part face{ kFaceFrom, kFaceTo, {}, false }, outfit{ kOutfitFrom, kOutfitTo, {}, false }, car{ kCarFrom, kCarTo, {}, false };
};

std::mutex g_mx;                 // g_recs, g_msgs, g_ended
std::vector<Rec> g_recs;
std::vector<std::string> g_msgs;
bool g_ended = false;            // the heat ended: the icon switches go back on
std::thread g_worker;
std::atomic<bool> g_busy{ false }, g_abort{ false };
bool g_want[3] = { true, true, true };    // face, outfit, car (worker reads its copy)
bool g_applied[3] = { true, true, true };
DWORD g_nextCheck = 0;

void post(const std::string& m) { std::lock_guard<std::mutex> l(g_mx); g_msgs.push_back(m); }

// The police records with a heat tier now (worker thread).
int find(uintptr_t* out, int max) {
    const DWORD t0 = GetTickCount();
    size_t searched = 0;
    int candidates = 0, n = 0;
    uint32_t hits[kMaxHits];
    uintptr_t at = kScanFrom, end = 0;
    bool search = false;
    int chunks = 0;
    while (at < kScanTo && n < max && !g_abort.load() && region(at, &end, &search)) {
        for (uintptr_t p = search ? at : end; p < end && p < kScanTo && n < max && !g_abort.load(); p += kChunk) {
            const size_t len = size_t((std::min<uintptr_t>)(kChunk, end - p));
            const int h = scanChunk(p, len, hits, kMaxHits);
            searched += len;
            for (int k = 0; k < h && n < max; ++k) {
                ++candidates;
                if (p + hits[k] < kTierOff) continue;
                const uintptr_t r = p + hits[k] - kTierOff;
                if (isRecord(r) && std::find(out, out + n, r) == out + n) out[n++] = r;
            }
            if (++chunks % 64 == 0) Sleep(0);
        }
        at = end;
    }
    SL::event("HEAT", "searched %zu MB in %.1f s: %d candidate(s), %d police record(s)%s", searched >> 20, (GetTickCount() - t0) / 1000.0,
              candidates, n, g_abort.load() ? " (stopped)" : "");
    return n;
}

void hide(uintptr_t r, Part& p) {
    if (p.hidden) return;
    uint32_t cur[8] = {};
    const size_t n = (p.to - p.from) / 4;
    if (!peek(r + p.from, cur, n * 4)) return;
    for (size_t k = 0; k < n; ++k) p.saved[k] = cur[k] && swap32(r + p.from + 4 * k, cur[k], 0) ? cur[k] : 0;
    p.hidden = true;
}
void show(uintptr_t r, Part& p) {
    if (!p.hidden) return;
    for (size_t k = 0; k < (p.to - p.from) / 4; ++k)
        if (p.saved[k]) swap32(r + p.from + 4 * k, 0, p.saved[k]);   // only where it's still erased
    p.hidden = false;
}
// caller holds g_mx
void forgetGoneLocked(bool heatEnded) {
    if (g_recs.empty()) return;
    g_recs.erase(std::remove_if(g_recs.begin(), g_recs.end(), [](const Rec& r) { return level(r.at) == 0; }), g_recs.end());
    if (g_recs.empty() && heatEnded) g_ended = true;
}
void applyIconsLocked(const bool want[3]) {
    forgetGoneLocked(false);
    for (Rec& r : g_recs) {
        if (!isRecord(r.at)) continue;
        if (want[0]) show(r.at, r.face); else hide(r.at, r.face);
        if (want[1]) show(r.at, r.outfit); else hide(r.at, r.outfit);
        if (want[2]) show(r.at, r.car); else hide(r.at, r.car);
    }
}
std::string iconText(const bool w[3], int n) {
    char b[160];
    std::snprintf(b, sizeof b, "Clothing icon %s, appearance icon %s, vehicle icon %s (%d police record%s)", w[1] ? "on" : "off", w[0] ? "on" : "off",
                  w[2] ? "on" : "off", n, n == 1 ? "" : "s");
    return b;
}

bool start(int job, const bool want[3]) {
    if (g_busy.load()) { post("Heat: still looking for the police records, a moment"); return false; }
    if (g_worker.joinable()) g_worker.join();
    g_busy = true;
    g_abort = false;
    bool w[3] = { want[0], want[1], want[2] };
    g_worker = std::thread([job, w]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        if (job == 1) {   // clear the heat
            int cleared = 0, top = 0;
            auto clear = [&](uintptr_t r) {
                uint32_t tier = 0;
                if (isRecord(r, &tier) && swap32(r + kTierOff, tier, 0)) { ++cleared; top = (std::max)(top, tierOf(tier)); }
            };
            {
                std::lock_guard<std::mutex> l(g_mx);
                for (const Rec& r : g_recs) clear(r.at);   // the known ones at once: the game ends the heat as soon as they're 0
            }
            uintptr_t found[kMaxRecords];
            const int n = find(found, kMaxRecords);
            for (int i = 0; i < n; ++i) clear(found[i]);
            {
                std::lock_guard<std::mutex> l(g_mx);
                forgetGoneLocked(true);
            }
            SL::event("HEAT", "%d record(s) cleared (highest heat level %d)", cleared, top);
            char b[120];
            if (cleared) std::snprintf(b, sizeof b, "Heat cleared (%d police record%s, heat level %d)", cleared, cleared == 1 ? "" : "s", top);
            else std::snprintf(b, sizeof b, "No heat to clear (the police aren't searching for you)");
            post(b);
        } else {          // the description icons
            bool known = false;
            {
                std::lock_guard<std::mutex> l(g_mx);
                forgetGoneLocked(false);
                known = !g_recs.empty();
            }
            if (!known) {
                uintptr_t found[kMaxRecords];
                const int n = find(found, kMaxRecords);
                std::lock_guard<std::mutex> l(g_mx);
                for (int i = 0; i < n; ++i) g_recs.push_back(Rec{ found[i] });
            }
            std::lock_guard<std::mutex> l(g_mx);
            if (g_recs.empty()) {
                g_ended = true;
                g_msgs.push_back("No heat: the description icons only show while the police are searching");
            } else {
                applyIconsLocked(w);
                g_msgs.push_back(iconText(w, (int)g_recs.size()));
            }
        }
        g_busy = false;
    });
    return true;
}

void tick(ShadesState& s, HudSnapshot& snap) {
    {
        std::vector<std::string> msgs;
        bool ended = false;
        {
            std::lock_guard<std::mutex> l(g_mx);
            msgs.swap(g_msgs);
            ended = g_ended;
            g_ended = false;
        }
        for (const auto& m : msgs) pushToast(m);
        if (ended) {
            // s is this frame's copy of the menu state: without the write to g_state the toggles read "off" again
            // next frame and a new full-memory scan started every frame
            s.heatFaceIcon = s.heatOutfitIcon = s.heatCarIcon = true;
            { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.heatFaceIcon = shades::g_state.heatOutfitIcon = shades::g_state.heatCarIcon = true; }
            g_applied[0] = g_applied[1] = g_applied[2] = true;
        }
    }
    const bool want[3] = { s.heatFaceIcon, s.heatOutfitIcon, s.heatCarIcon };
    if (!g_busy.load() && (want[0] != g_applied[0] || want[1] != g_applied[1] || want[2] != g_applied[2])) {
        if (!buildIs1021()) {
            s.heatFaceIcon = s.heatOutfitIcon = s.heatCarIcon = true;
            { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.heatFaceIcon = shades::g_state.heatOutfitIcon = shades::g_state.heatCarIcon = true; }
            pushToast("Heat: needs game build 1.0.2.1");
        } else if (start(2, want)) {
            std::memcpy(g_applied, want, sizeof g_applied);
        }
    }
    const DWORD now = GetTickCount();
    int top = 0, n = 0;
    if (!g_busy.load()) {
        std::lock_guard<std::mutex> l(g_mx);
        if ((int)(now - g_nextCheck) >= 0) { g_nextCheck = now + 1000; forgetGoneLocked(true); }
        for (const Rec& r : g_recs) top = (std::max)(top, level(r.at));
        n = (int)g_recs.size();
    }
    if (g_busy.load()) std::snprintf(snap.heatStatus, sizeof snap.heatStatus, "Looking for the police records...");
    else if (n) std::snprintf(snap.heatStatus, sizeof snap.heatStatus, "Heat level %d (%d police record%s known)", top, n, n == 1 ? "" : "s");
    else std::snprintf(snap.heatStatus, sizeof snap.heatStatus, "No heat known (Clear Heat searches)");
}

void shutdown() {
    g_abort = true;
    if (g_worker.joinable()) g_worker.join();
    std::lock_guard<std::mutex> l(g_mx);
    const bool on[3] = { true, true, true };
    applyIconsLocked(on);   // hidden icons back (only where still erased)
    g_recs.clear();
}
} // namespace heat

// ============================================================================================
//  Game First Person
// ============================================================================================
namespace fp {
constexpr uint64_t kCallSite = 0x04224457;   // call rel32 -> view-mode switch, rcx = the component
constexpr uint64_t kSwitchRva = 0x00AA00F0;
constexpr uint64_t kVtableRva = 0x065B7D70;
constexpr uint64_t kUpdateRva = 0x042240E0;  // vtable slot 5
constexpr uint64_t kModeOff = 0x98, kRequestOff = 0xA8;
constexpr int kFirst = 2, kThird = 0;
struct Sig { uint64_t rva; uint8_t n; uint8_t b[24]; };
const Sig kSigs[] = {
    { kCallSite - 3, 11, { 0x48, 0x89, 0xF1, 0xE8, 0x94, 0xBC, 0x87, 0xFC, 0x48, 0x89, 0xF1 } },
    { kSwitchRva, 22, { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0x8B, 0x89, 0xA4, 0x00, 0x00, 0x00,
                        0x8B, 0x9E, 0xA8, 0x00, 0x00, 0x00 } },
    { kSwitchRva + 0x41, 7, { 0x83, 0xBE, 0x98, 0x00, 0x00, 0x00, 0x02 } },
};

bool g_on = false;
bool g_applied = false;
int g_saved = -1;
bool g_restoring = false;
DWORD g_restoreBy = 0;
std::string g_why;
int g_state = 0;
bool g_faulted = false;
DWORD g_waitSince = 0, g_nextVerify = 0;
bool g_warnedWait = false;
uint64_t g_base = 0;
uint8_t* g_stub = nullptr;   // never freed: a game thread inside it can never fall into freed memory
int32_t g_origRel = 0;
bool g_patched = false;
uint64_t g_comp = 0;

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = R::gameBase();
    if (!buildIs1021()) { g_why = "needs game build 1.0.2.1"; return false; }
    for (const Sig& s : kSigs) {
        uint8_t now[24] = {};
        if (!peek(g_base + s.rva, now, s.n) || std::memcmp(now, s.b, s.n) != 0) {
            g_why = s.rva == kCallSite - 3 ? "another mod already changed the game's camera call (a first-person plugin?)"
                                           : "the game's camera code isn't the expected one";
            SL::event("FPVIEW", "locked: the bytes at RVA %08X don't match", uint32_t(s.rva));
            return false;
        }
    }
    uint64_t slot5 = 0;
    if (!peek(g_base + kVtableRva + 5 * 8, &slot5, 8) || slot5 != g_base + kUpdateRva) {
        g_why = "the camera class isn't where it was expected";
        SL::event("FPVIEW", "locked: vtable slot 5 is %llX", (unsigned long long)slot5);
        return false;
    }
    if (!peek(g_base + kCallSite + 1, &g_origRel, 4)) { g_why = "the game image can't be read"; return false; }
    g_state = 1;
    SL::event("FPVIEW", "bound (image %llX)", (unsigned long long)g_base);
    return true;
}
uint8_t* allocNear(uint64_t at) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    const uint64_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const uint64_t lo = at > 0x7FF00000ull ? at - 0x7FF00000ull : gran, hi = at + 0x7FF00000ull;
    for (uint64_t d = gran; d < 0x7FF00000ull; d += gran)
        for (int sgn = 0; sgn < 2; ++sgn) {
            const uint64_t a = sgn ? ((at + d) & ~(gran - 1)) : ((at - d) & ~(gran - 1));
            if (a < lo || a > hi) continue;
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof(mi)) || mi.State != MEM_FREE) continue;
            void* p = VirtualAlloc(reinterpret_cast<void*>(a), 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return static_cast<uint8_t*>(p);
        }
    return nullptr;
}
// mov [rip+0x39], rcx (slot at +0x40) ; jmp [rip+0] ; dq switch
bool buildStub() {
    if (g_stub) return true;
    g_stub = allocNear(g_base + kCallSite);
    if (!g_stub) return false;
    static const uint8_t code[] = { 0x48, 0x89, 0x0D, 0x39, 0x00, 0x00, 0x00, 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    std::memcpy(g_stub, code, sizeof code);
    const uint64_t target = g_base + kSwitchRva;
    std::memcpy(g_stub + sizeof code, &target, 8);
    std::memset(g_stub + 0x40, 0, 8);
    FlushInstructionCache(GetCurrentProcess(), g_stub, 0x48);
    return true;
}
volatile uint64_t* slotPtr() { return reinterpret_cast<volatile uint64_t*>(g_stub + 0x40); }
bool storeRel(void* at, int32_t rel) {
    __try {
        *static_cast<volatile int32_t*>(at) = rel;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool writeRel(int32_t rel) {
    void* at = reinterpret_cast<void*>(g_base + kCallSite + 1);
    DWORD old = 0;
    if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    const bool ok = storeRel(at, rel);
    DWORD tmp = 0;
    VirtualProtect(at, 4, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), at, 4);
    return ok;
}
bool arm() {
    if (g_patched) return true;
    if (!buildStub()) { g_why = "no memory near the game for the catch stub"; return false; }
    const int64_t rel = int64_t(reinterpret_cast<uint64_t>(g_stub)) - int64_t(g_base + kCallSite + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) { g_why = "the catch stub is out of reach"; return false; }
    *slotPtr() = 0;
    if (!writeRel(int32_t(rel))) { g_why = "the game's code can't be changed"; return false; }
    g_patched = true;
    return true;
}
void disarm() {
    if (!g_patched) return;
    if (writeRel(g_origRel)) g_patched = false;
    if (g_patched) SL::event("FPVIEW", "call site restore FAILED");
}
bool isComponent(uint64_t c) { uint64_t vt = 0; return c > 0x10000 && peek(c, &vt, 8) && vt == g_base + kVtableRva; }
bool readInt(uint64_t a, int* v) { return peek(a, v, 4); }
bool writeIntSeh(uint64_t a, int v) {
    __try {
        *reinterpret_cast<volatile int*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void fault(const char* what) {
    g_faulted = true;
    g_on = false;
    g_applied = false;
    g_comp = 0;
    disarm();
    g_why = "a game memory access failed; Game First Person is off until you restart";
    SL::event("FPVIEW", "fault (%s): switched off for the session", what);
    pushToast("Game First Person: " + g_why);
}
int mode() { int m = -1; if (g_comp && readInt(g_comp + kModeOff, &m)) return m; return -1; }
void adopt(uint64_t c) {
    g_comp = c;
    g_applied = false;
    g_restoring = false;
    int req = -1;
    readInt(c + kRequestOff, &req);
    g_saved = req == kFirst ? -1 : req;
    g_warnedWait = false;
    SL::event("FPVIEW", "camera component %llX (mode %d, request %d)", (unsigned long long)c, mode(), req);
}
uint64_t component(DWORD now) {
    if (g_comp && !isComponent(g_comp)) { g_comp = 0; g_applied = false; g_restoring = false; }
    if (g_patched) {
        const uint64_t c = *slotPtr();
        if (c && isComponent(c)) {
            disarm();
            g_nextVerify = now + 3000;
            if (c != g_comp) adopt(c);
        } else if (!g_comp && !g_warnedWait && now - g_waitSince > 5000) {
            g_warnedWait = true;
            SL::event("FPVIEW", "the camera update hasn't run for 5 s (pause menu, loading, cutscene?), still waiting");
        }
    } else if (!g_comp || (int)(now - g_nextVerify) >= 0) {
        if (arm()) g_waitSince = now;
        else if (!g_comp) {
            g_on = false;
            SL::event("FPVIEW", "can't catch the camera: %s", g_why.c_str());
            pushToast("Game First Person: not available: " + g_why);
        } else g_nextVerify = now + 30000;
    }
    return g_comp;
}
void putBack(DWORD now) {
    if (!g_applied || !g_comp) { g_applied = false; return; }
    g_applied = false;
    int cur = 0;
    if (!readInt(g_comp + kRequestOff, &cur)) return fault("read request");
    if (cur != kFirst) return;
    const int to = g_saved >= 0 && g_saved != kFirst ? g_saved : kThird;
    if (!writeIntSeh(g_comp + kRequestOff, to)) return fault("restore request");
    g_restoring = to != g_saved;
    g_restoreBy = now + 2000;
}
void finishRestore(DWORD now) {
    if (!g_restoring) return;
    if (!g_comp || !isComponent(g_comp)) { g_restoring = false; return; }
    int m = 0, req = 0;
    if (!readInt(g_comp + kModeOff, &m) || !readInt(g_comp + kRequestOff, &req)) return fault("read mode");
    if (m == kFirst && (int)(now - g_restoreBy) < 0) return;
    if (req == kThird && g_saved >= 0 && g_saved != kThird && !writeIntSeh(g_comp + kRequestOff, g_saved)) return fault("write request");
    g_restoring = false;
}

// Force Third Person: the menu's first-person options off, the game's first-person natives told no, and the camera
// component's requested view set to third person for 4 s (caught first if the menu hasn't seen it yet).
DWORD g_forceUntil = 0;
int g_forceWrites = 0;
void forceThird() { g_forceUntil = GetTickCount() + 4000; g_forceWrites = 0; }
void forceFrame(ShadesState& s, DWORD now) {
    if (s.fpGameView) { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.fpGameView = false; }
    s.fpGameView = false;
    if (g_on) { g_on = false; disarm(); }
    g_applied = false;
    g_restoring = false;
    N::CAMERA::SET_FIRST_PERSON_VIEW(false);
    N::CAMERA::_FORCE_FIRST_PERSON_VIEW_WITH_ANGLES(false, 0.f, 0.f);
    if (!g_faulted && check()) {
        if (g_comp && !isComponent(g_comp)) g_comp = 0;
        if (!g_comp) {
            if (g_patched) {
                const uint64_t c = *slotPtr();
                if (c && isComponent(c)) { disarm(); adopt(c); }
            } else arm();
        }
        if (g_comp) {
            int req = 0, m = 0;
            if (readInt(g_comp + kRequestOff, &req) && readInt(g_comp + kModeOff, &m) && (req != kThird || m == kFirst)) {
                if (!writeIntSeh(g_comp + kRequestOff, kThird)) { fault("force third person"); g_forceUntil = 0; return; }
                ++g_forceWrites;
            }
        }
    }
    if ((int)(now - g_forceUntil) < 0) return;
    g_forceUntil = 0;
    if (g_patched) disarm();
    g_saved = kThird;
    const int m = mode();
    SL::event("FPVIEW", "force third person: camera mode %d after %d write(s)%s", m, g_forceWrites, g_comp ? "" : " (camera component not caught: natives only)");
    pushToast(m == kFirst ? "Force Third Person: the camera is still in first person (a mission or another mod may hold it). Try once more, or press the game's view button"
                          : "Third person");
}

void tick(ShadesState& s, HudSnapshot& snap, Ped player) {
    const DWORD now = GetTickCount();
    if (g_forceUntil) { forceFrame(s, now); std::snprintf(snap.fpStatus, sizeof snap.fpStatus, "Forcing third person..."); return; }
    if (s.fpGameView != g_on) {
        if (s.fpGameView && (g_faulted || !check())) {
            s.fpGameView = false;
            { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.fpGameView = false; }   // or this toast (and its log line) repeats every frame
            pushToast("Game First Person: not available: " + g_why);
        } else {
            g_on = s.fpGameView;
            if (!g_on) { putBack(now); disarm(); }
            pushToast(g_on ? "Game First Person on" : "Game First Person off");
        }
    }
    if (g_faulted) { if (s.fpGameView) { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.fpGameView = false; } s.fpGameView = false; std::snprintf(snap.fpStatus, sizeof snap.fpStatus, "Off (fault: restart the game)"); return; }
    finishRestore(now);
    if (!g_on) {
        std::snprintf(snap.fpStatus, sizeof snap.fpStatus, g_state < 0 ? "Not available: %s" : "Off", g_why.c_str());
        return;
    }
    const uint64_t c = component(now);
    if (!g_on) { s.fpGameView = false; { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.fpGameView = false; } return; }
    if (!c) { std::snprintf(snap.fpStatus, sizeof snap.fpStatus, "Finding the camera..."); return; }
    const bool paused = s.freeCamEnabled || s.noclip || (!s.fpInVehicles && N::PED::IS_PED_IN_ANY_VEHICLE(player));
    if (paused) {
        putBack(now);
        std::snprintf(snap.fpStatus, sizeof snap.fpStatus, s.freeCamEnabled || s.noclip ? "Paused (free camera / noclip)" : "Paused (in a vehicle)");
        return;
    }
    g_restoring = false;
    int req = 0;
    if (!readInt(c + kRequestOff, &req)) return fault("read request");
    if (req != kFirst) {
        if (!g_applied) g_saved = req >= 0 && req <= 8 ? req : -1;
        if (!writeIntSeh(c + kRequestOff, kFirst)) return fault("write request");
    }
    g_applied = true;
    std::snprintf(snap.fpStatus, sizeof snap.fpStatus, mode() == kFirst ? "First person (the game's own view)" : "Switching...");
}
void shutdown() {
    if (g_state > 0 && !g_faulted) {
        putBack(0);
        g_restoring = false;
        disarm();
    }
    g_on = false;
}
} // namespace fp

// ============================================================================================
//  Fight Like Your Character
// ============================================================================================
namespace fight {
constexpr uint64_t kGetBrawl = 0xBBA013AE1394A641ull, kSetBrawl = 0xD7732A927457C33Bull;
constexpr uint64_t kGetPersonality = 0x4507736D2852C381ull, kSetPersonality = 0xF8EFA055DB37D109ull;
constexpr uint64_t kGetHome = 0xE84E1C71BD022F0Full, kSetHome = 0xAE786617524C0DF9ull;
constexpr uint64_t kGetRank = 0xD6FBF21F5B371DC1ull, kSetBaseRank = 0xA2B82B1AA25ED1FDull;
constexpr uint64_t kSetHealthConfig = 0xFC4BC5C80947D031ull;
constexpr uint64_t kSetMaxHealth = 0x7A68274AE9918309ull;
constexpr uint64_t kDefaultUnarmed = 0x12D191DEF700EF66ull;
constexpr int kFlags = 1116;
constexpr int kBlockers[] = { 25 /*DisableMelee*/, 131 /*DisableGrappleByPlayer*/, 197 /*BlockWeaponSwitching*/, 724 /*DisablePlayerLockon*/ };
constexpr int kRanks[] = { 0, 1, 2, 3, 19, 20, 24, 25, 26, 27, 29, 30, 31, 32, 33, 35 };
constexpr int kRankCount = int(sizeof(kRanks) / sizeof(kRanks[0]));
constexpr uint32_t kPlayerHealthConfig = 0xBACA8EF9u;   // joaat("health_sp_player")

std::atomic<bool> g_on{ true }, g_copyFlags{ false };
template <class T, class... A> T call(uint64_t h, A... a) {
    if (!shviIsNativeAvailable(h)) return T{};
    return shvi::invoke<T>(h, a...);
}
template <class... A> void callv(uint64_t h, A... a) { if (shviIsNativeAvailable(h)) shvi::invoke<void>(h, a...); }

struct Own { uint32_t group = 0, home = 0, personality = 0, brawl = 0; int maxHealth = 0; int ranks[kRankCount] = {}; bool blocked[4] = {}; };
Own read(Ped p) {
    Own o;
    o.group = N::PED::GET_PED_RELATIONSHIP_GROUP_HASH(p);
    o.home = (uint32_t)call<int>(kGetHome, p);
    o.personality = (uint32_t)call<int>(kGetPersonality, p);
    o.maxHealth = N::ENTITY::GET_ENTITY_MAX_HEALTH(p);
    o.brawl = (uint32_t)call<int>(kGetBrawl, p);
    for (int i = 0; i < kRankCount; ++i) o.ranks[i] = call<int>(kGetRank, p, kRanks[i]);
    for (int i = 0; i < 4; ++i) o.blocked[i] = N::PED::GET_PED_CONFIG_FLAG(p, kBlockers[i]);
    return o;
}
std::string g_last = "-";
} // namespace fight

// ============================================================================================
//  Animal Controls
// ============================================================================================
namespace animal {
struct AnimalName { std::string name, label; };
std::unordered_map<uint64_t, AnimalName> g_names;
bool g_namesLoaded = false;
void loadNames() {
    if (g_namesLoaded) return;
    g_namesLoaded = true;
    std::ifstream in(asiDir() + "ShadesData\\peds.txt");
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("Animals/", 0) != 0) continue;
        const size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        const size_t bar2 = line.find('|', bar + 1);
        std::string name = line.substr(bar + 1, bar2 == std::string::npos ? std::string::npos : bar2 - bar - 1);
        std::string label = name;
        const size_t nm = line.find("name=");
        if (nm != std::string::npos) label = line.substr(nm + 5);
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = char(c + 32);
        g_names[shades::engine::modelKey(name)] = { name, label };
    }
    SL::event("ANIMAL", "%zu animal names read from ShadesData\\peds.txt", g_names.size());
}

Ped g_ped{};
uint64_t g_model = 0;
bool g_animal = false, g_bird = false, g_water = false, g_dog = false;
int g_size = 1;
std::string g_name, g_label;
DWORD g_nextLook = 0;
Ped g_target{};
DWORD g_attackUntil = 0, g_attackFrom = 0, g_pounceUntil = 0;
bool g_hit = false;
int g_pounceFrames = 0;
float g_pounceSpeed = 0.f;
Vec3 g_biteAt{};
DWORD g_callUntil = 0;
Vec3 g_callAt{};
DWORD g_lastInput = 0, g_stageAt = 0, g_nextBlock = 0;
int g_stage = 0;
Ped g_blocked{};
DWORD g_jumpCheck = 0;
int g_hopFrames = 0;
bool g_flying = false, g_landing = false;
DWORD g_nextFly = 0, g_flyFrom = 0;
WORD g_padPrev = 0;
bool g_keyPrev[4] = {};
bool g_told = false;
bool g_weaponDone = false;

constexpr uint64_t kTaskChargePed = 0x30660C9711C55BEBull;   // (animal, target, 0, TRUE): Kerosene's 4-argument call
constexpr uint64_t kTaskJump = 0xFB1F984EF51BF79Eull;        // (ped, TRUE)
constexpr uint64_t kTaskWarn = 0x8499F169069F0C2Aull;        // TASK_COMBAT_ANIMAL_WARN (animal, target, ms)
constexpr uint64_t kBlockEvents = 0x9268240B607556B2ull;     // SET_BLOCKING_OF_NON_TEMPORARY_EVENTS
constexpr uint64_t kIsJumping = 0xFF5F4068312543A6ull;
constexpr uint64_t kIsDeadOrDying = 0x7736AFC7CCE82124ull;
constexpr WORD kPadA = 0x1000, kPadB = 0x2000, kPadX = 0x4000, kPadLeftThumb = 0x0040;

struct XPad { DWORD packet; WORD buttons; BYTE lt, rt; SHORT lx, ly, rx, ry; };
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, void*);
XInputGetStateFn xinput() {
    static XInputGetStateFn fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        for (const char* dll : { "xinput1_4.dll", "xinput1_3.dll", "xinput9_1_0.dll" })
            if (HMODULE h = LoadLibraryA(dll)) { fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(h, "XInputGetState")); if (fn) break; }
    }
    return fn;
}
bool pad(XPad& p) { const auto fn = xinput(); return fn && fn(0, &p) == 0; }
bool gameFocused() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
bool keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
bool has(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }
float flatDist(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); }
float dist3(Vec3 a, Vec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
float headingTo(Vec3 a, Vec3 b) { return std::atan2(-(b.x - a.x), b.y - a.y); }   // radians, GTA VI's unit
float hspeed(Ped me) { const Vec3 v = N::ENTITY::GET_ENTITY_SPEED_VECTOR(me, false); return std::sqrt(v.x * v.x + v.y * v.y); }
bool deadOrDying(Ped p) { return shviIsNativeAvailable(kIsDeadOrDying) ? shvi::invoke<int>(kIsDeadOrDying, p, true) != 0 : N::ENTITY::IS_ENTITY_DEAD(p); }
bool jumping(Ped p) { return shviIsNativeAvailable(kIsJumping) && shvi::invoke<int>(kIsJumping, p) != 0; }
float toRad(float deg) { return deg * 0.01745329252f; }
bool menuOpen() { return g_menuOpen.load(); }

bool moving() {
    if (!menuOpen() && gameFocused())
        for (int k : { 'W', 'A', 'S', 'D' }) if (keyDown(k)) return true;
    XPad p{};
    return pad(p) && (std::abs(int(p.lx)) > 8000 || std::abs(int(p.ly)) > 8000);
}
uint32_t weaponOf(const std::string& n) {
    if (has(n, "alligator") || has(n, "crocodile") || has(n, "caiman")) return SS::joaat("weapon_alligator");
    if (has(n, "bear")) return SS::joaat("weapon_bear");
    if (has(n, "panther") || has(n, "bobcat") || has(n, "tiger")) return SS::joaat("weapon_cougar");
    if (has(n, "horse")) return SS::joaat("weapon_horse");
    if (has(n, "shark")) return SS::joaat("weapon_shark");
    if (has(n, "snake")) return SS::joaat("weapon_snake");
    return SS::joaat("weapon_animal");
}
float reachOf() { return g_size == 2 ? 3.2f : g_size == 1 ? 2.4f : 1.4f; }
float pounceOf() { return reachOf() + (g_size == 2 ? 4.f : g_size == 1 ? 3.5f : 1.6f); }
int damageOf() { return g_size == 2 ? 90 : g_size == 1 ? 45 : 10; }

void look(Ped me) {
    const uint64_t m = R::getEntityModelHash64(R::resolveEntityPtr(me));
    if (me == g_ped && m == g_model) return;
    loadNames();
    g_ped = me;
    g_model = m;
    const auto it = g_names.find(m);
    g_name = it != g_names.end() ? it->second.name : std::string();
    g_label = it != g_names.end() ? it->second.label : std::string();
    g_animal = N::PED::GET_IS_ANIMAL(me) || it != g_names.end();
    g_bird = g_animal && (N::PED::_GET_IS_BIRD(me) || g_name.rfind("crb_", 0) == 0 || has(g_name, "parrot") || has(g_name, "goose") || has(g_name, "_bat_"));
    if (has(g_name, "chicken") || has(g_name, "dodo") || has(g_name, "peafowl") || has(g_name, "turkey")) g_bird = false;
    g_water = g_animal && (g_name.rfind("crf_", 0) == 0 || has(g_name, "whale") || has(g_name, "dolphin") || has(g_name, "manatee"));
    g_dog = has(g_name, "_dog_");
    static const char* const kLarge[] = { "bear", "panther", "tiger", "alligator", "crocodile", "caiman", "shark", "boar", "cattle",
                                          "horse", "whale", "manatee", "dolphin", "bobcat" };
    static const char* const kSmall[] = { "rat", "mouse", "squirrel", "frog", "toad", "crab", "crawfish", "lobster", "fly_", "tarantula",
                                          "chihuahua", "maltese", "yorkshire", "rabbit", "finch", "sparrow", "chickadee", "robin" };
    g_size = 1;
    for (const char* w : kLarge) if (has(g_name, w)) g_size = 2;
    for (const char* w : kSmall) if (has(g_name, w)) g_size = 0;
    g_flying = g_landing = false;
    g_attackUntil = g_pounceUntil = g_callUntil = 0;
    g_pounceFrames = 0;
    g_stage = 0;
    g_nextBlock = 0;
    g_told = false;
    g_weaponDone = false;
    if (g_animal) SL::event("ANIMAL", "you are %s (%s): bird %d, water %d, size %d", g_name.empty() ? "an animal" : g_name.c_str(),
                            g_label.empty() ? "?" : g_label.c_str(), g_bird, g_water, g_size);
}

Ped pickTarget(Ped me, float reach) {
    const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true);
    const float h = N::ENTITY::GET_ENTITY_HEADING(me);
    const float fx = -std::sin(h), fy = std::cos(h);
    alignas(16) ShviGuid buf[256];
    const int n = shades::engine::pools::getAllPeds(buf, 256);
    Ped best{};
    float bestScore = 1e9f;
    for (int i = 0; i < n; ++i) {
        Ped p(buf[i]);
        if (p == me || !N::ENTITY::DOES_ENTITY_EXIST(p) || deadOrDying(p)) continue;
        const Vec3 o = N::ENTITY::GET_ENTITY_COORDS(p, true);
        const float dx = o.x - at.x, dy = o.y - at.y, d = dist3(o, at);
        if (d > reach) continue;
        const float facing = d > 0.01f ? (dx * fx + dy * fy) / std::sqrt(dx * dx + dy * dy + 1e-6f) : 1.f;
        if (facing < 0.2f && d > reach * 0.5f) continue;
        const float score = d * (facing > 0.5f ? 1.f : 2.f);
        if (score < bestScore) bestScore = score, best = p;
    }
    return best;
}

void hit(Ped me) {
    if (g_hit || !g_target.valid() || !N::ENTITY::DOES_ENTITY_EXIST(g_target)) return;
    const Vec3 a = N::ENTITY::GET_ENTITY_COORDS(me, true), b = N::ENTITY::GET_ENTITY_COORDS(g_target, true);
    if (dist3(a, b) > reachOf()) return;
    g_hit = true;
    N::PED::APPLY_DAMAGE_TO_PED(g_target, damageOf(), 0, me, 0, (int)weaponOf(g_name));
    N::PED::PLAY_PAIN(g_target, 1, 0.f, false);
    const float l = (std::max)(0.1f, flatDist(a, b)), f = g_size == 2 ? 40.f : g_size == 1 ? 18.f : 4.f;
    N::ENTITY::APPLY_FORCE_TO_ENTITY(g_target, 1, Vec3((b.x - a.x) / l * f, (b.y - a.y) / l * f, f * 0.25f), Vec3(0, 0, 0), 0, false, true, true, false, true);
    SL::event("ANIMAL", "%s hit a ped for %d", g_name.c_str(), damageOf());
}
void bite(Ped me, DWORD now) {
    g_pounceUntil = 0;
    g_pounceFrames = 0;
    g_biteAt = N::ENTITY::GET_ENTITY_COORDS(me, true);
    g_attackFrom = now;
    g_attackUntil = now + 700;
    N::ENTITY::SET_ENTITY_HEADING(me, headingTo(g_biteAt, N::ENTITY::GET_ENTITY_COORDS(g_target, true)));
    if (shviIsNativeAvailable(kTaskChargePed)) shvi::invoke<void>(kTaskChargePed, me, g_target, 0, true);
    hit(me);
}
void takeOff(Ped me) {
    if (!g_bird) { pushToast("Only birds fly"); return; }
    if (g_flying) { g_landing = true; g_nextFly = 0; return; }
    g_flying = true;
    g_landing = false;
    g_flyFrom = GetTickCount();
    g_nextFly = 0;
    const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true);
    const float h = N::ENTITY::GET_ENTITY_HEADING(me);
    N::PED::TASK_FLY_TO_COORD(me, 2.f, Vec3(at.x - std::sin(h) * 8.f, at.y + std::cos(h) * 8.f, at.z + 12.f), false, 0);
    SL::event("ANIMAL", "%s takes off", g_name.c_str());
}
void attack(Ped me) {
    if (g_flying || g_attackUntil || g_pounceUntil) return;
    if (g_callUntil) { g_callUntil = 0; FW::CLEAR_PED_TASKS(me); }
    const Ped t = pickTarget(me, pounceOf());
    if (!t.valid()) { N::PED::PLAY_PAIN(me, 2, 0.f, false); return; }
    g_target = t;
    g_hit = false;
    const DWORD now = GetTickCount();
    const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true), to = N::ENTITY::GET_ENTITY_COORDS(t, true);
    const float d = flatDist(at, to);
    if (d <= reachOf()) { bite(me, now); return; }
    N::ENTITY::SET_ENTITY_HEADING(me, headingTo(at, to));
    g_pounceSpeed = (std::max)(3.f, (std::min)(13.f, (d - reachOf() * 0.6f) / 0.6f));
    g_pounceFrames = 3;
    g_attackFrom = now;
    g_pounceUntil = now + 850;
}
void jump(Ped me) {
    if (g_flying) return;
    if (g_bird) { takeOff(me); return; }
    if (N::ENTITY::IS_ENTITY_IN_AIR(me) || N::PED::IS_PED_SWIMMING(me)) return;
    if (shviIsNativeAvailable(kTaskJump)) shvi::invoke<void>(kTaskJump, me, true);
    g_jumpCheck = GetTickCount() + 200;
}
void call(Ped me) {
    if (g_attackUntil || g_pounceUntil) return;
    const Ped t = pickTarget(me, 25.f);
    g_callAt = N::ENTITY::GET_ENTITY_COORDS(me, true);
    if (g_dog) { N::PED::TASK_BARK(me, t.valid() ? t : me, false); g_callUntil = GetTickCount() + 1200; }
    else if (t.valid() && shviIsNativeAvailable(kTaskWarn)) { shvi::invoke<void>(kTaskWarn, me, t, 1500); g_callUntil = GetTickCount() + 1600; }
    else N::PED::PLAY_PAIN(me, 1, 0.f, false);
}
void moveInput(float* fwd, float* up, bool* fast) {
    *fwd = *up = 0.f;
    *fast = false;
    if (!menuOpen() && gameFocused()) {
        *fwd += (keyDown('W') ? 1.f : 0.f) - (keyDown('S') ? 1.f : 0.f);
        *up += (keyDown(VK_SPACE) ? 1.f : 0.f) - (keyDown(VK_CONTROL) ? 1.f : 0.f);
        *fast = keyDown(VK_SHIFT);
    }
    XPad p{};
    if (pad(p)) {
        const float ly = float(p.ly) / 32767.f;
        if (std::fabs(ly) > 0.2f) *fwd += ly;
        *up += float(p.rt) / 255.f - float(p.lt) / 255.f;
        *fast = *fast || (p.buttons & kPadLeftThumb);
    }
    *fwd = (std::max)(-1.f, (std::min)(1.f, *fwd));
    *up = (std::max)(-1.f, (std::min)(1.f, *up));
}
bool groundZ(Vec3 at, float* z) { return N::WORLD::GET_GROUND_Z_FOR_3D_COORD(at, 0, z) != 0; }
void flyStep(Ped me, DWORD now) {
    if ((int)(now - g_nextFly) < 0) return;
    g_nextFly = now + 300;
    float fwd, up;
    bool fast;
    moveInput(&fwd, &up, &fast);
    const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true);
    const Vec3 cam = N::CAMERA::GET_GAMEPLAY_CAM_ROT(2);
    const float yaw = toRad(cam.z), pitch = toRad(cam.x);
    if (g_landing) {
        float gz = at.z - 30.f;
        groundZ(at, &gz);
        if (!N::ENTITY::IS_ENTITY_IN_AIR(me) || at.z - gz < 0.8f || now - g_flyFrom > 8000) {
            g_flying = g_landing = false;
            FW::CLEAR_PED_TASKS(me);
            return;
        }
        N::PED::TASK_FLY_TO_COORD(me, 1.f, Vec3(at.x - std::sin(yaw) * 4.f, at.y + std::cos(yaw) * 4.f, gz), true, 0);
        return;
    }
    const float ahead = fwd > 0.05f ? 30.f * fwd : 3.f;
    Vec3 to(at.x - std::sin(yaw) * std::cos(pitch) * ahead, at.y + std::cos(yaw) * std::cos(pitch) * ahead,
            at.z + (fwd > 0.05f ? std::sin(pitch) * ahead : 0.f) + up * 10.f);
    float gz = 0.f;
    if (groundZ(to, &gz) && to.z < gz + 2.f) to.z = gz + 2.f;
    N::PED::TASK_FLY_TO_COORD(me, fast ? 3.f : 2.f, to, false, 0);
    if (now - g_flyFrom > 1200 && now - g_flyFrom < 1600 && !N::ENTITY::IS_ENTITY_IN_AIR(me)) {
        SL::event("ANIMAL", "%s didn't take off (TASK_FLY_TO_COORD ignored)", g_name.c_str());
        pushToast("The game won't fly this bird: use Noclip to move it through the air");
        g_flying = false;
        FW::CLEAR_PED_TASKS(me);
    }
}
void giveWeapon(Ped me) {
    g_weaponDone = true;
    const uint32_t w = weaponOf(g_name);
    bool got = N::WEAPON::HAS_PED_GOT_WEAPON(me, w, 0, false);
    if (!got) {
        give_weapons::addStoreItem(me, w, 1);
        got = N::WEAPON::HAS_PED_GOT_WEAPON(me, w, 0, false);
    }
    if (got) N::WEAPON::SET_CURRENT_PED_WEAPON(me, w, true, 0, false, false, 0);
    SL::event("ANIMAL", "animal weapon %08X %s", w, got ? "in its paws" : "not taken (the game may not have one for it)");
}

void tick(ShadesState& s, HudSnapshot& snap, Ped me) {
    if (!s.animalControls || !me.valid()) {
        // switched off: give the animal its own reactions back and forget any flight / attack in progress
        if (g_blocked.valid()) {
            if (N::ENTITY::DOES_ENTITY_EXIST(g_blocked) && shviIsNativeAvailable(kBlockEvents)) shvi::invoke<void>(kBlockEvents, g_blocked, false);
            g_blocked = Guid{};
        }
        g_flying = g_landing = false;
        g_attackUntil = g_pounceUntil = 0;
        std::snprintf(snap.animalStatus, sizeof snap.animalStatus, "Off");
        return;
    }
    const DWORD now = GetTickCount();
    if ((int)(now - g_nextLook) >= 0 || me != g_ped) { g_nextLook = now + 500; look(me); }
    if (!g_animal) {
        g_padPrev = 0;
        if (g_blocked.valid() && g_blocked == me && shviIsNativeAvailable(kBlockEvents)) shvi::invoke<void>(kBlockEvents, me, false);
        g_blocked = Guid{};
        std::snprintf(snap.animalStatus, sizeof snap.animalStatus, "not an animal (swap into one in Character Swap)");
        return;
    }
    std::snprintf(snap.animalStatus, sizeof snap.animalStatus, "%s%s%s", g_label.empty() ? "an animal" : g_label.c_str(),
                  g_bird ? (g_flying ? " (flying)" : " (flies)") : g_water ? " (swims)" : "", g_flying ? "" : "");
    if (!g_told) {
        g_told = true;
        if (g_water && !N::ENTITY::IS_ENTITY_IN_WATER(me)) pushToast((g_label.empty() ? std::string("This animal") : g_label) + " lives in the water: it can't get along on land");
        else pushToast(g_bird ? "Animal controls: R attack, Space take off / land, E call (pad B, A, X). In the air: W forward, Space / Ctrl up and down"
                              : "Animal controls: R attack, Space jump, E call (pad B, A, X)");
    }
    if (!g_weaponDone) giveWeapon(me);
    bool att = false, jmp = false, snd = false, land = false;
    const bool focus = !menuOpen() && gameFocused();
    const bool kd[4] = { focus && keyDown('R'), focus && keyDown(VK_SPACE), focus && keyDown('E'), focus && keyDown('X') };
    att = kd[0] && !g_keyPrev[0];
    jmp = kd[1] && !g_keyPrev[1];
    snd = kd[2] && !g_keyPrev[2];
    land = kd[3] && !g_keyPrev[3];
    std::memcpy(g_keyPrev, kd, sizeof g_keyPrev);
    XPad p{};
    if (pad(p)) {
        const WORD down = WORD(p.buttons & ~g_padPrev);
        g_padPrev = p.buttons;
        if (!menuOpen()) {
            if (g_flying && (down & kPadB)) land = true;
            else att = att || (down & kPadB);
            jmp = jmp || (down & kPadA);
            snd = snd || (down & kPadX);
        }
    }
    if (land && g_flying) takeOff(me);
    const bool input = moving();
    const bool busy = g_attackUntil || g_pounceUntil || g_callUntil || g_hopFrames > 0 || g_jumpCheck || g_flying;
    if (input || busy) g_lastInput = now;
    if ((int)(now - g_nextBlock) >= 0 && shviIsNativeAvailable(kBlockEvents)) {
        g_nextBlock = now + 1000;
        shvi::invoke<void>(kBlockEvents, me, true);
        g_blocked = me;
    }
    if (att) attack(me);
    if (jmp && !g_flying && !g_pounceUntil && !g_attackUntil) jump(me);
    if (snd) call(me);
    if (g_pounceUntil) {
        const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true);
        if (!g_target.valid() || !N::ENTITY::DOES_ENTITY_EXIST(g_target)) { g_pounceUntil = 0; g_pounceFrames = 0; }
        else if (g_pounceFrames > 0) {
            const bool first = g_pounceFrames == 3;
            --g_pounceFrames;
            const float h = headingTo(at, N::ENTITY::GET_ENTITY_COORDS(g_target, true));
            const Vec3 v = N::ENTITY::GET_ENTITY_SPEED_VECTOR(me, false);
            N::ENTITY::SET_ENTITY_HEADING(me, h);
            N::ENTITY::SET_ENTITY_VELOCITY(me, Vec3(-std::sin(h) * g_pounceSpeed, std::cos(h) * g_pounceSpeed, first || v.z < 0.5f ? 3.f : v.z));
        } else {
            const float d = flatDist(at, N::ENTITY::GET_ENTITY_COORDS(g_target, true));
            if (d <= reachOf() || ((int)(now - g_pounceUntil) >= 0 && d <= reachOf() + 0.8f)) bite(me, now);
            else if ((int)(now - g_pounceUntil) >= 0) g_pounceUntil = 0;
        }
    }
    if (g_attackUntil) {
        hit(me);
        const float moved = flatDist(N::ENTITY::GET_ENTITY_COORDS(me, true), g_biteAt);
        if ((int)(now - g_attackUntil) >= 0 || !N::ENTITY::DOES_ENTITY_EXIST(g_target) || (input && now - g_attackFrom > 150) || moved > 1.2f) {
            g_attackUntil = 0;
            FW::CLEAR_PED_TASKS(me);
        }
    }
    if (g_callUntil && ((int)(now - g_callUntil) >= 0 || input || flatDist(N::ENTITY::GET_ENTITY_COORDS(me, true), g_callAt) > 0.8f)) {
        g_callUntil = 0;
        FW::CLEAR_PED_TASKS(me);
    }
    const float sp = hspeed(me);
    if (input || sp < 0.6f) g_stage = 0;
    else if (!busy && now - g_lastInput > 600 && sp > 1.0f && !N::ENTITY::IS_ENTITY_IN_AIR(me) && !N::PED::IS_PED_RAGDOLL(me) && !jumping(me)) {
        if (g_stage == 0) { FW::CLEAR_PED_TASKS(me); g_stage = 1; g_stageAt = now; }
        else if (now - g_stageAt > 600 && !(g_water && N::PED::IS_PED_SWIMMING(me))) { FW::CLEAR_PED_TASKS_IMMEDIATELY(me); g_stage = 2; g_stageAt = now; }
    }
    if (g_jumpCheck && (int)(now - g_jumpCheck) >= 0) {
        g_jumpCheck = 0;
        if (!N::ENTITY::IS_ENTITY_IN_AIR(me) && !jumping(me)) g_hopFrames = 3;
    }
    if (g_hopFrames > 0) {
        --g_hopFrames;
        const Vec3 v = N::ENTITY::GET_ENTITY_SPEED_VECTOR(me, false);
        const float upV = g_size == 2 ? 4.5f : g_size == 1 ? 5.0f : 3.5f;
        N::ENTITY::SET_ENTITY_VELOCITY(me, Vec3(v.x * 1.1f, v.y * 1.1f, upV));
    }
    if (g_flying) flyStep(me, now);
}
} // namespace animal

} // namespace

// ============================================================================================
//  Public
// ============================================================================================
void heatTick(ShadesState& s, HudSnapshot& snap) { heat::tick(s, snap); }
void firstPersonTick(ShadesState& s, HudSnapshot& snap, Ped player) {
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;
    fp::tick(s, snap, player);
}
void animalsTick(ShadesState& s, HudSnapshot& snap, Ped player) {
    fight::g_on = s.fightAsCharacter;
    fight::g_copyFlags = s.fightCopyFlags;
    std::snprintf(snap.fightStatus, sizeof snap.fightStatus, "%s", fight::g_last.c_str());
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;
    animal::tick(s, snap, player);
}

FighterSnapshot captureFighter(Ped you) {
    FighterSnapshot s;
    if (!fight::g_on.load() || !you.valid() || !N::ENTITY::DOES_ENTITY_EXIST(you)) return s;
    const fight::Own o = fight::read(you);
    s.valid = true;
    s.from = you;
    s.group = o.group;
    s.home = o.home;
    s.personality = o.personality;
    s.maxHealth = o.maxHealth;
    s.brawl = o.brawl;
    for (int i = 0; i < fight::kRankCount; ++i) s.ranks[i] = o.ranks[i];
    s.health = N::ENTITY::GET_ENTITY_HEALTH(you);
    for (const auto& e : shades::data::kGiveWeapons)
        if (N::WEAPON::HAS_PED_GOT_WEAPON(you, e.item, 0, false)) s.weapons.push_back(e.item);
    return s;
}

void applyFighter(Ped np, const FighterSnapshot& s) {
    using namespace fight;
    if (!g_on.load() || !s.valid || !np.valid() || !N::ENTITY::DOES_ENTITY_EXIST(np)) return;
    const bool isAnimal = N::PED::GET_IS_ANIMAL(np);
    const Own before = read(np);
    if (s.group) N::PED::SET_PED_RELATIONSHIP_GROUP_HASH(np, s.group);
    if (s.home) callv(kSetHome, np, s.home);
    if (s.personality) callv(kSetPersonality, np, s.personality);
    if (s.brawl && !isAnimal) callv(kSetBrawl, np, s.brawl);
    for (int i = 0; i < kRankCount; ++i)
        if (s.ranks[i] > 0 && s.ranks[i] != before.ranks[i]) callv(kSetBaseRank, np, kRanks[i], s.ranks[i]);
    if (!isAnimal) callv(kSetHealthConfig, np, kPlayerHealthConfig);
    std::string cleared;
    for (int i = 0; i < 4; ++i)
        if (before.blocked[i]) {
            N::PED::SET_PED_CONFIG_FLAG(np, kBlockers[i], false);
            cleared += (cleared.empty() ? "" : " ") + std::to_string(kBlockers[i]);
        }
    int maxH = before.maxHealth;
    if (s.maxHealth > maxH) { callv(kSetMaxHealth, np, s.maxHealth); maxH = s.maxHealth; }
    if (s.health > 0) N::ENTITY::SET_ENTITY_HEALTH(np, (std::min)((std::max)(s.health, N::ENTITY::GET_ENTITY_HEALTH(np)), maxH));
    int given = 0;
    if (!isAnimal) {
        for (uint32_t w : s.weapons)
            if (!N::WEAPON::HAS_PED_GOT_WEAPON(np, w, 0, false) && give_weapons::addStoreItem(np, w, 60) == 0) ++given;
        const uint32_t fists = (uint32_t)call<int>(kDefaultUnarmed, np);
        if (fists) N::WEAPON::SET_CURRENT_PED_WEAPON(np, fists, true, 0, false, false, 0);
    }
    std::string flags;
    int copied = 0;
    if (s.from.valid() && s.from != np && N::ENTITY::DOES_ENTITY_EXIST(s.from)) {
        for (int f = 0; f < kFlags; ++f) {
            const bool a = N::PED::GET_PED_CONFIG_FLAG(s.from, f), b = N::PED::GET_PED_CONFIG_FLAG(np, f);
            if (a == b) continue;
            if (flags.size() < 1500) flags += (flags.empty() ? "" : " ") + std::to_string(f) + "=" + (a ? "1" : "0");
            if (g_copyFlags.load()) { N::PED::SET_PED_CONFIG_FLAG(np, f, a); ++copied; }
        }
    }
    const Own after = read(np);
    SL::event("FIGHTAS", "%s ped: side %08X -> %08X (yours %08X), personality %08X -> %08X, brawling style %08X -> %08X (yours %08X), melee stamina %d -> %d "
              "(yours %d), max health %d -> %d, blocking flags cleared [%s], %d of %zu weapons given",
              isAnimal ? "animal" : "new", before.group, after.group, s.group, before.personality, after.personality, before.brawl, after.brawl, s.brawl,
              before.ranks[2], after.ranks[2], s.ranks[2], before.maxHealth, after.maxHealth, cleared.c_str(), given, s.weapons.size());
    SL::event("FIGHTAS", "config flags that differ from the ped you were [%s]%s", flags.c_str(),
              g_copyFlags.load() ? (": " + std::to_string(copied) + " copied (Copy Flags)").c_str() : "");
    char b[160];
    std::snprintf(b, sizeof b, "Last swap: moves %s, side %s, %d weapon%s given, %d blocking flag%s cleared", after.brawl == s.brawl || isAnimal ? "yours" : "NOT taken",
                  after.group == s.group ? "yours" : "NOT taken", given, given == 1 ? "" : "s", (int)std::count(cleared.begin(), cleared.end(), ' ') + (cleared.empty() ? 0 : 1),
                  cleared.empty() || cleared.find(' ') == std::string::npos ? "" : "s");
    g_last = b;
}

bool handleAction(ActionId act, ShadesState& s, Ped player) {
    switch (act) {
        case ActionId::HeatClearRecords: {
            if (!buildIs1021()) { pushToast("Heat: needs game build 1.0.2.1"); return true; }
            const bool w[3] = { s.heatFaceIcon, s.heatOutfitIcon, s.heatCarIcon };
            if (heat::start(1, w)) pushToast("Clearing the heat: looking for the police records...");
            return true;
        }
        case ActionId::HeatClearIdentification:
            s.heatFaceIcon = s.heatOutfitIcon = s.heatCarIcon = false;   // heat::tick applies them
            { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.heatFaceIcon = shades::g_state.heatOutfitIcon = shades::g_state.heatCarIcon = false; }
            return true;
        case ActionId::ForceThirdPerson:
            s.forceFirstPerson = false;
            s.fpGameView = false;
            { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.forceFirstPerson = false; shades::g_state.fpGameView = false; }
            fp::forceThird();
            pushToast("Forcing third person...");
            return true;
        case ActionId::FightCheck: {
            shades::engine::ScriptCtxGuard ctx;
            if (!ctx.active()) return true;
            const fight::Own o = fight::read(player);
            char b[200];
            std::snprintf(b, sizeof b, "You: side %08X, brawling style %08X, personality %08X, melee stamina %d, max health %d, melee blocked %s",
                          o.group, o.brawl, o.personality, o.ranks[2], o.maxHealth, o.blocked[0] ? "YES" : "no");
            SL::event("FIGHTAS", "%s", b);
            pushToast(b);
            return true;
        }
        case ActionId::AnimalAttack: case ActionId::AnimalJump: case ActionId::AnimalCall: case ActionId::AnimalTakeOff: {
            shades::engine::ScriptCtxGuard ctx;
            if (!ctx.active()) return true;
            animal::look(player);
            if (!animal::g_animal) { pushToast("Become an animal first (Character Swap)"); return true; }
            if (act == ActionId::AnimalAttack) animal::attack(player);
            else if (act == ActionId::AnimalJump) animal::jump(player);
            else if (act == ActionId::AnimalCall) animal::call(player);
            else animal::takeOff(player);
            return true;
        }
        default:
            return false;
    }
}

void shutdown() {
    heat::shutdown();
    fp::shutdown();
}

} // namespace shades::features::player_plus
