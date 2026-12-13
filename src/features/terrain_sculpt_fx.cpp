#include "features/terrain_sculpt_fx.h"

#ifndef SHVI_STATIC
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "engine/feature_guard.h"
#include "engine/math_utils.h"
#include "engine/rage_engine.h"
#include "natives.h"
#endif
#include "engine/scene_log.h"
#include "engine/sig_scan.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace shades::features::terrain_sculpt {

namespace {

namespace E  = shades::engine;
namespace SL = shades::engine::scene_log;

// ---- Layout (game_scarlett_master.exe 1.0.2.1, docs/terraform_research.md "Collision mesh layout") ----------------
// Physics level [0x0ABBF348]: +0x10 u16 max instances, +0x28 entries of 16 bytes (+0 phInst*).
// phInst +0 vtable (0x0651C380 = static map piece), +0x08 archetype; archetype +0x20 phBound.
// phBound (type 5 = BVH mesh): +0x10 type, +0x20 box max, +0x30 box min (world space for map pieces),
//   +0x78 second vertex array (must be null), +0x88 polygons (16 bytes, byte +3 & 7 = type, u16 indices +4/+6/+8),
//   +0x90 vertex scale, +0xA0 vertex offset (vertex = s16 * scale + offset), +0xB0 vertices (3 x s16),
//   +0xD0 i32 vertex count, +0xD4 i32 polygon count, +0x130 BVH object.
// BVH object (built by 0x047C2FF0): +0x00 box min, +0x10 box max, +0x20 centre, +0x30 65534 / (max - min),
//   +0x40 (max - min) / 65534, +0x50 nodes, +0x58 i32 node count. A node is 16 bytes: s16 min xyz, s16 max xyz,
//   u16 +0x0C (leaf: first polygon; inner: subtree size), u8 +0x0E polygon count (0 = inner node). Inner node i has
//   children i+1 and i+1+size(i+1) (refit 0x05035C20 walks the list backwards and merges them).
constexpr uintptr_t kLevelGlobal = 0x0ABBF348;
constexpr uintptr_t kMapInstVt   = 0x0651C380;
constexpr uint8_t   kTypeBvh     = 5;
constexpr float     kTileSize    = 250.0f;   // a piece this wide (x or y) is a ground tile
constexpr double    kEdgeKeep    = 0.02;     // m kept between a vertex and its piece's box
constexpr int       kMaxPieces   = 48;
constexpr int       kMaxUndo     = 64;
constexpr int       kMaxPolys    = 200000;
constexpr double    kSteepNz     = 0.5;
constexpr float     kFlatPiece   = 4.0f;     // Ground mode: non-tile pieces at most this tall (m) count as ground      // Ground mode: a vertex on any face steeper than ~60 deg stays put

struct Sig { uintptr_t rva; uint8_t b[9]; uint8_t n; };
constexpr Sig kSigs[] = {
    { 0x03EB1C2D, { 0x48, 0x8B, 0x0D, 0x14, 0xD7, 0xD0, 0x06 }, 7 },               // mov rcx,[physics level]
    { 0x001A5B99, { 0x44, 0x0F, 0xB7, 0x40, 0x10 }, 5 },                            // level max instances +0x10
    { 0x0006BA9D, { 0x48, 0x8B, 0x41, 0x08, 0x48, 0x8B, 0x58, 0x20 }, 8 },          // inst+8 archetype, +0x20 bound
    { 0x0006BADF, { 0xC5, 0xF8, 0x28, 0x43, 0x30 }, 5 },                            // box min +0x30
    { 0x0006BAEA, { 0xC5, 0xF8, 0x28, 0x43, 0x20 }, 5 },                            // box max +0x20
    { 0x0559F9A8, { 0x48, 0x8D, 0x96, 0x88, 0x00, 0x00, 0x00 }, 7 },                // polygons +0x88
    { 0x0559F9D0, { 0x48, 0x8D, 0x96, 0xB0, 0x00, 0x00, 0x00 }, 7 },                // vertices +0xB0
    { 0x00834F29, { 0x48, 0x63, 0x81, 0xD4, 0x00, 0x00, 0x00 }, 7 },                // polygon count +0xD4
    { 0x00834F94, { 0xC5, 0xF8, 0x28, 0x90, 0x90, 0x00, 0x00, 0x00 }, 8 },          // vertex scale +0x90
    { 0x00834F9C, { 0xC5, 0xF8, 0x28, 0xA0, 0xA0, 0x00, 0x00, 0x00 }, 8 },          // vertex offset +0xA0
    { 0x00834FAC, { 0x0F, 0xB7, 0x4C, 0x16, 0x08 }, 5 },                            // triangle index 2 at +8
    { 0x00834FEC, { 0x0F, 0xB7, 0x44, 0x16, 0x04 }, 5 },                            // triangle index 0 at +4
    { 0x00834F4C, { 0x41, 0xF6, 0x46, 0x03, 0x07 }, 5 },                            // polygon type = byte +3 & 7
    { 0x047C305B, { 0x48, 0x8B, 0x86, 0x30, 0x01, 0x00, 0x00 }, 7 },                // bound +0x130 -> BVH
    { 0x047C3075, { 0xC5, 0xF8, 0x29, 0x08 }, 4 },                                  // BVH +0x00 box min
    { 0x047C3079, { 0xC5, 0xF8, 0x29, 0x40, 0x10 }, 5 },                            // BVH +0x10 box max
    { 0x047C308E, { 0xC5, 0xF8, 0x29, 0x50, 0x20 }, 5 },                            // BVH +0x20 centre
    { 0x047C30B3, { 0xC5, 0xF8, 0x29, 0x58, 0x30 }, 5 },                            // BVH +0x30 quantize
    { 0x047C30C1, { 0xC5, 0xF8, 0x29, 0x40, 0x40 }, 5 },                            // BVH +0x40 inverse
    { 0x047C30D5, { 0x48, 0x8B, 0x48, 0x50, 0x8B, 0x50, 0x58 }, 7 },                // BVH nodes +0x50, count +0x58
    { 0x05035C52, { 0x80, 0x7F, 0x1E, 0x00 }, 4 },                                  // node polygon count +0x0E
    { 0x05035C56, { 0x0F, 0xB7, 0x4F, 0x1C }, 4 },                                  // node subtree size +0x0C
    { 0x05035CA0, { 0x0F, 0xB7, 0x57, 0x0C }, 4 },                                  // leaf first polygon +0x0C
};

bool validPtr(uintptr_t a) { return a >= 0x10000ULL && a <= 0x7FFFFFFEFFFFULL; }
bool finite3(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
template <typename T> bool rd(uintptr_t a, T& v) { return validPtr(a) && E::safeRead<T>(a, v); }

// Identity of a piece across stream-out / stream-in (its memory moves, its data doesn't).
struct Key {
    int32_t nPoly = 0, nVert = 0, nNode = 0;
    float   mn[3]{}, mx[3]{};
    bool operator==(const Key& o) const { return std::memcmp(this, &o, sizeof(Key)) == 0; }
};

struct Hdr {
    uintptr_t inst = 0, bound = 0, polys = 0, verts = 0, bvh = 0, nodes = 0;
    Key    key;
    double sc[3]{}, of[3]{};           // vertex = s16 * sc + of
    double bc[3]{}, bq[3]{};           // BVH: q = (p - bc) * bq
    bool   tile = false;
    float  width() const { return std::max(key.mx[0] - key.mn[0], key.mx[1] - key.mn[1]); }
};

// Cheap header read and sanity check. Returns false with why == nullptr when the instance simply isn't a map mesh.
bool readHdr(uintptr_t base, uintptr_t inst, Hdr& h, const char** why) {
    *why = nullptr;
    uintptr_t vt = 0, arch = 0, b = 0;
    if (!rd<uintptr_t>(inst, vt) || vt != base + kMapInstVt) return false;
    if (!rd<uintptr_t>(inst + 8, arch) || !rd<uintptr_t>(arch + 0x20, b) || !validPtr(b)) return false;
    uint8_t hb[0x138];
    if (!E::safeReadBytes(b, hb, sizeof(hb)) || hb[0x10] != kTypeBvh) return false;
    h = Hdr{};
    h.inst = inst; h.bound = b;
    float mx[3], mn[3], sc[3], of[3];
    int32_t nVert = 0, nPoly = 0;
    uintptr_t p78 = 0;
    std::memcpy(mx, hb + 0x20, 12); std::memcpy(mn, hb + 0x30, 12);
    std::memcpy(sc, hb + 0x90, 12); std::memcpy(of, hb + 0xA0, 12);
    std::memcpy(&nVert, hb + 0xD0, 4); std::memcpy(&nPoly, hb + 0xD4, 4);
    std::memcpy(&p78, hb + 0x78, 8); std::memcpy(&h.polys, hb + 0x88, 8);
    std::memcpy(&h.verts, hb + 0xB0, 8); std::memcpy(&h.bvh, hb + 0x130, 8);
    if (!finite3(mx) || !finite3(mn) || !finite3(sc) || !finite3(of)) { *why = "header numbers are not finite"; return false; }
    if (!(mx[0] >= mn[0] && mx[1] >= mn[1] && mx[2] > mn[2] + 0.05f)) { *why = "box too flat to edit"; return false; }
    if (!(sc[0] > 0 && sc[1] > 0 && sc[2] > 0)) { *why = "vertex scale not positive"; return false; }
    if (nPoly <= 0 || nPoly > kMaxPolys || nVert <= 0 || nVert > 65536) { *why = "polygon / vertex counts out of range"; return false; }
    if (!validPtr(h.polys) || !validPtr(h.verts) || !validPtr(h.bvh)) { *why = "missing polygon, vertex or BVH pointer"; return false; }
    if (p78 != 0) { *why = "has a second (shrunk) vertex array"; return false; }
    uint8_t bv[0x60];
    if (!E::safeReadBytes(h.bvh, bv, sizeof(bv))) { *why = "BVH unreadable"; return false; }
    float bmn[3], bmx[3], bc[3], bq[3], bi[3];
    int32_t nNode = 0;
    std::memcpy(bmn, bv + 0x00, 12); std::memcpy(bmx, bv + 0x10, 12); std::memcpy(bc, bv + 0x20, 12);
    std::memcpy(bq, bv + 0x30, 12); std::memcpy(bi, bv + 0x40, 12);
    std::memcpy(&h.nodes, bv + 0x50, 8); std::memcpy(&nNode, bv + 0x58, 4);
    if (!validPtr(h.nodes) || nNode <= 0 || nNode > 2 * nPoly + 16) { *why = "BVH node list out of range"; return false; }
    for (int a = 0; a < 3; ++a) {
        const float ext = mx[a] - mn[a];
        const float tol = std::max(1e-3f, ext * 1e-4f);
        if (!std::isfinite(bmn[a]) || !std::isfinite(bmx[a]) || !std::isfinite(bc[a]) ||
            std::fabs(bmn[a] - mn[a]) > tol || std::fabs(bmx[a] - mx[a]) > tol) { *why = "BVH box differs from the piece box"; return false; }
        if (std::fabs(bc[a] - 0.5f * (mn[a] + mx[a])) > tol) { *why = "BVH centre differs from the box centre"; return false; }
        if (ext > 1e-3f) {
            const double want = 65534.0 / ext;
            if (!std::isfinite(bq[a]) || std::fabs(bq[a] - want) > want * 2e-3 || std::fabs((double)bi[a] * bq[a] - 1.0) > 2e-3) {
                *why = "BVH quantization is not 65534 / box size"; return false;
            }
        }
    }
    h.key.nPoly = nPoly; h.key.nVert = nVert; h.key.nNode = nNode;
    std::memcpy(h.key.mn, mn, 12); std::memcpy(h.key.mx, mx, 12);
    for (int a = 0; a < 3; ++a) { h.sc[a] = sc[a]; h.of[a] = of[a]; h.bc[a] = bc[a]; h.bq[a] = bq[a]; }
    h.tile = h.width() >= kTileSize;
    return true;
}

struct Mesh {
    Hdr h;
    std::vector<uint16_t> tri;      // 3 per polygon
    std::vector<int16_t>  V;        // 3 per vertex (quantized)
    std::vector<uint8_t>  NB;       // 16 per node
    std::vector<int32_t>  leafOf;   // polygon -> leaf node
    double vx(int v, int a) const { return V[(size_t)v * 3 + a] * h.sc[a] + h.of[a]; }
    int16_t  nmin(int i, int a) const { int16_t r; std::memcpy(&r, &NB[(size_t)i * 16 + a * 2], 2); return r; }
    int16_t  nmax(int i, int a) const { int16_t r; std::memcpy(&r, &NB[(size_t)i * 16 + 6 + a * 2], 2); return r; }
    uint16_t word(int i) const { uint16_t r; std::memcpy(&r, &NB[(size_t)i * 16 + 12], 2); return r; }
    uint8_t  cnt(int i) const { return NB[(size_t)i * 16 + 14]; }
    // Inner node children (false if out of range).
    bool kids(int i, int& c1, int& c2) const {
        const int n = h.key.nNode;
        c1 = i + 1;
        if (c1 >= n) return false;
        const int s1 = cnt(c1) ? 1 : (int)word(c1);
        if (s1 < 1) return false;
        c2 = c1 + s1;
        return c2 < n;
    }
    double q(double p, int a) const { return (p - h.bc[a]) * h.bq[a]; }
};

int16_t clampS16(double v) { return (int16_t)std::clamp<double>(v, -32768.0, 32767.0); }

// Reads the whole piece and checks it: every polygon a triangle with valid indices, the BVH a single well-formed tree
// (child links in range, inner subtree sizes match, every inner box holds its children), every polygon in exactly one
// leaf and every leaf box holding its triangles (2 quantization steps of slack).
bool loadMesh(const Hdr& h, Mesh& m, std::string& why) {
    m = Mesh{};
    m.h = h;
    const int nP = h.key.nPoly, nV = h.key.nVert, nN = h.key.nNode;
    std::vector<uint8_t> P((size_t)nP * 16);
    if (!E::safeReadBytes(h.polys, P.data(), P.size())) { why = "polygons unreadable"; return false; }
    m.tri.resize((size_t)nP * 3);
    for (int p = 0; p < nP; ++p) {
        const uint8_t* qd = P.data() + (size_t)p * 16;
        if ((qd[3] & 7) != 0) { why = "has non-triangle polygons"; return false; }
        std::memcpy(&m.tri[(size_t)p * 3], qd + 4, 6);
        for (int j = 0; j < 3; ++j) if (m.tri[(size_t)p * 3 + j] >= nV) { why = "triangle vertex index out of range"; return false; }
    }
    m.V.resize((size_t)nV * 3);
    if (!E::safeReadBytes(h.verts, m.V.data(), (size_t)nV * 6)) { why = "vertices unreadable"; return false; }
    m.NB.resize((size_t)nN * 16);
    if (!E::safeReadBytes(h.nodes, m.NB.data(), m.NB.size())) { why = "BVH nodes unreadable"; return false; }

    std::vector<int32_t> size(nN, 0);
    m.leafOf.assign(nP, -1);
    long long leafPolys = 0;
    for (int i = nN - 1; i >= 0; --i) {
        for (int a = 0; a < 3; ++a) if (m.nmin(i, a) > m.nmax(i, a)) { why = "BVH node box is inside out"; return false; }
        const int c = m.cnt(i);
        if (c) {
            const int first = m.word(i);
            if (first + c > nP) { why = "BVH leaf polygon range out of range"; return false; }
            for (int k = first; k < first + c; ++k) {
                if (m.leafOf[k] != -1) { why = "a polygon sits in two BVH leaves"; return false; }
                m.leafOf[k] = i;
                for (int a = 0; a < 3; ++a) {
                    double lo = 1e300, hi = -1e300;
                    for (int j = 0; j < 3; ++j) {
                        const double qv = m.q(m.vx(m.tri[(size_t)k * 3 + j], a), a);
                        lo = std::min(lo, qv); hi = std::max(hi, qv);
                    }
                    if (std::floor(lo) < m.nmin(i, a) - 2 || std::ceil(hi) > m.nmax(i, a) + 2) {
                        why = "a BVH leaf box doesn't hold its triangles"; return false;
                    }
                }
            }
            size[i] = 1;
            leafPolys += c;
        } else {
            int c1, c2;
            if (!m.kids(i, c1, c2)) { why = "BVH child link out of range"; return false; }
            const int s1 = m.cnt(c1) ? 1 : (int)m.word(c1);
            if (size[c1] != s1) { why = "BVH subtree size doesn't match"; return false; }
            size[i] = 1 + size[c1] + size[c2];
            for (int a = 0; a < 3; ++a) {
                if (m.nmin(c1, a) < m.nmin(i, a) || m.nmin(c2, a) < m.nmin(i, a) ||
                    m.nmax(c1, a) > m.nmax(i, a) || m.nmax(c2, a) > m.nmax(i, a)) { why = "a BVH node box doesn't hold its children"; return false; }
            }
        }
    }
    if (size[0] != nN) { why = "BVH tree doesn't cover every node"; return false; }
    if (leafPolys != nP) { why = "not every polygon is in the BVH"; return false; }
    return true;
}

// Moves vertex heights. The BVH is widened first (leaves holding a moved triangle, then every inner node up the
// tree), so at no point does a node fail to hold its triangles. Re-reads the header right before writing.
bool writeZ(uintptr_t base, Mesh& m, const std::vector<std::pair<int, int16_t>>& ch, std::string& why) {
    if (ch.empty()) return true;
    Hdr now; const char* w = nullptr;
    if (!readHdr(base, m.h.inst, now, &w) || now.bound != m.h.bound || !(now.key == m.h.key) || now.verts != m.h.verts ||
        now.nodes != m.h.nodes || now.polys != m.h.polys) { why = "piece changed or streamed out"; return false; }
    const int nP = m.h.key.nPoly, nV = m.h.key.nVert, nN = m.h.key.nNode;
    std::vector<int16_t> nz((size_t)nV);
    for (int v = 0; v < nV; ++v) nz[v] = m.V[(size_t)v * 3 + 2];
    std::vector<char> moved((size_t)nV, 0);
    for (const auto& c : ch) { nz[c.first] = c.second; moved[c.first] = 1; }
    std::vector<int16_t> lo((size_t)nN), hi((size_t)nN);
    for (int i = 0; i < nN; ++i) { lo[i] = m.nmin(i, 2); hi[i] = m.nmax(i, 2); }
    for (int p = 0; p < nP; ++p) {
        const uint16_t* t = &m.tri[(size_t)p * 3];
        if (!moved[t[0]] && !moved[t[1]] && !moved[t[2]]) continue;
        double zl = 1e300, zh = -1e300;
        for (int j = 0; j < 3; ++j) {
            const double qz = m.q(nz[t[j]] * m.h.sc[2] + m.h.of[2], 2);
            zl = std::min(zl, qz); zh = std::max(zh, qz);
        }
        const int leaf = m.leafOf[p];
        lo[leaf] = std::min(lo[leaf], clampS16(std::floor(zl) - 1));
        hi[leaf] = std::max(hi[leaf], clampS16(std::ceil(zh) + 1));
    }
    for (int i = nN - 1; i >= 0; --i) {
        if (m.cnt(i)) continue;
        int c1, c2;
        if (!m.kids(i, c1, c2)) { why = "BVH child link out of range"; return false; }
        lo[i] = std::min({ lo[i], lo[c1], lo[c2] });
        hi[i] = std::max({ hi[i], hi[c1], hi[c2] });
    }
    for (int i = 0; i < nN; ++i) {
        if (lo[i] != m.nmin(i, 2)) {
            if (!E::safeWrite<int16_t>(m.h.nodes + (size_t)i * 16 + 4, lo[i])) { why = "BVH write failed"; return false; }
            std::memcpy(&m.NB[(size_t)i * 16 + 4], &lo[i], 2);
        }
        if (hi[i] != m.nmax(i, 2)) {
            if (!E::safeWrite<int16_t>(m.h.nodes + (size_t)i * 16 + 10, hi[i])) { why = "BVH write failed"; return false; }
            std::memcpy(&m.NB[(size_t)i * 16 + 10], &hi[i], 2);
        }
    }
    for (const auto& c : ch) {
        if (!E::safeWrite<int16_t>(m.h.verts + (size_t)c.first * 6 + 4, c.second)) { why = "vertex write failed"; return false; }
        m.V[(size_t)c.first * 3 + 2] = c.second;
    }
    return true;
}

bool levelInstances(uintptr_t base, std::vector<uintptr_t>& out) {
    out.clear();
    uintptr_t lvl = 0, ents = 0; uint16_t maxInst = 0;
    if (!rd<uintptr_t>(base + kLevelGlobal, lvl) || !rd<uint16_t>(lvl + 0x10, maxInst) || !rd<uintptr_t>(lvl + 0x28, ents) ||
        !validPtr(ents) || maxInst == 0) return false;
    std::vector<uint8_t> tab((size_t)maxInst * 16);
    if (!E::safeReadBytes(ents, tab.data(), tab.size())) return false;
    for (int i = 0; i < (int)maxInst; ++i) {
        uintptr_t inst; std::memcpy(&inst, tab.data() + (size_t)i * 16, 8);
        if (validPtr(inst)) out.push_back(inst);
    }
    return true;
}

std::set<uintptr_t> g_loggedRefusals;
void logRefusal(const Hdr& h, const std::string& why) {
    if (g_loggedRefusals.size() > 4096) g_loggedRefusals.clear();
    if (!g_loggedRefusals.insert(h.bound).second) return;
    SL::event("TERRAIN", "sculpt: piece @%p (%d triangles, %.0f m wide, z %.1f..%.1f) left alone: %s", (void*)h.bound, h.key.nPoly,
              h.width(), h.key.mn[2], h.key.mx[2], why.c_str());
}

// Every live map mesh whose header passed the cheap checks. Rejected headers are only tallied (flat pieces are
// common), and the tally is logged when nothing usable is under the brush.
std::map<std::string, int> g_badHeaders;
void collectLive(uintptr_t base, std::vector<Hdr>& out) {
    out.clear();
    g_badHeaders.clear();
    std::vector<uintptr_t> insts;
    if (!levelInstances(base, insts)) { g_badHeaders["physics level not readable"]++; return; }
    for (uintptr_t inst : insts) {
        Hdr h; const char* why = nullptr;
        if (readHdr(base, inst, h, &why)) out.push_back(h);
        else if (why) g_badHeaders[why]++;
    }
}

void logBadHeaders(size_t live) {
    std::string s;
    for (const auto& [why, n] : g_badHeaders) s += std::to_string(n) + " " + why + "; ";
    SL::event("TERRAIN", "sculpt: %zu usable map meshes loaded; skipped: %s", live, s.empty() ? "none" : s.c_str());
}

bool touchesBrush(const Hdr& h, const Brush& b, float r) {
    const float cx = std::clamp(b.x, h.key.mn[0], h.key.mx[0]), cy = std::clamp(b.y, h.key.mn[1], h.key.mx[1]);
    const float dx = cx - b.x, dy = cy - b.y;
    if (dx * dx + dy * dy > r * r) return false;
    const float win = r * 0.75f + 10.0f;
    if (h.key.mx[2] < b.z - win || h.key.mn[2] > b.z + win) return false;
    if (h.tile || b.affects == AffectAll) return true;
    if (b.affects == AffectTiles) return false;
    // Ground mode, smaller pieces: only flat ones (roads, paths, yards) lying near the brush height. Buildings have
    // tall boxes; roofs and upper floors sit far above the brush.
    const float zWin = r * 0.5f + 5.0f;
    return (h.key.mx[2] - h.key.mn[2]) <= kFlatPiece && h.key.mn[2] <= b.z + zWin && h.key.mx[2] >= b.z - zWin;
}

std::vector<Hdr> piecesUnder(uintptr_t base, const Brush& b, float r, bool logIfNone = false) {
    std::vector<Hdr> live, out;
    collectLive(base, live);
    for (const auto& h : live) if (touchesBrush(h, b, r)) out.push_back(h);
    if (out.empty() && logIfNone) logBadHeaders(live.size());
    std::sort(out.begin(), out.end(), [](const Hdr& l, const Hdr& r2) { return l.width() > r2.width(); });
    if (out.size() > (size_t)kMaxPieces) out.resize(kMaxPieces);
    return out;
}

// Ground mode: vertices on a steep face (walls, curbs, cliffs) don't move.
std::vector<char> steepVerts(const Mesh& m) {
    const int nP = m.h.key.nPoly;
    std::vector<char> steep((size_t)m.h.key.nVert, 0);
    for (int p = 0; p < nP; ++p) {
        const uint16_t* t = &m.tri[(size_t)p * 3];
        double a[3], b[3];
        for (int k = 0; k < 3; ++k) { a[k] = m.vx(t[1], k) - m.vx(t[0], k); b[k] = m.vx(t[2], k) - m.vx(t[0], k); }
        const double nx = a[1] * b[2] - a[2] * b[1], ny = a[2] * b[0] - a[0] * b[2], nzz = a[0] * b[1] - a[1] * b[0];
        const double len = std::sqrt(nx * nx + ny * ny + nzz * nzz);
        if (len < 1e-9) continue;
        if (std::fabs(nzz) / len < kSteepNz) steep[t[0]] = steep[t[1]] = steep[t[2]] = 1;
    }
    return steep;
}

bool vertexInBrush(const Mesh& m, int v, const Brush& b, const std::vector<char>& steep, double& d) {
    const double dx = m.vx(v, 0) - b.x, dy = m.vx(v, 1) - b.y;
    d = std::sqrt(dx * dx + dy * dy);
    if (d >= b.radius) return false;
    if (std::fabs(m.vx(v, 2) - b.z) > b.radius * 0.75 + 10.0) return false;
    return !(b.affects == AffectGround && !steep.empty() && steep[v]);
}

// ---- Edit records ---------------------------------------------------------------------------------------------------
struct VRec { int16_t orig, target; };
struct Record { Key key; std::map<uint16_t, VRec> v; };
struct Change { int rec; uint16_t v; int16_t before, after; };
std::vector<Record> g_recs;
std::vector<std::vector<Change>> g_undo;
std::set<uintptr_t> g_reapplyFailed;

int recFor(const Key& k) {
    for (size_t i = 0; i < g_recs.size(); ++i) if (g_recs[i].key == k) return (int)i;
    g_recs.push_back(Record{ k, {} });
    return (int)g_recs.size() - 1;
}

void setTarget(Record& r, uint16_t v, int16_t before, int16_t after) {
    auto it = r.v.find(v);
    if (it == r.v.end()) { if (before != after) r.v[v] = VRec{ before, after }; return; }
    it->second.target = after;
    if (it->second.target == it->second.orig) r.v.erase(it);
}

const Record* recordOf(const Key& k) {
    for (const auto& r : g_recs) if (r.key == k) return &r;
    return nullptr;
}

} // namespace

// ---- Core ------------------------------------------------------------------------------------------------------------
bool codeCheck(uintptr_t base) {
    if (!base) return false;
    for (const auto& s : kSigs) {
        uint8_t got[9] = {};
        if (!E::safeReadBytes(base + s.rva, got, s.n) || std::memcmp(got, s.b, s.n) != 0) {
            SL::event("TERRAIN", "sculpt: code check failed at +%08llX - this game build is not supported, nothing is written",
                      (unsigned long long)s.rva);
            return false;
        }
    }
    return true;
}

static bool g_logStrokes = true;
void setStrokeLogging(bool on) { g_logStrokes = on; }

double brushWeight(double t, double falloff) {
    if (!(t >= 0.0) || t >= 1.0) return t < 0.0 ? 1.0 : 0.0;
    const double f = std::clamp(std::isfinite(falloff) ? falloff : 1.0, 0.0, 1.0);
    const double inner = 1.0 - f;                  // full strength inside this fraction of the radius
    if (t <= inner) return 1.0;
    const double u = (t - inner) / std::max(1e-6, 1.0 - inner);
    return (1.0 - u * u) * (1.0 - u * u);
}

bool screenRay(const float vp[16], float nx, float ny, double o[3], double dir[3]) {
    if (!vp || !std::isfinite(nx) || !std::isfinite(ny)) return false;
    // Rows of the projection that worldToScreenNorm uses: clip x, clip y and w (column-major vp).
    const double r0[4] = { vp[0], vp[4], vp[8],  vp[12] };
    const double r1[4] = { vp[1], vp[5], vp[9],  vp[13] };
    const double r3[4] = { vp[3], vp[7], vp[11], vp[15] };
    // Camera centre: x = y = w = 0.
    const double a[3][3] = { { r0[0], r0[1], r0[2] }, { r1[0], r1[1], r1[2] }, { r3[0], r3[1], r3[2] } };
    const double bb[3] = { -r0[3], -r1[3], -r3[3] };
    auto det3 = [](const double m[3][3]) {
        return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
               m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
    };
    const double D = det3(a);
    if (!std::isfinite(D) || std::fabs(D) < 1e-12) return false;
    for (int c = 0; c < 3; ++c) {
        double m[3][3];
        for (int r = 0; r < 3; ++r) for (int k = 0; k < 3; ++k) m[r][k] = (k == c) ? bb[r] : a[r][k];
        o[c] = det3(m) / D;
    }
    // Screen point -> NDC, then the ray is where both "clip x = X w" and "clip y = Y w" planes meet.
    const double X = nx * 2.0 - 1.0, Y = 1.0 - ny * 2.0;
    const double p1[3] = { r0[0] - X * r3[0], r0[1] - X * r3[1], r0[2] - X * r3[2] };
    const double p2[3] = { r1[0] - Y * r3[0], r1[1] - Y * r3[1], r1[2] - Y * r3[2] };
    double d[3] = { p1[1] * p2[2] - p1[2] * p2[1], p1[2] * p2[0] - p1[0] * p2[2], p1[0] * p2[1] - p1[1] * p2[0] };
    const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(len) || len < 1e-12) return false;
    if (d[0] * r3[0] + d[1] * r3[1] + d[2] * r3[2] < 0.0) { d[0] = -d[0]; d[1] = -d[1]; d[2] = -d[2]; }   // w grows forward
    for (int k = 0; k < 3; ++k) dir[k] = d[k] / len;
    return std::isfinite(o[0]) && std::isfinite(o[1]) && std::isfinite(o[2]);
}

