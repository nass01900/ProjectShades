#include "features/water_place_fx.h"
#include "engine/feature_guard.h"
#include "engine/inline_hook.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/sig_scan.h"
#include "natives.h"
#include "features/spawner_fx.h"
#include "data/extra_natives.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace shvi;
namespace N  = shvi::natives;
namespace E  = shades::engine;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
namespace X  = shades::xnat;

namespace shades::features::water_place {

namespace {

// ---- Water layout (reverse engineered from game_scarlett_master.exe 1.0.2.1) ---------------------------------
// The water manager (0xC170 bytes) starts with an atArray of water quads: +0 pointer, +8 u16 count, +0xA u16
// capacity (its destructor only frees the list when capacity != 0). Each quad is 0x2C bytes:
//   +0 i16 minX, +2 minY, +4 maxX, +6 maxY | +8 u8[8] corner values (x/255) | +0x10 f32 slope, +0x14 f32 offset
//   (diagonal cut, only used when the shape byte is set) | +0x18 f32 surface height | +0x1C u8 shape: 0 = full
//   rectangle, 1..4 = triangle cut along y = slope*x + offset | +0x29 u8 flags: 0x02 = water only counts within
//   6 m below the surface (limited depth), 0x04 = reported back to the caller.
// At +0x138 sits a 60 x 68 grid of 512 m tiles (12 bytes each: f32 zMin, f32 zMax, i16 count, i16 first quad).
// Rendering and water queries walk the tiles, so a tile pointed at extra quads gets real water.
// Every height the game uses is (global sea-level offset at 0x0A91D744) + (quad height).
//
// Swimming and buoyancy: the ped / vehicle buoyancy update (0x0084DF40) and GET_WATER_HEIGHT both go through the
// water query (0x000B47E0 -> 0x0520F1A0 -> 0x00355070), which walks the tile's quads IN ORDER and stops at the first
// quad whose rectangle holds the point (0x055B30D0). So every tile we change is written highest water first (our
// quads and the game's own): the lookup then always answers with the highest surface at that spot, the one you are
// actually in. A placed surface that moves past another height in its tiles triggers a rebuild to keep that true.
//
// Waves: wave height is NOT stored in the quads. The physics wave offset (0x005F2720 -> 0x053E4C60 -> 0x007EF9A0 ->
// 0x051DCFF0) multiplies the ocean wave field by a strength worked out per x/y from baked world maps: 0x051DE9B0
// samples them through the world-to-map transform kept right after the sea-level offset (0x0A91D74C..0x0A91D758),
// and 0x051DE780 turns the samples into the strength; when it is 0 there are no waves. Neither the quad nor the sea
// level is an input. Over land those maps say "no sea", so water placed there is flat (2026-12-10 probe: the pool's
// GET_WATER_HEIGHT equalled its no-waves height), and the drawn waves follow the same maps. The real wave control is
// the ocean's sea state (Beaufort 0..12, the game's setter 0x04AA5B40), exposed in the menu as Ocean Wave Strength.
// "Swell" here is our own effect: the whole placed surface slowly rises and falls.
//
// World Flood: one quad per 512 m tile within a radius, moving with the player. The global sea level is left alone:
// the first version lifted the sea +33 m and put quads on all 4080 tiles, and the game crashed 4 s later in its main
// update (GAME+0x89DCEE, a corrupt index 0x801C in a list it walks; called from a virtual of the object at 0x076AF4E0).
// Cause (found 2026-12-11): the draw's per-quad bit arrays only hold 7240 quads, so bits for our slots were ORed into
// that very object; see "per-quad draw bits" below for the fix. The flood still changes as little as possible.
//
// "Water disappears sometimes": every 0.5 s the tile table is compared with what we wrote. A tile the game rewrote
// is taken as its new original and our water is put back on top of it.
//
// Wave Surface: the visible waves near the camera come from a GPU pass we cannot reach (see the shared notes), but
// one map model draws animated wave water wherever it is put: building archetype 0x830C9B7A (key 0xB8AA5684CB4F4EFD,
// a 158.9 x 37.2 x 6.3 m slab from Ocean Beach, Vice Beach; found by the user with the Buildings catalog, waves
// confirmed 490 m up inland). Copies of it are spawned through the spawner's scene queue over placed water, scaled
// to fit, frozen, without collision, kWaveLift above the flat surface. It is only a look: swimming still uses the
// flat quads under it. 2026-12-11: the first copies (level with the flat water, 0.25 high) were not seen in game.
constexpr uintptr_t kMgrGlobal  = 0x092DB3B0;
constexpr size_t    kQuad       = 0x2C;
constexpr size_t    kQuadSlope  = 0x10;
constexpr size_t    kQuadOffset = 0x14;
constexpr size_t    kQuadHeight = 0x18;
constexpr size_t    kQuadShape  = 0x1C;
constexpr size_t    kQuadFlags  = 0x29;
constexpr uint8_t   kFlagLimitedDepth = 0x02;
constexpr size_t    kSideTable  = 0xC158;   // per-quad render slot table (rivers' flow maps; sea quads read -1)
constexpr size_t    kTilesOff   = 0x138;
constexpr size_t    kTileSize   = 12;
constexpr int       kCols = 60, kRows = 68, kTileCount = kCols * kRows;
constexpr int       kTileM = 512, kOrgX = -19456, kOrgY = -17408;
constexpr int       kMapX1 = kOrgX + kCols * kTileM, kMapY1 = kOrgY + kRows * kTileM;
constexpr int       kExtra    = 12600;  // slots per half of our list (the game's own quads in changed tiles are copied too)
constexpr int       kMaxPools = 16;
constexpr DWORD     kBuildGapMs = 150;  // a half the game may still read is reused only after this
constexpr DWORD     kWatchMs    = 500;
constexpr float     kFloodFollowM = 256.0f;
constexpr float     kFloodMinR = 300.0f, kFloodMaxR = 3000.0f;
constexpr float     kPi = 3.14159265f;

struct Sig { uintptr_t rva; uint8_t b[9]; uint8_t n; };
constexpr Sig kSigs[] = {
    { 0x0547EA26, { 0x48, 0x8B, 0x05, 0x83, 0xC9, 0xE5, 0x03 }, 7 },               // mov rax,[water manager]
    { 0x0547EA39, { 0x0F, 0xB7, 0x50, 0x08 }, 4 },                                  // movzx edx, word [rax+8]
    { 0x055B307A, { 0x8D, 0x88, 0x00, 0x8C, 0x0D, 0x03 }, 6 },                      // tile x = floor(x/512)+38
    { 0x055B308D, { 0x05, 0x60, 0x79, 0xFE, 0xFF }, 5 },
    { 0x055B30AA, { 0x8D, 0x88, 0x00, 0x84, 0x0D, 0x03 }, 6 },                      // tile y = floor(y/512)+34
    { 0x04E600F1, { 0x4C, 0x0F, 0xBF, 0xAC, 0x88, 0x40, 0x01, 0x00, 0x00 }, 9 },    // tile count at +0x140
    { 0x00B746F0, { 0xC5, 0xFA, 0x58, 0x44, 0x11, 0x18 }, 6 },                      // quad height at +0x18
    { 0x00355331, { 0x0F, 0xBF, 0xAC, 0x83, 0x40, 0x01, 0x00, 0x00 }, 8 },          // query: tile count...
    { 0x0035533D, { 0x44, 0x0F, 0xBF, 0xB4, 0x83, 0x42, 0x01, 0x00, 0x00 }, 9 },    // ...and first quad, in order
    { 0x055B3138, { 0x8A, 0x41, 0x1C }, 3 },                                        // quad test: shape at +0x1C
    { 0x055B31D5, { 0x8A, 0x51, 0x29, 0x80, 0xE2, 0x02 }, 6 },                      // limited depth = +0x29 & 2
    { 0x055B3122, { 0xC5, 0xFA, 0x10, 0x05, 0x1A, 0xA6, 0x36, 0x05 }, 8 },          // quad test: [0x0A91D744] + height
    { 0x04E93A91, { 0x48, 0x8B, 0x92, 0x58, 0xC1, 0x00, 0x00 }, 7 },                // render slot table +0xC158
    { 0x04E93A9B, { 0x44, 0x0F, 0xB7, 0x42 }, 4 },                                  // its count, bounds-checked
};

struct Quad { uint8_t b[kQuad]; };
struct Rect { int x0, y0, x1, y1; };

// Where one placed surface (a pool or the flood) lives in the live half, and what its tiles already allow.
struct Placed {
    std::vector<int> idx;      // slots holding its quads
    std::vector<int> tiles;    // tiles it touches
    bool  has = false;
    float written = 0.0f;      // quad height last written (swell included)
    float zrLo = 0.0f, zrHi = 0.0f;           // height range its tiles' zMin/zMax already cover
    float orderLo = -1e9f, orderHi = 1e9f;    // base height range that keeps the tile order valid
    void reset() { idx.clear(); tiles.clear(); has = false; orderLo = -1e9f; orderHi = 1e9f; }
};

struct Pool {
    int   id = 0;              // stable id for its wave surface copies
    float cx = 0, cy = 0, hx = 20, hy = 20;
    bool  round = false;
    float z = 0, startZ = 0;   // world surface height now / when placed
    Quad  tmpl{};
    Placed live;
};

struct Flood {
    bool  on = false;
    float level = 0.0f, startLevel = 0.0f;   // world surface height now / when started
    float cx = 0.0f, cy = 0.0f, radius = 1200.0f;
    Quad  tmpl{};
    Placed live;
};

using TileBytes = std::array<uint8_t, kTileSize>;

std::vector<Pool>        g_pools;
Flood                    g_flood;
std::map<int, TileBytes> g_orig;      // every tile we changed -> the game's own entry
std::map<int, uint32_t>  g_written;   // tile -> count|first we last wrote

uintptr_t g_base = 0, g_mgr = 0, g_origQuads = 0;
uint16_t  g_origCount = 0, g_origCap = 0;
int       g_listBase = 0;      // first slot we hand out: past the render slot table
uint8_t*  g_buf = nullptr;
size_t    g_bufSlots = 0;
int       g_half = -1;         // which half of our slots the tiles point at (-1 none)
float     g_rawOffset = 0.0f;  // sea-level offset the live heights were written for
float     g_swell = 0.0f;      // current swell offset added to every placed surface
bool      g_installed = false;
int       g_sigState = -1;     // -1 unchecked, 0 mismatch, 1 ok
bool      g_dirty = false;
DWORD     g_nextBuild = 0;
DWORD     g_nextCheck = 0;
DWORD     g_lastRise = 0;
int       g_fixLogs = 0;
char      g_err[80] = "";
int       g_nextPoolId = 1;
bool      g_waveDirty = false;   // the wave surface copies need to be matched to the water again
float     g_waveCx = 0.0f, g_waveCy = 0.0f;   // centre of the World Flood wave patch

void dropAllWaves();
void logWaves();

DWORD nowMs() { return GetTickCount(); }

bool validPtr(uintptr_t a) { return a >= 0x10000ULL && a <= 0x7FFFFFFEFFFFULL; }

int16_t rdI16(const uint8_t* p) { int16_t v; std::memcpy(&v, p, 2); return v; }
float   rdF(const uint8_t* p)   { float v; std::memcpy(&v, p, 4); return v; }
void    wrI16(uint8_t* p, int16_t v) { std::memcpy(p, &v, 2); }
void    wrF(uint8_t* p, float v)     { std::memcpy(p, &v, 4); }

uintptr_t tileAddr(int t) { return g_mgr + kTilesOff + (size_t)t * kTileSize; }
uint32_t  packCf(int cnt, int first) { return (uint32_t)(uint16_t)cnt | ((uint32_t)(uint16_t)first << 16); }

bool tileOf(float x, float y, int& ix, int& iy) {
    ix = (int)std::floor(x / (float)kTileM) + 38;
    iy = (int)std::floor(y / (float)kTileM) + 34;
    return ix >= 0 && ix < kCols && iy >= 0 && iy < kRows;
}
int tileIndex(int ix, int iy) { return iy + kRows * ix; }

void setErr(const char* msg) {
    std::snprintf(g_err, sizeof(g_err), "%s", msg);
    SL::event("WATER", "%s", msg);
}

float seaOffset() {
    const float v = R::getWaterHeightOffset();
    return std::isfinite(v) ? v : 0.0f;
}

bool checkSigs() {
    if (g_sigState >= 0) return g_sigState == 1;
    g_base = R::gameImageBase();
    if (!g_base) return false;   // engine not up yet, try again later
    for (const auto& s : kSigs) {
        uint8_t got[9] = {};
        if (!E::safeReadBytes(g_base + s.rva, got, s.n) || std::memcmp(got, s.b, s.n) != 0) {
            g_sigState = 0;
            SL::event("WATER", "code check failed at +%08llX: this game version is not supported, placed water disabled",
                      (unsigned long long)s.rva);
            return false;
        }
    }
    g_sigState = 1;
    return true;
}

// ---- per-quad draw bits (why placed water vanished, and the World Flood crash) --------------------------------
// The water visibility pass (0x04E5F6D0, via 0x04E60200) sets bit i for every on-screen quad i, and the draw walk
// (0x050871E0) skips quads whose bit is clear; neither checks i. The game has two such bit arrays of 0x389 bytes
// (7240 quads), 0x390 apart at 0x076AEAD0, picked per frame. Our quads live at slot 7232 and up, 19832 and up in
// the second half, so their bits went past the arrays: into the water renderer object at 0x076AF4E0 and other
// data that changes every frame. Placed water was then drawn or not depending on whatever lived there (gone at
// some camera angles), and bits ORed into that object are the World Flood crash in one of its virtuals.
// Fix: the pass and both draw paths are pointed at two bigger arrays of ours (address, stride and clear size,
// 9 sites written at once with the game's threads paused). Only the pass ever writes the arrays, and it must not
// run with its old address and our stride (it would clear the wrong memory), so nothing is written while a
// thread is between its lea and its clear. Our arrays are never freed: a frame still using them after the code
// is put back stays safe. Tiles only point past 7240 once the new arrays have been live for kVisSettleMs.
constexpr uint32_t  kVisBytes    = 0x1000;   // 32768 quads: every slot an i16 tile entry can name
constexpr uint32_t  kVisStride   = 0x1010;
constexpr size_t    kVisAlloc    = 0x10000;
constexpr DWORD     kVisSettleMs = 300;      // a pass that started on the game's arrays has finished by then
constexpr uintptr_t kVisAvoidLo  = 0x04E5F748, kVisAvoidHi = 0x04E5F792;   // the pass: its lea .. its clear call
constexpr uintptr_t kVisGameArrays = 0x076AEAD0;

struct VisSite { uintptr_t rva; uint8_t len, field, kind; uint8_t b[7]; };   // kind 0 lea disp32, 1 clear size, 2 stride
constexpr VisSite kVisSites[] = {
    { 0x04E5F748, 7, 3, 0, { 0x48, 0x8D, 0x0D, 0x81, 0xF3, 0x84, 0x02 } },   // pass:   lea rcx, [0x076AEAD0]
    { 0x04E5F756, 6, 2, 1, { 0x41, 0xB8, 0x89, 0x03, 0x00, 0x00 } },         // pass:   mov r8d, 0x389 (clear size)
    { 0x04E5F761, 7, 3, 2, { 0x49, 0x69, 0xC7, 0x90, 0x03, 0x00, 0x00 } },   // pass:   imul rax, r15, 0x390
    { 0x026223FB, 7, 3, 0, { 0x48, 0x8D, 0x35, 0xCE, 0xC6, 0x08, 0x05 } },   // draw 1: lea rsi, [0x076AEAD0]
    { 0x0262240C, 7, 3, 2, { 0x4C, 0x69, 0xC0, 0x90, 0x03, 0x00, 0x00 } },   // draw 1: imul r8, rax, 0x390
    { 0x02622451, 7, 3, 2, { 0x48, 0x69, 0xC8, 0x90, 0x03, 0x00, 0x00 } },   // draw 1: imul rcx, rax, 0x390
    { 0x02624405, 7, 3, 2, { 0x4D, 0x69, 0xCE, 0x90, 0x03, 0x00, 0x00 } },   // draw 2: imul r9, r14, 0x390
    { 0x02624421, 7, 3, 0, { 0x48, 0x8D, 0x1D, 0xA8, 0xA6, 0x08, 0x05 } },   // draw 2: lea rbx, [0x076AEAD0]
    { 0x02624498, 7, 3, 2, { 0x49, 0x69, 0xCC, 0x90, 0x03, 0x00, 0x00 } },   // draw 2: imul rcx, r12, 0x390
};
constexpr size_t kVisCount = sizeof(kVisSites) / sizeof(kVisSites[0]);

int       g_visState = -1;   // -1 game's arrays, 0 waiting to retry, 1 ours live, 2 cannot (placed water stays off)
uintptr_t g_visArrays = 0;   // our two arrays (never freed)
DWORD     g_visSince = 0;    // when ours went live
DWORD     g_visRetryAt = 0;
int       g_visTries = 0;

// Free memory a RIP-relative displacement at every site can reach: just after the game image, else just before.
uintptr_t allocNearImage(size_t size) {
    const E::ModuleRange& m = E::mainModule();
    if (!g_base || !m.size) return 0;
    const uintptr_t hiEnd = g_base + 0x02622402 + 0x7FF00000ULL;   // farthest end from the lowest site
    const uintptr_t loEnd = g_base + 0x04E5F74F > 0x7FF00000ULL ? g_base + 0x04E5F74F - 0x7FF00000ULL : 0x10000;
    auto tryAt = [&](uintptr_t a) -> uintptr_t {
        MEMORY_BASIC_INFORMATION mi{};
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof(mi)) || mi.State != MEM_FREE) return 0;
        if (reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize < a + size) return 0;
        return reinterpret_cast<uintptr_t>(VirtualAlloc(reinterpret_cast<void*>(a), size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    };
    for (uintptr_t a = (g_base + m.size + 0xFFFF) & ~uintptr_t(0xFFFF), n = 0; a + size <= hiEnd && n < 32768; a += 0x10000, ++n)
        if (const uintptr_t p = tryAt(a)) return p;
    for (uintptr_t a = (g_base - size) & ~uintptr_t(0xFFFF), n = 0; a >= loEnd && n < 32768; a -= 0x10000, ++n)
        if (const uintptr_t p = tryAt(a)) return p;
    return 0;
}

// Patches that move the sites from the game's arrays to `arrays` (toOurs) or back.
bool visPatches(uintptr_t arrays, bool toOurs, E::inline_hook::CodePatch (&out)[kVisCount]) {
    for (size_t i = 0; i < kVisCount; ++i) {
        const VisSite& s = kVisSites[i];
        E::inline_hook::CodePatch& p = out[i];
        p = E::inline_hook::CodePatch{};
        p.at = g_base + s.rva;
        p.len = s.len;
        uint8_t ours[sizeof(s.b)];
        std::memcpy(ours, s.b, s.len);
        uint32_t v = s.kind == 1 ? kVisBytes : kVisStride;
        if (s.kind == 0) {
            const long long d = (long long)arrays - (long long)(p.at + s.len);
            if (d < INT32_MIN || d > INT32_MAX) return false;
            v = (uint32_t)(int32_t)d;
        }
        std::memcpy(ours + s.field, &v, 4);
        std::memcpy(toOurs ? p.from : p.to, s.b, s.len);
        std::memcpy(toOurs ? p.to : p.from, ours, s.len);
    }
    return true;
}

// True when every site holds what `want` says it should hold.
bool visSitesAre(const E::inline_hook::CodePatch (&ps)[kVisCount], bool want) {
    for (const auto& p : ps) {
        uint8_t cur[16] = {};
        if (!E::safeReadBytes(p.at, cur, p.len) || std::memcmp(cur, want ? p.to : p.from, p.len) != 0) return false;
    }
    return true;
}

void visFail(const char* why) {
    g_visState = 2;
    setErr("Placed water disabled: its draw fix could not be applied");
    SL::event("WATER", "draw fix not applied (%s) - placed water stays off", why);
}

// 1: our arrays are live and settled (tiles may point past 7240), 0: not yet, -1: cannot (placed water stays off).
int visReady(DWORD now) {
    if (g_visState == 2) return -1;
    if (g_visState == 1) return now - g_visSince >= kVisSettleMs ? 1 : 0;
    if (g_visState == 0 && (int)(now - g_visRetryAt) < 0) return 0;
    if (!checkSigs()) return g_sigState == 0 ? -1 : 0;
    E::inline_hook::CodePatch ps[kVisCount];
    if (!visPatches(g_base + kVisGameArrays, true, ps)) { visFail("bad address"); return -1; }

    if (!visSitesAre(ps, false)) {
        // Not the game's bytes: a ShadesMenu loaded before this one (Reload ASI Plugins) may have left its arrays
        // in place. Take them over when every site agrees on one address that is still our kind of memory.
        uint8_t lea[7] = {};
        int32_t d = 0;
        if (E::safeReadBytes(g_base + kVisSites[0].rva, lea, 7) && std::memcmp(lea, kVisSites[0].b, 3) == 0) {
            std::memcpy(&d, lea + 3, 4);
            const uintptr_t arr = g_base + kVisSites[0].rva + 7 + (intptr_t)d;
            MEMORY_BASIC_INFORMATION mi{};
            if (arr != g_base + kVisGameArrays && visPatches(arr, true, ps) && visSitesAre(ps, true) &&
                VirtualQuery(reinterpret_cast<void*>(arr), &mi, sizeof(mi)) && mi.State == MEM_COMMIT && mi.Protect == PAGE_READWRITE &&
                reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize >= arr + kVisStride + kVisBytes) {
                g_visArrays = arr;
                g_visState = 1;
                g_visSince = now - kVisSettleMs;
                SL::event("WATER", "draw fix: took over the bit arrays an earlier load left at %p", (void*)arr);
                return 1;
            }
        }
        visFail("the game's water draw code is not what it expects");
        return -1;
    }

    if (!g_visArrays) g_visArrays = allocNearImage(kVisAlloc);   // zeroed; never freed
    if (!g_visArrays) { visFail("no free memory near the game"); return -1; }
    if (!visPatches(g_visArrays, true, ps)) { visFail("arrays out of reach"); return -1; }
    const uintptr_t avoid[1][2] = { { g_base + kVisAvoidLo, g_base + kVisAvoidHi } };
    bool busy = false;
    const char* err = nullptr;
    if (E::inline_hook::applyPatches(ps, kVisCount, avoid, 1, &busy, &err)) {
        g_visState = 1;
        g_visSince = now;
        SL::event("WATER", "draw fix on: the water draw now uses our bit arrays at %p (room for 32768 quads, the game's held 7240)%s",
                  (void*)g_visArrays, g_visTries ? " (after a retry)" : "");
        return 0;
    }
    if (busy && ++g_visTries < 100) { g_visState = 0; g_visRetryAt = now + 30; return 0; }
    visFail(err ? err : "unknown");
    return -1;
}

// Points the game back at its own arrays (shutdown). Any mix of old and new bytes while this happens lands in our
// arrays, which stay allocated, so no thread check is needed.
void visRestore() {
    if (g_visState != 1 || !g_visArrays) return;
    E::inline_hook::CodePatch ps[kVisCount];
    const char* err = nullptr;
    if (visPatches(g_visArrays, false, ps) && E::inline_hook::applyPatches(ps, kVisCount, nullptr, 0, nullptr, &err)) {
        g_visState = -1;
        SL::event("WATER", "draw fix off: the game uses its own bit arrays again");
    } else {
        SL::event("WATER", "draw fix left on (%s): harmless, our arrays stay allocated", err ? err : "patch out of reach");
    }
}

// Reads the manager's quad list header. Returns false when anything looks off.
bool readHeader(uintptr_t& mgr, uintptr_t& quads, uint16_t& count, uint16_t& cap) {
    if (!E::safeRead<uintptr_t>(g_base + kMgrGlobal, mgr) || !validPtr(mgr)) return false;
    if (!E::safeRead<uintptr_t>(mgr + 0, quads) || !E::safeRead<uint16_t>(mgr + 8, count) || !E::safeRead<uint16_t>(mgr + 0xA, cap)) return false;
    return validPtr(quads) && count > 0;
}

// Render slot table at [mgr+0xC158]: +0x10 i16 array, +0x18 u16 count. Returns false when it is not there.
bool readSideTable(uintptr_t mgr, uintptr_t& arr, uint16_t& cnt) {
    uintptr_t side = 0;
    arr = 0; cnt = 0;
    if (!E::safeRead<uintptr_t>(mgr + kSideTable, side) || !validPtr(side)) return false;
    if (!E::safeRead<uintptr_t>(side + 0x10, arr) || !E::safeRead<uint16_t>(side + 0x18, cnt)) return false;
    return validPtr(arr) && cnt > 0;
}

// The table's entry for quad i, or -1 like the game's own accessor when i is past its end.
int sideSlot(uintptr_t mgr, int i) {
    uintptr_t arr = 0; uint16_t cnt = 0;
    int16_t v = -1;
    if (i < 0 || !readSideTable(mgr, arr, cnt) || i >= (int)cnt) return -1;
    if (!E::safeRead<int16_t>(arr + (size_t)i * 2, v)) return -1;
    return v;
}

bool readTiles(uintptr_t mgr, std::vector<uint8_t>& out) {
    out.resize((size_t)kTileCount * kTileSize);
    return E::safeReadBytes(mgr + kTilesOff, out.data(), out.size());
}

// Every tile range must stay inside the list, and tiles must hold quads that overlap them.
bool validateLayout(uintptr_t mgr, uintptr_t quads, uint16_t count) {
    std::vector<uint8_t> tiles;
    if (!readTiles(mgr, tiles)) { setErr("Water tile table unreadable"); return false; }
    int checked = 0, match = 0;
    long sum = 0;
    for (int t = 0; t < kTileCount; ++t) {
        const uint8_t* e = tiles.data() + (size_t)t * kTileSize;
        const int cnt = rdI16(e + 8), first = rdI16(e + 10);
        if (cnt < 0 || first < 0 || first + cnt > count) { setErr("Water tile table does not match this build"); return false; }
        if (cnt == 0) continue;
        sum += cnt;
        uint8_t q[8];
        if (!E::safeReadBytes(quads + (size_t)first * kQuad, q, 8)) continue;
        const int ix = t / kRows, iy = t % kRows;
        const int tx0 = kOrgX + ix * kTileM, ty0 = kOrgY + iy * kTileM;
        const int qx0 = rdI16(q), qy0 = rdI16(q + 2), qx1 = rdI16(q + 4), qy1 = rdI16(q + 6);
        ++checked;
        if (qx1 >= tx0 - 1 && qx0 <= tx0 + kTileM + 1 && qy1 >= ty0 - 1 && qy0 <= ty0 + kTileM + 1) ++match;
    }
    SL::event("WATER", "layout check: %d quads, %d tiles with water, %d/%d tiles match, %ld tile slots", (int)count, checked, match, checked, sum);
    if (checked < 8 || match * 100 < checked * 90) { setErr("Water tiles do not line up on this build - disabled"); return false; }
    return true;
}

bool stillOurs() {
    uintptr_t mgr = 0, ptr = 0;
    if (!E::safeRead<uintptr_t>(g_base + kMgrGlobal, mgr) || mgr != g_mgr) return false;
    if (!E::safeRead<uintptr_t>(mgr, ptr)) return false;
    return ptr == reinterpret_cast<uintptr_t>(g_buf);
}

bool install() {
    if (g_installed) return true;
    if (!checkSigs()) { if (g_sigState == 0) setErr("Unsupported game version - placed water disabled"); return false; }
    if (visReady(nowMs()) < 0) return false;   // starts the draw fix; tiles wait for it in tick()
    uintptr_t mgr = 0, quads = 0; uint16_t count = 0, cap = 0;
    if (!readHeader(mgr, quads, count, cap)) { setErr("Water system not loaded yet"); return false; }
    if (count < 16 || cap < count) { setErr("Water list has an unexpected size"); return false; }
    if (!validateLayout(mgr, quads, count)) return false;

    // Hand out slots only past the render slot table, so no added quad borrows another quad's render slot.
    uintptr_t sideArr = 0; uint16_t sideCnt = 0;
    const bool haveSide = readSideTable(mgr, sideArr, sideCnt);
    int base = count;
    if (haveSide && sideCnt >= count && (int)sideCnt <= (int)count + 1024) base = sideCnt;
    if (base + 2 * kExtra > 32767) { setErr("Water list has an unexpected size"); return false; }   // tile index is i16

    const size_t need = (size_t)base + 2 * kExtra;
    if (!g_buf || g_bufSlots < need) {
        // An older buffer is never freed: the render thread may still hold it for a frame.
        void* p = VirtualAlloc(nullptr, need * kQuad, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!p) { setErr("Out of memory for water list"); return false; }
        g_buf = static_cast<uint8_t*>(p);
        g_bufSlots = need;
    }
    if (!E::safeReadBytes(quads, g_buf, (size_t)count * kQuad)) { setErr("Could not copy the water list"); return false; }

    // Swap in our copy (same contents, more room). Capacity 0 keeps the game from ever freeing our memory.
    const uintptr_t ours = reinterpret_cast<uintptr_t>(g_buf);
    if (!E::safeWrite<uintptr_t>(mgr + 0, ours)) { setErr("Could not install the water list"); return false; }
    E::safeWrite<uint16_t>(mgr + 0xA, (uint16_t)0);
    g_mgr = mgr; g_origQuads = quads; g_origCount = count; g_origCap = cap;
    g_listBase = base;
    g_half = -1;
    g_installed = true;
    g_err[0] = 0;
    SL::event("WATER", "installed private water list: %u quads (+2 x %d spare from slot %d) at %p, original %p | render slot table %s (%u entries)",
              (unsigned)count, kExtra, base, (void*)g_buf, (void*)quads, haveSide ? "found" : "missing", (unsigned)sideCnt);
    return true;
}

// Writes one tile entry: the z range first, then count + first quad as a single 4-byte store.
void writeTile(int t, float zMin, float zMax, int cnt, int first) {
    const float zr[2] = { zMin, zMax };
    E::safeWriteBytes(tileAddr(t), zr, sizeof(zr));
    E::safeWrite<uint32_t>(tileAddr(t) + 8, packCf(cnt, first));
}

void restoreTile(int t, const TileBytes& e) {
    writeTile(t, rdF(e.data()), rdF(e.data() + 4), rdI16(e.data() + 8), rdI16(e.data() + 10));
}

void restoreAllTiles() {
    for (const auto& [t, e] : g_orig) restoreTile(t, e);
    g_orig.clear();
    g_written.clear();
}

void resetPlaced() {
    for (Pool& p : g_pools) p.live.reset();
    g_flood.live.reset();
}

void uninstall() {
    if (!g_installed) return;
    restoreAllTiles();
    E::safeWrite<uintptr_t>(g_mgr + 0, g_origQuads);
    E::safeWrite<uint16_t>(g_mgr + 0xA, g_origCap);
    g_installed = false;
    g_half = -1;
    resetPlaced();
    SL::event("WATER", "original water list restored");
}

// Drops all state without touching the water list (the game rebuilt its water on its own).
void forget(const char* why) {
    SL::event("WATER", "%s - placed water forgotten", why);
    dropAllWaves();
    g_installed = false;
    g_half = -1;
    g_orig.clear();
    g_written.clear();
    g_pools.clear();
    g_flood = Flood{};
    g_dirty = false;
}

// ---- geometry --------------------------------------------------------------------------------------------------

void pushRect(std::vector<Rect>& out, int x0, int y0, int x1, int y1) {
    x0 = std::max(x0, kOrgX + 1); y0 = std::max(y0, kOrgY + 1);
    x1 = std::min(x1, kMapX1 - 1); y1 = std::min(y1, kMapY1 - 1);
    if (x1 - x0 >= 1 && y1 - y0 >= 1) out.push_back({ x0, y0, x1, y1 });
}

// The rectangles making up a pool: one for a rectangle, upright strips for a round / oval pool. Strip edges are whole
// metres shared by neighbours, so strips meet without gaps or overlaps.
std::vector<Rect> poolRects(const Pool& p) {
    std::vector<Rect> out;
    if (!p.round) {
        pushRect(out, (int)std::lround(p.cx - p.hx), (int)std::lround(p.cy - p.hy), (int)std::lround(p.cx + p.hx), (int)std::lround(p.cy + p.hy));
        return out;
    }
    const int n = std::clamp((int)(p.hx * 2.0f / 4.0f), 8, 40);
    int prev = (int)std::lround(p.cx - p.hx);
    for (int i = 0; i < n; ++i) {
        const int next = (int)std::lround(p.cx - p.hx + 2.0f * p.hx * (float)(i + 1) / (float)n);
        if (next <= prev) continue;
        const float mid = ((float)prev + (float)next) * 0.5f - p.cx;
        const float f = 1.0f - (mid / p.hx) * (mid / p.hx);
        if (f > 0.0f) {
            const float h = p.hy * std::sqrt(f);
            pushRect(out, prev, (int)std::lround(p.cy - h), next, (int)std::lround(p.cy + h));
        }
        prev = next;
    }
    return out;
}

// Calls fn(tile, piece) for every part of r that falls in a different 512 m tile.
template <class F> void forTilePieces(const Rect& r, F&& fn) {
    const int ix0 = std::clamp((r.x0 - kOrgX) / kTileM, 0, kCols - 1), ix1 = std::clamp((r.x1 - kOrgX) / kTileM, 0, kCols - 1);
    const int iy0 = std::clamp((r.y0 - kOrgY) / kTileM, 0, kRows - 1), iy1 = std::clamp((r.y1 - kOrgY) / kTileM, 0, kRows - 1);
    for (int ix = ix0; ix <= ix1; ++ix) {
        for (int iy = iy0; iy <= iy1; ++iy) {
            const int tx0 = kOrgX + ix * kTileM, ty0 = kOrgY + iy * kTileM;
            const Rect pc{ std::max(r.x0, tx0), std::max(r.y0, ty0), std::min(r.x1, tx0 + kTileM), std::min(r.y1, ty0 + kTileM) };
            if (pc.x1 - pc.x0 >= 1 && pc.y1 - pc.y0 >= 1) fn(tileIndex(ix, iy), pc);
        }
    }
}

// Tiles whose square comes within the flood radius of its centre.
std::vector<int> floodTiles() {
    std::vector<int> out;
    const float r = g_flood.radius;
    const int ix0 = std::clamp((int)std::floor((g_flood.cx - r - kOrgX) / kTileM), 0, kCols - 1);
    const int ix1 = std::clamp((int)std::floor((g_flood.cx + r - kOrgX) / kTileM), 0, kCols - 1);
    const int iy0 = std::clamp((int)std::floor((g_flood.cy - r - kOrgY) / kTileM), 0, kRows - 1);
    const int iy1 = std::clamp((int)std::floor((g_flood.cy + r - kOrgY) / kTileM), 0, kRows - 1);
    for (int ix = ix0; ix <= ix1; ++ix) {
        for (int iy = iy0; iy <= iy1; ++iy) {
            const float tx0 = (float)(kOrgX + ix * kTileM), ty0 = (float)(kOrgY + iy * kTileM);
            const float dx = std::max({ tx0 - g_flood.cx, 0.0f, g_flood.cx - (tx0 + kTileM) });
            const float dy = std::max({ ty0 - g_flood.cy, 0.0f, g_flood.cy - (ty0 + kTileM) });
            if (dx * dx + dy * dy <= r * r) out.push_back(tileIndex(ix, iy));
        }
    }
    return out;
}

void setRect(Quad& q, const Rect& r) {
    wrI16(q.b + 0, (int16_t)r.x0);
    wrI16(q.b + 2, (int16_t)r.y0);
    wrI16(q.b + 4, (int16_t)r.x1);
    wrI16(q.b + 6, (int16_t)r.y1);
}

// ---- building the list -----------------------------------------------------------------------------------------

struct Item {
    Quad  q{};          // the quad, for ours
    int   src = -1;     // >= 0: the game's own quad in this slot
    float h = 0.0f;     // height used for the order (swell left out)
    float hw = 0.0f;    // height written
    int   owner = -2;   // -2 the game's, -1 the flood, >= 0 a pool
};

Placed& placedOf(int owner) { return owner >= 0 ? g_pools[owner].live : g_flood.live; }

// Builds every changed tile into the half of our list that is not live, highest water first, then points each tile
// at it (one 4-byte store) and puts back the tiles nothing covers any more. Quads the game may still be reading this
// frame are never overwritten: the old half is only reused by the next rebuild, at least kBuildGapMs later.
void rebuild() {
    const float off = seaOffset();
    std::map<int, std::vector<Item>> adds;
    resetPlaced();
    for (int pi = 0; pi < (int)g_pools.size(); ++pi) {
        const Pool& p = g_pools[pi];
        const float hb = p.z - off;
        for (const Rect& r : poolRects(p)) {
            forTilePieces(r, [&](int t, const Rect& pc) {
                Item it; it.q = p.tmpl; it.h = hb; it.hw = hb + g_swell; it.owner = pi;
                setRect(it.q, pc);
                wrF(it.q.b + kQuadHeight, it.hw);
                adds[t].push_back(it);
            });
        }
    }
    if (g_flood.on) {
        const float hb = g_flood.level - off;
        for (int t : floodTiles()) {
            const int ix = t / kRows, iy = t % kRows;
            const Rect r{ kOrgX + ix * kTileM, kOrgY + iy * kTileM, kOrgX + (ix + 1) * kTileM, kOrgY + (iy + 1) * kTileM };
            Item it; it.q = g_flood.tmpl; it.h = hb; it.hw = hb + g_swell; it.owner = -1;
            setRect(it.q, r);
            wrF(it.q.b + kQuadHeight, it.hw);
            adds[t].push_back(it);
        }
    }

    std::vector<uint8_t> cur;
    if (!readTiles(g_mgr, cur)) { SL::event("WATER", "tile table unreadable - water not updated"); g_dirty = true; return; }
    const int half = g_half == 0 ? 1 : 0;
    const int start = g_listBase + half * kExtra, end = start + kExtra;
    int cursor = start, quadsAdded = 0, bare = 0, full = 0;
    std::set<int> live;
    std::vector<Item> items;
    for (auto& [t, mine] : adds) {
        TileBytes e{};
        const auto saved = g_orig.find(t);
        if (saved != g_orig.end()) e = saved->second;
        else std::memcpy(e.data(), cur.data() + (size_t)t * kTileSize, kTileSize);
        const int cnt = rdI16(e.data() + 8), first = rdI16(e.data() + 10);
        if (cnt < 0 || first < 0 || first + cnt > g_origCount) continue;
        const int n = (int)mine.size() + cnt;
        if (cursor + n > end || n > 32000) { ++full; continue; }
        if (saved == g_orig.end()) g_orig.emplace(t, e);
        if (cnt == 0) ++bare;

        items = mine;
        for (int i = 0; i < cnt; ++i) {
            Item it; it.src = first + i; it.owner = -2;
            it.h = it.hw = rdF(g_buf + (size_t)(first + i) * kQuad + kQuadHeight);
            items.push_back(it);
        }
        // Highest first: the lookup stops at the first quad holding the point, which is then the highest water there.
        // Ties keep ours ahead of the game's.
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.h > b.h; });

