#include "features/meta_tuning_fx.h"
#include "engine/feature_guard.h"
#include "features/spawner_fx.h"
#include "data/shades_data.h"
#include "engine/math_utils.h"
#include "engine/meta_editor.h"
#include "engine/rage_engine.h"
#include "engine/world_pools.h"
#include "natives.h"
#include "engine/native_firewall.h"
#include "engine/gamepad.h"
#include "engine/scene_log.h"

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
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace shvi;
namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace M  = shades::engine::meta;
namespace SD = shades::sdata;
namespace SL = shades::engine::scene_log;

namespace shades::features::meta_tuning {

std::vector<std::string> g_weatherCatLabels = { "All", "base", "americas", "summer", "autumn", "spring", "mission" };
std::vector<std::string> g_weatherLabels    = { "(Loading 168 weathers...)" };
std::vector<std::string> g_timecycleLabels  = { "(Loading 4,564 timecycles...)" };
std::vector<std::string> g_explosionLabels  = { "(Loading 68 explosions...)" };
std::vector<std::string> g_radioLabels      = { "(Loading 143 stations...)" };
std::vector<std::string> g_interiorLabels   = { "(Loading 1,357 MLO interiors...)" };
std::vector<std::string> g_worldLocLabels   = { "(Loading 879 locations...)" };
std::vector<std::string> g_objGroupLabels   = { "All" };
std::vector<std::string> g_objLabels        = { "(Loading 26,531 objects...)" };
std::vector<std::string> g_scenarioLabels   = { "(Loading 1,536 scenarios...)" };

const std::vector<const char*>& wepProjModeLabels() {
    static const std::vector<const char*> k = {
        "Stock Ballistics",
        "Explosive Rounds (Grenade)",
        "Incendiary Rounds (Molotov)",
        "Railgun Blast (Heavy)",
        "High-Pressure Water Jet",
        "Flare Gun Rounds",
        "Kinetic Shockwave (Non-Lethal)"
    };
    return k;
}

namespace {

static bool g_worldSynced   = false;
static bool g_objectsSynced = false;
static int  g_curWeatherCat = -1;
static int  g_curObjGroup   = -1;

static std::vector<int> g_filtWeathers;
static std::vector<int> g_filtObjects;

static uint32_t g_activeWeatherHash = 0u;
static std::string g_activeWeatherName = "Default";
static uint32_t g_activeTcHash      = 0u;
static std::string g_activeTcName   = "None";
static float    g_activeTcStrength  = 1.0f;
static int      g_pollTick          = 0;
static float    g_extraFireCooldown = 0.0f;

static std::string getPresetsDir() {
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&getPresetsDir), &hm) && hm) {
        char path[MAX_PATH]{};
        if (GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
            std::string dir(path);
            size_t sl = dir.find_last_of("\\/");
            if (sl != std::string::npos) dir.resize(sl + 1);
            dir += "ShadesPresets";
            CreateDirectoryA(dir.c_str(), nullptr);
            return dir;
        }
    }
    CreateDirectoryA("scripts\\ShadesPresets", nullptr);
    return "scripts\\ShadesPresets";
}

static bool parseSimpleJsonFloat(const std::string& body, const char* key, float& outVal) {
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = body.find(pat);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    const char* p = body.c_str() + pos + 1;
    while (*p == ' ' || *p == '\t') ++p;
    char* end = nullptr;
    float v = std::strtof(p, &end);
    if (end == p || !std::isfinite(v)) return false;
    outVal = v;
    return true;
}

static bool parseSimpleJsonInt(const std::string& body, const char* key, int& outVal) {
    float f = 0.0f;
    if (!parseSimpleJsonFloat(body, key, f)) return false;
    outVal = static_cast<int>(std::lround(f));
    return true;
}

static bool parseSimpleJsonHex(const std::string& body, const char* key, uint32_t& outVal) {
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = body.find(pat);
    if (pos == std::string::npos) return false;
    pos = body.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < body.size() && (body[pos] == ' ' || body[pos] == '\t')) ++pos;
    if (pos >= body.size() || body[pos] != '"') return false;
    size_t endQ = body.find('"', pos + 1);
    if (endQ == std::string::npos) return false;
    std::string hex = body.substr(pos + 1, endQ - pos - 1);
    outVal = static_cast<uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
    return true;
}

static void syncMetaHandlingToGlobal(const ShadesState& s) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_state.metaVehLiveEnabled = s.metaVehLiveEnabled;
    g_state.metaVehGripMult    = s.metaVehGripMult;
    g_state.metaVehTopSpeedMod = s.metaVehTopSpeedMod;
    g_state.metaVehTransSpeed  = s.metaVehTransSpeed;
    g_state.metaVehFlatMaxVel  = s.metaVehFlatMaxVel;
    g_state.metaVehGravity     = s.metaVehGravity;
    g_state.metaVehAccelBoost  = s.metaVehAccelBoost;
    g_state.metaVehBrakeBoost  = s.metaVehBrakeBoost;
    g_state.metaVehDownforce   = s.metaVehDownforce;
    g_state.metaVehDriftSlip   = s.metaVehDriftSlip;
    g_state.metaVehTopSpeedPct   = s.metaVehTopSpeedPct;
    g_state.metaVehSteerBoost    = s.metaVehSteerBoost;
    g_state.metaVehStability     = s.metaVehStability;
    g_state.metaVehAirControl    = s.metaVehAirControl;
    g_state.metaVehLaunchControl = s.metaVehLaunchControl;
    g_state.metaVehDriftTyres    = s.metaVehDriftTyres;
    g_state.metaVehNoSpeedCap    = s.metaVehNoSpeedCap;
    g_state.vehPowerMult         = s.vehPowerMult;
    g_state.vehInvincible      = s.vehInvincible;
}

static void syncMetaWeaponToGlobal(const ShadesState& s) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_state.metaWepLiveEnabled  = s.metaWepLiveEnabled;
    g_state.metaWepDamageMult   = s.metaWepDamageMult;
    g_state.metaWepFireRateMult = s.metaWepFireRateMult;
    g_state.metaWepKnockback    = s.metaWepKnockback;
    g_state.metaWepSpreadFloor  = s.metaWepSpreadFloor;
    g_state.metaWepNoRecoil     = s.metaWepNoRecoil;
    g_state.metaWepProjModeIdx  = s.metaWepProjModeIdx;
}

static void syncMetaAtmoToGlobal(const ShadesState& s) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_state.metaTimecycleStrength = s.metaTimecycleStrength;
    g_state.v2WaterOffset         = s.v2WaterOffset;
    g_state.v2SeaState            = s.v2SeaState;
}

static void rebuildWeatherFilter(int catIdx, int& idxRef) {
    g_filtWeathers.clear();
    const auto& ws = SD::weathers();
    if (ws.empty()) return;
    int ci = std::clamp(catIdx, 0, static_cast<int>(g_weatherCatLabels.size()) - 1);
    std::string want = g_weatherCatLabels[ci];
    std::vector<std::string> labels;
    labels.reserve(ws.size());
    for (int i = 0; i < static_cast<int>(ws.size()); ++i) {
        if (ci == 0 || ws[i].category == want) {
            g_filtWeathers.push_back(i);
            labels.push_back("[" + ws[i].category + "] " + ws[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No weathers)");
    if (idxRef >= static_cast<int>(labels.size())) idxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_weatherLabels = std::move(labels);
    }
    g_curWeatherCat = ci;
}

static void rebuildObjectFilter(int grpIdx, int& idxRef) {
    g_filtObjects.clear();
    const auto& grps = SD::objectGroups();
    const auto& objs = SD::objects();
    if (objs.empty() || grps.empty()) return;
    int gi = std::clamp(grpIdx, 0, static_cast<int>(grps.size()) - 1);
    const std::string& want = grps[gi];
    std::vector<std::string> labels;
    // Cap unfiltered "All" list to 4000 for snappy dropdown UI; per-group lists are full!
    int cap = (gi == 0) ? 4000 : 12000;
    labels.reserve(std::min<size_t>(objs.size(), static_cast<size_t>(cap)));
    for (int i = 0; i < static_cast<int>(objs.size()); ++i) {
        if (gi == 0 || objs[i].group == want) {
            g_filtObjects.push_back(i);
            char dim[48];
            float sx = objs[i].maxX - objs[i].minX;
            float sy = objs[i].maxY - objs[i].minY;
            float sz = objs[i].maxZ - objs[i].minZ;
            std::snprintf(dim, sizeof(dim), " (%.1fx%.1fx%.1fm)", sx, sy, sz);
            labels.push_back(objs[i].name + dim);
            if (static_cast<int>(labels.size()) >= cap) break;
        }
    }
    if (labels.empty()) labels.push_back("(No objects in group)");
    if (idxRef >= static_cast<int>(labels.size())) idxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_objLabels = std::move(labels);
    }
    g_curObjGroup = gi;
}

static void syncPacksOnce(ShadesState& s) {
    if (!g_worldSynced && SD::isWorldReady()) {
        g_worldSynced = true;
        std::vector<std::string> tcs, exps, rads, intrs, locs, scens;
        tcs.reserve(SD::timecycles().size());
        for (const auto& t : SD::timecycles()) tcs.push_back("[" + t.group + "] " + t.name);
        if (tcs.empty()) tcs.push_back("(No timecycles)");

        exps.reserve(SD::explosions().size());
        for (const auto& e : SD::explosions()) {
            char buf[96];
            std::snprintf(buf, sizeof(buf), "#%02d %s (r=%.1fm)", e.index, e.tag.c_str(), e.radius);
            exps.emplace_back(buf);
        }
        if (exps.empty()) exps.push_back("(No explosions)");

        rads.reserve(SD::radioStations().size());
        for (const auto& r : SD::radioStations()) {
            std::string tag = r.hidden ? "[Hidden] " : (r.onWheel ? "[Wheel] " : "[Alt] ");
            rads.push_back(tag + r.displayName + " (" + std::to_string(r.trackCount) + " trk)");
        }
        if (rads.empty()) rads.push_back("(No stations)");

        intrs.reserve(SD::interiors().size());
        for (const auto& it : SD::interiors()) {
            intrs.push_back("[" + it.group + "] " + it.displayName + " (" + std::to_string(it.rooms) + " rm)");
        }
        if (intrs.empty()) intrs.push_back("(No interiors)");

        locs.reserve(SD::worldLocations().size());
        for (const auto& lc : SD::worldLocations()) {
            locs.push_back("[" + lc.kind + "] " + lc.displayName + " — " + lc.region);
        }
        if (locs.empty()) locs.push_back("(No locations)");

        scens.reserve(SD::scenarios().size());
        for (const auto& sc : SD::scenarios()) {
            scens.push_back("[" + sc.group + "] " + sc.name);
        }
        if (scens.empty()) scens.push_back("(No scenarios)");

        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            g_timecycleLabels = std::move(tcs);
            g_explosionLabels = std::move(exps);
            g_radioLabels     = std::move(rads);
            g_interiorLabels  = std::move(intrs);
            g_worldLocLabels  = std::move(locs);
            g_scenarioLabels  = std::move(scens);
        }
        rebuildWeatherFilter(s.metaWeatherCatIdx, s.metaWeatherIdx);
    }

    if (!g_objectsSynced && SD::isObjectsReady()) {
        g_objectsSynced = true;
        std::vector<std::string> grps = SD::objectGroups();
        if (grps.empty()) grps.push_back("All");
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            g_objGroupLabels = std::move(grps);
        }
        rebuildObjectFilter(s.metaObjGroupIdx, s.metaObjIdx);
    }
}