static bool pieceAllowed(const Hdr& h, int affects) {
    if (h.tile || affects == AffectAll) return true;
    if (affects == AffectTiles) return false;
    return (h.key.mx[2] - h.key.mn[2]) <= kFlatPiece;
}

static bool rayBox(const double o[3], const double d[3], const float mn[3], const float mx[3], double maxT, double& tEnter) {
    double t0 = 0.0, t1 = maxT;
    for (int a = 0; a < 3; ++a) {
        const double lo = mn[a] - 0.5, hi = mx[a] + 0.5;
        if (std::fabs(d[a]) < 1e-12) { if (o[a] < lo || o[a] > hi) return false; continue; }
        double ta = (lo - o[a]) / d[a], tb = (hi - o[a]) / d[a];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta); t1 = std::min(t1, tb);
        if (t0 > t1) return false;
    }
    tEnter = t0;
    return true;
}

static std::vector<Hdr> g_rayCache;
static int g_rayCalls = 0;

bool raycast(uintptr_t base, const double o[3], const double d[3], double maxDist, int affects, double hit[3]) {
    if (!codeCheck(base)) return false;
    if (g_rayCache.empty() || ++g_rayCalls >= 20) { g_rayCalls = 0; collectLive(base, g_rayCache); }
    std::vector<std::pair<double, size_t>> cand;
    for (size_t i = 0; i < g_rayCache.size(); ++i) {
        const Hdr& h = g_rayCache[i];
        double te;
        if (pieceAllowed(h, affects) && rayBox(o, d, h.key.mn, h.key.mx, maxDist, te)) cand.emplace_back(te, i);
    }
    std::sort(cand.begin(), cand.end());
    double best = maxDist;
    bool any = false;
    int tested = 0;
    for (const auto& [te, i] : cand) {
        if (te > best || ++tested > 64) break;
        Hdr h; const char* why = nullptr;
        // Re-read: the cached piece may have streamed out since
        if (!readHdr(base, g_rayCache[i].inst, h, &why) || !(h.key == g_rayCache[i].key)) continue;
        const int nP = h.key.nPoly, nV = h.key.nVert;
        std::vector<uint8_t> P((size_t)nP * 16);
        std::vector<int16_t> V((size_t)nV * 3);
        if (!E::safeReadBytes(h.polys, P.data(), P.size()) || !E::safeReadBytes(h.verts, V.data(), V.size() * 2)) continue;
        auto vx = [&](int v, int a) { return V[(size_t)v * 3 + a] * h.sc[a] + h.of[a]; };
        for (int p = 0; p < nP; ++p) {
            const uint8_t* qd = P.data() + (size_t)p * 16;
            if ((qd[3] & 7) != 0) continue;
            uint16_t t[3]; std::memcpy(t, qd + 4, 6);
            if (t[0] >= nV || t[1] >= nV || t[2] >= nV) continue;
            double v0[3], e1[3], e2[3];
            for (int a = 0; a < 3; ++a) { v0[a] = vx(t[0], a); e1[a] = vx(t[1], a) - v0[a]; e2[a] = vx(t[2], a) - v0[a]; }
            const double pv[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
            const double det = e1[0] * pv[0] + e1[1] * pv[1] + e1[2] * pv[2];
            if (std::fabs(det) < 1e-12) continue;
            const double inv = 1.0 / det;
            const double tv[3] = { o[0] - v0[0], o[1] - v0[1], o[2] - v0[2] };
            const double u = (tv[0] * pv[0] + tv[1] * pv[1] + tv[2] * pv[2]) * inv;
            if (u < 0.0 || u > 1.0) continue;
            const double qv[3] = { tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2], tv[0] * e1[1] - tv[1] * e1[0] };
            const double w = (d[0] * qv[0] + d[1] * qv[1] + d[2] * qv[2]) * inv;
            if (w < 0.0 || u + w > 1.0) continue;
            const double tt = (e2[0] * qv[0] + e2[1] * qv[1] + e2[2] * qv[2]) * inv;
            if (tt > 0.0 && tt < best) { best = tt; any = true; }
        }
    }
    if (!any) return false;
    for (int a = 0; a < 3; ++a) hit[a] = o[a] + d[a] * best;
    return true;
}

