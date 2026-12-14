#include "features/building_catalog_fx.h"

#include "data/map_regions.h"
#include "data/shades_data.h"
#include "engine/scene_log.h"
#include "engine/sig_scan.h"
#include "natives.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

using namespace shvi;
namespace N  = shvi::natives;
namespace E  = shades::engine;
namespace SL = shades::engine::scene_log;
namespace SD = shades::sdata;

namespace shades::features::buildings {

std::vector<std::string> g_labels;
std::vector<std::string> g_subLabels;
std::vector<uint8_t>     g_hereNow;
std::string              g_statusText = "Buildings: waiting for the game data...";
bool                     g_uiSurveyActive = false;

namespace {

// ---- Game layout, game_scarlett_master 1.0.2.1 (in-memory RVAs) -------------------------------------------------
// Building pool: created at 0x05AD8E40 with config hash joaat("Building") = 0x5411E15C and 0xE0-byte entities,
// pointer stored at 0x0A9EC938 (fwBasePool: +0x00 storage, +0x08 entity size, +0x0C capacity, +0x10 live count,
// +0x28 per-slot flags (u32), +0x30 "in use" mask). Allocator at 0x02055960.
constexpr uintptr_t kBuildingPoolPtrRva = 0x0A9EC938;
constexpr uint32_t  kBuildingElemSize   = 0xE0;
// Entity (any non-ped CEntity, from GET_ENTITY_COORDS 0x03C09D00 -> 0x003501B0 and GET_ENTITY_HEADING -> 0x02084FA0):
//   +0x20 archetype*, +0x30 entity type byte, +0x40 right row, +0x50 forward row, +0x60 up row,
//   +0x70 position: x, y, z floats + a u32 whose two int16 halves are 32 m sector offsets for x and y
//   (decoder 0x04DC3790: pos.xy += int16(w.lo, w.hi) * 32),
//   +0x88 u16 draw (LOD) distance (GET/SET_ENTITY_LOD_DIST 0x03C2FE80 / 0x05DAA8C0).
constexpr size_t kEntArch  = 0x20;
constexpr size_t kEntType  = 0x30;
constexpr size_t kEntRight = 0x40;
constexpr size_t kEntFwd   = 0x50;
constexpr size_t kEntPos   = 0x70;
constexpr size_t kEntLod   = 0x88;
constexpr size_t kEntCopy  = 0xA0;
// Archetype (fwArchetype / CBaseModelInfo): +0x30 bbox min, +0x40 bbox max (GET_MODEL_DIMENSIONS impl 0x020A1740),
// +0x5C streaming slot (low 22 bits), +0x60 64-bit model key, +0x68 32-bit model hash, +0x99 low 3 bits = type.
constexpr size_t kArMin    = 0x30;
constexpr size_t kArMax    = 0x40;
constexpr size_t kArKey    = 0x60;
constexpr size_t kArHash   = 0x68;
constexpr size_t kArType   = 0x99;
constexpr size_t kArCopy   = 0xA0;
// Model key -> streaming slot -> archetype (same tables the game's own lookup 0x000BF810 -> 0x04E929D0 reads).
constexpr uintptr_t kStreamBucketCnt = 0x076D5CD4;
constexpr uintptr_t kStreamBucketArr = 0x076D5CD8;
constexpr uintptr_t kMiBitmapPtr     = 0x076D5CC0;
constexpr uintptr_t kMiTablePtr      = 0x076D5C98;
constexpr uintptr_t kMiStride        = 0x076D5CA0;

struct Preflight { uintptr_t rva; const char* pat; const char* what; };
const Preflight kPreflight[] = {
    { 0x05AD8E4D, "41 B8 5C E1 11 54",                          "Building pool config hash" },
    { 0x05AD8E94, "41 B8 E0 00 00 00",                          "Building entity size" },
    { 0x05AD8EAC, "48 89 3D 85 3A F1 04",                       "Building pool pointer store" },
    { 0x020A175B, "C5 F8 28 40 30 C5 F8 29 07 C5 F8 28 40 40", "model size box offsets" },
    { 0x003501D6, "C5 F8 28 40 70",                             "entity position offset" },
};

constexpr float kRad2Deg = 57.2957795f;
constexpr float kDeg2Rad = 0.0174532925f;
constexpr int   kMaxParts = 12;
constexpr size_t kMaxEntries = 200000;

enum Cat : uint8_t { CatSmall = 0, CatMid = 1, CatHigh = 2, CatSky = 3, CatWide = 4 };

struct Entry {
    uint64_t          key64 = 0;
    uint32_t          hash32 = 0;
    float             mn[3]{}, mx[3]{};
    int               lodDist = 0;
    float             x = 0.0f, y = 0.0f, z = 0.0f, heading = 0.0f;
    uint32_t          seen = 0;        // scans it was found in as a main building
    uint32_t          lodVotes = 0;    // scans it was found sitting on a more detailed copy (= far LOD model)
    std::vector<Part> parts;
    // derived, not saved
    std::string       area;
    uint8_t           cat = CatSmall;
    uint32_t          hereSeq = 0;
};

std::vector<Entry>                     g_entries;
std::unordered_map<uint64_t, int>      g_byKey;
std::unordered_map<uint32_t, int>      g_byHash;
std::unordered_map<uint32_t, uint64_t> g_partByHash;
std::vector<int>                       g_uiToEntry;   // script thread; matches g_labels

// A far LOD stand-in: found sitting on a more detailed copy in more scans than it was found as the building itself.
bool isLodEntry(const Entry& e) { return e.lodVotes > e.seen; }

int       g_ready = 0;           // 0 not checked, 1 ok, -1 off (other game build)
bool      g_loaded = false;
bool      g_dirty = false;
ULONGLONG g_lastSave = 0;
bool      g_labelsDirty = true;
int       g_lastCat = -1;
ULONGLONG g_lastLabelBuild = 0;
Vec3      g_labelPos{};
uint32_t  g_scanSeq = 0;
uint32_t  g_lastPassiveSeq = 0;
ULONGLONG g_lastScanEnd = 0;
Vec3      g_lastScanPos{};
bool      g_scanRequested = true;
int       g_loggedScans = 0;
int       g_sampleDumps = 0;
bool      g_poolErrLogged = false;

struct ArchInfo {
    uint64_t key64 = 0;
    uint32_t hash32 = 0;
    float    mn[3]{}, mx[3]{};
    bool     prop = false;
};
struct Inst {
    int      arch = -1;
    float    x = 0.0f, y = 0.0f, z = 0.0f, heading = 0.0f;
    uint16_t lod = 0;
};
struct Scan {
    bool      active = false;
    bool      survey = false;
    uint32_t  seq = 0;
    uint32_t  cursor = 0;
    uintptr_t storage = 0, flags = 0;
    uint32_t  capacity = 0, live = 0, mask = 0;
    std::unordered_map<uintptr_t, int> archIdx;
    std::vector<ArchInfo> archs;
    std::vector<Inst>     insts;
    // "Same spot" grouping, built while reading (1 m cells, linked lists through cellNext, union-find in parent)
    std::unordered_map<uint64_t, int> cellHead;
    std::vector<int>      cellNext;
    std::vector<int>      parent;
    uint32_t  typeHist[16]{};
    uint32_t  badPos = 0, badRot = 0, badArch = 0, propsSkipped = 0;
    ULONGLONG started = 0;
};
Scan g_scan;

struct Survey {
    bool              active = false;
    bool              wholeMap = false;
    std::vector<Vec3> stops;
    size_t            idx = 0;
    ULONGLONG         stopStarted = 0;
    bool              scanning = false;
    bool              frozePlayer = false;
    Ped               player{};
    int               foundAtStart = 0;
    ULONGLONG         started = 0;
    ULONGLONG         unfreezeAt = 0;  // after the survey: when to let go of the frozen player
};
Survey g_survey;

void setStatus(const std::string& t) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_statusText = t;
    g_uiSurveyActive = g_survey.active;
}

ULONGLONG nowMs() { return GetTickCount64(); }

std::string dataPath() {
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&dataPath), &hm) && hm) {
        char path[MAX_PATH]{};
        if (GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
            std::string dir(path);
            const size_t sl = dir.find_last_of("\\/");
            if (sl != std::string::npos) dir.resize(sl + 1);
            dir += "ShadesData";
            CreateDirectoryA(dir.c_str(), nullptr);
            return dir + "\\buildings_found.tsv";
        }
    }
    return "scripts\\ShadesData\\buildings_found.tsv";
}