        const int newFirst = cursor;
        float lo = 1e9f, hi = -1e9f;
        for (const Item& it : items) {
            uint8_t* dst = g_buf + (size_t)cursor * kQuad;
            if (it.src >= 0) std::memcpy(dst, g_buf + (size_t)it.src * kQuad, kQuad);
            else std::memcpy(dst, it.q.b, kQuad);
            lo = std::min(lo, it.hw); hi = std::max(hi, it.hw);
            if (it.owner != -2) {
                Placed& pl = placedOf(it.owner);
                pl.idx.push_back(cursor);
                if (pl.tiles.empty() || pl.tiles.back() != t) pl.tiles.push_back(t);
                pl.has = true;
                // The order stays right while this surface stays between its neighbours' heights in the tile.
                for (const Item& o : items) {
                    if (o.owner == it.owner) continue;
                    if (o.h <= it.h) pl.orderLo = std::max(pl.orderLo, o.h);
                    if (o.h >= it.h) pl.orderHi = std::min(pl.orderHi, o.h);
                }
                ++quadsAdded;
            }
            ++cursor;
        }
        if (cnt > 0) { lo = std::min(lo, rdF(e.data())); hi = std::max(hi, rdF(e.data() + 4)); }
        writeTile(t, lo, hi, n, newFirst);
        g_written[t] = packCf(n, newFirst);
        live.insert(t);
    }
    // Tiles nothing covers any more (or that had no room) go back to the game's own entry, so no tile is ever
    // left pointing into the half the next rebuild will overwrite.
    int restored = 0;
    for (auto it = g_orig.begin(); it != g_orig.end();) {
        if (live.count(it->first)) { ++it; continue; }
        restoreTile(it->first, it->second);
        g_written.erase(it->first);
        it = g_orig.erase(it);
        ++restored;
    }
    g_half = half;
    g_rawOffset = off;
    for (Pool& p : g_pools) {
        const float hw = p.z - off + g_swell;
        p.live.written = hw; p.live.zrLo = hw; p.live.zrHi = hw;
    }
    if (g_flood.on) {
        const float hw = g_flood.level - off + g_swell;
        g_flood.live.written = hw; g_flood.live.zrLo = hw; g_flood.live.zrHi = hw;
    }
    SL::event("WATER", "%d pools%s live: %d water quads in %d tiles (%d had no game water), %d restored, %d full (half %d, list %d/%d)",
              (int)g_pools.size(), g_flood.on ? " + world flood" : "", quadsAdded, (int)live.size(), bare, restored, full, half,
              cursor, (int)g_bufSlots);
}