// ============================================================================
// Handling Studio v2 (2026-12-11)
// Playtest: "handling editor is very broken". Causes found in the game image:
//  * Top Speed wrote a multiplier (0.2-5.0) into physComp +0x460, but MODIFY_VEHICLE_TOP_SPEED (0x310FA10) shows the
//    game keeps a PERCENT there, clamped to -99..100. "3.8x" really meant +3.8 %.
//  * Flat Max Velocity wrote CHandlingData +0x9C, which every car of that model shares, so traffic changed too.
//  * Reset put back 1.0 instead of the car's real values: the stock snapshot threw away anything outside 0.05..10.
//  * Gravity 9.8 was forced on every car every frame, even untouched; 0x11D9480 multiplies by a per-class scale.
//  * Throttle / brake / steer assists read the W/S/A/D keys: nothing on a controller, and they fired while typing.
// Now: friction, top speed and power go through the game's own natives, each car's raw values are snapshotted and
// put back when you leave it or switch the studio off, values are only written when they change (plus a slow
// refresh), and every assist reads the game's vehicle controls.
// ============================================================================
namespace {
constexpr Hash kInAccel = 0x5B9FD4E2u, kInBrake = 0x6E1F639Bu, kInSteer = 0xF1E2852Cu, kInPitch = 0x8A81C00Cu,
               kInHand = 0x65D24C98u,
               kInFlyUp = 0x7232BAB3u, kInFlyDown = 0x084DFF95u, kInPlaneUp = 0x0A51C67Eu;   // input_veh_fly_throttle_up/down, input_veh_plane_throttle_up

struct StudioCar {
    Vehicle  v{};
    bool     snapped = false;
    float    stockFriction = 0.0f, stockGravity = 9.8f, stockTop = 0.0f;
    float    stockMaxSpd = 40.0f;                 // m/s, the car's own estimated top speed before any change
    float    learnedTop = 0.0f;                   // m/s, where the car really stops gaining at full throttle (0 = not yet)
    bool     aircraft = false;                    // plane or helicopter: the speed push works in the air too
    bool     heli = false;                        // helicopters speed up by tilting, not throttle: push on speed alone
    bool     sawThrottle = false;                 // a throttle control has read > 0.3 in this aircraft
    float    aGrip = -999.0f, aTop = -999.0f, aGrav = -999.0f;
    bool     aDrift = false, aCap = false, touchedGrav = false, touchedGrip = false;
    DWORD    nextRefresh = 0;
};
StudioCar g_studio;
float     g_launchCharge = 0.0f;
bool      g_launchArmed = false;
float     g_launchBoostLeft = 0.0f, g_launchBoostAccel = 0.0f;
float     g_prevFwd = 0.0f, g_accelEma = 0.0f, g_pushExtra = 0.0f, g_noPushTime = 0.0f, g_stallTime = 0.0f;
int       g_topLogs = 0, g_ignoredStalls = 0;
Vec3      g_prevR{}, g_prevF{}, g_prevU{};                 // the car's axes last frame (for measuring its spin)
bool      g_haveAxes = false, g_latValid = false;
float     g_prevLat = 0.0f;
int       g_assistLogs = 0;
DWORD     g_nextAssistLog = 0;
DWORD     g_nextTopLog = 0;

// Playtest 2 (2026-12-11): launch control never fired. The game's vehicle controls are read first; a connected
// controller's triggers and (game window focused, menu closed) the keyboard are read too, and the largest value wins,
// so one dead source can't switch an assist off. The HANDLING log lines show which source saw the press.
struct DriveIn {
    float gas = 0.0f, brake = 0.0f, hand = 0.0f, steer = 0.0f, pitch = 0.0f;
    float ctlGas = 0.0f, padGas = 0.0f, keyGas = 0.0f, ctlBrake = 0.0f, padBrake = 0.0f, keyBrake = 0.0f, ctlHand = 0.0f;
};
DriveIn g_lastIn;
int     g_inLogs = 0;
DWORD   g_nextInLog = 0;

bool gameHasFocus() {
    HWND w = GetForegroundWindow();
    if (!w) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    return pid == GetCurrentProcessId();
}
float keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) ? 1.0f : 0.0f; }

DriveIn readDriveInput(float dt, bool inAir) {
    static shades::engine::gamepad::PadTracker pad;
    const auto& ps = pad.poll(dt);
    DriveIn in;
    in.ctlGas   = std::clamp(N::PAD::GET_CONTROL_NORMAL(0, kInAccel), 0.0f, 1.0f);
    in.ctlBrake = std::clamp(N::PAD::GET_CONTROL_NORMAL(0, kInBrake), 0.0f, 1.0f);
    in.ctlHand  = N::PAD::IS_CONTROL_PRESSED(0, kInHand) ? 1.0f : 0.0f;
    const float ctlSteer = std::clamp(N::PAD::GET_CONTROL_NORMAL(0, kInSteer), -1.0f, 1.0f);
    const float ctlPitch = std::clamp(N::PAD::GET_CONTROL_NORMAL(0, kInPitch), -1.0f, 1.0f);
    float padSteer = 0.0f, padPitch = 0.0f;
    if (ps.connected) {
        in.padGas = ps.rt; in.padBrake = ps.lt;
        padSteer = ps.lx; padPitch = -ps.ly;                               // stick up = nose down, like the game's axis
    }
    const bool keysOk = gameHasFocus() && !g_menuOpen.load();
    float keySteer = 0.0f, keyPitch = 0.0f, keyHand = 0.0f;
    if (keysOk) {
        in.keyGas   = std::max(keyDown('W'), keyDown(VK_UP));
        in.keyBrake = std::max(keyDown('S'), keyDown(VK_DOWN));
        keyHand     = keyDown(VK_SPACE);
        keySteer    = std::max(keyDown('D'), keyDown(VK_RIGHT)) - std::max(keyDown('A'), keyDown(VK_LEFT));
        if (inAir) keyPitch = in.keyBrake - in.keyGas;                     // W tips the nose down in the air
    }
    in.gas   = std::max({ in.ctlGas, in.padGas, in.keyGas });
    in.brake = std::max({ in.ctlBrake, in.padBrake, in.keyBrake });
    in.hand  = std::max(in.ctlHand, keyHand);
    in.steer = std::fabs(ctlSteer) > 0.05f ? ctlSteer : std::fabs(padSteer) > 0.05f ? padSteer : keySteer;
    in.pitch = std::fabs(ctlPitch) > 0.05f ? ctlPitch : std::fabs(padPitch) > 0.05f ? padPitch : keyPitch;
    return in;
}

// GET_ENTITY_ROTATION_VELOCITY (0x9749C5EA51F1FB46) is NOT used: it runs the world-space spin through the car's
// matrix a second time (see the assists block in tickHandlingStudio).

void studioRestore() {
    if (!g_studio.snapped) { g_studio = StudioCar{}; return; }
    Vehicle v = g_studio.v;
    if (v.valid() && N::ENTITY::DOES_ENTITY_EXIST(v)) {
        if (void* vp = R::resolveEntityPtr(v)) {
            M::VehLiveHandling cur{};
            if (M::readVehLiveHandling(vp, cur)) {
                M::writeVehPhysRaw(vp,
                    g_studio.touchedGrip ? g_studio.stockFriction : cur.gripMult,
                    g_studio.touchedGrav ? g_studio.stockGravity : cur.gravity,
                    g_studio.stockTop);
            }
        }
        if (g_studio.aDrift) invoke<void>(0x119635536CC86D8Eull, v, false);
    }
    g_studio = StudioCar{};
}