bool finite3(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }

float extentX(const float* mn, const float* mx) { return mx[0] - mn[0]; }
float extentY(const float* mn, const float* mx) { return mx[1] - mn[1]; }
float extentZ(const float* mn, const float* mx) { return mx[2] - mn[2]; }
float volumeOf(const float* mn, const float* mx) {
    return std::max(0.01f, extentX(mn, mx)) * std::max(0.01f, extentY(mn, mx)) * std::max(0.01f, extentZ(mn, mx));
}

// Something you would call a building: stands up, has a real footprint, isn't a whole terrain sheet.
bool buildingLike(const float* mn, const float* mx) {
    const float ex = extentX(mn, mx), ey = extentY(mn, mx), ez = extentZ(mn, mx);
    const float big = std::max(ex, ey), small = std::min(ex, ey);
    return ez >= 3.0f && big >= 4.0f && small >= 1.5f && big <= 800.0f && ez <= 700.0f;
}

uint8_t categoryOf(const float* mn, const float* mx) {
    const float ez = extentZ(mn, mx);
    const float big = std::max(extentX(mn, mx), extentY(mn, mx));
    if (big >= 60.0f && ez < 30.0f) return CatWide;
    if (ez < 12.0f)  return CatSmall;
    if (ez < 40.0f)  return CatMid;
    if (ez < 100.0f) return CatHigh;
    return CatSky;
}

const char* categoryNoun(uint8_t c) {
    switch (c) {
        case CatSmall: return "House/Small";
        case CatMid:   return "Mid-Rise";
        case CatHigh:  return "High-Rise";
        case CatSky:   return "Skyscraper";
        default:       return "Wide Structure";
    }
}

// A far LOD model has (almost) the same size box as the detailed model it stands in for.
bool similarDims(const ArchInfo& a, const ArchInfo& b) {
    for (int k = 0; k < 3; ++k) {
        const float ea = std::max(0.5f, a.mx[k] - a.mn[k]);
        const float eb = std::max(0.5f, b.mx[k] - b.mn[k]);
        const float r = ea / eb;
        if (r < 0.85f || r > 1.18f) return false;
    }
    return true;
}

float headingDelta(float a, float b) {
    float d = std::fmod(a - b + 540.0f, 360.0f) - 180.0f;
    return d;
}

void describeArea(float x, float y, std::string& out) {
    char buf[96] = {};
    if (!shades::data::describeMapPosition(x, y, buf, sizeof(buf)) || !buf[0]) {
        std::snprintf(buf, sizeof(buf), "Leonida %.1fk, %.1fk", x / 1000.0f, y / 1000.0f);
    }
    out = buf;
}

// ---- Model residency (can the game create this model right now?) ------------------------------------------------
bool lookupPacked(uint64_t key64, uint32_t& outPacked) {
    const uintptr_t base = E::mainModule().base;
    if (!base || key64 == 0) return false;
    uint32_t nBuckets = 0;
    if (!E::safeRead<uint32_t>(base + kStreamBucketCnt, nBuckets) || nBuckets == 0 || nBuckets > 0xFFFFFu) return false;
    const uintptr_t b = base + kStreamBucketArr + static_cast<uintptr_t>((key64 % nBuckets) * 0x58ULL);
    uint32_t cnt = 0;
    uintptr_t keys = 0, vals = 0;
    if (!E::safeRead<uint32_t>(b + 0x04, cnt) || cnt == 0 || cnt > 0xFFFFu) return false;
    if (!E::safeRead<uintptr_t>(b + 0x08, keys) || keys < 0x10000ULL) return false;
    if (!E::safeRead<uintptr_t>(b + 0x18, vals) || vals < 0x10000ULL) return false;
    for (uint32_t i = 0; i < cnt; ++i) {
        uint64_t k = 0;
        if (!E::safeRead<uint64_t>(keys + i * 8ULL, k)) return false;
        if (k == key64) return E::safeRead<uint32_t>(vals + i * 4ULL, outPacked);
    }
    return false;
}

uintptr_t archetypeFromPacked(uint32_t packed) {
    const uintptr_t base = E::mainModule().base;
    const uint32_t idx = packed & 0x3FFFFFu;
    if (!base || idx >= 0x3FFFFFu) return 0;
    uintptr_t bitmap = 0, table = 0;
    uint32_t stride = 0;
    if (!E::safeRead<uintptr_t>(base + kMiBitmapPtr, bitmap) || bitmap < 0x10000ULL) return 0;
    if (!E::safeRead<uintptr_t>(base + kMiTablePtr, table) || table < 0x10000ULL) return 0;
    if (!E::safeRead<uint32_t>(base + kMiStride, stride) || stride < 8u || stride > 0x100u) return 0;
    uint8_t bits = 0;
    if (!E::safeRead<uint8_t>(bitmap + (idx >> 3), bits) || ((bits >> (idx & 7u)) & 1u) == 0) return 0;
    uintptr_t arch = 0;
    if (!E::safeRead<uintptr_t>(table + static_cast<uint64_t>(idx) * stride, arch) || arch < 0x10000ULL) return 0;
    return arch;
}

