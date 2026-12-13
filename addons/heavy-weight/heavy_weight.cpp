// MODIFIED for ShadesMenu, 2026-12-12 (GPL-3.0-or-later, as the original). The unchanged upstream 0.25.0 file is kept
// beside this one as heavy_weight.upstream-0.25.0.cpp.txt. Changes, all marked "ShadesMenu:":
//   - three stages above Max, by hand only (Tools > Gain One Stage, or Preview): Pro Max, Pro Max Ultra and
//     Pro Max Ultra Whale = 2x, 3x and 4x what Max adds to the game's Max body (fat and shape; muscle as at Max)
//   - a control may go from -2 to 6 (upstream: -0.5 to 1.5), so those stages and the sliders have room
//   - body sliders: a percentage for each of the 36 body controls, per character, added on top of the stage
//
// Heavy Weight: a Kerosene addon (GTA VI, Xbox Series build 1.0.2.1 under larp / Vodka) that extends the game's four
// body-fat levels to fourteen stages for Lucia and Jason.
//
//   0 Low        vanilla Low
//   1 Medium 1   vanilla Medium
//   2 Medium 2   vanilla High
//   3 Medium 3   vanilla Max
//   4..7  Chubby 1-4   Lucia: vanilla Max -> lucia_fat_medium.ini      Jason: vanilla Max -> jason_fat_max.ini (1/10 per stage)
//   8..12 High 1-5     Lucia: lucia_fat_medium.ini -> lucia_fat_max.ini (1/6 per stage)
//   13    Max          Lucia: lucia_fat_max.ini                         Jason: jason_fat_max.ini
//
// The shape files are Kerosene Body Shape files (bodyshape.ini format): "<who>.body.<slider>=<percent>" and
// "<who>.base.<id>=<value>". A control's value there is clamp(base + percent / 100), as Kerosene writes it.
//
// Stages are kept per save slot (the layer's save files are watched), twins of the body (the wardrobe's preview ped)
// are shaped too, and the Fitness app shows the stage.
//
// How the stage moves: stage = vanilla level + extra. The vanilla level is the fitness script's own record (script
// 000069: the character object's field 72 holds it; +8 the fat level, +12 the change pending for the night), found in
// memory in the background. At night the script adds the pending step to the level and reports it with
// STATS::_STAT_HUMAN_ATTRIBUTE_CHANGED before it sets the body from the level; that report is hooked, so:
//   High -> Max      the level is put back to High, extra + 1 (the game's gain notification still shows)
//   any loss         with extra > 0: the level is put back, extra - 1; with extra 0 the game's own loss
//   Max -> High      (saves from before 0.5) let through; one the mod staged itself adds the level to extra
// So below High the game is in charge; from High on the game stays at High and the stages go on above it.
//
// Body controls (game build 1.0.2.1): the method and addresses are those of Kerosene's Body Shape (src/bodyshape.cpp),
// which credits the Modmee Character Editor and the research of KLVS and Z-ROX (GPL-3.0-or-later).
#define NOMINMAX
#ifndef WS_ID
#define WS_ID "heavy-weight"  // the addon's id and its data folder's name; never changed again: settings live there
#endif
#include "kerosene_addon.h"
#include "natives.h"

#include <windows.h>
#include <intrin.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include <array>
#include <atomic>