// Every write into the manager is preceded by this: if the game rebuilt its water, never touch the old memory.
bool ownershipOk() {
    if (!g_installed) return false;
    if (stillOurs()) return true;
    forget("the game reloaded its water");
    pushToast("The game reloaded its water - placed water was cleared");
    return false;
}

// Moves a placed surface in place (single float writes, safe while the game renders).
void writePlaced(Placed& pl, float hw) {
    if (!pl.has || pl.written == hw) return;
    for (int i : pl.idx) if (i >= 0 && (size_t)i < g_bufSlots) wrF(g_buf + (size_t)i * kQuad + kQuadHeight, hw);
    if ((hw < pl.zrLo || hw > pl.zrHi) && stillOurs()) {   // never write tiles of a manager the game replaced
        const float lo = std::min(pl.zrLo, hw - 0.5f), hi = std::max(pl.zrHi, hw + 0.5f);
        for (int t : pl.tiles) {
            float zr[2];
            if (!E::safeReadBytes(tileAddr(t), zr, sizeof(zr))) continue;
            bool ch = false;
            if (lo < zr[0]) { zr[0] = lo; ch = true; }
            if (hi > zr[1]) { zr[1] = hi; ch = true; }
            if (ch) E::safeWriteBytes(tileAddr(t), zr, sizeof(zr));
        }
        pl.zrLo = lo; pl.zrHi = hi;
    }
    pl.written = hw;
}