// ---- Preflight -------------------------------------------------------------------------------------------------
bool preflight() {
    if (g_ready != 0) return g_ready > 0;
    const auto& mm = E::mainModule();
    if (!mm.base) return false;
    for (const auto& p : kPreflight) {
        if (!E::matchPatternAt(mm.base + p.rva, p.pat)) {
            SL::event("BUILDINGS", "off: %s does not match this game build (rva 0x%llX) - Buildings folder disabled",
                      p.what, static_cast<unsigned long long>(p.rva));
            g_ready = -1;
            setStatus("Buildings need game version 1.0.2.1 (this build doesn't match, see ShadesScene.log)");
            return false;
        }
    }
    g_ready = 1;
    SL::event("BUILDINGS", "game layout matches (Building pool 0x%llX)", static_cast<unsigned long long>(kBuildingPoolPtrRva));
    return true;
}

// ---- Catalog file ------------------------------------------------------------------------------------------------
void registerParts(const Entry& e) {
    for (const auto& p : e.parts) {
        if (p.hash32 && p.key64) g_partByHash.emplace(p.hash32, p.key64);
    }
}

int addEntry(Entry&& e) {
    if (g_entries.size() >= kMaxEntries) return -1;
    e.cat = categoryOf(e.mn, e.mx);
    if (e.area.empty()) describeArea(e.x, e.y, e.area);
    const int idx = static_cast<int>(g_entries.size());
    g_byKey[e.key64] = idx;
    g_byHash.emplace(e.hash32, idx);
    registerParts(e);
    g_entries.push_back(std::move(e));
    return idx;
}

const char* nextField(const char* p, char* out, size_t cap) {
    size_t n = 0;
    while (*p && *p != '\t' && *p != '\r' && *p != '\n') {
        if (n + 1 < cap) out[n++] = *p;
        ++p;
    }
    out[n] = '\0';
    if (*p == '\t') ++p;
    return p;
}

void loadCatalog() {
    g_loaded = true;
    const std::string path = dataPath();
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) {
        SL::event("BUILDINGS", "no saved catalog yet (%s)", path.c_str());
        return;
    }
    char line[4096];
    char fld[2048];
    int loaded = 0, bad = 0;
    while (std::fgets(line, sizeof(line), f)) {
        if (line[0] == '#' || line[0] == '\r' || line[0] == '\n' || line[0] == '\0') continue;
        Entry e;
        const char* p = line;
        float v[13]{};
        p = nextField(p, fld, sizeof(fld)); e.key64 = std::strtoull(fld, nullptr, 16);
        p = nextField(p, fld, sizeof(fld)); e.hash32 = static_cast<uint32_t>(std::strtoul(fld, nullptr, 16));
        for (int k = 0; k < 11; ++k) { p = nextField(p, fld, sizeof(fld)); v[k] = std::strtof(fld, nullptr); }
        p = nextField(p, fld, sizeof(fld)); e.seen = static_cast<uint32_t>(std::strtoul(fld, nullptr, 10));
        p = nextField(p, fld, sizeof(fld)); e.lodVotes = static_cast<uint32_t>(std::strtoul(fld, nullptr, 10));
        p = nextField(p, fld, sizeof(fld));
        e.mn[0] = v[0]; e.mn[1] = v[1]; e.mn[2] = v[2];
        e.mx[0] = v[3]; e.mx[1] = v[4]; e.mx[2] = v[5];
        e.lodDist = static_cast<int>(v[6]);
        e.x = v[7]; e.y = v[8]; e.z = v[9]; e.heading = v[10];
        if (e.key64 == 0 || e.hash32 == 0 || !finite3(e.mn) || !finite3(e.mx) || !std::isfinite(e.x) ||
            !std::isfinite(e.y) || !std::isfinite(e.z) || g_byKey.count(e.key64)) { ++bad; continue; }
        // parts: key:hash:dx:dy:dz:dh,... ("-" = none)
        if (fld[0] && fld[0] != '-') {
            const char* q = fld;
            while (*q && static_cast<int>(e.parts.size()) < kMaxParts) {
                Part pt;
                char* end = nullptr;
                pt.key64 = std::strtoull(q, &end, 16); if (*end != ':') break; q = end + 1;
                pt.hash32 = static_cast<uint32_t>(std::strtoul(q, &end, 16)); if (*end != ':') break; q = end + 1;
                pt.dx = std::strtof(q, &end); if (*end != ':') break; q = end + 1;
                pt.dy = std::strtof(q, &end); if (*end != ':') break; q = end + 1;
                pt.dz = std::strtof(q, &end); if (*end != ':') break; q = end + 1;
                pt.dHeading = std::strtof(q, &end);
                if (pt.key64 && pt.hash32 && std::isfinite(pt.dx) && std::isfinite(pt.dy) && std::isfinite(pt.dz) &&
                    std::isfinite(pt.dHeading) && std::fabs(pt.dx) < 1000.0f && std::fabs(pt.dy) < 1000.0f && std::fabs(pt.dz) < 1000.0f)
                    e.parts.push_back(pt);
                q = end;
                if (*q == ',') ++q; else break;
            }
        }
        if (addEntry(std::move(e)) >= 0) ++loaded;
    }
    std::fclose(f);
    SL::event("BUILDINGS", "loaded %d buildings from %s (%d bad lines skipped)", loaded, path.c_str(), bad);
    g_labelsDirty = true;
}