void tickHandlingStudio(const ShadesState& s, Vehicle veh, bool inVeh, void* vehPtr, float ft) {
    const bool on = s.metaVehLiveEnabled && inVeh && veh.valid() && vehPtr;
    if (!on || g_studio.v != veh) studioRestore();
    if (!on) { g_launchCharge = 0.0f; g_launchArmed = false; g_launchBoostLeft = 0.0f; g_lastIn = DriveIn{}; return; }

    if (!g_studio.snapped) {
        M::VehLiveHandling h{};
        if (!M::readVehLiveHandling(vehPtr, h)) return;
        g_studio.v = veh;
        g_studio.snapped = true;
        g_studio.stockFriction = h.gripMult;
        g_studio.stockGravity  = std::isfinite(h.gravity) ? h.gravity : 9.8f;
        g_studio.stockTop      = std::isfinite(h.topSpeedMod) ? h.topSpeedMod : 0.0f;
        const float est = invoke<float>(0x6EAD60F401AD0CBBull, veh);       // GET_VEHICLE_ESTIMATED_MAX_SPEED, m/s
        g_studio.stockMaxSpd = (std::isfinite(est) && est > 5.0f && est < 200.0f) ? est : 40.0f;
        g_prevFwd = 0.0f; g_accelEma = 0.0f; g_pushExtra = 0.0f; g_noPushTime = 0.0f; g_stallTime = 0.0f;
        g_inLogs = 0; g_topLogs = 0; g_ignoredStalls = 0; g_assistLogs = 0;
        g_haveAxes = false; g_latValid = false; g_prevLat = 0.0f;
        const uint64_t mdl = (uint64_t)N::ENTITY::GET_ENTITY_MODEL(veh);
        g_studio.heli     = N::VEHICLE::IS_THIS_MODEL_A_HELI(mdl);
        g_studio.aircraft = g_studio.heli || N::VEHICLE::IS_THIS_MODEL_A_PLANE(mdl);
        SL::event("HANDLING", "studio took %s: stock top %.0f km/h, grip %.2f, top mod %+.1f, gravity %.1f",
                  g_studio.aircraft ? "aircraft" : "car", g_studio.stockMaxSpd * 3.6f, h.gripMult, h.topSpeedMod, h.gravity);
    }

    // ---- values: only written when they change, plus a 1.5 s refresh (mod shop / game code can overwrite them)
    const DWORD now = GetTickCount();
    const bool refresh = (int)(now - g_studio.nextRefresh) >= 0;
    if (refresh) g_studio.nextRefresh = now + 1500;
    const float grip = std::clamp(s.metaVehGripMult, 0.1f, 8.0f);
    const float top  = std::clamp(s.metaVehTopSpeedPct, -90.0f, 100.0f);
    const float grav = std::clamp(s.metaVehGravity, -30.0f, 50.0f);
    if (refresh || grip != g_studio.aGrip) {
        if (std::fabs(grip - 1.0f) > 0.01f || g_studio.touchedGrip) {
            N::VEHICLE::SET_VEHICLE_FRICTION_OVERRIDE(veh, grip);
            g_studio.touchedGrip = true;
        }
        g_studio.aGrip = grip;
    }
    if (refresh || top != g_studio.aTop) {
        N::VEHICLE::MODIFY_VEHICLE_TOP_SPEED(veh, top);
        g_studio.aTop = top;
    }
    // Gravity is applied per frame below (velocity); the game's own per-car gravity (+0x448 via 0x11D9480) showed no
    // effect in the playtest, so it is left untouched now.
    if (s.metaVehDriftTyres != g_studio.aDrift) {
        invoke<void>(0x119635536CC86D8Eull, veh, s.metaVehDriftTyres);
        g_studio.aDrift = s.metaVehDriftTyres;
    }
    if ((s.metaVehNoSpeedCap || top > 0.5f) && (refresh || !g_studio.aCap)) {
        N::ENTITY::SET_ENTITY_MAX_SPEED(veh, 1000.0f);
        g_studio.aCap = true;
    }

    // ---- per-frame assists, driven by the game's vehicle controls (keyboard and controller alike)
    const float dt    = std::min(ft, 0.05f);
    const bool  inAir = N::ENTITY::IS_ENTITY_IN_AIR(veh);
    const DriveIn in  = readDriveInput(dt, inAir);
    g_lastIn = in;
    const float gas = in.gas, brake = in.brake, steer = in.steer, pitch = in.pitch;   // steer -1 left .. +1 right
    float flyUp = 0.0f, flyDown = 0.0f;                                  // plane / heli throttle (exist in the game image)
    if (g_studio.aircraft) {
        flyUp   = std::clamp(std::max(N::PAD::GET_CONTROL_NORMAL(0, kInFlyUp), N::PAD::GET_CONTROL_NORMAL(0, kInPlaneUp)), 0.0f, 1.0f);
        flyDown = std::clamp(N::PAD::GET_CONTROL_NORMAL(0, kInFlyDown), 0.0f, 1.0f);
    }
    if ((gas > 0.5f || brake > 0.5f || in.hand > 0.5f || flyUp > 0.5f || flyDown > 0.5f) && g_inLogs < 6 && (int)(now - g_nextInLog) >= 0) {
        ++g_inLogs;
        g_nextInLog = now + 2500;
        SL::event("HANDLING", "input gas %.2f (game %.2f pad %.2f keys %.0f) brake %.2f (game %.2f pad %.2f keys %.0f) handbrake %.0f | fly throttle up %.2f down %.2f",
                  gas, in.ctlGas, in.padGas, in.keyGas, brake, in.ctlBrake, in.padBrake, in.keyBrake, in.hand, flyUp, flyDown);
    }
    const Vec3  fwd   = N::ENTITY::GET_ENTITY_FORWARD_VECTOR(veh);
    Vec3        vel   = N::ENTITY::GET_ENTITY_VELOCITY(veh);
    const float spd   = std::sqrt(vel.x * vel.x + vel.y * vel.y + vel.z * vel.z);
    const float fwdSpd = vel.x * fwd.x + vel.y * fwd.y + vel.z * fwd.z;
    bool velDirty = false;

    if (!inAir && s.metaVehAccelBoost > 0.1f && gas > 0.05f) {          // extra thrust, scaled by how hard you press
        const float push = s.metaVehAccelBoost * gas * dt;
        vel.x += fwd.x * push; vel.y += fwd.y * push; vel.z += fwd.z * push * 0.25f;
        velDirty = true;
    }
    // Top speed v3 (playtest 4, 2026-12-12). v2 let the learned top speed rise whenever the car went faster than it
    // without a push, which it always did right after a push, so every run raised the next target (115 -> 247 -> 313
    // km/h, target 626). It also learned 44 km/h when the car was only held back. Now:
    //  * the learned top speed only comes from a real stall (full throttle, no push for 1 s, smoothed accel under
    //    0.6 m/s2 for 1.2 s), never goes up afterwards, and a stall under half the game's estimate (a hill, a wall,
    //    traffic) is ignored;
    //  * aircraft get the push too (it was ground-only, so planes kept their limit): it acts along the direction of
    //    flight, reads the plane throttle, and holds off while you throttle down or brake.
    const bool  air    = g_studio.aircraft;
    const float runSpd = air ? spd : fwdSpd;
    Vec3 dir = fwd;
    if (air && spd > 5.0f) dir = Vec3{ vel.x / spd, vel.y / spd, vel.z / spd, 0.0f };
    if (air && (flyUp > 0.3f || gas > 0.3f)) g_studio.sawThrottle = true;
    const float thr = !air ? gas : (g_studio.heli || !g_studio.sawThrottle) ? 1.0f       // helis / no readable throttle: speed only
                                 : std::max(flyUp, gas);
    {
        const float a = (runSpd - g_prevFwd) / std::max(dt, 0.001f);
        g_prevFwd = runSpd;
        g_accelEma += (std::clamp(a, -30.0f, 30.0f) - g_accelEma) * std::min(1.0f, dt * 3.0f);
    }
    bool pushing = false;
    const bool canPush = air ? (flyDown < 0.3f && brake < 0.3f) : !inAir;
    if (canPush && std::fabs(top) > 0.5f) {
        const float natural = g_studio.learnedTop > 0.0f ? g_studio.learnedTop : g_studio.stockMaxSpd;
        const float target  = natural * (1.0f + top / 100.0f);
        if (top > 0.0f && thr > 0.3f) {
            const bool stalled = g_noPushTime > 1.0f && thr > 0.85f && runSpd > 12.0f && g_accelEma < 0.6f;
            g_stallTime = stalled ? g_stallTime + dt : 0.0f;
            if (g_stallTime > 1.2f && runSpd < natural * 0.97f) {
                g_stallTime = 0.0f;
                if (runSpd >= g_studio.stockMaxSpd * 0.5f) {
                    g_studio.learnedTop = runSpd;
                    SL::event("HANDLING", "%s tops out at %.0f km/h on its own (game estimate %.0f) - boosting to %.0f km/h",
                              air ? "aircraft" : "car", runSpd * 3.6f, g_studio.stockMaxSpd * 3.6f, runSpd * (1.0f + top / 100.0f) * 3.6f);
                } else if (g_ignoredStalls < 4) {
                    ++g_ignoredStalls;
                    SL::event("HANDLING", "held at %.0f km/h, under half the game's %.0f km/h estimate - a hill, wall or traffic, not its top speed",
                              runSpd * 3.6f, g_studio.stockMaxSpd * 3.6f);
                }
            }
            const float nat2 = g_studio.learnedTop > 0.0f ? g_studio.learnedTop : g_studio.stockMaxSpd;
            const float tgt2 = nat2 * (1.0f + top / 100.0f);
            if (runSpd >= nat2 * 0.9f && runSpd < tgt2) {
                pushing = true;
                if (g_accelEma < 1.0f) g_pushExtra = std::min(25.0f, g_pushExtra + 8.0f * dt);   // drag is winning
                else                   g_pushExtra = std::max(0.0f, g_pushExtra - 4.0f * dt);
                const float room  = std::clamp((tgt2 - runSpd) / 5.0f, 0.0f, 1.0f);           // eases in near the target
                const float accel = (3.0f + 8.0f * top / 100.0f + g_pushExtra) * thr * room;
                vel.x += dir.x * accel * dt; vel.y += dir.y * accel * dt;
                if (air) vel.z += dir.z * accel * dt;                                          // planes fly where they point
                velDirty = true;
            }
            if (g_topLogs < 25 && (int)(now - g_nextTopLog) >= 0) {
                ++g_topLogs;
                g_nextTopLog = now + 3000;
                SL::event("HANDLING", "top speed%s: %.0f km/h, accel %.1f m/s2, natural top %.0f (%s), target %.0f, push %s +%.1f",
                          air ? " (aircraft)" : "", runSpd * 3.6f, g_accelEma, nat2 * 3.6f,
                          g_studio.learnedTop > 0.0f ? "learned" : "game estimate", tgt2 * 3.6f, pushing ? "ON" : "off", g_pushExtra);
            }
        } else if (top < 0.0f && runSpd > target) {
            const float cut = std::min(runSpd - target, 15.0f * dt);
            vel.x -= dir.x * cut; vel.y -= dir.y * cut;
            if (air) vel.z -= dir.z * cut;
            velDirty = true;
        }
    }
    if (pushing) g_noPushTime = 0.0f; else { g_noPushTime += dt; g_pushExtra = std::max(0.0f, g_pushExtra - 10.0f * dt); }
    if (s.metaVehLaunchControl) {
        // Hold brake (or handbrake) + gas while stopped; the car is held still while it charges, then let go of the
        // brake and the launch pushes for 0.7 s (a single velocity kick was too easy for the tyres to eat).
        const bool hold = brake > 0.3f || in.hand > 0.3f;
        if (spd < 3.0f && gas > 0.3f && hold) {
            const bool wasArmed = g_launchArmed;
            g_launchCharge = std::min(1.0f, g_launchCharge + dt * 0.8f);
            g_launchArmed = g_launchCharge > 0.35f;
            if (g_launchArmed && !wasArmed) {
                pushToast("Launch control armed - let go of the brake");
                SL::event("HANDLING", "launch armed (gas %.2f brake %.2f handbrake %.0f)", gas, brake, in.hand);
            }
            vel.x *= 0.3f; vel.y *= 0.3f;                                  // burnout or reverse can't creep away
            velDirty = true;
        } else if (g_launchArmed && gas > 0.3f && !hold) {
            const float kick = 12.0f + 24.0f * g_launchCharge;            // m/s gained over the launch
            g_launchBoostLeft = 0.7f;
            g_launchBoostAccel = kick / 0.7f;
            SL::event("HANDLING", "launch fired: +%.0f km/h over 0.7 s (charge %.2f)", kick * 3.6f, g_launchCharge);
            g_launchArmed = false; g_launchCharge = 0.0f;
            pushToast("Launch!");
        } else if (gas < 0.15f || spd > 6.0f) {
            g_launchArmed = false; g_launchCharge = 0.0f;
        }
    }
    if (g_launchBoostLeft > 0.0f) {
        g_launchBoostLeft -= dt;
        if (!inAir && brake < 0.3f) {
            vel.x += fwd.x * g_launchBoostAccel * dt; vel.y += fwd.y * g_launchBoostAccel * dt;
            velDirty = true;
        }
    }
    // ---- Grip & Steering and Brakes, Aero & Gravity v3 (2026-12-12) -------------------------------------------------
    // Playtest: none of these did anything you could feel. Causes found:
    //  * Steering boost, drift assist and stability read GET_ENTITY_ROTATION_VELOCITY. Disassembly (0x3C2FA50): it takes
    //    the physics spin, which is already world-space, and turns it through the car's matrix a second time, so roll and
    //    pitch came back pointing the wrong way. And the turn help only added ~0.03 rad/s a frame, which the tyres took
    //    straight back.
    //  * Grip was only SET_VEHICLE_FRICTION_OVERRIDE; downforce pushed down by about 1 m/s2; gravity went into +0x448
    //    (0x11D9480) with no visible effect; brakes only acted through a small per-frame factor.
    // Now the studio measures the car's spin itself from how its axes moved since the last frame (world-space, what
    // SET_ENTITY_ANGULAR_VELOCITY takes: 0x16FF9F0 hands it straight to the collider), and every effect acts on the
    // car's velocity or spin directly. Both are confirmed to work in game: the top speed push uses them.
    const Vec3 pos = N::ENTITY::GET_ENTITY_COORDS(veh, true);
    auto axisOf = [&](float x, float y, float z) {
        const Vec3 o = N::ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(veh, Vec3{ x, y, z, 0.0f });
        Vec3 a{ o.x - pos.x, o.y - pos.y, o.z - pos.z, 0.0f };
        const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
        if (l > 1e-4f) { a.x /= l; a.y /= l; a.z /= l; }
        return a;
    };
    const Vec3 rgt = axisOf(1.0f, 0.0f, 0.0f), up = axisOf(0.0f, 0.0f, 1.0f);
    Vec3 w{};
    bool haveW = false;
    if (g_haveAxes && dt > 0.001f) {
        // Small rotation phi between frames: phi = 0.5 * sum over the three axes of (old axis x new axis).
        auto cr = [](Vec3 a, Vec3 b) { return Vec3{ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f }; };
        const Vec3 c1 = cr(g_prevR, rgt), c2 = cr(g_prevF, fwd), c3 = cr(g_prevU, up);
        const float k = 0.5f / dt;
        w = Vec3{ (c1.x + c2.x + c3.x) * k, (c1.y + c2.y + c3.y) * k, (c1.z + c2.z + c3.z) * k, 0.0f };
        haveW = std::isfinite(w.x) && std::isfinite(w.y) && std::isfinite(w.z) && (w.x * w.x + w.y * w.y + w.z * w.z) < 400.0f;
    }
    g_prevR = rgt; g_prevF = fwd; g_prevU = up; g_haveAxes = true;

    const bool ground = !inAir && !air;
    const float steerAbs = std::fabs(steer);
    // Effective grip: slider x drift tyres x downforce at speed x drift assist while steering hard x stability when
    // going straight. Above 1 the sideways slide is bled off; below 1 part of what the tyres take away each frame is
    // handed back, so the car keeps sliding.
    const float speedSq = std::min(1.0f, (spd / 35.0f) * (spd / 35.0f));
    const float aero = s.metaVehDownforce > 0.1f ? s.metaVehDownforce * speedSq : 0.0f;         // 0..30
    float g = grip * (s.metaVehDriftTyres ? 0.6f : 1.0f) * (1.0f + aero * 0.04f);
    if (s.metaVehDriftSlip > 0.05f && steerAbs > 0.3f && spd > 8.0f)
        g *= 1.0f - std::clamp(0.2f * s.metaVehDriftSlip * steerAbs, 0.0f, 0.7f);
    if (s.metaVehStability > 0.02f && steerAbs < 0.1f) g *= 1.0f + s.metaVehStability;
    const float lat0 = vel.x * rgt.x + vel.y * rgt.y + vel.z * rgt.z;                          // + = sliding right
    float lat = lat0;
    if (ground && spd > 2.0f) {
        if (g > 1.02f) {
            lat *= std::max(0.0f, 1.0f - (g - 1.0f) * 3.0f * dt);
        } else if (g < 0.98f && g_latValid && std::fabs(g_prevLat) > 0.3f && lat0 * g_prevLat > 0.0f &&
                   std::fabs(lat0) < std::fabs(g_prevLat)) {
            lat += std::clamp((g_prevLat - lat0) * (1.0f - g) * 0.9f, -0.6f, 0.6f);
        }
    }
    if (lat != lat0) {
        const float d = lat - lat0;
        vel.x += rgt.x * d; vel.y += rgt.y * d; vel.z += rgt.z * d;
        velDirty = true;
    }
    g_prevLat = lat;
    g_latValid = ground && spd > 2.0f;

    float brakeCut = 0.0f;
    if (ground && s.metaVehBrakeBoost > 1.05f && brake > 0.05f && fwdSpd > 1.0f) {
        // On top of the car's own brakes: 1x = stock, 2x = +7 m/s2, 5x = +28 m/s2. Never pushes you backwards.
        brakeCut = std::min(fwdSpd, (s.metaVehBrakeBoost - 1.0f) * 7.0f * brake * dt);
        vel.x -= fwd.x * brakeCut; vel.y -= fwd.y * brakeCut;
        velDirty = true;
    }
    if (ground && aero > 0.05f) {                                       // pushes into the road (30 = +10 m/s2)
        vel.z -= aero * 0.35f * dt;
        velDirty = true;
    }
    if (std::fabs(grav - 9.8f) > 0.05f) {                               // this car's gravity: the game's 9.8 plus the difference
        vel.z += (9.8f - grav) * dt;
        velDirty = true;
    }
    if (velDirty) N::ENTITY::SET_ENTITY_VELOCITY(veh, Vec3{ vel.x, vel.y, vel.z, 0.0f });

    bool rotDirty = false;
    Vec3 wn = w;
    if (haveW && !air) {
        if (!inAir) {
            const float speedK = std::clamp((spd - 3.0f) / 12.0f, 0.0f, 1.0f);
            const float want = -steer * (fwdSpd >= 0.0f ? 1.0f : -1.0f);     // + = turn left (counter-clockwise from above)
            if (s.metaVehSteerBoost > 0.05f && steerAbs > 0.05f && speedK > 0.0f) {
                // Turn help: while you steer, the car turns at least this fast (rad/s), pulled in quickly.
                const float target = want * (0.35f + 0.55f * s.metaVehSteerBoost) * speedK;
                if ((target > 0.0f && wn.z < target) || (target < 0.0f && wn.z > target)) {
                    wn.z += (target - wn.z) * std::min(1.0f, (3.0f + 3.0f * s.metaVehSteerBoost) * dt);
                    rotDirty = true;
                }
            }
            if (s.metaVehDriftSlip > 0.05f && steerAbs > 0.3f && spd > 8.0f) {
                // Drift: the tail is kicked further out the harder you steer (the grip cut above lets it slide).
                wn.z += want * s.metaVehDriftSlip * 1.6f * speedK * dt;
                rotDirty = true;
            }
            if (s.metaVehStability > 0.02f) {
                float kr = 1.0f - std::clamp(s.metaVehStability * 8.0f * dt, 0.0f, 0.5f);
                if (up.z < 0.6f) kr *= 0.85f;                              // tipping past ~50 degrees: fight the roll harder
                wn.x *= kr; wn.y *= kr;                                     // body roll and pitch settle
                if (steerAbs < 0.1f) wn.z *= 1.0f - std::clamp(s.metaVehStability * 4.0f * dt, 0.0f, 0.4f);   // no unwanted spins
                rotDirty = true;
            }
        } else if (s.metaVehAirControl) {
            // In the air: steer spins you, forward/back on the stick (or W/S) flips you about the car's own side axis.
            const float flip = pitch * 4.0f * dt;
            wn.z += -steer * 4.0f * dt;
            wn.x += rgt.x * flip; wn.y += rgt.y * flip; wn.z += rgt.z * flip;
            rotDirty = true;
        }
    }
    if (rotDirty) N::ENTITY::SET_ENTITY_ANGULAR_VELOCITY(veh, Vec3{ wn.x, wn.y, wn.z, 0.0f });

    // One line every 3 s while driving (20 per car): what each assist actually did this frame.
    const bool anyAssist = std::fabs(grip - 1.0f) > 0.01f || s.metaVehDriftTyres || s.metaVehSteerBoost > 0.05f ||
                           s.metaVehDriftSlip > 0.05f || s.metaVehStability > 0.02f || s.metaVehBrakeBoost > 1.05f ||
                           aero > 0.05f || std::fabs(grav - 9.8f) > 0.05f || s.metaVehAirControl;
    if (anyAssist && spd > 3.0f && g_assistLogs < 20 && (int)(now - g_nextAssistLog) >= 0) {
        ++g_assistLogs;
        g_nextAssistLog = now + 3000;
        SL::event("HANDLING", "assists: %.0f km/h %s | grip %.2f slide %.2f->%.2f m/s | steer %+.2f turn %+.2f->%+.2f rad/s | roll/pitch %.2f->%.2f | brake -%.1f m/s2 | aero %.1f | gravity %.1f",
                  spd * 3.6f, inAir ? "air" : "ground", g, lat0, lat, steer, w.z, wn.z,
                  std::sqrt(w.x * w.x + w.y * w.y), std::sqrt(wn.x * wn.x + wn.y * wn.y),
                  dt > 0.0f ? brakeCut / dt : 0.0f, aero, grav);
    }
}
} // namespace

