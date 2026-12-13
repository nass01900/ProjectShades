// Body Shaper Engine - see body_shaper_fx.h for the design. Written 2026-12-12; nothing here is verified in game yet:
// the BODYSHAPER lines in ShadesScene.log (scan, learn #.., learn summary, restored) are what to read after a playtest.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/body_shaper_fx.h"
#include "engine/rage_engine.h"
#include "engine/script_ctx.h"
#include "engine/scene_log.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
using shvi::Vec3;

namespace shades::features::body_shaper {

std::vector<std::string> g_keyLabels = { "(no values read yet)" };

const std::vector<const char*>& regionNames() {
    static const std::vector<const char*> k = {
        "Whole Head", "Forehead & Brows", "Eyes", "Nose", "Cheeks", "Mouth & Lips", "Jaw & Chin", "Ears",
        "Neck", "Shoulders", "Chest", "Upper Arms", "Forearms & Hands", "Belly & Waist", "Back", "Hips", "Butt",
        "Thighs", "Calves & Feet", "Whole Body" };
    return k;
}
const std::vector<const char*>& assignLabels() {
    static const std::vector<const char*> k = [] {
        std::vector<const char*> v = { "Auto (learned)" };
        for (const char* r : regionNames()) v.push_back(r);
        v.push_back("Ignore (never on a slider)");
        return v;
    }();
    return k;
}

namespace {

enum Reg { RHead = 0, RBrows, REyes, RNose, RCheeks, RMouth, RJaw, REars, RNeck, RShoulders, RChest, RUpperArms,
           RForearms, RBelly, RBack, RHips, RButt, RThighs, RCalves, RWhole };
constexpr int   kAssignIgnore = kRegionCount + 1;
constexpr float kLearnAmp     = 1.0f;     // pushed to base +/- this while learning
constexpr int   kMaxKeys      = 512;
constexpr int   kMaxBones     = 1024;

struct V3 { float x = 0, y = 0, z = 0; };
V3 sub(const V3& a, const V3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
float len(const V3& a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }

struct Learned { bool works = false; int region = -1; float sign = 1.0f; float cm = 0.0f; int bones = 0; char kind = '?'; };

struct Key {
    uint64_t key = 0;
    float base = 0.0f;          // the game's own value before we wrote anything
    float lastWritten = 0.0f;
    bool  written = false;      // we put a non-base value on it
    bool  learnedKnown = false;
    Learned l;
    int   assign = 0;           // 0 auto, 1..kRegionCount a region, kAssignIgnore
    bool  contested = false;    // the game keeps putting its own value back: written every frame (hard keep)
};

std::vector<Key> g_keys;                                    // sorted by key
std::map<uint64_t, float> g_edits;                          // Fine Tune edits (delta from base)
std::map<uint64_t, std::map<uint64_t, Learned>> g_learn;    // model -> key -> learned
std::map<uint64_t, std::map<uint64_t, int>>     g_assign;   // model -> key -> region override

struct Profile { bool used = false; float reg[kRegionCount] = {}; float strength = 1.0f; float size = 1.0f; std::map<uint64_t, float> edits; };
Profile g_prof[10];

void*    g_ped = nullptr;
uint64_t g_model = 0;
bool     g_loaded = false, g_dirty = false, g_needWrite = false, g_loggedModel = false;
DWORD    g_saveAt = 0, g_nextScan = 0, g_nextKeep = 0, g_nextPulse = 0, g_pulseEnd = 0;
int      g_restores = 0, g_conflicts = 0;
bool     g_loggedContested = false;
int      g_frameTest = -1, g_frameTestBack = 0, g_frameTestSeen = 0;   // one-time check: does the game reset them every frame?
float    g_lastSize = 1.0f;
std::vector<int> g_view;                                    // Fine Tune list -> g_keys index
uint32_t g_viewSig = 0;
uint64_t g_selKey = 0;
float    g_selLastValue = 0.0f;
int      g_selLastAssign = 0;
uint64_t g_pulseKey = 0;

// ---- learning state ----------------------------------------------------------------------------------------
struct LearnRun {
    bool on = false;
    int idx = 0, step = 0;
    DWORD next = 0, started = 0;
    std::vector<int> bones;
    std::vector<char> isHead;                 // measured relative to the head bone
    std::vector<V3> pose, posePlace, p1, m1, m2, p2;
    Vec3 root{};
    float headC = 1.0f, headS = 0.0f;
    int headIdx = -1;
    float zTop = 0, zFeet = 0, yC = 0, xH = 0, yH = 0, zHeadMin = 0, yFace = 0, xArm = 0.17f;
    int headBones = 0, works = 0, face = 0, body = 0;
} g_lr;

std::mt19937& rng() { static std::mt19937 r{ GetTickCount() }; return r; }

std::string iniPath() {
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&iniPath), &hm)) {
        char path[MAX_PATH]{};
        if (GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
            std::string d(path);
            const size_t slash = d.find_last_of("\\/");
            if (slash != std::string::npos) { d.resize(slash + 1); return d + "ShadesBodyShaper.ini"; }
        }
    }
    return "scripts\\ShadesBodyShaper.ini";
}

void markDirty() { g_dirty = true; g_saveAt = GetTickCount() + 1500; }

uint32_t trackOf(uint64_t k) { return (uint32_t)(k >> 32); }
uint32_t idOf(uint64_t k) { return (uint32_t)k; }

// Region the value's slider is, -1 for none.
int effRegion(const Key& k) {
    if (k.assign >= 1 && k.assign <= kRegionCount) return k.assign - 1;
    if (k.assign == kAssignIgnore) return -1;
    return (k.learnedKnown && k.l.works) ? k.l.region : -1;
}

void pushRegions(const ShadesState& s) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    for (int i = 0; i < kRegionCount; ++i) g_state.shaperRegion[i] = s.shaperRegion[i];
    g_state.shaperStrength = s.shaperStrength;
    g_state.shaperSize = s.shaperSize;
}
void pushSel(const ShadesState& s) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_state.shaperKeyIdx = s.shaperKeyIdx;
    g_state.shaperKeyValue = s.shaperKeyValue;
    g_state.shaperKeyRegion = s.shaperKeyRegion;
}