void saveCatalog(const char* why) {
    if (!g_loaded) return;
    const std::string path = dataPath();
    const std::string tmp = path + ".tmp";
    FILE* f = nullptr;
    if (fopen_s(&f, tmp.c_str(), "wb") != 0 || !f) {
        SL::event("BUILDINGS", "save failed: can't write %s", tmp.c_str());
        return;
    }
    std::string out;
    out.reserve(g_entries.size() * 140 + 256);
    out += "# ShadesMenu building catalog v1 (GTA VI 1.0.2.1). Found by reading the game's Building pool.\n";
    out += "# key64\thash32\tminX\tminY\tminZ\tmaxX\tmaxY\tmaxZ\tlodDist\tx\ty\tz\theading\tseen\tlodVotes\tparts(key:hash:dx:dy:dz:dh,...)\n";
    char buf[512];
    for (const auto& e : g_entries) {
        std::snprintf(buf, sizeof(buf), "%016llX\t%08X\t%.2f\t%.2f\t%.2f\t%.2f\t%.2f\t%.2f\t%d\t%.2f\t%.2f\t%.2f\t%.1f\t%u\t%u\t",
            static_cast<unsigned long long>(e.key64), e.hash32, e.mn[0], e.mn[1], e.mn[2], e.mx[0], e.mx[1], e.mx[2],
            e.lodDist, e.x, e.y, e.z, e.heading, e.seen, e.lodVotes);
        out += buf;
        if (e.parts.empty()) {
            out += '-';
        } else {
            for (size_t i = 0; i < e.parts.size(); ++i) {
                const auto& p = e.parts[i];
                std::snprintf(buf, sizeof(buf), "%s%016llX:%08X:%.2f:%.2f:%.2f:%.1f", i ? "," : "",
                    static_cast<unsigned long long>(p.key64), p.hash32, p.dx, p.dy, p.dz, p.dHeading);
                out += buf;
            }
        }
        out += '\n';
    }
    const bool ok = std::fwrite(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    if (ok && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        g_dirty = false;
        SL::event("BUILDINGS", "saved %zu buildings (%s)", g_entries.size(), why);
    } else {
        SL::event("BUILDINGS", "save failed for %s (%s)", path.c_str(), why);
    }
    g_lastSave = nowMs();
}

// ---- Building pool scan ------------------------------------------------------------------------------------------
int archIndex(uintptr_t arch) {
    auto it = g_scan.archIdx.find(arch);
    if (it != g_scan.archIdx.end()) return it->second;
    alignas(16) uint8_t a[kArCopy];
    int result = -1;
    if (E::safeReadBytes(arch, a, sizeof(a))) {
        ArchInfo ai;
        std::memcpy(&ai.key64, a + kArKey, 8);
        std::memcpy(&ai.hash32, a + kArHash, 4);
        std::memcpy(ai.mn, a + kArMin, 12);
        std::memcpy(ai.mx, a + kArMax, 12);
        const uint8_t type = a[kArType] & 7u;
        bool ok = ai.key64 != 0 && ai.hash32 != 0 && (type == 1 || type == 3) && finite3(ai.mn) && finite3(ai.mx);
        for (int k = 0; ok && k < 3; ++k) {
            const float ext = ai.mx[k] - ai.mn[k];
            if (ext < 0.0f || ext > 4000.0f || std::fabs(ai.mn[k]) > 4000.0f || std::fabs(ai.mx[k]) > 4000.0f) ok = false;
        }
        if (ok) {
            ai.prop = SD::findObjectByHash(ai.hash32) != nullptr;   // one of the 26,531 props: has its own folder
            result = static_cast<int>(g_scan.archs.size());
            g_scan.archs.push_back(ai);
        }
    }
    if (result < 0) ++g_scan.badArch;
    g_scan.archIdx.emplace(arch, result);
    return result;
}

bool beginScan(bool survey) {
    const uintptr_t base = E::mainModule().base;
    uintptr_t pool = 0;
    uint32_t elem = 0;
    Scan& sc = g_scan;
    sc = Scan{};
    bool ok = E::safeRead<uintptr_t>(base + kBuildingPoolPtrRva, pool) && pool >= 0x10000ULL &&
              E::safeRead<uintptr_t>(pool + 0x00, sc.storage) && sc.storage >= 0x10000ULL &&
              E::safeRead<uint32_t>(pool + 0x08, elem) && elem == kBuildingElemSize &&
              E::safeRead<uint32_t>(pool + 0x0C, sc.capacity) && sc.capacity > 0 && sc.capacity <= 0x40000u &&
              E::safeRead<uint32_t>(pool + 0x10, sc.live) &&
              E::safeRead<uintptr_t>(pool + 0x28, sc.flags) && sc.flags >= 0x10000ULL &&
              E::safeRead<uint32_t>(pool + 0x30, sc.mask) && sc.mask != 0;
    if (!ok) {
        if (!g_poolErrLogged) {
            g_poolErrLogged = true;
            SL::event("BUILDINGS", "Building pool not readable yet (pool=0x%llX elem=0x%X cap=%u)",
                      static_cast<unsigned long long>(pool), elem, sc.capacity);
        }
        return false;
    }
    sc.active = true;
    sc.survey = survey;
    sc.seq = ++g_scanSeq;
    sc.started = nowMs();
    const size_t want = std::min<uint32_t>(sc.live + 64, 200000u);
    sc.insts.reserve(want);
    sc.cellNext.reserve(want);
    sc.parent.reserve(want);
    sc.cellHead.reserve(want);
    sc.archs.reserve(4096);
    sc.archIdx.reserve(8192);
    return true;
}

uint64_t cellKey(int cx, int cy) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(cx)) << 32) | static_cast<uint32_t>(cy);
}

int ufFind(std::vector<int>& p, int a) {
    while (p[static_cast<size_t>(a)] != a) {
        p[static_cast<size_t>(a)] = p[static_cast<size_t>(p[static_cast<size_t>(a)])];
        a = p[static_cast<size_t>(a)];
    }
    return a;
}

// Adds the newest instance to the grid and joins it with everything already standing on the same spot.
void linkNewInstance() {
    Scan& sc = g_scan;
    const int i = static_cast<int>(sc.insts.size()) - 1;
    const Inst& a = sc.insts[static_cast<size_t>(i)];
    sc.parent.push_back(i);
    sc.cellNext.push_back(-1);
    const int cx = static_cast<int>(std::floor(a.x)), cy = static_cast<int>(std::floor(a.y));
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            auto c = sc.cellHead.find(cellKey(cx + dx, cy + dy));
            if (c == sc.cellHead.end()) continue;
            for (int j = c->second; j >= 0; j = sc.cellNext[static_cast<size_t>(j)]) {
                const Inst& b = sc.insts[static_cast<size_t>(j)];
                if (std::fabs(a.x - b.x) <= 0.75f && std::fabs(a.y - b.y) <= 0.75f && std::fabs(a.z - b.z) <= 1.0f &&
                    std::fabs(headingDelta(a.heading, b.heading)) <= 3.0f) {
                    const int ra = ufFind(sc.parent, i), rb = ufFind(sc.parent, j);
                    if (ra != rb) sc.parent[static_cast<size_t>(rb)] = ra;
                }
            }
        }
    }
    auto ins = sc.cellHead.emplace(cellKey(cx, cy), i);
    if (!ins.second) {
        sc.cellNext[static_cast<size_t>(i)] = ins.first->second;
        ins.first->second = i;
    }
}