void writeAllHeights() {
    if (!g_installed || g_half < 0) return;
    for (Pool& p : g_pools) writePlaced(p.live, p.z - g_rawOffset + g_swell);
    if (g_flood.on) writePlaced(g_flood.live, g_flood.level - g_rawOffset + g_swell);
}

// A surface that moved past another height in its tiles needs the tile order rebuilt.
bool orderBroken() {
    for (const Pool& p : g_pools) {
        const float hb = p.z - g_rawOffset;
        if (p.live.has && (hb < p.live.orderLo || hb > p.live.orderHi)) return true;
    }
    if (g_flood.on && g_flood.live.has) {
        const float hb = g_flood.level - g_rawOffset;
        if (hb < g_flood.live.orderLo || hb > g_flood.live.orderHi) return true;
    }
    return false;
}

// Puts our water back on any tile the game rewrote since our last write.
void watchTiles() {
    if (g_written.empty()) return;
    std::vector<uint8_t> cur;
    if (!readTiles(g_mgr, cur)) return;
    int changed = 0;
    for (auto& [t, cf] : g_written) {
        const uint8_t* e = cur.data() + (size_t)t * kTileSize;
        uint32_t now;
        std::memcpy(&now, e + 8, 4);
        if (now == cf) continue;
        ++changed;
        const int cnt = rdI16(e + 8), first = rdI16(e + 10);
        // Pointing at the game's own quads: the game set this tile again; that is its new original.
        if (cnt >= 0 && first >= 0 && first + cnt <= g_origCount) {
            TileBytes te{};
            std::memcpy(te.data(), e, kTileSize);
            g_orig[t] = te;
        }
        if (g_fixLogs < 12) {
            ++g_fixLogs;
            SL::event("WATER", "tile %d was changed by the game (count %d, first %d) - putting the placed water back", t, cnt, first);
        }
    }
    if (changed) g_dirty = true;
}