// ---- file --------------------------------------------------------------------------------------------------
//   reg <i> <v>     opt <strength> <size>     edit <key16> <v>
//   learn <model16> <key16> <works> <region> <sign> <cm> <bones> <kind>     assign <model16> <key16> <a>
//   prof <slot> reg <i> <v> | prof <slot> opt <strength> <size> | prof <slot> edit <key16> <v>
void loadIni(ShadesState& s) {
    std::ifstream in(iniPath());
    if (!in.is_open()) return;
    std::string line;
    int nl = 0;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        std::string kind;
        iss >> kind;
        if (kind == "reg") {
            int i = -1; float v = 0;
            if (iss >> i >> v && i >= 0 && i < kRegionCount) s.shaperRegion[i] = std::clamp(v, -100.0f, 100.0f);
        } else if (kind == "opt") {
            float st = 1, sz = 1;
            if (iss >> st >> sz) { s.shaperStrength = std::clamp(st, 0.25f, 3.0f); s.shaperSize = std::clamp(sz, 0.6f, 1.6f); }
        } else if (kind == "edit") {
            std::string hx; float v = 0;
            if (iss >> hx >> v) { const uint64_t k = std::strtoull(hx.c_str(), nullptr, 16); if (k) g_edits[k] = std::clamp(v, -3.0f, 3.0f); }
        } else if (kind == "learn2") {
            std::string m, hx; Learned l; int w = 0; char kc = '?';
            if (iss >> m >> hx >> w >> l.region >> l.sign >> l.cm >> l.bones >> kc) {
                l.works = w != 0; l.kind = kc;
                if (l.region < -1 || l.region >= kRegionCount) l.region = -1;
                g_learn[std::strtoull(m.c_str(), nullptr, 16)][std::strtoull(hx.c_str(), nullptr, 16)] = l;
                ++nl;
            }
        } else if (kind == "assign") {
            std::string m, hx; int a = 0;
            if (iss >> m >> hx >> a && a >= 0 && a <= kAssignIgnore)
                g_assign[std::strtoull(m.c_str(), nullptr, 16)][std::strtoull(hx.c_str(), nullptr, 16)] = a;
        } else if (kind == "prof") {
            int slot = -1; std::string what;
            if (!(iss >> slot >> what) || slot < 0 || slot > 9) continue;
            Profile& p = g_prof[slot];
            if (what == "reg") { int i = -1; float v = 0; if (iss >> i >> v && i >= 0 && i < kRegionCount) { p.reg[i] = v; p.used = true; } }
            else if (what == "opt") { if (iss >> p.strength >> p.size) p.used = true; }
            else if (what == "edit") { std::string hx; float v = 0; if (iss >> hx >> v) { p.edits[std::strtoull(hx.c_str(), nullptr, 16)] = v; p.used = true; } }
        }
    }
    SL::event("BODYSHAPER", "file loaded: %d learned values (%d models), %d edits", nl, (int)g_learn.size(), (int)g_edits.size());
}

void saveIni(const ShadesState& s) {
    std::ofstream out(iniPath(), std::ios::trunc);
    if (!out.is_open()) { SL::event("BODYSHAPER", "could not write %s", iniPath().c_str()); return; }
    char b[160];
    for (int i = 0; i < kRegionCount; ++i)
        if (std::fabs(s.shaperRegion[i]) > 0.01f) { std::snprintf(b, sizeof(b), "reg %d %.2f", i, s.shaperRegion[i]); out << b << "\n"; }
    std::snprintf(b, sizeof(b), "opt %.3f %.3f", s.shaperStrength, s.shaperSize); out << b << "\n";
    for (const auto& e : g_edits) { std::snprintf(b, sizeof(b), "edit %016llX %.4f", (unsigned long long)e.first, e.second); out << b << "\n"; }
    for (const auto& m : g_learn)
        for (const auto& k : m.second) {
            std::snprintf(b, sizeof(b), "learn2 %016llX %016llX %d %d %.0f %.2f %d %c", (unsigned long long)m.first,
                          (unsigned long long)k.first, k.second.works ? 1 : 0, k.second.region, k.second.sign, k.second.cm,
                          k.second.bones, k.second.kind);
            out << b << "\n";
        }
    for (const auto& m : g_assign)
        for (const auto& k : m.second) {
            std::snprintf(b, sizeof(b), "assign %016llX %016llX %d", (unsigned long long)m.first, (unsigned long long)k.first, k.second);
            out << b << "\n";
        }
    for (int i = 0; i < 10; ++i) {
        const Profile& p = g_prof[i];
        if (!p.used) continue;
        for (int r = 0; r < kRegionCount; ++r)
            if (std::fabs(p.reg[r]) > 0.01f) { std::snprintf(b, sizeof(b), "prof %d reg %d %.2f", i, r, p.reg[r]); out << b << "\n"; }
        std::snprintf(b, sizeof(b), "prof %d opt %.3f %.3f", i, p.strength, p.size); out << b << "\n";
        for (const auto& e : p.edits) { std::snprintf(b, sizeof(b), "prof %d edit %016llX %.4f", i, (unsigned long long)e.first, e.second); out << b << "\n"; }
    }
    g_dirty = false;
}

// ---- values on the body ------------------------------------------------------------------------------------
Key* findKey(uint64_t k) {
    auto it = std::lower_bound(g_keys.begin(), g_keys.end(), k, [](const Key& a, uint64_t v) { return a.key < v; });
    return (it != g_keys.end() && it->key == k) ? &*it : nullptr;
}

void applyModelData() {
    const auto lm = g_learn.find(g_model);
    const auto am = g_assign.find(g_model);
    for (Key& k : g_keys) {
        k.learnedKnown = false; k.l = Learned{}; k.assign = 0;
        if (lm != g_learn.end()) { const auto f = lm->second.find(k.key); if (f != lm->second.end()) { k.l = f->second; k.learnedKnown = true; } }
        if (am != g_assign.end()) { const auto f = am->second.find(k.key); if (f != am->second.end()) k.assign = f->second; }
    }
}

