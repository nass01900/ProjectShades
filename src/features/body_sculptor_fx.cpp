#include "features/body_sculptor_fx.h"
#include "data/catalog_loader.h"
#include "engine/rage_engine.h"
#include "engine/script_ctx.h"
#include "engine/scene_log.h"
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
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
using shvi::Vec3;

namespace shades::features::body_sculptor {

std::vector<std::string> g_partLabels = { "(no body parts found yet)" };

const std::vector<const char*>& regionLabels() {
    static const std::vector<const char*> k = { "Untagged", "Head & Face", "Neck", "Shoulders", "Chest", "Arms",
                                                "Belly & Waist", "Hips", "Butt", "Legs", "Whole Body" };
    return k;
}
const std::vector<const char*>& kindLabels() {
    static const std::vector<const char*> k = { "Untagged", "Size", "Fat", "Muscle", "Width", "Length", "Other" };
    return k;
}

namespace {

constexpr int   kKindFat    = 2;
constexpr int   kKindMuscle = 3;
constexpr float kPulseRange = 1.5f;
constexpr DWORD kPulseMs    = 3000;

struct Tag     { int region = 0; int kind = 0; };
struct Part    { uint32_t hash = 0; float base = 0.0f; bool applied = false; };
struct Profile { bool used = false; float mOff = 0.0f; float fOff = 0.0f; std::map<uint32_t, float> edits; };

std::vector<Part>          g_parts;
std::map<uint32_t, Tag>    g_tags;
std::map<uint32_t, float>  g_edits;
Profile                    g_prof[10];

void*    g_ped = nullptr;
uint64_t g_model = 0;
bool     g_loaded = false, g_saveDirty = false, g_reapply = false;
bool     g_iniHasOff = false;
float    g_iniM = 0.0f, g_iniF = 0.0f;
DWORD    g_nextScan = 0, g_nextKeep = 0, g_nextLive = 0, g_nextPulse = 0, g_saveAt = 0, g_pulseEnd = 0;
int      g_pulsePart = -1;
float    g_pulseDelta = 0.0f;
uint32_t g_selHash = 0;
float    g_lastValue = 0.0f;
int      g_lastRegion = 0, g_lastKind = 0;
float    g_lastMOff = 0.0f, g_lastFOff = 0.0f;
uint32_t g_labelSig = 0;

// ---- Auto-Identify: push each part to an extreme and measure which skeleton bones move ----------------------
// GET_WORLD_POSITION_OF_ENTITY_BONE (handler 0x3C0CCF0 -> 0x5DAAD60) bounds-checks the bone index and returns
// (0,0,0) for a bad one, so probing 0..255 is safe.
struct AutoRes { int moved = -1; float maxCm = 0.0f; int region = 0; };
std::map<uint32_t, AutoRes> g_auto;
struct BonePos { int idx; float x, y, z; };
bool     g_autoRun = false;
int      g_autoPart = 0, g_autoStep = 0, g_autoMovedKeys = 0;
DWORD    g_autoNext = 0;
float    g_autoRootX = 0.0f, g_autoRootY = 0.0f;
std::vector<int>     g_autoBones;
std::vector<BonePos> g_autoA, g_autoB;
constexpr float kAutoAmp = 3.0f;

std::string iniPath() {
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&iniPath), &hm)) {
        char path[MAX_PATH]{};
        if (GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
            std::string d(path);
            const size_t slash = d.find_last_of("\\/");
            if (slash != std::string::npos) { d.resize(slash + 1); return d + "ShadesBodyParts.ini"; }
        }
    }
    return "scripts\\ShadesBodyParts.ini";
}

bool pulseActive() { return g_pulsePart >= 0 && (g_autoRun || (int)(GetTickCount() - g_pulseEnd) < 0); }

float rangeOf(const ShadesState& s) { return s.sculptExtreme ? 5.0f : 1.5f; }

void effOffsets(const ShadesState& s, float& m, float& f) {
    m = s.sculptMuscleOffset;
    f = s.sculptFatOffset;
    if (s.sculptLinkBodyStats) {
        m += (std::clamp(s.bodyMuscleSave, 0, 100) - 50) / 50.0f;
        f += (std::clamp(s.bodyWeightSave, 0, 100) - 50) / 50.0f;
    }
}