static Brush sane(Brush b) {
    b.radius = std::clamp(std::isfinite(b.radius) ? b.radius : 30.0f, 1.0f, 200.0f);
    b.strength = std::clamp(std::isfinite(b.strength) ? b.strength : 1.0f, 0.001f, 50.0f);
    b.falloff = std::clamp(std::isfinite(b.falloff) ? b.falloff : 1.0f, 0.0f, 1.0f);
    b.tool = std::clamp(b.tool, 0, (int)ToolCount - 1);
    b.affects = std::clamp(b.affects, 0, (int)AffectCount - 1);
    return b;
}

static void roomAt(const std::vector<Hdr>& under, const Brush& b, StrokeResult& r) {
    for (const auto& h : under) {   // biggest first
        if (b.x < h.key.mn[0] || b.x > h.key.mx[0] || b.y < h.key.mn[1] || b.y > h.key.mx[1]) continue;
        r.roomUp = std::max(0.0f, h.key.mx[2] - (float)kEdgeKeep - b.z);
        r.roomDown = std::max(0.0f, b.z - h.key.mn[2] - (float)kEdgeKeep);
        return;
    }
}

StrokeResult applyStroke(uintptr_t base, const Brush& in, bool appendToLast) {
    StrokeResult r;
    if (!codeCheck(base)) { r.msg = "unsupported game version"; return r; }
    if (!std::isfinite(in.x) || !std::isfinite(in.y) || !std::isfinite(in.z)) { r.msg = "no brush position"; return r; }
    const Brush b = sane(in);
    const std::vector<Hdr> under = piecesUnder(base, b, b.radius, g_logStrokes);
    roomAt(under, b, r);
    std::vector<Change> stroke;
    const double S = b.strength;
    for (const auto& h : under) {
        Mesh m; std::string why;
        if (!loadMesh(h, m, why)) { ++r.refused; logRefusal(h, why); continue; }
        const int nV = h.key.nVert;
        const std::vector<char> steep = (b.affects == AffectGround) ? steepVerts(m) : std::vector<char>();
        std::vector<double> nbSum;
        std::vector<int> nbCnt;
        if (b.tool == ToolSmooth) {
            nbSum.assign((size_t)nV, 0.0); nbCnt.assign((size_t)nV, 0);
            for (int p = 0; p < h.key.nPoly; ++p) {
                const uint16_t* t = &m.tri[(size_t)p * 3];
                for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) if (j != k) { nbSum[t[j]] += m.vx(t[k], 2); ++nbCnt[t[j]]; }
            }
        }
        const double zlo = h.key.mn[2] + kEdgeKeep, zhi = h.key.mx[2] - kEdgeKeep;
        std::vector<std::pair<int, int16_t>> ch;
        std::vector<int16_t> before;
        for (int v = 0; v < nV; ++v) {
            double d = 0;
            if (!vertexInBrush(m, v, b, steep, d)) continue;
            ++r.inBrush;
            const double w = brushWeight(d / b.radius, b.falloff);
            const double z = m.vx(v, 2);
            double nz = z;
            switch (b.tool) {
                case ToolRaise:   nz = z + S * w; break;
                case ToolLower:   nz = z - S * w; break;
                case ToolFlatten: nz = z + std::clamp((b.z - z) * std::min(1.0, w * 1.5), -S, S); break;
                case ToolSmooth:  if (nbCnt[v]) nz = z + std::clamp((nbSum[v] / nbCnt[v] - z) * 0.5 * w, -S, S); break;
                default: break;
            }
            if (nz > zhi && nz > z) { nz = std::max(z, zhi); ++r.clamped; }
            if (nz < zlo && nz < z) { nz = std::min(z, zlo); ++r.clamped; }
            const int16_t qv = clampS16((double)std::llround((nz - h.of[2]) / h.sc[2]));
            const int16_t cur = m.V[(size_t)v * 3 + 2];
            if (qv == cur) continue;
            ch.emplace_back(v, qv);
            before.push_back(cur);
        }
        if (ch.empty()) continue;
        if (!writeZ(base, m, ch, why)) { ++r.refused; logRefusal(h, why); continue; }
        const int ri = recFor(h.key);
        for (size_t i = 0; i < ch.size(); ++i) {
            setTarget(g_recs[ri], (uint16_t)ch[i].first, before[i], ch[i].second);
            stroke.push_back(Change{ ri, (uint16_t)ch[i].first, before[i], ch[i].second });
        }
        ++r.pieces;
        r.verts += (int)ch.size();
    }
    if (!stroke.empty()) {
        if (appendToLast && !g_undo.empty()) {
            auto& last = g_undo.back();
            last.insert(last.end(), stroke.begin(), stroke.end());
        } else {
            g_undo.push_back(std::move(stroke));
            if (g_undo.size() > (size_t)kMaxUndo) g_undo.erase(g_undo.begin());
        }
    }
    r.ok = r.verts > 0;
    static const char* kTool[] = { "raise", "lower", "flatten", "smooth" };
    char buf[200];
    if (under.empty()) std::snprintf(buf, sizeof(buf), "no map collision under the brush");
    else if (!r.ok && r.refused == (int)under.size()) std::snprintf(buf, sizeof(buf), "the ground here failed the safety check, nothing changed (see log)");
    else if (!r.ok && r.inBrush == 0) std::snprintf(buf, sizeof(buf), "no collision points inside the brush (%zu pieces near) - make it bigger", under.size());
    else std::snprintf(buf, sizeof(buf), "%s: %d points moved in %d pieces%s%s", kTool[b.tool], r.verts, r.pieces,
                       r.clamped ? ", some hit the piece limit" : "", r.refused ? ", some pieces left alone (see log)" : "");
    r.msg = buf;
    if (g_logStrokes) SL::event("TERRAIN", "sculpt %s at (%.1f, %.1f, %.1f) r %.1f s %.2f affects %d: %d pieces under, %d points in brush, %d moved, "
              "%d clamped, %d refused, room +%.1f/-%.1f m", kTool[b.tool], b.x, b.y, b.z, b.radius, b.strength, b.affects,
              (int)under.size(), r.inBrush, r.verts, r.clamped, r.refused, r.roomUp, r.roomDown);
    return r;
}