static bool saveHandlingPresetJson(const ShadesState& s) {
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\handling_%d.json", getPresetsDir().c_str(), std::clamp(s.metaVehPresetSlot, 1, 10));
    std::ofstream f(path);
    if (!f) return false;
    f << "{\n"
      << "  \"type\": \"shades_handling_v2\",\n"
      << "  \"gripMult\": " << s.metaVehGripMult << ",\n"
      << "  \"topSpeedMod\": " << s.metaVehTopSpeedMod << ",\n"
      << "  \"transSpeed\": " << s.metaVehTransSpeed << ",\n"
      << "  \"flatMaxVel\": " << s.metaVehFlatMaxVel << ",\n"
      << "  \"gravity\": " << s.metaVehGravity << ",\n"
      << "  \"accelBoost\": " << s.metaVehAccelBoost << ",\n"
      << "  \"brakeBoost\": " << s.metaVehBrakeBoost << ",\n"
      << "  \"downforce\": " << s.metaVehDownforce << ",\n"
      << "  \"driftSlip\": " << s.metaVehDriftSlip << ",\n"
      << "  \"topSpeedPct\": " << s.metaVehTopSpeedPct << ",\n"
      << "  \"power\": " << s.vehPowerMult << ",\n"
      << "  \"steerBoost\": " << s.metaVehSteerBoost << ",\n"
      << "  \"stability\": " << s.metaVehStability << ",\n"
      << "  \"airControl\": " << (s.metaVehAirControl ? 1 : 0) << ",\n"
      << "  \"launchControl\": " << (s.metaVehLaunchControl ? 1 : 0) << ",\n"
      << "  \"driftTyres\": " << (s.metaVehDriftTyres ? 1 : 0) << ",\n"
      << "  \"noSpeedCap\": " << (s.metaVehNoSpeedCap ? 1 : 0) << "\n"
      << "}\n";
    return true;
}