void markDirty() { g_saveDirty = true; g_saveAt = GetTickCount() + 1500; }

// Script-owned fields go back to the shared state so the menu shows them.
void pushState(const ShadesState& s) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_state.sculptPartIdx      = s.sculptPartIdx;
    g_state.sculptPartValue    = s.sculptPartValue;
    g_state.sculptRegionIdx    = s.sculptRegionIdx;
    g_state.sculptKindIdx      = s.sculptKindIdx;
    g_state.sculptMuscleOffset = s.sculptMuscleOffset;
    g_state.sculptFatOffset    = s.sculptFatOffset;
}

// ---- Saved file: one record per line ---------------------------------------------------------------------------
//   tag <hex> <region> <kind>      edit <hex> <value>      off <muscle> <fat>
//   prof <slot> off <m> <f>        prof <slot> edit <hex> <value>
void loadIni() {
    std::ifstream ifs(iniPath());
    if (!ifs.is_open()) return;
    std::string line;
    const int nReg = (int)regionLabels().size(), nKind = (int)kindLabels().size();
    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string kind;
        iss >> kind;
        if (kind == "tag") {
            std::string hx; int r = 0, k = 0;
            if (iss >> hx >> r >> k) {
                const uint32_t h = (uint32_t)std::strtoul(hx.c_str(), nullptr, 16);
                if (h && r >= 0 && r < nReg && k >= 0 && k < nKind && (r || k)) g_tags[h] = Tag{ r, k };
            }
        } else if (kind == "edit") {
            std::string hx; float v = 0.0f;
            if (iss >> hx >> v) { const uint32_t h = (uint32_t)std::strtoul(hx.c_str(), nullptr, 16); if (h) g_edits[h] = std::clamp(v, -5.0f, 5.0f); }
        } else if (kind == "auto") {
            std::string hx; AutoRes a;
            if (iss >> hx >> a.moved >> a.maxCm >> a.region) {
                const uint32_t h = (uint32_t)std::strtoul(hx.c_str(), nullptr, 16);
                if (h) g_auto[h] = a;
            }
        } else if (kind == "off") {
            if (iss >> g_iniM >> g_iniF) { g_iniHasOff = true; g_iniM = std::clamp(g_iniM, -2.0f, 2.0f); g_iniF = std::clamp(g_iniF, -2.0f, 2.0f); }
        } else if (kind == "prof") {
            int slot = -1; std::string what;
            if (!(iss >> slot >> what) || slot < 0 || slot > 9) continue;
            if (what == "off") { iss >> g_prof[slot].mOff >> g_prof[slot].fOff; g_prof[slot].used = true; }
            else if (what == "edit") {
                std::string hx; float v = 0.0f;
                if (iss >> hx >> v) { g_prof[slot].edits[(uint32_t)std::strtoul(hx.c_str(), nullptr, 16)] = std::clamp(v, -5.0f, 5.0f); g_prof[slot].used = true; }
            }
        }
    }
    SL::event("BODYSHAPE", "sculptor file loaded: %d tags, %d edits", (int)g_tags.size(), (int)g_edits.size());
}

void saveIni(const ShadesState& s) {
    std::ofstream ofs(iniPath());
    if (!ofs.is_open()) { SL::event("BODYSHAPE", "could not write the sculptor file"); return; }
    char b[96];
    for (const auto& t : g_tags) {
        std::snprintf(b, sizeof(b), "tag %08X %d %d", t.first, t.second.region, t.second.kind);
        ofs << b << std::endl;
    }
    for (const auto& e : g_edits) {
        std::snprintf(b, sizeof(b), "edit %08X %.4f", e.first, e.second);
        ofs << b << std::endl;
    }
    for (const auto& a : g_auto) {
        std::snprintf(b, sizeof(b), "auto %08X %d %.2f %d", a.first, a.second.moved, a.second.maxCm, a.second.region);
        ofs << b << std::endl;
    }
    std::snprintf(b, sizeof(b), "off %.4f %.4f", s.sculptMuscleOffset, s.sculptFatOffset);
    ofs << b << std::endl;
    for (int i = 0; i < 10; ++i) {
        if (!g_prof[i].used) continue;
        std::snprintf(b, sizeof(b), "prof %d off %.4f %.4f", i, g_prof[i].mOff, g_prof[i].fOff);
        ofs << b << std::endl;
        for (const auto& e : g_prof[i].edits) {
            std::snprintf(b, sizeof(b), "prof %d edit %08X %.4f", i, e.first, e.second);
            ofs << b << std::endl;
        }
    }
    g_saveDirty = false;
}