StrokeResult checkHere(uintptr_t base, const Brush& in) {
    StrokeResult r;
    if (!codeCheck(base)) { r.msg = "unsupported game version"; return r; }
    const Brush b = sane(in);
    const std::vector<Hdr> under = piecesUnder(base, b, b.radius, true);
    roomAt(under, b, r);
    SL::event("TERRAIN", "sculpt check at (%.1f, %.1f, %.1f) r %.1f affects %d: %zu pieces", b.x, b.y, b.z, b.radius, b.affects, under.size());
    for (const auto& h : under) {
        Mesh m; std::string why;
        const bool ok = loadMesh(h, m, why);
        int inB = 0;
        if (ok) {
            const std::vector<char> steep = (b.affects == AffectGround) ? steepVerts(m) : std::vector<char>();
            for (int v = 0; v < h.key.nVert; ++v) { double d; if (vertexInBrush(m, v, b, steep, d)) ++inB; }
            ++r.pieces; r.inBrush += inB;
        } else ++r.refused;
        SL::event("TERRAIN", "  piece @%p %s %.0f m wide, z %.2f..%.2f, %d triangles %d points %d nodes, step %.3f cm: %s%s",
                  (void*)h.bound, h.tile ? "tile" : "piece", h.width(), h.key.mn[2], h.key.mx[2], h.key.nPoly, h.key.nVert,
                  h.key.nNode, h.sc[2] * 100.0, ok ? "OK" : "REFUSED ", ok ? "" : why.c_str());
        if (ok) SL::event("TERRAIN", "    %d points in the brush", inB);
    }
    r.ok = r.pieces > 0 && r.refused == 0;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%d pieces OK, %d refused, %d points in brush, room here +%.1f / -%.1f m", r.pieces, r.refused,
                  r.inBrush, r.roomUp, r.roomDown);
    r.msg = buf;
    return r;
}