void scan(void* ped) {
    g_nextScan = GetTickCount() + 2500;
    const uint64_t mh = R::getEntityModelHash64(ped);
    const bool newModel = mh != g_model;
    if (newModel) { g_keys.clear(); g_model = mh; g_loggedModel = false; g_selKey = 0; }
    g_ped = ped;
    static uint64_t ks[kMaxKeys];
    static float    vs[kMaxKeys];
    const int n = R::listPedExpressionKeys(ped, ks, vs, kMaxKeys);
    if (n < 0) return;
    std::vector<Key> next;
    next.reserve((size_t)n);
    int legacyCopies = 0;
    for (int i = 0; i < n; ++i) {
        // track 0 holds raw 32-bit copies the Legacy Body Sculptor writes next to its real keys: the game never
        // reads them (every one of the 52 seen is also on track 833288FB), so they are not body values
        if (trackOf(ks[i]) == 0) { ++legacyCopies; continue; }
        Key k;
        k.key = ks[i];
        k.base = vs[i];
        if (const Key* o = findKey(ks[i])) {
            // a value we changed keeps the base seen before; untouched values follow the game (outfits move defaults)
            if (o->written) { k.base = o->base; k.written = true; k.lastWritten = o->lastWritten; k.contested = o->contested; }
        }
        next.push_back(k);
    }
    std::sort(next.begin(), next.end(), [](const Key& a, const Key& b) { return a.key < b.key; });
    const bool changedSet = next.size() != g_keys.size();
    g_keys.swap(next);
    applyModelData();
    if (newModel || changedSet) g_needWrite = true;
    if (!g_loggedModel) {
        g_loggedModel = true;
        std::map<uint32_t, int> tracks;
        for (const Key& k : g_keys) ++tracks[trackOf(k.key)];
        std::string t;
        char b[40];
        for (const auto& kv : tracks) { std::snprintf(b, sizeof(b), " %08X x%d", kv.first, kv.second); t += b; }
        SL::event("BODYSHAPER", "model %016llX: %d values on %d tracks:%s (+%d legacy sculptor copies skipped)", (unsigned long long)g_model,
                  (int)g_keys.size(), (int)tracks.size(), t.c_str(), legacyCopies);
    }
}

// The value a key should have now.
float targetOf(const Key& k, const ShadesState& s) {
    if (g_pulseKey && k.key == g_pulseKey && (int)(GetTickCount() - g_pulseEnd) < 0) {
        const float t = (float)(GetTickCount() % 100000u) / 1000.0f;
        return k.base + 1.0f * std::sin(t * 5.0f);
    }
    float d = 0.0f;
    const int r = effRegion(k);
    if (r >= 0) d += (s.shaperRegion[r] / 100.0f) * (k.l.sign < 0 ? -1.0f : 1.0f) * s.shaperStrength;
    const auto e = g_edits.find(k.key);
    if (e != g_edits.end()) d += e->second;
    return k.base + std::clamp(d, -3.0f, 3.0f);
}

void writeAll(void* ped, const ShadesState& s, bool force) {
    if (!ped) return;
    for (Key& k : g_keys) {
        const float t = targetOf(k, s);
        const bool changed = std::fabs(t - k.base) > 0.0005f;
        if (!changed && !k.written) continue;                         // never touched: leave the game's value alone
        if (!force && k.written && std::fabs(t - k.lastWritten) < 0.0005f) continue;
        if (R::setPedExpressionKey(ped, k.key, t)) { k.lastWritten = t; k.written = changed; }
    }
}

std::string keyLabel(const Key& k);   // below

// Keep Shape On: the game put a value back to its own default (rebuild, outfit, cutscene): write ours again.
// A value someone else changed (Legacy Body Sculptor, a mission) is left alone, so two writers never fight.
void keepOn(void* ped, const ShadesState& s) {
    int reset = 0;
    std::string names;
    for (Key& k : g_keys) {
        if (!k.written) continue;
        float cur = 0.0f;
        if (!R::getPedExpressionKey(ped, k.key, cur)) continue;
        if (std::fabs(cur - k.lastWritten) < 0.02f) continue;
        if (std::fabs(cur - k.base) < 0.02f) {
            ++reset;
            if (!k.contested && names.size() < 900) names += "\n    " + keyLabel(k);
            k.contested = true;
        } else ++g_conflicts;
    }
    if (!names.empty() && !g_loggedContested) {
        g_loggedContested = true;
        SL::event("BODYSHAPER", "values the game keeps putting back (now held every frame):%s", names.c_str());
        g_frameTest = 0; g_frameTestBack = 0; g_frameTestSeen = 0;
    }
    if (reset > 0) {
        writeAll(ped, s, true);
        if (++g_restores <= 20 || g_restores % 50 == 0)
            SL::event("BODYSHAPER", "the game reset %d values - shape put back (#%d)", reset, g_restores);
    }
}

// ---- labels ------------------------------------------------------------------------------------------------
std::string kindWord(char c) {
    switch (c) { case 'S': return "Size"; case 'W': return "Width"; case 'H': return "Height"; case 'D': return "Depth"; default: return "Shape"; }
}
std::string keyLabel(const Key& k) {
    char b[160];
    const int r = effRegion(k);
    char idb[40];
    if (trackOf(k.key) == 0x833288FBu) std::snprintf(idb, sizeof(idb), "%08X", idOf(k.key));
    else std::snprintf(idb, sizeof(idb), "%08X/%08X", trackOf(k.key), idOf(k.key));
    if (k.assign == kAssignIgnore) std::snprintf(b, sizeof(b), "[ignored] %s", idb);
    else if (r >= 0 && k.learnedKnown && k.l.works)
        std::snprintf(b, sizeof(b), "[%s] %s %.1f cm, %d bones%s  %s", regionNames()[(size_t)r], kindWord(k.l.kind).c_str(), k.l.cm,
                      k.l.bones, k.assign ? " (set by you)" : "", idb);
    else if (r >= 0) std::snprintf(b, sizeof(b), "[%s] set by you  %s", regionNames()[(size_t)r], idb);
    else if (k.learnedKnown) std::snprintf(b, sizeof(b), "[moves no bone] %s  (mesh-only or unused)", idb);
    else std::snprintf(b, sizeof(b), "[not learned yet] %s", idb);
    return b;
}