// Copies the closest existing water quad so new water looks and behaves like the local water. Full rectangles are
// preferred over triangle pieces (a copied diagonal cut would chop the pool in half, or remove it entirely).
// seaOnly: only quads at sea height, i.e. the ocean's look.
bool pickTemplate(float x, float y, Quad& out, int& outIdx, bool seaOnly = false) {
    uintptr_t mgr = 0, quads = 0; uint16_t count = 0, cap = 0;
    if (!readHeader(mgr, quads, count, cap)) return false;
    const int n = g_installed ? g_origCount : count;
    std::vector<uint8_t> all((size_t)n * kQuad);
    if (!E::safeReadBytes(quads, all.data(), all.size())) return false;
    float best = 1e18f, bestRect = 1e18f;
    int anyIdx = -1, rectIdx = -1;
    for (int i = 0; i < n; ++i) {
        const uint8_t* q = all.data() + (size_t)i * kQuad;
        if (seaOnly && std::fabs(rdF(q + kQuadHeight)) > 1.5f) continue;
        const float qx0 = rdI16(q), qy0 = rdI16(q + 2), qx1 = rdI16(q + 4), qy1 = rdI16(q + 6);
        const float dx = x < qx0 ? qx0 - x : (x > qx1 ? x - qx1 : 0.0f);
        const float dy = y < qy0 ? qy0 - y : (y > qy1 ? y - qy1 : 0.0f);
        const float d = dx * dx + dy * dy;
        if (d < best) { best = d; anyIdx = i; }
        if (q[kQuadShape] == 0 && d < bestRect) { bestRect = d; rectIdx = i; }
    }
    outIdx = (rectIdx >= 0 && std::sqrt(bestRect) <= std::sqrt(best) + 1500.0f) ? rectIdx : anyIdx;
    if (outIdx < 0) return seaOnly ? pickTemplate(x, y, out, outIdx, false) : false;
    std::memcpy(out.b, all.data() + (size_t)outIdx * kQuad, kQuad);
    return true;
}

// Turns a copied quad into a plain full-depth rectangle: no diagonal cut, no 6 m depth limit.
void normalizeTemplate(Quad& q) {
    q.b[kQuadShape] = 0;
    wrF(q.b + kQuadSlope, 0.0f);
    wrF(q.b + kQuadOffset, 0.0f);
    q.b[kQuadFlags] = (uint8_t)(q.b[kQuadFlags] & ~kFlagLimitedDepth);
}

void hexQuad(const uint8_t* q, char* out, size_t outLen) {
    out[0] = 0;
    for (size_t i = 0; i < kQuad && i * 3 + 3 < outLen; ++i) std::snprintf(out + i * 3, 4, "%02X ", q[i]);
}

bool ownsSlot(const Placed& pl, int i) { return std::find(pl.idx.begin(), pl.idx.end(), i) != pl.idx.end(); }

// Replays the game's quad lookup for one point: the first quad in the tile whose rectangle holds (x, y).
// Returns its slot or -1; 'what' says whether it is a placed pool, the world flood or the map's own water.
int firstQuadAt(float x, float y, uint8_t* qOut, const char*& what) {
    what = "none";
    uintptr_t mgr = 0, quads = 0; uint16_t count = 0, cap = 0;
    int ix, iy;
    if (!readHeader(mgr, quads, count, cap) || !tileOf(x, y, ix, iy)) return -1;
    uint8_t e[kTileSize];
    if (!E::safeReadBytes(mgr + kTilesOff + (size_t)tileIndex(ix, iy) * kTileSize, e, kTileSize)) return -1;
    const int cnt = rdI16(e + 8), first = rdI16(e + 10);
    for (int i = first; cnt > 0 && i < first + cnt && i < first + 4096; ++i) {
        uint8_t q[kQuad];
        if (!E::safeReadBytes(quads + (size_t)i * kQuad, q, kQuad)) return -1;
        if (x < rdI16(q) || x > rdI16(q + 4) || y < rdI16(q + 2) || y > rdI16(q + 6)) continue;
        std::memcpy(qOut, q, kQuad);
        what = "map";
        if (g_flood.on && ownsSlot(g_flood.live, i)) what = "world flood";
        for (const Pool& p : g_pools) if (ownsSlot(p.live, i)) { what = "placed pool"; break; }
        return i;
    }
    return -1;
}