// Puts vertices of every live piece with this key back from `from` to `to` (only where they still hold `from`).
static int restore(uintptr_t base, const std::vector<Hdr>& live, const Key& key, const std::map<uint16_t, std::pair<int16_t, int16_t>>& want) {
    int n = 0;
    for (const auto& h : live) {
        if (!(h.key == key)) continue;
        Mesh m; std::string why;
        if (!loadMesh(h, m, why)) { logRefusal(h, why); continue; }
        std::vector<std::pair<int, int16_t>> ch;
        for (const auto& [v, ft] : want) {
            if (v >= h.key.nVert) continue;
            if (m.V[(size_t)v * 3 + 2] == ft.first && ft.first != ft.second) ch.emplace_back(v, ft.second);
        }
        if (ch.empty()) continue;
        if (!writeZ(base, m, ch, why)) { logRefusal(h, why); continue; }
        n += (int)ch.size();
    }
    return n;
}

int undoLast(uintptr_t base) {
    if (g_undo.empty()) return -1;
    if (!codeCheck(base)) return 0;
    std::vector<Change> st = std::move(g_undo.back());
    g_undo.pop_back();
    std::map<int, std::map<uint16_t, std::pair<int16_t, int16_t>>> byRec;   // rec -> v -> (after, before)
    for (auto it = st.rbegin(); it != st.rend(); ++it) {
        // A drag moves the same point many times: keep the newest "after" and walk "before" back to the oldest
        auto& m = byRec[it->rec];
        auto f = m.find(it->v);
        if (f == m.end()) m.emplace(it->v, std::make_pair(it->after, it->before));
        else f->second.second = it->before;
        setTarget(g_recs[it->rec], it->v, it->after, it->before);
    }
    std::vector<Hdr> live;
    collectLive(base, live);
    int n = 0;
    for (const auto& [ri, want] : byRec) n += restore(base, live, g_recs[ri].key, want);
    SL::event("TERRAIN", "sculpt undo: %d points put back (%zu strokes left)", n, g_undo.size());
    return n;
}