static bool loadHandlingPresetJson(ShadesState& s) {
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\handling_%d.json", getPresetsDir().c_str(), std::clamp(s.metaVehPresetSlot, 1, 10));
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    std::string body = ss.str();
    parseSimpleJsonFloat(body, "gripMult", s.metaVehGripMult);
    parseSimpleJsonFloat(body, "topSpeedMod", s.metaVehTopSpeedMod);
    parseSimpleJsonFloat(body, "transSpeed", s.metaVehTransSpeed);
    parseSimpleJsonFloat(body, "flatMaxVel", s.metaVehFlatMaxVel);
    parseSimpleJsonFloat(body, "gravity", s.metaVehGravity);
    parseSimpleJsonFloat(body, "accelBoost", s.metaVehAccelBoost);
    parseSimpleJsonFloat(body, "brakeBoost", s.metaVehBrakeBoost);
    parseSimpleJsonFloat(body, "downforce", s.metaVehDownforce);
    parseSimpleJsonFloat(body, "driftSlip", s.metaVehDriftSlip);
    {
        float f = 0.0f;
        if (parseSimpleJsonFloat(body, "topSpeedPct", f)) s.metaVehTopSpeedPct = std::clamp(f, -90.0f, 100.0f);
        else s.metaVehTopSpeedPct = std::clamp((s.metaVehTopSpeedMod - 1.0f) * 40.0f, -90.0f, 100.0f);   // old v1 files
        if (parseSimpleJsonFloat(body, "power", f)) s.vehPowerMult = std::clamp(f, 0.5f, 10.0f);
        if (parseSimpleJsonFloat(body, "steerBoost", f)) s.metaVehSteerBoost = std::clamp(f, 0.0f, 3.0f);
        if (parseSimpleJsonFloat(body, "stability", f)) s.metaVehStability = std::clamp(f, 0.0f, 1.0f);
        if (parseSimpleJsonFloat(body, "airControl", f)) s.metaVehAirControl = f > 0.5f;
        if (parseSimpleJsonFloat(body, "launchControl", f)) s.metaVehLaunchControl = f > 0.5f;
        if (parseSimpleJsonFloat(body, "driftTyres", f)) s.metaVehDriftTyres = f > 0.5f;
        if (parseSimpleJsonFloat(body, "noSpeedCap", f)) s.metaVehNoSpeedCap = f > 0.5f;
    }
    s.metaVehGripMult    = std::clamp(s.metaVehGripMult, 0.1f, 8.0f);
    s.metaVehTopSpeedMod = std::clamp(s.metaVehTopSpeedMod, 0.2f, 8.0f);
    s.metaVehTransSpeed  = std::clamp(s.metaVehTransSpeed, 0.2f, 8.0f);
    s.metaVehFlatMaxVel  = std::clamp(s.metaVehFlatMaxVel, 0.0f, 300.0f);
    s.metaVehGravity     = std::clamp(s.metaVehGravity, -30.0f, 50.0f);
    s.metaVehAccelBoost  = std::clamp(s.metaVehAccelBoost, 0.0f, 60.0f);
    s.metaVehBrakeBoost  = std::clamp(s.metaVehBrakeBoost, 0.5f, 10.0f);
    s.metaVehDownforce   = std::clamp(s.metaVehDownforce, 0.0f, 60.0f);
    s.metaVehDriftSlip   = std::clamp(s.metaVehDriftSlip, 0.0f, 5.0f);
    s.metaVehLiveEnabled = true;
    syncMetaHandlingToGlobal(s);
    return true;
}

static bool saveWeaponPresetJson(const ShadesState& s) {
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\weapon_%d.json", getPresetsDir().c_str(), std::clamp(s.metaWepPresetSlot, 1, 10));
    std::ofstream f(path);
    if (!f) return false;
    f << "{\n"
      << "  \"type\": \"shades_weapon_v1\",\n"
      << "  \"damageMult\": " << s.metaWepDamageMult << ",\n"
      << "  \"fireRateMult\": " << s.metaWepFireRateMult << ",\n"
      << "  \"knockback\": " << s.metaWepKnockback << ",\n"
      << "  \"spreadFloor\": " << s.metaWepSpreadFloor << ",\n"
      << "  \"noRecoil\": " << (s.metaWepNoRecoil ? 1 : 0) << ",\n"
      << "  \"projModeIdx\": " << s.metaWepProjModeIdx << "\n"
      << "}\n";
    return true;
}

static bool loadWeaponPresetJson(ShadesState& s) {
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\weapon_%d.json", getPresetsDir().c_str(), std::clamp(s.metaWepPresetSlot, 1, 10));
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    std::string body = ss.str();
    parseSimpleJsonFloat(body, "damageMult", s.metaWepDamageMult);
    parseSimpleJsonFloat(body, "fireRateMult", s.metaWepFireRateMult);
    parseSimpleJsonFloat(body, "knockback", s.metaWepKnockback);
    parseSimpleJsonFloat(body, "spreadFloor", s.metaWepSpreadFloor);
    int nr = 0;
    if (parseSimpleJsonInt(body, "noRecoil", nr)) s.metaWepNoRecoil = (nr != 0);
    parseSimpleJsonInt(body, "projModeIdx", s.metaWepProjModeIdx);
    s.metaWepDamageMult   = std::clamp(s.metaWepDamageMult, 0.05f, 50.0f);
    s.metaWepFireRateMult = std::clamp(s.metaWepFireRateMult, 0.2f, 20.0f);
    s.metaWepKnockback    = std::clamp(s.metaWepKnockback, 0.0f, 120.0f);
    s.metaWepSpreadFloor  = std::clamp(s.metaWepSpreadFloor, 0.0f, 2.0f);
    s.metaWepProjModeIdx  = std::clamp(s.metaWepProjModeIdx, 0, 6);
    s.metaWepLiveEnabled = true;
    syncMetaWeaponToGlobal(s);
    return true;
}

static bool saveAtmoPresetJson(const ShadesState& s) {
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\atmo_%d.json", getPresetsDir().c_str(), std::clamp(s.metaAtmoPresetSlot, 1, 10));
    std::ofstream f(path);
    if (!f) return false;
    char wh[16], th[16];
    std::snprintf(wh, sizeof(wh), "%08X", g_activeWeatherHash);
    std::snprintf(th, sizeof(th), "%08X", g_activeTcHash);
    f << "{\n"
      << "  \"type\": \"shades_atmo_v1\",\n"
      << "  \"weatherHash\": \"" << wh << "\",\n"
      << "  \"timecycleHash\": \"" << th << "\",\n"
      << "  \"timecycleStrength\": " << s.metaTimecycleStrength << ",\n"
      << "  \"waterOffset\": " << s.v2WaterOffset << ",\n"
      << "  \"seaState\": " << s.v2SeaState << "\n"
      << "}\n";
    return true;
}

static bool loadAtmoPresetJson(ShadesState& s) {
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\atmo_%d.json", getPresetsDir().c_str(), std::clamp(s.metaAtmoPresetSlot, 1, 10));
    std::ifstream f(path);
    if (!f) return false;
    std::stringstream ss; ss << f.rdbuf();
    std::string body = ss.str();
    uint32_t wh = 0, th = 0;
    parseSimpleJsonHex(body, "weatherHash", wh);
    parseSimpleJsonHex(body, "timecycleHash", th);
    parseSimpleJsonFloat(body, "timecycleStrength", s.metaTimecycleStrength);
    parseSimpleJsonFloat(body, "waterOffset", s.v2WaterOffset);
    parseSimpleJsonInt(body, "seaState", s.v2SeaState);
    s.metaTimecycleStrength = std::clamp(s.metaTimecycleStrength, 0.0f, 5.0f);
    s.v2WaterOffset = std::clamp(s.v2WaterOffset, -50.0f, 100.0f);
    s.v2SeaState = std::clamp(s.v2SeaState, -1, 58);
    syncMetaAtmoToGlobal(s);
    applyAtmosphereHashes(wh, th, s.metaTimecycleStrength);
    return true;
}

using shades::math::camForwardVec;

} // namespace

void applyAtmosphereHashes(uint32_t weatherHash, uint32_t tcHash, float tcStrength) {
    if (weatherHash != 0u) {
        N::WEATHER::SET_WEATHER_TYPE(weatherHash, true, true, 0.0f);
        g_activeWeatherHash = weatherHash;
        g_activeWeatherName = "Custom";
        if (SD::isWorldReady()) {
            for (const auto& w : SD::weathers()) {
                if (w.hash == weatherHash) { g_activeWeatherName = w.name; break; }
            }
        }
    }
    if (tcHash != 0u) {
        N::GRAPHICS::SET_TIMECYCLE_MODIFIER(tcHash);
        N::GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH(tcStrength);
        g_activeTcHash = tcHash;
        g_activeTcStrength = tcStrength;
        g_activeTcName = "Custom";
        if (SD::isWorldReady()) {
            for (const auto& t : SD::timecycles()) {
                if (t.hash == tcHash) { g_activeTcName = t.name; break; }
            }
        }
    }
}

uint32_t currentWeatherHash()      { return g_activeWeatherHash; }
uint32_t currentTimecycleHash()    { return g_activeTcHash; }
float    currentTimecycleStrength(){ return g_activeTcStrength; }
void clearAtmosphereTimecycle() {
    N::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
    g_activeTcHash = 0u;
    g_activeTcStrength = 1.0f;
    g_activeTcName = "None";
}

bool getSelectedInterior(int idx, std::string& outName, Vec3& outPos) {
    if (!SD::isWorldReady() || SD::interiors().empty()) return false;
    int i = std::clamp(idx, 0, static_cast<int>(SD::interiors().size()) - 1);
    const auto& e = SD::interiors()[i];
    outName = e.displayName;
    outPos = Vec3{ e.x, e.y, e.z, 0.0f };
    return true;
}

bool getSelectedObject(int groupIdx, int objIdx, uint32_t& outHash, std::string& outName) {
    if (!SD::isObjectsReady() || g_filtObjects.empty()) return false;
    (void)groupIdx;
    int i = std::clamp(objIdx, 0, static_cast<int>(g_filtObjects.size()) - 1);
    const auto& o = SD::objects()[g_filtObjects[i]];
    outHash = o.hash;
    outName = o.name;
    return true;
}

bool getSelectedScenario(int idx, uint32_t& outHash, std::string& outName) {
    if (!SD::isWorldReady() || SD::scenarios().empty()) return false;
    int i = std::clamp(idx, 0, static_cast<int>(SD::scenarios().size()) - 1);
    const auto& sc = SD::scenarios()[i];
    outHash = sc.hash;
    outName = sc.name;
    return true;
}