// ---- Parts -----------------------------------------------------------------------------------------------------
void scan(void* ped) {
    const uint64_t mh = R::getEntityModelHash64(ped);
    g_nextScan = GetTickCount() + 2000;
    if (mh != g_model) { g_parts.clear(); g_model = mh; g_selHash = 0; }
    g_ped = ped;
    static uint32_t hs[512];
    static float    vs[512];
    const int n = R::listPedBodyMorphs(ped, hs, vs, 512);
    if (n < 0) return;
    std::vector<Part> next;
    next.reserve((size_t)n);
    for (int i = 0; i < n; ++i) {
        Part p;
        p.hash = hs[i];
        p.base = vs[i];
        // A part we wrote keeps the game value seen before the edit; an untouched part takes the live value,
        // because the game changes some defaults with the outfit (seen: 0.45 -> 0.40, 1.00 -> 0.50).
        for (const auto& o : g_parts) if (o.hash == hs[i]) { if (o.applied) p.base = o.base; p.applied = o.applied; break; }
        next.push_back(p);
    }
    std::sort(next.begin(), next.end(), [](const Part& a, const Part& b) { return a.hash < b.hash; });
    g_parts.swap(next);
}

float partBase(size_t i, const ShadesState& s) {
    const auto& ms = catalog::bodyMorphs();
    for (size_t k = 0; k < ms.size() && k < s.v2MorphValues.size(); ++k)
        if (ms[k].exprHash == g_parts[i].hash && std::fabs(s.v2MorphValues[k]) > 0.001f)
            return s.v2MorphValues[k];   // an edited menu morph is written as an absolute value; 0 means game default
    return g_parts[i].base;
}

float partDelta(size_t i, const ShadesState& s) {
    if (pulseActive() && (int)i == g_pulsePart) return g_pulseDelta;
    const uint32_t h = g_parts[i].hash;
    float d = 0.0f;
    const auto e = g_edits.find(h);
    if (e != g_edits.end()) d = e->second;
    const auto t = g_tags.find(h);
    if (t != g_tags.end()) {
        float m, f;
        effOffsets(s, m, f);
        if (t->second.kind == kKindMuscle) d += m;
        else if (t->second.kind == kKindFat) d += f;
    }
    const float r = rangeOf(s);
    return std::clamp(d, -r, r);
}

const char* regionName(const Tag& t) { return regionLabels()[(size_t)std::clamp(t.region, 0, (int)regionLabels().size() - 1)]; }
const char* kindName(const Tag& t)   { return kindLabels()[(size_t)std::clamp(t.kind, 0, (int)kindLabels().size() - 1)]; }

void rebuildLabels() {
    uint32_t sig = 2166136261u ^ (uint32_t)g_parts.size() ^ ((uint32_t)g_auto.size() << 20);
    for (const auto& p : g_parts) {
        const auto t = g_tags.find(p.hash);
        sig = (sig * 16777619u) ^ p.hash;
        if (t != g_tags.end()) sig = (sig * 16777619u) ^ (uint32_t)(t->second.region * 31 + t->second.kind + 1);
    }
    if (sig == g_labelSig) return;
    g_labelSig = sig;
    std::vector<std::string> labels;
    labels.reserve(g_parts.size() + 1);
    for (size_t i = 0; i < g_parts.size(); ++i) {
        char b[96];
        const uint32_t h = g_parts[i].hash;
        const auto t = g_tags.find(h);
        const char* known = nullptr;
        for (const auto& m : catalog::bodyMorphs()) if (m.exprHash == h) { known = m.name.c_str(); break; }
        const auto a = g_auto.find(h);
        char what[64] = "";
        if (known) std::snprintf(what, sizeof(what), "%s", known);
        else if (a != g_auto.end() && a->second.moved == 0) std::snprintf(what, sizeof(what), "no bone movement");
        else if (a != g_auto.end() && a->second.moved > 0) std::snprintf(what, sizeof(what), "%d bones, %.1f cm", a->second.moved, a->second.maxCm);
        if (t != g_tags.end()) {
            const bool hasKind = t->second.kind != 0;
            std::snprintf(b, sizeof(b), "%02d [%s]%s%s %s  %08X", (int)i + 1, regionName(t->second), hasKind ? " " : "",
                          hasKind ? kindName(t->second) : "", what, h);
        } else {
            std::snprintf(b, sizeof(b), "%02d [?] %s  %08X", (int)i + 1, what[0] ? what : "unknown part", h);
        }
        labels.emplace_back(b);
    }
    if (labels.empty()) labels.emplace_back("(no body parts found yet)");
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_partLabels = std::move(labels);
}