void rebuildView(const ShadesState& s) {
    uint32_t sig = 2166136261u ^ (uint32_t)g_keys.size() ^ (s.shaperShowAll ? 0x80000000u : 0u);
    for (const Key& k : g_keys) sig = (sig * 16777619u) ^ (uint32_t)(k.key ^ (k.key >> 32)) ^ (uint32_t)(effRegion(k) + 7) ^ (k.learnedKnown ? 0x100u : 0u) ^ ((uint32_t)k.assign << 12);
    if (sig == g_viewSig) return;
    g_viewSig = sig;
    std::vector<int> v;
    for (int i = 0; i < (int)g_keys.size(); ++i) {
        const Key& k = g_keys[(size_t)i];
        if (s.shaperShowAll || effRegion(k) >= 0 || !k.learnedKnown) v.push_back(i);
    }
    std::stable_sort(v.begin(), v.end(), [](int a, int b) {
        const int ra = effRegion(g_keys[(size_t)a]), rb = effRegion(g_keys[(size_t)b]);
        if ((ra < 0) != (rb < 0)) return ra >= 0;
        return ra < rb;
    });
    std::vector<std::string> labels;
    for (int i : v) labels.push_back(keyLabel(g_keys[(size_t)i]));
    if (labels.empty()) labels.push_back(g_keys.empty() ? "(no values on this body)" : "(every value is hidden: turn on Show Values That Move Nothing)");
    g_view.swap(v);
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_keyLabels = std::move(labels);
}

Key* selectedKey(const ShadesState& s) {
    if (g_view.empty()) return nullptr;
    const int i = std::clamp(s.shaperKeyIdx, 0, (int)g_view.size() - 1);
    const int ki = g_view[(size_t)i];
    return (ki >= 0 && ki < (int)g_keys.size()) ? &g_keys[(size_t)ki] : nullptr;
}

void regionSummary(char* out, size_t cap, int from, int to) {
    int cnt[kRegionCount] = {};
    for (const Key& k : g_keys) { const int r = effRegion(k); if (r >= 0) ++cnt[r]; }
    std::string have, none;
    for (int r = from; r < to; ++r) {
        if (cnt[r]) { if (!have.empty()) have += ", "; have += std::string(regionNames()[(size_t)r]) + " " + std::to_string(cnt[r]); }
        else { if (!none.empty()) none += ", "; none += regionNames()[(size_t)r]; }
    }
    if (have.empty()) std::snprintf(out, cap, "No working values here yet%s", g_lr.on ? " (learning...)" : " - run Learn My Body");
    else std::snprintf(out, cap, "Working: %s%s%s", have.c_str(), none.empty() ? "" : " | none: ", none.c_str());
}

// ---- Learn My Body -----------------------------------------------------------------------------------------
// v2 (2026-12-12, after the first playtest found 4 of 165): no slow motion (it shrank every change to about a
// third), a body frame from the named skeleton bones (one far-off helper bone made the body read 2.72 m tall, so
// nothing classed as face), face bones measured against the head bone (idle head moves were drowning face changes),
// and every value is pushed + - - + so breathing and idle drift cancel out instead of counting as movement.
constexpr DWORD kSettleMs = 200;   // after each write

uint32_t joaatLower(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        h += (uint8_t)c; h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}

int boneByName(shvi::Ped p, const char* name) {
    const int i = N::ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, joaatLower(name));
    if (i < 0 || i >= kMaxBones) return -1;
    const Vec3 w = N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, i);
    return (w.x == 0.0f && w.y == 0.0f && w.z == 0.0f) ? -1 : i;
}

V3 toLocal(const Vec3& w) {
    const float dx = w.x - g_lr.root.x, dy = w.y - g_lr.root.y, dz = w.z - g_lr.root.z;
    return { dx * g_lr.headC + dy * g_lr.headS, -dx * g_lr.headS + dy * g_lr.headC, dz };
}

// Body bones in the ped's frame; head bones relative to the head bone (so a head turn is not a face change).
void measure(shvi::Ped p, std::vector<V3>& out) {
    out.resize(g_lr.bones.size());
    V3 head{};
    if (g_lr.headIdx >= 0) head = toLocal(N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_lr.headIdx));
    for (size_t i = 0; i < g_lr.bones.size(); ++i) {
        V3 v = toLocal(N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, g_lr.bones[i]));
        if (g_lr.isHead[i] && g_lr.headIdx >= 0 && g_lr.bones[i] != g_lr.headIdx) v = sub(v, head);
        out[i] = v;
    }
}

float pctl(std::vector<float> v, float q) {
    if (v.empty()) return 0.0f;
    const size_t k = std::min(v.size() - 1, (size_t)(q * (float)(v.size() - 1) + 0.5f));
    std::nth_element(v.begin(), v.begin() + (std::ptrdiff_t)k, v.end());
    return v[k];
}

int classify(const V3& p, bool head) {
    if (head) {
        // head cluster box: zHeadMin (jaw / neck top) .. zTop (crown), centred on the head bone's x / y
        const float fspan = std::max(0.10f, g_lr.zTop - g_lr.zHeadMin);
        const float zf = (p.z - g_lr.zHeadMin) / fspan;
        const float fx = std::fabs(p.x - g_lr.xH), fy = p.y - g_lr.yH;
        if (fx > 0.060f && fy < g_lr.yFace - 0.04f) return REars;
        if (fy < g_lr.yFace - 0.05f) return RHead;           // back and top of the skull
        if (zf > 0.74f) return RBrows;
        if (zf > 0.58f) return fx > 0.014f ? REyes : RNose;
        if (zf > 0.44f) return fx < 0.020f ? RNose : RCheeks;
        if (zf > 0.28f) return fx < 0.032f ? RMouth : RCheeks;
        return RJaw;
    }
    const float span = std::max(0.5f, g_lr.zTop - g_lr.zFeet);
    const float t = (p.z - g_lr.zFeet) / span;   // 0 = soles, 1 = crown
    const float s = std::fabs(p.x);
    if (t >= 0.80f) return s < 0.075f ? RNeck : RShoulders;
    if (s >= g_lr.xArm && t >= 0.38f) return t >= 0.60f ? RUpperArms : RForearms;
    const bool back = p.y < g_lr.yC - 0.03f;
    if (t >= 0.62f) return back ? RBack : RChest;
    if (t >= 0.54f) return back ? RBack : RBelly;
    if (t >= 0.45f) return (p.y < g_lr.yC - 0.05f) ? RButt : RHips;
    if (t >= 0.25f) return RThighs;
    return RCalves;
}