int resetAll(uintptr_t base) {
    int n = 0;
    if (codeCheck(base)) {
        std::vector<Hdr> live;
        collectLive(base, live);
        for (const auto& r : g_recs) {
            std::map<uint16_t, std::pair<int16_t, int16_t>> want;
            for (const auto& [v, vr] : r.v) want.emplace(v, std::make_pair(vr.target, vr.orig));
            n += restore(base, live, r.key, want);
        }
    }
    SL::event("TERRAIN", "sculpt reset: %d points put back, all edits forgotten", n);
    forgetAll();
    return n;
}

int maintain(uintptr_t base) {
    bool any = false;
    for (const auto& r : g_recs) if (!r.v.empty()) { any = true; break; }
    if (!any || !codeCheck(base)) return 0;
    std::vector<Hdr> live;
    collectLive(base, live);
    int n = 0;
    for (const auto& r : g_recs) {
        if (r.v.empty()) continue;
        for (const auto& h : live) {
            if (!(h.key == r.key) || g_reapplyFailed.count(h.bound)) continue;
            std::vector<int16_t> V((size_t)h.key.nVert * 3);
            if (!E::safeReadBytes(h.verts, V.data(), V.size() * 2)) continue;
            int atTarget = 0, atOrig = 0;
            for (const auto& [v, vr] : r.v) {
                const int16_t z = V[(size_t)v * 3 + 2];
                if (z == vr.target) ++atTarget; else if (z == vr.orig) ++atOrig;
            }
            if (atTarget == (int)r.v.size()) continue;
            if (atOrig + atTarget != (int)r.v.size()) {
                g_reapplyFailed.insert(h.bound);
                SL::event("TERRAIN", "sculpt keep: piece @%p came back with other heights, edits not re-applied", (void*)h.bound);
                continue;
            }
            Mesh m; std::string why;
            std::vector<std::pair<int, int16_t>> ch;
            if (loadMesh(h, m, why)) {
                for (const auto& [v, vr] : r.v) if (m.V[(size_t)v * 3 + 2] == vr.orig) ch.emplace_back(v, vr.target);
                if (writeZ(base, m, ch, why)) {
                    n += (int)ch.size();
                    SL::event("TERRAIN", "sculpt keep: re-applied %zu points on streamed-in piece @%p", ch.size(), (void*)h.bound);
                    continue;
                }
            }
            g_reapplyFailed.insert(h.bound);
            logRefusal(h, why);
        }
    }
    return n;
}

int editedVertexCount() {
    size_t n = 0;
    for (const auto& r : g_recs) n += r.v.size();
    return (int)n;
}
int undoDepth() { return (int)g_undo.size(); }
void forgetAll() { g_recs.clear(); g_undo.clear(); g_reapplyFailed.clear(); g_loggedRefusals.clear(); }

void gatherOverlay(uintptr_t base, const Brush& in, std::vector<Seg3>& segs, std::vector<Dot3>& dots, size_t maxSegs, size_t maxDots) {
    segs.clear(); dots.clear();
    if (!codeCheck(base)) return;
    const Brush b = sane(in);
    const float reach = std::max(b.radius * 1.6f, 60.0f);
    for (const auto& h : piecesUnder(base, b, reach)) {
        Mesh m; std::string why;
        if (!loadMesh(h, m, why)) { logRefusal(h, why); continue; }
        const Record* rec = recordOf(h.key);
        const std::vector<char> steep = (b.affects == AffectGround) ? steepVerts(m) : std::vector<char>();
        const int nV = h.key.nVert;
        std::vector<char> nearV((size_t)nV, 0);
        std::vector<float> dz((size_t)nV, 0.0f);
        if (rec) for (const auto& [v, vr] : rec->v) if (v < nV) dz[v] = (float)((vr.target - vr.orig) * h.sc[2]);
        for (int v = 0; v < nV; ++v) {
            const double dx = m.vx(v, 0) - b.x, dy = m.vx(v, 1) - b.y;
            nearV[v] = (dx * dx + dy * dy < (double)reach * reach) && std::fabs(m.vx(v, 2) - b.z) < reach * 0.75 + 10.0;
            double d;
            if (dots.size() < maxDots && vertexInBrush(m, v, b, steep, d)) {
                Dot3 dt{ { (float)m.vx(v, 0), (float)m.vx(v, 1), (float)m.vx(v, 2) }, rec && rec->v.count((uint16_t)v) > 0, dz[v] };
                dots.push_back(dt);
            }
        }
        std::set<uint32_t> done;
        for (int p = 0; p < h.key.nPoly && segs.size() < maxSegs; ++p) {
            const uint16_t* t = &m.tri[(size_t)p * 3];
            if (!nearV[t[0]] && !nearV[t[1]] && !nearV[t[2]]) continue;
            for (int j = 0; j < 3 && segs.size() < maxSegs; ++j) {
                const uint16_t a = t[j], c = t[(j + 1) % 3];
                const uint32_t k = (uint32_t)std::min(a, c) << 16 | std::max(a, c);
                if (!done.insert(k).second) continue;
                Seg3 s{ { (float)m.vx(a, 0), (float)m.vx(a, 1), (float)m.vx(a, 2) }, { (float)m.vx(c, 0), (float)m.vx(c, 1), (float)m.vx(c, 2) },
                        0.5f * (dz[a] + dz[c]) };
                segs.push_back(s);
            }
        }
        if (segs.size() >= maxSegs && dots.size() >= maxDots) break;
    }
}