struct PoolSpec { float width, length, depth; bool ahead, round, ocean; };

bool addPool(Ped player, Vec3 pPos, const PoolSpec& spec) {
    if (g_pools.size() >= (size_t)kMaxPools) { pushToast("16 water pools is the limit - remove one first"); return false; }
    if (!install()) { pushToast(std::string("Water: ") + (g_err[0] ? g_err : "not available")); return false; }
    Pool p;
    p.hx = std::clamp(spec.width, 4.0f, 500.0f) * 0.5f;
    p.hy = std::clamp(spec.length, 4.0f, 500.0f) * 0.5f;
    p.round = spec.round;
    p.cx = pPos.x; p.cy = pPos.y;
    if (spec.ahead) {
        const Vec3 f = N::ENTITY::GET_ENTITY_FORWARD_VECTOR(player);
        const float reach = std::max(p.hx, p.hy) + 4.0f;
        p.cx += f.x * reach;
        p.cy += f.y * reach;
    }
    p.z = p.startZ = pPos.z - 1.0f + std::clamp(spec.depth, 0.3f, 40.0f);   // feet + depth
    int ti = -1;
    if (!pickTemplate(p.cx, p.cy, p.tmpl, ti, spec.ocean)) { pushToast("Water: could not read the game's water list"); return false; }
    const uint8_t shape = p.tmpl.b[kQuadShape], flags = p.tmpl.b[kQuadFlags];
    char hex[kQuad * 3 + 1];
    hexQuad(p.tmpl.b, hex, sizeof(hex));
    normalizeTemplate(p.tmpl);
    p.id = g_nextPoolId++;
    g_pools.push_back(p);
    g_dirty = true;
    g_waveDirty = true;
    SL::event("WATER", "pool %d at (%.0f, %.0f) %.0f x %.0f m%s surface z %.1f (template quad #%d%s shape=%u flags=%02X render slot %d) | %s",
              (int)g_pools.size(), p.cx, p.cy, p.hx * 2.0f, p.hy * 2.0f, p.round ? " round" : "", p.z, ti, spec.ocean ? " ocean" : "",
              (unsigned)shape, (unsigned)flags, sideSlot(g_mgr, ti), hex);
    return true;
}

bool startFlood(const ShadesState& s, Vec3 pPos) {
    if (!install()) { pushToast(std::string("Water: ") + (g_err[0] ? g_err : "not available")); return false; }
    Quad t; int ti = -1;
    if (!pickTemplate(pPos.x, pPos.y, t, ti, true)) { pushToast("World flood: could not read the game's water list"); return false; }
    char hex[kQuad * 3 + 1];
    hexQuad(t.b, hex, sizeof(hex));
    normalizeTemplate(t);
    g_flood = Flood{};
    g_flood.on = true;
    g_flood.tmpl = t;
    g_flood.level = g_flood.startLevel = pPos.z - 1.0f + std::clamp(std::max(1.0f, s.waterPoolDepth), 1.0f, 40.0f);
    g_flood.cx = pPos.x; g_flood.cy = pPos.y;
    g_waveCx = std::round(pPos.x / 50.0f) * 50.0f;
    g_waveCy = std::round(pPos.y / 50.0f) * 50.0f;
    g_flood.radius = std::clamp(s.waterFloodRadius, kFloodMinR, kFloodMaxR);
    g_dirty = true;
    g_waveDirty = true;
    SL::event("WATER", "world flood: surface %.1f m, %.0f m around (%.0f, %.0f), template quad #%d | %s", g_flood.level, g_flood.radius,
              g_flood.cx, g_flood.cy, ti, hex);
    return true;
}

void endFlood() {
    if (!g_flood.on) return;
    g_flood.on = false;
    g_flood.live.reset();
    g_dirty = true;
    g_waveDirty = true;
    SL::event("WATER", "world flood ended");
}

void probe(Vec3 pPos) {
    if (!checkSigs()) { pushToast("Water probe: unsupported game version (see log)"); return; }
    uintptr_t mgr = 0, quads = 0; uint16_t count = 0, cap = 0;
    if (!readHeader(mgr, quads, count, cap)) { pushToast("Water probe: water system not loaded"); return; }
    SL::event("WATER", "probe: mgr=%p quads=%p count=%u cap=%u ours=%d pools=%d flood=%d (%.1f m, r %.0f) sea offset %+.2f swell %+.2f",
              (void*)mgr, (void*)quads, (unsigned)count, (unsigned)cap, g_installed ? 1 : 0, (int)g_pools.size(), g_flood.on ? 1 : 0,
              g_flood.level, g_flood.radius, seaOffset(), g_swell);
    SL::event("WATER", "probe: draw fix %s, bit arrays %p (the game's own hold 7240 quads; ours 32768)",
              g_visState == 1 ? "on" : g_visState == 2 ? "UNAVAILABLE" : g_visState == 0 ? "retrying" : "off (no water placed yet)",
              (void*)g_visArrays);
    int ix, iy;
    if (tileOf(pPos.x, pPos.y, ix, iy)) {
        uint8_t e[kTileSize];
        if (E::safeReadBytes(mgr + kTilesOff + (size_t)tileIndex(ix, iy) * kTileSize, e, kTileSize))
            SL::event("WATER", "probe: tile %d,%d (#%d) zMin=%.1f zMax=%.1f count=%d first=%d%s", ix, iy, tileIndex(ix, iy),
                      rdF(e), rdF(e + 4), (int)rdI16(e + 8), (int)rdI16(e + 10), g_orig.count(tileIndex(ix, iy)) ? " (changed by us)" : "");
    }
    char hex[kQuad * 3 + 1];
    Quad q; int qi = -1;
    if (pickTemplate(pPos.x, pPos.y, q, qi)) {
        hexQuad(q.b, hex, sizeof(hex));
        SL::event("WATER", "probe: nearest map quad #%d (%d,%d)-(%d,%d) h=%.2f shape=%u flags=%02X render slot %d | %s", qi,
                  (int)rdI16(q.b), (int)rdI16(q.b + 2), (int)rdI16(q.b + 4), (int)rdI16(q.b + 6), rdF(q.b + kQuadHeight),
                  (unsigned)q.b[kQuadShape], (unsigned)q.b[kQuadFlags], sideSlot(mgr, qi), hex);
    }

    // Which quad the game's lookup answers with, here and in the middle of the newest pool.
    uint8_t fq[kQuad];
    const char* what = "none";
    int fi = firstQuadAt(pPos.x, pPos.y, fq, what);
    if (fi >= 0) SL::event("WATER", "probe: lookup here hits quad #%d (%s) h=%.2f shape=%u flags=%02X", fi, what,
                           rdF(fq + kQuadHeight), (unsigned)fq[kQuadShape], (unsigned)fq[kQuadFlags]);
    else SL::event("WATER", "probe: lookup here hits no quad");

    const Ped me = N::PLAYER::PLAYER_PED_ID();
    float h1 = 0.0f, h2 = 0.0f;
    const bool w1 = N::WEATHER::GET_WATER_HEIGHT(pPos, &h1);
    const bool w2 = N::WEATHER::GET_WATER_HEIGHT_NO_WAVES(pPos, &h2);
    SL::event("WATER", "probe: me (%.1f, %.1f, %.1f) GET_WATER_HEIGHT=%d h=%.2f | NO_WAVES=%d h=%.2f (wave %+.2f) | in water=%d swimming=%d submerged=%.2f",
              pPos.x, pPos.y, pPos.z, w1 ? 1 : 0, h1, w2 ? 1 : 0, h2, (w1 && w2) ? h1 - h2 : 0.0f, N::ENTITY::IS_ENTITY_IN_WATER(me) ? 1 : 0,
              N::PED::IS_PED_SWIMMING(me) ? 1 : 0, N::ENTITY::GET_ENTITY_SUBMERGED_LEVEL(me));

    if (!g_pools.empty()) {
        const Pool& p = g_pools.back();
        fi = firstQuadAt(p.cx, p.cy, fq, what);
        const Vec3 c{ p.cx, p.cy, p.z - 0.5f };
        float hc = 0.0f, hn = 0.0f;
        const bool wc = N::WEATHER::GET_WATER_HEIGHT(c, &hc);
        const bool wn = N::WEATHER::GET_WATER_HEIGHT_NO_WAVES(c, &hn);
        SL::event("WATER", "probe: newest pool centre (%.0f, %.0f) surface %.2f | lookup hits #%d (%s) | GET_WATER_HEIGHT=%d h=%.2f | NO_WAVES=%d h=%.2f",
                  p.cx, p.cy, p.z, fi, what, wc ? 1 : 0, hc, wn ? 1 : 0, hn);
    }
    logWaves();
    pushToast("Water probe written to ShadesScene.log");
}

float clampedLevel(float z) { return std::clamp(z, -60.0f, 600.0f); }

// ---- Wave Surface: copies of the game's animated beach water model over placed water ---------------------------
constexpr uint64_t kWaveKey      = 0xB8AA5684CB4F4EFDULL;
constexpr uint32_t kWaveHash     = 0x830C9B7Au;
constexpr float    kWaveHalfX    = 79.44f, kWaveHalfY = 18.62f;   // footprint at scale 1 (Buildings catalog box)
constexpr int      kMaxWaveTiles = 64;                            // all placed water together
constexpr int      kWaveTagBase  = 0x57A00000;                    // far above Scene Creator uids: tags never clash
constexpr int      kFloodWaveNx  = 3, kFloodWaveNy = 12;          // World Flood: 477 x 447 m of waves around you
constexpr float    kFloodWaveFollowM = 100.0f;
constexpr int      kWaveLod      = 2000;
constexpr float    kWaveLift     = 0.15f;   // copies sit just above the flat placed water, never level with it