// Reads one slice of the pool. True when the whole pool has been read.
bool stepScan() {
    Scan& sc = g_scan;
    constexpr uint32_t kSlice = 2048;
    static uint32_t s_flags[kSlice];
    const uint32_t end = std::min(sc.capacity, sc.cursor + kSlice);
    const uint32_t n = end - sc.cursor;
    if (n == 0) return true;
    if (!E::safeReadBytes(sc.flags + static_cast<uint64_t>(sc.cursor) * 4ULL, s_flags, n * 4u)) return true;
    alignas(16) uint8_t ent[kEntCopy];
    for (uint32_t i = 0; i < n; ++i) {
        if ((s_flags[i] & sc.mask) != sc.mask) continue;
        const uintptr_t ep = sc.storage + static_cast<uint64_t>(sc.cursor + i) * kBuildingElemSize;
        if (!E::safeReadBytes(ep, ent, sizeof(ent))) continue;
        uintptr_t arch = 0;
        std::memcpy(&arch, ent + kEntArch, 8);
        if (arch < 0x10000ULL || (arch & 7u) != 0) continue;
        ++sc.typeHist[ent[kEntType] & 15u];

        float r[4], fw[4], ps[3];
        uint32_t sector = 0;
        std::memcpy(r, ent + kEntRight, 16);
        std::memcpy(fw, ent + kEntFwd, 16);
        std::memcpy(ps, ent + kEntPos, 12);
        std::memcpy(&sector, ent + kEntPos + 12, 4);
        const float x = ps[0] + static_cast<float>(static_cast<int16_t>(sector & 0xFFFFu)) * 32.0f;
        const float y = ps[1] + static_cast<float>(static_cast<int16_t>(sector >> 16)) * 32.0f;
        const float z = ps[2];
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
            std::fabs(x) > 30000.0f || std::fabs(y) > 30000.0f || z < -600.0f || z > 3000.0f) { ++sc.badPos; continue; }
        const float rl = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
        const float fl = fw[0] * fw[0] + fw[1] * fw[1] + fw[2] * fw[2];
        if (!(rl > 0.81f && rl < 1.21f) || !(fl > 0.81f && fl < 1.21f)) { ++sc.badRot; continue; }

        const int ai = archIndex(arch);
        if (ai < 0) continue;
        if (sc.archs[static_cast<size_t>(ai)].prop) { ++sc.propsSkipped; continue; }   // street props: own folder
        if (sc.insts.size() >= 200000) continue;
        Inst in;
        in.arch = ai;
        in.x = x; in.y = y; in.z = z;
        float h = std::atan2(r[1], fw[1]) * kRad2Deg;
        if (h < 0.0f) h += 360.0f;
        in.heading = h;
        std::memcpy(&in.lod, ent + kEntLod, 2);
        sc.insts.push_back(in);
        linkNewInstance();

        // A few raw samples per session, to pin down the engine's own LOD-level bits in a later playtest
        if (g_sampleDumps < 4 && !sc.archs[ai].prop && buildingLike(sc.archs[ai].mn, sc.archs[ai].mx)) {
            ++g_sampleDumps;
            char hex[3 * 32 + 1];
            for (int k = 0; k < 32; ++k) std::snprintf(hex + k * 3, 4, "%02X ", ent[0x80 + k]);
            SL::event("BUILDINGS", "sample ent type=%u lod=%u key=%016llX at (%.1f, %.1f, %.1f) +0x80: %s",
                      ent[kEntType], in.lod, static_cast<unsigned long long>(sc.archs[ai].key64), x, y, z, hex);
        }
    }
    sc.cursor = end;
    return sc.cursor >= sc.capacity;
}

int findOrCreate(const ArchInfo& a, const Inst& in, bool& created) {
    created = false;
    auto it = g_byKey.find(a.key64);
    if (it != g_byKey.end()) return it->second;
    Entry e;
    e.key64 = a.key64;
    e.hash32 = a.hash32;
    std::memcpy(e.mn, a.mn, sizeof(e.mn));
    std::memcpy(e.mx, a.mx, sizeof(e.mx));
    e.lodDist = in.lod;
    e.x = in.x; e.y = in.y; e.z = in.z; e.heading = in.heading;
    const int idx = addEntry(std::move(e));
    created = idx >= 0;
    return idx;
}

// Groups everything standing on the same spot, picks the building, its parts and its far LOD copies.
void finishScan() {
    Scan& sc = g_scan;
    sc.active = false;
    const size_t n = sc.insts.size();
    std::unordered_map<uint64_t, int>().swap(sc.cellHead);
    std::vector<int>().swap(sc.cellNext);
    // Same-spot groups, laid out one after another (counting sort by group root: linear, no hitch)
    std::vector<int> root(n);
    for (size_t i = 0; i < n; ++i) root[i] = ufFind(sc.parent, static_cast<int>(i));
    std::vector<int> start(n + 1, 0);
    for (size_t i = 0; i < n; ++i) ++start[static_cast<size_t>(root[i]) + 1];
    for (size_t i = 0; i < n; ++i) start[i + 1] += start[i];
    std::vector<int> order(n);
    for (size_t i = 0; i < n; ++i) order[static_cast<size_t>(start[static_cast<size_t>(root[i])]++)] = static_cast<int>(i);
    std::vector<int>().swap(start);

    int groups = 0, mains = 0, lodsSeen = 0, created = 0, partsAdded = 0;
    const bool passive = !sc.survey;
    std::vector<int> mem;
    std::vector<char> isLod;
    for (size_t s0 = 0; s0 < n;) {
        size_t s1 = s0 + 1;
        while (s1 < n && root[order[s1]] == root[order[s0]]) ++s1;
        mem.assign(order.begin() + static_cast<long>(s0), order.begin() + static_cast<long>(s1));
        s0 = s1;
        ++groups;
        const size_t k = std::min<size_t>(mem.size(), 48);
        isLod.assign(mem.size(), 0);
        for (size_t a = 0; a < k; ++a) {
            const Inst& ia = sc.insts[static_cast<size_t>(mem[a])];
            const ArchInfo& A = sc.archs[static_cast<size_t>(ia.arch)];
            if (ia.lod == 0 || !buildingLike(A.mn, A.mx)) continue;
            for (size_t b = 0; b < k; ++b) {
                if (a == b) continue;
                const Inst& ib = sc.insts[static_cast<size_t>(mem[b])];
                if (ia.arch == ib.arch) continue;
                // A LOD is drawn far further out (detail pieces vs. shell differ ~2-3x; HD vs. LOD ~5-10x)
                if (ib.lod >= 700 && static_cast<float>(ib.lod) >= static_cast<float>(ia.lod) * 4.0f &&
                    similarDims(A, sc.archs[static_cast<size_t>(ib.arch)]))
                    isLod[b] = 1;
            }
        }
        // The building: the biggest detailed, building-shaped, non-prop model that isn't a known LOD
        int mainPos = -1;
        float mainVol = 0.0f;
        for (size_t a = 0; a < mem.size(); ++a) {
            if (isLod[a]) continue;
            const Inst& ia = sc.insts[static_cast<size_t>(mem[a])];
            const ArchInfo& A = sc.archs[static_cast<size_t>(ia.arch)];
            if (A.prop || !buildingLike(A.mn, A.mx)) continue;
            auto known = g_byKey.find(A.key64);
            if (known != g_byKey.end() && isLodEntry(g_entries[static_cast<size_t>(known->second)])) continue;
            const float v = volumeOf(A.mn, A.mx);
            if (v > mainVol) { mainVol = v; mainPos = static_cast<int>(a); }
        }
        // Far LOD copies: remembered (shown only under "Far LOD Copies") so they never pass as buildings later
        for (size_t a = 0; a < mem.size(); ++a) {
            if (!isLod[a]) continue;
            const Inst& ia = sc.insts[static_cast<size_t>(mem[a])];
            const ArchInfo& A = sc.archs[static_cast<size_t>(ia.arch)];
            if (A.prop || !buildingLike(A.mn, A.mx)) continue;
            bool made = false;
            const int ei = findOrCreate(A, ia, made);
            if (ei < 0) continue;
            Entry& e = g_entries[static_cast<size_t>(ei)];
            const bool wasLod = isLodEntry(e);
            ++e.lodVotes;
            if (isLodEntry(e) != wasLod || made) { g_dirty = true; g_labelsDirty = true; }
            if (made) ++created;
            ++lodsSeen;
        }
        if (mainPos < 0) continue;
        ++mains;
        const Inst& mi = sc.insts[static_cast<size_t>(mem[static_cast<size_t>(mainPos)])];
        const ArchInfo& MA = sc.archs[static_cast<size_t>(mi.arch)];
        bool made = false;
        const int ei = findOrCreate(MA, mi, made);
        if (ei < 0) continue;
        if (made) { ++created; g_dirty = true; g_labelsDirty = true; }
        // Parts: every other detailed piece on the same spot (shell details, glass, decals, railings...)
        std::vector<std::pair<float, Part>> parts;
        const float hr = mi.heading * kDeg2Rad;
        const float c = std::cos(hr), s = std::sin(hr);
        for (size_t a = 0; a < mem.size(); ++a) {
            if (static_cast<int>(a) == mainPos || isLod[a]) continue;
            const Inst& pi = sc.insts[static_cast<size_t>(mem[a])];
            if (pi.arch == mi.arch) continue;
            const ArchInfo& PA = sc.archs[static_cast<size_t>(pi.arch)];
            const float v = volumeOf(PA.mn, PA.mx);
            if (v > mainVol * 1.05f) continue;
            bool dup = false;
            for (const auto& q : parts) if (q.second.key64 == PA.key64) { dup = true; break; }
            if (dup) continue;
            const float dx = pi.x - mi.x, dy = pi.y - mi.y;
            Part p;
            p.key64 = PA.key64;
            p.hash32 = PA.hash32;
            p.dx = dx * c + dy * s;
            p.dy = -dx * s + dy * c;
            p.dz = pi.z - mi.z;
            p.dHeading = headingDelta(pi.heading, mi.heading);
            parts.emplace_back(v, p);
        }
        std::sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (parts.size() > static_cast<size_t>(kMaxParts)) parts.resize(kMaxParts);
        Entry& e = g_entries[static_cast<size_t>(ei)];
        ++e.seen;
        if (passive) e.hereSeq = sc.seq;
        if (mi.lod > 0 && (e.lodDist <= 0 || mi.lod < e.lodDist)) e.lodDist = mi.lod;
        if (parts.size() > e.parts.size()) {
            e.parts.clear();
            for (const auto& q : parts) e.parts.push_back(q.second);
            registerParts(e);
            g_dirty = true;
            ++partsAdded;
        }
    }
    if (passive) g_lastPassiveSeq = sc.seq;
    if (created > 0 || passive) g_labelsDirty = true;
    g_lastScanEnd = nowMs();

    if (g_loggedScans < 3 || created > 0) {
        ++g_loggedScans;
        char hist[128]{};
        int pos = 0;
        for (int t = 0; t < 16 && pos < 110; ++t)
            if (sc.typeHist[t]) pos += std::snprintf(hist + pos, sizeof(hist) - static_cast<size_t>(pos), "%d:%u ", t, sc.typeHist[t]);
        SL::event("BUILDINGS", "scan #%u%s: pool %u/%u, %zu placed, %zu models, %d spots, %d buildings, %d LOD copies, "
                  "%d new, %d got parts, total %zu | props skipped %u, bad pos %u rot %u model %u | types %s| %llums",
                  sc.seq, sc.survey ? " (survey)" : "", sc.live, sc.capacity, n, sc.archs.size(), groups, mains, lodsSeen,
                  created, partsAdded, g_entries.size(), sc.propsSkipped, sc.badPos, sc.badRot, sc.badArch, hist,
                  static_cast<unsigned long long>(g_lastScanEnd - sc.started));
    }
    // Free the big buffers
    std::vector<Inst>().swap(sc.insts);
    std::vector<ArchInfo>().swap(sc.archs);
    std::unordered_map<uintptr_t, int>().swap(sc.archIdx);
    std::vector<int>().swap(sc.parent);
}