void loadSelection(ShadesState& s, uint32_t h) {
    const auto e = g_edits.find(h);
    const auto t = g_tags.find(h);
    g_lastValue  = e != g_edits.end() ? e->second : 0.0f;
    g_lastRegion = t != g_tags.end() ? t->second.region : 0;
    g_lastKind   = t != g_tags.end() ? t->second.kind : 0;
    s.sculptPartValue = g_lastValue;
    s.sculptRegionIdx = g_lastRegion;
    s.sculptKindIdx   = g_lastKind;
    pushState(s);
}

void startPulse(int idx) {
    g_pulsePart = idx;
    g_pulseEnd  = GetTickCount() + kPulseMs;
    g_nextPulse = 0;
}

void dumpMap(const ShadesState& s) {
    SL::event("BODYSHAPE", "map dump: %d parts on model %016llX", (int)g_parts.size(), (unsigned long long)g_model);
    std::string chunk;
    int inChunk = 0;
    for (size_t i = 0; i < g_parts.size(); ++i) {
        const auto t = g_tags.find(g_parts[i].hash);
        const auto e = g_edits.find(g_parts[i].hash);
        char b[96];
        std::snprintf(b, sizeof(b), "#%02d %08X b=%.2f d=%.2f %s/%s | ", (int)i + 1, g_parts[i].hash, g_parts[i].base,
                      e != g_edits.end() ? e->second : 0.0f,
                      t != g_tags.end() ? regionName(t->second) : "-", t != g_tags.end() ? kindName(t->second) : "-");
        chunk += b;
        if (++inChunk == 6) { SL::event("BODYSHAPE", "%s", chunk.c_str()); chunk.clear(); inChunk = 0; }
    }
    if (!chunk.empty()) SL::event("BODYSHAPE", "%s", chunk.c_str());
    (void)s;
}

void dumpBodyStats(shvi::Ped player) {
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) { pushToast("Body stats dump skipped: script context not ready"); return; }
    for (int base = 0; base < 37; base += 8) {
        char line[200]{};
        int pos = 0;
        for (int i = base; i < base + 8 && i < 37; ++i)
            pos += std::snprintf(line + pos, sizeof(line) - (size_t)pos, "%d=%d ", i, N::PED::GET_ATTRIBUTE_RANK(player, i));
        SL::event("BODYSTATS", "attribute ranks %s", line);
    }
    struct StatDef { const char* name; uint32_t hash; };
    static const StatDef kStats[] = {
        { "muscle", 0xBA36579Au }, { "weight", 0x9C0E774Cu }, { "health max", 0x9DCAFF51u },
        { "stamina max", 0xBCE54899u }, { "cardio", 0x151FA137u }, { "focus", 0xE391E9E5u } };
    const uint32_t prefixes[3] = { R::hashes::kStatPrefixProtagA, R::hashes::kStatPrefixProtagB, R::hashes::kStatPrefixSpGlobal };
    for (const auto& st : kStats) {
        for (uint32_t pf : prefixes) {
            const bool valid = R::statIsValid(st.hash, pf);
            int v = 0;
            const bool got = valid && R::statGetInt(st.hash, pf, v);
            SL::event("BODYSTATS", "stat %-11s prefix %08X valid=%d int=%d%s", st.name, pf, valid ? 1 : 0, got ? v : -1, got ? "" : " (unreadable)");
        }
    }
    pushToast("Body stats dumped to ShadesScene.log");
}