namespace {

const KeroseneApiV1* g_api = nullptr;
void* C() { return g_api->context; }
void logf(const char* fmt, ...) {
    char b[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (g_api) g_api->log(C(), KEROSENE_LOG_INFO, b);
}
void notifyf(const char* fmt, ...) {
    char b[256];
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (g_api) g_api->notify(C(), b);
}


// ============================================================================================
//  Stages
// ============================================================================================
// ShadesMenu: 17 stages (upstream 14). kNaturalMax is the last one eating and sleeping lead to; the three after it are
// reached by hand only.
constexpr int kStages = 17, kVanillaMax = 3, kNaturalMax = 13;
const char* const kStageName[kStages] = {"Low",      "Medium 1", "Medium 2", "Medium 3", "Chubby 1", "Chubby 2", "Chubby 3",
                                         "Chubby 4", "High 1",   "High 2",   "High 3",   "High 4",   "High 5",   "Max",
                                         "Pro Max",  "Pro Max Ultra", "Pro Max Ultra Whale"};
const char* const kVanillaName[4] = {"Low", "Medium", "High", "Max"};

// ============================================================================================
//  Body controls (same table as Kerosene's Body Shape)
// ============================================================================================
enum Kind { K_SHAPE = 0, K_FAT = 1, K_MUSCLE = 2 };
struct Control { const char* key; uint32_t more, less; int kind; };
const Control kControls[] = {
    {"chest_fat", 0xFBC18785u, 0x47164EB7u, K_FAT},       {"chest_muscle", 0xF8CA1901u, 0, K_MUSCLE},
    {"breast_size", 0x377B0101u, 0x48F90678u, K_SHAPE},   {"breast_height", 0xF9BC636Eu, 0x12B6DD5Fu, K_SHAPE},
    {"breast_spacing", 0xB3E7142Fu, 0x36C800C8u, K_SHAPE}, {"breast_round", 0x8A7D0C78u, 0xB2EFCB7Fu, K_SHAPE},
    {"cleavage", 0xF9DC7B4Cu, 0xC7717EDFu, K_SHAPE},      {"chest_height", 0xA064C82Bu, 0x9B89A2B0u, K_SHAPE},
    {"belly_fat", 0xEFC858C0u, 0x74A5940Eu, K_FAT},       {"belly_muscle", 0x860A629Au, 0, K_MUSCLE},
    {"belly_round", 0xA1AEDE2Au, 0, K_SHAPE},             {"love_handles", 0xB0C81E7Fu, 0x9FFEC641u, K_FAT},
    {"love_handles_muscle", 0x3F088CD7u, 0, K_MUSCLE},    {"hip_fat", 0x0978BF99u, 0x596B89F1u, K_FAT},
    {"hip_muscle", 0xFC1AAED3u, 0, K_MUSCLE},             {"hip_width", 0x6C83D62Bu, 0, K_SHAPE},
    {"hip_height", 0xA64A2B22u, 0xEE16A69Cu, K_SHAPE},    {"butt_fat", 0xB65F7951u, 0x1D70BFC2u, K_FAT},
    {"butt_muscle", 0x2267FEEBu, 0, K_MUSCLE},            {"butt_size", 0x5A502AE2u, 0, K_SHAPE},
    {"thigh_fat", 0x525A6395u, 0x7636CA63u, K_FAT},       {"thigh_muscle", 0x9E37DC2Eu, 0, K_MUSCLE},
    {"calf_fat", 0x4C92B04Au, 0xB3925C52u, K_FAT},        {"calf_muscle", 0x798AA11Fu, 0, K_MUSCLE},
    {"shoulder_fat", 0x6D8264CAu, 0xFB039566u, K_FAT},    {"shoulder_muscle", 0xAB82DA7Bu, 0, K_MUSCLE},
    {"upper_arm_fat", 0xC8A41369u, 0x5A7029E5u, K_FAT},   {"upper_arm_muscle", 0x37657A6Bu, 0, K_MUSCLE},
    {"biceps", 0xC0FD5915u, 0, K_MUSCLE},                 {"triceps", 0xA981E727u, 0, K_MUSCLE},
    {"forearm_fat", 0x7E5F130Bu, 0x49C5AC98u, K_FAT},     {"forearm_muscle", 0x33C4E1EAu, 0, K_MUSCLE},
    {"back_fat", 0x722B3991u, 0xE79422CFu, K_FAT},        {"back_muscle", 0x083E8443u, 0, K_MUSCLE},
    {"neck_fat", 0x334633C1u, 0xEFC4DBFFu, K_FAT},        {"neck_muscle", 0x97D111CFu, 0, K_MUSCLE},
};
constexpr int NC = int(sizeof kControls / sizeof kControls[0]);
constexpr float kCtlMin = -2.f, kCtlMax = 6.f;  // ShadesMenu: upstream -0.5 .. 1.5
// ShadesMenu: body sliders, percent per control (index into kControls) and character, added on top of the stage.
float g_custom[2][NC] = {};

int kindOf(uint32_t id) {
    for (const Control& c : kControls)
        if (c.more == id || (c.less && c.less == id)) return c.kind;
    return -1;
}
bool isOurs(uint32_t id) { return kindOf(id) >= 0; }
float clampCtl(float v) { return std::min(kCtlMax, std::max(kCtlMin, v)); }
float lerp(float a, float b, float t) { return a + (b - a) * t; }

using Vec = std::map<uint32_t, float>;

// How fat a body is: the mean of (more - less) over the fat controls present.
float fatIndex(const Vec& v) {
    float sum = 0;
    int n = 0;
    for (const Control& c : kControls) {
        if (c.kind != K_FAT) continue;
        auto m = v.find(c.more);
        if (m == v.end()) continue;
        float x = m->second;
        auto l = v.find(c.less);
        if (l != v.end()) x -= l->second;
        sum += x, ++n;
    }
    return n ? sum / n : 0.f;
}
Vec fatOnly(const Vec& v) {
    Vec o;
    for (auto& kv : v)
        if (kindOf(kv.first) == K_FAT) o[kv.first] = kv.second;
    return o;
}

// ============================================================================================
//  Files
// ============================================================================================
std::string g_dir;  // our data folder, with a closing backslash

std::map<std::string, std::string> readIni(const std::string& path, bool* ok = nullptr) {
    std::map<std::string, std::string> kv;
    std::ifstream f(path);
    if (ok) *ok = bool(f);
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const size_t e = line.find('=');
        if (e == std::string::npos) continue;
        kv[line.substr(0, e)] = line.substr(e + 1);
    }
    return kv;
}

// The face.* rows of a shape file: how much of each of our own fat shapes of the face, percent (namespace face).
const char* const kFacePart[] = {"cheeks", "jaw", "chin"};
constexpr int NF = 3;
constexpr float kFaceMost = 200.f;
using Face = std::array<float, NF>;

// A Kerosene Body Shape file for one character: the absolute control values it gives, and its deltas (abs - base).
// Of Kerosene's Clothes Fit rows only fit.shoulder_w (centimetres) is used; clothes follow the body by themselves.
// fit.arms_out (degrees) is ours: hanging arms held away from the body.
// fit.hips_gap (centimetres, also below 0): arms pushed softly off the hips, this far at least.
// stats.weight: pounds, for the pause menu's page.
// physics.belly (percent), physics.belly_soft, physics.belly_rest (0-100): how the belly swings.
constexpr float kShoulderMax = 10.f, kArmsOutMax = 30.f, kBellyMax = 150.f;
constexpr float kNoGap = -1000.f;  // (not given: no push)
struct BellyMove { float swing = 0, soft = 50.f, rest = 50.f; };
struct ShapeFile {
    bool ok = false;
    Vec abs, delta;
    float shoulder = 0;  // shoulder width, centimetres
    float armsOut = 0;   // hanging arms turned out, degrees
    float hipsGap = kNoGap;  // the arms are pushed off the hips: the gap kept, centimetres
    BellyMove belly;
    float weight = 0;    // pounds; 0: not given
    Face face{};
};
ShapeFile loadShape(const std::string& file, const char* who) {
    ShapeFile s;
    bool ok = false;
    auto kv = readIni(g_dir + file, &ok);
    if (!ok) {
        logf("shape file missing: %s", file.c_str());
        return s;
    }
    const std::string p = std::string(who) + ".";
    Vec base;
    for (auto& e : kv) {
        if (e.first.compare(0, p.size() + 5, p + "base.") != 0) continue;
        const uint32_t id = uint32_t(strtoul(e.first.c_str() + p.size() + 5, nullptr, 16));
        const float v = strtof(e.second.c_str(), nullptr);
        if (id && std::isfinite(v)) base[id] = clampCtl(v);
    }
    auto baseOf = [&](uint32_t id) { auto it = base.find(id); return it != base.end() ? it->second : 0.f; };
    for (auto& b : base) s.abs[b.first] = b.second;
    for (const Control& c : kControls) {
        auto it = kv.find(p + "body." + c.key);
        const float pct = it != kv.end() ? std::min(150.f, std::max(-100.f, strtof(it->second.c_str(), nullptr))) : 0.f;
        if (pct == 0) continue;
        const float x = pct / 100.f;
        if (c.less) {
            s.abs[c.more] = clampCtl(baseOf(c.more) + std::max(x, 0.f));
            s.abs[c.less] = clampCtl(baseOf(c.less) + std::max(-x, 0.f));
        } else {
            s.abs[c.more] = clampCtl(baseOf(c.more) + x);
        }
    }
    for (auto& a : s.abs) s.delta[a.first] = a.second - baseOf(a.first);
    auto sw = kv.find(p + "fit.shoulder_w");
    if (sw != kv.end()) {
        const float v = strtof(sw->second.c_str(), nullptr);
        s.shoulder = std::isfinite(v) ? std::min(kShoulderMax, std::max(0.f, v)) : 0.f;
    }
    auto ao = kv.find(p + "fit.arms_out");
    if (ao != kv.end()) {
        const float v = strtof(ao->second.c_str(), nullptr);
        s.armsOut = std::isfinite(v) ? std::min(kArmsOutMax, std::max(0.f, v)) : 0.f;
    }
    auto row = [&](const char* key, float& to, float most) {
        auto it = kv.find(p + key);
        if (it == kv.end()) return;
        const float v = strtof(it->second.c_str(), nullptr);
        if (std::isfinite(v)) to = std::min(most, std::max(0.f, v));
    };
    row("stats.weight", s.weight, 2000.f);
    if (auto it = kv.find(p + "fit.hips_gap"); it != kv.end())
        if (const float v = strtof(it->second.c_str(), nullptr); std::isfinite(v)) s.hipsGap = std::min(15.f, std::max(-15.f, v));
    row("physics.belly", s.belly.swing, kBellyMax), row("physics.belly_soft", s.belly.soft, 100.f), row("physics.belly_rest", s.belly.rest, 100.f);
    int faces = 0;
    for (auto& e : kv) {
        if (e.first.compare(0, p.size() + 5, p + "face.") != 0) continue;
        const std::string key = e.first.substr(p.size() + 5);
        int i = 0;
        while (i < NF && key != kFacePart[i]) ++i;
        if (i == NF) continue;  // (0.11.0 had others, of bones the face isn't drawn from)
        const float v = strtof(e.second.c_str(), nullptr);
        s.face[i] = std::isfinite(v) ? std::min(kFaceMost, std::max(-kFaceMost, v)) : 0.f;
        faces += s.face[i] != 0;
    }
    s.ok = !s.abs.empty();
    logf("shape file %s (%s): %d controls, shoulder width %.2f cm, arms out %.1f deg, belly physics %.0f%% (soft %.0f, rest %.0f), weight %.0f lb, %d face rows in use", file.c_str(), who, int(s.abs.size()), s.shoulder, s.armsOut, s.belly.swing, s.belly.soft, s.belly.rest, s.weight, faces);
    return s;
}

enum Who { JASON = 0, LUCIA = 1 };
const char* whoKey(int w) { return w == JASON ? "jason" : "lucia"; }
const char* whoName(int w) { return w == JASON ? "Jason" : "Lucia"; }
ShapeFile g_luciaMed, g_luciaMax, g_jasonMax;

void loadShapes() {
    g_luciaMed = loadShape("lucia_fat_medium.ini", "lucia");
    g_luciaMax = loadShape("lucia_fat_max.ini", "lucia");
    g_jasonMax = loadShape("jason_fat_max.ini", "jason");
}

// Per character state, kept in state.ini.
struct State {
    int vanilla = -1;   // the game's own fat level now: 0..3, -1 not known yet
    int extra = 0;      // stages above (or below) the vanilla level
    Vec ref[4];         // the game's own fat controls at each vanilla level, as seen
};
State g_st[2];
bool g_enabled = true;
void liveInvalidate(double delay);  // the live fitness records are looked for again after this many seconds
bool g_preview = false;
int g_previewStage = 0;
bool g_dirty = false;
extern uintptr_t g_findHint;

void saveState() {
    std::ofstream f(g_dir + "state.ini", std::ios::trunc);
    if (!f) return;
    f << "# Heavy Weight state. vanilla: the game's fat level (0 Low .. 3 Max). extra: stages added on top.\n";
    char hint[40];
    snprintf(hint, sizeof hint, "find.hint=%llX\n", (unsigned long long)g_findHint);
    f << hint;
    for (int w = 0; w < 2; ++w) {
        const State& s = g_st[w];
        f << whoKey(w) << ".vanilla=" << s.vanilla << "\n" << whoKey(w) << ".extra=" << s.extra << "\n";
    }
    g_dirty = false;
}
// The game's own fat controls of both at each of its levels (1.0.2.1, read in game at Low muscle). Up to 0.22 they were
// learned on the way, and a muscular body was taken for the level's.
struct RefRow { uint32_t id; float at[2][4]; };  // Jason, Lucia: Low, Medium, High, Max
const RefRow kRefs[] = {
    {0x0978BF99u, {{0.0f, 0.0f, 0.0f, 0.44f}, {0.25f, 0.4f, 0.45f, 0.55f}}},
    {0x1D70BFC2u, {}},
    {0x334633C1u, {{0.0f, 0.0f, 0.0f, 0.31f}, {0.0f, 0.1f, 0.2f, 0.3f}}},
    {0x47164EB7u, {}},
    {0x49C5AC98u, {}},
    {0x4C92B04Au, {{0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.13f, 0.23f, 0.35f}}},
    {0x525A6395u, {{0.0f, 0.03f, 0.06f, 0.13f}, {0.3f, 0.36f, 0.45f, 0.55f}}},
    {0x596B89F1u, {}},
    {0x5A7029E5u, {{0.09f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}},
    {0x6D8264CAu, {{0.0f, 0.0f, 0.0f, 0.4f}, {0.0f, 0.1f, 0.2f, 0.25f}}},
    {0x722B3991u, {{0.0f, 0.1f, 0.2f, 0.3f}, {0.0f, 0.13f, 0.15f, 0.25f}}},
    {0x74A5940Eu, {}},
    {0x7636CA63u, {{0.14f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}},
    {0x7E5F130Bu, {{0.0f, 0.08f, 0.08f, 0.17f}, {0.0f, 0.1f, 0.2f, 0.25f}}},
    {0x9FFEC641u, {{0.24f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}},
    {0xB0C81E7Fu, {{0.0f, 0.1f, 0.15f, 0.26f}, {0.0f, 0.13f, 0.2f, 0.3f}}},
    {0xB3925C52u, {}},
    {0xB65F7951u, {{0.0f, 0.1f, 0.2f, 0.3f}, {0.3f, 0.46f, 0.5f, 0.6f}}},
    {0xC8A41369u, {{0.0f, 0.2f, 0.5f, 0.7f}, {0.0f, 0.1f, 0.2f, 0.25f}}},
    {0xE79422CFu, {{0.26f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}},
    {0xEFC4DBFFu, {}},
    {0xEFC858C0u, {{0.08f, 0.17f, 0.25f, 0.3f}, {0.1f, 0.2f, 0.3f, 0.4f}}},
    {0xFB039566u, {}},
    {0xFBC18785u, {{0.0f, 0.0f, 0.0f, 0.05f}, {0.0f, 0.06f, 0.12f, 0.24f}}},
};
void loadState() {
    auto kv = readIni(g_dir + "state.ini");
    if (kv.count("find.hint")) g_findHint = uintptr_t(strtoull(kv["find.hint"].c_str(), nullptr, 16));
    for (int w = 0; w < 2; ++w) {
        State& s = g_st[w];
        const std::string p = whoKey(w);
        if (kv.count(p + ".vanilla")) s.vanilla = std::max(-1, std::min(3, atoi(kv[p + ".vanilla"].c_str())));
        if (kv.count(p + ".extra")) s.extra = std::max(-3, std::min(kStages - 1, atoi(kv[p + ".extra"].c_str())));
        for (int r = 0; r < 4; ++r)
            for (const RefRow& row : kRefs) s.ref[r][row.id] = row.at[w][r];
    }
}

int stageOf(int w) {
    const State& s = g_st[w];
    if (s.vanilla < 0) return -1;
    return std::max(0, std::min(kStages - 1, s.vanilla + s.extra));
}

// ============================================================================================
//  The game (build 1.0.2.1)
// ============================================================================================
constexpr uint32_t kGameBuild = 1794606036u, kImageSize = 0x0B06D000u;
constexpr uint32_t kEntityFromId = 0x04D9FA40, kSetParam = 0x04F95310, kResolveRva = 0x0526E340;
constexpr uint32_t kType3 = 0x0ABC3B18, kType1 = 0x099A9FE8, kType2 = 0x0A95DF30;
constexpr uint32_t kBodyDof = 0x2DEEFADD;
constexpr size_t kEcsOff = 0x9C;
constexpr uint32_t kJasonHash = 0x072B3FF4u, kLuciaHash = 0xD058819Fu;
const uint8_t kSigEntity[] = {0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B};
const uint8_t kSigSet[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58};
const uint8_t kSigResolve[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8};

uintptr_t g_base = 0;
int g_gameState = 0;  // 0 not checked, 1 ok, -1 not usable
bool g_fault = false;
std::string g_why;

// Keeps this module in memory for good: for when a thread or a hook can't be got out of it before an Insert reload.
bool g_detaching = false;  // inside DllMain: the module is going, whatever we do
void pinModule(const char* why) {
    if (g_detaching) return;
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&pinModule), &m);
    logf("unload: %s: this copy stays in memory", why);
}
// Threads inside one of our hooks (the unload waits for them).
struct InHook {
    volatile LONG& n;
    explicit InHook(volatile LONG& c) : n(c) { InterlockedIncrement(&n); }
    ~InHook() { InterlockedDecrement(&n); }
};
bool waitOut(volatile LONG& n) {
    for (int i = 0; i < 2000 && n > 0; ++i) Sleep(1);
    Sleep(20);  // the last instructions after the count
    return n <= 0;
}
bool peek(uintptr_t a, void* out, size_t n) {
    __try {
        memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
template <class T> bool rd(uintptr_t a, T& v) { return a > 0x10000 && peek(a, &v, sizeof(T)); }
bool sigOk(uint32_t rva, const uint8_t* b, size_t n) {
    uint8_t now[32] = {};
    return peek(g_base + rva, now, n) && memcmp(now, b, n) == 0;
}

bool gameOk() {
    if (g_gameState) return g_gameState > 0 && !g_fault;
    g_gameState = -1;
    g_base = reinterpret_cast<uintptr_t>(getGameBase());
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !rd(g_base + 0x3C, pe) || pe < 0x40 || pe > 0x1000 || !rd(g_base + pe + 8, stamp) || !rd(g_base + pe + 0x18 + 0x38, size)) {
        g_why = "game image can't be read";
    } else if (stamp != kGameBuild || size != kImageSize) {
        g_why = "needs game build 1.0.2.1";
    } else if (!sigOk(kEntityFromId, kSigEntity, sizeof kSigEntity) || !sigOk(kSetParam, kSigSet, sizeof kSigSet) ||
               !sigOk(kResolveRva, kSigResolve, sizeof kSigResolve)) {
        g_why = "game routines not where 1.0.2.1 has them";
    } else {
        g_gameState = 1;
        logf("bound to game image %llX", (unsigned long long)g_base);
        return true;
    }
    logf("off: %s", g_why.c_str());
    return false;
}

uintptr_t guardedResolve(uint64_t a, uint64_t b) {
    alignas(16) uint64_t ref[2] = {a, b};
    __try {
        return reinterpret_cast<uintptr_t(__fastcall*)(const void*)>(g_base + kResolveRva)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_fault = true;
        return 0;
    }
}
uintptr_t guardedEntity(uint32_t id) {
    __try {
        return reinterpret_cast<uintptr_t (*)(uint32_t)>(g_base + kEntityFromId)(id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_fault = true;
        return 0;
    }
}
thread_local bool t_ours = false;  // inside one of our own setter calls (the setter log skips them)
void* g_setTarget = nullptr;        // what our calls go to: the setter, or its trampoline once it is hooked
bool guardedSetRaw(uintptr_t store, uint32_t id, float v) {
    __try {
        reinterpret_cast<void (*)(uintptr_t, uint32_t, float)>(g_setTarget ? g_setTarget : reinterpret_cast<void*>(g_base + kSetParam))(store, id, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_fault = true;
        return false;
    }
}
bool guardedSet(uintptr_t store, uint32_t id, float v) {
    t_ours = true;
    const bool ok = guardedSetRaw(store, id, v);
    t_ours = false;
    return ok;
}
uintptr_t component(uintptr_t obj, size_t type) {
    for (int k = 0; k < 6; ++k) {
        uint8_t s = 0;
        if (!rd(obj + 0x18 + type * 6 + k, s)) return 0;
        if (s != 0x1E) {
            uintptr_t v = 0;
            return rd(obj + 0xA0 + size_t(s) * 8, v) ? v : 0;
        }
    }
    return 0;
}
uintptr_t storeOf(uintptr_t ped) {
    uint32_t ecs = 0;
    if (!ped || !rd(ped + kEcsOff, ecs) || !ecs) return 0;
    const uintptr_t ent = guardedEntity(ecs);
    uint8_t t3 = 0, t1 = 0, t2 = 0;
    if (!ent || !rd(g_base + kType3, t3) || !rd(g_base + kType1, t1) || !rd(g_base + kType2, t2)) return 0;
    const uintptr_t x = component(ent, t3);
    uintptr_t obj = 0, c = 0, s = 0;
    if (!x || !rd(x + 8, obj) || !obj) return 0;
    const uintptr_t a = component(obj, t1);
    uint8_t i = 0xFF;
    if (!a || !rd(a + 0x18, c) || !c || !rd(c + 0xC0 + t2, i) || i == 0xFF || !rd(c + 0x10 + size_t(i) * 8, s)) return 0;
    return s;
}
// Our body controls in the store, with their values now.
bool readDofs(uintptr_t s, Vec& out) {
    out.clear();
    uintptr_t list = 0, frame = 0;
    uint32_t n = 0;
    if (!s || !rd(s + 0x20, list) || !rd(s + 0x50, n) || n == 0 || n > 50000 || !rd(s + 0x68, frame) || !frame) return false;
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t id = 0, ty = 0;
        uint16_t slot = 0;
        if (!rd(list + k * 12, id) || !rd(list + k * 12 + 4, ty) || !rd(list + k * 12 + 0xA, slot)) break;
        if (ty != kBodyDof || !isOurs(id)) continue;
        float v = 0;
        if (rd(frame + size_t(slot) * 4, v) && std::isfinite(v)) out[id] = v;
    }
    return !out.empty();
}

int whoOf(const Ped& p) {
    const uint32_t ch = uint32_t(PERSCHAR::VI_GET_PERSCHAR_CHARACTER_HASH(p));
    if (ch == kJasonHash) return JASON;
    if (ch == kLuciaHash) return LUCIA;
    for (int w : {JASON, LUCIA}) {
        const Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(w == JASON ? kJasonHash : kLuciaHash);
        if (pc.valid() && PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc) == p) return w;
    }
    return -1;
}


// ============================================================================================
//  What we hold on a ped (the played character, and any twin of it such as the wardrobe's)
// ============================================================================================
struct Hold {
    uintptr_t ped = 0;
    uintptr_t model = 0;        // its model's record (CPed +0x20)
    uintptr_t store = 0;        // its body store, as of the last tick
    Vec own;                    // the game's own value of each of our controls (what it last put there itself)
    Vec written;                // what we wrote and hold
    Vec pristine;               // ShadesMenu: the game's value of each control from before we ever wrote it (for Reset Everything)
    std::set<uint32_t> letGo;   // controls the game keeps setting: left to it
    std::map<uint32_t, std::pair<int, double>> fights;
};
Hold g_main;
std::vector<Hold> g_twins;
// The other one of the two, while in the world beside the played one (a companion, a cutscene): its peds, shaped by its
// own stage. g_model: each character's model record (one fixed place per model for the whole session).
std::vector<Hold> g_others;
uintptr_t g_model[2] = {};
std::vector<Hold> g_parked;  // what was held when the played character changed: the same peds get it back
int g_pedWho = -1;
double g_now = 0;
int g_shownStage[2] = {-2, -2};

Ped g_whoPed;
int g_whoCached = -1;
double g_whoAt = -10;
int playedWho(Ped& me) {
    me = PLAYER::PLAYER_PED_ID();
    if (!me.valid() || !ENTITY::DOES_ENTITY_EXIST(me)) return -1;
    if (me == g_whoPed && g_now - g_whoAt < 2.0) return g_whoCached;
    const int w = whoOf(me);
    if (w != g_whoCached || me != g_whoPed) logf("played ped is %s", w < 0 ? "not Jason or Lucia" : whoName(w));
    g_whoPed = me, g_whoCached = w, g_whoAt = g_now;
    return w;
}

// The game's own values: what's in the store, unless it's what we wrote. True when the game wrote something.
bool syncOwn(Hold& h, const Vec& now) {
    bool gameWrote = false;
    for (auto& kv : now) {
        auto w = h.written.find(kv.first);
        if (w == h.written.end()) {
            auto o = h.own.find(kv.first);
            if (o == h.own.end() || std::fabs(o->second - kv.second) > 1e-5f) gameWrote = true;
            h.own[kv.first] = kv.second;
            h.pristine[kv.first] = kv.second;  // ShadesMenu: not ours at this moment, so the game's
        } else if (std::fabs(w->second - kv.second) > 1e-4f) {
            // ShadesMenu: said once per control, to learn whether the game limits a value we set
            static std::set<uint32_t> said;
            if (said.insert(kv.first).second) logf("control %08X: we set %.3f, the game has %.3f", kv.first, w->second, kv.second);
            h.own[kv.first] = kv.second;
            gameWrote = true;
            auto& f = h.fights[kv.first];
            if (g_now - f.second > 3.0) f = {0, g_now};
            if (++f.first > 45 && !h.letGo.count(kv.first)) {
                h.letGo.insert(kv.first);
                logf("control %08X keeps being set by the game: left to it", kv.first);
            }
        }
    }
    return gameWrote;
}
void restoreHold(Hold& h, uintptr_t store) {
    if (store)
        for (auto& w : h.written) {
            auto o = h.own.find(w.first);
            if (o != h.own.end()) guardedSet(store, w.first, o->second);
        }
    h.written.clear();
}
void applyHold(Hold& h, uintptr_t store, const Vec& now, const Vec& want) {
    for (auto it = h.written.begin(); it != h.written.end();) {
        if (want.count(it->first)) { ++it; continue; }
        auto o = h.own.find(it->first);
        if (o != h.own.end()) guardedSet(store, it->first, o->second);
        it = h.written.erase(it);
    }
    for (auto& w : want) {
        if (h.letGo.count(w.first)) continue;
        auto n = now.find(w.first);
        if (n != now.end() && std::fabs(n->second - w.second) <= 1e-4f) { h.written[w.first] = w.second; continue; }
        if (guardedSet(store, w.first, w.second)) h.written[w.first] = w.second;
    }
}

// The control values for a stage, over the game's own body (own). Empty: leave the game's body as it is.
// love: the share of love handles taken back while a garment asks for it (0..1), of what the stage added.
constexpr uint32_t kLoveHandles = 0xB0C81E7Fu;
Vec targetsStage(int who, int stage, const Vec& own, float love) {
    Vec out;
    const State& s = g_st[who];
    if (stage < 0) return out;
    if (stage <= kVanillaMax) {
        if (stage == s.vanilla) return out;  // the game's own body is that stage
        for (auto& kv : s.ref[stage])
            if (own.count(kv.first)) out[kv.first] = kv.second;
        return out;
    }
    // Where the extended stages start: the vanilla Max body (fat controls as learned; the rest as the game has them now).
    Vec start = own;
    for (auto& kv : s.ref[kVanillaMax])
        if (start.count(kv.first)) start[kv.first] = kv.second;

    // Each point of the path: absolute values for fat and shape controls, deltas on the game's own for muscle.
    auto point = [&](const ShapeFile& f, const Vec& prev, const Vec& prevDelta, Vec& abs, Vec& dl) {
        abs = prev, dl = prevDelta;
        if (!f.ok) return;
        for (auto& kv : f.abs) {
            if (!own.count(kv.first)) continue;
            if (kindOf(kv.first) == K_MUSCLE) dl[kv.first] = f.delta.at(kv.first);
            else abs[kv.first] = kv.second;
        }
    };
    Vec zero;
    Vec a0 = start, d0 = zero, a1, d1, a2, d2;
    float t1 = 0, t2 = 0;
    // ShadesMenu: the stages above Max are Max's body, with what Max added to the game's Max taken 2, 3 and 4 times.
    const float over = stage > kNaturalMax ? float(1 + stage - kNaturalMax) : 1.f;
    stage = std::min(stage, kNaturalMax);
    if (who == LUCIA) {
        point(g_luciaMed, a0, d0, a1, d1);
        point(g_luciaMax, a1, d1, a2, d2);
        if (stage <= 7) t1 = (stage - 3) / 4.f;
        else t1 = 1.f, t2 = (stage - 7) / 6.f;
    } else {
        point(g_jasonMax, a0, d0, a1, d1);
        a2 = a1, d2 = d1;
        t1 = (stage - 3) / 10.f;
    }
    for (auto& kv : own) {
        const uint32_t id = kv.first;
        auto g = [&](const Vec& v, float def) { auto it = v.find(id); return it != v.end() ? it->second : def; };
        float v;
        if (kindOf(id) == K_MUSCLE) {
            const float d = t2 > 0 ? lerp(g(d1, 0), g(d2, 0), t2) : lerp(0.f, g(d1, 0), t1);
            if (d == 0) continue;
            v = kv.second + d;
        } else {
            const float s0 = g(a0, kv.second), s1 = g(a1, s0), s2 = g(a2, s1);
            v = t2 > 0 ? lerp(s1, s2, t2) : lerp(s0, s1, t1);
            if (over > 1.f) v = s0 + (v - s0) * over;
            if (id == kLoveHandles && love > 0 && v > s0) v = lerp(clampCtl(v), s0, std::min(1.f, love));
        }
        v = clampCtl(v);
        if (std::fabs(v - kv.second) > 1e-4f) out[id] = v;
    }
    return out;
}

// ShadesMenu: the stage's values, then the body sliders on top (on the game's own value where the stage sets none).
Vec targets(int who, int stage, const Vec& own, float love = 0) {
    Vec out = targetsStage(who, stage, own, love);
    if (who != JASON && who != LUCIA) return out;
    for (int i = 0; i < NC; ++i) {
        const float x = g_custom[who][i] / 100.f;
        if (x == 0 || !std::isfinite(x)) continue;
        const Control& c = kControls[i];
        auto add = [&](uint32_t id, float d) {
            auto o = own.find(id);
            if (o == own.end() || d == 0) return;
            auto it = out.find(id);
            const float v = clampCtl((it != out.end() ? it->second : o->second) + d);
            if (std::fabs(v - o->second) > 1e-4f) out[id] = v;
            else out.erase(id);
        };
        if (c.less) add(c.more, std::max(x, 0.f)), add(c.less, std::max(-x, 0.f));
        else add(c.more, x);
    }
    return out;
}

// The stage a character shows: Preview is for the played one only.
int shownStage(int w) { return g_preview && w == g_pedWho ? g_previewStage : stageOf(w); }

// A ped seen for the first time (now: its controls) can have our values on it already: it was held before the played
// character changed, or by this mod before an Insert reload. They must not pass for the game's own: muscle deltas would be
// added twice and the vanilla body learned wrong. Taken from what was held, else told by the stage's fat and shape values.
bool adopt(Hold& h, int who, const Vec& now) {
    for (auto it = g_parked.begin(); it != g_parked.end(); ++it)
        if (it->ped == h.ped && it->model == h.model && it->store == h.store) {
            h = *it;
            g_parked.erase(it);
            return !h.written.empty();
        }
    const int stage = stageOf(who);
    // ShadesMenu: a body slider leaves our values on a body at any stage. Shape and muscle sliders can't be told from the
    // game's own values, so the fat controls are the proof (the game's are known for each of its levels).
    std::set<uint32_t> slid;  // shape controls a slider moved
    bool sliders = false;
    for (int i = 0; i < NC; ++i)
        if (g_custom[who][i] != 0) {
            sliders = true;
            if (kControls[i].kind == K_SHAPE) slid.insert(kControls[i].more), slid.insert(kControls[i].less);
        }
    if (stage < 0 || (stage <= kVanillaMax && !sliders) || g_st[who].ref[g_st[who].vanilla].empty()) return false;
    Vec own = now;
    for (auto& kv : g_st[who].ref[g_st[who].vanilla])
        if (own.count(kv.first)) own[kv.first] = kv.second;
    if (stage > kVanillaMax) {
        const ShapeFile& f = who == JASON ? g_jasonMax : stage <= 7 ? g_luciaMed : g_luciaMax;
        for (auto& kv : f.abs)
            if (kindOf(kv.first) == K_SHAPE && own.count(kv.first)) own[kv.first] = kv.second - f.delta.at(kv.first), slid.erase(kv.first);
    }
    const Vec want = targets(who, stage, own);
    int same = 0;
    for (auto& kv : want) {
        if (kindOf(kv.first) == K_MUSCLE || kv.first == kLoveHandles || slid.count(kv.first)) continue;  // (love handles: less under some clothes)
        if (std::fabs(now.at(kv.first) - kv.second) > 1e-3f) return false;
        ++same;
    }
    if (same < (stage > kVanillaMax ? 5 : 1)) return false;
    for (auto& kv : want) {
        if (kindOf(kv.first) == K_MUSCLE || slid.count(kv.first)) own[kv.first] = clampCtl(2 * now.at(kv.first) - kv.second);  // want = now + delta here
        h.written[kv.first] = now.at(kv.first);
    }
    h.pristine = own;
    h.own = own;
    return true;
}

bool recPut(uintptr_t a, uint32_t v);
// What the game's record says the level is, counting a step that waits in it by day: the game itself works its step out in the
// night, so such a one is this mod's, from a save made with 0.14 to 0.22 (they had her dressed anew that way).
int levelOf(const uint32_t* f) {
    if (int32_t(f[3]) == 1 && f[2] < 3) return int(f[2]) + 1;
    if (int32_t(f[3]) == -1 && f[2] == 1) return 0;
    return int(f[2]);
}

// The vanilla level from the game's own fat controls.
bool g_attrHooked = false;
void classify(int who) {
    State& s = g_st[who];
    if (s.vanilla < 0 || g_attrHooked) return;  // (the level comes from the game's report)
    const Vec fat = fatOnly(g_main.own);
    if (fat.empty()) return;
    const float fi = fatIndex(fat);
    int best = -1;
    float bd = 0.02f;
    for (int r = 0; r < 4; ++r)
        if (const float d = std::fabs(fi - fatIndex(s.ref[r])); d <= bd) bd = d, best = r;
    if (best < 0 || best == s.vanilla) return;
    logf("%s: the body is vanilla %s now (was %s)", whoName(who), kVanillaName[best], kVanillaName[s.vanilla]);
    s.vanilla = best;
    g_dirty = true;
}

// ============================================================================================
//  Saves: which slot the game loads and writes (seen from the layer opening the save files)
// ============================================================================================
// Under larp / Vodka a save slot is a folder ...\saves\...\SARC000N~<hash>\v<version>\ with blob "0" (the save) and
// "1" (its header, read for the load menu). Reading blob 0 is a load; creating a file in the folder is a save.
// vodka.exe opens them with kernel32 CreateFileW, so its import of it is pointed here.
using CreateFileWFn = HANDLE(WINAPI*)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
CreateFileWFn g_realCreateFileW = nullptr;
std::vector<void**> g_patched;
volatile LONG g_inHook = 0;
CRITICAL_SECTION g_evLock;
bool g_evLockInit = false;
struct SaveEvent { bool load; int slot; };
std::vector<SaveEvent> g_events;

int slotOf(const wchar_t* path) {
    const wchar_t* s = wcsstr(path, L"\\saves\\");
    if (!s) s = wcsstr(path, L"/saves/");
    if (!s) return -1;
    const wchar_t* c = wcsstr(s, L"SARC");
    if (!c) return -1;
    int n = 0;
    for (int i = 4; i < 8; ++i) {
        if (c[i] < L'0' || c[i] > L'9') return -1;
        n = n * 10 + (c[i] - L'0');
    }
    return n;
}
void noteFile(const wchar_t* path, DWORD access, DWORD disp) {
    const int slot = slotOf(path);
    if (slot < 0) return;
    const wchar_t* leaf = wcsrchr(path, L'\\');
    const wchar_t* leaf2 = wcsrchr(path, L'/');
    if (leaf2 > leaf) leaf = leaf2;
    leaf = leaf ? leaf + 1 : path;
    const bool writing = (access & GENERIC_WRITE) || disp == CREATE_ALWAYS || disp == CREATE_NEW;
    const bool load = !writing && wcscmp(leaf, L"0") == 0;
    if (!writing && !load) return;
    EnterCriticalSection(&g_evLock);
    if (g_events.size() < 64) g_events.push_back({load, slot});
    LeaveCriticalSection(&g_evLock);
}
HANDLE WINAPI hookCreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disp, DWORD flags, HANDLE tmpl) {
    InterlockedIncrement(&g_inHook);
    HANDLE h = g_realCreateFileW(name, access, share, sa, disp, flags, tmpl);
    if (name && h != INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        noteFile(name, access, disp);
        SetLastError(err);
    }
    InterlockedDecrement(&g_inHook);
    return h;
}
bool hookSaves() {
    if (!g_evLockInit) InitializeCriticalSection(&g_evLock), g_evLockInit = true;
    const HMODULE exe = GetModuleHandleW(nullptr);
    void* k32 = reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "CreateFileW"));
    HMODULE kbm = GetModuleHandleW(L"kernelbase.dll");
    void* kb = kbm ? reinterpret_cast<void*>(GetProcAddress(kbm, "CreateFileW")) : nullptr;
    if (!exe || !k32) return false;
    auto* b = reinterpret_cast<uint8_t*>(exe);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(b);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(b + dos->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(b + dir.VirtualAddress); d->Name; ++d)
        for (auto* t = reinterpret_cast<void**>(b + d->FirstThunk); *t; ++t) {
            if (*t != k32 && (!kb || *t != kb)) continue;
            if (!g_realCreateFileW) g_realCreateFileW = reinterpret_cast<CreateFileWFn>(*t);
            DWORD old = 0;
            if (!VirtualProtect(t, sizeof(void*), PAGE_READWRITE, &old)) continue;
            *t = reinterpret_cast<void*>(&hookCreateFileW);
            VirtualProtect(t, sizeof(void*), old, &old);
            g_patched.push_back(t);
        }
    logf("save watch: %d import(s) of CreateFileW in the layer hooked", int(g_patched.size()));
    return !g_patched.empty();
}
void unhookSaves() {
    for (void** t : g_patched) {
        DWORD old = 0;
        if (VirtualProtect(t, sizeof(void*), PAGE_READWRITE, &old)) {
            *t = reinterpret_cast<void*>(g_realCreateFileW);
            VirtualProtect(t, sizeof(void*), old, &old);
        }
    }
    g_patched.clear();
    if (!waitOut(g_inHook)) pinModule("a file call is still inside the save hook");
}

// Each slot's stages: saves.ini, "<slot>.<who>=<vanilla>,<extra>".
std::map<int, std::pair<int, int>> g_slot[2];
int g_loadedSlot = -1;
void loadSlots() {
    auto kv = readIni(g_dir + "saves.ini");
    for (auto& e : kv) {
        int slot = -1;
        char who[16] = "";
        if (sscanf(e.first.c_str(), "%d.%15s", &slot, who) != 2 || slot < 0) continue;
        int v = -1, x = 0;
        if (sscanf(e.second.c_str(), "%d,%d", &v, &x) != 2) continue;
        const int w = strcmp(who, "jason") == 0 ? JASON : strcmp(who, "lucia") == 0 ? LUCIA : -1;
        if (w >= 0) g_slot[w][slot] = {v, x};
    }
}
void saveSlots() {
    std::ofstream f(g_dir + "saves.ini", std::ios::trunc);
    f << "# Heavy Weight per save slot (SARC number): <slot>.<who>=<vanilla level>,<added stages>\n";
    for (int w = 0; w < 2; ++w)
        for (auto& s : g_slot[w]) f << s.first << "." << whoKey(w) << "=" << s.second.first << "," << s.second.second << "\n";
}
// A load is told apart from the load menu: the menu reads every slot's save at once, a load reads one slot's, and
// only a load rebuilds the played ped afterwards. So one slot read alone becomes a candidate, applied when the
// played ped changes within two minutes.
std::set<int> g_burst;
double g_burstAt = -100;
int g_candidate = -1;
double g_candidateAt = -1000;
void applyLoad(int slot) {
    g_loadedSlot = slot;
    for (int w = 0; w < 2; ++w) {
        auto it = g_slot[w].find(slot);
        if (it != g_slot[w].end()) {
            if (it->second.first >= 0) g_st[w].vanilla = it->second.first;
            g_st[w].extra = it->second.second;
        } else {
            g_st[w].extra = 0;  // a save from before the mod: the game's own level
        }
    }
    g_dirty = true;
    g_shownStage[0] = g_shownStage[1] = -2;
    liveInvalidate(8.0);  // the world was rebuilt: new record objects
    logf("save slot %d loaded: Lucia vanilla %d extra %d, Jason vanilla %d extra %d", slot, g_st[LUCIA].vanilla,
         g_st[LUCIA].extra, g_st[JASON].vanilla, g_st[JASON].extra);
}
// Called when the played ped changed: a pending load is applied now.
void loadConfirm() {
    if (g_candidate >= 0 && g_now - g_candidateAt < 120.0) applyLoad(g_candidate);
    g_candidate = -1;
}
void takeSaveEvents() {
    std::vector<SaveEvent> ev;
    EnterCriticalSection(&g_evLock);
    ev.swap(g_events);
    LeaveCriticalSection(&g_evLock);
    static int lastSaved = -1;
    static double lastSavedAt = -100;
    for (const SaveEvent& e : ev) {
        if (e.load) {
            g_burst.insert(e.slot);
            g_burstAt = g_now;
        } else {
            for (int w = 0; w < 2; ++w) g_slot[w][e.slot] = {g_st[w].vanilla, g_st[w].extra};
            saveSlots();
            if (e.slot != lastSaved || g_now - lastSavedAt > 5) {
                logf("save slot %d written: stages kept with it", e.slot);
            }
            lastSaved = e.slot, lastSavedAt = g_now;
        }
    }
    if (!g_burst.empty() && g_now - g_burstAt > 0.75) {
        if (g_burst.size() == 1) {
            g_candidate = *g_burst.begin();
            g_candidateAt = g_now;
            logf("save slot %d read alone: a load if the world reloads", g_candidate);
        }
        g_burst.clear();
    }
}

// ============================================================================================
//  Twins: other peds that show the played character's body (the wardrobe's preview)
// ============================================================================================
constexpr uint32_t kPedPoolRva = 0x0ABB6918;
double g_twinScanAt = 0;
double g_otherAt = 0;  // when the other character's body is next compared with its stage
uint32_t charHashOf(int w) { return w == JASON ? kJasonHash : kLuciaHash; }
int g_poolSeen = 0;
uintptr_t poolObject(uintptr_t arr, uint32_t stride, int idx) { return arr + uintptr_t(idx) * stride; }
// The same body: the same controls, the same values (the game's own), and not a plain one.
bool sameBody(const Vec& a, const Vec& b) {
    if (a.size() < 20 || a.size() != b.size()) return false;
    int nonzero = 0;
    for (auto& kv : a) {
        auto it = b.find(kv.first);
        if (it == b.end() || std::fabs(it->second - kv.second) > 1e-3f) return false;
        if (std::fabs(kv.second) > 0.02f) ++nonzero;
    }
    return nonzero >= 5;
}
// A ped's model record (CPed +0x20, as Kerosene's looks.cpp reads it). Jason's and Lucia's models are theirs alone, so
// a ped with the played character's model is that character: the wardrobe's preview, whatever body it was given. The
// body comparison alone missed it when the game's values on the preview weren't the ones last seen on the played ped.
uintptr_t modelRecord(uintptr_t ped) {
    uintptr_t m = 0;
    return ped && rd(ped + 0x20, m) && m > 0x10000 ? m : 0;
}
// A copy of the played ped made with our values already on it: those aren't the game's own.
bool hasOurBody(const Vec& body) {
    if (g_main.written.size() < 5) return false;
    for (auto& w : g_main.written) {
        auto it = body.find(w.first);
        if (it == body.end() || std::fabs(it->second - w.second) > 1e-3f) return false;
    }
    return true;
}
// The other character's model, from its ped (the game's own list of characters), until it is known.
void learnOther(int w) {
    static double at = 0;
    if (g_model[w] || g_now < at) return;
    at = g_now + 2.0;
    const Entity pc = PERSCHAR::_CREATE_PERSISTENT_CHARACTER(charHashOf(w));
    if (!pc.valid()) return;
    const Ped p = PERSCHAR::_GET_PERSCHAR_PED_INDEX(pc);
    if (!p.valid() || !ENTITY::DOES_ENTITY_EXIST(p)) return;
    g_model[w] = modelRecord(guardedResolve(p.a, p.b));
    if (g_model[w]) logf("%s's model: %llX", whoName(w), (unsigned long long)g_model[w]);
}
void addOther(int w, uintptr_t obj, int slot) {
    for (auto& t : g_others)
        if (t.ped == obj) return;
    Hold h;
    Vec body;
    h.ped = obj, h.model = g_model[w], h.store = storeOf(obj);
    if (!h.store || !readDofs(h.store, body)) return;
    const bool ours = adopt(h, w, body);
    const int stage = stageOf(w);
    logf("%s is here too: ped %llX (pool slot %d), stage %s; the body %s, fat index %.3f", whoName(w), (unsigned long long)obj, slot,
         stage < 0 ? "not known" : kStageName[stage], ours ? "is ours already" : "is the game's", fatIndex(fatOnly(body)));
    g_others.push_back(h);
    g_otherAt = 0;
}
void scanTwins() {
    if (g_now < g_twinScanAt) return;
    g_twinScanAt = g_now + 1.0;
    uintptr_t vt = 0, pool = 0, arr = 0;
    uint32_t stride = 0;
    if (!rd(g_main.ped, vt) || !rd(g_base + kPedPoolRva, pool) || !rd(pool, arr) || !rd(pool + 8, stride)) return;
    if (stride < 0x100 || stride > 0x10000) return;
    const uintptr_t model = modelRecord(g_main.ped);
    // drop twins that are gone (or whose place in the pool another ped took)
    for (auto it = g_twins.begin(); it != g_twins.end();) {
        uintptr_t v = 0;
        if (!rd(it->ped, v) || v != vt || modelRecord(it->ped) != it->model || !storeOf(it->ped)) {
            logf("twin %llX gone", (unsigned long long)it->ped);
            it = g_twins.erase(it);
        } else {
            ++it;
        }
    }
    const int other = 1 - g_pedWho;
    learnOther(other);
    int peds = 0;
    for (int i = 0; i < 4096; ++i) {
        const uintptr_t obj = poolObject(arr, stride, i);
        uintptr_t v = 0;
        if (!rd(obj, v)) break;
        if (v != vt) continue;
        ++peds;
        if (obj == g_main.ped) continue;
        if (g_model[other] && g_model[other] != model && modelRecord(obj) == g_model[other]) {
            addOther(other, obj, i);
            continue;
        }
        bool known = false;
        for (auto& t : g_twins) known = known || t.ped == obj;
        if (known) continue;
        Vec body;
        const uintptr_t m = modelRecord(obj);
        const bool byModel = model && m == model;
        if (!readDofs(storeOf(obj), body)) continue;
        const bool same = sameBody(g_main.own, body), ours = byModel && hasOurBody(body);
        if (!byModel && !same) continue;
        Hold h;
        h.ped = obj;
        h.model = m;
        if (ours) h.own = g_main.own, h.written = g_main.written;
        g_twins.push_back(h);
        logf("twin of %s found: ped %llX (pool slot %d, by %s; its body %s, fat index %.3f, the played ped's %.3f)", whoName(g_pedWho),
             (unsigned long long)obj, i, byModel ? "model" : "body", ours ? "is ours already" : same ? "is the game's" : "differs",
             fatIndex(fatOnly(body)), fatIndex(fatOnly(g_main.own)));
    }
    if (peds != g_poolSeen) g_poolSeen = peds;
}
// For the log: every ped in the pool with body controls that could be a copy of the played one (Tools page).
// ---- fitness record (the fitness script's per-character data) ------------------------------------
// From the decrypted saves (ScriptSaveBlocks[15], 2026-12-10): per character {character hash, fat level, fat level,
// 0, float progress, 0, 0, 0, 0, int, int, int, int 0-100, time, bool}. The script keeps it in memory; it is found by
// the character hash followed by the level twice, in 8-byte slots (script values) or 4-byte fields.
// a = S+4 (the body-type id; S+0 is the character hash), fat level at a+stride. live: a script object field points at
// it (the character object's field 72 holds the record object; script 000069 class 1149 methods 10/11 read/write S+4).
struct FitHit { uintptr_t a; int stride; uint32_t who; bool live = false; };
std::vector<FitHit> g_fit;
// Pattern (the save's field order, 4-byte fields as the live meal log uses): [level, level, 0, progress (float),
// 0, 0, 0, 0, a, b, c, meter 0..100, time]; or the same in 8-byte slots. FitHit.a points at the first level.
uint32_t g_fitTimeLo = 1500000000u, g_fitTimeHi = 1700000000u;  // the record's time must fall here (set from the game clock)
int g_fitWant = -1;                                              // the level the record must hold (-1: any)
size_t scanFit(const uint32_t* p, size_t n, FitHit* out, size_t cap) {
    size_t k = 0;
    const uint32_t lo = g_fitTimeLo, hi = g_fitTimeHi;
    const int want = g_fitWant;
    auto isTime = [lo, hi](uint32_t t) { return t >= lo && t <= hi; };
    auto okFloat = [](uint32_t u) {
        float f;
        memcpy(&f, &u, 4);
        return u == 0 || (std::isfinite(f) && f > -1000.f && f < 1000.f);
    };
    __try {
        for (size_t i = 1; i + 28 < n && k < cap; ++i) {
            // 4-byte fields after the character id: S+4 body-type id (muscle*4 + fat, 16+ enhanced), S+8 fat level,
            // S+12 pending change -1/0/+1, S+16 float, S+20 muscle level (script 000069 func_257bea), S+24..+32 counters (not
            // always 0: Jason's +32 was 1, and his record was never found for it)
            const uint32_t id = p[i], F = p[i + 1], pend = p[i + 2], M = p[i + 4];
            if ((p[i - 1] == kLuciaHash || p[i - 1] == kJasonHash) && F <= 3 && M <= 4 && id <= 20 && (id == M * 4 + F || id >= 16) &&
                (want < 0 || F == uint32_t(want)) && (pend == 0 || pend == 1 || pend == 0xFFFFFFFFu) && okFloat(p[i + 3]) &&
                p[i + 5] < 100000 && p[i + 6] < 100000 && p[i + 7] < 1000 && p[i + 8] < 1000 && p[i + 9] < 1000 && p[i + 10] < 1000 && p[i + 11] <= 100 &&
                isTime(p[i + 12])) {
                out[k++] = {uintptr_t(p + i), 4, p[i - 1]};
                continue;
            }
            const uint32_t L = p[i];
            if (L > 3 || p[i + 1] != L || (want >= 0 && L != uint32_t(want))) continue;
            // 8-byte slots (not seen in game; kept off unless the id is there too)
            if (i >= 2 && (p[i - 2] == kLuciaHash || p[i - 2] == kJasonHash) && ((uintptr_t(p + i)) & 7) == 0 && p[i + 1] == 0 && p[i + 2] == L && p[i + 3] == 0 && p[i + 4] == 0 && p[i + 5] == 0 &&
                okFloat(p[i + 6]) && p[i + 8] == 0 && p[i + 10] == 0 && p[i + 12] == 0 && p[i + 14] == 0 && p[i + 22] <= 100 && isTime(p[i + 24]))
                out[k++] = {uintptr_t(p + i), 8, p[i - 2]};
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return k;
}
// qwords in p[0..n) equal to one of tv: where (at) and which (ti)
size_t scanPtrs(const uint64_t* q, size_t n, const uintptr_t* tv, size_t tn, uintptr_t* at, size_t* ti, size_t cap) {
    size_t k = 0;
    __try {
        for (size_t i = 0; i < n && k < cap; ++i) {
            const uint64_t v = q[i];
            if (v < 0x10000 || v > 0x7FFFFFFFFFFFull) continue;
            for (size_t t = 0; t < tn; ++t)
                if (v == tv[t]) { at[k] = uintptr_t(q + i), ti[k] = t, ++k; break; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return k;
}
// ---- the live fitness record: the game's own level, held at High ------------------------------------------------
// S: the record (S+0 character hash, +4 body-type id, +8 fat level, +12 pending -1/0/+1, +20 muscle level), the
// fields of a script object whose 8-byte header is at S-8; the character object's field 72 points at S-8. Found by a
// background scan (finder + pointer check) after the start and after every load; checked every second.
constexpr int kHigh = 2;
constexpr uint32_t kFatLevelStat = 0x9C0E774Cu;  // the fitness script's fat level report (0..3)
struct LiveRec { volatile uintptr_t S = 0; uint64_t header = 0; };
LiveRec g_rec[2];
bool g_convert[2] = {false, false};   // a Max -> High step staged by the mod (saves from before 0.5)
double g_findAt = 4.0;                // when to look next (g_now)
volatile LONG g_findBusy = 0, g_findDone = 0, g_findStop = 0;
HANDLE g_findThread = nullptr;
struct FindOut { uintptr_t S[2]; uint64_t header[2]; size_t hits; DWORD ms; bool byHint; } g_findOut;
// The script heap a record was last found in is looked through first (kept in state.ini): a fraction of a second against
// many for the whole process, which is only searched when that finds nothing.
uintptr_t g_findHint = 0;  // (declared extern above)
constexpr uintptr_t kNear = 256u << 20;
int g_findWho = -1;                   // whose record is wanted: the played character's
int g_findFails = 0;

int ownerWho(uint32_t ch) { return ch == 0xB3634B85u ? LUCIA : ch == 0x25350E5Cu ? JASON : -1; }
bool recRead(uintptr_t S, uint32_t* f, int n, uint64_t* header) {
    __try {
        for (int i = 0; i < n; ++i) f[i] = reinterpret_cast<const volatile uint32_t*>(S)[i];
        if (header) *header = *reinterpret_cast<const volatile uint64_t*>(S - 8);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool recPut(uintptr_t a, uint32_t v) {
    __try {
        *reinterpret_cast<volatile uint32_t*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// The record of w as it should look (body id not checked: the nightly update sets the level before the id).
bool recOk(int w, uint32_t* f) {
    const uintptr_t S = g_rec[w].S;
    uint64_t h = 0;
    if (!S || !recRead(S, f, 6, &h)) return false;
    const uint32_t pend = f[3];
    return h == g_rec[w].header && f[0] == charHashOf(w) && f[2] <= 3 && f[5] <= 4 && f[1] <= 20 &&
           (pend == 0 || pend == 1 || pend == 0xFFFFFFFFu);
}

// The scans go in pieces: a memory region can be gigabytes, and an unload has to wait for this thread (a scan that only
// looked at g_findStop between regions outlived the 10 s wait, and the module was unloaded under it).
constexpr size_t kPiece = 8u << 20;
void findIn(uintptr_t lo, uintptr_t hi, FindOut& out) {
    std::vector<FitHit> hits, buf(256);
    uintptr_t a = lo;
    MEMORY_BASIC_INFORMATION mi{};
    while (!g_findStop && a < hi && VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi) && hits.size() < 64) {
        const uintptr_t end = uintptr_t(mi.BaseAddress) + mi.RegionSize, base = std::max(uintptr_t(mi.BaseAddress), lo), size = std::min(end, hi) - base;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE))) {
            constexpr size_t kOver = 64 * 4;  // a record across two pieces: found in the first (it looks 28 fields ahead, 2 back)
            for (size_t o = 0; o < size && !g_findStop; o += kPiece) {
                const size_t from = o ? o - 8 : 0, to = std::min(size, o + kPiece + kOver);
                const size_t got = scanFit(reinterpret_cast<const uint32_t*>(base + from), (to - from) / 4, buf.data(), buf.size());
                for (size_t i = 0; i < got; ++i) {
                    bool dup = buf[i].stride != 4;
                    for (size_t j = hits.size(); j-- > 0 && !dup;) dup = hits[j].a == buf[i].a;
                    if (!dup) hits.push_back(buf[i]);
                }
            }
        }
        if (end <= a) break;
        a = end;
    }
    out.hits = hits.size();
    std::vector<uintptr_t> tv;
    for (auto& h : hits) tv.push_back(h.a - 4 - 8);  // S-8: where the character object's field 72 points
    a = lo;
    while (!g_findStop && !tv.empty() && a < hi && VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi)) {
        const uintptr_t end = uintptr_t(mi.BaseAddress) + mi.RegionSize, base = std::max(uintptr_t(mi.BaseAddress), lo), size = std::min(end, hi) - base;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) && !(mi.Protect & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE))) {
            for (size_t o = 0; o < size && !g_findStop; o += kPiece) {
            uintptr_t at[64];
            size_t ti[64];
            const size_t got = scanPtrs(reinterpret_cast<const uint64_t*>(base + o), std::min(kPiece, size - o) / 8, tv.data(), tv.size(), at, ti, 64);
            for (size_t j = 0; j < got; ++j) {
                const FitHit& h = hits[ti[j]];
                uint32_t c1 = 0, c2 = 0;
                peek(at[j] - 68, &c1, 4);
                peek(at[j] - 76, &c2, 4);
                if (c1 != h.who && c2 != h.who) continue;
                const int w = h.who == kJasonHash ? JASON : LUCIA;
                out.S[w] = h.a - 4;
                peek(out.S[w] - 8, &out.header[w], 8);
            }
            }
        }
        if (end <= a) break;
        a = end;
    }
}
DWORD findWork() {
    const DWORD t0 = GetTickCount();
    const int who = g_findWho;
    const uintptr_t hint = g_findHint & ~uintptr_t(0xFFFF);
    FindOut out{};
    if (hint > kNear) findIn(hint - kNear, hint + kNear, out), out.byHint = true;
    if (!g_findStop && (who < 0 || !out.S[who])) {
        out = FindOut{};
        findIn(0x10000, UINTPTR_MAX, out);
    }
    out.ms = GetTickCount() - t0;
    if (!g_findStop) {
        g_findOut = out;
        InterlockedExchange(&g_findDone, 1);
    }
    InterlockedExchange(&g_findBusy, 0);
    return 0;
}
// The thread begins in a few bytes of their own page (never freed), not in this module: an unload can come between its
// making and its first instruction, and it can't be waited for then (it waits for the loader's lock, which the unload
// holds) nor be killed (it may hold locks of the system's own: a process hung on that in a test). state: 1 made, 2 running
// our code, 0 out of it, 3 called off before it began. The bytes: if state goes 1 -> 2, call fn.
struct Launch { volatile LONG state; LONG pad; void* fn; uint8_t code[48]; };
Launch* g_launch = nullptr;
void __fastcall findRun(void*) {
    Launch* l = g_launch;
    findWork();
    InterlockedExchange(&l->state, 0);
}
bool findRunning() { return g_launch && (g_launch->state == 1 || g_launch->state == 2); }
__declspec(noinline) void findLaunch() {
    if (!g_launch) {
        auto* l = static_cast<Launch*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!l) return;
        l->fn = reinterpret_cast<void*>(&findRun);
        // sub rsp,28h; mov r10,l; mov eax,1; mov edx,2; lock cmpxchg [r10],edx; jne out; xor ecx,ecx; call [r10+8];
        // out: xor eax,eax; add rsp,28h; ret
        const uint8_t a[] = {0x48, 0x83, 0xEC, 0x28, 0x49, 0xBA}, b[] = {0xB8, 1, 0, 0, 0, 0xBA, 2, 0, 0, 0, 0xF0, 0x41, 0x0F, 0xB1, 0x12, 0x75, 0x06, 0x31, 0xC9,
                             0x41, 0xFF, 0x52, 0x08, 0x31, 0xC0, 0x48, 0x83, 0xC4, 0x28, 0xC3};
        memcpy(l->code, a, sizeof a), memcpy(l->code + sizeof a, &l, 8), memcpy(l->code + sizeof a + 8, b, sizeof b);
        FlushInstructionCache(GetCurrentProcess(), l, sizeof *l);
        g_launch = l;
    }
    InterlockedExchange(&g_findBusy, 1);
    InterlockedExchange(&g_launch->state, 1);
    g_findThread = CreateThread(nullptr, 0, reinterpret_cast<LPTHREAD_START_ROUTINE>(reinterpret_cast<uintptr_t>(g_launch->code)), nullptr, 0, nullptr);
    if (!g_findThread) InterlockedExchange(&g_launch->state, 0), InterlockedExchange(&g_findBusy, 0);
}
void liveInvalidate(double delay) {
    g_rec[0].S = g_rec[1].S = 0;
    g_convert[0] = g_convert[1] = false;
    g_findFails = 0;
    g_findAt = g_now + delay;
}
void liveStartFind() {
    if (g_findBusy || findRunning()) return;
    const int now = CLOCK::VI_GET_CLOCK_EPOCH_SECONDS();  // the record's time must be near the game clock
    if (now < 1000000000) return;
    g_fitTimeLo = uint32_t(now) - 60u * 86400u;
    g_fitTimeHi = uint32_t(now) + 86400u;
    g_fitWant = -1;
    if (g_findThread) CloseHandle(g_findThread), g_findThread = nullptr;
    findLaunch();
}
void liveStopFind() {
    InterlockedExchange(&g_findStop, 1);
    if (g_launch) {
        if (InterlockedCompareExchange(&g_launch->state, 3, 1) == 1) g_launch = nullptr;  // it hasn't begun and won't: the page is left to it
        for (int i = 0; g_launch && i < 5000 && g_launch->state == 2; ++i) Sleep(1);
        if (g_launch && g_launch->state == 2) pinModule("the record search didn't stop");
        Sleep(20);  // its last instructions here
    }
    if (g_findThread) CloseHandle(g_findThread), g_findThread = nullptr;
    g_findBusy = g_findDone = 0;
    InterlockedExchange(&g_findStop, 0);  // switched on again, it looks again
}

// The nightly report (the script's thread, inside its update): value = the level the script just set (S+8 after
// S+8 += S+12). Returns the level to report; the script reads S+8 again for the body, so a level put back holds.
struct HoldEv { int who, delta, from, to; bool conv; };
HoldEv g_holdRing[16];
volatile LONG g_holdHead = 0;
LONG g_holdTail = 0;
int32_t holdReport(uint32_t ch, int32_t value) {
    if (!g_enabled) return value;
    const int w = ownerWho(ch);
    if (w < 0) return value;
    uint32_t f[6];
    if (!recOk(w, f) || int32_t(f[2]) != value) return value;
    const int pend = int32_t(f[3]);
    if (pend != 1 && pend != -1) return value;  // not the nightly step (a load, a menu): as it is
    const int prev = value - pend, extra = g_st[w].extra;
    HoldEv e{w, 0, prev, value, false};
    bool hold = false;
    if (pend == 1 && prev == kHigh) {
        hold = true;  // High -> Max: one stage up instead, the game stays at High
        e.delta = kHigh + extra < kNaturalMax ? 1 : 0;  // ShadesMenu: nights stop at Max
    } else if (pend == -1 && prev == kVanillaMax) {
        e.conv = g_convert[w];  // Max -> High: through (a step the mod staged keeps the stage)
        g_convert[w] = false;
    } else if (pend == -1 && extra > 0) {
        hold = true;  // a loss takes an added stage first
        e.delta = -1;
    }
    if (hold) {
        if (!recPut(g_rec[w].S + 8, uint32_t(prev))) return value;
        e.to = prev;
        value = prev;
    }
    if (hold || e.conv) {
        const LONG at = InterlockedIncrement(&g_holdHead) - 1;
        if (at - g_holdTail < 16) g_holdRing[uint32_t(at) % 16] = e;
    }
    return value;
}

// Every tick: results of the background scan, the records checked, the level read, old saves at Max converted.
void liveTick(int who) {
    while (g_holdTail < g_holdHead) {
        const HoldEv e = g_holdRing[uint32_t(g_holdTail++) % 16];
        State& st = g_st[e.who];
        if (e.conv) {
            ++st.extra;
            logf("%s: Max -> High staged by the mod: extra %d (stage kept)", whoName(e.who), st.extra);
        } else {
            st.extra += e.delta;
            logf("%s: the game went %s -> %s at night: held at %s, extra %+d -> %d", whoName(e.who), kVanillaName[e.from],
                 kVanillaName[e.from + (e.delta >= 0 ? 1 : -1)], kVanillaName[e.to], e.delta, st.extra);
        }
        st.vanilla = e.to;
        g_dirty = true;
    }
    if (g_findDone) {
        InterlockedExchange(&g_findDone, 0);
        const FindOut& o = g_findOut;
        for (int w = 0; w < 2; ++w)
            if (o.S[w]) g_rec[w].S = o.S[w], g_rec[w].header = o.header[w];
        logf("fitness records: Lucia %s, Jason %s (%zu candidates, %.1f s, %s)", o.S[LUCIA] ? "found" : "not found",
             o.S[JASON] ? "found" : "not found", o.hits, o.ms / 1000.0, o.byHint ? "where it was last time" : "all memory searched");
        const int w = g_findWho;
        if (w >= 0 && g_rec[w].S) {
            if (g_findHint != g_rec[w].S) g_findHint = g_rec[w].S, g_dirty = true;
            g_findFails = 0;
        } else {  // not there (yet): less and less often
            static const double kAgain[] = {30, 60, 120, 300, 600};
            g_findAt = g_now + kAgain[std::min(g_findFails++, 4)];
        }
    }
    if (who < 0) return;
    static double checkAt = 0;
    if (g_now < checkAt) return;
    checkAt = g_now + 1.0;
    bool missing = false;
    for (int w = 0; w < 2; ++w) {
        uint32_t f[6];
        if (!g_rec[w].S) { missing = missing || w == who; continue; }
        if (!recOk(w, f)) {
            logf("%s: fitness record gone (a load?): looking again", whoName(w));
            g_rec[w].S = 0;
            if (w == who) missing = true, g_findFails = 0;
            continue;
        }
        State& st = g_st[w];
        const int lv = levelOf(f);
        if (f[3] != 0 && !g_convert[w] && f[1] < 16 && recPut(g_rec[w].S + 12, 0) && recPut(g_rec[w].S + 8, uint32_t(lv)) && recPut(g_rec[w].S + 4, f[5] * 4 + uint32_t(lv)))
            logf("%s: a step left waiting in the save taken back (level %s)", whoName(w), kVanillaName[lv]), f[3] = 0, f[2] = uint32_t(lv);
        if (st.vanilla != lv) {
            logf("%s: the game's fat level is %s (was %s here)", whoName(w), kVanillaName[lv], st.vanilla < 0 ? "?" : kVanillaName[st.vanilla]);
            st.vanilla = lv;
            g_dirty = true;
        }
        // a save from before 0.5 at Max: one step down staged for the night, its level kept as an added stage
        if (g_enabled && f[2] == uint32_t(kVanillaMax) && f[3] == 0 && !g_convert[w] && recPut(g_rec[w].S + 12, 0xFFFFFFFFu)) {
            g_convert[w] = true;
            logf("%s: at the game's Max: a step down to High is staged for the next night (the stage stays)", whoName(w));
        }
    }
    // One search per load or change of character; the other one's record is found when it is played.
    if (missing && who != g_findWho) g_findFails = 0, g_findAt = std::min(g_findAt, g_now + 4.0);
    if (missing && !g_findBusy && !findRunning() && g_now >= g_findAt) {
        g_findWho = who;
        g_findAt = g_now + 60.0;
        liveStartFind();
    }
}
void txtLive(void*, char* o, uint32_t n) {
    std::string t;
    for (int w : {LUCIA, JASON}) {
        uint32_t f[6];
        t += whoName(w);
        if (g_rec[w].S && recOk(w, f)) {
            const int p = int32_t(f[3]);
            t += std::string(": ") + kVanillaName[levelOf(f)] + (p > 0 ? " (+1 tonight)" : p < 0 ? " (-1 tonight)" : "");
        } else {
            t += g_findBusy ? ": looking" : ": not found";
        }
        if (w == LUCIA) t += ", ";
    }
    snprintf(o, n, "%s", t.c_str());
}

// ---- the fitness script's level report ---------------------------------------------------------------------------
// STATS::_STAT_HUMAN_ATTRIBUTE_CHANGED(owner, attribute, value): its handler calls game+0447CC90, a 5-byte jump to
// game+03336210 followed by int3 padding (1.0.2.1). The thunk is pointed at hookAttr, which calls 03336210 itself with
// the same arguments (the level possibly put back, see holdReport).
constexpr uint32_t kAttrThunk = 0x0447CC90, kAttrTarget = 0x03336210;
struct AttrRec { uint32_t ch; int32_t value; };
AttrRec g_attrRing[64];
volatile LONG g_attrHead = 0;
LONG g_attrTail = 0;
uint8_t g_attrOrig[16];
volatile LONG g_inAttr = 0, g_inSet = 0;
void __fastcall hookAttr(uint32_t ch, uint32_t attr, int32_t value, uint64_t r9) {
    InHook in(g_inAttr);
    if (attr == kFatLevelStat) {
        value = holdReport(ch, value);
        const LONG at = InterlockedIncrement(&g_attrHead) - 1;
        if (at - g_attrTail < 64) g_attrRing[uint32_t(at) % 64] = {ch, value};
    }
    reinterpret_cast<void(__fastcall*)(uint32_t, uint32_t, int32_t, uint64_t)>(g_base + kAttrTarget)(ch, attr, value, r9);
}
bool patchQuiet(uint8_t* at, const uint8_t* bytes, size_t n);
bool hookAttrThunk() {
    if (g_attrHooked) return true;
    uint8_t* t = reinterpret_cast<uint8_t*>(g_base + kAttrThunk);
    uint8_t cur[16];
    if (!peek(uintptr_t(t), cur, 16)) return false;
    int32_t rel = 0;  // E9 rel32 to 03336210, then 11 bytes of int3
    memcpy(&rel, cur + 1, 4);
    if (cur[0] != 0xE9 || uintptr_t(t + 5 + rel) != g_base + kAttrTarget) return false;
    for (int i = 5; i < 16; ++i) if (cur[i] != 0xCC) return false;
    memcpy(g_attrOrig, cur, 16);
    uint8_t patch[16] = {0xFF, 0x25, 0, 0, 0, 0};  // jmp [hookAttr]
    const uintptr_t to = reinterpret_cast<uintptr_t>(&hookAttr);
    memcpy(patch + 6, &to, 8);
    patch[14] = patch[15] = 0xCC;
    for (int tries = 0; tries < 5; ++tries)
        if (patchQuiet(t, patch, 16)) return g_attrHooked = true;
    return false;
}
void unhookAttrThunk() {
    if (!g_attrHooked) return;
    for (int tries = 0; tries < 200; ++tries)
        if (patchQuiet(reinterpret_cast<uint8_t*>(g_base + kAttrThunk), g_attrOrig, 16)) { g_attrHooked = false; break; }
    if (g_attrHooked || !waitOut(g_inAttr)) pinModule("the level report hook is still in use");
}
// The level each report gives (already put back where held): the game's own level of that character.
void drainAttr() {
    const LONG head = g_attrHead;
    while (g_attrTail < head) {
        if (head - g_attrTail > 64) { g_attrTail = head - 64; continue; }
        const AttrRec r = g_attrRing[uint32_t(g_attrTail++) % 64];
        const int owner = ownerWho(r.ch);
        if (owner < 0 || r.value < 0 || r.value > kVanillaMax) continue;
        State& st = g_st[owner];
        if (st.vanilla == r.value) continue;
        logf("%s: the game reports fat level %s (was %s here)", whoName(owner), kVanillaName[r.value], st.vanilla < 0 ? "?" : kVanillaName[st.vanilla]);
        st.vanilla = r.value;
        g_dirty = true;
    }
}

// ---- the pause menu's "Jason & Lucia" page ----
// Its two are peds of the game's pool like any other, with the two's own models, made when the menu opens and given the
// game's plain bodies. The tick (the game's scripts) stands still then, so they are found and shaped on the threads posing
// skeletons, which go on. Nothing of the game is called from there: plain reads and the values' floats.
std::atomic<ULONGLONG> g_tickMs{0};  // when the tick last ran
std::atomic<bool> g_menuBusy{false};
std::atomic<int> g_menuSeen{0};      // for the log
std::vector<Hold> g_menuPeds;        // only with g_menuBusy taken, or by the tick
uintptr_t entityQuiet(uint32_t id) {  // what kEntityFromId does, by reading alone
    const uintptr_t p = g_base + 0x4D9FA6C + 98695492 + size_t((id >> 17) & 31) * 568;
    uint32_t n = 0;
    uint8_t slot = 0xFF;
    uintptr_t index = 0, cols = 0, at = 0, size = 0, out = 0;
    uint16_t ix = 0xFFFF;
    if (!rd(p + 20, n) || !n || !rd(p + 56, slot)) return 0;
    if (slot == 0xFF || !rd(p + 32, index) || !rd(index + 2 * (size_t(n) * (id & 0x1FFFF) + slot), ix) || ix == 0xFFFF) return 0;
    if (!rd(p + 48, cols) || !rd(cols + size_t(slot) * 16, at) || !rd(cols + size_t(slot) * 16 + 8, size)) return 0;
    return rd(size_t(ix) * size + at + 48, out) ? out : 0;
}
uintptr_t storeFrom(uintptr_t ent) {
    uint8_t t3 = 0, t1 = 0, t2 = 0;
    if (!ent || !rd(g_base + kType3, t3) || !rd(g_base + kType1, t1) || !rd(g_base + kType2, t2)) return 0;
    const uintptr_t x = component(ent, t3);
    uintptr_t obj = 0, c = 0, s = 0;
    if (!x || !rd(x + 8, obj) || !obj) return 0;
    const uintptr_t a = component(obj, t1);
    uint8_t i = 0xFF;
    if (!a || !rd(a + 0x18, c) || !c || !rd(c + 0xC0 + t2, i) || i == 0xFF || !rd(c + 0x10 + size_t(i) * 8, s)) return 0;
    return s;
}
uintptr_t storeQuiet(uintptr_t ped) {
    uint32_t ecs = 0;
    return ped && rd(ped + kEcsOff, ecs) && ecs ? storeFrom(entityQuiet(ecs)) : 0;
}
bool poke(uintptr_t a, float v) {
    __try {
        *reinterpret_cast<volatile float*>(a) = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
// Values straight into the store, where they differ.
void putDofs(Hold& h, const Vec& want) {
    uintptr_t list = 0, frame = 0;
    uint32_t n = 0;
    if (!rd(h.store + 0x20, list) || !rd(h.store + 0x50, n) || n == 0 || n > 50000 || !rd(h.store + 0x68, frame) || !frame) return;
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t id = 0, ty = 0;
        uint16_t slot = 0;
        if (!rd(list + k * 12, id) || !rd(list + k * 12 + 4, ty) || !rd(list + k * 12 + 0xA, slot)) return;
        if (ty != kBodyDof || h.letGo.count(id)) continue;
        auto w = want.find(id);
        float now = 0;
        if (w == want.end() || !rd(frame + size_t(slot) * 4, now) || !std::isfinite(now)) continue;
        if (std::fabs(now - w->second) <= 1e-4f || poke(frame + size_t(slot) * 4, w->second)) h.written[id] = w->second;
    }
}
bool tickStale() { return GetTickCount64() - g_tickMs.load() > 500; }
void menuWork() {
    static std::vector<std::pair<uintptr_t, uintptr_t>> last;  // ped and store, the pass before
    uintptr_t vt = 0, pool = 0, arr = 0;
    uint32_t stride = 0;
    if (!g_main.ped || !rd(g_base + kPedPoolRva, pool) || !rd(pool, arr) || !rd(pool + 8, stride) || stride < 0x100 || stride > 0x10000) return;
    if (!rd(g_main.ped, vt) || vt < g_base || vt >= g_base + kImageSize) return;
    auto held = [](uintptr_t ped) {
        if (ped == g_main.ped) return true;
        for (auto* l : {&g_twins, &g_others})
            for (auto& t : *l)
                if (t.ped == ped) return true;
        return false;
    };
    std::vector<std::pair<uintptr_t, uintptr_t>> now;
    for (int i = 0; i < 4096; ++i) {
        const uintptr_t ped = poolObject(arr, stride, i);
        uintptr_t v = 0;
        if (!rd(ped, v)) break;
        const uintptr_t m = v == vt ? modelRecord(ped) : 0;
        const int w = !m ? -1 : m == g_model[JASON] ? JASON : m == g_model[LUCIA] ? LUCIA : -1;
        if (w < 0 || held(ped)) continue;
        const uintptr_t store = storeQuiet(ped);
        if (!store) continue;
        now.push_back({ped, store});
        if (std::find(last.begin(), last.end(), now.back()) == last.end()) continue;  // there for a moment at least
        Vec body;
        if (!readDofs(store, body) || body.size() < 20) continue;
        Hold* h = nullptr;
        for (auto& t : g_menuPeds)
            if (t.ped == ped) h = &t;
        if (!h || h->store != store) {
            if (!h) g_menuPeds.push_back(Hold{}), h = &g_menuPeds.back(), g_menuSeen.fetch_add(1);
            *h = Hold{};
            h->ped = ped, h->model = m, h->store = store;
        }
        syncOwn(*h, body);
        const int stage = stageOf(w);
        if (const Vec want = targets(w, stage, h->own); stage > kVanillaMax || !want.empty()) putDofs(*h, want);  // ShadesMenu: sliders too
    }
    last.swap(now);
}
void menuTick() {  // from the posing threads, every pose
    if (!tickStale() || !g_enabled || g_gameState <= 0 || g_fault) return;
    static std::atomic<ULONGLONG> next{0};
    const ULONGLONG t = GetTickCount64();
    if (t < next.load(std::memory_order_relaxed) || g_menuBusy.exchange(true)) return;
    next.store(t + 100);
    if (tickStale()) menuWork();  // (looked at again now that the tick would wait)
    g_menuBusy.store(false);
}
void menuTickOver() {  // the tick runs again: it takes over, and waits for a pass under way
    g_tickMs.store(GetTickCount64());
    for (int i = 0; i < 200 && g_menuBusy.load(); ++i) Sleep(1);
    if (!g_menuBusy.load() && !g_menuPeds.empty()) g_menuPeds.clear();
    static int said = 0;
    if (const int n = g_menuSeen.load(); n != said) logf("pause menu: %d of its characters shaped", n - said), said = n;
}

// The page's weight. The story script (069) has it as fixed pounds per body type (Lucia 120 to 155, 134 at fat High; Jason 200 to 237)
// and has the game make a text of it: label F180DAF4 with the number as its one argument, by the native at
// game+37589B0 (its arguments: {context, label, values}; values: +8 how many, the first at +0x28: an
// object {its type, whose +0x1C is 8000000B for a whole number; +8 the number}). The label's text is "~1ew~": a weight, in the units set.
// The number is changed on the way in; which of the two it is of is told by the number.
constexpr uint32_t kMakeText = 0x037589B0, kWeightLabel = 0xF180DAF4;
const uint8_t kSigText[18] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x44, 0x48, 0x8D};
constexpr size_t kTextPatch = 14;  // whole instructions, none tied to their place (the flags the next one reads stay)
uint8_t* g_textTramp = nullptr;
bool g_textHooked = false;
volatile LONG g_inText = 0;
struct WeightSeen { int from, to; uint32_t raw[16]; };
WeightSeen g_weightSeen[8];
volatile LONG g_weightN = 0, g_weightReady = 0;
float stageWeight(int who, int stage, float game) {
    if (stage <= kVanillaMax) return game;
    auto or_ = [](float v, float other) { return v > 0 ? v : other; };
    if (who == JASON) return lerp(game, or_(g_jasonMax.weight, game), std::min(1.f, (stage - 3) / 10.f));
    const float max = or_(g_luciaMax.weight, game), med = or_(g_luciaMed.weight, lerp(game, max, 0.4f));
    return stage <= 7 ? lerp(game, med, (stage - 3) / 4.f) : lerp(med, max, (stage - 7) / 6.f);  // ShadesMenu: goes on above Max
}
int ourWeight(int lb) {
    if (!g_enabled || lb < 100 || lb > 290) return lb;
    const int w = lb < 165 ? LUCIA : JASON;
    return int(std::lround(stageWeight(w, stageOf(w), float(lb))));
}
void noteWeight(uintptr_t values, int from, int to) {
    static int last[2] = {-1, -1};
    if (from == last[0] && to == last[1]) return;
    last[0] = from, last[1] = to;
    const LONG i = InterlockedIncrement(&g_weightN) - 1;
    if (i >= 8) return;
    g_weightSeen[i].from = from, g_weightSeen[i].to = to;
    peek(values, g_weightSeen[i].raw, sizeof g_weightSeen[i].raw);
    InterlockedIncrement(&g_weightReady);
}
// Where the number lies, with ours in it, and the game's own for afterwards; 0: not the weight, or nothing to change.
std::atomic<int> g_pageWho{-1};  // whose page is being built, from its weight row to its Body Fat row
uintptr_t weightArg(uintptr_t ctx, int32_t& own) {
    uintptr_t args = 0, values = 0, box = 0, type = 0;
    uint32_t label = 0, n = 0, kind = 0;
    if (!rd(ctx, args) || !rd(args + 8, label) || label != kWeightLabel || !rd(args + 0x10, values) || !rd(values + 8, n)) return 0;
    if (n != 1 || !rd(values + 0x28, box) || !rd(box, type) || !rd(type + 0x1C, kind) || kind != 0x8000000Bu || !rd(box + 8, own)) {
        noteWeight(values, -1, int(kind));
        return 0;
    }
    const int v = ourWeight(own);
    g_pageWho.store(own < 100 || own > 290 ? -1 : own < 165 ? LUCIA : JASON);
    noteWeight(values, own, v);
    return v != own && recPut(box + 8, uint32_t(v)) ? box + 8 : 0;
}
void __fastcall hookText(uintptr_t ctx) {
    InHook in(g_inText);
    int32_t own = 0;
    const uintptr_t at = weightArg(ctx, own);
    reinterpret_cast<void(__fastcall*)(uintptr_t)>(g_textTramp)(ctx);
    if (at) recPut(at, uint32_t(own));
}
bool patchQuiet(uint8_t* at, const uint8_t* bytes, size_t n);
bool hookMakeText() {
    if (g_textHooked) return true;
    uint8_t* tgt = reinterpret_cast<uint8_t*>(g_base + kMakeText);
    if (!sigOk(kMakeText, kSigText, sizeof kSigText)) return false;
    if (!g_textTramp) {
        g_textTramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_textTramp) return false;
        memcpy(g_textTramp, kSigText, kTextPatch);
        const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
        memcpy(g_textTramp + kTextPatch, jmp, 6);
        const uintptr_t back = uintptr_t(tgt + kTextPatch);
        memcpy(g_textTramp + kTextPatch + 6, &back, 8);
        FlushInstructionCache(GetCurrentProcess(), g_textTramp, 64);
    }
    uint8_t patch[kTextPatch] = {0xFF, 0x25, 0, 0, 0, 0};
    const uintptr_t to = reinterpret_cast<uintptr_t>(&hookText);
    memcpy(patch + 6, &to, 8);
    for (int i = 0; i < 5 && !g_textHooked; ++i) g_textHooked = patchQuiet(tgt, patch, kTextPatch);
    return g_textHooked;
}
void unhookMakeText() {
    if (!g_textHooked) return;
    for (int i = 0; i < 200 && g_textHooked; ++i) g_textHooked = !patchQuiet(reinterpret_cast<uint8_t*>(g_base + kMakeText), kSigText, kTextPatch);
    if (g_textHooked || !waitOut(g_inText)) pinModule("the text hook is still in use");  // (the trampoline is never freed)
}
void drainWeights() {
    static int said = 0;
    for (; said < std::min(8, int(g_weightReady)); ++said) {
        const WeightSeen& w = g_weightSeen[said];
        logf("the page's weight: %d lb shown as %d (values %X %X %X %X | %X %X %X %X | %X %X %X %X)", w.from, w.to, w.raw[0], w.raw[1], w.raw[2], w.raw[3], w.raw[4], w.raw[5], w.raw[6], w.raw[7], w.raw[8], w.raw[9], w.raw[10], w.raw[11]);
    }
}