// ---- UI lists ----------------------------------------------------------------------------------------------------
void rebuildLabels(ShadesState& s, Vec3 pPos) {
    const int cat = std::clamp(s.sceneBuildingCatIdx, 0, static_cast<int>(categoryLabels().size()) - 1);
    int keepEntry = -1;
    if (s.sceneBuildingIdx >= 0 && s.sceneBuildingIdx < static_cast<int>(g_uiToEntry.size()))
        keepEntry = g_uiToEntry[static_cast<size_t>(s.sceneBuildingIdx)];

    std::vector<int> idx;
    idx.reserve(g_entries.size());
    std::vector<float> dist(g_entries.size(), 0.0f);
    for (size_t i = 0; i < g_entries.size(); ++i) {
        const Entry& e = g_entries[i];
        const float dx = e.x - pPos.x, dy = e.y - pPos.y;
        dist[i] = std::sqrt(dx * dx + dy * dy);
        const bool lod = isLodEntry(e);
        bool keep = false;
        switch (cat) {
            case 0:  keep = !lod; break;
            case 1:  keep = !lod && dist[i] <= 600.0f; break;
            case 7:  keep = lod; break;
            default: keep = !lod && e.cat == static_cast<uint8_t>(cat - 2); break;
        }
        if (keep) idx.push_back(static_cast<int>(i));
    }
    if (cat == 1) {
        std::sort(idx.begin(), idx.end(), [&](int a, int b) { return dist[static_cast<size_t>(a)] < dist[static_cast<size_t>(b)]; });
    } else {
        std::sort(idx.begin(), idx.end(), [&](int a, int b) {
            const Entry& ea = g_entries[static_cast<size_t>(a)];
            const Entry& eb = g_entries[static_cast<size_t>(b)];
            const int c = ea.area.compare(eb.area);
            if (c != 0) return c < 0;
            const float ha = ea.mx[2] - ea.mn[2], hb = eb.mx[2] - eb.mn[2];
            if (ha != hb) return ha > hb;
            return ea.key64 < eb.key64;
        });
    }
    std::vector<std::string> labels, subs;
    std::vector<uint8_t> here;
    labels.reserve(idx.size());
    subs.reserve(idx.size());
    here.reserve(idx.size());
    char buf[200];
    int newSel = -1;
    for (size_t p = 0; p < idx.size(); ++p) {
        const int i = idx[p];
        if (i == keepEntry) newSel = static_cast<int>(p);
        const Entry& e = g_entries[static_cast<size_t>(i)];
        const float h = e.mx[2] - e.mn[2];
        const bool isHere = (e.hereSeq != 0 && e.hereSeq == g_lastPassiveSeq);
        std::snprintf(buf, sizeof(buf), "%s %.0fm - %s #%04X", isLodEntry(e) ? "Far LOD" : categoryNoun(e.cat), h,
                      e.area.c_str(), e.hash32 & 0xFFFFu);
        labels.emplace_back(buf);
        const float d = dist[static_cast<size_t>(i)];
        char where[32];
        if (isHere) std::snprintf(where, sizeof(where), "here now");
        else if (d < 1000.0f) std::snprintf(where, sizeof(where), "%.0f m away", d);
        else std::snprintf(where, sizeof(where), "%.1f km away", d / 1000.0f);
        if (e.parts.empty())
            std::snprintf(buf, sizeof(buf), "%.0f x %.0f m, %.0f m tall | %s", e.mx[0] - e.mn[0], e.mx[1] - e.mn[1], h, where);
        else
            std::snprintf(buf, sizeof(buf), "%.0f x %.0f m, %.0f m tall | +%zu parts | %s", e.mx[0] - e.mn[0], e.mx[1] - e.mn[1], h,
                          e.parts.size(), where);
        subs.emplace_back(buf);
        here.push_back(isHere ? 1 : 0);
    }
    g_uiToEntry = std::move(idx);
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_labels.swap(labels);
        g_subLabels.swap(subs);
        g_hereNow.swap(here);
        if (newSel >= 0 && newSel != g_state.sceneBuildingIdx && g_state.sceneBuildingIdx == s.sceneBuildingIdx) {
            g_state.sceneBuildingIdx = newSel;
            s.sceneBuildingIdx = newSel;
        }
    }
    g_labelsDirty = false;
    g_lastCat = cat;
    g_lastLabelBuild = nowMs();
    g_labelPos = pPos;
}