// Bone positions in the ped's own frame (x right, y forward, z up, metres from the ped root).
bool measureBones(shvi::Ped p, std::vector<BonePos>& out, bool discover) {
    out.clear();
    const Vec3 root = N::ENTITY::GET_ENTITY_COORDS(p, true);
    const float h = N::ENTITY::GET_ENTITY_HEADING(p);   // radians in this game (see the rest of the menu)
    const float c = std::cos(h), sn = std::sin(h);
    if (discover) {
        g_autoBones.clear();
        for (int i = 0; i < 256; ++i) {
            const Vec3 w = N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, i);
            if (w.x == 0.0f && w.y == 0.0f && w.z == 0.0f) continue;
            const float dx = w.x - root.x, dy = w.y - root.y, dz = w.z - root.z;
            if (dx * dx + dy * dy + dz * dz > 9.0f) continue;
            g_autoBones.push_back(i);
        }
        g_autoRootX = root.x; g_autoRootY = root.y;
    }
    for (int i : g_autoBones) {
        const Vec3 w = N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, i);
        const float dx = w.x - root.x, dy = w.y - root.y, dz = w.z - root.z;
        out.push_back(BonePos{ i, dx * c + dy * sn, -dx * sn + dy * c, dz });
    }
    const float mx = root.x - g_autoRootX, my = root.y - g_autoRootY;
    return mx * mx + my * my < 0.25f * 0.25f;   // false when the player walked away
}

int regionFromLocal(float x, float y, float z) {
    if (std::fabs(x) > 0.24f && z > -0.15f) return 5;   // Arms
    if (z > 0.62f) return 1;                            // Head & Face
    if (z > 0.50f) return 2;                            // Neck
    if (z > 0.38f) return std::fabs(x) > 0.12f ? 3 : 4; // Shoulders / Chest
    if (z > 0.18f) return 4;                            // Chest
    if (z > 0.00f) return 6;                            // Belly & Waist
    if (z > -0.18f) return y < -0.04f ? 8 : 7;          // Butt / Hips
    return 9;                                           // Legs
}

void autoFinishPart(ShadesState& s) {
    const uint32_t h = g_parts[(size_t)g_autoPart].hash;
    AutoRes r;
    r.moved = 0;
    float wsum = 0.0f, cx = 0.0f, cy = 0.0f, cz = 0.0f;
    for (size_t k = 0; k < g_autoA.size() && k < g_autoB.size(); ++k) {
        const float dx = g_autoB[k].x - g_autoA[k].x, dy = g_autoB[k].y - g_autoA[k].y, dz = g_autoB[k].z - g_autoA[k].z;
        const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (d < 0.006f) continue;   // below ~6 mm is idle-animation noise
        ++r.moved;
        r.maxCm = std::max(r.maxCm, d * 100.0f);
        wsum += d; cx += g_autoA[k].x * d; cy += g_autoA[k].y * d; cz += g_autoA[k].z * d;
    }
    if (r.moved > 0) {
        cx /= wsum; cy /= wsum; cz /= wsum;
        r.region = (r.moved * 10 > (int)g_autoBones.size() * 6) ? 10 : regionFromLocal(cx, cy, cz);
        ++g_autoMovedKeys;
        if (!g_tags.count(h)) g_tags[h] = Tag{ r.region, 0 };
    }
    g_auto[h] = r;
    SL::event("BODYSHAPE", "auto-id #%02d %08X: %d/%d bones moved, max %.2f cm%s%s", g_autoPart + 1, h, r.moved,
              (int)g_autoBones.size(), r.maxCm, r.moved > 0 ? " -> " : "", r.moved > 0 ? regionLabels()[(size_t)r.region] : "");
    (void)s;
}

void autoStop(ShadesState& s, const char* why) {
    g_autoRun = false;
    g_pulsePart = -1;
    g_reapply = true;
    g_labelSig = 0;
    markDirty();
    SL::event("BODYSHAPE", "auto-id %s: %d of %d parts moved bones (%d bones watched)", why, g_autoMovedKeys,
              (int)g_parts.size(), (int)g_autoBones.size());
    pushToast(std::string("Auto-Identify ") + why + ": " + std::to_string(g_autoMovedKeys) + " of " +
              std::to_string(g_parts.size()) + " parts moved the skeleton (see ShadesScene.log)");
    (void)s;
}