// ---- the setter hook: body values replaced as the game writes them --------------------------
// The game's setter (0x04F95310) starts with 16 bytes of whole, position-independent instructions (eight pushes and a
// sub rsp): they are replaced by a jump to our hook, which swaps in our values and goes on through a trampoline that runs
// those 16 bytes, then jumps back. Written with every other thread suspended and none inside those bytes.
struct SetRec { uintptr_t store, ret; uint32_t id; float v; bool sub; };

// What the hook puts in place of the game's own values: per store (the played character, its twins and the other character), the stage's
// value for each control. Two copies; the tick fills the one not in use, then switches.
struct SubTable { uintptr_t store; uint32_t n; uint32_t id[64]; float v[64]; };
constexpr int kSubStores = 16;
SubTable g_sub[2][kSubStores];
volatile LONG g_subCur = 0;
constexpr uint32_t kLookBuilderRet = 0x01184325;  // where the game's look builder calls the setter from (1.0.2.1)
constexpr uint32_t kLookResetRet = 0x03998155;    // where it first sets every control to 0, just before (1.0.2.1)
constexpr uint32_t kRing = 8192;
SetRec g_ring[kRing];
volatile LONG g_ringHead = 0;
LONG g_ringTail = 0;
volatile LONG g_ringLost = 0;
uint8_t* g_tramp = nullptr;
bool g_setHooked = false;
uint8_t g_setOrig[16];

void __fastcall hookSet(uintptr_t store, uint64_t id, float v, uint64_t r9) {
    InHook in(g_inSet);
    float out = v;
    if (!t_ours && kindOf(uint32_t(id)) >= 0) {
        bool sub = false;
        const SubTable* tb = g_sub[g_subCur & 1];
        for (int k = 0; k < kSubStores && !sub; ++k) {
            if (tb[k].store != store) continue;
            for (uint32_t i = 0; i < tb[k].n; ++i)
                if (tb[k].id[i] == uint32_t(id)) { out = tb[k].v[i], sub = true; break; }
            break;
        }
        const LONG at = InterlockedIncrement(&g_ringHead) - 1;
        if (at - g_ringTail < LONG(kRing)) {
            SetRec& r = g_ring[uint32_t(at) % kRing];
            r.store = store, r.id = uint32_t(id), r.v = v, r.sub = sub;
            r.ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
        } else {
            InterlockedIncrement(&g_ringLost);
        }
    }
    reinterpret_cast<void(__fastcall*)(uintptr_t, uint64_t, float, uint64_t)>(g_tramp)(store, id, out, r9);
}

// Writes `bytes` over `at` with every other thread of the process suspended and none of them inside it.
bool patchQuiet(uint8_t* at, const uint8_t* bytes, size_t n) {
    std::vector<HANDLE> threads;
    const DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    THREADENTRY32 te{sizeof te};
    std::vector<DWORD> ids;
    ids.reserve(512);
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te))
        if (te.th32OwnerProcessID == pid && te.th32ThreadID != self) ids.push_back(te.th32ThreadID);
    CloseHandle(snap);
    threads.reserve(ids.size());  // nothing may be allocated below: a suspended thread can hold the heap's lock
    bool clear = true;
    for (DWORD id : ids) {
        HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, id);
        if (!h) continue;
        if (SuspendThread(h) == DWORD(-1)) { CloseHandle(h); continue; }
        threads.push_back(h);
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(h, &ctx) && ctx.Rip >= uintptr_t(at) && ctx.Rip < uintptr_t(at) + n) clear = false;
    }
    bool done = false;
    if (clear) {
        DWORD old = 0;
        if (VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old)) {
            memcpy(at, bytes, n);
            FlushInstructionCache(GetCurrentProcess(), at, n);
            VirtualProtect(at, n, old, &old);
            done = true;
        }
    }
    for (HANDLE h : threads) ResumeThread(h), CloseHandle(h);
    return done;
}
bool hookSetter() {
    if (g_setHooked) return true;
    uint8_t* tgt = reinterpret_cast<uint8_t*>(g_base + kSetParam);
    if (!sigOk(kSetParam, kSigSet, sizeof kSigSet)) return false;
    if (!g_tramp) {
        g_tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_tramp) return false;
        memcpy(g_tramp, tgt, 16);
        const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
        memcpy(g_tramp + 16, jmp, 6);
        const uintptr_t back = uintptr_t(tgt + 16);
        memcpy(g_tramp + 22, &back, 8);
        FlushInstructionCache(GetCurrentProcess(), g_tramp, 64);
    }
    memcpy(g_setOrig, tgt, 16);
    uint8_t patch[16] = {0xFF, 0x25, 0, 0, 0, 0};
    const uintptr_t to = reinterpret_cast<uintptr_t>(&hookSet);
    memcpy(patch + 6, &to, 8);
    patch[14] = patch[15] = 0x90;
    g_setTarget = g_tramp;  // our own calls skip the hook
    for (int tries = 0; tries < 5; ++tries)
        if (patchQuiet(tgt, patch, 16)) {
            g_setHooked = true;
            return true;
        }
    g_setTarget = nullptr;
    return false;
}
void unhookSetter() {
    if (!g_setHooked) return;
    for (int tries = 0; tries < 200; ++tries)
        if (patchQuiet(reinterpret_cast<uint8_t*>(g_base + kSetParam), g_setOrig, 16)) {
            g_setHooked = false;
            break;
        }
    // (the trampoline is never freed: a thread may still be on its way out through it)
    if (g_setHooked || !waitOut(g_inSet)) pinModule("the body setter hook is still in use");
}

bool g_otherBuild = false;  // the look builder dressed a body we don't hold (a new twin?)
// Returns true when the game's own value of a control on the played character changed (values the hook replaced
// never reach the store, so they are taken from here).
bool drainSetLog() {
    const LONG head = g_ringHead;
    bool mainChanged = false;
    while (g_ringTail < head) {
        if (head - g_ringTail > LONG(kRing)) { g_ringTail = head - kRing; continue; }
        const SetRec r = g_ring[uint32_t(g_ringTail) % kRing];
        ++g_ringTail;
        Hold* h = r.store == g_main.store && r.store ? &g_main : nullptr;
        for (auto& t : g_twins) if (!h && t.store && t.store == r.store) h = &t;
        for (auto& t : g_others) if (!h && t.store && t.store == r.store) h = &t;
        // only the look builder writes the game's own preset; other writers (the blend between two bodies, the reset to
        // 0) start from what is on the body, i.e. from our values
        if (h && r.sub && r.ret == g_base + kLookBuilderRet) {
            auto o = h->own.find(r.id);
            if (o == h->own.end() || std::fabs(o->second - r.v) > 1e-5f) {
                h->own[r.id] = r.v;
                if (h == &g_main) mainChanged = true;
            }
        }
        // a muscle the preset hasn't got is only reset: that 0 is the game's own value. Taken from the body after a load, ours was
        // on it already and was added twice.
        if (h && r.sub && r.ret == g_base + kLookResetRet && kindOf(r.id) == K_MUSCLE) {
            auto o = h->own.find(r.id);
            if (o == h->own.end() || std::fabs(o->second - r.v) > 1e-5f) {
                h->own[r.id] = r.v;
                if (h == &g_main) mainChanged = true;
            }
        }
        if (!h && r.ret == g_base + kLookBuilderRet) g_otherBuild = true;
    }
    g_ringLost = 0;
    return mainChanged;
}

// The hook's table for the next calls: the played character's and each twin's held values.
void publishSubs(bool clear) {
    const LONG next = (g_subCur + 1) & 1;
    SubTable* tb = g_sub[next];
    int k = 0;
    auto put = [&](const Hold& h) {
        if (k >= kSubStores || !h.store || h.written.empty()) return;
        SubTable& t = tb[k++];
        t.store = h.store;
        t.n = 0;
        for (auto& w : h.written) {
            if (t.n >= 64) break;
            if (h.letGo.count(w.first)) continue;
            t.id[t.n] = w.first, t.v[t.n] = w.second, ++t.n;
        }
    };
    if (!clear) {
        put(g_main);
        for (auto& t : g_twins) put(t);
        for (auto& t : g_others) put(t);
    }
    for (int i = k; i < kSubStores; ++i) tb[i].store = 0, tb[i].n = 0;
    InterlockedExchange(&g_subCur, next);
}