void learnStop(ShadesState& s, shvi::Ped p, const char* why) {
    N::ENTITY::FREEZE_ENTITY_POSITION(p, false);
    g_lr.on = false;
    g_viewSig = 0;
    g_needWrite = true;
    markDirty();
    const int mesh = g_lr.idx - g_lr.works;
    SL::event("BODYSHAPER", "learn v2 %s after %u s: %d of %d values move bones (%d face, %d body), %d move none, %d bones watched",
              why, (unsigned)((GetTickCount() - g_lr.started) / 1000), g_lr.works, g_lr.idx, g_lr.face, g_lr.body, mesh,
              (int)g_lr.bones.size());
    pushToast(std::string("Learn My Body ") + why + ": " + std::to_string(g_lr.works) + " of " + std::to_string(g_lr.idx) +
              " values on sliders (" + std::to_string(g_lr.face) + " face, " + std::to_string(g_lr.body) + " body)" +
              (mesh > 0 ? " - the rest are in Fine Tune" : ""));
    (void)s;
}

bool learnStart(ShadesState& s, shvi::Ped p) {
    if (!g_ped || g_keys.empty()) { pushToast("No body values found yet - try again in a second"); return false; }
    if (N::PED::IS_PED_IN_ANY_VEHICLE(p)) { pushToast("Get out of the vehicle and stand still first"); return false; }
    g_lr = LearnRun{};
    g_lr.root = N::ENTITY::GET_ENTITY_COORDS(p, true);
    float h = N::ENTITY::GET_ENTITY_HEADING(p);
    if (std::fabs(h) > 6.4f) h *= 3.14159265f / 180.0f;   // degrees on some builds
    g_lr.headC = std::cos(h); g_lr.headS = std::sin(h);

    // named bones give the body frame; any that don't resolve fall back to robust percentiles
    g_lr.headIdx = boneByName(p, "SKEL_Head");
    const int pelvis = boneByName(p, "SKEL_Pelvis");
    const int footL = boneByName(p, "SKEL_L_Foot"), footR = boneByName(p, "SKEL_R_Foot");
    const int handL = boneByName(p, "SKEL_L_Hand"), handR = boneByName(p, "SKEL_R_Hand");
    const int neck = boneByName(p, "SKEL_Neck_1"), spine3 = boneByName(p, "SKEL_Spine3");
    auto at = [&](int i) { return toLocal(N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, i)); };

    std::vector<int> all;
    std::vector<V3> pos;
    int zeros = 0;
    for (int i = 0; i < kMaxBones && zeros < 32; ++i) {
        const Vec3 w = N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, i);
        if (w.x == 0.0f && w.y == 0.0f && w.z == 0.0f) { ++zeros; continue; }
        zeros = 0;
        const V3 v = toLocal(w);
        if (v.x * v.x + v.y * v.y + v.z * v.z > 9.0f) continue;
        all.push_back(i); pos.push_back(v);
    }
    if (all.size() < 10) { pushToast("Could not read the skeleton"); return false; }
    std::vector<float> zs, ys;
    for (const V3& v : pos) if (std::fabs(v.x) < 0.25f) { zs.push_back(v.z); ys.push_back(v.y); }

    const V3 hp = g_lr.headIdx >= 0 ? at(g_lr.headIdx) : V3{ 0.0f, 0.0f, pctl(zs, 0.97f) - 0.10f };
    float zFeet = pctl(zs, 0.01f);
    if (footL >= 0 && footR >= 0) zFeet = std::min(at(footL).z, at(footR).z) - 0.08f;
    // head cluster: bones near the head bone, above the jaw line
    g_lr.xH = hp.x; g_lr.yH = hp.y;
    float zTop = hp.z, zHeadMin = hp.z, yFace = hp.y;
    std::vector<char> inHead(all.size(), 0);
    int nh = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        const V3 d = sub(pos[i], hp);
        if (all[i] != g_lr.headIdx && len(d) < 0.17f && d.z > -0.11f) {
            inHead[i] = 1; ++nh;
            zTop = std::max(zTop, pos[i].z); zHeadMin = std::min(zHeadMin, pos[i].z); yFace = std::max(yFace, pos[i].y);
        }
    }
    if (nh < 3) zTop = pctl(zs, 0.985f);
    g_lr.zTop = zTop; g_lr.zFeet = zFeet; g_lr.zHeadMin = zHeadMin; g_lr.yFace = yFace;
    g_lr.yC = spine3 >= 0 ? at(spine3).y : pelvis >= 0 ? at(pelvis).y : pctl(ys, 0.5f);
    const float span = zTop - zFeet;
    g_lr.xArm = 0.17f;
    if (handL >= 0 && handR >= 0) g_lr.xArm = std::clamp(0.45f * std::min(std::fabs(at(handL).x), std::fabs(at(handR).x)), 0.12f, 0.22f);

    // keep bones on the body (drops helper / IK / camera bones far outside it)
    for (size_t i = 0; i < all.size(); ++i) {
        const V3& v = pos[i];
        if (v.z < zFeet - 0.25f || v.z > zTop + 0.25f || std::fabs(v.x) > 1.3f || std::fabs(v.y) > 0.9f) continue;
        g_lr.bones.push_back(all[i]);
        g_lr.isHead.push_back(inHead[i]);
    }
    measure(p, g_lr.pose);
    // the classifier works on absolute positions: put head bones back in the body frame for it
    g_lr.posePlace = g_lr.pose;
    for (size_t i = 0; i < g_lr.bones.size(); ++i)
        if (g_lr.isHead[i] && g_lr.headIdx >= 0 && g_lr.bones[i] != g_lr.headIdx)
            g_lr.posePlace[i] = { g_lr.pose[i].x + hp.x, g_lr.pose[i].y + hp.y, g_lr.pose[i].z + hp.z };
    g_lr.headBones = nh;

    // neutral body while learning: our edits come off, the game's values go on
    for (Key& k : g_keys)
        if (k.written) { R::setPedExpressionKey(g_ped, k.key, k.base); k.lastWritten = k.base; k.written = false; }
    N::ENTITY::FREEZE_ENTITY_POSITION(p, true);
    g_lr.on = true;
    g_lr.started = GetTickCount();
    g_lr.next = GetTickCount() + 400;
    g_lr.step = 0;
    SL::event("BODYSHAPER", "learn v2 started: %d values, %d bones kept of %d (%d on the head), body %.2f m, named bones head=%d pelvis=%d feet=%d/%d hands=%d/%d neck=%d spine3=%d",
              (int)g_keys.size(), (int)g_lr.bones.size(), (int)all.size(), nh, span, g_lr.headIdx, pelvis, footL, footR,
              handL, handR, neck, spine3);
    const int secs = (int)(g_keys.size() * (kSettleMs * 4 + kSettleMs / 2) / 1000) + 2;
    pushToast("Learn My Body: stand still for about " + std::to_string(secs) + " seconds");
    (void)s;
    return true;
}