// Runs one step per call; returns true while the scan owns the body.
bool autoTick(ShadesState& s, void* ped) {
    if (!g_autoRun) return false;
    const DWORD now = GetTickCount();
    if ((int)(now - g_autoNext) < 0) return true;
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return true;
    const shvi::Ped p = N::PLAYER::PLAYER_PED_ID();
    if (g_autoPart >= (int)g_parts.size()) { autoStop(s, "finished"); return false; }
    g_pulsePart = g_autoPart;
    switch (g_autoStep) {
        case 0:   // part at its normal value
            g_pulseDelta = 0.0f;
            writeAll(ped, s);
            g_autoNext = now + 220; g_autoStep = 1;
            break;
        case 1:
            if (!measureBones(p, g_autoA, false)) { autoStop(s, "stopped (you moved - stand still)"); return false; }
            g_pulseDelta = kAutoAmp;
            writeAll(ped, s);
            g_autoNext = now + 320; g_autoStep = 2;
            break;
        case 2:
            measureBones(p, g_autoB, false);
            autoFinishPart(s);
            g_pulseDelta = 0.0f;
            writeAll(ped, s);
            ++g_autoPart; g_autoStep = 0;
            g_autoNext = now + 120;
            break;
    }
    return true;
}

int countTagged() { int c = 0; for (const auto& p : g_parts) if (g_tags.count(p.hash)) ++c; return c; }
int countKind(int kind) { int c = 0; for (const auto& p : g_parts) { const auto t = g_tags.find(p.hash); if (t != g_tags.end() && t->second.kind == kind) ++c; } return c; }

} // namespace

void writeAll(void* ped, const ShadesState& s) {
    if (!ped) return;
    for (size_t i = 0; i < g_parts.size(); ++i) {
        const float d = partDelta(i, s);
        const bool nonZero = std::fabs(d) > 0.0005f;
        if (!nonZero && !g_parts[i].applied) continue;
        R::setPedBodyMorph(ped, g_parts[i].hash, partBase(i, s) + d);
        g_parts[i].applied = nonZero;
    }
}

bool active(const ShadesState& s) {
    if (pulseActive()) return true;
    for (size_t i = 0; i < g_parts.size(); ++i) if (std::fabs(partDelta(i, s)) > 0.0005f) return true;
    return false;
}

bool drifted(void* ped, const ShadesState& s) {
    if (!ped) return false;
    for (size_t i = 0; i < g_parts.size(); ++i) {
        if (std::fabs(partDelta(i, s)) <= 0.0005f) continue;
        float cur = 0.0f;
        if (R::getPedBodyMorph(ped, g_parts[i].hash, cur) && std::fabs(cur - (partBase(i, s) + partDelta(i, s))) > 0.02f) return true;
    }
    return false;
}