// ============================================================================================
//  Fitness app names: the game's fat level labels show the stage
// ============================================================================================
// The fitness settings' fat level list (list 0) names each level by a text label hash, two per level (1.0.2.1, the
// same for Lucia and Jason). A loaded text table holds a 16-byte entry per label, {vtable, words}, read each time the
// label is shown. Found with the game's own lookup under its text lock, an entry is pointed at our words (kept in
// memory that is never freed) and given back the game's on exit; about once a second it is pointed again (the game
// reloads tables). Method and patterns from VISE (core/src/text_labels.cpp, profiles/1.0.2.1.json, MIT, letilav0).
struct TextEntry { const void* const* vtable; const char* words; };
struct TextApi {
    void* lockObj = nullptr;
    void (*lock)(void*) = nullptr;
    void (*unlock)(void*) = nullptr;
    TextEntry* (*find)(uint64_t*, uint32_t, bool, void*) = nullptr;
    const void* getWords = nullptr;
    int state = 0;  // 0 not set up, 1 ok, -1 not usable
} g_txt;
// The Fitness app's body line: "~b~~1~~b~~n~Muscle - ~2~~n~Body Fat - ~3~" (English), ~3~ filled with the fat level's
// word (a label shared with the muscle levels). Our words: the game's own text with its last ~3~ replaced by the
// stage name, one copy per stage, built again if the game's text changes (another language).
constexpr uint32_t kFitLabel = 0x2F2D47F5u;
constexpr size_t kWordsEach = 256;
char* g_words = nullptr;              // kStages texts of kWordsEach bytes; never freed (the game may hold a pointer)
const char* g_fitOrig = nullptr;      // the game's words
char g_fitSeen[kWordsEach] = "";      // a copy of them
bool g_namesOn = true;

// A byte pattern ("48 8B ?? ..") in the game's committed code; 0 when not found or found twice.
size_t findBytes(const uint8_t* p, size_t n, const uint8_t* pat, const uint8_t* mask, size_t m, size_t* second) {
    size_t hit = SIZE_MAX;
    __try {
        for (size_t i = 0; i + m <= n; ++i) {
            if (p[i] != pat[0]) continue;
            size_t k = 1;
            while (k < m && (!mask[k] || p[i + k] == pat[k])) ++k;
            if (k < m) continue;
            if (hit == SIZE_MAX) hit = i;
            else { *second = i; break; }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return hit;
}
uintptr_t scanGame(const char* text) {
    uint8_t pat[96], mask[96];
    size_t m = 0;
    for (const char* c = text; *c && m < sizeof pat;) {
        if (*c == ' ') { ++c; continue; }
        if (c[0] == '?') { pat[m] = 0, mask[m++] = 0; c += 2; continue; }
        pat[m] = uint8_t(strtoul(std::string(c, 2).c_str(), nullptr, 16)), mask[m++] = 1;
        c += 2;
    }
    uintptr_t found = 0;
    int count = 0;
    uintptr_t a = g_base;
    MEMORY_BASIC_INFORMATION mi{};
    while (a < g_base + kImageSize && VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi)) {
        const uintptr_t base = uintptr_t(mi.BaseAddress), size = mi.RegionSize;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE))) {
            size_t second = SIZE_MAX;
            const size_t at = findBytes(reinterpret_cast<const uint8_t*>(base), size, pat, mask, m, &second);
            if (at != SIZE_MAX) found = base + at, ++count;
            if (second != SIZE_MAX) ++count;
        }
        a = base + size;
    }
    return count == 1 ? found : 0;
}
uintptr_t rel32At(uintptr_t at) {
    int32_t d = 0;
    return peek(at, &d, 4) ? at + 4 + d : 0;
}
bool bytesAre(uintptr_t at, const char* text) {
    uint8_t pat[64], mask[64];
    size_t m = 0;
    for (const char* c = text; *c && m < sizeof pat;) {
        if (*c == ' ') { ++c; continue; }
        if (c[0] == '?') { pat[m] = 0, mask[m++] = 0; c += 2; continue; }
        pat[m] = uint8_t(strtoul(std::string(c, 2).c_str(), nullptr, 16)), mask[m++] = 1;
        c += 2;
    }
    uint8_t cur[64];
    if (!at || !peek(at, cur, m)) return false;
    for (size_t i = 0; i < m; ++i) if (mask[i] && cur[i] != pat[i]) return false;
    return true;
}
bool textSetup() {
    if (g_txt.state) return g_txt.state > 0;
    g_txt.state = -1;
    const uintptr_t exists = scanGame("56 57 53 48 83 EC 30 48 8D 3D ?? ?? ?? ?? 89 CE 48 89 F9 E8 ?? ?? ?? ?? 48 B8 00 00 00 00 FF FF FF FF");
    const uintptr_t lockObj = exists ? rel32At(exists + 0x0A) : 0, lock = exists ? rel32At(exists + 0x14) : 0;
    const uintptr_t wordsOf = exists ? rel32At(exists + 0x30) : 0, unlock = exists ? rel32At(exists + 0x3E) : 0;
    const uintptr_t find = wordsOf ? rel32At(wordsOf + 0x0D) : 0;
    const uintptr_t getWords = scanGame("48 8B 41 08 C5 F8 57 C0 49 89 40 18 C4 C1 78 11 00 66 41 C7 40 10 00 00 48 83 79 08 00 0F 95 C0 C3");
    if (!exists || !getWords || !bytesAre(lock, "41 57 41 56 56 57 55 53 48 83 EC 28 8B 69 1C 48") ||
        !bytesAre(wordsOf, "56 57 53 48 83 EC 40 45 31 C9 31 F6 E8 ?? ?? ?? ??") || !bytesAre(unlock, "48 8B 01 FF 49 10 75 ?? 49 B8 00 00 00 00 FF FF") ||
        !bytesAre(find, "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 78 C5 F9 7F 74 24 60")) {
        logf("Fitness app names: the game's text lookup wasn't found (text at game+%llX): names stay the game's",
             (unsigned long long)(exists ? exists - g_base : 0));
        return false;
    }
    g_txt.lockObj = reinterpret_cast<void*>(lockObj);
    g_txt.lock = reinterpret_cast<void (*)(void*)>(lock);
    g_txt.unlock = reinterpret_cast<void (*)(void*)>(unlock);
    g_txt.find = reinterpret_cast<TextEntry* (*)(uint64_t*, uint32_t, bool, void*)>(find);
    g_txt.getWords = reinterpret_cast<const void*>(getWords);
    g_txt.state = 1;
    return true;
}
bool isOurWords(const char* w) { return g_words && w >= g_words && w < g_words + kStages * kWordsEach; }