void tick(ShadesState& s, HudSnapshot& snap, Ped player, Vehicle veh, bool inVeh, Vec3 pPos, float ft) {
    (void)pPos;
    syncPacksOnce(s);

    if (g_worldSynced && s.metaWeatherCatIdx != g_curWeatherCat) {
        rebuildWeatherFilter(s.metaWeatherCatIdx, s.metaWeatherIdx);
    }
    if (g_objectsSynced && s.metaObjGroupIdx != g_curObjGroup) {
        rebuildObjectFilter(s.metaObjGroupIdx, s.metaObjIdx);
    }

    // 1. Handling Studio v2 (rebuilt 2026-12-11) - see tickHandlingStudio
    void* curVehPtr = inVeh ? R::getCurrentVehicle() : nullptr;
    tickHandlingStudio(s, veh, inVeh, curVehPtr, ft);

    // 2. Live Weapon Ballistics Studio tick (rebuilt 2026-12-11)
    // Playtest: "fire rate, live damage and knockback impulse don't work as intended". Causes:
    //  * damage used _SET_DAMAGE_MODIFIER_FOR_WEAPON with the held ITEM hash, which the game keys differently;
    //  * fire rate only shortened the explosion cooldown, the gun itself never fired faster;
    //  * knockback pushed whatever you were AIMING at, every frame you held the trigger, hit or miss.
    // Now everything reacts to real hits: each nearby ped's health is sampled every tick, and when it drops because
    // of YOU the loss is scaled (Damage Scale), the ped is ragdolled and thrown along your shot (Knockback), and the
    // impact effect goes off where your shot actually lands (camera ray). Fire Rate adds extra real bullets between
    // your own shots, paced from the gun's measured shot interval.
    Hash curWepHash = 0u;
    N::WEAPON::GET_CURRENT_PED_WEAPON(player, &curWepHash);
    if (FG_SCOPE(s.metaWepLiveEnabled); s.metaWepLiveEnabled) {
        if (std::fabs(s.metaWepSpreadFloor - 1.0f) > 0.02f) {
            N::PLAYER::_SET_PLAYER_LOCAL_ACCURACY_FLOOR_MODIFIER(0, s.metaWepSpreadFloor);
        }
        if (FG_SCOPE(s.metaWepNoRecoil); s.metaWepNoRecoil) {
            N::CAMERA::STOP_GAMEPLAY_CAM_SHAKING(true);
        }
        const bool armedGun = curWepHash != 0u && curWepHash != 0x5595784Fu && !N::WEAPON::IS_WEAPON_MELEE_WEAPON(curWepHash);
        const Vec3 camP = N::CAMERA::GET_GAMEPLAY_CAM_COORD();
        const Vec3 camF = camForwardVec();

        // -- where the shot lands (camera ray, ignores you) --
        auto shotHit = [&](Vec3& out, Entity& hitEnt) {
            Vec3 to{ camP.x + camF.x * 400.0f, camP.y + camF.y * 400.0f, camP.z + camF.z * 400.0f, 0.0f };
            int h = N::SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(camP, to, -1, player, 7);
            int hit = 0; float e4[4]{}; float n4[4]{}; Entity he{};
            N::SHAPETEST::GET_SHAPE_TEST_RESULT(h, &hit, e4, n4, &he, true);
            if (hit) { out = Vec3{ e4[0], e4[1], e4[2], 0.0f }; hitEnt = he; return true; }
            out = to; hitEnt = Entity{}; return false;
        };

        static DWORD s_lastShotMs = 0;
        static float s_shotInterval = 0.12f;   // measured time between your real shots (EMA)
        static float s_extraAcc = 0.0f;
        const DWORD nowMs = GetTickCount();
        const bool shooting = armedGun && N::PED::IS_PED_SHOOTING(player);
        if (shooting) {
            if (s_lastShotMs) {
                const float dt = (nowMs - s_lastShotMs) / 1000.0f;
                if (dt > 0.02f && dt < 1.5f) s_shotInterval = s_shotInterval * 0.7f + dt * 0.3f;
            }
            s_lastShotMs = nowMs;
            if (s.metaWepProjModeIdx > 0) {
                Vec3 hp{}; Entity he{};
                shotHit(hp, he);
                int expTag = 0; float scale = 1.0f;
                switch (s.metaWepProjModeIdx) {
                    case 1: expTag = 0;  scale = 1.0f; break; // Grenade
                    case 2: expTag = 3;  scale = 1.0f; break; // Molotov/Fire
                    case 3: expTag = 36; scale = 1.6f; break; // Railgun/Heavy
                    case 4: expTag = 13; scale = 1.2f; break; // Water jet
                    case 5: expTag = 22; scale = 0.8f; break; // Flare
                    case 6: expTag = 12; scale = 0.6f; break; // Air/Shockwave
                    default: break;
                }
                N::WORLD::ADD_EXPLOSION(hp, expTag, scale, true, false, 0.25f);
            }
        }
        // -- Fire Rate: extra real bullets while you keep firing --
        const bool firingWindow = armedGun && s_lastShotMs && (nowMs - s_lastShotMs) < (DWORD)(s_shotInterval * 1000.0f * 1.6f + 60.0f);
        if (s.metaWepFireRateMult > 1.05f && firingWindow) {
            s_extraAcc += ft * (s.metaWepFireRateMult - 1.0f) / std::max(0.03f, s_shotInterval);
            int n = 0;
            while (s_extraAcc >= 1.0f && n < 4) {
                s_extraAcc -= 1.0f; ++n;
                Vec3 hp{}; Entity he{};
                shotHit(hp, he);
                const float spr = 0.6f;
                Vec3 to{ hp.x + ((std::rand() % 200) - 100) / 100.0f * spr, hp.y + ((std::rand() % 200) - 100) / 100.0f * spr,
                         hp.z + ((std::rand() % 200) - 100) / 100.0f * spr * 0.5f, 0.0f };
                Vec3 from{ camP.x + camF.x * 1.6f, camP.y + camF.y * 1.6f, camP.z + camF.z * 1.6f, 0.0f };
                N::WEAPON::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(from, to, 30, true, curWepHash, player, true, -1.0f, false, player);
            }
            if (s_extraAcc > 4.0f) s_extraAcc = 0.0f;
        } else {
            s_extraAcc = 0.0f;
        }

    }

    // -- Hits you land: Damage Scale + Knockback (Ballistics) and the Combat Modes --
    {
        const Vec3 camP = N::CAMERA::GET_GAMEPLAY_CAM_COORD();
        static std::unordered_map<uint64_t, int> s_lastHp;
        static int s_prune = 0;
        const bool live = s.metaWepLiveEnabled;
        const bool scaleDmg = live && std::fabs(s.metaWepDamageMult - 1.0f) > 0.02f;
        const bool kb = live && s.metaWepKnockback > 0.5f;
        const bool combat = s.cbFireRounds || s.cbStunRounds || s.cbVampireRounds || s.cbDisintegrateKill || s.cbCashPerKill;
        if ((scaleDmg || kb || combat) && shades::engine::pools::isReady()) {
            ShviGuid peds[160];
            const int np = shades::engine::pools::getAllPeds(peds, 160);
            std::unordered_map<uint64_t, int> seen;
            for (int i = 0; i < np; ++i) {
                Ped p{}; p.lo = peds[i].lo; p.hi = peds[i].hi;
                if (!p.valid() || p == player || !N::ENTITY::DOES_ENTITY_EXIST(p)) continue;
                const Vec3 ep = N::ENTITY::GET_ENTITY_COORDS(p, true);
                const float dx = ep.x - pPos.x, dy = ep.y - pPos.y;
                if (dx * dx + dy * dy > 160.0f * 160.0f) continue;
                const uint64_t key = p.lo ^ (p.hi * 0x9E3779B97F4A7C15ull);
                int hp = N::ENTITY::GET_ENTITY_HEALTH(p);
                auto it = s_lastHp.find(key);
                if (it != s_lastHp.end() && hp < it->second && N::ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(p, player, true, true)) {
                    const int lost = it->second - hp;
                    if (scaleDmg) {
                        const int mx = std::max(1, N::ENTITY::GET_ENTITY_MAX_HEALTH(p));
                        int nh = (s.metaWepDamageMult > 1.0f)
                            ? hp - static_cast<int>(lost * (s.metaWepDamageMult - 1.0f))
                            : hp + static_cast<int>(lost * (1.0f - s.metaWepDamageMult));
                        nh = std::clamp(nh, 0, mx);
                        if (nh != hp) { N::ENTITY::SET_ENTITY_HEALTH(p, nh); hp = nh; }
                    }
                    if (kb && hp > 0) {
                        N::PED::SET_PED_TO_RAGDOLL(p, 1800, 3000);
                        Vec3 dir = shades::math::vNorm(Vec3{ ep.x - camP.x, ep.y - camP.y, ep.z - camP.z, 0.0f });
                        const float imp = s.metaWepKnockback;
                        N::ENTITY::SET_ENTITY_VELOCITY(p, Vec3{ dir.x * imp, dir.y * imp, dir.z * imp + imp * 0.3f, 0.0f });
                    } else if (kb) {
                        Vec3 dir = shades::math::vNorm(Vec3{ ep.x - camP.x, ep.y - camP.y, ep.z - camP.z, 0.0f });
                        const float imp = s.metaWepKnockback;
                        N::ENTITY::SET_ENTITY_VELOCITY(p, Vec3{ dir.x * imp, dir.y * imp, dir.z * imp + imp * 0.3f, 0.0f });
                    }
                    // Combat Modes (Weapons > Combat Modes)
                    if (FG_SCOPE(s.cbFireRounds); s.cbFireRounds && hp > 0) N::ENTITY::START_ENTITY_FIRE(p);
                    if (FG_SCOPE(s.cbStunRounds); s.cbStunRounds && hp > 0) N::PED::SET_PED_TO_RAGDOLL(p, 3500, 5000);
                    if (FG_SCOPE(s.cbVampireRounds); s.cbVampireRounds) {
                        const int me = N::ENTITY::GET_ENTITY_HEALTH(player), meMax = N::ENTITY::GET_ENTITY_MAX_HEALTH(player);
                        if (me > 0 && me < meMax) N::ENTITY::SET_ENTITY_HEALTH(player, std::min(meMax, me + std::max(2, lost / 2)));
                    }
                    if (hp <= 0 || N::ENTITY::IS_ENTITY_DEAD(p)) {
                        if (FG_SCOPE(s.cbCashPerKill); s.cbCashPerKill) {
                            if (void* lp = R::getLocalPlayerPed()) R::invAddCash(lp, static_cast<uint32_t>(std::clamp(s.cbCashPerKillAmount, 1, 100000)), R::hashes::kSlotCashWallet);
                        }
                        if (FG_SCOPE(s.cbDisintegrateKill); s.cbDisintegrateKill) {
                            N::WORLD::ADD_EXPLOSION(ep, 12 /*air shockwave*/, 0.4f, false, true, 0.0f);
                            N::ENTITY::SET_ENTITY_VISIBLE(p, false);
                        }
                    }
                    N::ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(p);
                }
                seen[key] = hp;
            }
            if (++s_prune >= 120) { s_prune = 0; s_lastHp.swap(seen); }
            else for (auto& kv : seen) s_lastHp[kv.first] = kv.second;
            // Vehicles you hit get the knockback too.
            if (kb) {
                ShviGuid vehs[96];
                const int nv = shades::engine::pools::getAllVehicles(vehs, 96);
                for (int i = 0; i < nv; ++i) {
                    Vehicle v{}; v.lo = vehs[i].lo; v.hi = vehs[i].hi;
                    if (!v.valid() || (inVeh && v == veh) || !N::ENTITY::DOES_ENTITY_EXIST(v)) continue;
                    if (!N::ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(v, player, true, true)) continue;
                    const Vec3 ep = N::ENTITY::GET_ENTITY_COORDS(v, true);
                    Vec3 dir = shades::math::vNorm(Vec3{ ep.x - camP.x, ep.y - camP.y, ep.z - camP.z, 0.0f });
                    const float imp = s.metaWepKnockback * 0.6f;
                    Vec3 cur = N::ENTITY::GET_ENTITY_VELOCITY(v);
                    N::ENTITY::SET_ENTITY_VELOCITY(v, Vec3{ cur.x + dir.x * imp, cur.y + dir.y * imp, cur.z + imp * 0.25f, 0.0f });
                    N::ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(v);
                }
            }
        } else if (!s_lastHp.empty()) {
            s_lastHp.clear();
        }
    }

    // 3. Periodic live telemetry update (every 20 ticks -> ~0.3s)
    if (++g_pollTick >= 20) {
        g_pollTick = 0;
        std::snprintf(snap.sdataStatus, sizeof(snap.sdataStatus), "%s", SD::statusText());

        if (curVehPtr) {
            M::VehLiveHandling h{};
            if (M::readVehLiveHandling(curVehPtr, h)) {
                const float kmh = N::ENTITY::GET_ENTITY_SPEED(veh) * 3.6f;
                // With the studio on, "max" is the studio's target (stock top speed + Top Speed Boost %).
                const bool studioCar = s.metaVehLiveEnabled && g_studio.snapped && g_studio.v == veh;
                const float maxKmh = studioCar
                    ? (g_studio.learnedTop > 0.0f ? g_studio.learnedTop : g_studio.stockMaxSpd) *
                      (1.0f + std::clamp(s.metaVehTopSpeedPct, -90.0f, 100.0f) / 100.0f) * 3.6f
                    : invoke<float>(0x6EAD60F401AD0CBBull, veh) * 3.6f;
                std::snprintf(snap.metaVehReadout, sizeof(snap.metaVehReadout),
                    "%.0f km/h (max ~%.0f) | Grip %.2f | Top %+.0f%% | Grav %.1f | Gas %.0f%% Brake %.0f%% | %s",
                    kmh, maxKmh,
                    studioCar ? s.metaVehGripMult * (s.metaVehDriftTyres ? 0.6f : 1.0f) : h.gripMult,   // studio grip / gravity act
                    h.topSpeedMod, studioCar ? s.metaVehGravity : h.gravity,                          // on velocity now
                    g_lastIn.gas * 100.0f, g_lastIn.brake * 100.0f,
                    s.metaVehLiveEnabled ? "ON" : "off");
            } else {
                std::snprintf(snap.metaVehReadout, sizeof(snap.metaVehReadout), "Vehicle detected (direct probe unavailable)");
            }
        } else {
            std::snprintf(snap.metaVehReadout, sizeof(snap.metaVehReadout), "Enter a vehicle to inspect live handling");
        }

        void* pedPtr = R::getLocalPlayerPed();
        Hash heldWep = curWepHash;
        M::WepLiveInfo wi{};
        if (pedPtr && M::readActiveWeaponInfo(pedPtr, wi)) {
            std::snprintf(snap.metaWepReadout, sizeof(snap.metaWepReadout),
                "Held: 0x%08X | CWeapon: OK | Dmg:%.1fx | Rate:%.1fx",
                heldWep, s.metaWepDamageMult, s.metaWepFireRateMult);
        } else {
            std::snprintf(snap.metaWepReadout, sizeof(snap.metaWepReadout),
                "Held: 0x%08X | Dmg:%.1fx | Rate:%.1fx",
                heldWep, s.metaWepDamageMult, s.metaWepFireRateMult);
        }

        std::snprintf(snap.metaAtmoReadout, sizeof(snap.metaAtmoReadout),
            "W: %s | TC: %s (%.2f)",
            g_activeWeatherName.c_str(), g_activeTcName.c_str(), g_activeTcStrength);
    }
}