void learnAnalyze(Key& k) {
    const size_t nb = g_lr.bones.size();
    float regW[kRegionCount] = {};
    float wsum = 0.0f, maxE = 0.0f, expand = 0.0f, bestE = 0.0f, bestN = 0.0f;
    float ax = 0, ay = 0, az = 0, sdy = 0, sdz = 0, sout = 0;
    V3 c{};
    int moved = 0, faceMoved = 0;
    std::vector<size_t> mv;
    std::vector<V3> eff(nb);
    for (size_t b = 0; b < nb; ++b) {
        // + - - + : (P1 + P2 - M1 - M2) / 4 is the move per unit with any steady drift cancelled out
        const V3 d1 = sub(g_lr.p1[b], g_lr.m1[b]), d2 = sub(g_lr.p2[b], g_lr.m2[b]);
        const V3 d = { (d1.x + d2.x) * 0.25f, (d1.y + d2.y) * 0.25f, (d1.z + d2.z) * 0.25f };
        const float e = len(d);
        const float n = len(sub(d1, d2)) * 0.25f + len(sub(g_lr.m2[b], g_lr.m1[b])) * 0.5f;   // disagreement = noise
        const bool head = g_lr.isHead[b] != 0;
        const float floorM = head ? 0.0012f : 0.0025f;
        if (e > bestE) { bestE = e; bestN = n; }
        if (e < floorM || e < 1.5f * n) continue;
        if ((d1.x * d2.x + d1.y * d2.y + d1.z * d2.z) <= 0.0f) continue;   // the two halves must agree on direction
        eff[b] = d;
        ++moved; mv.push_back(b);
        if (head) ++faceMoved;
        const float w = head ? e * 3.0f : e;   // face moves are small; weigh them up so they are not outvoted
        wsum += w; maxE = std::max(maxE, e);
        const V3& pp = g_lr.posePlace[b];
        c.x += pp.x * w; c.y += pp.y * w; c.z += pp.z * w;
        regW[classify(head ? V3{ pp.x, pp.y, pp.z } : pp, head)] += w;
        ax += std::fabs(d.x); ay += std::fabs(d.y); az += std::fabs(d.z);
        sdy += d.y; sdz += d.z;
        sout += d.x * (pp.x >= g_lr.xH ? 1.0f : -1.0f);
    }
    Learned l;
    l.bones = moved;
    l.cm = maxE * 100.0f;
    if (moved == 0) {
        l.works = false;
    } else {
        l.works = true;
        c.x /= wsum; c.y /= wsum; c.z /= wsum;
        for (size_t b : mv) {
            const V3 r = sub(g_lr.posePlace[b], c);
            const float rl = len(r);
            if (rl > 0.005f) expand += (eff[b].x * r.x + eff[b].y * r.y + eff[b].z * r.z) / rl;
        }
        int top = 0, wide = 0;
        float faceW = 0.0f;
        for (int r = 0; r < kRegionCount; ++r) {
            if (regW[r] > regW[top]) top = r;
            if (regW[r] >= 0.15f * wsum) ++wide;
            if (r < kFaceRegions) faceW += regW[r];
        }
        const float share = regW[top] / wsum;
        const bool faceKey = faceW >= 0.7f * wsum;
        if (moved * 100 > (int)nb * 45) l.region = faceKey ? RHead : RWhole;
        else if (share < 0.30f || wide >= 4) l.region = faceKey ? RHead : (faceW > 0.3f * wsum ? RHead : RWhole);
        else l.region = top;
        float esum = 0.0f;
        for (size_t b : mv) esum += len(eff[b]);
        const float ratio = esum > 0.0f ? expand / esum : 0.0f;
        if (std::fabs(ratio) > 0.35f) { l.kind = 'S'; l.sign = ratio >= 0 ? 1.0f : -1.0f; }
        else if (ax >= ay && ax >= az) { l.kind = 'W'; l.sign = sout >= 0 ? 1.0f : -1.0f; }
        else if (az >= ay) { l.kind = 'H'; l.sign = sdz >= 0 ? 1.0f : -1.0f; }
        else { l.kind = 'D'; l.sign = sdy >= 0 ? 1.0f : -1.0f; }
        ++g_lr.works;
        if (l.region < kFaceRegions) ++g_lr.face; else ++g_lr.body;
    }
    k.l = l;
    k.learnedKnown = true;
    g_learn[g_model][k.key] = l;
    if (l.works)
        SL::event("BODYSHAPER", "learn #%03d %08X/%08X base %.2f: %d bones (%d face), %.2f cm -> %s %s (%c)", g_lr.idx + 1, trackOf(k.key),
                  idOf(k.key), k.base, moved, faceMoved, l.cm, regionNames()[(size_t)l.region], kindWord(l.kind).c_str(), l.sign > 0 ? '+' : '-');
    else
        SL::event("BODYSHAPER", "learn #%03d %08X/%08X base %.2f: no bone moved (best %.2f mm, noise %.2f mm)", g_lr.idx + 1,
                  trackOf(k.key), idOf(k.key), k.base, bestE * 1000.0f, bestN * 1000.0f);
}

void learnTick(ShadesState& s, shvi::Ped p) {
    const DWORD now = GetTickCount();
    if ((int)(now - g_lr.next) < 0) return;
    const Vec3 r = N::ENTITY::GET_ENTITY_COORDS(p, true);
    const float mx = r.x - g_lr.root.x, my = r.y - g_lr.root.y;
    if (mx * mx + my * my > 0.3f * 0.3f) { learnStop(s, p, "stopped (you moved)"); return; }
    if (g_lr.idx >= (int)g_keys.size()) { learnStop(s, p, "finished"); return; }
    Key& k = g_keys[(size_t)g_lr.idx];
    const float hi = k.base + kLearnAmp, lo = k.base - kLearnAmp;
    switch (g_lr.step) {
        case 0: R::setPedExpressionKey(g_ped, k.key, hi); g_lr.next = now + kSettleMs; g_lr.step = 1; break;
        case 1: measure(p, g_lr.p1); R::setPedExpressionKey(g_ped, k.key, lo); g_lr.next = now + kSettleMs; g_lr.step = 2; break;
        case 2: measure(p, g_lr.m1); g_lr.next = now + kSettleMs / 2; g_lr.step = 3; break;
        case 3: measure(p, g_lr.m2); R::setPedExpressionKey(g_ped, k.key, hi); g_lr.next = now + kSettleMs; g_lr.step = 4; break;
        case 4:
            measure(p, g_lr.p2);
            R::setPedExpressionKey(g_ped, k.key, k.base);
            learnAnalyze(k);
            ++g_lr.idx;
            g_lr.step = 0;
            g_lr.next = now + kSettleMs;   // let it settle back before the next value starts
            break;
    }
}

} // namespace