bool tick(ShadesState& s, HudSnapshot& snap, void* ped) {
    const DWORD now = GetTickCount();
    if (!g_loaded) {
        g_loaded = true;
        loadIni();
        g_reapply = !g_edits.empty();   // saved edits go back on as soon as the body is found
        if (g_iniHasOff) { s.sculptMuscleOffset = g_iniM; s.sculptFatOffset = g_iniF; pushState(s); }
    }
    if (!ped) {
        std::snprintf(snap.sculptStatus, sizeof(snap.sculptStatus), "No body found");
        return false;
    }
    if (ped != g_ped || (int)(now - g_nextScan) >= 0) scan(ped);

    if (g_autoRun) {
        autoTick(s, ped);
        rebuildLabels();
        std::snprintf(snap.sculptStatus, sizeof(snap.sculptStatus), "AUTO-IDENTIFY: part %d/%d - stand still | %d moved bones so far",
                      std::min(g_autoPart + 1, (int)g_parts.size()), (int)g_parts.size(), g_autoMovedKeys);
        return false;
    }

    bool reapply = g_reapply;
    g_reapply = false;
    const int n = (int)g_parts.size();
    if (n > 0) {
        const int sel = std::clamp(s.sculptPartIdx, 0, n - 1);
        const uint32_t h = g_parts[(size_t)sel].hash;
        if (h != g_selHash) {
            g_selHash = h;
            loadSelection(s, h);
        } else {
            const float r = rangeOf(s);
            const float v = std::clamp(s.sculptPartValue, -r, r);
            if (std::fabs(v - g_lastValue) > 0.0005f && (int)(now - g_nextLive) >= 0) {
                g_nextLive = now + 60;
                g_lastValue = v;
                if (std::fabs(v) < 0.0005f) g_edits.erase(h); else g_edits[h] = v;
                markDirty();
                reapply = true;
                if (v != s.sculptPartValue) { s.sculptPartValue = v; pushState(s); }
            }
            if (s.sculptRegionIdx != g_lastRegion || s.sculptKindIdx != g_lastKind) {
                g_lastRegion = s.sculptRegionIdx;
                g_lastKind   = s.sculptKindIdx;
                if (g_lastRegion == 0 && g_lastKind == 0) g_tags.erase(h); else g_tags[h] = Tag{ g_lastRegion, g_lastKind };
                markDirty();
                reapply = true;
            }
        }
    }

    float m, f;
    effOffsets(s, m, f);
    if (std::fabs(m - g_lastMOff) > 0.001f || std::fabs(f - g_lastFOff) > 0.001f) {
        g_lastMOff = m; g_lastFOff = f;
        if (countKind(kKindMuscle) + countKind(kKindFat) > 0) reapply = true;
        markDirty();
    }

    if (g_pulsePart >= 0) {
        if (pulseActive()) {
            if ((int)(now - g_nextPulse) >= 0) {
                g_nextPulse = now + 150;   // slower: fewer writes while the game may be rebuilding the body
                const float t = (float)(now - (g_pulseEnd - kPulseMs)) / 1000.0f;
                g_pulseDelta = kPulseRange * std::sin(t * 5.2f);
                reapply = true;
            }
        } else {
            g_pulsePart = -1;
            reapply = true;
        }
    }

    if (s.sculptKeepOn && !reapply && (int)(now - g_nextKeep) >= 0) {
        g_nextKeep = now + 400;
        if (drifted(ped, s)) reapply = true;
    }

    rebuildLabels();

    if (n == 0) {
        std::snprintf(snap.sculptStatus, sizeof(snap.sculptStatus), "No body morphs found on this ped");
    } else {
        const int sel = std::clamp(s.sculptPartIdx, 0, n - 1);
        int edited = 0;
        for (const auto& e : g_edits) { (void)e; ++edited; }
        std::snprintf(snap.sculptStatus, sizeof(snap.sculptStatus), "Part %d/%d  0x%08X | %d tagged, %d edited%s",
                      sel + 1, n, g_parts[(size_t)sel].hash, countTagged(), edited, pulseActive() ? " | PULSING" : "");
    }

    if (g_saveDirty && (int)(now - g_saveAt) >= 0) saveIni(s);
    return reapply;
}