void updateStatus() {
    char buf[200];
    int buildingsN = 0, lods = 0;
    for (const auto& e : g_entries) { if (isLodEntry(e)) ++lods; else ++buildingsN; }
    if (g_survey.active) {
        const size_t total = g_survey.stops.size();
        const size_t done = std::min(g_survey.idx, total);
        const double perStop = done > 0 ? static_cast<double>(nowMs() - g_survey.started) / static_cast<double>(done) : 3000.0;
        const double leftMin = perStop * static_cast<double>(total - done) / 60000.0;
        std::string area;
        if (g_survey.idx < total) describeArea(g_survey.stops[g_survey.idx].x, g_survey.stops[g_survey.idx].y, area);
        std::snprintf(buf, sizeof(buf), "Surveying %zu/%zu (%s) | %d buildings (+%d) | ~%.0f min left", done + 1, total,
                      area.c_str(), buildingsN, buildingsN - g_survey.foundAtStart, std::max(0.0, leftMin));
    } else if (g_scan.active) {
        std::snprintf(buf, sizeof(buf), "%d buildings found | scanning around you...", buildingsN);
    } else {
        std::snprintf(buf, sizeof(buf), "%d buildings found (%d far LOD copies) | they add up as you explore, or Survey", buildingsN, lods);
    }
    setStatus(buf);
}

// ---- Survey --------------------------------------------------------------------------------------------------------
void endSurvey(const char* why, bool toast) {
    if (!g_survey.active) return;
    g_survey.active = false;
    if (g_scan.active && g_scan.survey) g_scan.active = false;
    N::STREAMING::CLEAR_FOCUS();   // the Studio camera takes focus back on its next tick when it is on
    if (g_survey.frozePlayer && g_survey.player.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_survey.player)) {
        N::WORLD::REQUEST_COLLISION_AT_COORD(N::ENTITY::GET_ENTITY_COORDS(g_survey.player, true));
        g_survey.unfreezeAt = nowMs() + 1500;   // give the ground under you a moment to stream back in
    } else {
        g_survey.frozePlayer = false;
    }
    int buildingsN = 0;
    for (const auto& e : g_entries) if (!isLodEntry(e)) ++buildingsN;
    SL::event("BUILDINGS", "survey ended (%s) at stop %zu/%zu, %d buildings (+%d)", why, g_survey.idx, g_survey.stops.size(),
              buildingsN, buildingsN - g_survey.foundAtStart);
    if (g_dirty) saveCatalog("survey end");
    g_labelsDirty = true;
    g_scanRequested = true;
    updateStatus();
    if (toast) {
        char buf[160];
        std::snprintf(buf, sizeof(buf), "Building survey %s: %d buildings in the list (+%d new)", why, buildingsN,
                      buildingsN - g_survey.foundAtStart);
        pushToast(buf);
    }
}

void stepSurvey(Ped player, bool studioOpen) {
    if (!studioOpen) { endSurvey("stopped: Scene Studio closed", true); return; }
    if (g_survey.idx >= g_survey.stops.size()) { endSurvey("finished", true); return; }
    const Vec3 stop = g_survey.stops[g_survey.idx];
    N::STREAMING::SET_FOCUS_POS_AND_VEL(stop, Vec3{ 0.0f, 0.0f, 0.0f });
    (void)player;
    if (!g_survey.scanning) {
        if (nowMs() - g_survey.stopStarted < 2400) return;   // let the map around the stop stream in
        if (g_scan.active) return;
        if (!beginScan(true)) { ++g_survey.idx; g_survey.stopStarted = nowMs(); return; }
        g_survey.scanning = true;
        return;
    }
    if (g_scan.active) return;   // scan steps run in tick()
    g_survey.scanning = false;
    ++g_survey.idx;
    g_survey.stopStarted = nowMs();
    if (g_dirty && nowMs() - g_lastSave > 60000) saveCatalog("survey progress");
}

} // namespace

const std::vector<std::string>& categoryLabels() {
    static const std::vector<std::string> k = {
        "All Buildings", "Near Me (600 m)", "Houses & Small (<12 m)", "Mid-Rise (12-40 m)",
        "High-Rise (40-100 m)", "Skyscrapers (100 m+)", "Wide (Warehouses, Halls)", "Far LOD Copies"
    };
    return k;
}

void tick(ShadesState& s, Ped player, Vec3 pPos, bool studioOpen) {
    if (g_ready < 0) return;
    if (!SD::isObjectsReady()) return;   // need the 26,531-prop list to tell props from buildings
    if (!preflight()) return;
    if (!g_loaded) loadCatalog();

    const ULONGLONG now = nowMs();
    if (g_survey.active) stepSurvey(player, studioOpen);
    if (!g_survey.active && g_survey.frozePlayer && now >= g_survey.unfreezeAt) {
        g_survey.frozePlayer = false;
        if (g_survey.player.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_survey.player))
            N::ENTITY::FREEZE_ENTITY_POSITION(g_survey.player, false);
    }

    if (g_scan.active) {
        if (stepScan()) finishScan();
    } else if (!g_survey.active) {
        const float dx = pPos.x - g_lastScanPos.x, dy = pPos.y - g_lastScanPos.y;
        const float movedSq = dx * dx + dy * dy;
        const ULONGLONG since = now - g_lastScanEnd;
        // Studio open: every 45 s, or after moving 150 m. Closed: only after moving 400 m (and at most once a minute).
        const bool due = studioOpen ? (since > 45000 || (movedSq > 150.0f * 150.0f && since > 15000))
                                    : (movedSq > 400.0f * 400.0f && since > 60000);
        if ((g_scanRequested && studioOpen) || due) {
            g_scanRequested = false;
            g_lastScanPos = pPos;
            if (!beginScan(false)) g_lastScanEnd = now;   // try again later
        }
    }

    // Labels: on category change at once; otherwise at most every 2 s (Near Me also follows you)
    const int cat = std::clamp(s.sceneBuildingCatIdx, 0, static_cast<int>(categoryLabels().size()) - 1);
    const float mdx = pPos.x - g_labelPos.x, mdy = pPos.y - g_labelPos.y;
    const bool followMove = (cat == 1) && (mdx * mdx + mdy * mdy) > 60.0f * 60.0f;
    static bool s_wasOpen = false;
    if (studioOpen && !s_wasOpen) g_labelsDirty = true;
    s_wasOpen = studioOpen;
    if (studioOpen && (cat != g_lastCat || ((g_labelsDirty || followMove) && now - g_lastLabelBuild > 2000)))
        rebuildLabels(s, pPos);

    static ULONGLONG s_lastStatus = 0;
    if (studioOpen && now - s_lastStatus > 500) { s_lastStatus = now; updateStatus(); }

    if (g_dirty && !g_survey.active && now - g_lastSave > 45000) saveCatalog("new buildings");
}