// ---- per frame ---------------------------------------------------------------------------------------------
void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player) {
    const DWORD now = GetTickCount();
    if (!g_loaded) {
        g_loaded = true;
        loadIni(s);
        pushRegions(s);
        g_needWrite = true;
    }
    void* ped = R::getLocalPlayerPed();
    if (!ped) {
        std::snprintf(snap.shaperStatus, sizeof(snap.shaperStatus), "No body found");
        return;
    }
    if (ped != g_ped || (int)(now - g_nextScan) >= 0) {
        if (ped != g_ped) { g_needWrite = true; if (std::fabs(s.shaperSize - 1.0f) > 0.001f) g_lastSize = -1.0f; }
        if (!g_lr.on) { scan(ped); rebuildView(s); }
    }

    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;

    if (g_lr.on && ped != g_ped) learnStop(s, player, "stopped (the body changed)");
    if (g_lr.on) {
        learnTick(s, player);
        std::snprintf(snap.shaperStatus, sizeof(snap.shaperStatus), "LEARNING value %d/%d - stand still | %d move the body so far",
                      std::min(g_lr.idx + 1, (int)g_keys.size()), (int)g_keys.size(), g_lr.works);
        regionSummary(snap.shaperFaceInfo, sizeof(snap.shaperFaceInfo), 0, kFaceRegions);
        regionSummary(snap.shaperBodyInfo, sizeof(snap.shaperBodyInfo), kFaceRegions, kRegionCount);
        rebuildView(s);
        return;
    }

    // sliders -> values (cheap: compares every value with what was last written)
    bool want = g_needWrite;
    g_needWrite = false;
    static float s_lastReg[kRegionCount] = {};
    static float s_lastStrength = 1.0f;
    for (int i = 0; i < kRegionCount; ++i) if (std::fabs(s.shaperRegion[i] - s_lastReg[i]) > 0.001f) { s_lastReg[i] = s.shaperRegion[i]; want = true; markDirty(); }
    if (std::fabs(s.shaperStrength - s_lastStrength) > 0.001f) { s_lastStrength = s.shaperStrength; want = true; markDirty(); }

    // Fine Tune: selected value, its amount and its region
    rebuildView(s);
    if (Key* k = selectedKey(s)) {
        if (k->key != g_selKey) {
            g_selKey = k->key;
            const auto e = g_edits.find(k->key);
            g_selLastValue = e != g_edits.end() ? e->second : 0.0f;
            g_selLastAssign = k->assign;
            s.shaperKeyValue = g_selLastValue;
            s.shaperKeyRegion = g_selLastAssign;
            pushSel(s);
        } else {
            const float v = std::clamp(s.shaperKeyValue, -3.0f, 3.0f);
            if (std::fabs(v - g_selLastValue) > 0.0005f) {
                g_selLastValue = v;
                if (std::fabs(v) < 0.0005f) g_edits.erase(k->key); else g_edits[k->key] = v;
                want = true; markDirty();
            }
            if (s.shaperKeyRegion != g_selLastAssign) {
                g_selLastAssign = std::clamp(s.shaperKeyRegion, 0, kAssignIgnore);
                k->assign = g_selLastAssign;
                if (k->assign == 0) g_assign[g_model].erase(k->key); else g_assign[g_model][k->key] = k->assign;
                g_viewSig = 0;
                want = true; markDirty();
            }
        }
        std::snprintf(snap.shaperKeyInfo, sizeof(snap.shaperKeyInfo), "%s | game %.2f, now %.2f", keyLabel(*k).c_str(), k->base, targetOf(*k, s));
    } else {
        std::snprintf(snap.shaperKeyInfo, sizeof(snap.shaperKeyInfo), "-");
    }

    if (g_pulseKey) {
        if ((int)(now - g_pulseEnd) < 0) { if ((int)(now - g_nextPulse) >= 0) { g_nextPulse = now + 90; want = true; } }
        else { g_pulseKey = 0; want = true; }
    }

    if (want) writeAll(ped, s, false);
    else if (s.shaperKeepOn && (int)(now - g_nextKeep) >= 0) { g_nextKeep = now + 600; keepOn(ped, s); }
    // hard keep: values the game keeps resetting are written again every frame
    if (s.shaperKeepOn && !want) {
        int held = 0, back = 0;
        for (Key& k : g_keys) {
            if (!k.contested || !k.written) continue;
            float cur = 0.0f;
            if (g_frameTest >= 0 && R::getPedExpressionKey(ped, k.key, cur)) { ++held; if (std::fabs(cur - k.lastWritten) >= 0.02f) ++back; }
            R::setPedExpressionKey(ped, k.key, k.lastWritten);
        }
        // first 60 frames after the game's resets were found: how many were already back one frame after our write
        if (g_frameTest >= 0 && held > 0) {
            g_frameTestSeen += held; g_frameTestBack += back;
            if (++g_frameTest >= 60) {
                const int pct = g_frameTestSeen ? (100 * g_frameTestBack) / g_frameTestSeen : 0;
                SL::event("BODYSHAPER", "hard keep check: %d%% of held values were already the game's again one frame after we wrote them (%s)", pct,
                          pct > 80 ? "the game rewrites them every frame - a code override is needed" :
                          pct > 10 ? "the game rewrites them often" : "they stay once held every frame");
                g_frameTest = -1;
            }
        }
    }

    // overall size goes through the metabolism scale (an even size sticks on a walking ped)
    if (std::fabs(s.shaperSize - g_lastSize) > 0.001f) {
        g_lastSize = s.shaperSize;
        R::setPedMetabolismScale(ped, std::clamp(s.shaperSize, 0.6f, 1.6f));
        markDirty();
    }

    int works = 0, face = 0, learned = 0;
    for (const Key& k : g_keys) {
        if (k.learnedKnown) ++learned;
        const int r = effRegion(k);
        if (r >= 0) { ++works; if (r < kFaceRegions) ++face; }
    }
    if (g_keys.empty()) std::snprintf(snap.shaperStatus, sizeof(snap.shaperStatus), "No shape values on this body");
    else if (learned == 0) std::snprintf(snap.shaperStatus, sizeof(snap.shaperStatus), "%d values found - press Learn My Body (stand still ~%d s)",
                                         (int)g_keys.size(), (int)(g_keys.size() * (kSettleMs * 4 + kSettleMs / 2) / 1000) + 2);
    else std::snprintf(snap.shaperStatus, sizeof(snap.shaperStatus), "%d values | %d on sliders (%d face, %d body)%s%s", (int)g_keys.size(),
                       works, face, works - face, learned < (int)g_keys.size() ? " | new values: learn again" : "",
                       g_conflicts > 0 ? " | Legacy Sculptor also editing" : "");
    regionSummary(snap.shaperFaceInfo, sizeof(snap.shaperFaceInfo), 0, kFaceRegions);
    regionSummary(snap.shaperBodyInfo, sizeof(snap.shaperBodyInfo), kFaceRegions, kRegionCount);

    if (g_dirty && (int)(now - g_saveAt) >= 0) saveIni(s);
}

