#include "features/terrain_probe_fx.h"

#ifndef SHVI_STATIC
#include "engine/rage_engine.h"
#include "natives.h"
#endif
#include "engine/scene_log.h"
#include "engine/sig_scan.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace shades::features::terrain_probe {

namespace {

namespace E  = shades::engine;
namespace SL = shades::engine::scene_log;

// ---- Layout (game_scarlett_master.exe 1.0.2.1, see docs/terraform_research.md) ------------------------------------
// Physics level [0x0ABBF348]: +0x10 u16 max instances, +0x28 entries of 16 bytes (+0 phInst*, +8 u16 generation).
// phInst +0x08 archetype; archetype +0x20 phBound. phBound +0x10 u8 type, +0x20 box max, +0x30 box min (local).
// Composite (type 6): +0x70 phBound** children, +0x9A u16 child count. Heightfield (type 11): +0x70 f32 vertical
// step, +0x74/+0x78 i32 points x/y, +0x7C/+0x80 f32 cell size, +0x88 u8* heights, +0x90 u8* materials,
// +0x98 i32 point count. The instance matrix offset is not known statically: it is found at run time by looking
// for the player's own position inside the player's phInst (fwEntity +0x38).
constexpr uintptr_t kLevelGlobal   = 0x0ABBF348;
constexpr uintptr_t kHmOrigin      = 0x076D5AF0;   // vec4
constexpr uintptr_t kHmTileSize    = 0x076D5B10;   // 2 floats
constexpr uintptr_t kHmCounts      = 0x076D5B30;   // 2 u32 (x, y)
constexpr uintptr_t kHmSlotCap     = 0x076D5B40;   // u32
constexpr uintptr_t kHmSlotUsed    = 0x076D5B44;   // u32
constexpr uintptr_t kHmSlots       = 0x076D5B48;   // u32* (low 22 bits = store slot, 0x3FFFFF none)
constexpr uintptr_t kHmFallback    = 0x076D58D0;   // fallback_heightmap.dat object
constexpr uintptr_t kHmStore       = 0x08002788;   // HeightMapStore (pool: +0x38 base, +0x40 stride, +0x60 used bits)
constexpr uintptr_t kTerrainShader = 0x08420818;   // terrain_geometry effect
constexpr uintptr_t kTerrainBufA   = 0x08420838;
constexpr uintptr_t kTerrainBufB   = 0x08420848;
constexpr uintptr_t kTerrainBufC   = 0x08420850;
constexpr uintptr_t kTerrainListIx = 0x0A210D14;   // i32 current buffer
constexpr uintptr_t kTerrainList   = 0x0999B440;   // + idx*16 + 0x3054 = patch count
constexpr uint8_t   kTypeComposite = 6, kTypeHeightfield = 11;

struct Sig { uintptr_t rva; uint8_t b[9]; uint8_t n; };
constexpr Sig kSigs[] = {
    { 0x03EB1C2D, { 0x48, 0x8B, 0x0D, 0x14, 0xD7, 0xD0, 0x06 }, 7 },               // mov rcx,[physics level]
    { 0x001A5B99, { 0x44, 0x0F, 0xB7, 0x40, 0x10 }, 5 },                            // level max instances +0x10
    { 0x0006BA9D, { 0x48, 0x8B, 0x41, 0x08, 0x48, 0x8B, 0x58, 0x20 }, 8 },          // inst+8 archetype, +0x20 bound
    { 0x0006BAAA, { 0x80, 0x7B, 0x10, 0x06 }, 4 },                                  // type byte +0x10, 6 = composite
    { 0x0006BAC6, { 0x66, 0x3B, 0x83, 0x9A, 0x00, 0x00, 0x00 }, 7 },                // composite child count +0x9A
    { 0x0006BACF, { 0x48, 0x8B, 0x4B, 0x70 }, 4 },                                  // composite children +0x70
    { 0x0006BADF, { 0xC5, 0xF8, 0x28, 0x43, 0x30 }, 5 },                            // box min +0x30
    { 0x0006BAEA, { 0xC5, 0xF8, 0x28, 0x43, 0x20 }, 5 },                            // box max +0x20
    { 0x047C2BAA, { 0xC6, 0x46, 0x10, 0x0B }, 4 },                                  // heightfield type 11
    { 0x047D116D, { 0xC5, 0xFA, 0x11, 0x47, 0x70 }, 5 },                            // heightfield step +0x70
    { 0x047D1207, { 0x48, 0x89, 0x87, 0x88, 0x00, 0x00, 0x00 }, 7 },                // heightfield heights +0x88
    { 0x026746AC, { 0x4C, 0x8B, 0x2D, 0x7D, 0x14, 0x06, 0x05 }, 7 },                // height tile counts
    { 0x02674835, { 0x48, 0x8B, 0x35, 0x0C, 0x13, 0x06, 0x05 }, 7 },                // height tile slots
    { 0x0267486F, { 0x48, 0x8D, 0x0D, 0x12, 0xDF, 0x98, 0x05 }, 7 },                // HeightMapStore
    { 0x02674888, { 0x48, 0x8B, 0x48, 0x10 }, 4 },                                  // tile object +0x10
    { 0x0267471F, { 0xC5, 0xF8, 0x28, 0x25, 0xC9, 0x13, 0x06, 0x05 }, 8 },          // height tile origin
    { 0x02674752, { 0xC5, 0xFB, 0x10, 0x15, 0xB6, 0x13, 0x06, 0x05 }, 8 },          // height tile size
    { 0x04DA24AE, { 0x48, 0x8B, 0x51, 0x60 }, 4 },                                  // store used bits +0x60
    { 0x04DA24CB, { 0x0F, 0xAF, 0x41, 0x40, 0x48, 0x03, 0x41, 0x38 }, 8 },          // store stride +0x40, base +0x38
    { 0x00E4B76C, { 0x48, 0x63, 0x05, 0xA1, 0x55, 0x3C, 0x09 }, 7 },                // terrain list index
    { 0x00E4B77E, { 0x83, 0xBC, 0x38, 0x54, 0x30, 0x00, 0x00, 0x00 }, 8 },          // terrain list count +0x3054
    { 0x02674BA6, { 0x4C, 0x8B, 0x46, 0x50 }, 4 },                                  // height grid byte data +0x50
    { 0x02674BC6, { 0x48, 0x8B, 0x56, 0x48 }, 4 },                                  // height grid row table +0x48
    { 0x02674CEA, { 0xC5, 0xFA, 0x10, 0x46, 0x18 }, 5 },                            // height grid min z +0x18
    { 0x02674CEF, { 0xC5, 0xFA, 0x10, 0x4E, 0x30 }, 5 },                            // height grid range +0x30
    { 0x0559F9A8, { 0x48, 0x8D, 0x96, 0x88, 0x00, 0x00, 0x00 }, 7 },                // polyhedron polygons +0x88
    { 0x0559F9D0, { 0x48, 0x8D, 0x96, 0xB0, 0x00, 0x00, 0x00 }, 7 },                // polyhedron vertices +0xB0
    { 0x00834F29, { 0x48, 0x63, 0x81, 0xD4, 0x00, 0x00, 0x00 }, 7 },                // polygon count +0xD4
    { 0x00834F94, { 0xC5, 0xF8, 0x28, 0x90, 0x90, 0x00, 0x00, 0x00 }, 8 },          // vertex scale +0x90
    { 0x00834F9C, { 0xC5, 0xF8, 0x28, 0xA0, 0xA0, 0x00, 0x00, 0x00 }, 8 },          // vertex offset +0xA0
    { 0x00834FAC, { 0x0F, 0xB7, 0x4C, 0x16, 0x08 }, 5 },                            // triangle index 2 at +8
    { 0x00834FEC, { 0x0F, 0xB7, 0x44, 0x16, 0x04 }, 5 },                            // triangle index 0 at +4
    { 0x00834F4C, { 0x41, 0xF6, 0x46, 0x03, 0x07 }, 5 },                            // polygon type = byte +3 & 7
    { 0x00834BCA, { 0x48, 0x8D, 0x96, 0x38, 0x01, 0x00, 0x00 }, 7 },                // BVH block +0x138
    { 0x00834BD9, { 0x48, 0x8D, 0x96, 0x48, 0x01, 0x00, 0x00 }, 7 },                // BVH block +0x148
};
constexpr uintptr_t kMapInstVt = 0x0651C380;   // instance class of every static terrain/road collision piece seen in game

const char* typeName(int t) {
    switch (t) {
        case 0: return "sphere";       case 1: return "capsule";    case 2: return "type2";
        case 3: return "box";          case 4: return "geometry?";  case 5: return "bvh?";
        case 6: return "composite";    case 7: return "type7(ext)"; case 8: return "type8";
        case 9: return "type9";        case 10: return "type10(ext)"; case 11: return "HEIGHTFIELD";
        case 12: return "type12(ext)"; case 13: return "type13";    case 14: return "type14";
        default: return "unknown";
    }
}

bool validPtr(uintptr_t a) { return a >= 0x10000ULL && a <= 0x7FFFFFFEFFFFULL; }
bool finite3(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

template <typename T> bool rd(uintptr_t a, T& v) { return validPtr(a) && E::safeRead<T>(a, v); }

// Hex dump of n bytes at addr as lines of 64 bytes (log lines are capped at ~480 chars).
void hexDump(const char* what, uintptr_t addr, size_t n) {
    std::vector<uint8_t> b(n);
    if (!validPtr(addr) || !E::safeReadBytes(addr, b.data(), n)) {
        SL::event("TERRAIN", "%s @%p: unreadable", what, (void*)addr);
        return;
    }
    for (size_t off = 0; off < n; off += 64) {
        char line[64 * 2 + 16 + 1] = "";
        size_t p = 0;
        for (size_t i = off; i < std::min(n, off + 64); ++i) {
            p += std::snprintf(line + p, sizeof(line) - p, "%02X", b[i]);
            if ((i & 15) == 15 && i + 1 < std::min(n, off + 64)) line[p++] = ' ', line[p] = 0;
        }
        SL::event("TERRAIN", "%s @%p +%03zX: %s", what, (void*)addr, off, line);
    }
}

struct Box { float mn[3], mx[3]; };

bool readBound(uintptr_t b, int& type, Box& box) {
    uint8_t h[0x40];
    if (!validPtr(b) || !E::safeReadBytes(b, h, sizeof(h))) return false;
    type = h[0x10];
    std::memcpy(box.mx, h + 0x20, 12);
    std::memcpy(box.mn, h + 0x30, 12);
    return finite3(box.mn) && finite3(box.mx);
}

bool holdsXY(const Box& b, float x, float y, float m) {
    return x >= b.mn[0] - m && x <= b.mx[0] + m && y >= b.mn[1] - m && y <= b.mx[1] + m;
}

Box shifted(const Box& b, const float* t) {
    Box r = b;
    for (int i = 0; i < 3; ++i) { r.mn[i] += t[i]; r.mx[i] += t[i]; }
    return r;
}

float area(const Box& b) { return (b.mx[0] - b.mn[0]) * (b.mx[1] - b.mn[1]); }

// Finds where the instance matrix keeps its position: the offset inside the player's phInst that holds the
// player's coordinates. Returns 0 when not found (then all instances are treated as unmoved).
size_t findMatrixOffset(const ProbeIn& in, uintptr_t& playerInst) {
    playerInst = 0;
    if (!validPtr(in.playerPed) || !rd<uintptr_t>(in.playerPed + 0x38, playerInst) || !validPtr(playerInst)) return 0;
    for (size_t off = 0x10; off <= 0x1F0; off += 0x10) {
        float v[3];
        if (!E::safeReadBytes(playerInst + off, v, sizeof(v)) || !finite3(v)) continue;
        if (std::fabs(v[0] - in.px) < 0.75f && std::fabs(v[1] - in.py) < 0.75f && std::fabs(v[2] - in.pz) < 2.0f) return off;
    }
    return 0;
}

// Heightfield detail + the height stored at the player's x/y.
void logHeightfield(const char* who, uintptr_t b, const Box& world, float px, float py, float groundZ) {
    uint8_t h[0x30];
    if (!E::safeReadBytes(b + 0x70, h, sizeof(h))) { SL::event("TERRAIN", "%s heightfield @%p unreadable", who, (void*)b); return; }
    float step, csx, csy; int32_t nx, ny, total; uintptr_t hp, mp;
    std::memcpy(&step, h + 0x00, 4); std::memcpy(&nx, h + 0x04, 4); std::memcpy(&ny, h + 0x08, 4);
    std::memcpy(&csx, h + 0x0C, 4);  std::memcpy(&csy, h + 0x10, 4); std::memcpy(&hp, h + 0x18, 8);
    std::memcpy(&mp, h + 0x20, 8);   std::memcpy(&total, h + 0x28, 4);
    SL::event("TERRAIN", "%s HEIGHTFIELD @%p step=%.3f points %dx%d (total %d) cell %.3fx%.3f heights=%p materials=%p",
              who, (void*)b, step, nx, ny, total, csx, csy, (void*)hp, (void*)mp);
    if (!(csx > 0.0f && csy > 0.0f) || nx <= 0 || ny <= 0 || !validPtr(hp)) return;
    const int cx = (int)std::floor((px - world.mn[0]) / csx), cy = (int)std::floor((py - world.mn[1]) / csy);
    if (cx < 0 || cy < 0 || cx >= nx || cy >= ny) { SL::event("TERRAIN", "%s   my cell %d,%d is outside the grid", who, cx, cy); return; }
    uint8_t hv = 0, mv = 0;
    const size_t idx = (size_t)cy * (size_t)nx + (size_t)cx;
    E::safeRead<uint8_t>(hp + idx, hv);
    if (validPtr(mp)) E::safeRead<uint8_t>(mp + idx, mv);
    SL::event("TERRAIN", "%s   my cell %d,%d: height byte %u -> %.2f m (box min z + byte*step), material %u | ground %.2f",
              who, cx, cy, (unsigned)hv, world.mn[2] + hv * step, (unsigned)mv, groundZ);
    hexDump("  heights row", hp + (size_t)cy * (size_t)nx + (size_t)std::max(0, cx - 16), 32);
}

// Height tile grid (read by 0x02674A20): +0x00 u32 cols, +0x04 u32 rows, +0x08 f32 cell x/y, +0x10 f32 min x,y,z,
// +0x1C/+0x20/+0x24 max x,y,z, +0x30 f32 height range, +0x48 row table {u16 first col, u16 count, i32 offset},
// +0x50 u8 data (height = min z + byte/255 * range), +0x58 a second byte array (max heights?).
void logHeightTileCell(uintptr_t g, float px, float py, float groundZ) {
    uint8_t h[0x60];
    if (!E::safeReadBytes(g, h, sizeof(h))) return;
    uint32_t cols, rows; float cell[2], mn[3], range; uintptr_t rowTab, data, data2;
    std::memcpy(&cols, h, 4); std::memcpy(&rows, h + 4, 4); std::memcpy(cell, h + 8, 8); std::memcpy(mn, h + 0x10, 12);
    std::memcpy(&range, h + 0x30, 4); std::memcpy(&rowTab, h + 0x48, 8); std::memcpy(&data, h + 0x50, 8); std::memcpy(&data2, h + 0x58, 8);
    if (!(cell[0] > 0 && cell[1] > 0) || cols == 0 || rows == 0 || cols > 4096 || rows > 4096) {
        SL::event("TERRAIN", "  height cell: header doesn't look like a grid (%u x %u, cell %.2f)", cols, rows, cell[0]);
        return;
    }
    const int cx = (int)std::floor((px - mn[0]) / cell[0]), cy = (int)std::floor((py - mn[1]) / cell[1]);
    if (cx < 0 || cy < 0 || cx >= (int)cols || cy >= (int)rows) { SL::event("TERRAIN", "  height cell %d,%d outside %ux%u", cx, cy, cols, rows); return; }
    uint16_t first = 0, n = 0; int32_t off = 0;
    if (!validPtr(rowTab) || !rd<uint16_t>(rowTab + (size_t)cy * 8, first) || !rd<uint16_t>(rowTab + (size_t)cy * 8 + 2, n) ||
        !rd<int32_t>(rowTab + (size_t)cy * 8 + 4, off)) { SL::event("TERRAIN", "  height cell: row table unreadable"); return; }
    const bool inRow = cx >= first && cx < first + n;
    uint8_t v = 0, v2 = 0;
    const bool ok = inRow && validPtr(data) && rd<uint8_t>(data + (intptr_t)off + cx, v);
    if (inRow && validPtr(data2)) rd<uint8_t>(data2 + (intptr_t)off + cx, v2);
    SL::event("TERRAIN", "  height cell %d,%d (%ux%u of %.0f m, row cols %u..%u): byte %u -> %.2f m, second array byte %u -> %.2f m | ground %.2f",
              cx, cy, cols, rows, cell[0], first, first + n - 1, ok ? v : 0, ok ? mn[2] + v / 255.0f * range : 0.0f,
              v2, mn[2] + v2 / 255.0f * range, groundZ);
}

// Geometry/BVH bound (types 4 and 5), layout from the resource fix-ups 0x0559F990 / 0x00834C60 / 0x00834BA0 and the
// polygon walk 0x00834E60: +0x88 polygons (16 bytes: byte +3 & 7 = type, 0 = triangle; u16 vertex indices at +4/+6/+8),
// +0xB0 vertices (3 x s16, vertex = s16 * scale + offset), +0x90 scale, +0xA0 offset, +0xD4 i32 polygon count,
// +0xF0 material table, +0x118 per-polygon material bytes, +0x138 / +0x148 BVH blocks (type 5 only).
bool logPolyBound(const char* who, uintptr_t b, float px, float py, float groundZ, float& outZ) {
    uint8_t h[0x150];
    if (!validPtr(b) || !E::safeReadBytes(b, h, sizeof(h))) { SL::event("TERRAIN", "%s @%p: unreadable", who, (void*)b); return false; }
    float sc[4], of[4]; int32_t nPoly = 0, d0 = 0;
    uintptr_t polys, verts, p78, pB8, pC0, pC8, pF0, p118, p138, p148;
    std::memcpy(sc, h + 0x90, 16); std::memcpy(of, h + 0xA0, 16); std::memcpy(&nPoly, h + 0xD4, 4); std::memcpy(&d0, h + 0xD0, 4);
    std::memcpy(&polys, h + 0x88, 8); std::memcpy(&verts, h + 0xB0, 8); std::memcpy(&p78, h + 0x78, 8); std::memcpy(&pB8, h + 0xB8, 8);
    std::memcpy(&pC0, h + 0xC0, 8); std::memcpy(&pC8, h + 0xC8, 8); std::memcpy(&pF0, h + 0xF0, 8); std::memcpy(&p118, h + 0x118, 8);
    std::memcpy(&p138, h + 0x138, 8); std::memcpy(&p148, h + 0x148, 8);
    SL::event("TERRAIN", "%s @%p type %u: %d polygons (+0xD0 = %d) scale (%.6f, %.6f, %.6f) offset (%.2f, %.2f, %.2f) -> height step %.3f cm",
              who, (void*)b, (unsigned)h[0x10], nPoly, d0, sc[0], sc[1], sc[2], of[0], of[1], of[2], sc[2] * 100.0f);
    SL::event("TERRAIN", "%s   polys=%p verts=%p +78=%p +B8=%p +C0=%p +C8=%p materials=%p +118=%p +138=%p +148=%p", who, (void*)polys,
              (void*)verts, (void*)p78, (void*)pB8, (void*)pC0, (void*)pC8, (void*)pF0, (void*)p118, (void*)p138, (void*)p148);
    hexDump("   bound header +0xD0", b + 0xD0, 0x80);
    if (validPtr(p138)) hexDump("   bvh block +0x138", p138, 0x80);
    if (validPtr(p148)) hexDump("   bvh block +0x148", p148, 0x40);
    if (!validPtr(polys) || !validPtr(verts) || nPoly <= 0 || nPoly > 4000000 || !(sc[0] > 0 && sc[1] > 0 && sc[2] > 0) ||
        !finite3(sc) || !finite3(of)) { SL::event("TERRAIN", "%s   header doesn't look like a mesh, not decoded", who); return false; }
    constexpr int kChunk = 4096;
    std::vector<uint8_t> buf((size_t)kChunk * 16);
    int types[8] = {}; uint32_t maxIdx = 0;
    for (int s = 0; s < nPoly; s += kChunk) {
        const int n = std::min(kChunk, nPoly - s);
        if (!E::safeReadBytes(polys + (size_t)s * 16, buf.data(), (size_t)n * 16)) { SL::event("TERRAIN", "%s   polygon array unreadable at %d", who, s); return false; }
        for (int k = 0; k < n; ++k) {
            const uint8_t* q = buf.data() + (size_t)k * 16;
            const int t = q[3] & 7; types[t]++;
            if (t == 0) for (int j = 0; j < 3; ++j) { uint16_t ix; std::memcpy(&ix, q + 4 + j * 2, 2); maxIdx = std::max<uint32_t>(maxIdx, ix); }
        }
    }
    const size_t nv = (size_t)maxIdx + 1;
    std::vector<int16_t> V(nv * 3);
    if (!E::safeReadBytes(verts, V.data(), nv * 6)) { SL::event("TERRAIN", "%s   vertex array unreadable (%zu vertices)", who, nv); return false; }
    SL::event("TERRAIN", "%s   polygon types: triangle %d, t1 %d, t2 %d, t3 %d, t4 %d, other %d | %zu vertices used", who, types[0], types[1],
              types[2], types[3], types[4], types[5] + types[6] + types[7], nv);
    auto vx = [&](uint16_t i, int a) { return V[(size_t)i * 3 + a] * sc[a] + of[a]; };
    struct Hit { int poly; uint16_t i[3]; float z; };
    std::vector<Hit> found;
    for (int s = 0; s < nPoly && found.size() < 16; s += kChunk) {
        const int n = std::min(kChunk, nPoly - s);
        if (!E::safeReadBytes(polys + (size_t)s * 16, buf.data(), (size_t)n * 16)) break;
        for (int k = 0; k < n; ++k) {
            const uint8_t* q = buf.data() + (size_t)k * 16;
            if ((q[3] & 7) != 0) continue;
            uint16_t ix[3]; std::memcpy(ix, q + 4, 6);
            const float x0 = vx(ix[0], 0), y0 = vx(ix[0], 1), x1 = vx(ix[1], 0), y1 = vx(ix[1], 1), x2 = vx(ix[2], 0), y2 = vx(ix[2], 1);
            const float d = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
            if (std::fabs(d) < 1e-6f) continue;
            const float a = ((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) / d;
            const float bb = ((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) / d;
            const float c = 1.0f - a - bb;
            if (a < -1e-4f || bb < -1e-4f || c < -1e-4f) continue;
            found.push_back({ s + k, { ix[0], ix[1], ix[2] }, a * vx(ix[0], 2) + bb * vx(ix[1], 2) + c * vx(ix[2], 2) });
            if (found.size() >= 16) break;
        }
    }
    std::sort(found.begin(), found.end(), [&](const Hit& l, const Hit& r) { return std::fabs(l.z - groundZ) < std::fabs(r.z - groundZ); });
    SL::event("TERRAIN", "%s   %zu triangles under my x/y", who, found.size());
    for (size_t k = 0; k < found.size() && k < 4; ++k) {
        const Hit& t = found[k];
        SL::event("TERRAIN", "%s   triangle %d verts %u,%u,%u (%.2f,%.2f,%.2f) (%.2f,%.2f,%.2f) (%.2f,%.2f,%.2f) -> z %.2f | ground %.2f", who, t.poly,
                  t.i[0], t.i[1], t.i[2], vx(t.i[0], 0), vx(t.i[0], 1), vx(t.i[0], 2), vx(t.i[1], 0), vx(t.i[1], 1), vx(t.i[1], 2),
                  vx(t.i[2], 0), vx(t.i[2], 1), vx(t.i[2], 2), t.z, groundZ);
        if (k == 0) { char hx[3 * 16 + 1] = ""; uint8_t raw[16];
            if (E::safeReadBytes(polys + (size_t)t.poly * 16, raw, 16)) { for (int j = 0; j < 16; ++j) std::snprintf(hx + j * 2, 3, "%02X", raw[j]);
                SL::event("TERRAIN", "%s     raw polygon: %s", who, hx); } }
    }
    if (found.empty()) return false;
    outZ = found[0].z;
    return true;
}

struct Cand {
    int idx; uintptr_t inst, bound; int type;
    Box local, world;               // as stored, and moved by the instance position
    bool rawHit, movedHit;
    float dist, size;
    bool useRaw = true;
    bool isMap = false;             // static map collision instance (kMapInstVt)
};

float size2(const Box& b) { return std::max(b.mx[0] - b.mn[0], b.mx[1] - b.mn[1]); }
bool spansZ(const Box& b, float z, float m) { return b.mx[2] >= z - m && b.mn[2] <= z + m; }
float dist2D(const Box& b, float x, float y) {
    const float dx = std::max({ b.mn[0] - x, 0.0f, x - b.mx[0] }), dy = std::max({ b.mn[1] - y, 0.0f, y - b.mx[1] });
    return std::sqrt(dx * dx + dy * dy);
}

void logCand(const char* who, const Cand& c, uintptr_t base, const Box& w, const char* how, bool atGround) {
    uintptr_t vt = 0; rd<uintptr_t>(c.inst, vt);
    SL::event("TERRAIN", "%s #%d%s inst=%p vt=+%llX bound=%p %s(%d) %.1f m wide, box %s (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)%s", who, c.idx,
              c.isMap ? " [map]" : "", (void*)c.inst, (unsigned long long)(validPtr(vt) && vt > base ? vt - base : 0), (void*)c.bound,
              typeName(c.type), c.type, c.size, how, w.mn[0], w.mn[1], w.mn[2], w.mx[0], w.mx[1], w.mx[2], atGround ? "  <- spans ground" : "");
}

void walkComposite(uintptr_t bound, const float* shift, const ProbeIn& in, float gz, float& bestArea, ProbeOut& out, bool* dumped, bool allow) {
    uintptr_t kids = 0; uint16_t n = 0;
    rd<uintptr_t>(bound + 0x70, kids); rd<uint16_t>(bound + 0x9A, n);
    const int count = std::min<int>(n, 8192);
    int khist[16] = {}, hits = 0, listed = 0;
    std::vector<uintptr_t> kp((size_t)count);
    if (count > 0 && validPtr(kids) && E::safeReadBytes(kids, kp.data(), kp.size() * 8)) {
        for (int k = 0; k < count; ++k) {
            int kt; Box kb;
            if (!readBound(kp[k], kt, kb)) continue;
            khist[kt & 15]++;
            if (kt == kTypeHeightfield) ++out.heightfields;
            const Box kw = shifted(kb, shift);
            if (!holdsXY(kw, in.px, in.py, 0.25f)) continue;
            ++hits;
            const bool kGround = gz >= kw.mn[2] - 1.0f && gz <= kw.mx[2] + 1.0f;
            if (allow && kGround && area(kw) < bestArea) { bestArea = area(kw); out.groundType = kt; }
            if (listed++ < 8)
                SL::event("TERRAIN", "    child %d %p %s(%d) box (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)%s", k, (void*)kp[k], typeName(kt), kt,
                          kw.mn[0], kw.mn[1], kw.mn[2], kw.mx[0], kw.mx[1], kw.mx[2], kGround ? "  <- spans ground" : "");
            if (kt == kTypeHeightfield) logHeightfield("     child", kp[k], kw, in.px, in.py, gz);
            else if (!dumped[kt & 15] && kGround) { dumped[kt & 15] = true; hexDump("     child bound", kp[k], 0x150); }
        }
    }
    SL::event("TERRAIN", "    composite: %u children (read %d), %d hold my x/y. child types: geometry? %d bvh? %d box %d HEIGHTFIELD %d other %d",
              (unsigned)n, count, hits, khist[4], khist[5], khist[3], khist[11], count - khist[4] - khist[5] - khist[3] - khist[11]);
}

} // namespace

ProbeOut runProbe(const ProbeIn& in) {
    ProbeOut out;
    const uintptr_t base = in.base;
    if (!base) { SL::event("TERRAIN", "probe: game image not found"); return out; }
    for (const auto& s : kSigs) {
        uint8_t got[9] = {};
        if (!E::safeReadBytes(base + s.rva, got, s.n) || std::memcmp(got, s.b, s.n) != 0) {
            SL::event("TERRAIN", "probe: code check failed at +%08llX - this game build is not supported, nothing read",
                      (unsigned long long)s.rva);
            return out;
        }
    }
    out.sigsOk = true;
    SL::event("TERRAIN", "probe: me (%.2f, %.2f, %.2f) ground %s %.2f normal (%.2f, %.2f, %.2f)", in.px, in.py, in.pz,
              in.groundOk ? "ok" : "MISS", in.groundZ, in.normal[0], in.normal[1], in.normal[2]);
    const float gz = in.groundOk ? in.groundZ : in.pz - 1.0f;

    // ---- 1. Physics bounds under me ---------------------------------------------------------------------------------
    uintptr_t playerInst = 0;
    const size_t matOff = findMatrixOffset(in, playerInst);
    SL::event("TERRAIN", "bounds: player phInst=%p, instance position offset %s+0x%zX", (void*)playerInst,
              matOff ? "" : "NOT FOUND (instances treated as unmoved) ", matOff);

    uintptr_t lvl = 0, ents = 0; uint16_t maxInst = 0;
    std::vector<Cand> hits, nearBig;
    int hist[16] = {};
    if (!rd<uintptr_t>(base + kLevelGlobal, lvl) || !rd<uint16_t>(lvl + 0x10, maxInst) || !rd<uintptr_t>(lvl + 0x28, ents) ||
        !validPtr(ents) || maxInst == 0) {
        SL::event("TERRAIN", "bounds: physics level not readable (level=%p max=%u entries=%p)", (void*)lvl, (unsigned)maxInst, (void*)ents);
    } else {
        std::vector<uint8_t> tab((size_t)maxInst * 16);
        if (!E::safeReadBytes(ents, tab.data(), tab.size())) {
            SL::event("TERRAIN", "bounds: instance table unreadable (%u entries)", (unsigned)maxInst);
        } else {
            for (int i = 0; i < (int)maxInst; ++i) {
                uintptr_t inst; std::memcpy(&inst, tab.data() + (size_t)i * 16, 8);
                if (!validPtr(inst) || inst == playerInst) continue;
                uintptr_t arch = 0, b = 0;
                if (!rd<uintptr_t>(inst + 8, arch) || !rd<uintptr_t>(arch + 0x20, b)) continue;
                int type; Box box;
                if (!readBound(b, type, box)) continue;
                ++out.instances;
                hist[type & 15]++;
                if (type == kTypeHeightfield) ++out.heightfields;
                // Two readings of where the box is: as stored (static map pieces may keep world-space boxes) and
                // moved by the instance position found on the player. Both are tested and logged.
                float t[3] = { 0, 0, 0 };
                bool hasT = false;
                if (matOff) { float v[3]; if (E::safeReadBytes(inst + matOff, v, 12) && finite3(v)) { std::memcpy(t, v, 12); hasT = true; } }
                Cand c{ i, inst, b, type, box, shifted(box, t), false, false, 1e30f, size2(box) };
                c.rawHit = holdsXY(box, in.px, in.py, 0.5f) && spansZ(box, in.pz, 80.0f);
                c.movedHit = hasT && holdsXY(c.world, in.px, in.py, 0.5f) && spansZ(c.world, in.pz, 80.0f);
                const float dRaw = dist2D(box, in.px, in.py), dMoved = hasT ? dist2D(c.world, in.px, in.py) : 1e30f;
                c.dist = std::min(dRaw, dMoved);
                c.useRaw = dRaw <= dMoved;
                uintptr_t ivt = 0;
                c.isMap = rd<uintptr_t>(inst, ivt) && ivt == base + kMapInstVt;
                if (c.rawHit || c.movedHit) hits.push_back(c);
                else if (c.size >= 3.0f && c.dist < 400.0f) nearBig.push_back(c);
            }
            SL::event("TERRAIN", "bounds: %d live instances of %u slots. types: sphere %d capsule %d t2 %d box %d geometry? %d bvh? %d composite %d t7 %d t8 %d t9 %d t10 %d HEIGHTFIELD %d t12 %d t13 %d t14 %d",
                      out.instances, (unsigned)maxInst, hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], hist[6], hist[7],
                      hist[8], hist[9], hist[10], hist[11], hist[12], hist[13], hist[14]);
        }
    }

    // Small boxes right on you are your own body, weapon and clothes; they are listed but never taken for ground.
    std::sort(hits.begin(), hits.end(), [](const Cand& a, const Cand& b) { return a.size < b.size; });
    int tiny = 0;
    for (const Cand& c : hits) if (c.size < 2.5f) ++tiny;
    out.underMe = (int)hits.size() - tiny;
    SL::event("TERRAIN", "bounds: %d boxes hold my x/y: %d small (under 2.5 m: your body/gear or props), %d bigger", (int)hits.size(), tiny, out.underMe);
    float bestArea = 1e30f;
    bool dumped[16] = {};
    int shownTiny = 0, shownBig = 0;
    bool anyMap = false;   // when map collision is under me, only map pieces count as ground (props and dropped items don't)
    for (const Cand& c : hits) if (c.isMap && c.size >= 2.5f) anyMap = true;
    for (const Cand& c : hits) {
        const bool small = c.size < 2.5f;
        const Box& w = c.rawHit ? c.local : c.world;
        const bool atGround = gz >= w.mn[2] - 1.0f && gz <= w.mx[2] + 1.0f;
        if (small) {
            if (shownTiny++ < 6) logCand("  small", c, base, w, c.rawHit ? "as stored" : "moved", atGround);
            continue;
        }
        if (shownBig++ >= 16) continue;
        logCand(" ", c, base, w, c.rawHit ? (c.movedHit ? "as stored+moved" : "as stored") : "moved", atGround);
        const bool allow = !anyMap || c.isMap;
        if (allow && atGround && c.type != kTypeComposite && area(w) < bestArea) { bestArea = area(w); out.groundType = c.type; }
        if (shownBig <= 1) hexDump("   instance", c.inst, 0xC0);
        if (c.type == kTypeHeightfield) {
            logHeightfield("  ", c.bound, w, in.px, in.py, gz);
        } else if (c.type == kTypeComposite) {
            float shift[3] = { 0, 0, 0 };
            for (int k = 0; k < 3; ++k) shift[k] = w.mn[k] - c.local.mn[k];
            walkComposite(c.bound, shift, in, gz, bestArea, out, dumped, allow);
        } else if (!dumped[c.type & 15] && atGround) {
            dumped[c.type & 15] = true;
            hexDump("   bound", c.bound, 0x150);
        }
    }

    // Map collision mesh under me: the tightest map piece at the ground, and the biggest (the ~1 km terrain tile).
    const Cand* gm = nullptr; const Cand* tm = nullptr;
    for (const Cand& c : hits) {
        if (!c.isMap || c.size < 2.5f || (c.type != 4 && c.type != 5)) continue;
        const Box& w = c.rawHit ? c.local : c.world;
        const bool atGround = gz >= w.mn[2] - 1.0f && gz <= w.mx[2] + 1.0f;
        if (atGround && (!gm || c.size < gm->size)) gm = &c;
        if (!tm || c.size > tm->size) tm = &c;
    }
    SL::event("TERRAIN", "mesh: ground map piece %s, terrain tile %s", gm ? "found" : "NONE", tm ? "found" : "NONE");
    float triZ = 0.0f;
    if (gm && logPolyBound("mesh ground", gm->bound, in.px, in.py, gz, triZ)) { out.groundTri = true; out.groundTriZ = triZ; }
    if (tm && tm != gm) { float z2 = 0.0f; if (logPolyBound("mesh tile", tm->bound, in.px, in.py, gz, z2) && !out.groundTri) { out.groundTri = true; out.groundTriZ = z2; } }

    // Nothing big under me? Show the closest big pieces, both readings, so the layout can be worked out.
    std::sort(nearBig.begin(), nearBig.end(), [](const Cand& a, const Cand& b) { return a.dist < b.dist; });
    SL::event("TERRAIN", "bounds: %d other big pieces (3 m+) within 400 m; closest:", (int)nearBig.size());
    for (size_t k = 0; k < nearBig.size() && k < 10; ++k) {
        const Cand& c = nearBig[k];
        logCand("  near", c, base, c.useRaw ? c.local : c.world, c.useRaw ? "as stored" : "moved", false);
        SL::event("TERRAIN", "     %.1f m away; as stored (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f) moved (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)", c.dist,
                  c.local.mn[0], c.local.mn[1], c.local.mn[2], c.local.mx[0], c.local.mx[1], c.local.mx[2],
                  c.world.mn[0], c.world.mn[1], c.world.mn[2], c.world.mx[0], c.world.mx[1], c.world.mx[2]);
        if (k < 2) hexDump("   instance", c.inst, 0xC0);
    }
    SL::event("TERRAIN", "bounds: ground looks like %s(%d); heightfield bounds seen: %d",
              out.groundType >= 0 ? typeName(out.groundType) : "nothing found", out.groundType, out.heightfields);

    // ---- 2. Streamed min/max height tile ----------------------------------------------------------------------------
    float org[4] = {}, ts[2] = {};
    uint32_t cnt[2] = {}, cap = 0, used = 0; uintptr_t slots = 0;
    if (E::safeReadBytes(base + kHmOrigin, org, 16) && E::safeReadBytes(base + kHmTileSize, ts, 8) &&
        E::safeReadBytes(base + kHmCounts, cnt, 8) && rd<uint32_t>(base + kHmSlotCap, cap) && rd<uint32_t>(base + kHmSlotUsed, used) &&
        rd<uintptr_t>(base + kHmSlots, slots)) {
        SL::event("TERRAIN", "height tiles: origin (%.1f, %.1f, %.1f, %.1f) tile %.1fx%.1f m grid %ux%u slots %p (%u/%u)",
                  org[0], org[1], org[2], org[3], ts[0], ts[1], cnt[0], cnt[1], (void*)slots, used, cap);
        if (ts[0] > 0.0f && ts[1] > 0.0f) {
            const int col = (int)std::floor((in.px - org[0]) / ts[0]), row = (int)std::floor((in.py - org[1]) / ts[1]);
            if (col >= 0 && row >= 0 && (uint32_t)col < cnt[0] && (uint32_t)row < cnt[1] && validPtr(slots)) {
                const uint32_t ti = (uint32_t)row * cnt[0] + (uint32_t)col;
                uint32_t w = 0xFFFFFFFFu;
                rd<uint32_t>(slots + (size_t)ti * 4, w);
                const uint32_t slot = w & 0x3FFFFFu;
                SL::event("TERRAIN", "height tiles: I am in column %d row %d (#%u) slot word %08X", col, row, ti, w);
                uintptr_t pool = 0, bits = 0; uint32_t stride = 0;
                if (slot != 0x3FFFFFu && rd<uintptr_t>(base + kHmStore + 0x38, pool) && rd<uint32_t>(base + kHmStore + 0x40, stride) &&
                    rd<uintptr_t>(base + kHmStore + 0x60, bits)) {
                    uint8_t byte = 0;
                    rd<uint8_t>(bits + (slot >> 3), byte);
                    const bool live = (byte >> (slot & 7)) & 1;
                    uintptr_t obj = 0, grid = 0;
                    if (live) rd<uintptr_t>(pool + (size_t)slot * stride, obj);
                    if (validPtr(obj)) rd<uintptr_t>(obj + 0x10, grid);
                    SL::event("TERRAIN", "height tiles: store slot %u %s, pool %p stride %u, object %p grid %p", slot,
                              live ? "loaded" : "NOT loaded", (void*)pool, stride, (void*)obj, (void*)grid);
                    if (validPtr(obj)) hexDump("  tile object", obj, 0x40);
                    if (validPtr(grid)) { hexDump("  tile grid", grid, 0x60); logHeightTileCell(grid, in.px, in.py, gz); }
                }
            } else {
                SL::event("TERRAIN", "height tiles: my tile %d,%d is outside the grid", col, row);
            }
        }
        hexDump("  fallback heightmap", base + kHmFallback, 0x60);
        SL::event("TERRAIN", "fallback heightmap at my spot:");
        logHeightTileCell(base + kHmFallback, in.px, in.py, gz);
    } else {
        SL::event("TERRAIN", "height tiles: grid globals unreadable");
    }

    // ---- 3. Terrain renderer state -----------------------------------------------------------------------------------
    uintptr_t fx = 0, ba = 0, bb = 0, bc = 0; int32_t li = -1;
    rd<uintptr_t>(base + kTerrainShader, fx); rd<uintptr_t>(base + kTerrainBufA, ba);
    rd<uintptr_t>(base + kTerrainBufB, bb);   rd<uintptr_t>(base + kTerrainBufC, bc);
    rd<int32_t>(base + kTerrainListIx, li);
    uint32_t pc[3] = {};
    for (int i = 0; i < 3; ++i) rd<uint32_t>(base + kTerrainList + (size_t)i * 16 + 0x3054, pc[i]);
    SL::event("TERRAIN", "renderer: terrain_geometry fx=%p buffers %p %p %p | list index %d, words at +0x3054 (meaning unknown) %u %u %u",
              (void*)fx, (void*)ba, (void*)bb, (void*)bc, li, pc[0], pc[1], pc[2]);
    return out;
}

#ifndef SHVI_STATIC
bool handleAction(ActionId act, ShadesState& /*s*/, shvi::Ped /*player*/, shvi::Vec3 pPos) {
    if (act != ActionId::TerrainProbe) return false;
    namespace N = shvi::natives;
    namespace R = shades::engine::rage;
    ProbeIn in;
    in.base = R::gameImageBase();
    in.playerPed = reinterpret_cast<uintptr_t>(R::getLocalPlayerPed());
    in.px = pPos.x; in.py = pPos.y; in.pz = pPos.z;
    // The normal's write size isn't pinned down (vec4 or padded script vector), so give it plenty of room.
    float z = 0.0f, nb[16] = {};
    in.groundOk = N::WORLD::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(shvi::Vec3{ pPos.x, pPos.y, pPos.z + 1.0f }, &z, nb);
    in.groundZ = z;
    in.normal[0] = nb[0]; in.normal[1] = nb[1]; in.normal[2] = nb[2];
    const ProbeOut o = runProbe(in);
    if (!o.sigsOk) { pushToast("Terrain probe: unsupported game version (see log)"); return true; }
    char tri[64] = "no ground triangle decoded";
    if (o.groundTri) std::snprintf(tri, sizeof(tri), "ground triangle at %.2f m (real %.2f)", o.groundTriZ, in.groundZ);
    pushToast("Terrain probe written to ShadesScene.log: ground looks like " +
              std::string(o.groundType >= 0 ? typeName(o.groundType) : "nothing found") + ", " + tri);
    return true;
}
#endif

} // namespace shades::features::terrain_probe