bool handleAction(ActionId act, ShadesState& s, Ped player, Vehicle veh, bool inVeh, Vec3 pPos) {
    switch (act) {
        case ActionId::MetaHandlingApply: {
            if (!inVeh || !veh.valid()) { pushToast("Get in a vehicle first"); return true; }
            s.metaVehLiveEnabled = true;
            g_studio.nextRefresh = 0;                // write everything on the next tick
            syncMetaHandlingToGlobal(s);
            pushToast("Handling Studio on: your settings follow you into every car you drive");
            return true;
        }
        case ActionId::MetaHandlingResetStock: {
            studioRestore();                         // put the car's own values back first
            s.metaVehLiveEnabled = false;
            s.metaVehGripMult = 1.0f; s.metaVehTopSpeedPct = 0.0f; s.metaVehGravity = 9.8f; s.vehPowerMult = 1.0f;
            s.metaVehAccelBoost = 0.0f; s.metaVehBrakeBoost = 1.0f; s.metaVehDownforce = 0.0f; s.metaVehDriftSlip = 0.0f;
            s.metaVehSteerBoost = 0.0f; s.metaVehStability = 0.0f; s.metaVehAirControl = false; s.metaVehLaunchControl = false;
            s.metaVehDriftTyres = false; s.metaVehNoSpeedCap = false;
            s.metaVehTopSpeedMod = 1.0f; s.metaVehTransSpeed = 1.0f; s.metaVehFlatMaxVel = 0.0f;
            if (inVeh && veh.valid()) N::VEHICLE::SET_VEHICLE_CHEAT_POWER_INCREASE(veh, 1.0f);
            syncMetaHandlingToGlobal(s);
            pushToast("Handling back to this car's stock values");
            return true;
        }
        case ActionId::MetaHandlingPresetDrift:
        case ActionId::MetaHandlingPresetF1:
        case ActionId::MetaHandlingPresetHyper:
        case ActionId::MetaHandlingPresetMoon:
        case ActionId::MetaHandlingPresetZeroG:
        case ActionId::MetaHandlingPresetTank: {
            struct P { float grip, top, grav, power, accel, brake, down, drift, steer, stab; bool air, launch, tyres, cap; const char* name; };
            static const P kDrift { 0.55f,  15.0f,  9.8f, 1.5f,  6.0f, 1.3f,  0.0f, 1.6f, 0.8f, 0.2f, false, true,  true,  false, "Street Drift" };
            static const P kF1    { 3.0f,   60.0f, 14.0f, 3.0f, 14.0f, 3.0f, 20.0f, 0.0f, 1.2f, 0.9f, false, true,  false, true,  "F1 Downforce" };
            static const P kHyper { 1.8f,  100.0f, 11.0f, 6.0f, 22.0f, 3.5f, 12.0f, 0.0f, 0.6f, 0.7f, false, true,  false, true,  "Hypercar" };
            static const P kMoon  { 0.9f,   20.0f, 1.62f, 1.5f,  4.0f, 1.0f,  0.0f, 0.0f, 0.0f, 0.0f, true,  false, false, false, "Moon Buggy" };
            static const P kZeroG { 1.0f,   30.0f,  0.0f, 2.0f,  8.0f, 1.5f,  0.0f, 0.0f, 0.0f, 0.0f, true,  false, false, false, "Zero-G Hover" };
            static const P kTank  { 3.5f,  -20.0f, 22.0f, 4.0f, 10.0f, 3.0f, 25.0f, 0.0f, 0.0f, 1.0f, false, false, false, false, "Heavy Tank" };
            const P& p = act == ActionId::MetaHandlingPresetDrift ? kDrift
                       : act == ActionId::MetaHandlingPresetF1    ? kF1
                       : act == ActionId::MetaHandlingPresetHyper ? kHyper
                       : act == ActionId::MetaHandlingPresetMoon  ? kMoon
                       : act == ActionId::MetaHandlingPresetZeroG ? kZeroG : kTank;
            s.metaVehLiveEnabled = true;
            s.metaVehGripMult = p.grip; s.metaVehTopSpeedPct = p.top; s.metaVehGravity = p.grav; s.vehPowerMult = p.power;
            s.metaVehAccelBoost = p.accel; s.metaVehBrakeBoost = p.brake; s.metaVehDownforce = p.down; s.metaVehDriftSlip = p.drift;
            s.metaVehSteerBoost = p.steer; s.metaVehStability = p.stab; s.metaVehAirControl = p.air; s.metaVehLaunchControl = p.launch;
            s.metaVehDriftTyres = p.tyres; s.metaVehNoSpeedCap = p.cap;
            if (act == ActionId::MetaHandlingPresetTank) s.vehInvincible = true;
            g_studio.nextRefresh = 0;
            syncMetaHandlingToGlobal(s);
            pushToast(std::string("Handling preset: ") + p.name);
            return true;
        }
        case ActionId::MetaHandlingSaveJson: {
            bool ok = saveHandlingPresetJson(s);
            pushToast(ok ? ("Saved handling_" + std::to_string(s.metaVehPresetSlot) + ".json") : "Failed to save handling JSON");
            return true;
        }
        case ActionId::MetaHandlingLoadJson: {
            bool ok = loadHandlingPresetJson(s);
            pushToast(ok ? ("Loaded handling_" + std::to_string(s.metaVehPresetSlot) + ".json") : "Handling JSON slot not found");
            return true;
        }

        case ActionId::MetaWeaponApply: {
            s.metaWepLiveEnabled = true;
            syncMetaWeaponToGlobal(s);
            Hash hw = 0u;
            N::WEAPON::GET_CURRENT_PED_WEAPON(player, &hw);
            if (hw != 0u) N::WEAPON::SET_PED_WEAPON_DAMAGE_MODIFIER(player, hw, s.metaWepDamageMult);
            N::PLAYER::_SET_PLAYER_LOCAL_ACCURACY_FLOOR_MODIFIER(0, s.metaWepSpreadFloor);
            pushToast("Applied live Weapon Ballistics tuning");
            return true;
        }
        case ActionId::MetaWeaponResetStock: {
            s.metaWepLiveEnabled  = false;
            s.metaWepDamageMult   = 1.0f;
            s.metaWepFireRateMult = 1.0f;
            s.metaWepKnockback    = 0.0f;
            s.metaWepSpreadFloor  = 1.0f;
            s.metaWepNoRecoil     = false;
            s.metaWepProjModeIdx  = 0;
            syncMetaWeaponToGlobal(s);
            Hash hw = 0u;
            N::WEAPON::GET_CURRENT_PED_WEAPON(player, &hw);
            if (hw != 0u) N::WEAPON::SET_PED_WEAPON_DAMAGE_MODIFIER(player, hw, 1.0f);
            N::PLAYER::_SET_PLAYER_LOCAL_ACCURACY_FLOOR_MODIFIER(0, 1.0f);
            pushToast("Weapon ballistics restored to stock");
            return true;
        }
        case ActionId::MetaWeaponPresetLaser: {
            s.metaWepLiveEnabled = true; s.metaWepDamageMult = 2.5f; s.metaWepFireRateMult = 2.0f;
            s.metaWepSpreadFloor = 0.0f; s.metaWepNoRecoil = true; s.metaWepKnockback = 0.0f; s.metaWepProjModeIdx = 0;
            syncMetaWeaponToGlobal(s);
            pushToast("Weapon Preset: Laser Beam (Zero Spread/Recoil)");
            return true;
        }
        case ActionId::MetaWeaponPresetMinigun: {
            s.metaWepLiveEnabled = true; s.metaWepDamageMult = 1.5f; s.metaWepFireRateMult = 6.0f;
            s.metaWepSpreadFloor = 0.2f; s.metaWepNoRecoil = true; s.metaWepKnockback = 8.0f; s.metaWepProjModeIdx = 1;
            syncMetaWeaponToGlobal(s);
            pushToast("Weapon Preset: Explosive Minigun active");
            return true;
        }
        case ActionId::MetaWeaponPresetRailgun: {
            s.metaWepLiveEnabled = true; s.metaWepDamageMult = 15.0f; s.metaWepFireRateMult = 1.5f;
            s.metaWepSpreadFloor = 0.0f; s.metaWepNoRecoil = true; s.metaWepKnockback = 40.0f; s.metaWepProjModeIdx = 3;
            syncMetaWeaponToGlobal(s);
            pushToast("Weapon Preset: Railgun Sniper active");
            return true;
        }
        case ActionId::MetaWeaponPresetKnockback: {
            s.metaWepLiveEnabled = true; s.metaWepDamageMult = 0.2f; s.metaWepFireRateMult = 2.0f;
            s.metaWepSpreadFloor = 0.1f; s.metaWepNoRecoil = true; s.metaWepKnockback = 55.0f; s.metaWepProjModeIdx = 6;
            syncMetaWeaponToGlobal(s);
            pushToast("Weapon Preset: Kinetic Knockback Cannon active");
            return true;
        }
        case ActionId::MetaWeaponSaveJson: {
            bool ok = saveWeaponPresetJson(s);
            pushToast(ok ? ("Saved weapon_" + std::to_string(s.metaWepPresetSlot) + ".json") : "Failed to save weapon JSON");
            return true;
        }
        case ActionId::MetaWeaponLoadJson: {
            bool ok = loadWeaponPresetJson(s);
            pushToast(ok ? ("Loaded weapon_" + std::to_string(s.metaWepPresetSlot) + ".json") : "Weapon JSON slot not found");
            return true;
        }

        case ActionId::MetaAtmoApplyWeather: {
            if (!SD::isWorldReady() || g_filtWeathers.empty()) { pushToast("ShadesData weather pack loading..."); return true; }
            int idx = std::clamp(s.metaWeatherIdx, 0, static_cast<int>(g_filtWeathers.size()) - 1);
            const auto& w = SD::weathers()[g_filtWeathers[idx]];
            N::WEATHER::SET_WEATHER_TYPE(w.hash, s.metaTimecycleTransSec <= 0.1f, true, s.metaTimecycleTransSec);
            g_activeWeatherHash = w.hash;
            g_activeWeatherName = w.name;
            pushToast("Weather: " + w.name + " [" + w.category + "]");
            return true;
        }
        case ActionId::MetaAtmoApplyTimecycle: {
            if (!SD::isWorldReady() || SD::timecycles().empty()) { pushToast("ShadesData timecycles loading..."); return true; }
            int idx = std::clamp(s.metaTimecycleIdx, 0, static_cast<int>(SD::timecycles().size()) - 1);
            const auto& tc = SD::timecycles()[idx];
            N::GRAPHICS::SET_TIMECYCLE_MODIFIER(tc.hash);
            N::GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH(s.metaTimecycleStrength);
            g_activeTcHash = tc.hash;
            g_activeTcName = tc.name;
            g_activeTcStrength = s.metaTimecycleStrength;
            pushToast("Timecycle: " + tc.name);
            return true;
        }
        case ActionId::MetaAtmoClearTimecycle: {
            N::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
            g_activeTcHash = 0u;
            g_activeTcName = "None";
            pushToast("Cleared timecycle modifier");
            return true;
        }
        case ActionId::MetaAtmoSaveJson: {
            bool ok = saveAtmoPresetJson(s);
            pushToast(ok ? ("Saved atmo_" + std::to_string(s.metaAtmoPresetSlot) + ".json") : "Failed to save atmosphere JSON");
            return true;
        }
        case ActionId::MetaAtmoLoadJson: {
            bool ok = loadAtmoPresetJson(s);
            pushToast(ok ? ("Loaded atmo_" + std::to_string(s.metaAtmoPresetSlot) + ".json") : "Atmosphere JSON slot not found");
            return true;
        }

        case ActionId::MetaExplodeAheadTag: {
            if (!SD::isWorldReady() || SD::explosions().empty()) { pushToast("Explosions pack loading..."); return true; }
            int idx = std::clamp(s.metaExpTagIdx, 0, static_cast<int>(SD::explosions().size()) - 1);
            const auto& e = SD::explosions()[idx];
            Vec3 camP = N::CAMERA::GET_GAMEPLAY_CAM_COORD();
            Vec3 camF = camForwardVec();
            Vec3 pos{ camP.x + camF.x * 22.0f, camP.y + camF.y * 22.0f, camP.z + camF.z * 22.0f, 0.0f };
            N::WORLD::ADD_EXPLOSION(pos, e.index, s.metaExpRadiusScale, true, false, s.metaExpCamShake);
            pushToast("Triggered " + e.tag);
            return true;
        }
        case ActionId::MetaTuneRadioStation: {
            if (!SD::isWorldReady() || SD::radioStations().empty()) { pushToast("Radio pack loading..."); return true; }
            int idx = std::clamp(s.metaRadioIdx, 0, static_cast<int>(SD::radioStations().size()) - 1);
            const auto& r = SD::radioStations()[idx];
            N::AUDIO::UNLOCK_RADIO_STATION(r.hash);
            if (inVeh && N::ENTITY::DOES_ENTITY_EXIST(veh)) {
                N::VEHICLE::SET_VEH_HAS_NORMAL_RADIO(veh);
                N::AUDIO::TURN_ENTITY_RADIO_ON(veh, true);
                N::AUDIO::TUNE_ENTITY_RADIO(veh, r.hash, 1u);
                N::AUDIO::SET_ENTITY_RADIO_GAIN(veh, 1.0f, true);
            } else {
                N::AUDIO::TURN_ENTITY_RADIO_ON(player, true);
                N::AUDIO::TUNE_ENTITY_RADIO(player, r.hash, 1u);
            }
            pushToast("Tuned Radio: " + r.displayName + (r.hidden ? " [Hidden]" : ""));
            return true;
        }
        case ActionId::MetaTpInteriorMlo: {
            std::string name;
            Vec3 pos{};
            if (!getSelectedInterior(s.metaInteriorIdx, name, pos)) { pushToast("Interiors pack loading..."); return true; }
            Entity mover = inVeh ? Entity(veh) : Entity(player);
            N::WORLD::REQUEST_COLLISION_AT_COORD(pos);
            N::ENTITY::SET_ENTITY_COORDS(mover, Vec3{ pos.x, pos.y, pos.z + 1.0f, 0.0f }, false, false, false, false);
            pushToast("Warped to MLO: " + name);
            return true;
        }
        case ActionId::MetaTpWorldLocation: {
            if (!SD::isWorldReady() || SD::worldLocations().empty()) { pushToast("Locations pack loading..."); return true; }
            int idx = std::clamp(s.metaWorldLocIdx, 0, static_cast<int>(SD::worldLocations().size()) - 1);
            const auto& lc = SD::worldLocations()[idx];
            float tz = (lc.z > -500.0f) ? lc.z : 25.0f;
            Entity mover = inVeh ? Entity(veh) : Entity(player);
            N::WORLD::REQUEST_COLLISION_AT_COORD(Vec3{ lc.x, lc.y, tz, 0.0f });
            float gz = tz;
            if (N::WORLD::GET_GROUND_Z_FOR_3D_COORD(Vec3{ lc.x, lc.y, 400.0f, 0.0f }, 0, &gz) != 0) {
                tz = gz + 1.2f;
            }
            N::ENTITY::SET_ENTITY_COORDS(mover, Vec3{ lc.x, lc.y, tz, 0.0f }, false, false, false, false);
            pushToast("Warped to " + lc.displayName);
            return true;
        }
        case ActionId::MetaSpawnShadesObject: {
            uint32_t h = 0;
            std::string nm;
            if (!getSelectedObject(s.metaObjGroupIdx, s.metaObjIdx, h, nm)) { pushToast("Objects pack loading..."); return true; }
            Vec3 fwd = N::ENTITY::GET_ENTITY_FORWARD_VECTOR(player);
            Vec3 pos{ pPos.x + fwd.x * 4.5f, pPos.y + fwd.y * 4.5f, pPos.z, 0.0f };
            float gz = pos.z;
            if (N::WORLD::GET_GROUND_Z_FOR_3D_COORD(Vec3{ pos.x, pos.y, pos.z + 5.0f, 0.0f }, 0, &gz) != 0) {
                float zOff = 0.0f;
                if (const auto* info = SD::findObjectByHash(h)) zOff = -info->minZ;
                pos.z = gz + zOff;
            }
            float headingDeg = N::ENTITY::GET_ENTITY_HEADING(player) * 57.2957795f;
            bool queued = spawner::enqueueSceneSpawn(3, h, pos, headingDeg, 0, nullptr);
            pushToast(queued ? ("Spawning BBox Prop: " + nm) : ("Prop not in live pool: " + nm));
            return true;
        }
        case ActionId::MetaPlayWorldScenario: {
            uint32_t h = 0;
            std::string nm;
            if (!getSelectedScenario(s.metaScenarioIdx, h, nm)) { pushToast("Scenarios pack loading..."); return true; }
            FW::CLEAR_PED_TASKS_IMMEDIATELY(player);
            FW::TASK_START_SCENARIO_IN_PLACE(player, h, -1, true);
            pushToast("Scenario: " + nm);
            return true;
        }
        default:
            return false;
    }
}

void shutdown() {
    studioRestore();
    M::resetAllToStock();
    Ped p = N::PLAYER::PLAYER_PED_ID();
    if (p.valid()) {
        Hash hw = 0u;
        N::WEAPON::GET_CURRENT_PED_WEAPON(p, &hw);
        if (hw != 0u) N::WEAPON::SET_PED_WEAPON_DAMAGE_MODIFIER(p, hw, 1.0f);
    }
    N::PLAYER::_SET_PLAYER_LOCAL_ACCURACY_FLOOR_MODIFIER(0, 1.0f);
    if (g_activeTcHash != 0u) {
        N::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
        g_activeTcHash = 0u;
    }
}

} // namespace shades::features::meta_tuning