bool handleAction(ActionId act, ShadesState& s, shvi::Ped player) {
    switch (act) {
    case ActionId::ShaperLearn: {
        shades::engine::ScriptCtxGuard ctx;
        if (!ctx.active()) { pushToast("Not ready yet - try again"); return true; }
        if (g_lr.on) { learnStop(s, player, "cancelled"); return true; }
        learnStart(s, player);
        return true;
    }
    case ActionId::ShaperResetFace:
    case ActionId::ShaperResetBody:
    case ActionId::ShaperResetAll: {
        const int from = act == ActionId::ShaperResetBody ? kFaceRegions : 0;
        const int to = act == ActionId::ShaperResetFace ? kFaceRegions : kRegionCount;
        for (int i = from; i < to; ++i) s.shaperRegion[i] = 0.0f;
        if (act == ActionId::ShaperResetAll) { g_edits.clear(); s.shaperKeyValue = 0.0f; g_selLastValue = 0.0f; s.shaperSize = 1.0f; s.shaperStrength = 1.0f; pushSel(s); }
        pushRegions(s);
        g_needWrite = true;
        markDirty();
        pushToast(act == ActionId::ShaperResetFace ? "Face back to normal" : act == ActionId::ShaperResetBody ? "Body back to normal" : "Whole shape reset");
        return true;
    }
    case ActionId::ShaperRandomFace:
    case ActionId::ShaperRandomBody: {
        const int from = act == ActionId::ShaperRandomBody ? kFaceRegions : 0;
        const int to = act == ActionId::ShaperRandomBody ? kRegionCount : kFaceRegions;
        std::uniform_real_distribution<float> d(-80.0f, 80.0f);
        for (int i = from; i < to; ++i) s.shaperRegion[i] = std::round(d(rng()) / 5.0f) * 5.0f;
        pushRegions(s);
        g_needWrite = true;
        markDirty();
        pushToast(act == ActionId::ShaperRandomFace ? "Random face" : "Random body");
        return true;
    }
    case ActionId::ShaperPulseKey: {
        const Key* k = selectedKey(s);
        if (!k) { pushToast("No value to pulse"); return true; }
        g_pulseKey = k->key;
        g_pulseEnd = GetTickCount() + 3000;
        g_nextPulse = 0;
        pushToast("Swinging the value for 3 seconds - watch what moves");
        return true;
    }
    case ActionId::ShaperResetKey: {
        if (Key* k = selectedKey(s)) {
            g_edits.erase(k->key);
            k->assign = 0;
            g_assign[g_model].erase(k->key);
            s.shaperKeyValue = 0.0f; s.shaperKeyRegion = 0;
            g_selLastValue = 0.0f; g_selLastAssign = 0;
            pushSel(s);
            g_viewSig = 0;
            g_needWrite = true;
            markDirty();
            pushToast("Value back to the game's own (region: learned)");
        }
        return true;
    }
    case ActionId::ShaperSaveProfile:
    case ActionId::ShaperLoadProfile: {
        const int slot = std::clamp(s.shaperProfileSlot, 1, 10) - 1;
        Profile& p = g_prof[slot];
        if (act == ActionId::ShaperSaveProfile) {
            p.used = true;
            for (int i = 0; i < kRegionCount; ++i) p.reg[i] = s.shaperRegion[i];
            p.strength = s.shaperStrength; p.size = s.shaperSize; p.edits = g_edits;
            saveIni(s);
            pushToast("Shape saved to profile " + std::to_string(slot + 1));
        } else {
            if (!p.used) { pushToast("Profile " + std::to_string(slot + 1) + " is empty - save one first"); return true; }
            for (int i = 0; i < kRegionCount; ++i) s.shaperRegion[i] = p.reg[i];
            s.shaperStrength = p.strength; s.shaperSize = p.size; g_edits = p.edits;
            g_selKey = 0;
            pushRegions(s);
            g_needWrite = true;
            markDirty();
            pushToast("Profile " + std::to_string(slot + 1) + " loaded");
        }
        return true;
    }
    case ActionId::ShaperDumpValues: {
        SL::event("BODYSHAPER", "dump: %d values on model %016llX", (int)g_keys.size(), (unsigned long long)g_model);
        for (const Key& k : g_keys)
            SL::event("BODYSHAPER", "  %08X/%08X game %.3f written %d last %.3f | %s", trackOf(k.key), idOf(k.key), k.base,
                      k.written ? 1 : 0, k.lastWritten, keyLabel(k).c_str());
        pushToast("Every shape value written to ShadesScene.log");
        return true;
    }
    default:
        return false;
    }
}

void shutdown() {
    if (g_lr.on) {
        shades::engine::ScriptCtxGuard ctx;
        if (ctx.active()) N::ENTITY::FREEZE_ENTITY_POSITION(N::PLAYER::PLAYER_PED_ID(), false);
        g_lr.on = false;
    }
    g_keys.clear();
}

} // namespace shades::features::body_shaper