bool handleAction(ActionId act, ShadesState& s, shvi::Ped player) {
    void* ped = R::getLocalPlayerPed();
    const int n = (int)g_parts.size();
    const int sel = n > 0 ? std::clamp(s.sculptPartIdx, 0, n - 1) : -1;
    switch (act) {
        case ActionId::SculptPulsePart: {
            if (sel < 0 || !ped) { pushToast("No body part to pulse yet"); return true; }
            startPulse(sel);
            pushToast("Pulsing the selected part for 3 seconds - watch what moves");
            return true;
        }
        case ActionId::SculptNextUntagged: {
            if (n == 0) { pushToast("No body parts found yet"); return true; }
            int found = -1;
            for (int k = 1; k <= n && found < 0; ++k) {
                const int i = (sel + k) % n;
                if (!g_tags.count(g_parts[(size_t)i].hash)) found = i;
            }
            if (found < 0) { pushToast("Every body part is tagged"); return true; }
            s.sculptPartIdx = found;
            pushState(s);
            startPulse(found);
            pushToast("Part " + std::to_string(found + 1) + " pulsing - tag its Region and Kind");
            return true;
        }
        case ActionId::SculptResetPart: {
            if (sel < 0) return true;
            g_edits.erase(g_parts[(size_t)sel].hash);
            g_lastValue = 0.0f;
            s.sculptPartValue = 0.0f;
            pushState(s);
            markDirty();
            g_reapply = true;
            pushToast("Part reset to the game default");
            return true;
        }
        case ActionId::SculptResetAll: {
            g_edits.clear();
            g_lastValue = 0.0f;
            s.sculptPartValue = 0.0f;
            s.sculptMuscleOffset = 0.0f;
            s.sculptFatOffset = 0.0f;
            pushState(s);
            markDirty();
            g_reapply = true;
            pushToast("All sculpted parts reset");
            return true;
        }
        case ActionId::SculptPresetLean:
        case ActionId::SculptPresetBulk:
        case ActionId::SculptPresetHeavy: {
            if (act == ActionId::SculptPresetLean)      { s.sculptMuscleOffset = 0.30f; s.sculptFatOffset = -0.60f; }
            else if (act == ActionId::SculptPresetBulk) { s.sculptMuscleOffset = 0.80f; s.sculptFatOffset = 0.20f; }
            else                                        { s.sculptMuscleOffset = 0.40f; s.sculptFatOffset = 0.90f; }
            pushState(s);
            markDirty();
            g_reapply = true;
            const int tagged = countKind(kKindMuscle) + countKind(kKindFat);
            pushToast(tagged > 0 ? "Sculpt preset applied to " + std::to_string(tagged) + " tagged parts"
                                 : "Preset set, but no parts are tagged Muscle or Fat yet - use Next Untagged Part");
            return true;
        }
        case ActionId::SculptSaveProfile: {
            const int slot = std::clamp(s.sculptProfileSlot, 0, 9);
            g_prof[slot].used = true;
            g_prof[slot].mOff = s.sculptMuscleOffset;
            g_prof[slot].fOff = s.sculptFatOffset;
            g_prof[slot].edits = g_edits;
            saveIni(s);
            pushToast("Sculpt profile saved to slot " + std::to_string(slot + 1));
            return true;
        }
        case ActionId::SculptLoadProfile: {
            const int slot = std::clamp(s.sculptProfileSlot, 0, 9);
            if (!g_prof[slot].used) { pushToast("No sculpt profile in slot " + std::to_string(slot + 1)); return true; }
            g_edits = g_prof[slot].edits;
            s.sculptMuscleOffset = g_prof[slot].mOff;
            s.sculptFatOffset = g_prof[slot].fOff;
            g_selHash = 0;   // reload the selected part's slider next tick
            pushState(s);
            markDirty();
            g_reapply = true;
            pushToast("Sculpt profile " + std::to_string(slot + 1) + " loaded");
            return true;
        }
        case ActionId::SculptAutoIdentify: {
            if (g_autoRun) { autoStop(s, "cancelled"); return true; }
            if (n == 0 || !ped) { pushToast("No body parts found yet"); return true; }
            {
                shades::engine::ScriptCtxGuard ctx;
                if (!ctx.active()) { pushToast("Not ready yet - try again"); return true; }
                std::vector<BonePos> tmp;
                measureBones(N::PLAYER::PLAYER_PED_ID(), tmp, true);
            }
            if (g_autoBones.empty()) { pushToast("Could not read the skeleton"); return true; }
            g_autoRun = true; g_autoPart = 0; g_autoStep = 0; g_autoMovedKeys = 0; g_autoNext = 0;
            SL::event("BODYSHAPE", "auto-id started: %d parts, %d bones on the skeleton", n, (int)g_autoBones.size());
            pushToast("Auto-Identify: stand still for about " + std::to_string(n * 2 / 3 + 1) + " seconds");
            return true;
        }
        case ActionId::SculptDumpMap: {
            dumpMap(s);
            pushToast("Body part map written to ShadesScene.log");
            return true;
        }
        case ActionId::BodyStatsDiagnostics: {
            dumpBodyStats(player);
            return true;
        }
        default: return false;
    }
}

void shutdown() {
    // Unsaved changes are written by the debounce in tick(); nothing else to release.
    g_parts.clear();
    g_pulsePart = -1;
}

} // namespace shades::features::body_sculptor