// ---- Game side ---------------------------------------------------------------------------------------------------------
#ifndef SHVI_STATIC
namespace {
namespace N = shvi::natives;
namespace R = shades::engine::rage;
namespace FG = shades::engine::feature_guard;

struct Runtime {
    // Studio reticle (FreeCam with the menu closed)
    bool       targetValid = false;
    shvi::Vec3 target{};
    int        targetAge = 1000;
    // Mouse brush (Studio workspace)
    bool       mouseHit = false;
    float      mouseP[3]{};
    int        rayDiv = 0;
    // Painting (mouse drag, or E held in FreeCam)
    bool       painting = false;
    bool       dragHasUndo = false;   // this drag already opened its undo step
    float      flattenZ = 0.0f;       // Flatten levels to the height where the drag started
    ULONGLONG  lastPaintMs = 0;
    int        dragSteps = 0, dragMoves = 0, dragRefused = 0, dragClamped = 0;
    std::string dragMsg;
    bool       keyPaint = false, keyInvert = false;
    int        keyAge = 1000;
    bool       prevR = false;
    // Upkeep
    int        maintDiv = 0;
    int        overlayDiv = 1000;
    bool       codeChecked = false, codeOk = false;
    float      roomUp = -1.0f, roomDown = -1.0f;
    std::vector<Seg3> segs;
    std::vector<Dot3> dots;
} g_rt;

std::mutex  g_statusMx;
std::string g_status = "Pick a tool, then click and drag on the ground";

void setStatus(const std::string& st) { std::lock_guard<std::mutex> lk(g_statusMx); g_status = st; }

uintptr_t liveBase() {
    const uintptr_t b = R::gameImageBase();
    if (!g_rt.codeChecked) { g_rt.codeOk = codeCheck(b); g_rt.codeChecked = true; }
    return g_rt.codeOk ? b : 0;
}

float groundAt(float x, float y, float zHint) {
    float z = 0.0f, nb[16] = {};
    if (N::WORLD::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD(shvi::Vec3{ x, y, zHint + 1.5f }, &z, nb) && std::isfinite(z)) return z;
    return zHint - 1.0f;
}

Brush settingsBrush(const ShadesState& s) {
    Brush b;
    b.radius = s.terrainRadius; b.strength = s.terrainStrength; b.falloff = s.terrainFalloff;
    b.tool = s.terrainTool; b.affects = s.terrainAffects;
    return b;
}

// Brush centre: the mouse (Studio workspace), else the Studio reticle, else (menu buttons only) the player's feet.
bool brushPos(const ShadesState& s, shvi::Vec3 pPos, bool allowPlayer, float out[3]) {
    if (s.terrainMouseValid && g_rt.mouseHit) { std::memcpy(out, g_rt.mouseP, sizeof(g_rt.mouseP)); return true; }
    if (g_rt.targetValid && g_rt.targetAge < 30) { out[0] = g_rt.target.x; out[1] = g_rt.target.y; out[2] = g_rt.target.z; return true; }
    if (!allowPlayer) return false;
    out[0] = pPos.x; out[1] = pPos.y; out[2] = groundAt(pPos.x, pPos.y, pPos.z);
    return true;
}

Brush brushFor(const ShadesState& s, shvi::Vec3 pPos) {
    Brush b = settingsBrush(s);
    float p[3];
    brushPos(s, pPos, true, p);
    b.x = p[0]; b.y = p[1]; b.z = p[2];
    return b;
}

std::string roomText(const StrokeResult& r) {
    char room[64];
    std::snprintf(room, sizeof(room), " | room here +%.1f / -%.1f m", r.roomUp, r.roomDown);
    return room;
}

// Menu "Apply Brush": one stroke of the full Strength at the brush.
void stroke(const ShadesState& s, shvi::Vec3 pPos, bool invert, int toast) {
    const uintptr_t base = liveBase();
    if (!base) { setStatus("Unsupported game version - nothing written"); if (toast) pushToast("Terrain Sculpt: unsupported game version (see ShadesScene.log)"); return; }
    Brush b = brushFor(s, pPos);
    if (invert && b.tool == ToolRaise) b.tool = ToolLower;
    else if (invert && b.tool == ToolLower) b.tool = ToolRaise;
    setStrokeLogging(true);
    const StrokeResult r = applyStroke(base, b);
    g_rt.roomUp = r.roomUp; g_rt.roomDown = r.roomDown;
    setStatus(r.msg + roomText(r));
    if (toast) pushToast("Terrain Sculpt: " + r.msg);
    g_rt.overlayDiv = 1000;
}

// One step of a drag: Strength is metres per second of painting.
void paintStep(const ShadesState& s, const float pos[3], bool invert, double dtSec) {
    const uintptr_t base = liveBase();
    if (!base) return;
    Brush b = settingsBrush(s);
    b.x = pos[0]; b.y = pos[1];
    b.z = (b.tool == ToolFlatten) ? g_rt.flattenZ : pos[2];
    if (invert && b.tool == ToolRaise) b.tool = ToolLower;
    else if (invert && b.tool == ToolLower) b.tool = ToolRaise;
    b.strength = (float)std::max(0.002, (double)s.terrainStrength * dtSec);
    setStrokeLogging(g_rt.dragSteps == 0);   // first step of each drag goes to the log, the rest is summed up at the end
    const StrokeResult r = applyStroke(base, b, g_rt.dragHasUndo);
    setStrokeLogging(true);
    ++g_rt.dragSteps;
    if (r.ok) g_rt.dragHasUndo = true;
    g_rt.dragMoves += r.verts;
    g_rt.dragRefused = std::max(g_rt.dragRefused, r.refused);
    g_rt.dragClamped += r.clamped;
    g_rt.dragMsg = r.msg;
    g_rt.roomUp = r.roomUp; g_rt.roomDown = r.roomDown;
    if (g_rt.overlayDiv < 1000) g_rt.overlayDiv += 3;   // wireframe follows the edit closely while painting
}

void endDrag(const ShadesState& s) {
    if (!g_rt.painting) return;
    g_rt.painting = false;
    static const char* kTool[] = { "Raise", "Lower", "Flatten", "Smooth" };
    char buf[200];
    if (g_rt.dragMoves > 0) {
        std::snprintf(buf, sizeof(buf), "%s stroke done (%d point moves%s) - Ctrl+Z undoes it", kTool[std::clamp(s.terrainTool, 0, 3)],
                      g_rt.dragMoves, g_rt.dragClamped ? ", some points hit their limit" : "");
        setStatus(buf);
    } else {
        setStatus("Nothing moved: " + g_rt.dragMsg);
        pushToast("Terrain: " + g_rt.dragMsg);
    }
    SL::event("TERRAIN", "sculpt drag: %d steps, %d point moves, %d clamped, %d refused (max per step)", g_rt.dragSteps, g_rt.dragMoves,
              g_rt.dragClamped, g_rt.dragRefused);
    g_rt.overlayDiv = 1000;
}
} // namespace