struct WaveTile {
    int     tag = 0;
    int     owner = 0;          // pool id, or -1 for World Flood
    int     idx = 0;            // copy number within its owner
    float   x = 0, y = 0, headingDeg = 0, s = 1, sz = 1;
    Entity  ent{};
    uint8_t state = 0;          // 0 waiting to be queued, 1 queued, 2 placed, 3 given up
    uint8_t tries = 0;
    float   placedZ = -1e9f;    // height last written (-1e9: not placed yet)
};

std::vector<WaveTile> g_wave;
int   g_waveSerial = 0;
bool  g_waveOn = false;
int   g_waveQueueFails = 0;               // spawner refused the model this many times in a row
DWORD g_waveRetryAt = 0;
int   g_waveFailLogs = 0;

struct WaveLayout { int nx = 1, ny = 1; float s = 1.0f; bool turn = false; };

// How many copies cover a w x l (east-west x north-south) area, and at what scale. The model is 4.3 times longer
// than wide, so copies sit side by side along its short side; 'turn' lays the long side north-south instead.
WaveLayout fitWaves(float w, float l) {
    WaveLayout best;
    float bestErr = 1e9f;
    for (int t = 0; t < 2; ++t) {
        const float along = t ? l : w, across = t ? w : l;
        for (int nx = 1; nx <= 6; ++nx) {
            const float s = along / ((float)nx * 2.0f * kWaveHalfX);
            if (s < 0.02f || s > 3.0f) continue;
            const int ny = std::max(1, (int)std::lround(across / (2.0f * kWaveHalfY * s)));
            if (nx * ny > 24) continue;
            const float err = std::fabs((float)ny * 2.0f * kWaveHalfY * s - across) / across + 0.01f * (float)(nx * ny);
            if (err < bestErr) { bestErr = err; best = WaveLayout{ nx, ny, s, t == 1 }; }
        }
    }
    return best;
}

void addWaveLayout(std::vector<WaveTile>& out, int owner, float cx, float cy, const WaveLayout& L) {
    const float tw = 2.0f * kWaveHalfX * L.s, th = 2.0f * kWaveHalfY * L.s;
    for (int i = 0; i < L.nx; ++i) {
        for (int j = 0; j < L.ny; ++j) {
            const float u = ((float)i + 0.5f) * tw - (float)L.nx * tw * 0.5f;   // along the model's long side
            const float v = ((float)j + 0.5f) * th - (float)L.ny * th * 0.5f;
            WaveTile t;
            t.owner = owner;
            t.idx = i * L.ny + j;
            t.x = cx + (L.turn ? -v : u);   // heading 90: the long side points north
            t.y = cy + (L.turn ? u : v);
            t.headingDeg = L.turn ? 90.0f : 0.0f;
            t.s = L.s;
            t.sz = std::min(L.s, 1.0f);     // smaller copies get smaller waves, bigger ones not taller waves
            out.push_back(t);
        }
    }
}

// Copies wanted right now: World Flood first, then the newest pools.
void wantedWaves(const ShadesState& s, std::vector<WaveTile>& out) {
    out.clear();
    if (!s.waterWaveMesh) return;
    if (g_flood.on) addWaveLayout(out, -1, g_waveCx, g_waveCy, WaveLayout{ kFloodWaveNx, kFloodWaveNy, 1.0f, false });
    for (auto it = g_pools.rbegin(); it != g_pools.rend(); ++it)
        addWaveLayout(out, it->id, it->cx, it->cy, fitWaves(it->hx * 2.0f, it->hy * 2.0f));
    if ((int)out.size() > kMaxWaveTiles) out.resize(kMaxWaveTiles);
}

bool waveOwnerZ(int owner, float& z) {
    if (owner == -1) {
        if (!g_flood.on) return false;
        z = g_flood.level;
        return true;
    }
    for (const Pool& p : g_pools) if (p.id == owner) { z = p.z; return true; }
    return false;
}

void deleteWaveEnt(Entity e) {
    if (!e.valid() || !N::ENTITY::DOES_ENTITY_EXIST(e)) return;
    N::ENTITY::SET_ENTITY_VISIBLE(e, false);
    N::ENTITY::FREEZE_ENTITY_POSITION(e, true);
    Entity copy = e;
    X::deleteEntity(copy);
    if (copy.valid() && N::ENTITY::DOES_ENTITY_EXIST(copy)) {
        X::setEntityAsNoLongerNeeded(copy);
        if (copy.valid() && N::ENTITY::DOES_ENTITY_EXIST(copy)) N::ENTITY::SET_ENTITY_COORDS(copy, Vec3{ 0.0f, 0.0f, -500.0f });
    }
}

void dropWave(WaveTile& t) {
    if (t.state == 1) spawner::cancelSceneSpawnByTag(t.tag);   // a copy already on its way is deleted on arrival
    if (t.state == 2) deleteWaveEnt(t.ent);
    t.ent = Entity{};
    t.state = 3;
}

void dropAllWaves() {
    std::vector<WaveTile> old;
    old.swap(g_wave);   // callbacks fired by the cancels below must not find these any more
    for (WaveTile& t : old) dropWave(t);
    g_waveDirty = true;
}

// The spawner's answer for one queued copy (script thread, from its tick).
void onWaveSpawned(int tag, Entity ent, bool ok, uint32_t /*hash32*/, const std::string& /*label*/) {
    WaveTile* t = nullptr;
    for (WaveTile& w : g_wave) if (w.tag == tag) { t = &w; break; }
    if (!t || t->state != 1) {
        if (ok && ent.valid()) deleteWaveEnt(ent);   // its water was removed meanwhile
        return;
    }
    if (!ok || !ent.valid()) {
        t->state = ++t->tries >= 3 ? 3 : 0;
        if (t->state == 3 && g_waveFailLogs++ < 4) SL::event("WATER", "wave surface copy %d did not spawn (3 tries)", t->idx);
        return;
    }
    t->ent = ent;
    t->state = 2;
    t->placedZ = -1e9f;
    X::setEntityCollision(ent, false, false);
    N::ENTITY::FREEZE_ENTITY_POSITION(ent, true);
    X::setEntityLodDist(ent, kWaveLod);
}

// Matches the copies to the water: kept copies keep their entity, new ones are queued, the rest are deleted.
void syncWaves(const ShadesState& s) {
    std::vector<WaveTile> want;
    wantedWaves(s, want);
    std::vector<WaveTile> old;
    old.swap(g_wave);
    std::vector<char> kept(old.size(), 0);
    for (WaveTile& w : want) {
        for (size_t i = 0; i < old.size(); ++i) {
            const WaveTile& o = old[i];
            if (kept[i] || o.state == 3 || o.owner != w.owner || o.idx != w.idx) continue;
            kept[i] = 1;
            const bool moved = o.x != w.x || o.y != w.y || o.s != w.s || o.headingDeg != w.headingDeg;
            w.tag = o.tag;
            w.ent = o.ent;
            w.state = o.state;
            w.tries = o.tries;
            w.placedZ = moved ? -1e9f : o.placedZ;
            break;
        }
        if (w.tag == 0) w.tag = kWaveTagBase + (g_waveSerial++ & 0x000FFFFF);
    }
    g_wave = std::move(want);
    for (size_t i = 0; i < old.size(); ++i) if (!kept[i]) dropWave(old[i]);
}

void placeWave(WaveTile& t, float z) {
    if (!t.ent.valid() || !N::ENTITY::DOES_ENTITY_EXIST(t.ent)) {   // gone (deleted by the game): spawn it again
        t.ent = Entity{};
        t.state = 0;
        return;
    }
    const bool first = t.placedZ < -1e8f;
    N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(t.ent, Vec3{ t.x, t.y, z });
    if (first) N::ENTITY::SET_ENTITY_ROTATION(t.ent, Vec3{ 0.0f, 0.0f, t.headingDeg * (kPi / 180.0f) }, 2, true);
    if (t.s != 1.0f || t.sz != 1.0f) R::setEntityScaleNative(t.ent, t.s, t.sz, false);
    t.placedZ = z;
}

void tickWaves(ShadesState& s, Vec3 pPos, DWORD now) {
    if (s.waterWaveMesh != g_waveOn) {
        g_waveOn = s.waterWaveMesh;
        g_waveQueueFails = 0;
        g_waveDirty = true;
    }
    if (g_flood.on && g_waveOn && std::hypot(pPos.x - g_waveCx, pPos.y - g_waveCy) > kFloodWaveFollowM) {
        g_waveCx = std::round(pPos.x / 50.0f) * 50.0f;
        g_waveCy = std::round(pPos.y / 50.0f) * 50.0f;
        g_waveDirty = true;
    }
    if (g_waveDirty) {
        g_waveDirty = false;
        syncWaves(s);
    }
    if (g_wave.empty()) return;

    // A few copies at a time go to the spawner, leaving room in its queue for the Scene Creator.
    if ((int)(now - g_waveRetryAt) >= 0 && g_waveQueueFails < 3 && spawner::isPoolsEnumerated()) {
        int queued = 0;
        for (WaveTile& t : g_wave) {
            if (t.state != 0) continue;
            if (queued >= 2 || spawner::getSceneSpawnQueueCount() >= 24) break;
            float z = 0.0f;
            if (!waveOwnerZ(t.owner, z)) continue;
            if (spawner::enqueueSceneObjectByKey64(kWaveKey, kWaveHash, "Real Water wave surface", Vec3{ t.x, t.y, z },
                                                   t.headingDeg, t.tag, &onWaveSpawned)) {
                t.state = 1;
                g_waveQueueFails = 0;
                ++queued;
            } else {
                g_waveRetryAt = now + 2000;
                if (++g_waveQueueFails >= 3) SL::event("WATER", "wave surface model 0x%08X is not available - Wave Surface stays off", kWaveHash);
                break;
            }
        }
    }

    // Follow the water's height: Raise/Lower, Rising Flood, Swell and Wave Surface Height.
    const float lift = kWaveLift + std::clamp(s.waterWaveMeshZ, -10.0f, 10.0f) + g_swell;
    for (WaveTile& t : g_wave) {
        if (t.state != 2) continue;
        float z = 0.0f;
        if (!waveOwnerZ(t.owner, z)) continue;
        z += lift;
        if (std::fabs(z - t.placedZ) > 0.01f) placeWave(t, z);
    }
}