// With the lock held: the label's entry looked up now; its words copied to g_fitSeen, then pointed at `want` (null:
// the game's words). No C++ objects here (structured exception handling).
bool textWork(const char* want, bool* found) {
    __try {
        uint64_t sel = 0xFFFFFFFF00000000ull;  // any loaded table
        TextEntry* e = g_txt.find(&sel, kFitLabel, true, nullptr);
        if (!e || !e->vtable || e->vtable[1] != g_txt.getWords) return true;
        const char* cur = e->words;
        if (!cur) return true;
        *found = true;
        if (!isOurWords(cur)) {
            g_fitOrig = cur;  // the game's own (again, after a reload)
            size_t k = 0;
            while (k + 1 < kWordsEach && cur[k]) g_fitSeen[k] = cur[k], ++k;
            g_fitSeen[k] = 0;
        }
        const char* to = want ? want : g_fitOrig;
        if (to && cur != to) *reinterpret_cast<const char* volatile*>(&e->words) = to;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool textLocked(const char* want, bool* found) {
    bool locked = false, ok = true;
    __try {
        g_txt.lock(g_txt.lockObj);
        locked = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    if (locked) ok = textWork(want, found);
    if (locked) {
        __try {
            g_txt.unlock(g_txt.lockObj);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            ok = false;
        }
    }
    return ok;
}
// Our texts from the game's: false when it has no ~3~.
std::string g_wordsFrom;  // the game's text they were made from
bool buildWords() {
    if (g_wordsFrom == g_fitSeen && g_words) return true;
    const std::string t = g_fitSeen;
    const size_t at = t.rfind("~3~");
    if (at == std::string::npos) return false;
    // a new block each time (the game may be reading the old one)
    char* w = static_cast<char*>(VirtualAlloc(nullptr, kStages * kWordsEach, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!w) return false;
    for (int i = 0; i < kStages; ++i) snprintf(w + i * kWordsEach, kWordsEach, "%s%s%s", t.substr(0, at).c_str(), kStageName[i], t.substr(at + 3).c_str());
    g_words = w;
    g_wordsFrom = t;
    logf("Fitness app: body line \"%s\" shows the stage in place of ~3~", t.c_str());
    return true;
}
// Every second on the script thread: the played character's stage in the Fitness app; the game's words when off.
void namesTick(int who) {
    static double at = 0;
    if (g_now < at) return;
    at = g_now + 1.0;
    if (g_txt.state < 0 || !textSetup()) return;
    const bool on = g_namesOn && g_enabled && who >= 0 && stageOf(who) >= 0;
    bool found = false;
    const char* want = nullptr;
    if (on && g_words && g_wordsFrom == g_fitSeen) want = g_words + stageOf(who) * kWordsEach;
    if (!textLocked(want, &found)) {
        g_txt.state = -1;
        return logf("Fitness app names: a game call failed: the game's text stays");
    }
    // first sight of the game's text (or a new one): make our texts, set them next second
    if (found && g_fitSeen[0] && g_wordsFrom != g_fitSeen) {
        if (!buildWords()) {
            logf("Fitness app: body line \"%s\" has no ~3~: left as it is", g_fitSeen);
            g_txt.state = -1;
        } else if (on) {
            textLocked(g_words + stageOf(who) * kWordsEach, &found);  // at once: the app may read it only as it opens
        }
    }
}
void namesRestore() {
    if (g_txt.state <= 0 || !g_fitOrig) return;
    bool found = false;
    textLocked(nullptr, &found);
}

// ---- the pause menu's Body Fat row: the stage's name ----
// After the weight, script 069 func_1e614b makes a row as an object {+0 its label, +0x10 the label of its word} and tells the
// game of each field by the native at game+44CC9A0 (its argument: the field's address). The word of Body Fat is one
// shared with Muscle ("High"), so it can't be reworded: the field gets a label of ours instead, one for each character.
// Labels can't be added, so two of the game's are borrowed: rare fishing messages ("This fish doesn't beat Cal's 9.6 kg
// cobia.." and "9.1 kg permit.."), given back when the scripts have run on for a few seconds after the page was built.
constexpr uint32_t kRowField = 0x044CC9A0, kBodyFatLabel = 0x453BA79D, kLent[2] = {0xFDBAFF06, 0x0EDC8CBE};
const uint8_t kSigRow[15] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x83, 0x79, 0x10, 0x00, 0x48, 0x89, 0xCE, 0x78, 0x28};
constexpr size_t kRowPatch = 13;  // up to the jump, which needs the flags: kept on the way back
uint8_t* g_rowTramp = nullptr;
bool g_rowHooked = false;
volatile LONG g_inRow = 0;
char* g_rowNames = nullptr;                 // the stages' names, 32 bytes each, in memory that is never freed
const char* g_lentWords[2] = {};            // the game's words of the borrowed labels
std::atomic<bool> g_lentOut[2];
std::atomic<int> g_rowsMade{0};
bool rowWordsWork(int w, const char* want) {  // with the text lock held
    __try {
        uint64_t sel = 0xFFFFFFFF00000000ull;
        TextEntry* e = g_txt.find(&sel, kLent[w], true, nullptr);
        if (!e || !e->vtable || e->vtable[1] != g_txt.getWords || !e->words) return false;
        const bool ours = g_rowNames && e->words >= g_rowNames && e->words < g_rowNames + kStages * 32;
        if (!ours) g_lentWords[w] = e->words;
        const char* to = want ? want : g_lentWords[w];
        if (!to) return false;
        *reinterpret_cast<const char* volatile*>(&e->words) = to;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool rowWords(int w, const char* want) {
    bool locked = false, ok = false;
    __try {
        g_txt.lock(g_txt.lockObj);
        locked = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (!locked) return false;
    ok = rowWordsWork(w, want);
    __try {
        g_txt.unlock(g_txt.lockObj);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}
void rowField(uintptr_t ctx) {
    uintptr_t args = 0, field = 0;
    uint32_t label = 0;
    if (g_pageWho.load() < 0 || !rd(ctx, args) || !rd(args, field) || !rd(field - 16, label) || label != kBodyFatLabel) return;
    const int w = g_pageWho.exchange(-1);
    const int stage = w >= 0 ? stageOf(w) : -1;
    if (!g_namesOn || !g_enabled || stage < 0 || stage >= kStages || g_txt.state <= 0 || !g_rowNames) return;
    if (!rowWords(w, g_rowNames + stage * 32)) return;
    g_lentOut[w] = true;
    recPut(field, kLent[w]);
    g_rowsMade.fetch_add(1);
}
void __fastcall hookRowField(uintptr_t ctx) {
    InHook in(g_inRow);
    rowField(ctx);
    reinterpret_cast<void(__fastcall*)(uintptr_t)>(g_rowTramp)(ctx);
}
bool hookRow() {
    if (g_rowHooked) return true;
    uint8_t* tgt = reinterpret_cast<uint8_t*>(g_base + kRowField);
    if (!sigOk(kRowField, kSigRow, sizeof kSigRow)) return false;
    if (!g_rowNames) {
        char* n = static_cast<char*>(VirtualAlloc(nullptr, kStages * 32, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        if (!n) return false;
        for (int i = 0; i < kStages; ++i) snprintf(n + i * 32, 32, "%s", kStageName[i]);
        g_rowNames = n;
    }
    if (!g_rowTramp) {
        g_rowTramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        if (!g_rowTramp) return false;
        memcpy(g_rowTramp, kSigRow, kRowPatch);
        const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
        memcpy(g_rowTramp + kRowPatch, jmp, 6);
        const uintptr_t back = uintptr_t(tgt + kRowPatch);
        memcpy(g_rowTramp + kRowPatch + 6, &back, 8);
        FlushInstructionCache(GetCurrentProcess(), g_rowTramp, 64);
    }
    uint8_t patch[kRowPatch] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0, 0x90};  // mov rax, hook; jmp rax
    const uintptr_t to = reinterpret_cast<uintptr_t>(&hookRowField);
    memcpy(patch + 2, &to, 8);
    for (int i = 0; i < 5 && !g_rowHooked; ++i) g_rowHooked = patchQuiet(tgt, patch, kRowPatch);
    return g_rowHooked;
}
void unhookRow() {
    if (g_rowHooked) {
        for (int i = 0; i < 200 && g_rowHooked; ++i) g_rowHooked = !patchQuiet(reinterpret_cast<uint8_t*>(g_base + kRowField), kSigRow, kRowPatch);
        if (g_rowHooked || !waitOut(g_inRow)) pinModule("the row hook is still in use");  // (the trampoline is never freed)
    }
    for (int w = 0; w < 2; ++w)
        if (g_lentOut[w].exchange(false)) rowWords(w, nullptr);
}
void rowTick() {  // the borrowed labels back, once the scripts have run on for a while after the page was built
    static int said = 0;
    static double since = -1;
    if (const int n = g_rowsMade.load(); n != said) {
        logf("pause menu: Body Fat shows the stage (%d rows so far)", n);
        said = n, since = g_now;
    }
    if (since < 0 || g_now - since < 5.0) return;
    since = -1;
    for (int w = 0; w < 2; ++w)
        if (g_lentOut[w].exchange(false)) rowWords(w, nullptr);
}

// ============================================================================================
//  Tick
// ============================================================================================
// ============================================================================================
//  Clothes: the body's shape on them a little larger, and the shoulder width
// ============================================================================================
// The shape moves bones: the body's skin hangs on the body's own (BM_*), clothes on bones of their own around it
// (GM_U01_C_Spine1_CF ..), each placed from a skeleton bone. Both get the shape from the same controls. The pose routine
// (game+4DA5740) puts every bone's place in from the frame, else its rest place, from the skeleton's part list
// (+0x14 count, +0x18 parts; a part: +0x28 bones of 0x50 bytes {rotation, place +0x10, name hash +0x1C, scale +0x20,
// name +0x30}, +0x6C their count). So place - rest place is what the shape does to a garment bone, and a garment's size adds
// its share of that once more: the same shape, times 1.00 to 1.10, on clothes only. What a garment hangs on the body's
// own bones (tight tops, some shorts) can't be told apart from the skin and stays as it is.
// Shoulder width (fit.shoulder_w) moves the upper arms out along the clavicle line: Kerosene's method (bodyshape.cpp
// 0.10.0, credits there), as are the hook and the skeleton's reading. Both only from Chubby 1 on.
namespace cfit {
constexpr uint32_t kBoneIndex = 0x000746E0, kSkelUpdate = 0x04DA4DB0, kSkelPose = 0x04DA5740;
const uint8_t kSigBoneIndex[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38};
const uint8_t kSigSkelUpdate[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0xD4, 0x01, 0x00, 0x00, 0x85, 0xC0, 0x7E, 0x4A};
const uint8_t kSigPose[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00, 0x00};
constexpr size_t kPatch = sizeof kSigPose;
constexpr uint64_t kMagic = 0x3154494653544757ull;  // "WGTSFIT1"
// Garment bones known by name (Kerosene's list), for a part whose names can't be read.
const char* const kKnownBones[] = {
    "gm_bra_c_spine4_c", "gm_bra_l_breast01_c", "gm_bra_l_breast02_c", "gm_bra_l_breast02_i", "gm_bra_l_breast02_o",
    "gm_bra_l_breast03_c", "gm_bra_l_breast03_i", "gm_bra_l_breast03_o", "gm_bra_l_breast04_c", "gm_bra_l_breast04_i",
    "gm_bra_l_strap01_c", "gm_bra_r_breast01_c", "gm_bra_r_breast02_c", "gm_bra_r_breast02_i", "gm_bra_r_breast02_o",
    "gm_bra_r_breast03_c", "gm_bra_r_breast03_i", "gm_bra_r_breast03_o", "gm_bra_r_breast04_c", "gm_bra_r_breast04_i",
    "gm_bra_r_strap01_c", "gm_l01_c_pelvis_cb", "gm_l01_c_pelvis_cf", "gm_l01_c_pelvis_cm", "gm_l01_c_pelvis_l",
    "gm_l01_c_pelvis_lb", "gm_l01_c_pelvis_lf", "gm_l01_c_pelvis_r", "gm_l01_c_pelvis_rb", "gm_l01_c_pelvis_rf",
    "gm_l01_c_spine0_cb", "gm_l01_c_spine0_cf", "gm_l01_c_spine0_l", "gm_l01_c_spine0_lb", "gm_l01_c_spine0_lf",
    "gm_l01_c_spine0_r", "gm_l01_c_spine0_rb", "gm_l01_c_spine0_rf", "gm_l01_c_spine1_cb", "gm_l01_c_spine1_cf",
    "gm_l01_c_spine1_l", "gm_l01_c_spine1_lb", "gm_l01_c_spine1_lf", "gm_l01_c_spine1_r", "gm_l01_c_spine1_rb",
    "gm_l01_c_spine1_rf", "gm_l01_l_knee_cb", "gm_l01_l_knee_cf", "gm_l01_l_knee_i", "gm_l01_l_knee_o",
    "gm_l01_l_thigh01_cb", "gm_l01_l_thigh01_cf", "gm_l01_l_thigh01_i", "gm_l01_l_thigh01_o", "gm_l01_l_thigh02_cb",
    "gm_l01_l_thigh02_cf", "gm_l01_l_thigh02_i", "gm_l01_l_thigh02_o", "gm_l01_l_thighbutt_cb", "gm_l01_r_knee_cb",
    "gm_l01_r_knee_cf", "gm_l01_r_knee_i", "gm_l01_r_knee_o", "gm_l01_r_thigh01_cb", "gm_l01_r_thigh01_cf",
    "gm_l01_r_thigh01_i", "gm_l01_r_thigh01_o", "gm_l01_r_thigh02_cb", "gm_l01_r_thigh02_cf", "gm_l01_r_thigh02_i",
    "gm_l01_r_thigh02_o", "gm_l01_r_thighbutt_cb", "gm_u01_c_neck1_cb", "gm_u01_c_neck1_cf", "gm_u01_c_neck1_lb",
    "gm_u01_c_neck1_lf", "gm_u01_c_neck1_rb", "gm_u01_c_neck1_rf", "gm_u01_c_pelvis_cb", "gm_u01_c_pelvis_cf",
    "gm_u01_c_pelvis_l", "gm_u01_c_pelvis_lb", "gm_u01_c_pelvis_lf", "gm_u01_c_pelvis_r", "gm_u01_c_pelvis_rb",
    "gm_u01_c_pelvis_rf", "gm_u01_c_spine0_cb", "gm_u01_c_spine0_cf", "gm_u01_c_spine0_l", "gm_u01_c_spine0_lb",
    "gm_u01_c_spine0_lf", "gm_u01_c_spine0_r", "gm_u01_c_spine0_rb", "gm_u01_c_spine0_rf", "gm_u01_c_spine1_cb",
    "gm_u01_c_spine1_cf", "gm_u01_c_spine1_l", "gm_u01_c_spine1_lb", "gm_u01_c_spine1_lf", "gm_u01_c_spine1_r",
    "gm_u01_c_spine1_rb", "gm_u01_c_spine1_rf", "gm_u01_c_spine3_cb", "gm_u01_c_spine3_cf", "gm_u01_c_spine3_l",
    "gm_u01_c_spine3_lb", "gm_u01_c_spine3_lf", "gm_u01_c_spine3_r", "gm_u01_c_spine3_rb", "gm_u01_c_spine3_rf",
    "gm_u01_c_spine4_cb", "gm_u01_c_spine4_cf", "gm_u01_c_spine4_lb", "gm_u01_c_spine4_lf", "gm_u01_c_spine4_rb",
    "gm_u01_c_spine4_rf", "gm_u01_c_spine5_cb", "gm_u01_c_spine5_cf", "gm_u01_c_spine5_lb", "gm_u01_c_spine5_lf",
    "gm_u01_c_spine5_rb", "gm_u01_c_spine5_rf", "gm_u01_c_thigh01_cb", "gm_u01_c_thigh01_cf", "gm_u01_c_trap",
    "gm_u01_l_armpit", "gm_u01_l_delt_b", "gm_u01_l_delt_f", "gm_u01_l_delt_o", "gm_u01_l_thigh01_cb",
    "gm_u01_l_thigh01_cf", "gm_u01_l_thigh01_o", "gm_u01_l_trap", "gm_u01_r_armpit", "gm_u01_r_delt_b",
    "gm_u01_r_delt_f", "gm_u01_r_delt_o", "gm_u01_r_thigh01_cb", "gm_u01_r_thigh01_cf", "gm_u01_r_thigh01_o",
    "gm_u01_r_trap",
};

// ---- the hook: a stub in its own page, never freed (an Insert reload finds it again through the environment) ----
struct Hook {
    uint64_t magic, target;
    void* volatile cb;          // void (*)(uintptr_t skeleton), or null
    volatile LONG busy;         // threads inside the callback
    uint32_t installed;
    uint64_t tramp;             // address of trampCode (for the stub's indirect call)
    RUNTIME_FUNCTION rf;
    uint8_t unwind[12];
    uint8_t stub[0x60];
    uint8_t trampCode[0x40];
};
constexpr const char* kEnv = "WEIGHTSTAGES_POSE_HOOK";
Hook* g_hook = nullptr;
std::string g_why;              // why the fit can't run ("" when it can or wasn't tried)
int g_tries = 0;
double g_retryAt = 0;
std::atomic<bool> g_fault{false};

bool readable(uintptr_t a, size_t n) {
    if (a < 0x10000 || !n) return false;
    MEMORY_BASIC_INFORMATION mi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(a), &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    return a + n <= reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
}
bool inImage(uintptr_t a) { return a >= g_base && a < g_base + kImageSize; }
void emit(uint8_t*& p, std::initializer_list<uint8_t> b) { for (uint8_t x : b) *p++ = x; }
void rel32(uint8_t*& p, const volatile void* target) {
    const int32_t r = int32_t(reinterpret_cast<intptr_t>(const_cast<void*>(target)) - reinterpret_cast<intptr_t>(p + 4));
    memcpy(p, &r, 4);
    p += 4;
}
// push rbx; push rsi; sub rsp,28h; mov rbx,rcx; call [tramp] (the routine's first bytes, then on into it); mov rsi,rax;
// lock inc [busy]; mov rax,[cb]; if rax: mov rcx,rbx; call rax; lock dec [busy]; mov rax,rsi; return.
void build(Hook* h, uintptr_t target, size_t patch = kPatch) {
    memset(h, 0, sizeof *h);
    h->magic = kMagic;
    h->target = target;
    uint8_t* t = h->trampCode;
    memcpy(t, reinterpret_cast<const void*>(target), patch);
    t += patch;
    emit(t, {0xFF, 0x25, 0, 0, 0, 0});
    const uint64_t back = target + patch;
    memcpy(t, &back, 8);
    h->tramp = reinterpret_cast<uint64_t>(h->trampCode);
    uint8_t* p = h->stub;
    emit(p, {0x53, 0x56, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCB, 0xFF, 0x15});
    rel32(p, &h->tramp);
    emit(p, {0x48, 0x89, 0xC6, 0xF0, 0xFF, 0x05});
    rel32(p, &h->busy);
    emit(p, {0x48, 0x8B, 0x05});
    rel32(p, &h->cb);
    emit(p, {0x48, 0x85, 0xC0, 0x74, 0x05, 0x48, 0x89, 0xD9, 0xFF, 0xD0, 0xF0, 0xFF, 0x0D});
    rel32(p, &h->busy);
    emit(p, {0x48, 0x89, 0xF0, 0x48, 0x83, 0xC4, 0x28, 0x5E, 0x5B, 0xC3});
    const uint8_t uw[12] = {0x01, 0x06, 0x03, 0x00, 0x06, 0x42, 0x02, 0x60, 0x01, 0x30, 0x00, 0x00};  // push rbx, push rsi, sub 28h
    memcpy(h->unwind, uw, sizeof uw);
    const auto base = reinterpret_cast<uintptr_t>(h);
    h->rf.BeginAddress = DWORD(reinterpret_cast<uintptr_t>(h->stub) - base);
    h->rf.EndAddress = DWORD(reinterpret_cast<uintptr_t>(p) - base);
    h->rf.UnwindData = DWORD(reinterpret_cast<uintptr_t>(h->unwind) - base);
}
void jumpBytes(const Hook* h, uint8_t* out, size_t patch = kPatch) {
    memset(out, 0x90, patch);
    out[0] = 0xFF, out[1] = 0x25;  // jmp [rip+0]: displacement 0, the address right after
    out[2] = out[3] = out[4] = out[5] = 0;
    const uint64_t to = reinterpret_cast<uint64_t>(h->stub);
    memcpy(out + 6, &to, 8);
}
Hook* findHook() {
    char v[40] = {};
    if (!GetEnvironmentVariableA(kEnv, v, sizeof v)) return nullptr;
    const auto a = uintptr_t(_strtoui64(v, nullptr, 16));
    uint64_t m[2] = {};
    if (!readable(a, sizeof(Hook)) || !peek(a, m, sizeof m) || m[0] != kMagic || m[1] != g_base + kSkelPose) return nullptr;
    return reinterpret_cast<Hook*>(a);
}
void poseCb(uintptr_t skel);
void installCopies();
// "" when the hook is in place (or now put there), else why not.
std::string install() {
    if (!sigOk(kBoneIndex, kSigBoneIndex, sizeof kSigBoneIndex) || !sigOk(kSkelUpdate, kSigSkelUpdate, sizeof kSigSkelUpdate))
        return "the game's skeleton routines aren't where 1.0.2.1 has them";
    const uintptr_t target = g_base + kSkelPose;
    if (!g_hook) g_hook = findHook();
    uint8_t jmp[kPatch];
    if (g_hook && g_hook->installed) {
        uint8_t now[kPatch] = {};
        jumpBytes(g_hook, jmp);
        if (!peek(target, now, kPatch) || memcmp(now, jmp, kPatch) != 0) return "the game's pose routine was changed by something else";
    } else {
        if (!sigOk(kSkelPose, kSigPose, kPatch)) return "the game's pose routine is hooked by another mod (Kerosene's face/fit/bounce?)";
        if (!g_hook) {
            auto* h = static_cast<Hook*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (!h) return "no memory for the stub";
            build(h, target);
            FlushInstructionCache(GetCurrentProcess(), h, 0x1000);
            RtlAddFunctionTable(&h->rf, 1, reinterpret_cast<DWORD64>(h));
            char v[40];
            snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
            SetEnvironmentVariableA(kEnv, v);
            g_hook = h;
        }
        jumpBytes(g_hook, jmp);
        bool ok = false;
        for (int i = 0; i < 20 && !ok; ++i) ok = patchQuiet(reinterpret_cast<uint8_t*>(target), jmp, kPatch);
        if (!ok) return "a game thread stayed inside the pose routine";
        g_hook->installed = 1;
        logf("clothes: pose hook in place (stub %p)", static_cast<void*>(g_hook->stub));
    }
    InterlockedExchangePointer(&g_hook->cb, reinterpret_cast<void*>(&poseCb));
    installCopies();
    return "";
}
// ---- the pose's copies: the pose job (which frame, map and owner a skeleton has) and the job that copies frames ------
// Simulated cloth (the loose part of sleeves, hems) works from copies of the frame, not from the skeleton: with the arms
// moved only in the pose, a shirt's lower sleeves stayed where they were. Sites and layouts from Kerosene (bodyshape.cpp,
// standing height): pose job +28 frame, +30 skeleton, +38 map, +40 owner; copy job +28 to, +30 from, +40 plain copy, +50
// floats' bytes, +58 owner. A copy gets the arms' new place where it holds exactly their rest places.
struct Site { const char* env; uint32_t rva; size_t n; uint8_t sig[16]; Hook* h; };
Site g_poseJob = {"WEIGHTSTAGES_POSEJOB_HOOK", 0x048AB3F0, 15, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0x41, 0x40}, nullptr};
Site g_copyJob = {"WEIGHTSTAGES_COPYJOB_HOOK", 0x048ADB00, 16, {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38}, nullptr};
void poseJobCb(uintptr_t job);
void copyJobCb(uintptr_t job);
std::string g_copyWhy;  // why the copies can't be had ("" when they can)
bool g_copyTried = false;
std::string installSite(Site& s, void (*cb)(uintptr_t)) {
    const uintptr_t target = g_base + s.rva;
    uint8_t jmp[24], now[24] = {};
    if (!s.h) {  // from before an Insert reload
        char v[40] = {};
        uint64_t m[2] = {};
        if (GetEnvironmentVariableA(s.env, v, sizeof v)) {
            const auto a = uintptr_t(_strtoui64(v, nullptr, 16));
            if (readable(a, sizeof(Hook)) && peek(a, m, sizeof m) && m[0] == kMagic && m[1] == target) s.h = reinterpret_cast<Hook*>(a);
        }
    }
    if (!peek(target, now, s.n)) return "unreadable";
    if (s.h && s.h->installed) {
        jumpBytes(s.h, jmp, s.n);
        if (memcmp(now, jmp, s.n) != 0) return "changed by something else";
    } else {
        if (memcmp(now, s.sig, s.n) != 0) return "not where 1.0.2.1 has it, or hooked by another mod";
        if (!s.h) {
            auto* h = static_cast<Hook*>(VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
            if (!h) return "no memory for the stub";
            build(h, target, s.n);
            FlushInstructionCache(GetCurrentProcess(), h, 0x1000);
            RtlAddFunctionTable(&h->rf, 1, reinterpret_cast<DWORD64>(h));
            char v[40];
            snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(h)));
            SetEnvironmentVariableA(s.env, v);
            s.h = h;
        }
        jumpBytes(s.h, jmp, s.n);
        bool ok = false;
        for (int i = 0; i < 20 && !ok; ++i) ok = patchQuiet(reinterpret_cast<uint8_t*>(target), jmp, s.n);
        if (!ok) return "a game thread stayed inside it";
        s.h->installed = 1;
    }
    InterlockedExchangePointer(&s.h->cb, reinterpret_cast<void*>(cb));
    return "";
}
void installCopies() {
    if (g_copyTried) return;
    g_copyTried = true;
    g_copyWhy = installSite(g_poseJob, &poseJobCb);
    if (g_copyWhy.empty()) g_copyWhy = installSite(g_copyJob, &copyJobCb);
    logf("clothes: the pose's copies %s%s", g_copyWhy.empty() ? "hooked (loose sleeves)" : "can't be had: ", g_copyWhy.c_str());
}
void detachSite(Site& s) {
    if (!s.h) return;
    InterlockedExchangePointer(&s.h->cb, nullptr);
    if (!waitOut(s.h->busy)) pinModule("a pose's copy is still being worked on");
}

void detach() {
    detachSite(g_copyJob);
    detachSite(g_poseJob);
    g_copyTried = false;
    if (!g_hook) return;
    InterlockedExchangePointer(&g_hook->cb, nullptr);
    if (!waitOut(g_hook->busy)) pinModule("a pose is still being worked on");
}

// ---- the skeleton (Kerosene's reading): +0 pose buffer (48 bytes a slot: rotation, translation, scale; n locals,
// then the root and the object-space ones, then the bone -> slot table), +0x1D0 rig bones, +0x1D4 all, +0x1D8 slots ----
struct Skel { uintptr_t obj = 0, buf = 0; int n = 0; uint32_t count = 0, parts = 0; uint64_t sig = 0; };
uint64_t partsSig(const uint64_t* part, uint32_t n) {
    uint64_t h = 1469598103934665603ull ^ n;
    for (uint32_t i = 0; i < n; ++i) h = (h ^ part[i]) * 1099511628211ull;
    return h;
}
uintptr_t guardedGetter(uintptr_t fn, uintptr_t ctx) {
    __try {
        return reinterpret_cast<uintptr_t (*)(uintptr_t)>(fn)(ctx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool openSkel(uintptr_t ped, Skel& s) {
    s = {};
    uintptr_t vt = 0, fn = 0;
    if (!ped || !rd(ped, vt) || !inImage(vt) || !rd(vt + 0xA8, fn) || !inImage(fn)) return false;
    const uintptr_t obj = guardedGetter(fn, ped);
    int32_t n = 0;
    uint32_t p = 0, n0 = 0;
    if (obj < 0x10000 || !rd(obj, s.buf) || !rd(obj + 0x14, p) || !rd(obj + 0x1D0, n0) || !rd(obj + 0x1D4, s.count) || !rd(obj + 0x1D8, n)) return false;
    if (n <= 0 || n > 2048 || s.count == 0 || s.count > 4096 || p == 0 || p > 48 || n0 > s.count) return false;
    s.n = n;
    if (!readable(s.buf, size_t(2 * n + 1) * 48 + size_t(s.count) * 4)) return false;
    uint64_t part[48] = {};
    if (!peek(obj + 0x18, part, p * 8)) return false;
    s.parts = p, s.sig = partsSig(part, p);
    s.obj = obj;
    return true;
}
uint32_t joaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
        h += uint8_t(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}
int boneIndex(uintptr_t skel, const char* name) {
    int ix = -1;
    __try {
        if (!reinterpret_cast<bool (*)(uintptr_t, uint32_t, int*)>(g_base + kBoneIndex)(skel, joaat(name), &ix)) ix = -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ix = -1;
    }
    return ix;
}
int slotOf(const Skel& s, int bone) {
    int16_t slot = -1;
    if (bone < 0 || bone >= int(s.count) || !rd(s.buf + size_t(2 * s.n + 1) * 48 + size_t(bone) * 2, slot) || slot < 0 || slot >= s.n) return -1;
    return slot;
}

// ---- sets: bound on the tick, read by the threads posing skeletons; three rotate, rebound at most every 100 ms ----
void rotate(const float* q, const float* v, float* o) {  // v turned by the rotation q (x, y, z, w)
    const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    o[0] = v[0] + q[3] * tx + q[1] * tz - q[2] * ty, o[1] = v[1] + q[3] * ty + q[2] * tx - q[0] * tz, o[2] = v[2] + q[3] * tz + q[0] * ty - q[1] * tx;
}
// d: a bone's 12 floats in the pose (rotation 0-3, place 4-6, scale 8-10). b: the game's own, l: what we wrote last.
struct Keep {
    float b[3] = {}, l[3] = {};
    bool seen = false;
    bool take(const float* d) {  // the game's value, unless it's still ours; true: a new one
        if (seen && d[0] == l[0] && d[1] == l[1] && d[2] == l[2]) return false;
        b[0] = d[0], b[1] = d[1], b[2] = d[2];
        return true;
    }
    void put(float* d, const float* v) { memcpy(d, v, 12), memcpy(l, v, 12), seen = true; }
};
struct Ent { bool arm = false, skin = false; float grow = 0, most = 0.1f;
    float follow = 0; int parent = -1, clav = -1, bone = -1;  // the share of the shoulder width it follows; its parent, the clavicle and itself (bones: their
                                                              // slots change whenever the game goes between its full and its light skeleton)
    float side = 0; int fore = -1;  // an upper arm: 1 left, -1 right; its forearm
    float t0[3] = {}, s0[3] = {}; Keep t, s; };
constexpr int kEnts = 1024;
constexpr int kSkels = 8;  // the played ped, its twins and the other character
// ---- belly physics: two damped springs per skeleton (upper and lower belly) after the method of Kerosene's bounce. The game has
// springs on the breasts and the butt only; the belly's bones just breathe. A bone of the belly takes a share of the
// springs' swing, mix: how much of it from the lower one.
struct Swing {
    uintptr_t skel = 0;
    int64_t last = 0;
    float dt = 0;
    bool on[2] = {};
    float x[2][3] = {}, v[2][3] = {}, off[2][3] = {};
    int64_t hipLast = 0;
    float hip[2] = {-90.f, -90.f};  // how far out each upper arm has to be to clear its hip, degrees (left, right), evened out
};
constexpr int kWobs = 160, kHipPoints = 8;
struct Wob { int bone = -1, parent = -1; float share = 0, mix = 0; Keep t; };
struct SkelSet { float shoulder = 0, turn = 0, belly = 0, hz = 3, zeta = 0.3f; Swing* swing = nullptr; int anchor[2] = {-1, -1}, above[2] = {-1, -1}, nw = 0; Wob w[kWobs];
    float gap = kNoGap;  // arms off the hips (metres); the bones for it, each side: upper arm, forearm, hand, clavicle; the hip's points and how far out of them it goes
    struct Side { int arm[4] = {-1, -1, -1, -1}, point[kHipPoints] = {}, np = 0; float more[kHipPoints] = {}; } hips[2];
   
    uintptr_t skel = 0; uint64_t sig = 0; uint32_t count = 0; int n = 0; Ent e[kEnts]; };
struct Set { bool wide = false; int ns = 0; SkelSet s[kSkels]; };
constexpr float kShrinkMost = 0.1f;        // nor one of the belly's skin further in
constexpr float kGrowMost = 0.05f;         // a garment bone is never moved further than this (metres)
Set g_sets[3];
int g_next = 0;
std::atomic<Set*> g_live{nullptr};
std::atomic<float> g_sunk{0.f};            // and a bone of its belly's skin in
std::atomic<float> g_moved{0.f};           // the furthest a garment bone of the played ped was moved, last pose (metres)

// The frame a skeleton is being posed from (the animation's values) and its bone -> value map: the game's pose job holds
// them in rsi and rdi across its call of the routine (game+48AB436); read back by unwinding out of our stub. Kerosene's
// method (hlJobFrame). False when something else called the routine.
constexpr uint32_t kPoseJobRet = 0x048AB43B;
std::atomic<int> g_inFrame{0};  // for the log: upper arms put into the frame, ever
bool jobFrame(uintptr_t skel, uintptr_t& frame, uintptr_t& map) {
    if (!g_hook) return false;
    const uintptr_t s0 = reinterpret_cast<uintptr_t>(g_hook->stub), s1 = s0 + sizeof g_hook->stub;
    CONTEXT c;
    RtlCaptureContext(&c);
    for (int i = 0; i < 10; ++i) {
        const bool inStub = c.Rip >= s0 && c.Rip < s1;
        DWORD64 base = 0, ef = 0;
        PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
        if (!rf) return false;
        void* hd = nullptr;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, rf, &c, &hd, &ef, nullptr);
        if (!inStub) continue;
        if (c.Rip != g_base + kPoseJobRet || c.Rbx != skel) return false;
        frame = uintptr_t(c.Rsi), map = uintptr_t(c.Rdi);
        return frame > 0x10000 && map > 0x10000 && (frame & 15) == 0;
    }
    return false;
}
// v in place of a bone's place in the frame; only where the frame holds what the routine has just read for that bone.
// The map: 12 bytes a bone, first the place's index (in floats; the high bit: the animation has none for it).
bool putFrame(uintptr_t frame, uintptr_t map, int bone, const float* was, const float* v) {
    if (bone < 0) return false;
    const uint16_t ix = *reinterpret_cast<const uint16_t*>(map + size_t(bone) * 12);
    if ((ix & 0x8000) || (ix & 3)) return false;
    float* f = reinterpret_cast<float*>(frame + size_t(ix) * 4);
    for (int a = 0; a < 3; ++a)
        if (!(std::fabs(f[a] - was[a]) < 1e-5f)) return false;
    memcpy(f, v, 12);
    return true;
}

// A rotation of ours carries a mark in its floats' lowest bits: frames are copied on, and what is done needn't be done again in each copy.
// (What the game takes back as its own pose loses it.)
constexpr uint32_t kMark[3] = {0xA5, 0x5A, 0x3C};
bool marked(const float* v) {
    uint32_t b[3];
    memcpy(b, v, 12);
    return (b[0] & 0xFF) == kMark[0] && (b[1] & 0xFF) == kMark[1] && (b[2] & 0xFF) == kMark[2];
}
// Arms Out: a hanging arm turned away from the body, in the clavicle's space, the same for both characters: x out along the
// shoulders, z down (left; up on the right), y back. Nothing in the game does that for a fat body (the same angle on Lucia from Low to our
// Max). Not so many degrees more but never closer than an angle: the game at times takes the pose it was given back as its own
// (blended and normalised anew, so no mark survives), and 0.16.0's degrees were added to it again: the arms jumped out. What is
// done here changes neither the arm's way forward nor the elbow's bend, on which the angle depends: done twice, it's the same.
// Bent, raised or reaching arms get less and then nothing: hands that hold or touch something stay.
// q: the upper arm's rotation, f: the forearm's; true: turned.
constexpr float kDeg = 0.01745329252f, kArmHangs = 14.f, kArmFades = 50.f;  // how far out a hanging arm is by itself
float fade(float v, float full, float none) {  // 1 up to full, 0 from none on
    const float t = std::min(1.f, std::max(0.f, (none - v) / (none - full)));
    return t * t * (3.f - 2.f * t);
}
bool unit(const float* q) {
    const float n = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    return n > 0.99f && n < 1.01f;  // (not a number: false)
}
std::atomic<int> g_turned{0};  // for the log
// hip: how far out the arm has to be to clear the hip (degrees), reached kHipEase before it touches. A least angle as well, and nothing
// added to it by nearness (0.24.0): given twice, that was 1.5 degrees more, and a frame now and then got it once. What makes the
// push soft is that the angle is evened out over time (hipAngles).
// A hand on the hip is meant to be there: the push goes as the elbow bends, sooner than Arms Out does.
constexpr float kHipEase = 1.5f, kHipBend = 35.f, kHipNoBend = 65.f;
bool turnOut(float* q, const float* f, float side, float turn, float hip) {
    if ((turn <= 0 && hip <= -90.f) || !unit(q) || !unit(f) || marked(q)) return false;
    const float ex[3] = {1.f, 0.f, 0.f};
    float d[3];
    rotate(q, ex, d);
    const float down = side * d[2];
    if (!(down > 0.05f)) return false;
    const float out = std::atan2(d[0], down) / kDeg, fwd = std::asin(std::min(1.f, std::fabs(d[1]))) / kDeg;
    const float bend = 2.f * std::acos(std::min(1.f, std::fabs(f[3]))) / kDeg;
    const float w = fade(fwd, 35.f, 75.f) * fade(bend, 45.f, 100.f);
    const float fades = (1.f - w) * kArmFades, least = std::max(out, turn > 0 && w > 0 ? kArmHangs + turn / kDeg - fades : -180.f);
    const float to = hip > -90.f ? std::max(least, hip + kHipEase) : least;
    if (!(out < to - 0.01f)) return false;
    const float h = 0.5f * side * std::min(to - out, 60.f) * kDeg, sn = std::sin(h), cs = std::cos(h);
    const float r[4] = {cs * q[0] + sn * q[2], cs * q[1] + sn * q[3], cs * q[2] - sn * q[0], cs * q[3] - sn * q[1]};  // (0, sn, 0, cs) * q
    memcpy(q, r, 16);
    uint32_t b[3];
    memcpy(b, q, 12);
    for (int a = 0; a < 3; ++a) b[a] = (b[a] & ~0xFFu) | kMark[a];
    memcpy(q, b, 12);
    return true;
}
// The same in a frame, where it holds both rotations. lim: its size in bytes.
bool turnFrame(uintptr_t frame, uintptr_t map, int bone, int fore, float side, float turn, float hip, size_t lim) {
    if (bone < 0 || fore < 0) return false;
    const uint16_t a = reinterpret_cast<const uint16_t*>(map + size_t(bone) * 12)[1], b = reinterpret_cast<const uint16_t*>(map + size_t(fore) * 12)[1];
    if (((a | b) & 0x8000) || ((a | b) & 3) || size_t(a) * 4 + 16 > lim || size_t(b) * 4 + 16 > lim) return false;
    return turnOut(reinterpret_cast<float*>(frame + size_t(a) * 4), reinterpret_cast<const float*>(frame + size_t(b) * 4), side, turn, hip);
}

std::atomic<float> g_swung{0.f};  // the belly's furthest swing since the last log line (metres)
std::atomic<int64_t> g_testClock{0};  // the offline test's time (microseconds); 0: the real clock
double clockNow() {
    if (const int64_t t = g_testClock.load(std::memory_order_relaxed)) return double(t) * 1e-6;
    static const double f = [] { LARGE_INTEGER q; QueryPerformanceFrequency(&q); return 1.0 / double(q.QuadPart); }();
    LARGE_INTEGER q;
    QueryPerformanceCounter(&q);
    return double(q.QuadPart) * f;
}
constexpr float kSwingMost = 0.06f;  // metres the belly may leave its place at 100 %; nearing it, it gives less and less
// One step of a belly's springs. to: where the animation has the upper and the lower belly; hz, zeta: how fast it swings, how soon it rests.
void swingStep(Swing& w, const float to[2][3], const bool has[2], float amount, float hz, float zeta) {
    const double now = clockNow();
    const double gone = w.last ? now - double(w.last) * 1e-6 : 0;
    if (w.last && gone >= 0 && gone < 0.002) return;  // the same frame posed again: the same swing
    w.last = int64_t(now * 1e6);
    const bool fresh = gone <= 0 || gone > 0.25;       // the first time, or the game stood still
    // The pose comes earlier in one frame and later in the next: evened out, or that alone would shake it.
    const float g = std::min(float(gone), 1.f / 15);
    w.dt = fresh ? 0.f : w.dt <= 0 || g > 2.f * w.dt || g < 0.5f * w.dt ? g : w.dt + (g - w.dt) * 0.2f;
    for (int i = 0; i < 2; ++i) {
        float* x = w.x[i];
        float* v = w.v[i];
        const float* p = to[i];
        const float d2 = (x[0] - p[0]) * (x[0] - p[0]) + (x[1] - p[1]) * (x[1] - p[1]) + (x[2] - p[2]) * (x[2] - p[2]);
        if (!has[i] || !std::isfinite(p[0] + p[1] + p[2])) {
            w.on[i] = false;
            for (float& o : w.off[i]) o = 0;
            continue;
        }
        if (fresh || !w.on[i] || !(d2 < 0.09f)) {  // (another pose altogether: from rest)
            for (int a = 0; a < 3; ++a) x[a] = p[a], v[a] = 0;
            w.on[i] = true;
        }
        const float om = 6.2831853f * hz * (i == 0 ? 1.2f : 1.f), k = om * om, c = 2.f * zeta * om;  // the upper belly is tighter
        const int steps = std::max(1, int(std::ceil(w.dt * 240.f)));
        const float h = w.dt / steps;
        for (int n = 0; n < steps && h > 0; ++n)
            for (int a = 0; a < 3; ++a) v[a] += (k * (p[a] - x[a]) - c * v[a]) * h, x[a] += v[a] * h;
        // Limited first, then the stage's share of it: the other way round a tenth of a run's swing was still half of the most.
        float o[3] = {x[0] - p[0], x[1] - p[1], x[2] - p[2]};
        const float len = std::sqrt(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        if (!std::isfinite(len)) { w.on[i] = false, o[0] = o[1] = o[2] = 0; }
        const float less = len > 1e-6f && std::isfinite(len) ? kSwingMost * std::tanh(len / kSwingMost) / len : 1.f;
        for (int a = 0; a < 3; ++a) w.off[i][a] = o[a] * less * amount;
    }
}

// How far out each upper arm has to be for the arm to clear its hip now, from the bones' places the routine has just made: in the
// clavicle's space, from the shoulder, the angle to each point of the hip (with the gap) against the arm's own at the same
// distance. The upper arm's angle itself doesn't come into it, so an arm already pushed gives the same.
template <class At> void hipAngles(const SkelSet& k, const float* obj, At slotNow, Swing& w) {
    const double now = clockNow(), gone = w.hipLast ? now - double(w.hipLast) * 1e-6 : 1;
    if (gone >= 0 && gone < 0.002) return;
    w.hipLast = int64_t(now * 1e6);
    for (int s = 0; s < 2; ++s) {
        const SkelSet::Side& h = k.hips[s];
        const float g = s == 0 ? 1.f : -1.f;
        float want = -90.f;
        int at[4];
        bool ok = true;
        for (int i = 0; i < 4; ++i) at[i] = slotNow(h.arm[i]), ok = ok && at[i] >= 0;
        if (ok) {
            const float* S = obj + size_t(at[0]) * 12 + 4;
            const float* c = obj + size_t(at[3]) * 12;
            const float back[4] = {-c[0], -c[1], -c[2], c[3]};
            auto seen = [&](int slot, float* v) { const float* p = obj + size_t(slot) * 12 + 4; const float d[3] = {p[0] - S[0], p[1] - S[1], p[2] - S[2]}; rotate(back, d, v); };
            auto far_ = [](const float* v) { return std::sqrt(v[0] * v[0] + v[2] * v[2]); };
            auto angle = [&](const float* v) { return std::atan2(v[0], g * v[2]) / kDeg; };
            float E[3], H[3];
            seen(at[1], E), seen(at[2], H);
            const float e = far_(E), f = far_(H), up = angle(E);
            for (int i = 0; i < h.np && f > e + 0.02f; ++i) {
                const int slot = slotNow(h.point[i]);
                if (slot < 0) continue;
                float P[3];
                seen(slot, P);
                P[0] += h.more[i] + k.gap;
                const float r = far_(P);
                if (!std::isfinite(r) || r > f + 0.1f || r < 0.1f) continue;  // (below the fingers)
                const float t = std::min(1.4f, std::max(0.f, (r - e) / (f - e)));
                const float A[3] = {E[0] + (H[0] - E[0]) * t, 0, E[2] + (H[2] - E[2]) * t};
                const float a = angle(P) - (angle(A) - up);
                if (std::isfinite(a)) want = std::max(want, std::min(55.f, a));
            }
            // reaching forward or back, or bent (a hand on the hip): less, then nothing. Here, so that it's evened out as well.
            const float lu = std::sqrt(E[0] * E[0] + E[1] * E[1] + E[2] * E[2]), D[3] = {H[0] - E[0], H[1] - E[1], H[2] - E[2]}, lf = std::sqrt(D[0] * D[0] + D[1] * D[1] + D[2] * D[2]);
            if (lu > 0.05f && lf > 0.05f && want > -89.f) {
                const float bend = std::acos(std::min(1.f, std::max(-1.f, (E[0] * D[0] + E[1] * D[1] + E[2] * D[2]) / (lu * lf)))) / kDeg, fwd = std::asin(std::min(1.f, std::fabs(E[1]) / lu)) / kDeg;
                want = std::max(-89.f, want - (1.f - fade(fwd, 35.f, 75.f) * fade(bend, kHipBend, kHipNoBend)) * kArmFades);
            }
        }
        // out at once when a hip comes, back more slowly
        const float slow = want > w.hip[s] ? 0.08f : 0.16f;
        if (gone > 0.25 || gone < 0) w.hip[s] = want;
        else if (w.hip[s] < want - kArmFades) w.hip[s] = want - kArmFades;  // (from nowhere near: eased in from there)
        else w.hip[s] += std::min(140.f * float(gone), std::max(-60.f * float(gone), (want - w.hip[s]) * (1.f - std::exp(-float(gone) / slow))));  // degrees a second at most
    }
}

void pose(uintptr_t skel) {
    Set* S = g_live.load(std::memory_order_acquire);
    if (!S) return;
    SkelSet* k = nullptr;
    for (int i = 0; i < S->ns && !k; ++i)
        if (S->s[i].skel == skel) k = &S->s[i];
    if (!k) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    const uint32_t parts = *reinterpret_cast<uint32_t*>(skel + 0x14);
    // other clothes since it was bound: the bones and rest places aren't theirs (bound again by the tick)
    if (!buf || n <= 0 || n > 2048 || *reinterpret_cast<uint32_t*>(skel + 0x1D4) != k->count || parts > 48 || partsSig(reinterpret_cast<const uint64_t*>(skel + 0x18), parts) != k->sig) return;
    // Where each bone lies now: the game goes between a full and a light skeleton (far off, out of view) many times a second
    // at times; bound by slots, everything here was left out until the tick had bound it again (the arms jumped).
    const int16_t* at = reinterpret_cast<const int16_t*>(buf + size_t(2 * n + 1) * 48);
    auto slotNow = [&](int bone) { return bone >= 0 && bone < int(k->count) && at[bone] < n ? int(at[bone]) : -1; };
    for (int i = 0; i < k->nw; ++i) {  // a bone the game hasn't posed anew: without our swing first
        Wob& w = k->w[i];
        const int slot = w.t.seen ? slotNow(w.bone) : -1;
        float* d = slot >= 0 ? reinterpret_cast<float*>(buf + size_t(slot) * 48) + 4 : nullptr;
        if (d && d[0] == w.t.l[0] && d[1] == w.t.l[1] && d[2] == w.t.l[2]) memcpy(d, w.t.b, 12);
    }
    bool wrote = false;
    float most = 0, sunk = 0;
    uintptr_t frame = 0, map = 0;
    int asked = 0;  // the frame: 1 known, -1 not to be had
    const bool hips = k->gap > kNoGap && k->swing;
    if (hips) hipAngles(*k, reinterpret_cast<const float*>(buf + size_t(n + 1) * 48), slotNow, *k->swing);
    for (int i = 0; i < k->n; ++i) {
        Ent& e = k->e[i];
        const int slot = slotNow(e.bone);
        if (slot < 0) continue;
        float* d = reinterpret_cast<float*>(buf + size_t(slot) * 48);
        if (e.arm) {
            // The upper arm further out along its own line, from its rest place (the game never moves it from there): a
            // frame that still holds ours adds nothing. It goes into the frame too: clothes that are simulated (loose
            // sleeves) are worked out from copies of the frame, and stayed at the old width inside the arms.
            if (asked == 0) asked = jobFrame(skel, frame, map) ? 1 : -1;
            if (k->turn > 0 || hips) {
                const int fore = slotNow(e.fore);
                if (fore >= 0) {
                    const float* f = reinterpret_cast<const float*>(buf + size_t(fore) * 48);
                    float q[4];
                    memcpy(q, d, 16);
                    if (turnOut(d, f, e.side, k->turn, hips ? k->swing->hip[e.side > 0 ? 0 : 1] : -90.f)) {
                        wrote = true;
                        g_turned.fetch_add(1, std::memory_order_relaxed);
                        // the frame only where it holds what the routine has just read
                        const uint16_t ix = asked > 0 ? reinterpret_cast<const uint16_t*>(map + size_t(e.bone) * 12)[1] : uint16_t(0x8000);
                        if (!(ix & 0x8003) && memcmp(reinterpret_cast<const void*>(frame + size_t(ix) * 4), q, 16) == 0)
                            memcpy(reinterpret_cast<void*>(frame + size_t(ix) * 4), d, 16);
                    }
                }
            }
            if (k->shoulder == 0) continue;
            const float* b = e.t0;
            const float al = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
            if (!std::isfinite(al) || al < 0.01f) continue;
            const float kk = 1.f + k->shoulder / al;
            const float v[3] = {b[0] * kk, b[1] * kk, b[2] * kk};
            if (asked > 0 && putFrame(frame, map, e.bone, d + 4, v)) g_inFrame.fetch_add(1, std::memory_order_relaxed);
            memcpy(d + 4, v, 12);
            wrote = true;
            continue;
        }
        e.t.take(d + 4);
        const float* b = e.t.b;
        float m[3] = {(b[0] - e.t0[0]) * e.grow, (b[1] - e.t0[1]) * e.grow, (b[2] - e.t0[2]) * e.grow};
        const float len = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
        if (!std::isfinite(len)) continue;
        const float cap = e.grow < 0 ? kShrinkMost : kGrowMost;
        if (len > cap)
            for (float& x : m) x *= cap / len;
        float v[3] = {b[0] + m[0], b[1] + m[1], b[2] + m[2]};
        const int parent = e.follow > 0 && k->shoulder != 0 ? slotNow(e.parent) : -1, clav = parent >= 0 ? slotNow(e.clav) : -1;
        if (clav >= 0) {
            // along the clavicle's line (its x axis), in the parent's space; the routine has just made the object-space bones
            const float* p = reinterpret_cast<const float*>(buf + size_t(n + 1 + parent) * 48);
            const float* c = reinterpret_cast<const float*>(buf + size_t(n + 1 + clav) * 48);
            const float x[3] = {1.f, 0.f, 0.f}, back[4] = {-p[0], -p[1], -p[2], p[3]};
            float line[3], in[3];
            rotate(c, x, line), rotate(back, line, in);
            for (int a = 0; a < 3; ++a) {
                const float go = std::fabs(p[8 + a]) > 0.05f ? in[a] / p[8 + a] * k->shoulder * e.follow : 0.f;
                if (std::isfinite(go) && std::fabs(go) < 0.3f) v[a] += go;
            }
        }
        e.t.put(d + 4, v);
        if (e.skin) sunk = std::max(sunk, std::min(len, cap));
        else if (e.grow > 0) most = std::max(most, std::min(len, cap));
        e.s.take(d + 8);
        float sc[3];
        bool ok = true;
        for (int a = 0; a < 3; ++a) {
            sc[a] = e.s.b[a] + std::min(e.most, std::max(-e.most, (e.s.b[a] - e.s0[a]) * e.grow));
            ok = ok && std::isfinite(sc[a]);
        }
        if (ok) e.s.put(d + 8, sc);
        wrote = true;
    }
    if (k->belly > 0 && k->swing && k->nw) {
        // The bones above the belly's aren't moved here, so their object-space places, just made by the routine, hold.
        float to[2][3] = {};
        bool has[2] = {};
        for (int i = 0; i < 2; ++i) {
            const int a = slotNow(k->anchor[i]), up = slotNow(k->above[i]);
            if (a < 0 || up < 0) continue;
            const float* d = reinterpret_cast<const float*>(buf + size_t(a) * 48);
            const float* P = reinterpret_cast<const float*>(buf + size_t(n + 1 + up) * 48);
            const float in[3] = {d[4] * P[8], d[5] * P[9], d[6] * P[10]};
            rotate(P, in, to[i]);
            for (int c = 0; c < 3; ++c) to[i][c] += P[4 + c];
            has[i] = true;
        }
        Swing& w = *k->swing;
        swingStep(w, to, has, k->belly, k->hz, k->zeta);
        for (int i = 0; i < k->nw; ++i) {
            Wob& b = k->w[i];
            const int slot = slotNow(b.bone), up = slotNow(b.parent);
            if (slot < 0 || up < 0) continue;
            const float* P = reinterpret_cast<const float*>(buf + size_t(n + 1 + up) * 48);
            float o[3], in[3];
            for (int a = 0; a < 3; ++a) o[a] = (w.off[0][a] * (1.f - b.mix) + w.off[1][a] * b.mix) * b.share;
            const float back[4] = {-P[0], -P[1], -P[2], P[3]};
            rotate(back, o, in);
            float* d = reinterpret_cast<float*>(buf + size_t(slot) * 48) + 4;
            float v[3];
            bool ok = true;
            for (int a = 0; a < 3; ++a) v[a] = d[a] + (std::fabs(P[8 + a]) > 0.05f ? in[a] / P[8 + a] : 0.f), ok = ok && std::isfinite(v[a]) && std::fabs(v[a] - d[a]) < 0.3f;
            if (!ok) continue;
            memcpy(b.t.b, d, 12);
            b.t.put(d, v);
            wrote = true;
        }
        float far2 = 0;
        for (const float* o : {w.off[0], w.off[1]}) far2 = std::max(far2, o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
        const float now = std::sqrt(far2);
        if (now > g_swung.load(std::memory_order_relaxed)) g_swung.store(now, std::memory_order_relaxed);
    }
    if (wrote) reinterpret_cast<void (*)(uintptr_t)>(g_base + kSkelUpdate)(skel);
    if (k == &S->s[0]) g_moved.store(most, std::memory_order_relaxed), g_sunk.store(sunk, std::memory_order_relaxed);
}
void poseCb(uintptr_t skel) {
    __try {
        menuTick();
        pose(skel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_live.store(nullptr);
        g_fault.store(true);
    }
}

// Whose copies are ours: the owner of each bound skeleton's pose jobs, with the maps they use.
struct Owner { uintptr_t owner = 0, skel = 0, map[4] = {}; int maps = 0, bone[2] = {-1, -1}, fore[2] = {-1, -1}; float rest[2][3] = {}, to[2][3] = {}, side[2] = {}, turn = 0; const Swing* hips = nullptr; bool shared = false; };
Owner g_own[kSkels];
std::atomic_flag g_ownLock = ATOMIC_FLAG_INIT;
struct OwnLock {
    OwnLock() { while (g_ownLock.test_and_set(std::memory_order_acquire)) _mm_pause(); }
    ~OwnLock() { g_ownLock.clear(std::memory_order_release); }
};
std::atomic<int> g_copies{0}, g_sharedOwner{0};  // for the log: copies given the arms' place; owners that aren't one body's
// Those whose skeleton isn't in the list any more. The others stay: without its owner a body's next frame is copied with the
// arms as the game has them, and the shoulders' bones are worked out from that (they jumped for a frame).
void forgetOwners(const uintptr_t* keep, size_t n) {
    OwnLock lk;
    for (Owner& o : g_own) {
        bool in = false;
        for (size_t i = 0; i < n; ++i) in = in || (o.skel && keep[i] == o.skel);
        if (!in) o = Owner{};
        else o.shared = false;  // found out again if it still is
    }
}
void poseJob(uintptr_t job) {
    Set* S = g_live.load(std::memory_order_acquire);
    if (!S || !S->wide) return;
    const uintptr_t skel = *reinterpret_cast<const uintptr_t*>(job + 0x30), map = *reinterpret_cast<const uintptr_t*>(job + 0x38),
                    owner = *reinterpret_cast<const uintptr_t*>(job + 0x40);
    if (!skel || !map || !owner) return;
    const SkelSet* k = nullptr;
    for (int i = 0; i < S->ns && !k; ++i)
        if (S->s[i].skel == skel) k = &S->s[i];
    OwnLock lk;
    if (!k) {  // somebody else's: an owner of several bodies can't tell their copies apart
        for (Owner& o : g_own)
            if (o.owner == owner && !o.shared) o.shared = true, g_sharedOwner.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (k->shoulder == 0 && k->turn <= 0 && k->gap == kNoGap) return;
    Owner* o = nullptr;
    for (Owner& x : g_own)
        if (x.skel == skel) o = &x;
    for (Owner& x : g_own)
        if (!o && !x.skel) o = &x;
    if (!o) o = &g_own[0], *o = Owner{};
    if (o->owner != owner) *o = Owner{}, o->owner = owner, o->skel = skel;
    int arms = 0;
    o->turn = k->turn, o->hips = k->gap > kNoGap ? k->swing : nullptr;
    for (int i = 0; i < k->n && arms < 2; ++i) {
        const Ent& e = k->e[i];
        if (!e.arm) continue;
        const float al = std::sqrt(e.t0[0] * e.t0[0] + e.t0[1] * e.t0[1] + e.t0[2] * e.t0[2]);
        const float kk = al > 0.01f ? 1.f + k->shoulder / al : 1.f;
        o->bone[arms] = e.bone, o->fore[arms] = e.fore, o->side[arms] = e.side;
        for (int a = 0; a < 3; ++a) o->rest[arms][a] = e.t0[a], o->to[arms][a] = e.t0[a] * kk;
        ++arms;
    }
    if (arms < 2) o->bone[arms] = -1;
    bool known = false;
    for (int i = 0; i < o->maps; ++i) known = known || o->map[i] == map;
    if (!known) {
        if (o->maps == 4) memmove(o->map, o->map + 1, 3 * sizeof o->map[0]), o->maps = 3;
        o->map[o->maps++] = map;
    }
}
// Both arms of a frame from their rest places to the new ones, and turned out, where the frame has them already: the game copies the arms first, works the clothes' bones out into that copy, and then copies it
// on, for the cloth among others. Nothing unless both arms are there, at rest or moved. lim: the frame's size in bytes.
bool putArms(uintptr_t frame, size_t lim, const Owner& o) {
    for (int m = 0; m < o.maps; ++m) {
        float* f[2] = {};
        int rest = 0, moved = 0;
        for (int s = 0; s < 2; ++s) {
            if (o.bone[s] < 0) return false;
            const uint16_t ix = *reinterpret_cast<const uint16_t*>(o.map[m] + size_t(o.bone[s]) * 12);
            if ((ix & 0x8000) || (ix & 3) || size_t(ix) * 4 + 12 > lim) break;
            f[s] = reinterpret_cast<float*>(frame + size_t(ix) * 4);
            auto at = [&](const float* p) { return std::fabs(f[s][0] - p[0]) < 1e-5f && std::fabs(f[s][1] - p[1]) < 1e-5f && std::fabs(f[s][2] - p[2]) < 1e-5f; };
            if (at(o.rest[s])) ++rest;
            else if (at(o.to[s])) ++moved;
        }
        if (rest != 2 && moved != 2) continue;
        if (rest == 2) memcpy(f[0], o.to[0], 12), memcpy(f[1], o.to[1], 12);
        bool turned = false;
        for (int s = 0; s < 2 && (o.turn > 0 || o.hips); ++s) turned = turnFrame(frame, o.map[m], o.bone[s], o.fore[s], o.side[s], o.turn, o.hips ? o.hips->hip[o.side[s] > 0 ? 0 : 1] : -90.f, lim) || turned;
        return turned || rest == 2;
    }
    return false;
}
void copyJob(uintptr_t job) {
    Set* S = g_live.load(std::memory_order_acquire);
    if (!S || !S->wide) return;
    const uintptr_t owner = *reinterpret_cast<const uintptr_t*>(job + 0x58), to = *reinterpret_cast<const uintptr_t*>(job + 0x28);
    if (owner < 0x10000 || to < 0x10000 || (to & 3) || !*reinterpret_cast<const uint8_t*>(job + 0x40)) return;
    OwnLock lk;
    for (const Owner& o : g_own)
        if (o.owner == owner && !o.shared && putArms(to, *reinterpret_cast<const uint32_t*>(job + 0x50), o)) {
            g_copies.fetch_add(1, std::memory_order_relaxed);
            return;
        }
}
// A fault: the copies are left alone for the rest of the session (a lock held at the fault is given back).
std::atomic<bool> g_copyFault{false};
void copyFaulted() {
    g_copyFault.store(true);
    g_ownLock.clear(std::memory_order_release);
}
void poseJobCb(uintptr_t job) {
    if (g_copyFault.load(std::memory_order_relaxed)) return;
    __try {
        poseJob(job);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        copyFaulted();
    }
}
void copyJobCb(uintptr_t job) {
    if (g_copyFault.load(std::memory_order_relaxed)) return;
    __try {
        copyJob(job);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        copyFaulted();
    }
}

// The shoulder width a stage gets (centimetres).
float stageShoulder(int who, int stage) {
    if (stage <= kVanillaMax) return 0.f;
    if (who == LUCIA)
        return stage <= 7 ? lerp(0.f, g_luciaMed.shoulder, (stage - 3) / 4.f) : lerp(g_luciaMed.shoulder, g_luciaMax.shoulder, std::min(1.f, (stage - 7) / 6.f));
    return lerp(0.f, g_jasonMax.shoulder, std::min(1.f, (stage - 3) / 10.f));
}
// How far a stage's arms hang out (degrees).
float stageArmsOut(int who, int stage) {
    if (stage <= kVanillaMax) return 0.f;
    if (who == LUCIA)
        return std::min(kArmsOutMax, stage <= 7 ? lerp(0.f, g_luciaMed.armsOut, (stage - 3) / 4.f) : lerp(g_luciaMed.armsOut, g_luciaMax.armsOut, (stage - 7) / 6.f));
    return std::min(kArmsOutMax, lerp(0.f, g_jasonMax.armsOut, (stage - 3) / 10.f));  // ShadesMenu: the arms go on turning out above Max
}
// The gap a stage keeps between arms and hips (centimetres), kNoGap: none asked for.
float stageHips(int who, int stage) {
    if (stage <= kVanillaMax) return kNoGap;
    if (who == JASON) return g_jasonMax.hipsGap;
    const float a = g_luciaMed.hipsGap, b = g_luciaMax.hipsGap;
    if (a == kNoGap || b == kNoGap) return stage <= 7 ? a : b;
    return stage <= 7 ? a : lerp(a, b, std::min(1.f, (stage - 7) / 6.f));
}
// How a stage's belly swings: not at all up to the game's Max, then towards the shape files' like the body.
BellyMove stageBelly(int who, int stage) {
    if (stage <= kVanillaMax) return BellyMove{};
    auto mix = [](const BellyMove& a, const BellyMove& b, float t) { return BellyMove{lerp(a.swing, b.swing, t), lerp(a.soft, b.soft, t), lerp(a.rest, b.rest, t)}; };
    auto from0 = [&](const BellyMove& b, float t) { return mix(BellyMove{0.f, b.soft, b.rest}, b, t); };
    if (who == LUCIA) return stage <= 7 ? from0(g_luciaMed.belly, (stage - 3) / 4.f) : mix(g_luciaMed.belly, g_luciaMax.belly, std::min(1.f, (stage - 7) / 6.f));  // ShadesMenu: the swing stays Max's above it
    return from0(g_jasonMax.belly, std::min(1.f, (stage - 3) / 10.f));
}
// The face a stage gets: none up to the game's Max, then towards the shape files' like the body.
Face stageFace(int who, int stage) {
    Face f{};
    if (stage <= kVanillaMax) return f;
    for (int i = 0; i < NF; ++i)
        if (who == LUCIA) f[i] = stage <= 7 ? g_luciaMed.face[i] * (stage - 3) / 4.f : lerp(g_luciaMed.face[i], g_luciaMax.face[i], (stage - 7) / 6.f);
        else f[i] = g_jasonMax.face[i] * (stage - 3) / 10.f;
    for (int i = 0; i < NF; ++i) f[i] = std::min(kFaceMost, std::max(-kFaceMost, f[i]));  // ShadesMenu: the face goes on above Max
    return f;
}
// A garment's bone: GM_ and a layer (L00.., U00.., BRA, or SRFL: things worn on top of clothes), not GM_CULL.
bool garmentName(const char* s) {
    if (_strnicmp(s, "gm_", 3) != 0) return false;
    s += 3;
    if (_strnicmp(s, "bra_", 4) == 0 || _strnicmp(s, "srfl_", 5) == 0) return true;
    return (s[0] == 'L' || s[0] == 'l' || s[0] == 'U' || s[0] == 'u') && s[1] == '0' && s[2] >= '0' && s[2] <= '9' && s[3] == '_';
}

// ---- which garment a part is from, and how much larger each garment is ------------------------------------------
// Garments bring standard sets of bones (parts): GM_U01 torso, elbows, forearms (tops, dresses), GM_L01 (bottoms, dresses),
// GM_Bra. Two garments with the same set share one part on the skeleton, the last one's (game+47AF200), so one size goes
// for a layer: the largest of what the garments in it want. A part lies in its model's file right behind the model
// ({.., +0x18 its first part, .., +0xA8 name}; parts 0x80 apart), and the name tells the garment:
// "dressmini_fr1_013_slim_high_full.#dr". Colours of a garment share the model. The other garments of a layer are known by
// their items (the ped's MetaPed list, as Kerosene's metaped.cpp reads it), once each was seen as the part's owner.
enum Layer { TOP = 0, BOTTOM = 1, BRA = 2, LAYERS = 3 };
struct Fit { float size = -1, belly = -1, under = -1, chest = -1, butt = -1, hips = -1, love = -1, arms = -1; };
// under, chest, butt: the belly's, the breasts' and the butt's skin below it, this much smaller; hips: its own hips and butt, smaller;
// arms: the arms' skin below its sleeves, smaller; love: the shape's love handles, smaller on both (body.love_handles);
                                                      // percent; below 0: not set, the kind's default
std::map<std::string, Fit> g_fits;                    // by garment ("dressmini_fr1_013")
std::map<uint32_t, std::string> g_items;              // item -> its model's name
bool g_fitsDirty = false;
int g_version = 0;                                    // counts changes of any size
constexpr float kUnderDefault = 5.f, kUnderMost = 50.f;
constexpr float kDressButt = 10.f, kDressHips = 15.f;
enum Zone { BELLY = 0, CHEST = 1, BUTT = 2, ARMS = 3, ZONES = 4 };
// The skin of the belly's front and of the breasts hangs on these bones of the body (ambient_femalebody / malebody), each
// with its share of Belly Under / Chest Under: what the shape does to them is taken back by that much. Dresses have no
// weight on the belly's and little on the breasts' (the neckline's edge), so the skin below goes in, not the dress. Of the
// breasts only the bones the shape moves outward: the others would come out.
struct SkinBone { const char* name; float share; Zone zone; };
const SkinBone kSkin[] = {{"BM_Stomach", 1.f, BELLY}, {"BM_Stomach_low", 1.f, BELLY}, {"BM_Stomach_L_low", 1.f, BELLY}, {"BM_Stomach_R_low", 1.f, BELLY},
                          {"BM_StomachUpper", 0.8f, BELLY}, {"BM_pelvisFront", 0.8f, BELLY}, {"BM_L_Spine1", 0.5f, BELLY}, {"BM_R_Spine1", 0.5f, BELLY},
                          {"BM_L_Spine0", 0.5f, BELLY}, {"BM_R_Spine0", 0.5f, BELLY},
                          {"BM_L_Breast", 1.f, CHEST}, {"BM_R_Breast", 1.f, CHEST}, {"SEC_L_Mid_Breast", 1.f, CHEST}, {"SEC_R_Mid_Breast", 1.f, CHEST},
                          {"BM_L_Butt", 1.f, BUTT}, {"BM_R_Butt", 1.f, BUTT}, {"BM_pelvisRear", 1.f, BUTT}, {"BM_L_Pelvis", 0.5f, BUTT},
                          {"BM_R_Pelvis", 0.5f, BUTT}, {"BM_L_Thigh", 0.5f, BUTT}, {"BM_R_Thigh", 0.5f, BUTT},
                          {"BM_L_UpperArm", 1.f, ARMS}, {"BM_L_UpperArmLo", 1.f, ARMS}, {"BM_L_Bicep", 1.f, ARMS}, {"BM_L_Tricep", 1.f, ARMS},
                          {"BM_L_DeltoidMid", 1.f, ARMS}, {"BM_L_DeltoidFront", 1.f, ARMS}, {"BM_L_DeltoidBack", 1.f, ARMS}, {"BM_L_DeltoidDefinition", 1.f, ARMS},
                          {"BM_R_UpperArm", 1.f, ARMS}, {"BM_R_UpperArmLo", 1.f, ARMS}, {"BM_R_Bicep", 1.f, ARMS}, {"BM_R_Tricep", 1.f, ARMS},
                          {"BM_R_DeltoidMid", 1.f, ARMS}, {"BM_R_DeltoidFront", 1.f, ARMS}, {"BM_R_DeltoidBack", 1.f, ARMS}, {"BM_R_DeltoidDefinition", 1.f, ARMS}};

// "dressmini_fr1_013_slim_high_full.#dr" -> "dressmini_fr1_013": up to the number after the sex ("_fr1_", "_mr1_").
std::string garmentOf(const std::string& name) {
    for (size_t i = 0; i + 5 < name.size(); ++i)
        if (name[i] == '_' && (name[i + 1] == 'f' || name[i + 1] == 'm') && isalpha(uint8_t(name[i + 2])) && isdigit(uint8_t(name[i + 3])) && name[i + 4] == '_') {
            size_t e = i + 5;
            while (e < name.size() && isalnum(uint8_t(name[e]))) ++e;
            return name.substr(0, e);
        }
    return name.substr(0, name.find('.'));
}
// "player_story000_00_tshirtcrop_fr1_000.." -> "tshirtcrop"
std::string kindOf(const std::string& name) {
    const std::string g = garmentOf(name);
    size_t e = g.size();
    for (int k = 0; k < 2; ++k) e = e ? g.rfind('_', e - 1) : std::string::npos, e = e == std::string::npos ? 0 : e;
    if (!e) return g;
    const size_t b = g.rfind('_', e - 1);
    return g.substr(b == std::string::npos ? 0 : b + 1, e - (b == std::string::npos ? 0 : b + 1));
}
bool starts(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }
// What a garment without sizes of its own gets: below dresses the belly and the breasts go in a little;
// bottoms fit as they are.
Fit defaultFit(const std::string& name) {
    const std::string k = kindOf(name);
    if (starts(k, "dress") || starts(k, "shirtdress")) return {0.f, 0.f, kUnderDefault, kUnderDefault, kDressButt, kDressHips, 0.f, 0.f};
    for (const char* p : {"pants", "shorts", "skirt"})
        if (starts(k, p)) return {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    return {0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
}
Fit fitOf(const std::string& name) {
    Fit f = defaultFit(name);
    auto it = g_fits.find(garmentOf(name));
    if (it != g_fits.end()) {
        if (it->second.size >= 0) f.size = it->second.size;
        if (it->second.belly >= 0) f.belly = it->second.belly;
        if (it->second.under >= 0) f.under = it->second.under;
        if (it->second.chest >= 0) f.chest = it->second.chest;
        if (it->second.butt >= 0) f.butt = it->second.butt;
        if (it->second.hips >= 0) f.hips = it->second.hips;
        if (it->second.love >= 0) f.love = it->second.love;
        if (it->second.arms >= 0) f.arms = it->second.arms;
    }
    return f;
}
void saveFits() {
    std::ofstream f(g_dir + "garments.ini", std::ios::trunc);
    if (!f) return;
    f << "# Heavy Weight: clothes per garment, percent. size, belly: larger than the body. under, chest, butt, arms: the skin\n"
         "# smaller below it. hips: the garment smaller there. love: less of the shape's love handles while worn. Delete a line for the default. While the game runs: Tools > Reload Settings Files after a change.\n";
    char b[64];
    for (auto& g : g_fits) {
        if (g.second.size >= 0) snprintf(b, sizeof b, "%g", double(g.second.size)), f << "size." << g.first << "=" << b << "\n";
        if (g.second.belly >= 0) snprintf(b, sizeof b, "%g", double(g.second.belly)), f << "belly." << g.first << "=" << b << "\n";
        if (g.second.under >= 0) snprintf(b, sizeof b, "%g", double(g.second.under)), f << "under." << g.first << "=" << b << "\n";
        if (g.second.chest >= 0) snprintf(b, sizeof b, "%g", double(g.second.chest)), f << "chest." << g.first << "=" << b << "\n";
        if (g.second.butt >= 0) snprintf(b, sizeof b, "%g", double(g.second.butt)), f << "butt." << g.first << "=" << b << "\n";
        if (g.second.hips >= 0) snprintf(b, sizeof b, "%g", double(g.second.hips)), f << "hips." << g.first << "=" << b << "\n";
        if (g.second.love >= 0) snprintf(b, sizeof b, "%g", double(g.second.love)), f << "love." << g.first << "=" << b << "\n";
        if (g.second.arms >= 0) snprintf(b, sizeof b, "%g", double(g.second.arms)), f << "arms." << g.first << "=" << b << "\n";
    }
    f << "# Items seen and their models.\n";
    for (auto& i : g_items) snprintf(b, sizeof b, "item.%08X=", i.first), f << b << i.second << "\n";
    g_fitsDirty = false;
}
void loadFits() {
    for (auto& e : readIni(g_dir + "garments.ini")) {
        const float v = strtof(e.second.c_str(), nullptr);
        const float ok = std::isfinite(v) ? std::min(15.f, std::max(0.f, v)) : 0.f;
        if (starts(e.first, "size.")) g_fits[e.first.substr(5)].size = std::min(10.f, ok);
        else if (starts(e.first, "belly.")) g_fits[e.first.substr(6)].belly = ok;
        else if (starts(e.first, "under.")) g_fits[e.first.substr(6)].under = std::isfinite(v) ? std::min(kUnderMost, std::max(0.f, v)) : 0.f;
        else if (starts(e.first, "chest.")) g_fits[e.first.substr(6)].chest = std::isfinite(v) ? std::min(kUnderMost, std::max(0.f, v)) : 0.f;
        else if (starts(e.first, "butt.")) g_fits[e.first.substr(5)].butt = std::isfinite(v) ? std::min(kUnderMost, std::max(0.f, v)) : 0.f;
        else if (starts(e.first, "hips.")) g_fits[e.first.substr(5)].hips = std::isfinite(v) ? std::min(kUnderMost, std::max(0.f, v)) : 0.f;
        else if (starts(e.first, "love.")) g_fits[e.first.substr(5)].love = std::isfinite(v) ? std::min(100.f, std::max(0.f, v)) : 0.f;
        else if (starts(e.first, "arms.")) g_fits[e.first.substr(5)].arms = std::isfinite(v) ? std::min(kUnderMost, std::max(0.f, v)) : 0.f;
        else if (starts(e.first, "item.")) g_items[uint32_t(strtoul(e.first.c_str() + 5, nullptr, 16))] = e.second;
    }
}

// The name of the model a part belongs to ("" when it can't be told).
std::string modelName(uintptr_t part) {
    constexpr size_t kBack = 0x1400;
    static uint8_t b[kBack + 0x100];
    memset(b, 0, sizeof b);
    for (size_t o = 0; o < sizeof b; o += 0x80) peek(part - kBack + o, b + o, 0x80);
    for (size_t x = kBack - 0x20; x >= 8; x -= 8) {
        uintptr_t first = 0, name = 0;
        memcpy(&first, b + x + 0x18, 8);
        if (first > part || first + 0x800 < part || (part - first) % 0x80 || first < part - kBack + x) continue;
        memcpy(&name, b + x + 0xA8, 8);
        char s[96] = {};
        if (name < 0x10000) continue;
        for (size_t i = 0; i + 1 < sizeof s; ++i)
            if (!peek(name + i, s + i, 1) || !s[i]) { s[i] = 0; break; }
        const char* dot = strstr(s, ".#");
        bool plain = dot != nullptr;
        for (const char* c = s; *c && plain; ++c) plain = *c > 32 && *c < 127;
        if (plain) return std::string(static_cast<const char*>(s), dot);
    }
    return "";
}
struct WornItem { uint32_t item, cat; };
// The ped's MetaPed components (game+FE83B0 gives the object from the ECS id by these tables; +0x160 count, +0x168 blocks
// of three 0x28-byte entries; a definition: +0x50 item, +0x54 category).
std::vector<WornItem> wornBy(uintptr_t ped) {
    std::vector<WornItem> out;
    uint32_t ecs = 0, stride = 0, n = 0;
    uintptr_t table = 0, pool = 0, arr = 0, size = 0;
    uint16_t ix = 0xFFFF;
    if (!rd(ped + kEcsOff, ecs) || (ecs & 0x3E0000) != 0x60000 || !rd(g_base + 0x0ABBEECC, stride) || !rd(g_base + 0x0ABBEED8, table) ||
        !rd(g_base + 0x0ABBEEE8, pool) || !rd(table + 2 * uint64_t((ecs & 0x1FFFF) * stride + 7), ix) || ix == 0xFFFF || !rd(pool + 0x70, arr) ||
        !rd(pool + 0x78, size))
        return out;
    const uintptr_t meta = arr + ix * size;
    if (!rd(meta + 0x160, n) || n > 256) return out;
    for (uint32_t i = 0; i < n; ++i) {
        uintptr_t block = 0, def = 0;
        WornItem w{};
        if (!rd(meta + 0x168 + i / 3 * 8, block) || !rd(block + i % 3 * 0x28, def) || !rd(def + 0x50, w)) break;
        out.push_back(w);
    }
    return out;
}
struct Cat { const char* name; const char* kind; uint8_t layers; };
constexpr uint8_t bitOf(Layer l) { return uint8_t(1u << l); }
// Clothing categories (also with "alt" and "proxy" before them): how their models' names start, the layers they fill.
const Cat kCats[] = {
    {"shirts", "shirt", bitOf(TOP)},   {"tshirts", "tshirt", bitOf(TOP)},         {"tanktops", "tanktop", bitOf(TOP)},
    {"sweatshirts", "sweatshirt", bitOf(TOP)}, {"hoodies", "hoodie", bitOf(TOP)}, {"jackets", "jacket", bitOf(TOP)},
    {"coats", "coat", bitOf(TOP)},     {"vests", "vest", bitOf(TOP)},             {"gilets", "gilet", bitOf(TOP)},
    {"basetops", "basetop", bitOf(TOP)}, {"dress", "dress", bitOf(TOP) | bitOf(BOTTOM)}, {"dress", "shirtdress", bitOf(TOP) | bitOf(BOTTOM)},
    {"costume", "costume", bitOf(TOP) | bitOf(BOTTOM)}, {"pants", "pants", bitOf(BOTTOM)}, {"shorts", "shorts", bitOf(BOTTOM)},
    {"skirts", "skirt", bitOf(TOP) | bitOf(BOTTOM)}, {"basebottoms", "basebottom", bitOf(BOTTOM)}, {"bras", "bra", bitOf(BRA)},
    {"lingerie", "lingerie", bitOf(BRA)}, {"swimsuit", "swimsuit", bitOf(TOP) | bitOf(BOTTOM) | bitOf(BRA)},
};
bool isCat(uint32_t h, const Cat& c) {
    const std::string n = c.name;
    return h == joaat(n.c_str()) || h == joaat(("alt" + n).c_str()) || h == joaat(("proxy" + n).c_str());
}

// How much of Belly a garment bone gets: the front of the waist all of it, fading out around it.
float bellyShare(const char* s) {
    const char* p = strstr(s, "_C_");
    if (!p) return 0;
    p += 3;
    const char* side = strrchr(p, '_');
    if (!side) return 0;
    const bool front = !strcmp(side, "_CF") || !strcmp(side, "_LF") || !strcmp(side, "_RF"), flank = !strcmp(side, "_L") || !strcmp(side, "_R");
    if (!strncmp(p, "Spine0", 6) || !strncmp(p, "Spine1", 6)) return front ? 1.f : flank ? 0.4f : 0.f;
    if (!strncmp(p, "Pelvis", 6)) return front ? 0.7f : 0.f;
    if (!strncmp(p, "Spine3", 6)) return front ? 0.4f : 0.f;
    return 0;
}
// How much of Hips a bone of the bottoms' set takes back. The shape moves these bones twice as far out as the tops' set
// (270 mm against 140 at the back of the hips, Lucia's Max), which puts most dresses 60-80 mm behind her. The
// shares were fitted on the dresses' meshes: all of it at the cheeks, little at the lower back and below, where they are close.
float hipShare(const char* s) {
    static const struct { const char* name; float share; } k[] = {
        {"GM_L01_C_Pelvis_LB", 1.f}, {"GM_L01_C_Pelvis_RB", 1.f}, {"GM_L01_C_Pelvis_L", 0.8f}, {"GM_L01_C_Pelvis_R", 0.8f}, {"GM_L01_C_Pelvis_CB", 0.5f},
        {"GM_L01_L_ThighButt_CB", 0.7f}, {"GM_L01_R_ThighButt_CB", 0.7f}, {"GM_L01_L_Thigh01_O", 0.5f}, {"GM_L01_R_Thigh01_O", 0.5f}};
    for (auto& b : k)
        if (_stricmp(s, b.name) == 0) return b.share;
    return 0;
}
// What a skeleton's clothes are and the size each layer gets.
struct Dressed {
    std::string owner[LAYERS];   // the model whose part the layer has
    std::string others[LAYERS];  // garments sharing it
    Fit fit[LAYERS];
    bool has[LAYERS] = {};
    float love = 0;              // and of the shape's love handles
    float in[ZONES] = {};        // the belly's, breasts' and butt's skin: the most any of them asks for
};
int layerOf(const char* bone) {
    if (_strnicmp(bone, "gm_bra", 6) == 0) return BRA;
    return bone[3] == 'L' || bone[3] == 'l' ? BOTTOM : TOP;  // GM_SRFL (things on top of clothes) goes with the top
}
template <class F> void eachPart(const Skel& s, F f) {  // f(part, its bones, their number, index of the first)
    uint32_t bone = 0;
    for (uint32_t i = 0; i < s.parts && bone < s.count; ++i) {
        uintptr_t part = 0, list = 0;
        uint16_t n = 0;
        if (!rd(s.obj + 0x18 + i * 8, part) || !rd(part + 0x6C, n)) return;
        if (n && rd(part + 0x28, list)) f(part, list, n, bone);
        bone += n;
    }
}
bool boneName(uintptr_t rec, char* out, size_t n) {
    uintptr_t name = 0;
    memset(out, 0, n);
    if (!rd(rec + 0x30, name)) return false;
    for (size_t i = 0; i + 1 < n; ++i)
        if (!peek(name + i, out + i, 1)) return false;
        else if (!out[i]) return true;
    return true;
}
Dressed dressedAs(const Skel& s, const std::vector<WornItem>& worn) {
    Dressed d;
    bool main[LAYERS] = {};
    eachPart(s, [&](uintptr_t part, uintptr_t list, uint16_t n, uint32_t) {
        char a[32], z[32];
        if (!boneName(list, a, sizeof a) || !garmentName(a) || _strnicmp(a, "gm_srfl", 7) == 0) return;
        const int l = layerOf(a);
        boneName(list + size_t(n - 1) * 0x50, z, sizeof z);
        const bool torso = l == BRA || strstr(z, "_C_Spine") != nullptr;  // the layer's main part names the garment
        d.has[l] = true;
        if (d.owner[l].empty() || (torso && !main[l])) {
            const std::string m = modelName(part);
            if (!m.empty()) d.owner[l] = m, main[l] = torso;
        }
    });
    for (int l = 0; l < LAYERS; ++l) {
        if (!d.has[l]) continue;
        d.fit[l] = d.owner[l].empty() ? Fit{0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f} : fitOf(d.owner[l]);
        // the owner's item: the one whose category its name starts with
        const std::string kind = d.owner[l].empty() ? "" : kindOf(d.owner[l]);
        std::vector<uint32_t> match, rest;
        for (const WornItem& w : worn)
            for (const Cat& c : kCats) {
                if (!(c.layers & bitOf(Layer(l))) || !isCat(w.cat, c)) continue;
                if (!kind.empty() && starts(kind, c.kind)) { match.push_back(w.item); rest.erase(std::remove(rest.begin(), rest.end(), w.item), rest.end()); break; }
                if (std::find(rest.begin(), rest.end(), w.item) == rest.end()) rest.push_back(w.item);
            }
        if (match.size() == 1) {
            auto& known = g_items[match[0]];
            if (known != d.owner[l]) known = d.owner[l], g_fitsDirty = true;
        } else {
            rest.insert(rest.end(), match.begin(), match.end());
        }
        for (uint32_t item : rest) {
            auto it = g_items.find(item);
            if (it == g_items.end() || garmentOf(it->second) == garmentOf(d.owner[l])) continue;
            const Fit f = fitOf(it->second);
            d.fit[l].size = std::max(d.fit[l].size, f.size), d.fit[l].belly = std::max(d.fit[l].belly, f.belly);
            d.fit[l].under = std::max(d.fit[l].under, f.under), d.fit[l].chest = std::max(d.fit[l].chest, f.chest);
            d.fit[l].butt = std::max(d.fit[l].butt, f.butt), d.fit[l].hips = std::max(d.fit[l].hips, f.hips);
            d.fit[l].love = std::max(d.fit[l].love, f.love), d.fit[l].arms = std::max(d.fit[l].arms, f.arms);
            d.others[l] += (d.others[l].empty() ? "" : ", ") + garmentOf(it->second);
        }
        d.in[BELLY] = std::max(d.in[BELLY], d.fit[l].under), d.in[CHEST] = std::max(d.in[CHEST], d.fit[l].chest), d.in[BUTT] = std::max(d.in[BUTT], d.fit[l].butt);
        d.love = std::max(d.love, d.fit[l].love), d.in[ARMS] = std::max(d.in[ARMS], l == TOP ? d.fit[l].arms : 0.f);
    }
    return d;
}
// The belly's, breasts' and butt's skin bones, added to k to go in by d.in.
void addSkin(const Skel& s, const Dressed& d, SkelSet& k) {
    for (const SkinBone& b : kSkin) {
        const float in = d.in[b.zone] * b.share * 0.01f;
        if (in <= 0) continue;
        const int bone = boneIndex(s.obj, b.name);
        if (bone < 0 || k.n >= kEnts) continue;
        eachPart(s, [&](uintptr_t, uintptr_t list, uint16_t n, uint32_t first) {
            float r[12];
            if (bone < int(first) || bone >= int(first + n) || !peek(list + size_t(bone - first) * 0x50, r, sizeof r)) return;
            if (!std::isfinite(r[4] + r[5] + r[6] + r[8] + r[9] + r[10])) return;
            Ent& e = k.e[k.n++];
            e = Ent{};
            e.bone = bone, e.grow = -in, e.skin = true;
            if (b.zone == ARMS) e.most = 0.35f;  // the arms are fat by their bones' scale more than their place
            memcpy(e.t0, r + 4, 12), memcpy(e.s0, r + 8, 12);
        });
    }
}
// The skeleton's garment bones with their rest places and shares, added to k.
void addGarments(const Skel& s, const Dressed& d, SkelSet& k) {
    static const std::set<uint32_t> known = [] {
        std::set<uint32_t> h;
        for (const char* n : kKnownBones) h.insert(joaat(n));
        return h;
    }();
    eachPart(s, [&](uintptr_t, uintptr_t list, uint16_t n, uint32_t first) {
        for (uint32_t j = 0; j < n && first + j < s.count && k.n < kEnts; ++j) {
            float r[20];
            if (!peek(list + size_t(j) * 0x50, r, sizeof r)) break;
            uint32_t hash = 0;
            char text[32];
            memcpy(&hash, r + 7, 4);
            const bool named = boneName(list + size_t(j) * 0x50, text, sizeof text) && garmentName(text);
            if (!named && !known.count(hash)) {
                if (j == 0) break;  // not a garment's part
                continue;
            }
            const Fit& f = d.fit[named ? layerOf(text) : TOP];
            const float grow = (std::max(0.f, f.size) + (named ? std::max(0.f, f.belly) * bellyShare(text) -
                                                                      std::max(0.f, f.hips) * hipShare(text) : 0.f)) * 0.01f;
            if (grow == 0) continue;
            if (!std::isfinite(r[4] + r[5] + r[6] + r[8] + r[9] + r[10])) continue;
            Ent& e = k.e[k.n++];
            e = Ent{};
            e.grow = grow, e.bone = int(first + j);
            memcpy(e.t0, r + 4, 12), memcpy(e.s0, r + 8, 12);
        }
    });
}

// The shoulders' bones that don't hang on the upper arm but on the clavicle or the spine: the body's own (skin, and the
// many sleeveless, cap-sleeve and tight tops hung on it) and the clothes'. Left where they are, the arms go out and the
// shoulders don't. Each follows by its share, fitted on the meshes of both characters so that the offset fades in from the
// neck to the arm.
struct Follow { const char* name; float share; };
const Follow kBodyFollow[] = {{"BM_L_DeltoidMid", 1.f}, {"BM_L_DeltoidFront", 1.f}, {"BM_L_DeltoidBack", 1.f}, {"BM_L_Scapula", 1.f}, {"BM_L_Trapezius", 0.35f},
                              {"BM_L_Pectoralis", 0.5f}, {"BM_L_PectoralisLo", 0.5f}, {"BM_R_DeltoidMid", 1.f}, {"BM_R_DeltoidFront", 1.f},
                              {"BM_R_DeltoidBack", 1.f}, {"BM_R_Scapula", 1.f}, {"BM_R_Trapezius", 0.35f}, {"BM_R_Pectoralis", 0.5f}, {"BM_R_PectoralisLo", 0.5f}};
// "GM_U01_L_Delt_O" -> its share and side ('L', 'R'); 0: it doesn't.
float garmentFollow(const char* s, char* side) {
    const char* p = strlen(s) > 9 ? strchr(s + 3, '_') : nullptr;  // after the layer
    if (!p || (p[1] != 'L' && p[1] != 'R') || p[2] != '_') return 0;
    *side = p[1];
    static const Follow k[] = {{"Delt_O", 0.9f}, {"Delt_F", 0.9f}, {"Delt_B", 1.f}, {"Armpit", 1.f}, {"Trap", 0.3f}};
    for (const Follow& f : k)
        if (_stricmp(p + 3, f.name) == 0) return f.share;
    return 0;
}
int parentOf(const Skel& s, int bone) {  // Kerosene's reading
    uint32_t n0 = 0;
    uintptr_t a = 0, list = 0;
    int16_t p = -1;
    if (bone < 0 || !rd(s.obj + 0x1D0, n0)) return -1;
    if (bone < int(n0)) return rd(s.obj + 0x18, a) && rd(a + 0x40, list) && rd(list + size_t(bone) * 2, p) ? p : -1;
    return rd(s.obj + 0x198, list) && rd(list + size_t(bone - n0) * 2, p) ? p : -1;
}
void addShoulders(const Skel& s, SkelSet& k) {
    const int clav[2] = {boneIndex(s.obj, "skel_l_clavicle"), boneIndex(s.obj, "skel_r_clavicle")};
    auto follow = [&](int bone, uintptr_t rec, float share, char side) {
        float r[12];
        const int parent = parentOf(s, bone), c = clav[side == 'R'];
        if (bone < 0 || parent < 0 || c < 0 || !peek(rec, r, sizeof r) || !std::isfinite(r[4] + r[5] + r[6] + r[8] + r[9] + r[10])) return;
        int at = 0;
        while (at < k.n && (k.e[at].bone != bone || k.e[at].arm)) ++at;  // one entry a bone: it may have a size already
        if (at == k.n) {
            if (k.n >= kEnts) return;
            Ent& e = k.e[k.n++];
            e = Ent{};
            e.bone = bone, e.skin = true;
            memcpy(e.t0, r + 4, 12), memcpy(e.s0, r + 8, 12);
        }
        k.e[at].follow = share, k.e[at].parent = parent, k.e[at].clav = c;
    };
    int body[sizeof kBodyFollow / sizeof kBodyFollow[0]];
    for (size_t i = 0; i < sizeof body / sizeof body[0]; ++i) body[i] = boneIndex(s.obj, kBodyFollow[i].name);
    eachPart(s, [&](uintptr_t, uintptr_t list, uint16_t n, uint32_t first) {
        for (size_t i = 0; i < sizeof body / sizeof body[0]; ++i)
            if (body[i] >= int(first) && body[i] < int(first + n)) follow(body[i], list + size_t(body[i] - first) * 0x50, kBodyFollow[i].share, kBodyFollow[i].name[3]);
        char text[32];
        if (!boneName(list, text, sizeof text) || !garmentName(text)) return;
        for (uint32_t j = 0; j < n; ++j) {
            char side = 0;
            const float share = boneName(list + size_t(j) * 0x50, text, sizeof text) && garmentName(text) ? garmentFollow(text, &side) : 0.f;
            if (share > 0) follow(int(first + j), list + size_t(j) * 0x50, share, side);
        }
    });
}

// ---- the belly's bones -----------------------------------------------------------------------------------------------
// The skin's (BM_Stomach_L/R_low hang on BM_Stomach_low and go along) and the clothes' front. The clothes' shares follow how far the
// game moves the same bones when he breathes (Spine1 and 0 all of it in front, about 0.7 beside, little at the sides); lower
// down more than that, since a belly hangs there, and the skin below a top or a waistband mustn't come through.
bool g_bellyOn = true;   // the menu's
bool g_hipsOn = true;    // the menu's: arms off the hips
Swing g_swings[kSkels];  // kept by skeleton while bound; only the tick gives them out
struct WobBone { const char* name; float share, mix; };
const WobBone kWobSkin[] = {{"BM_Stomach", 0.9f, 0.2f}, {"BM_Stomach_low", 1.f, 1.f}, {"BM_StomachUpper", 0.4f, 0.f}, {"BM_pelvisFront", 0.35f, 1.f},
                            {"BM_L_Spine1", 0.3f, 0.2f}, {"BM_R_Spine1", 0.3f, 0.2f}, {"BM_L_Spine0", 0.4f, 0.7f}, {"BM_R_Spine0", 0.4f, 0.7f}};
bool wobShare(const char* s, float& share, float& mix) {  // a garment's bone, GM_<layer>_C_<where>_<side>
    if (!garmentName(s)) return false;
    const char* p = strstr(s, "_C_");
    const char* side = p ? strrchr(p + 3, '_') : nullptr;
    if (!side) return false;
    p += 3;
    static const struct { const char* where; float front, beside, flank, mix; } k[] = {
        {"Spine3", 0.35f, 0.3f, 0.f, 0.f}, {"Spine1", 0.9f, 0.7f, 0.15f, 0.2f}, {"Spine0", 1.f, 0.8f, 0.25f, 0.7f}, {"Pelvis", 0.7f, 0.5f, 0.1f, 1.f}, {"Thigh01", 0.25f, 0.f, 0.f, 1.f}};
    for (auto& b : k)
        if (size_t(side - p) == strlen(b.where) && !_strnicmp(p, b.where, strlen(b.where))) {
            share = !_stricmp(side, "_CF") ? b.front : !_stricmp(side, "_LF") || !_stricmp(side, "_RF") ? b.beside : !_stricmp(side, "_L") || !_stricmp(side, "_R") ? b.flank : 0.f;
            mix = b.mix;
            return share > 0;
        }
    return false;
}
Swing* swingOf(uintptr_t skel, const std::vector<uintptr_t>& bound) {
    Swing* free = nullptr;
    for (Swing& w : g_swings) {
        if (w.skel == skel) return &w;
        if (!free && std::find(bound.begin(), bound.end(), w.skel) == bound.end()) free = &w;
    }
    if (free) *free = Swing{}, free->skel = skel;
    return free;
}
// The hips' points: the clothes' outer bones at the pelvis and the thigh lie on the surface and take the shape along; the body's own hip
// bone lies inside, 6.5 cm at Max, and does where nothing has those.
void addHips(const Skel& s, SkelSet& k, float gap, int stage) {
    k.gap = gap == kNoGap ? kNoGap : gap * 0.01f;
    if (gap == kNoGap) return;
    static const char* const kArm[2][4] = {{"skel_l_upperarm", "skel_l_forearm", "skel_l_hand", "skel_l_clavicle"}, {"skel_r_upperarm", "skel_r_forearm", "skel_r_hand", "skel_r_clavicle"}};
    for (int i = 0; i < 2; ++i) {
        SkelSet::Side& h = k.hips[i];
        h = {};
        for (int a = 0; a < 4; ++a) h.arm[a] = boneIndex(s.obj, kArm[i][a]);
        auto add = [&](int bone, float more) { if (bone >= 0 && h.np < kHipPoints) h.point[h.np] = bone, h.more[h.np++] = more; };
        add(boneIndex(s.obj, i ? "mh_r_hipside" : "mh_l_hipside"), 0.065f * std::min(1.f, std::max(0.f, (stage - 3) / 10.f)));
        for (const char* n : {"gm_l01_c_pelvis_", "gm_u01_c_pelvis_"}) add(boneIndex(s.obj, (std::string(n) + (i ? "r" : "l")).c_str()), 0.f);
        for (const char* n : {"gm_l01_", "gm_u01_"}) add(boneIndex(s.obj, (std::string(n) + (i ? "r" : "l") + "_thigh01_o").c_str()), 0.f);
    }
}
void addBelly(const Skel& s, SkelSet& k, const BellyMove& m, Swing* swing) {
    k.nw = 0, k.belly = g_bellyOn ? m.swing * 0.01f : 0.f, k.swing = swing;
    k.hz = 4.2f - 2.4f * m.soft * 0.01f, k.zeta = 0.5f - 0.4f * m.rest * 0.01f;
    if (k.belly <= 0 || !swing) return;
    for (int i = 0; i < 2; ++i) k.anchor[i] = boneIndex(s.obj, i ? "bm_stomach_low" : "bm_stomach"), k.above[i] = parentOf(s, k.anchor[i]);
    if (k.anchor[0] < 0 || k.anchor[1] < 0 || k.above[0] < 0 || k.above[1] < 0) return;
    auto add = [&](int bone, float share, float mix) {
        const int up = parentOf(s, bone);
        if (bone < 0 || up < 0 || k.nw >= kWobs) return;
        Wob& w = k.w[k.nw++];
        w = Wob{};
        w.bone = bone, w.parent = up, w.share = share, w.mix = mix;
    };
    for (const WobBone& b : kWobSkin) add(boneIndex(s.obj, b.name), b.share, b.mix);
    eachPart(s, [&](uintptr_t, uintptr_t list, uint16_t n, uint32_t first) {
        char text[32];
        float share = 0, mix = 0;
        if (!boneName(list, text, sizeof text) || !garmentName(text)) return;
        for (uint32_t j = 0; j < n && first + j < s.count; ++j)
            if (boneName(list + size_t(j) * 0x50, text, sizeof text) && wobShare(text, share, mix)) add(int(first + j), share, mix);
    });
}

bool g_on = true;
std::map<uintptr_t, float> g_love;      // per ped: the love handles its clothes take back, percent
float loveOf(uintptr_t ped) {
    auto it = g_love.find(ped);
    return it != g_love.end() ? it->second * 0.01f : 0.f;
}
Dressed g_dressed;                      // what the menu shows: the wardrobe's double when there is one, else the played ped
std::string g_said[2];                  // per character
float g_want[3] = {-1.f, 0.f, 0.f};            // what's bound now: {g_version, shoulder width cm, arms out degrees}
struct Want { uintptr_t ped; int who, stage; };  // a ped to dress; the played one first, then its twins, then the other character
// What a set was bound to: a skeleton is the same object while clothes stream in (a load, a change of clothes), but
// its bone count grows, so the count is part of it; and every few seconds it's bound again anyway (cheap).
struct Bound {
    uintptr_t ped, skel;
    int slots;  // not compared: they change with the light skeleton, and everything is bound by bone
    uint32_t count;
    uint64_t sig;
    int who, stage;
    bool operator==(const Bound& o) const { return who == o.who && stage == o.stage && ped == o.ped && skel == o.skel && count == o.count && sig == o.sig; }
    bool operator!=(const Bound& o) const { return !(*this == o); }
};
std::vector<Bound> g_bound;
double g_checkAt = 0, g_bindAt = -1, g_refreshAt = 0, g_sayAt = -1;
int g_ents = -1;
bool g_saidFault = false;

void unbind() {
    if (g_live.load()) g_live.store(nullptr, std::memory_order_release);
    g_bound.clear();
    g_ents = -1;
    g_want[0] = -1, g_want[1] = g_want[2] = 0;
    g_said[0].clear(), g_said[1].clear();
    g_dressed = {};
    g_love.clear();
    g_moved.store(0.f), g_sunk.store(0.f);
    g_sayAt = -1;
}
// Those at a stage of the game's own (or off): nothing.
void tick(std::vector<Want> peds) {
    if (g_fault.load()) {
        if (!g_saidFault) g_saidFault = true, logf("clothes: a fault while posing: clothes size and shoulder width are off until restart");
        return unbind();
    }
    float want[3] = {};
    const int played = g_pedWho;
    want[0] = float(g_version);
    for (const Want& w : peds)
        if (w.who == played && w.stage > kVanillaMax) want[1] = stageShoulder(w.who, w.stage), want[2] = stageArmsOut(w.who, w.stage);
    peds.erase(std::remove_if(peds.begin(), peds.end(), [](const Want& w) { return w.who < 0 || w.stage <= kVanillaMax; }), peds.end());
    if (!g_on || peds.empty()) return unbind();
    if (!g_why.empty()) return;
    if (!g_hook || !g_hook->installed || g_hook->cb != reinterpret_cast<void*>(&poseCb)) {
        if (g_now < g_retryAt) return;
        const std::string why = install();
        if (!why.empty()) {
            if (++g_tries < 4 && why.find("stayed inside") != std::string::npos) {
                g_retryAt = g_now + 5.0;
                return;
            }
            g_why = why;
            logf("clothes size and shoulder width can't run: %s", why.c_str());
            return;
        }
    }
    bool again = memcmp(want, g_want, sizeof want) != 0;
    if (g_now >= g_checkAt || again) {  // a skeleton changes with a load, a model change, other clothes
        g_checkAt = g_now + 0.25;
        std::vector<Bound> now;
        for (const Want& p : peds) {
            Skel s;
            if (now.size() < size_t(kSkels) && openSkel(p.ped, s)) now.push_back({p.ped, s.obj, s.n, s.count, s.sig, p.who, p.stage});
        }
        if (now != g_bound) again = true;
        if (g_now >= g_refreshAt) again = true, g_refreshAt = g_now + 3.0;
        if (!again) return;
        if (g_now - g_bindAt < 0.1) return;  // a set a pose thread may still read is never the one refilled
        g_bindAt = g_now;
        Set* live = g_live.load();
        Set* S = &g_sets[g_next];
        g_next = (g_next + 1) % 3;
        S->wide = false, S->ns = 0;
        int ents = 0;
        g_love.clear();
        Dressed dress[2];  // per character: the last of its peds (the played one's double, when there is one)
        int stages[2] = {-1, -1};
        g_dressed = {};
        std::vector<uintptr_t> skels;  // those in use: bound before or now
        for (const Bound& b : now) skels.push_back(b.skel);
        if (live)
            for (int i = 0; i < live->ns; ++i) skels.push_back(live->s[i].skel);
        for (auto& pk : now) {
            Skel s;
            if (!openSkel(pk.ped, s)) continue;
            SkelSet& k = S->s[S->ns++];
            k.skel = s.obj, k.sig = s.sig, k.count = s.count, k.n = 0;
            k.shoulder = stageShoulder(pk.who, pk.stage) * 0.01f, k.turn = stageArmsOut(pk.who, pk.stage) * kDeg;
            addHips(s, k, g_hipsOn ? stageHips(pk.who, pk.stage) : kNoGap, pk.stage);
            S->wide = S->wide || k.shoulder != 0 || k.turn > 0 || k.gap > kNoGap;
            if (k.shoulder != 0 || k.turn > 0 || k.gap > kNoGap)
                for (const char* b : {"skel_l_upperarm", "skel_r_upperarm"}) {
                    const int bone = boneIndex(s.obj, b);
                    float r[12] = {};
                    eachPart(s, [&](uintptr_t, uintptr_t list, uint16_t n, uint32_t first) {
                        if (bone >= int(first) && bone < int(first + n)) peek(list + size_t(bone - first) * 0x50, r, sizeof r);
                    });
                    if (bone < 0 || r[4] == 0) continue;
                    Ent& e = k.e[k.n++];
                    e = Ent{};
                    e.arm = true, e.bone = bone, e.side = b[5] == 'l' ? 1.f : -1.f, e.fore = boneIndex(s.obj, b[5] == 'l' ? "skel_l_forearm" : "skel_r_forearm");
                    memcpy(e.t0, r + 4, 12);
                }
            Dressed& d = dress[pk.who];
            d = dressedAs(s, wornBy(pk.ped));
            stages[pk.who] = pk.stage;
            if (pk.who == played) g_dressed = d;  // the Clothes page
            if (d.love > 0) g_love[pk.ped] = d.love;
            addGarments(s, d, k);
            addSkin(s, d, k);
            if (k.shoulder != 0) addShoulders(s, k);
            addBelly(s, k, stageBelly(pk.who, pk.stage), swingOf(s.obj, skels));
            if (live)  // what the pose threads saw so far stays (a bone that isn't set again holds our last value)
                for (int i = 0; i < live->ns; ++i) {
                    const SkelSet& o = live->s[i];
                    if (o.skel != k.skel || o.sig != k.sig || o.count != k.count) continue;
                    static int16_t at[4097];  // (a skeleton has no more bones: openSkel)
                    memset(at, 0xFF, sizeof at);
                    for (int j = 0; j < o.n; ++j) at[o.e[j].bone] = int16_t(j);
                    for (int j = 0; j < k.n; ++j)
                        if (const int f = at[k.e[j].bone]; f >= 0) k.e[j].t = o.e[f].t, k.e[j].s = o.e[f].s;
                    for (int j = 0; j < k.nw; ++j)
                        for (int f = 0; f < o.nw; ++f)
                            if (o.w[f].bone == k.w[j].bone) { k.w[j].t = o.w[f].t; break; }
                }
            ents += k.n;
        }
        g_live.store(S, std::memory_order_release);
        for (int w = 0; w < 2; ++w) {
        if (stages[w] < 0) { g_said[w].clear(); continue; }
        const Dressed& d = dress[w];
        char line[640];
        int at = snprintf(line, sizeof line, "%s stage %s: shoulder width %.2f cm, arms out %.1f deg, hips gap %s, belly physics %.0f%%", whoName(w), kStageName[stages[w]], stageShoulder(w, stages[w]), stageArmsOut(w, stages[w]), !g_hipsOn || stageHips(w, stages[w]) == kNoGap ? "off" : std::to_string(stageHips(w, stages[w])).substr(0, 4).c_str(), g_bellyOn ? stageBelly(w, stages[w]).swing : 0.f);
        static const char* const kLayer[LAYERS] = {"top", "bottoms", "bra"};
        for (int l = 0; l < LAYERS; ++l)
            if (d.has[l] && at > 0 && at < int(sizeof line))
                at += snprintf(line + at, sizeof line - at, ", %s %s%s%s +%.1f%% belly +%.1f%%", kLayer[l], d.owner[l].empty() ? "?" : d.owner[l].c_str(),
                               d.others[l].empty() ? "" : " with ", d.others[l].c_str(), d.fit[l].size, d.fit[l].belly);
        if (at > 0 && at < int(sizeof line)) snprintf(line + at, sizeof line - at, ", under: belly -%.1f%% chest -%.1f%% butt -%.1f%% arms -%.1f%%, hips -%.1f%%, love handles -%.1f%%", d.in[BELLY],
                                                        d.in[CHEST], d.in[BUTT], d.in[ARMS], std::max(0.f, d.fit[BOTTOM].hips), d.love);
        if (g_said[w] != line || now.size() != g_bound.size()) {
            g_said[w] = line;
            logf("clothes: %s (%d skeleton%s, %d bones)", line, S->ns, S->ns == 1 ? "" : "s", ents);
            g_sayAt = g_now + 1.5;
        }
        }
        memcpy(g_want, want, sizeof want);
        if (now != g_bound) {
            uintptr_t keep[kSkels];
            size_t nk = 0;
            for (const Bound& a : now)
                for (const Bound& b : g_bound)  // (other parts: its frames are laid out anew)
                    if (a.skel == b.skel && a.sig == b.sig && a.count == b.count && nk < size_t(kSkels)) { keep[nk++] = a.skel; break; }
            forgetOwners(keep, nk);
        }
        g_bound = now;
        g_ents = ents;
    }
    if (g_sayAt > 0 && g_now >= g_sayAt) {
        g_sayAt = -1;
        logf("clothes: moved off the body by up to %.1f mm, the skin under them in by up to %.1f mm; arms in the frame: %d, in copies: %d, turned: %d, belly swung by up to %.1f mm%s%s", g_moved.load() * 1000.f, g_sunk.load() * 1000.f, g_inFrame.load(),
             g_copies.load(), g_turned.load(), g_swung.exchange(0.f) * 1000.f, g_sharedOwner.load() ? " (an owner is shared)" : "", g_copyFault.load() ? " (a fault: copies left alone)" : "");
    }
}
}  // namespace cfit

// ---- the face's own shape, fatter by stage ----
// A person's face is offsets on the shared head mesh (.#fid: 1, min xyz, scale xyz, 0, then 8 bytes a vertex), in a streamed
// buffer. The layer copies such a buffer to the card once, when it is made (vodka pieces.rs), and again only after one of
// three game functions has run, for the buffer its object points to (pieces::filled). So: a dummy object, and a few bytes
// behind the layer's detour of game+9B1CC0 that return at once for it. The layer then sends our range again.
namespace face {
constexpr uint32_t kFill = 0x009B1CC0, kBehind = kFill + 8;
const uint8_t kSig[16] = {0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x38, 0x01, 0x00, 0x00, 0x48, 0x89, 0x4C, 0x24, 0x70};  // four pushes; sub rsp,138h; mov [rsp+70h],rcx
struct Page { uint8_t code[64]; alignas(16) uint8_t owner[64], copy[64], buffer[64]; };
Page* g_page = nullptr;
bool g_in = false;
bool install() {
    if (g_in) return true;
    uint8_t first = 0;
    if (!rd(g_base + kFill, first) || first != 0xE9 || !sigOk(kBehind, kSig, sizeof kSig)) return logf("face: game+%X isn't as expected (the layer's detour, 1.0.2.1)", kFill), false;
    if (!g_page) g_page = static_cast<Page*>(VirtualAlloc(nullptr, sizeof(Page), MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));  // (never freed)
    if (!g_page) return false;
    memset(g_page, 0, sizeof *g_page);
    uint8_t* c = g_page->code;
    const uint64_t owner = uint64_t(g_page->owner), back = g_base + kBehind + sizeof kSig;
    *c++ = 0x48, *c++ = 0xB8, memcpy(c, &owner, 8), c += 8;                  // mov rax, the dummy
    for (uint8_t b : {0x48, 0x39, 0xC1, 0x75, 0x09, 0x41, 0x5C, 0x41, 0x5D, 0x41, 0x5E, 0x41, 0x5F, 0xC3}) *c++ = b;  // cmp rcx,rax; jne +9; pop r12..r15; ret
    memcpy(c, kSig, sizeof kSig), c += sizeof kSig;
    for (uint8_t b : {0xFF, 0x25, 0x00, 0x00, 0x00, 0x00}) *c++ = b;         // jmp back
    memcpy(c, &back, 8);
    uintptr_t to = uintptr_t(g_page->copy);
    memcpy(g_page->owner + 32, &to, 8);
    to = uintptr_t(g_page->buffer), memcpy(g_page->copy + 32, &to, 8);
    FlushInstructionCache(GetCurrentProcess(), g_page, sizeof *g_page);
    uint8_t patch[16] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint64_t code = uint64_t(g_page->code);
    memcpy(patch + 6, &code, 8), patch[14] = patch[15] = 0x90;
    for (int i = 0; i < 20 && !g_in; ++i) g_in = patchQuiet(reinterpret_cast<uint8_t*>(g_base + kBehind), patch, 16);
    logf("face: the way to send a buffer again %s", g_in ? "is in" : "couldn't be put in");
    return g_in;
}
void sendAgain(uintptr_t memory, uint32_t len) {
    const uint32_t count = len / 8;
    const uint16_t stride = 8;
    memcpy(g_page->buffer + 8, &count, 4), memcpy(g_page->buffer + 0xC, &stride, 2), memcpy(g_page->buffer + 0x18, &memory, 8);
    reinterpret_cast<uint64_t (*)(void*, uint64_t, uint64_t, uint64_t)>(g_base + kFill)(g_page->owner, 0, 0, 0);
}
// faces.bin (research/face/pack.py, then strip.py): for Jason and Lucia, each at four levels of detail, how the game's own buffer is told (its
// length, entries, first entry and a hash of header and entries) and for each vertex our three shapes at 100 %, in micrometres:
// fat of the cheeks, the jaw and under the chin; which vertex is which in a buffer is known exactly (a mesh less the base
// head is its .#fid). The game's buffers themselves aren't in it: they are taken from the game's memory when first seen, before
// anything is written, and kept in memory that outlives the addon (an Insert reload can find ours in place).
struct Shape { std::vector<uint8_t> own; std::vector<float> at; std::vector<int16_t> fat; uint32_t len = 0, n = 0; uint64_t first = 0, hash = 0; };
Shape g_shape[2][4];
int g_loaded = 0;  // 1 there, -1 not
constexpr const char* kKeptEnv = "WEIGHTSTAGES_FACES";
constexpr uint64_t kKeptMagic = 0x3230454341465357ull;  // "WSFACE02"
constexpr size_t kKeptEach = 0x40000;
struct Kept { uint64_t magic; uint64_t there[2][4]; };  // then 8 x kKeptEach bytes
uint8_t* g_kept = nullptr;
uint64_t hashOf(const uint8_t* b, size_t n) {
    uint64_t h = 1469598103934665603ull, v;
    for (size_t i = 0; i + 8 <= n; i += 8) memcpy(&v, b + i, 8), h = (h ^ v) * 1099511628211ull;
    return h;
}
constexpr uint32_t kOurs = 0x57530000u;  // in the header's last four bytes (0 in the game's): ours, | who << 4 | level
// The x and y of an offset have 24 bits, z 16: x in bits 8-31, y's low byte in 0-7 and the rest in 32-47, z in 48-63.
void unpack(const uint8_t* b, uint32_t n, float* at) {
    float h[6];
    memcpy(h, b + 4, 24);
    for (uint32_t i = 0; i < n; ++i) {
        uint64_t v;
        memcpy(&v, b + 0x20 + size_t(i) * 8, 8);
        const uint32_t q[3] = {uint32_t(v >> 8) & 0xFFFFFF, uint32_t(v & 0xFF) | (uint32_t(v >> 32) & 0xFFFF) << 8, uint32_t(v >> 48)};
        for (int a = 0; a < 3; ++a) at[i * 3 + a] = float(double(h[a]) + double(q[a]) * double(h[3 + a]));
    }
}
void pack(const std::vector<float>& at, uint32_t n, uint8_t* b) {
    const double most[3] = {16777215.0, 16777215.0, 65535.0};
    float h[6];
    for (int a = 0; a < 3; ++a) {
        float lo = 1e9f, hi = -1e9f;
        for (uint32_t i = 0; i < n; ++i) lo = std::min(lo, at[i * 3 + a]), hi = std::max(hi, at[i * 3 + a]);
        h[a] = lo, h[3 + a] = float(std::max(1e-6, double(hi) - double(lo)) / most[a]);
    }
    memcpy(b + 4, h, 24);
    for (uint32_t i = 0; i < n; ++i) {
        uint64_t q[3];
        for (int a = 0; a < 3; ++a) q[a] = uint64_t(std::min(most[a], std::max(0.0, std::floor((double(at[i * 3 + a]) - double(h[a])) / double(h[3 + a]) + 0.5))));
        const uint64_t v = q[0] << 8 | (q[1] & 0xFF) | (q[1] >> 8) << 32 | q[2] << 48;
        memcpy(b + 0x20 + size_t(i) * 8, &v, 8);
    }
}
bool take(int w, int l, const uint8_t* b) {  // the game's own buffer, if that's what it is
    Shape& k = g_shape[w][l];
    if (hashOf(b, 0x20 + size_t(k.n) * 8) != k.hash) return false;
    k.own.assign(b, b + k.len), k.at.resize(size_t(k.n) * 3);
    unpack(k.own.data(), k.n, k.at.data());
    return true;
}
void findKept() {
    char v[40] = {};
    uint64_t magic = 0;
    if (GetEnvironmentVariableA(kKeptEnv, v, sizeof v)) {
        const auto a = uintptr_t(_strtoui64(v, nullptr, 16));
        if (a && rd(a, magic) && magic == kKeptMagic) g_kept = reinterpret_cast<uint8_t*>(a);
    }
    if (!g_kept) {
        g_kept = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x1000 + 8 * kKeptEach, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));  // (never freed)
        if (!g_kept) return;
        reinterpret_cast<Kept*>(g_kept)->magic = kKeptMagic;
        snprintf(v, sizeof v, "%llx", (unsigned long long)uintptr_t(g_kept));
        SetEnvironmentVariableA(kKeptEnv, v);
        return;
    }
    for (int w = 0; w < 2; ++w)
        for (int l = 0; l < 4; ++l)
            if (reinterpret_cast<Kept*>(g_kept)->there[w][l]) take(w, l, g_kept + 0x1000 + size_t(w * 4 + l) * kKeptEach);
}
bool capture(int w, int l, uintptr_t a) {  // a: one of the game's, untouched
    Shape& k = g_shape[w][l];
    if (!k.own.empty()) return true;
    std::vector<uint8_t> b(k.len);
    if (!peek(a, b.data(), b.size()) || !take(w, l, b.data())) return false;
    if (g_kept) memcpy(g_kept + 0x1000 + size_t(w * 4 + l) * kKeptEach, b.data(), b.size()), reinterpret_cast<Kept*>(g_kept)->there[w][l] = 1;
    return true;
}
bool load() {
    if (g_loaded) return g_loaded > 0;
    g_loaded = -1;
    std::ifstream f(g_dir + "faces.bin", std::ios::binary);
    char id[8] = {};
    if (!f.read(id, 8) || memcmp(id, "WSFACE02", 8) != 0) return logf("face: faces.bin isn't there: faces keep their own shape"), false;
    for (int w = 0; w < 2; ++w)
        for (Shape& k : g_shape[w]) {
            uint32_t len[2] = {};
            uint64_t tell[2] = {};
            if (!f.read(reinterpret_cast<char*>(len), 8) || !f.read(reinterpret_cast<char*>(tell), 16) || len[0] < 0x28 || len[0] > kKeptEach || len[1] == 0 || len[1] > (len[0] - 0x20) / 8) return logf("face: faces.bin is damaged"), false;
            k.len = len[0], k.n = len[1], k.first = tell[0], k.hash = tell[1], k.fat.resize(size_t(k.n) * 9);
            if (!f.read(reinterpret_cast<char*>(k.fat.data()), std::streamsize(k.fat.size() * 2))) return logf("face: faces.bin is damaged"), false;
        }
    findKept();
    g_loaded = 1;
    return true;
}
std::vector<uint8_t> shaped(int w, int l, const Face& f) {
    const Shape& k = g_shape[w][l];
    std::vector<uint8_t> b = k.own;
    if (f[0] == 0 && f[1] == 0 && f[2] == 0) return b;
    std::vector<float> at = k.at;
    for (int p = 0; p < NF; ++p)
        for (size_t i = 0; i < at.size(); ++i) at[i] += f[p] * 0.01f * 1e-6f * float(k.fat[size_t(p) * at.size() + i]);
    pack(at, k.n, b.data());
    const uint32_t mark = kOurs | uint32_t(w) << 4 | uint32_t(l);
    memcpy(b.data() + 0x1C, &mark, 4);
    return b;
}
// The game's store of loaded faces: +0x20 a pointer for each file it knows (0: not loaded), +0x70 their number; a face: +0x88
// its buffer. Looked through every two seconds, the ones found more often.
constexpr uint32_t kStore = 0x0875A098;
struct Seen { uint32_t index; uintptr_t at; int w, l; Face is{}; bool ours; };
std::vector<Seen> g_seen;
double g_lookAt = 0, g_nextAt = 0;
bool whose(uintptr_t a, int* w, int* l, bool* ours) {
    uint32_t one = 0, mark = 0;
    uint64_t v = 0;
    if (!rd(a, one) || one != 1 || !rd(a + 0x1C, mark)) return false;
    if ((mark & 0xFFFFFF00u) == kOurs && (mark >> 4 & 15) < 2 && (mark & 15) < 4) return *w = int(mark >> 4 & 15), *l = int(mark & 15), *ours = true;
    if (mark != 0 || !rd(a + 0x20, v)) return false;
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 4; ++j)
            if (g_shape[i][j].first == v) return *w = i, *l = j, *ours = false, true;
    return false;
}
bool write(uintptr_t a, const std::vector<uint8_t>& b) {
    __try {
        memcpy(reinterpret_cast<void*>(a), b.data(), b.size());
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
void tick(bool off = false) {
    if (!off && g_now < g_nextAt) return;
    g_nextAt = g_now + 0.25;
    if (g_loaded < 0 || !load()) return;
    uintptr_t slots = 0;
    uint32_t count = 0;
    if (!rd(g_base + kStore + 0x20, slots) || !slots || !rd(g_base + kStore + 0x70, count) || count == 0 || count > 20000) return;
    if (g_now >= g_lookAt) {
        g_lookAt = g_now + 2.0;
        std::vector<Seen> now;
        for (uint32_t i = 0; i < count; ++i) {
            uintptr_t o = 0, a = 0;
            Seen e{i, 0, 0, 0, {}, false};
            if (!rd(slots + size_t(i) * 8, o) || !o || !rd(o + 0x88, a) || a < 0x10000 || !whose(a, &e.w, &e.l, &e.ours)) continue;
            e.at = a;
            e.is = {-1000.f, 0, 0};  // not known: as it may be from before a reload
            for (const Seen& was : g_seen) if (was.index == i && was.at == a && was.ours == e.ours) e.is = was.is;
            if (!e.ours) e.is = Face{};
            now.push_back(e);
        }
        if (now.size() != g_seen.size()) logf("face: %d of Jason's and Lucia's face files loaded", int(now.size()));
        g_seen = now;
    }
    for (Seen& e : g_seen) {
        const Face want = off || !g_enabled ? Face{} : cfit::stageFace(e.w, shownStage(e.w));
        uintptr_t o = 0, a = 0;
        int w = 0, l = 0;
        bool ours = false;
        if (!rd(slots + size_t(e.index) * 8, o) || !o || !rd(o + 0x88, a) || a != e.at || !whose(a, &w, &l, &ours) || w != e.w || l != e.l) { g_lookAt = 0; continue; }
        if (ours != e.ours) e.is = ours ? Face{-1000.f, 0, 0} : Face{}, e.ours = ours;  // loaded anew in the same place
        if (std::fabs(want[0] - e.is[0]) < 0.05f && std::fabs(want[1] - e.is[1]) < 0.05f && std::fabs(want[2] - e.is[2]) < 0.05f) continue;
        if (g_shape[e.w][e.l].own.empty() && (ours || !capture(e.w, e.l, a))) {
            static bool said = false;
            if (!said) said = true, logf("face: %s's face (detail %d) isn't the game's own as known: left alone", whoName(e.w), e.l);
            continue;
        }
        if (!install()) { g_loaded = -1; return; }
        const std::vector<uint8_t> b = shaped(e.w, e.l, want);
        if (!write(a, b)) continue;
        sendAgain(a, uint32_t(b.size()));
        e.is = want, e.ours = want[0] != 0 || want[1] != 0 || want[2] != 0;
        if (e.l == 0) logf("%s's face: cheeks %.0f%%, jaw %.0f%%, chin %.0f%%", whoName(e.w), want[0], want[1], want[2]);
    }
}
void remove() {
    if (!g_in) return;
    for (int i = 0; i < 200 && g_in; ++i) g_in = !patchQuiet(reinterpret_cast<uint8_t*>(g_base + kBehind), kSig, 16);
}
}  // namespace face

void clothesRows();
bool g_hookTried = false, g_attrTried = false;
DWORD g_tickThread = 0;  // the game's script thread
void tick(void*, double dt) {
    g_tickThread = GetCurrentThreadId();
    menuTickOver();
    g_now += dt;
    static double saveAt = 0;
    if (g_dirty && g_now >= saveAt) {
        saveState();
        saveAt = g_now + 2.0;
    }
    if (!gameOk()) return;
    if (g_evLockInit) takeSaveEvents();
    if (!g_hookTried) {
        g_hookTried = true;
        if (hookSetter()) logf("body values go in as the game writes them (setter hooked)");
        else logf("setter hook failed: body values are put back after the game writes them");
        if (!hookRow()) logf("pause menu: game+%X isn't what 1.0.2.1 has: Body Fat stays the game's", kRowField);
        if (!hookMakeText()) logf("the page's weight: game+%X isn't what 1.0.2.1 has: the pause menu shows the game's weight", kMakeText);
    }
    struct Publish {  // whatever way the tick ends, the hook gets the values held now (none when nothing is held)
        ~Publish() { if (g_setHooked) publishSubs(!g_enabled); }
    } publish;

    Ped me;
    const int who = playedWho(me);
    const uintptr_t ped = who >= 0 ? guardedResolve(me.a, me.b) : 0;
    if (ped != g_main.ped || who != g_pedWho) {
        if (g_main.ped && ped == g_main.ped) restoreHold(g_main, storeOf(g_main.ped));
        // a new played ped (after the world reloaded, the ped may be gone for a while in between)
        static uintptr_t lastPed = 0;
        if (ped && lastPed && ped != lastPed) loadConfirm();
        if (ped) lastPed = ped;
        // the peds may live on as the other character (or come back as the played one) with our values on them
        for (auto* v : {&g_twins, &g_others}) {
            for (auto& t : *v) if (!t.written.empty()) g_parked.push_back(t);
            v->clear();
        }
        if (g_main.ped && !g_main.written.empty()) g_parked.push_back(g_main);
        if (g_parked.size() > 16) g_parked.erase(g_parked.begin(), g_parked.end() - 16);
        g_main = Hold{};
        g_main.ped = ped;
        g_main.model = modelRecord(ped);
        if (who >= 0 && g_main.model) g_model[who] = g_main.model;
        g_twinScanAt = 0;
        g_pedWho = who;
    }
    if (who < 0 || !ped) {
        cfit::tick({});
        if (g_setHooked) drainSetLog();
        liveTick(-1);
        return;
    }
    if (!g_attrTried) {
        g_attrTried = true;
        if (hookAttrThunk()) logf("fat level report hooked (game+%X)", kAttrThunk);
        else logf("fat level report: game+%X isn't what 1.0.2.1 has: the game's level can't be held at High", kAttrThunk);
    }
    if (g_attrHooked) drainAttr();
    drainWeights();
    rowTick();
    liveTick(who);
    namesTick(who);
    const uintptr_t store = storeOf(ped);
    g_main.store = store;
    Vec now;
    if (!store || !readDofs(store, now)) return;
    if (g_main.own.empty() && adopt(g_main, who, now)) logf("%s: the body was ours already", whoName(who));
    {
        bool changed = g_setHooked && drainSetLog();
        changed = syncOwn(g_main, now) || changed;
        static double classifyAt = -1;
        if (changed) {
            classifyAt = g_now + 1.5;  // the game blends to a new body over a second or so: read it once it holds
        }
        if (classifyAt > 0 && g_now >= classifyAt) {
            classifyAt = -1;
            classify(who);
        }
    }

    face::tick();
    if (!g_enabled) {
        cfit::tick({});
        restoreHold(g_main, store);
        for (auto& t : g_twins) restoreHold(t, storeOf(t.ped));
        for (auto& t : g_others) restoreHold(t, modelRecord(t.ped) == t.model ? storeOf(t.ped) : 0);
        g_others.clear();
        g_parked.clear();
        return;
    }
    const int stage = shownStage(who);
    applyHold(g_main, store, now, targets(who, stage, g_main.own, cfit::loveOf(ped)));

    static double forcedAt = -1;
    if (g_otherBuild && g_now - forcedAt > 0.25) {  // the game just dressed another body: look for a twin now
        g_twinScanAt = 0;
        forcedAt = g_now;
    }
    g_otherBuild = false;
    scanTwins();
    for (auto& t : g_twins) {
        const uintptr_t ts = storeOf(t.ped);
        t.store = ts;
        Vec tn;
        if (!ts || !readDofs(ts, tn)) continue;
        syncOwn(t, tn);
        applyHold(t, ts, tn, targets(who, stage, t.own, cfit::loveOf(t.ped)));
    }
    // The other character: its body is compared a few times a second only (the setter hook puts our values in as the game
    // writes them), but that it is still there every time, as the hook goes by the store's address.
    const int other = 1 - who, otherStage = shownStage(other);
    const bool look = g_now >= g_otherAt;
    if (look) g_otherAt = g_now + 0.25;
    for (auto it = g_others.begin(); it != g_others.end();) {
        Hold& t = *it;
        const uintptr_t ts = modelRecord(t.ped) == t.model ? storeOf(t.ped) : 0;
        if (!ts) {
            logf("%s's ped %llX gone", whoName(other), (unsigned long long)t.ped);
            it = g_others.erase(it);
            continue;
        }
        ++it;
        if (!look && ts == t.store) continue;
        t.store = ts;
        Vec tn;
        if (!readDofs(ts, tn)) continue;
        syncOwn(t, tn);
        applyHold(t, ts, tn, targets(other, otherStage, t.own, cfit::loveOf(t.ped)));
    }
    {
        std::vector<cfit::Want> peds{{ped, who, stage}};
        for (auto& t : g_twins) peds.push_back({t.ped, who, stage});
        for (auto& t : g_others) peds.push_back({t.ped, other, otherStage});
        cfit::tick(peds);
        clothesRows();
    }
    if (g_fault) {
        logf("a game call faulted: Heavy Weight is off until restart");
        notifyf("Heavy Weight: a game call failed, switched off (ViceHook.log)");
        return;
    }
    // stage changes are only logged: the game's own notification and the Fitness app (stage names) show them
    if (!g_preview && stage >= 0 && stage != g_shownStage[who]) {
        logf("%s: stage %s (vanilla %d, extra %d)", whoName(who), kStageName[stage], g_st[who].vanilla, g_st[who].extra);
        g_shownStage[who] = stage;
    }
}

// ============================================================================================
//  Menu
// ============================================================================================
int menuWho() { return g_pedWho >= 0 ? g_pedWho : LUCIA; }
KeroItem g_previewItem = 0;

void txtWho(void*, char* o, uint32_t n) { snprintf(o, n, "%s", g_pedWho < 0 ? "not Jason or Lucia" : whoName(g_pedWho)); }
void txtOther(void*, char* o, uint32_t n) {
    const int w = 1 - menuWho(), s = stageOf(w);
    snprintf(o, n, "%s: %s%s", whoName(w), s < 0 ? "level not known" : kStageName[s], g_others.empty() ? "" : " (here)");
}
void txtStage(void*, char* o, uint32_t n) {
    const int s = stageOf(menuWho());
    snprintf(o, n, "%s", s < 0 ? "waiting for the game's level (load a save)" : kStageName[s]);
}
void txtDetail(void*, char* o, uint32_t n) {
    const State& s = g_st[menuWho()];
    snprintf(o, n, "vanilla %s, extra %+d", s.vanilla < 0 ? "?" : kVanillaName[s.vanilla], s.extra);
}
void txtSlot(void*, char* o, uint32_t n) {
    if (g_loadedSlot < 0) snprintf(o, n, "none loaded yet");
    else snprintf(o, n, "slot %d", g_loadedSlot);
}

void onGain(void*) {
    State& s = g_st[menuWho()];
    if (s.vanilla < 0) return notifyf("The game's fat level isn't known yet");
    if (stageOf(menuWho()) < kStages - 1) ++s.extra, g_dirty = true;
}
void onLose(void*) {
    State& s = g_st[menuWho()];
    if (s.vanilla < 0) return notifyf("The game's fat level isn't known yet");
    if (stageOf(menuWho()) > 0) --s.extra, g_dirty = true;
}
void onResetExtra(void*) { g_st[menuWho()].extra = 0, g_dirty = true; }
void onEnabled(void*, int32_t v) { g_enabled = v != 0; }
void onNames(void*, int32_t v) { g_namesOn = v != 0; }
void onPreview(void*, int32_t v) { g_preview = v != 0; }
void onFit(void*, int32_t v) { cfit::g_on = v != 0; }
void txtFit(void*, char* o, uint32_t n) {
    if (!cfit::g_why.empty()) return (void)snprintf(o, n, "off: %s", cfit::g_why.c_str());
    if (cfit::g_fault.load()) return (void)snprintf(o, n, "off after a fault (restart)");
    const float* w = cfit::g_want;
    if (w[0] < 0) return (void)snprintf(o, n, cfit::g_on ? "none at this stage" : "switched off");
    snprintf(o, n, "off the body %.1f mm, skin in %.1f mm, shoulders %+.1f cm, arms out %.0f deg", cfit::g_moved.load() * 1000.f, cfit::g_sunk.load() * 1000.f, w[1], w[2]);
}
void onBelly(void*, int on) {
    if (cfit::g_bellyOn != (on != 0)) cfit::g_bellyOn = on != 0, ++cfit::g_version;
}
void onHips(void*, int on) {
    if (cfit::g_hipsOn != (on != 0)) cfit::g_hipsOn = on != 0, ++cfit::g_version;
}
// The Clothes page: a name, a size and (not for the bra) a belly row per layer, for what is worn now.
struct SlotRows { KeroItem head = 0, name = 0, size = 0, belly = 0, under = 0, chest = 0, butt = 0, hips = 0, love = 0, arms = 0; std::string shown; int version = -1; int visible = -1; };
SlotRows g_rows[cfit::LAYERS];
bool g_filling = false;  // the rows are set by the mod, not by the user
int slotIn(void* u) { return int(reinterpret_cast<intptr_t>(u)); }
void txtGarment(void* u, char* o, uint32_t n) {
    const int l = slotIn(u);
    const cfit::Dressed& d = cfit::g_dressed;
    if (d.owner[l].empty()) return (void)snprintf(o, n, "not known");
    snprintf(o, n, "%s%s%s", cfit::garmentOf(d.owner[l]).c_str(), d.others[l].empty() ? "" : " with ", d.others[l].c_str());
}
void setFit(int l, float v, float cfit::Fit::*which, float most) {
    const std::string& m = cfit::g_dressed.owner[l];
    if (g_filling || m.empty() || !std::isfinite(v) || std::fabs(cfit::fitOf(m).*which - v) < 0.01f) return;
    cfit::g_fits[cfit::garmentOf(m)].*which = std::min(most, std::max(0.f, v));
    cfit::g_fitsDirty = true, ++cfit::g_version;
}
void onGarmentSize(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::size, 10.f); }
void onGarmentBelly(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::belly, 15.f); }
void onGarmentUnder(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::under, cfit::kUnderMost); }
void onGarmentChest(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::chest, cfit::kUnderMost); }
void onGarmentButt(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::butt, cfit::kUnderMost); }
void onGarmentHips(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::hips, cfit::kUnderMost); }
void onGarmentLove(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::love, 100.f); }
void onGarmentArms(void* u, float v) { setFit(slotIn(u), v, &cfit::Fit::arms, cfit::kUnderMost); }
void onGarmentReset(void*) {
    for (const std::string& m : cfit::g_dressed.owner)
        if (!m.empty() && cfit::g_fits.erase(cfit::garmentOf(m))) cfit::g_fitsDirty = true;
    ++cfit::g_version;
}
// On the tick: the rows follow what is worn; sizes are saved a moment after the last change.
void clothesRows() {
    const cfit::Dressed& d = cfit::g_dressed;
    g_filling = true;
    for (int l = 0; l < cfit::LAYERS; ++l) {
        SlotRows& s = g_rows[l];
        // a dress fills both layers: one set of rows does for it
        const bool twice = l == cfit::BOTTOM && !d.owner[l].empty() && cfit::garmentOf(d.owner[l]) == cfit::garmentOf(d.owner[cfit::TOP]);
        const int vis = d.has[l] && !d.owner[l].empty() && !twice;
        if (vis != s.visible) {
            s.visible = vis;
            for (KeroItem i : {s.head, s.name, s.under, s.chest, s.butt, s.hips, s.love, s.arms, s.size, s.belly})
                if (i) g_api->item_set_visible(C(), i, vis);
        }
        if (vis && (s.shown != d.owner[l] || s.version != cfit::g_version)) {
            s.shown = d.owner[l], s.version = cfit::g_version;
            const cfit::Fit f = cfit::fitOf(d.owner[l]);
            g_api->item_set_float(C(), s.size, f.size);
            if (s.belly) g_api->item_set_float(C(), s.belly, f.belly), g_api->item_set_float(C(), s.under, f.under);
            if (s.chest) g_api->item_set_float(C(), s.chest, f.chest);
            if (s.arms) g_api->item_set_float(C(), s.arms, f.arms);
            if (s.butt) g_api->item_set_float(C(), s.butt, f.butt), g_api->item_set_float(C(), s.hips, f.hips), g_api->item_set_float(C(), s.love, f.love);
        }
    }
    g_filling = false;
    static double saveAt = 0;
    static int seen = 0;
    if (seen != cfit::g_version) seen = cfit::g_version, saveAt = g_now + 2.0;
    if (cfit::g_fitsDirty && g_now >= saveAt) cfit::saveFits(), saveAt = g_now + 2.0;
}
// ShadesMenu: Reset Everything. Sliders of both to 0, added stages dropped, Preview off, and every body we hold gets
// the game's values from before we first wrote them (not "own", which a value the game limited could have spoiled).
KeroItem g_previewToggle = 0;
KeroItem g_customItem[2][NC] = {};
void resetBody(Hold& h, uintptr_t store) {
    int n = 0;
    if (store)
        for (auto& kv : h.pristine)
            if (guardedSet(store, kv.first, kv.second)) ++n;
    for (auto& kv : h.pristine) h.own[kv.first] = kv.second;
    h.written.clear(), h.letGo.clear(), h.fights.clear();
    logf("reset: ped %llX, %d controls put back", (unsigned long long)h.ped, n);
}
void onResetAll(void*) {
    for (int w : {JASON, LUCIA}) {
        for (int i = 0; i < NC; ++i) {
            g_custom[w][i] = 0;
            if (g_customItem[w][i]) g_api->item_set_float(C(), g_customItem[w][i], 0.f);
        }
        g_st[w].extra = 0;
    }
    g_dirty = true;
    g_preview = false;
    if (g_previewToggle) g_api->item_set_toggle(C(), g_previewToggle, 0);
    resetBody(g_main, g_main.ped ? storeOf(g_main.ped) : 0);
    for (auto& t : g_twins) resetBody(t, storeOf(t.ped));
    for (auto& t : g_others) resetBody(t, modelRecord(t.ped) == t.model ? storeOf(t.ped) : 0);
    g_parked.clear();
    notifyf("everything reset: sliders 0, added stages dropped, Preview off, the game's own body back");
}
// ShadesMenu: body sliders. user = who * 64 + the control's index.
void onCustom(void* u, float v) {
    const int k = int(reinterpret_cast<intptr_t>(u)), w = k / 64, i = k % 64;
    if (w < 0 || w > 1 || i < 0 || i >= NC || !std::isfinite(v)) return;
    g_custom[w][i] = std::min(400.f, std::max(-100.f, v));
}
void onCustomReset(void* u) {
    const int w = int(reinterpret_cast<intptr_t>(u));
    if (w < 0 || w > 1) return;
    for (int i = 0; i < NC; ++i) {
        g_custom[w][i] = 0;
        if (g_customItem[w][i]) g_api->item_set_float(C(), g_customItem[w][i], 0.f);
    }
    notifyf("%s's body sliders are back at 0", whoName(w));
}
void onPreviewStage(void*, int32_t v) { g_previewStage = std::max(0, std::min(kStages - 1, v)); }
void onReload(void*) {
    loadShapes();
    cfit::g_fits.clear();
    cfit::loadFits();
    cfit::g_fitsDirty = false, ++cfit::g_version;
    notifyf("Heavy Weight: settings files reloaded");
}
void onEffectsOff(void*, const KeroEventV1*) {
    g_enabled = false;
    g_preview = false;
}

// Everything of ours out of the game: no thread, hook or pointer of it leads here afterwards. Done once per run; how long
// it took.
bool g_running = false;
DWORD cleanUp() {
    if (!g_running) return 0;
    g_running = false;
    const DWORD t0 = GetTickCount();
    cfit::detach();
    liveStopFind();
    unhookSaves();
    unhookSetter();
    unhookAttrThunk();
    unhookMakeText();
    unhookRow();
    namesRestore();
    // the game's own body back (a reload would otherwise read our values as the game's); only on the game's script thread
    if (g_gameState > 0 && !g_fault && GetCurrentThreadId() == g_tickThread) {
        if (g_main.ped) restoreHold(g_main, storeOf(g_main.ped));
        for (auto& t : g_twins) restoreHold(t, storeOf(t.ped));
        for (auto& t : g_others) restoreHold(t, modelRecord(t.ped) == t.model ? storeOf(t.ped) : 0);
    }
    if (g_gameState > 0 && !g_fault && GetCurrentThreadId() == g_tickThread) face::tick(true);
    face::remove();
    if (g_dirty) saveState();
    if (cfit::g_fitsDirty) cfit::saveFits();
    g_hookTried = g_attrTried = false;
    return GetTickCount() - t0;
}

}  // namespace

extern "C" {
KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_info(KeroseneAddonInfoV1* out) {
    out->abi_major = KEROSENE_ADDON_ABI_MAJOR;
    out->abi_minor = 1;
    snprintf(out->id, sizeof out->id, "%s", WS_ID);
    snprintf(out->name, sizeof out->name, "Heavy Weight");
    snprintf(out->version, sizeof out->version, "0.25.0");
    return KEROSENE_OK;
}

KEROSENE_EXPORT int32_t KEROSENE_CALL kerosene_addon_init(const KeroseneApiV1* api) {
    if (api->size < sizeof(KeroseneApiV1)) return KEROSENE_UNSUPPORTED_ABI;
    g_api = api;
    void* c = api->context;
    char dir[512] = "";
    if (api->get_data_dir(c, dir, sizeof dir) != KEROSENE_OK) return KEROSENE_ERROR;
    g_dir = dir;
    loadShapes();
    loadState();
    loadSlots();
    cfit::loadFits();

    const KeroMenu page = api->menu_create(c, "Heavy Weight");
    const KeroMenu tools = api->menu_create(c, "Heavy Weight Tools");
    api->add_info(c, page, "Character", "Whose body is shaped now.", txtWho, nullptr);
    api->add_info(c, page, "Fat", "The weight stage now (17 stages: Low, Medium 1-3, Chubby 1-4, High 1-5, Max, then by hand Pro Max, Pro Max Ultra, Pro Max Ultra Whale).",
                  txtStage, nullptr);
    api->add_info(c, page, "Levels", "The game's own fat level and the stages added on top of it.", txtDetail, nullptr);
    api->add_info(c, page, "Other Character", "The one you aren't playing: shown at its own stage when it is around.", txtOther, nullptr);
    api->add_info(c, page, "Save", "The save slot loaded: stages are kept per slot when the game saves.", txtSlot, nullptr);
    api->add_info(c, page, "Game Record", "The fitness script's own record of each character (found in the background): its fat level and the "
                  "change it will make tonight. From High on, a gain is taken as a stage and the game stays at High.", txtLive, nullptr);
    const KeroItem en = api->add_toggle(c, page, "Enabled", "Off: the game's own body.", 1, onEnabled, nullptr);
    const KeroItem nm = api->add_toggle(c, page, "Stage Names In Fitness App",
                                        "The Fitness app's Body Fat line and the pause menu's show the stage (e.g. Chubby 2) instead of the game's level.", 1, onNames, nullptr);
    const KeroItem cf = api->add_toggle(c, page, "Clothes Fit",
                                        "Clothes fitted per garment (Clothes page), shoulders and arms further out as the stage grows (the shape "
                                        "files' fit.shoulder_w, fit.arms_out). From Chubby 1 on.", 1, onFit, nullptr);
    const KeroItem bp = api->add_toggle(c, page, "Belly Physics", "The belly swings as the body moves, and the clothes over it too: nothing at the game's own sizes, more with every stage (the shape files' "
                                        "physics.belly, belly_soft, belly_rest). Needs Clothes Fit on.", 1, onBelly, nullptr);
    const KeroItem hp = api->add_toggle(c, page, "Arms Avoid Hips", "Each arm is pushed softly off its own hip when that swings into it; not when a hand rests on the hip. How close they may come: "
                                        "the shape files' fit.hips_gap. Needs Clothes Fit on.", 1, onHips, nullptr);
    for (KeroItem i : {en, nm, cf, bp, hp}) api->item_set_saved(c, i, 1);
    api->add_info(c, page, "Clothes Fit Now", "How far clothes are moved off the body now (the furthest point), and the shoulder width added.", txtFit, nullptr);
    const KeroMenu clothes = api->menu_create(c, "Heavy Weight Clothes");
    api->add_link(c, page, "Clothes Now Worn", "A size for each garment, remembered for it.", clothes);
    static const char* const kSlot[cfit::LAYERS] = {"Top, Dress or Skirt", "Bottoms", "Bra"};
    static const char* const kRows[cfit::LAYERS][5] = {{"Top", "Top Size", "Top Belly", "Belly Under Top", "Chest Under Top"},
                                                            {"Bottoms", "Bottoms Size", "Bottoms Belly", "Belly Under Bottoms", ""}, {"Bra", "Bra Size", "", "", "Chest Under Bra"}};
    for (int l = 0; l < cfit::LAYERS; ++l) {
        void* u = reinterpret_cast<void*>(intptr_t(l));
        SlotRows& s = g_rows[l];
        s.head = api->add_header(c, clothes, kSlot[l]);
        s.name = api->add_info(c, clothes, kRows[l][0], "The garment (its model's name), and what it shares its bones with: garments worn over each other get the "
                               "largest size any of them has.", txtGarment, u);
        if (l != cfit::BRA)
            s.under = api->add_float(c, clothes, kRows[l][3], "While this is worn, the belly's skin goes in by this much of what the stage added; the garment stays as it is. "
                                     "For clothes that cover the belly.", 0.f, 0.f, cfit::kUnderMost, 1.f, "-%.0f%%", onGarmentUnder, u);
        if (l != cfit::BOTTOM)
            s.chest = api->add_float(c, clothes, kRows[l][4], "The same for the breasts: their skin goes in while this is worn. Bras hang on it in part and go in a little too.",
                                     0.f, 0.f, cfit::kUnderMost, 1.f, "-%.0f%%", onGarmentChest, u);
        static const char* const kButt[] = {"Butt Under Top", "Butt Under Bottoms"};
        static const char* const kHips[] = {"Top Hips", "Bottoms Hips"};
        if (l != cfit::BRA) {
            s.butt = api->add_float(c, clothes, kButt[l], "The same for the butt: its skin goes in while this is worn.", 0.f, 0.f, cfit::kUnderMost, 1.f, "-%.0f%%",
                                    onGarmentButt, u);
            s.hips = api->add_float(c, clothes, kHips[l], "The garment itself smaller at the hips and butt: many dresses and pants puff out there at high stages.", 0.f, 0.f,
                                    cfit::kUnderMost, 1.f, "-%.0f%%", onGarmentHips, u);
            s.love = api->add_float(c, clothes, l == cfit::TOP ? "Love Handles With Top" : "Love Handles With Bottoms", "While this is worn, the stage's love handles "
                                    "(body.love_handles) are this much smaller, on her and on the garment.", 0.f, 0.f, 100.f, 5.f, "-%.0f%%", onGarmentLove, u);
        }
        if (l == cfit::TOP)
            s.arms = api->add_float(c, clothes, "Arms Under Top", "The same for the upper arms: their skin goes in below the sleeves while this is worn.", 0.f, 0.f,
                                    cfit::kUnderMost, 1.f, "-%.0f%%", onGarmentArms, u);
        s.size = api->add_float(c, clothes, kRows[l][1], "This garment's shape is this much larger than the body's, all over.", 0.f, 0.f, 10.f, 0.5f, "+%.1f%%",
                                onGarmentSize, u);
        if (l != cfit::BRA)
            s.belly = api->add_float(c, clothes, kRows[l][2], "More of it at the front of the waist only, on top of the size.", 0.f, 0.f, 15.f, 0.5f, "+%.1f%%",
                                     onGarmentBelly, u);
    }
    api->add_action(c, clothes, "Back to Defaults", "Forgets the sizes of what is worn now.", onGarmentReset, nullptr);
    api->add_action(c, page, "Reset Everything", "Both characters: every body slider to 0, the added stages dropped (back to the game's own level), Preview off, "
                    "and the game's own body values put back on the bodies in the world. Clothes sizes and the switches above stay.", onResetAll, nullptr);
    // ShadesMenu: a page of body sliders per character
    for (int w : {LUCIA, JASON}) {
        const KeroMenu sl = api->menu_create(c, w == LUCIA ? "Lucia's Body Sliders" : "Jason's Body Sliders");
        api->add_link(c, page, w == LUCIA ? "Lucia's Body Sliders" : "Jason's Body Sliders",
                      "Each body part by hand, in percent, added on top of the stage (also with the game's own body). Kept between sessions.", sl);
        api->add_action(c, sl, "All Sliders To 0", "Back to the stage's own body.", onCustomReset, reinterpret_cast<void*>(intptr_t(w)));
        static char names[2][NC][40];
        for (int i = 0; i < NC; ++i) {
            char* nm = names[w][i];
            snprintf(nm, 40, "%s", kControls[i].key);
            bool up = true;
            for (char* q = nm; *q; ++q) {
                if (*q == '_') { *q = ' '; up = true; continue; }
                if (up && *q >= 'a' && *q <= 'z') *q = char(*q - 32);
                up = false;
            }
            const char* d = kControls[i].kind == K_MUSCLE ? "Muscle here: more to the right, less to the left."
                          : kControls[i].kind == K_FAT ? "Fat here: more to the right, thinner to the left."
                          : "Shape: one way to the right, the other to the left.";
            g_customItem[w][i] = api->add_float(c, sl, nm, d, 0.f, -100.f, 400.f, 5.f, "%+.0f%%", onCustom, reinterpret_cast<void*>(intptr_t(w * 64 + i)));
            if (g_customItem[w][i]) api->item_set_saved(c, g_customItem[w][i], 1);
        }
    }
    api->add_link(c, page, "Tools", "Change the stage by hand, preview stages, reload shape files.", tools);

    api->add_action(c, tools, "Gain One Stage", "One stage up now.", onGain, nullptr);
    api->add_action(c, tools, "Lose One Stage", "One stage down now.", onLose, nullptr);
    api->add_action(c, tools, "Back to the Game's Level", "Drops every added stage.", onResetExtra, nullptr);
    g_previewToggle = api->add_toggle(c, tools, "Preview", "Show the stage below instead of the real one (nothing is saved).", 0, onPreview, nullptr);
    static const char* names[kStages];
    for (int i = 0; i < kStages; ++i) names[i] = kStageName[i];
    g_previewItem = api->add_list(c, tools, "Preview Stage", "The stage shown while Preview is on.", names, kStages, 0, onPreviewStage, nullptr);
    api->add_action(c, tools, "Reload Settings Files", "Reads garments.ini and the shape files (lucia_fat_medium.ini, lucia_fat_max.ini, jason_fat_max.ini) again.", onReload, nullptr);

    api->subscribe(c, KEROSENE_EVENT_EFFECTS_OFF, onEffectsOff, nullptr);
    api->register_tick(c, tick, nullptr);
    g_running = true;
    if (!hookSaves()) logf("save watch: CreateFileW import not found: stages are not kept per save");
    logf("Heavy Weight 0.25.0 started (data: %s)", dir);
    return KEROSENE_OK;
}

KEROSENE_EXPORT void KEROSENE_CALL kerosene_addon_shutdown(void) {
    const DWORD ms = cleanUp();
    logf("switched off in %lu ms", ms);
    g_api = nullptr;
}

// Insert: ViceHook frees the plugins without a word to Kerosene's addons (kerosene_addon_shutdown isn't called), so what
// we put into the game is taken out here. Kerosene may be gone already: nothing of its API is used.
BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID exiting) {
    if (reason == DLL_PROCESS_DETACH && !exiting) {
        g_detaching = true;
        g_api = nullptr;
        cleanUp();
    }
    return TRUE;
}
}