void setBrushTarget(bool valid, const shvi::Vec3& p) {
    if (!valid || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
    g_rt.targetValid = true;
    g_rt.target = p;
    g_rt.targetAge = 0;
}

bool handleAction(ActionId act, ShadesState& s, shvi::Ped /*player*/, shvi::Vec3 pPos) {
    switch (act) {
        case ActionId::TerrainSculptApply: case ActionId::TerrainSculptUndo:
        case ActionId::TerrainSculptReset: case ActionId::TerrainSculptCheck: break;
        default: return false;
    }
    const uintptr_t base = liveBase();
    if (!base) { pushToast("Terrain Sculpt: unsupported game version (see ShadesScene.log)"); return true; }
    char buf[160];
    switch (act) {
        case ActionId::TerrainSculptApply: stroke(s, pPos, false, 1); break;
        case ActionId::TerrainSculptUndo: {
            endDrag(s);
            const int n = undoLast(base);
            if (n < 0) std::snprintf(buf, sizeof(buf), "nothing to undo");
            else std::snprintf(buf, sizeof(buf), "undone, %d points put back (%d steps left)", n, undoDepth());
            setStatus(buf); pushToast(std::string("Terrain: ") + buf);
            g_rt.overlayDiv = 1000;
            break;
        }
        case ActionId::TerrainSculptReset: {
            endDrag(s);
            const int n = resetAll(base);
            std::snprintf(buf, sizeof(buf), "all edits removed, %d points put back", n);
            setStatus(buf); pushToast(std::string("Terrain: ") + buf);
            g_rt.overlayDiv = 1000;
            break;
        }
        case ActionId::TerrainSculptCheck: {
            const StrokeResult r = checkHere(base, brushFor(s, pPos));
            g_rt.roomUp = r.roomUp; g_rt.roomDown = r.roomDown;
            setStatus(r.msg); pushToast("Terrain check: " + r.msg + " (details in ShadesScene.log)");
            break;
        }
        default: break;
    }
    return true;
}

void tick(ShadesState& s, shvi::Vec3 /*pPos*/) {
    if (g_rt.targetAge < 100000) ++g_rt.targetAge;
    if (FG_SCOPE(s.terrainKeepEdits); s.terrainKeepEdits) {
        if (++g_rt.maintDiv >= 60 && editedVertexCount() > 0 && !g_rt.painting) {
            g_rt.maintDiv = 0;
            if (const uintptr_t base = liveBase()) {
                const int n = maintain(base);
                if (n > 0) { g_rt.overlayDiv = 1000; setStatus("Re-applied " + std::to_string(n) + " edited points on ground that streamed back in"); }
            }
        }
    }
}

bool studioKeys(ShadesState& s, bool padApply) {
    if (FG_SCOPE(s.terrainSculptMode); s.terrainSculptMode) {
        const bool keyE = (GetAsyncKeyState('E') & 0x8000) != 0;
        const bool keyQ = (GetAsyncKeyState('Q') & 0x8000) != 0;
        const bool keyR = (GetAsyncKeyState('R') & 0x8000) != 0;
        g_rt.keyPaint = keyE || padApply;
        g_rt.keyInvert = keyQ;
        g_rt.keyAge = 0;
        if (keyR && !g_rt.prevR) {
            if (const uintptr_t base = liveBase()) {
                endDrag(s);
                const int n = undoLast(base);
                setStatus(n < 0 ? std::string("Nothing to undo") : "Undone, " + std::to_string(n) + " points put back");
                g_rt.overlayDiv = 1000;
            }
        }
        g_rt.prevR = keyR;
        return true;
    }
    g_rt.keyPaint = false;
    return false;
}

void studioFrame(ShadesState& s, const float vp[16], bool vpValid, HudSnapshot& snap) {
    TerrainOverlay& o = snap.terrainOverlay;
    o = TerrainOverlay{};
    if (g_rt.keyAge < 100000) ++g_rt.keyAge;
    if (FG_SCOPE(s.terrainSculptMode); s.terrainSculptMode) {
        o.active = true;
        o.editedPts = editedVertexCount();
        o.undoSteps = undoDepth();
        std::snprintf(o.status, sizeof(o.status), "%s", statusLine().c_str());
        const uintptr_t base = liveBase();
        if (!base) {
            o.unsupported = true;
            std::snprintf(o.status, sizeof(o.status), "This game version is not supported - nothing is written");
            endDrag(s);
            return;
        }

        // 1. Mouse ray onto the editable collision (every other tick; every tick while painting)
        if (s.terrainMouseValid && vpValid) {
            if (++g_rt.rayDiv >= 2 || g_rt.painting) {
                g_rt.rayDiv = 0;
                double ro[3], rd[3], hit[3];
                g_rt.mouseHit = screenRay(vp, s.terrainMouseNX, s.terrainMouseNY, ro, rd) &&
                                raycast(base, ro, rd, 1500.0, s.terrainAffects, hit);
                if (g_rt.mouseHit) for (int a = 0; a < 3; ++a) g_rt.mouseP[a] = (float)hit[a];
            }
        } else {
            g_rt.mouseHit = false;
        }
        float pos[3]{};
        const bool have = brushPos(s, shvi::Vec3{}, false, pos);

        // 2. Painting: left mouse in the viewport, or E held in FreeCam
        const bool keyHeld = g_rt.keyPaint && g_rt.keyAge <= 3;
        const bool mouseHeld = s.terrainPaintDown && s.terrainMouseValid;
        const bool wantPaint = (mouseHeld || keyHeld) && have;
        const bool invert = mouseHeld ? s.terrainPaintInvert : g_rt.keyInvert;
        if (wantPaint) {
            const ULONGLONG now = GetTickCount64();
            if (!g_rt.painting) {
                g_rt.painting = true;
                g_rt.dragHasUndo = false;
                g_rt.dragSteps = g_rt.dragMoves = g_rt.dragRefused = g_rt.dragClamped = 0;
                g_rt.dragMsg.clear();
                g_rt.flattenZ = pos[2];
                g_rt.lastPaintMs = now - 60;
            }
            if (now - g_rt.lastPaintMs >= 60) {
                const double dt = std::clamp((double)(now - g_rt.lastPaintMs) / 1000.0, 0.02, 0.25);
                g_rt.lastPaintMs = now;
                paintStep(s, pos, invert, dt);
            }
        } else if (g_rt.painting && !(s.terrainPaintDown || keyHeld)) {
            endDrag(s);
        }
        o.painting = g_rt.painting;

        if (!have) {
            std::snprintf(o.label, sizeof(o.label), "Point at the ground");
            return;
        }

        // 3. Wireframe + points under the brush (refreshed every few ticks, sooner after an edit)
        Brush b = settingsBrush(s);
        b.x = pos[0]; b.y = pos[1];
        b.z = (g_rt.painting && b.tool == ToolFlatten) ? g_rt.flattenZ : pos[2];
        if (++g_rt.overlayDiv >= 8) { g_rt.overlayDiv = 0; gatherOverlay(base, b, g_rt.segs, g_rt.dots, 1600, 600); }
        o.brushValid = true;
        o.brushZ = pos[2];
        o.ptsInBrush = (int)g_rt.dots.size();
        o.roomUp = g_rt.roomUp; o.roomDown = g_rt.roomDown;
        o.showMesh = s.terrainShowMesh;

        static const char* kTool[] = { "RAISE", "LOWER", "FLATTEN", "SMOOTH" };
        const char* toolName = kTool[std::clamp(s.terrainTool, 0, 3)];
        if (invert && s.terrainTool == ToolRaise) toolName = "LOWER";
        else if (invert && s.terrainTool == ToolLower) toolName = "RAISE";
        std::snprintf(o.label, sizeof(o.label), "%s  %.0f m  |  %d point%s", toolName, b.radius, o.ptsInBrush, o.ptsInBrush == 1 ? "" : "s");

        if (!vpValid) return;
        namespace M = shades::math;
        o.centerValid = M::worldToScreenNorm(vp, shvi::Vec3{ b.x, b.y, pos[2] }, o.cx, o.cy);
        const float r = std::clamp(b.radius, 1.0f, 200.0f);
        const float rin = r * (1.0f - std::clamp(s.terrainFalloff, 0.0f, 1.0f));
        int okOut = 0, okIn = 0;
        for (int k = 0; k < TerrainOverlay::kRing; ++k) {
            const float a = (float)k * (6.2831853f / (float)TerrainOverlay::kRing);
            const float ca = std::cos(a), sa = std::sin(a);
            if (M::worldToScreenNorm(vp, shvi::Vec3{ b.x + ca * r, b.y + sa * r, pos[2] + 0.2f }, o.ringX[k], o.ringY[k])) ++okOut;
            else o.ringX[k] = o.ringY[k] = -1.0f;
            if (rin > 0.5f && M::worldToScreenNorm(vp, shvi::Vec3{ b.x + ca * rin, b.y + sa * rin, pos[2] + 0.2f }, o.innX[k], o.innY[k])) ++okIn;
            else o.innX[k] = o.innY[k] = -1.0f;
        }
        o.ringValid = okOut >= 2;
        o.innerValid = okIn >= 2;
        float ax, ay, bx, by;
        o.segs.reserve(g_rt.segs.size() * 5);
        for (const auto& sg : g_rt.segs) {
            if (!M::worldToScreenNorm(vp, shvi::Vec3{ sg.a[0], sg.a[1], sg.a[2] }, ax, ay)) continue;
            if (!M::worldToScreenNorm(vp, shvi::Vec3{ sg.b[0], sg.b[1], sg.b[2] }, bx, by)) continue;
            o.segs.insert(o.segs.end(), { ax, ay, bx, by, sg.delta });
        }
        o.dots.reserve(g_rt.dots.size() * 4);
        for (const auto& d : g_rt.dots) {
            if (!M::worldToScreenNorm(vp, shvi::Vec3{ d.p[0], d.p[1], d.p[2] }, ax, ay)) continue;
            o.dots.insert(o.dots.end(), { ax, ay, d.edited ? 1.0f : 0.0f, d.delta });
        }
    } else {
        endDrag(s);
        g_rt.mouseHit = false;
    }
}

std::string statusLine() {
    std::string st;
    { std::lock_guard<std::mutex> lk(g_statusMx); st = g_status; }
    return st;
}
#endif

} // namespace shades::features::terrain_sculpt