bool getSelected(int uiIdx, PlaceInfo& out) {
    if (uiIdx < 0 || uiIdx >= static_cast<int>(g_uiToEntry.size())) return false;
    const int ei = g_uiToEntry[static_cast<size_t>(uiIdx)];
    if (ei < 0 || ei >= static_cast<int>(g_entries.size())) return false;
    const Entry& e = g_entries[static_cast<size_t>(ei)];
    out = PlaceInfo{};
    out.key64 = e.key64;
    out.hash32 = e.hash32;
    char buf[160];
    std::snprintf(buf, sizeof(buf), "%s %.0fm (%s)", isLodEntry(e) ? "Far LOD" : categoryNoun(e.cat), e.mx[2] - e.mn[2], e.area.c_str());
    out.label = buf;
    out.minZ = e.mn[2];
    out.maxZ = e.mx[2];
    const float ex = e.mx[0] - e.mn[0], ey = e.mx[1] - e.mn[1];
    out.radius = 0.5f * std::sqrt(ex * ex + ey * ey);
    // Spawned copies have no LOD model behind them: keep them drawn much further than the original
    out.lodDist = std::clamp(std::max(e.lodDist * 3, 400 + static_cast<int>(out.radius * 4.0f)), 300, 2000);
    out.origPos = Vec3{ e.x, e.y, e.z };
    out.origHeading = e.heading;
    out.hereNow = (e.hereSeq != 0 && e.hereSeq == g_lastPassiveSeq);
    out.parts = e.parts;
    return true;
}

bool findByHash(uint32_t hash32, uint64_t& key64, int* lodDist) {
    auto it = g_byHash.find(hash32);
    if (it != g_byHash.end()) {
        const Entry& e = g_entries[static_cast<size_t>(it->second)];
        key64 = e.key64;
        if (lodDist) {
            const float ex = e.mx[0] - e.mn[0], ey = e.mx[1] - e.mn[1];
            const float r = 0.5f * std::sqrt(ex * ex + ey * ey);
            *lodDist = std::clamp(std::max(e.lodDist * 3, 400 + static_cast<int>(r * 4.0f)), 300, 2000);
        }
        return true;
    }
    auto pt = g_partByHash.find(hash32);
    if (pt != g_partByHash.end()) {
        key64 = pt->second;
        if (lodDist) *lodDist = 600;
        return true;
    }
    return false;
}

bool isModelLoaded(uint64_t key64) {
    if (g_ready <= 0) return false;
    uint32_t packed = 0;
    if (!lookupPacked(key64, packed)) return false;
    const uintptr_t arch = archetypeFromPacked(packed);
    if (!arch) return false;
    uint64_t k = 0;
    return E::safeRead<uint64_t>(arch + kArKey, k) && k == key64;
}

bool startSurvey(bool wholeMap, Vec3 center, bool freezePlayer) {
    if (g_ready <= 0 || !g_loaded) return false;
    if (g_survey.active) return true;
    Survey sv;
    sv.active = true;
    sv.wholeMap = wholeMap;
    constexpr float kStep = 420.0f;
    float minX, maxX, minY, maxY;
    if (wholeMap) {
        shades::data::mapBounds(minX, maxX, minY, maxY);
    } else {
        minX = center.x - 2000.0f; maxX = center.x + 2000.0f;
        minY = center.y - 2000.0f; maxY = center.y + 2000.0f;
    }
    if (!(maxX > minX) || !(maxY > minY)) return false;
    int row = 0;
    for (float y = minY + kStep * 0.5f; y < maxY; y += kStep, ++row) {
        std::vector<Vec3> line;
        for (float x = minX + kStep * 0.5f; x < maxX; x += kStep) {
            if (!wholeMap) {
                const float dx = x - center.x, dy = y - center.y;
                if (dx * dx + dy * dy > 2000.0f * 2000.0f) continue;
            }
            if (!shades::data::isLandPosition(x, y)) continue;
            line.push_back(Vec3{ x, y, 40.0f });
        }
        if (row & 1) std::reverse(line.begin(), line.end());   // snake through the grid: short hops
        sv.stops.insert(sv.stops.end(), line.begin(), line.end());
    }
    if (sv.stops.empty()) {
        pushToast("Nothing to survey here (no land within 2 km)");
        return false;
    }
    int buildingsN = 0;
    for (const auto& e : g_entries) if (!isLodEntry(e)) ++buildingsN;
    sv.foundAtStart = buildingsN;
    sv.started = nowMs();
    sv.stopStarted = nowMs();
    sv.player = N::PLAYER::PLAYER_PED_ID();
    if (g_survey.frozePlayer && !freezePlayer && g_survey.player.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_survey.player))
        N::ENTITY::FREEZE_ENTITY_POSITION(g_survey.player, false);   // still held from the last survey
    if (freezePlayer && sv.player.valid()) {
        N::ENTITY::FREEZE_ENTITY_POSITION(sv.player, true);   // the world under you unloads while the focus is away
        sv.frozePlayer = true;
    }
    if (g_scan.active) g_scan.active = false;   // a half-read passive scan is just dropped
    g_survey = std::move(sv);
    SL::event("BUILDINGS", "survey started: %s, %zu stops", wholeMap ? "whole map" : "2 km around you", g_survey.stops.size());
    updateStatus();
    return true;
}

void stopSurvey(const char* why) { endSurvey(why ? why : "stopped", true); }
bool surveyActive() { return g_survey.active; }
bool surveyOwnsFocus() { return g_survey.active; }
bool surveyFocus(Vec3& out) {
    if (!g_survey.active || g_survey.idx >= g_survey.stops.size()) return false;
    out = g_survey.stops[g_survey.idx];
    return true;
}
void requestScan() { g_scanRequested = true; }

int buildingCount() {
    int n = 0;
    for (const auto& e : g_entries) if (!isLodEntry(e)) ++n;
    return n;
}

void shutdown() {
    if (g_survey.active) endSurvey("game/menu unloading", false);
    if (g_survey.frozePlayer) {
        g_survey.frozePlayer = false;
        if (g_survey.player.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_survey.player))
            N::ENTITY::FREEZE_ENTITY_POSITION(g_survey.player, false);
    }
    if (g_dirty) saveCatalog("unload");
}

} // namespace shades::features::buildings