int wavesPlaced() {
    int n = 0;
    for (const WaveTile& t : g_wave) n += t.state == 2 ? 1 : 0;
    return n;
}

void logWaves() {
    int st[4] = {};
    for (const WaveTile& t : g_wave) ++st[t.state & 3];
    SL::event("WATER", "probe: wave surface %d copies (waiting %d, queued %d, placed %d, gave up %d), queue fails %d", (int)g_wave.size(),
              st[0], st[1], st[2], st[3], g_waveQueueFails);
    for (const WaveTile& t : g_wave) {
        if (t.state != 2) continue;
        const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(t.ent, false);
        float sxy = 0.0f, sz = 0.0f;
        const bool gotScale = R::getEntityScaleNative(t.ent, sxy, sz);
        SL::event("WATER", "probe: first placed copy owner %d at (%.1f, %.1f, %.2f) wanted z %.2f, scale %.3f/%.3f (entity %s %.3f/%.3f) heading %.0f, visible=%d",
                  t.owner, at.x, at.y, at.z, t.placedZ, t.s, t.sz, gotScale ? "has" : "unreadable", sxy, sz, t.headingDeg,
                  N::ENTITY::IS_ENTITY_VISIBLE(t.ent) ? 1 : 0);
        break;
    }
}

} // namespace

void tick(ShadesState& s, HudSnapshot& snap, Ped /*player*/, Vec3 pPos) {
    const DWORD now = nowMs();

    // The game rebuilt or reloaded its water (new session, loading screen): our pointer is gone, so just forget.
    // Otherwise put our water back on any tile the game rewrote.
    if (g_installed && (int)(now - g_nextCheck) >= 0) {
        g_nextCheck = now + kWatchMs;
        if (!stillOurs()) {
            forget("the game reloaded its water");
            pushToast("The game reloaded its water - placed water was cleared");
        } else {
            watchTiles();
        }
    }

    // Placed water keeps its own world height when the sea level moves (Ocean Level slider).
    if (g_installed && g_half >= 0) {
        const float off = seaOffset();
        if (std::fabs(off - g_rawOffset) > 0.01f) g_rawOffset = off;
    }

    // World Flood follows you, and picks up a new radius.
    if (g_flood.on) {
        const float r = std::clamp(s.waterFloodRadius, kFloodMinR, kFloodMaxR);
        if (std::fabs(r - g_flood.radius) > 1.0f) { g_flood.radius = r; g_dirty = true; }
        if (std::hypot(pPos.x - g_flood.cx, pPos.y - g_flood.cy) > kFloodFollowM) {
            g_flood.cx = pPos.x; g_flood.cy = pPos.y;
            g_dirty = true;
        }
    }

    // Swell: every placed surface slowly rises and falls together.
    float swell = 0.0f;
    if (FG_SCOPE(s.waterSwell); s.waterSwell && g_installed && (g_flood.on || !g_pools.empty())) {
        const float amp = std::clamp(s.waterSwellHeight, 0.05f, 3.0f);
        const double period = std::clamp((double)s.waterSwellPeriod, 2.0, 30.0);
        swell = amp * (float)std::sin(2.0 * (double)kPi * std::fmod((double)now * 0.001, period) / period);
    }
    g_swell = swell;

    // Rising flood: the world flood (or else the newest pool) climbs until Rise Up To above where it started.
    if (FG_SCOPE(s.waterRising); s.waterRising && g_installed && (g_flood.on || !g_pools.empty())) {
        if (g_lastRise == 0) g_lastRise = now;
        const float dt = (float)(now - g_lastRise) * 0.001f;
        if (dt >= 0.05f) {
            g_lastRise = now;
            const float step = std::clamp(s.waterRiseSpeed, 0.05f, 5.0f) * std::min(dt, 0.5f);
            const float up = std::clamp(s.waterRiseMax, 1.0f, 150.0f);
            if (g_flood.on) {
                const float target = clampedLevel(g_flood.startLevel + up);
                if (g_flood.level < target) g_flood.level = std::min(target, g_flood.level + step);
            } else {
                Pool& p = g_pools.back();
                const float target = clampedLevel(p.startZ + up);
                if (p.z < target) p.z = std::min(target, p.z + step);
            }
        }
    } else {
        g_lastRise = 0;
    }

    if (g_installed && g_half >= 0 && orderBroken()) g_dirty = true;

    // Rebuild into the spare half at most once every kBuildGapMs (see rebuild()); otherwise just move heights.
    // Tiles only point at our slots once the draw fix is live and settled (see visReady()).
    bool built = false;
    const bool wantWater = g_flood.on || !g_pools.empty();
    const int vis = (g_dirty && g_installed && wantWater) ? visReady(now) : 1;
    if (vis < 0) {
        g_pools.clear();
        g_flood = Flood{};
        dropAllWaves();
        if (stillOurs()) uninstall(); else forget("draw fix unavailable");
        pushToast(std::string("Water: ") + (g_err[0] ? g_err : "not available"));
    } else if (g_dirty && vis == 1 && (int)(now - g_nextBuild) >= 0) {
        g_dirty = false;
        g_nextBuild = now + kBuildGapMs;
        if (g_installed && ownershipOk()) {
            if (!wantWater) uninstall();
            else rebuild();
            built = true;
        }
    }
    if (!built && g_installed) writeAllHeights();

    {
        FG_SCOPE(s.waterWaveMesh);   // a fault in the wave surface code switches only Wave Surface off
        tickWaves(s, pPos, now);
    }

    char flood[48] = "", pools[48] = "", waves[24] = "";
    if (g_flood.on) std::snprintf(flood, sizeof(flood), "Flood %.1f m, %.0f m around you", g_flood.level, g_flood.radius);
    if (!g_pools.empty()) std::snprintf(pools, sizeof(pools), "%d pool%s, newest %.1f m", (int)g_pools.size(), g_pools.size() == 1 ? "" : "s", g_pools.back().z);
    if (g_err[0] && g_pools.empty() && !g_flood.on) std::snprintf(snap.waterStatus, sizeof(snap.waterStatus), "%s", g_err);
    else if (g_pools.empty() && !g_flood.on) std::snprintf(snap.waterStatus, sizeof(snap.waterStatus), "No placed water");
    else {
        if (s.waterWaveMesh && g_waveQueueFails >= 3) std::snprintf(waves, sizeof(waves), " | waves unavailable");
        else if (!g_wave.empty()) std::snprintf(waves, sizeof(waves), " | waves %d/%d", wavesPlaced(), (int)g_wave.size());
        std::snprintf(snap.waterStatus, sizeof(snap.waterStatus), "%s%s%s%s%s%s", flood, (flood[0] && pools[0]) ? " | " : "", pools,
                      waves, g_swell != 0.0f ? " | swell" : "", g_dirty ? " | updating" : "");
    }
}

bool handleAction(ActionId act, ShadesState& s, Ped player, Vec3 pPos) {
    switch (act) {
        case ActionId::WaterPlacePool: {
            const PoolSpec spec{ s.waterPoolSize, s.waterPoolLength, s.waterPoolDepth, s.waterPoolAhead, s.waterPoolRound, s.waterLookIdx == 1 };
            if (addPool(player, pPos, spec)) pushToast("Water placed - swim in it or drive a boat on it");
            return true;
        }
        case ActionId::WaterFloodHere: {
            const PoolSpec spec{ 300.0f, 300.0f, std::max(6.0f, s.waterPoolDepth), false, false, s.waterLookIdx == 1 };
            if (addPool(player, pPos, spec)) pushToast("Flooded 300 m around you");
            return true;
        }
        case ActionId::WaterWorldFlood:
            if (g_flood.on) {
                endFlood();
                pushToast("World flood ended");
            } else if (startFlood(s, pPos)) {
                pushToast("World flood: " + std::to_string((int)std::lround(g_flood.level)) + " m high, " +
                          std::to_string((int)std::lround(g_flood.radius)) + " m around you, follows you. Press again to end it");
            }
            return true;
        case ActionId::WaterRaiseLast:
        case ActionId::WaterLowerLast: {
            const float d = act == ActionId::WaterRaiseLast ? 1.0f : -1.0f;
            if (g_flood.on) {
                g_flood.level = clampedLevel(g_flood.level + d);
                writeAllHeights();
                pushToast("World flood now at " + std::to_string((int)std::lround(g_flood.level)) + " m");
                return true;
            }
            if (g_pools.empty()) { pushToast("Place some water first"); return true; }
            Pool& p = g_pools.back();
            p.z = clampedLevel(p.z + d);
            writeAllHeights();
            pushToast("Water surface now at " + std::to_string((int)std::lround(p.z)) + " m");
            return true;
        }
        case ActionId::WaterRemoveLast:
            if (g_flood.on) {
                endFlood();
                pushToast("World flood ended");
                return true;
            }
            if (g_pools.empty()) { pushToast("No placed water"); return true; }
            g_pools.pop_back();
            g_dirty = true;
            g_waveDirty = true;
            pushToast("Removed the newest water");
            return true;
        case ActionId::WaterClearAll:
            if (g_pools.empty() && !g_installed && !g_flood.on) { pushToast("No placed water"); return true; }
            g_pools.clear();
            endFlood();
            dropAllWaves();
            g_dirty = true;
            pushToast("All placed water removed");
            return true;
        case ActionId::WaterProbe:
            probe(pPos);
            return true;
        default:
            return false;
    }
}

void shutdownRestore() {
    dropAllWaves();
    g_waveDirty = false;
    if (g_installed && stillOurs()) uninstall();
    else g_installed = false;
    visRestore();   // after the tiles: nothing points past the game's arrays any more
    g_pools.clear();
    g_flood = Flood{};
    g_orig.clear();
    g_written.clear();
    g_half = -1;
    g_swell = 0.0f;
    g_dirty = false;
}

} // namespace shades::features::water_place
