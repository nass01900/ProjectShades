#include "features/world_ai_fx.h"
#include "features/charswap_economy_fx.h"
#include "features/spawner_fx.h"
#include "engine/feature_guard.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "engine/sig_scan.h"
#include "engine/world_pools.h"
#include "engine/math_utils.h"
#include "data/catalog_loader.h"
#include "data/gta6_tables.h"
#include "natives.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

using namespace shvi;
namespace N  = shvi::natives;
namespace E  = shades::engine;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;

namespace shades::features::world_ai {

namespace {

// ---- natives without SDK wrappers (all "corroborated" in the rage.tools database) ----------------------------
struct Native { uint64_t hash; int8_t state = -1; };
inline bool ready(Native& n) noexcept {
    if (n.state < 0) n.state = shviIsNativeAvailable(n.hash) ? 1 : 0;
    return n.state == 1;
}
template <typename... A>
inline void call(Native& n, A... args) noexcept { if (ready(n)) shvi::invoke<void>(n.hash, args...); }

Native kVehMissionPed  { 0x0EA29A856BABAD72ull };  // TASK_VEHICLE_MISSION_PED_TARGET(Ped, Veh, Ped target, int mission, float speed, int style, float minDist, float straightDist, BOOL)
Native kBoatMission    { 0xED8319C0EA379FECull };  // TASK_BOAT_MISSION(Ped, Veh, Veh target, Ped target, Vec3, int mission, float speed, int style, float reached, int flags)
Native kEveryoneLeave  { 0x4B46DD8D806C96E5ull };  // TASK_EVERYONE_LEAVE_VEHICLE(Veh, BOOL)
Native kBlockEvents    { 0x9268240B607556B2ull };  // SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(Ped, BOOL)
Native kCutscene       { 0x5729033625EDA6F2ull };  // _IS_CUTSCENE_PLAYING() iter1-medium

// _IS_CUTSCENE_PLAYING faults inside the game (null read at +0x248) while a load or a scene transition is still
// setting up its cutscene state: ShadesScene.log 2026-12-10 14:23:27 shows it 100+ times in 3 s right after a
// reload. So it is only asked when the game is settled, at most 4 times a second, and the last answer is reused.
bool cutscenePlaying() {
    static DWORD s_next = 0, s_settledSince = 0;
    static bool  s_last = false;
    const DWORD t = GetTickCount();
    if ((int)(t - s_next) < 0) return s_last;
    s_next = t + 250;
    if (!ready(kCutscene)) return s_last = false;
    if (N::WORLD::GET_IS_LOADING_SCREEN_ACTIVE() || N::STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()
        || N::CAMERA::IS_SCREEN_FADED_OUT()) {
        s_settledSince = 0;
        return s_last;                          // keep the last answer through fades (cutscenes often start faded)
    }
    if (s_settledSince == 0) { s_settledSince = t; return s_last; }
    if (t - s_settledSince < 2000) return s_last;   // give a fresh load / fade-in 2 s before asking
    return s_last = shvi::invoke<bool>(kCutscene.hash);
}

// Vehicle mission ids (same values the RAGE vehicle AI has used since GTA V)
constexpr int kMissionRam = 2, kMissionBlock = 3, kMissionFollow = 7, kMissionFlee = 8, kMissionCircle = 9;

// Driving styles offered in the menu (index 0 = leave the game's own style alone)
constexpr int kStyles[] = { 0, 786603, 786468, 6, 1074528293, 2883621, 5 };

constexpr int kSkinTagBase = 0x57A1000;   // spawn-queue tags owned by this module
constexpr int kMaxJobs     = 24;
constexpr float kPi        = 3.14159265f;

DWORD nowMs() { return GetTickCount(); }

uint32_t g_rng = 0x9E3779B9u;
uint32_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
float    rndF(float a, float b) { return a + (b - a) * (float)(rnd() & 0xFFFFFF) / (float)0xFFFFFF; }

float dist(Vec3 a, Vec3 b) { float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z; return std::sqrt(dx * dx + dy * dy + dz * dz); }

bool alive(Entity e) { return e.valid() && N::ENTITY::DOES_ENTITY_EXIST(e) && !N::ENTITY::IS_ENTITY_DEAD(e); }

// =============================================================================================================
// Vehicle AI & anchors
// =============================================================================================================
struct Anchored { Vehicle v; bool boat; };
std::vector<Anchored> g_anchored;
Vehicle g_myAnchoredVeh{};
bool    g_myAnchoredBoat = false;
DWORD   g_nextDriverPass = 0;

bool isBoat(Vehicle v) { return N::VEHICLE::IS_THIS_MODEL_A_BOAT(N::ENTITY::GET_ENTITY_MODEL(v)); }

void anchorVehicle(Vehicle v, bool on) {
    if (!v.valid() || !N::ENTITY::DOES_ENTITY_EXIST(v)) return;
    if (isBoat(v)) {
        N::VEHICLE::SET_BOAT_ANCHOR(v, on);
        N::VEHICLE::SET_BOAT_REMAINS_ANCHORED_WHILE_PLAYER_IS_DRIVER(v, on);
    } else {
        if (on) N::ENTITY::SET_ENTITY_VELOCITY(v, Vec3{ 0.0f, 0.0f, 0.0f });
        N::ENTITY::FREEZE_ENTITY_POSITION(v, on);
    }
}

void releaseMyAnchor() {
    if (g_myAnchoredVeh.valid()) anchorVehicle(g_myAnchoredVeh, false);
    g_myAnchoredVeh = Vehicle{};
}

// Calls fn(driver, vehicle) for AI-driven vehicles within radius (closest first, at most cap).
template <typename F>
int forNearbyDrivers(Ped player, Vehicle myVeh, Vec3 pPos, float radius, int cap, bool boatsOnly, F&& fn) {
    static ShviGuid buf[512];
    const int n = E::pools::getAllVehicles(buf, 512);
    struct C { Vehicle v; Ped d; float dd; };
    std::vector<C> list;
    list.reserve(64);
    for (int i = 0; i < n; ++i) {
        Vehicle v(buf[i]);
        if (!v.valid() || v == myVeh || !N::ENTITY::DOES_ENTITY_EXIST(v) || N::ENTITY::IS_ENTITY_DEAD(v)) continue;
        if (boatsOnly && !isBoat(v)) continue;
        Ped d = N::VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, -1);
        if (!d.valid() || d == player || !N::ENTITY::DOES_ENTITY_EXIST(d) || N::PED::IS_PED_A_PLAYER(d) || N::ENTITY::IS_ENTITY_DEAD(d)) continue;
        const float dd = dist(N::ENTITY::GET_ENTITY_COORDS(v, true), pPos);
        if (dd <= radius) list.push_back({ v, d, dd });
    }
    std::sort(list.begin(), list.end(), [](const C& a, const C& b) { return a.dd < b.dd; });
    int done = 0;
    for (const auto& c : list) {
        if (done >= cap) break;
        fn(c.d, c.v);
        ++done;
    }
    return done;
}

int styleFor(const ShadesState& s, int fallback) {
    const int i = std::clamp(s.aiDriveStyleIdx, 0, (int)(sizeof(kStyles) / sizeof(kStyles[0])) - 1);
    return kStyles[i] ? kStyles[i] : fallback;
}

void tickVehicleAi(const ShadesState& s, Ped player, Vehicle veh, bool inVeh, Vec3 pPos) {
    // Anchor my vehicle (boats use the real anchor, everything else is held in place, even mid-air)
    if (FG_SCOPE(s.aiAnchorMyVeh); s.aiAnchorMyVeh && inVeh && veh.valid()) {
        if (g_myAnchoredVeh != veh) { releaseMyAnchor(); g_myAnchoredVeh = veh; g_myAnchoredBoat = isBoat(veh); }
        anchorVehicle(veh, true);
    } else if (g_myAnchoredVeh.valid()) {
        releaseMyAnchor();
    }

    // Traffic AI overrides, once a second on drivers near the player
    if (FG_SCOPE(s.aiDriverOverride); s.aiDriverOverride && (int)(nowMs() - g_nextDriverPass) >= 0) {
        g_nextDriverPass = nowMs() + 1000;
        const int style = styleFor(s, 0);
        const float aggro = std::clamp(s.aiDriverAggro, 0.0f, 1.0f);
        const float abil  = std::clamp(s.aiDriverAbility, 0.0f, 1.0f);
        const float race  = std::clamp(s.aiDriverRacing, 0.0f, 1.0f);
        forNearbyDrivers(player, veh, pPos, s.aiTrafficRadius, 40, false, [&](Ped d, Vehicle) {
            N::PED::SET_DRIVER_AGGRESSIVENESS(d, aggro);
            N::PED::SET_DRIVER_ABILITY(d, abil);
            N::PED::SET_DRIVER_RACING_MODIFIER(d, race);
            if (style) N::PED::SET_DRIVE_TASK_DRIVING_STYLE(d, style);
            if (s.aiDriverCruise > 0.5f) N::PED::SET_DRIVE_TASK_CRUISE_SPEED(d, s.aiDriverCruise);
        });
    }

    // Drop anchors on vehicles that were deleted by the game
    // ---- Traffic Party modes + door / light chaos (2026-12-11) ----
    // Each car gets a new order at most every few seconds (paced by g_nextPartyPass), never every frame.
    static uint64_t s_nextPartyPass = 0;
    static int      s_partyStep = 0;
    const int party = std::clamp(s.aiPartyIdx, 0, 5);
    const bool chaosDoors = s.vehDoorChaos, lightShow = s.vehLightShow, myDoors = s.vehMyDoorChaos;
    if ((party > 0 || chaosDoors || lightShow || myDoors) && (int)(nowMs() - s_nextPartyPass) >= 0) {
        s_nextPartyPass = nowMs() + 450;
        ++s_partyStep;
        const float radius = std::clamp(s.aiTrafficRadius, 20.0f, 400.0f);
        std::vector<std::pair<Ped, Vehicle>> cars;
        forNearbyDrivers(player, veh, pPos, radius, 24, false, [&](Ped d, Vehicle v) { cars.push_back({ d, v }); });
        for (size_t i = 0; i < cars.size(); ++i) {
            Ped d = cars[i].first; Vehicle v = cars[i].second;
            const bool reTask = ((s_partyStep + (int)i) % 8) == 0;   // each car re-tasked every ~3.6 s
            switch (party) {
                case 1:   // Demolition Derby: everyone rams the car next to them
                    if (reTask && cars.size() > 1 && ready(kVehMissionPed)) {
                        Ped target = cars[(i + 1) % cars.size()].first;
                        call(kVehMissionPed, d, v, target, kMissionRam, 30.0f, 1074528293, 1.0f, 5.0f, true);
                    }
                    break;
                case 2:   // Parade: slow, hazards and full beams
                    if (reTask) { N::PED::SET_DRIVE_TASK_CRUISE_SPEED(d, 4.0f); }
                    N::VEHICLE::SET_VEHICLE_INDICATOR_LIGHTS(v, 0, (s_partyStep & 1) != 0);
                    N::VEHICLE::SET_VEHICLE_INDICATOR_LIGHTS(v, 1, (s_partyStep & 1) != 0);
                    N::VEHICLE::SET_VEHICLE_FULLBEAM(v, true);
                    break;
                case 3:   // Drift Party: tail-happy slides at speed
                    if (N::ENTITY::GET_ENTITY_SPEED(v) > 8.0f) {
                        N::ENTITY::SET_ENTITY_ANGULAR_VELOCITY(v, Vec3{ 0.0f, 0.0f, std::sin(s_partyStep * 0.7f + (float)i) * 1.4f, 0 });
                    }
                    if (reTask) N::PED::SET_DRIVER_AGGRESSIVENESS(d, 1.0f);
                    break;
                case 4: { // Rainbow Traffic: every car cycles colours
                    const float h = std::fmod(s_partyStep * 0.05f + (float)i * 0.13f, 1.0f);
                    const float r = std::fabs(h * 6.0f - 3.0f) - 1.0f, g = 2.0f - std::fabs(h * 6.0f - 2.0f), b = 2.0f - std::fabs(h * 6.0f - 4.0f);
                    N::VEHICLE::_SET_ENTITY_MATERIAL_TINT_RGB(v, (int)(std::clamp(r, 0.0f, 1.0f) * 255), (int)(std::clamp(g, 0.0f, 1.0f) * 255), (int)(std::clamp(b, 0.0f, 1.0f) * 255));
                    break;
                }
                case 5:   // Bunny Hop Traffic: cars hop in waves
                    if (((s_partyStep + (int)i) % 5) == 0) {
                        Vec3 vv = N::ENTITY::GET_ENTITY_VELOCITY(v);
                        N::ENTITY::SET_ENTITY_VELOCITY(v, Vec3{ vv.x, vv.y, vv.z + 5.5f, 0 });
                    }
                    break;
                default: break;
            }
            if (chaosDoors) {   // doors flap open and shut
                const int door = (s_partyStep + (int)i) % 4;
                if ((s_partyStep + (int)i) & 1) N::VEHICLE::SET_VEHICLE_DOOR_OPEN(v, door, false, false);
                else N::VEHICLE::SET_VEHICLE_DOORS_SHUT(v, false);
            }
            if (lightShow) {    // blinkers, beams and lights in a wave
                const bool on = ((s_partyStep + (int)i) & 1) != 0;
                N::VEHICLE::SET_VEHICLE_LIGHTS(v, on ? 2 : 1);
                N::VEHICLE::SET_VEHICLE_FULLBEAM(v, on);
                N::VEHICLE::SET_VEHICLE_INDICATOR_LIGHTS(v, (int)((s_partyStep + i) & 1), true);
            }
        }
        if (myDoors && inVeh && veh.valid()) {   // your own car: doors, hood and trunk dance
            const int door = s_partyStep % 6;
            if (s_partyStep & 1) N::VEHICLE::SET_VEHICLE_DOOR_OPEN(veh, door, false, false);
            else N::VEHICLE::SET_VEHICLE_DOORS_SHUT(veh, false);
        }
    }
    if (!lightShow && !chaosDoors && party == 0) s_partyStep = 0;

    g_anchored.erase(std::remove_if(g_anchored.begin(), g_anchored.end(),
        [](const Anchored& a) { return !a.v.valid() || !N::ENTITY::DOES_ENTITY_EXIST(a.v); }), g_anchored.end());
}

bool handleVehicleAi(ActionId act, const ShadesState& s, Ped player, Vehicle veh, bool inVeh, Vec3 pPos) {
    const float radius = std::clamp(s.aiTrafficRadius, 20.0f, 400.0f);
    int n = 0;
    switch (act) {
        case ActionId::AiAnchorNearby: {
            static ShviGuid buf[512];
            const int cnt = E::pools::getAllVehicles(buf, 512);
            for (int i = 0; i < cnt && g_anchored.size() < 96; ++i) {
                Vehicle v(buf[i]);
                if (!v.valid() || v == veh || !N::ENTITY::DOES_ENTITY_EXIST(v)) continue;
                if (dist(N::ENTITY::GET_ENTITY_COORDS(v, true), pPos) > radius) continue;
                bool already = false;
                for (const auto& a : g_anchored) if (a.v == v) { already = true; break; }
                if (already) continue;
                anchorVehicle(v, true);
                g_anchored.push_back({ v, isBoat(v) });
                ++n;
            }
            pushToast("Anchored " + std::to_string(n) + " vehicles (boats drop anchor, everything else holds still)");
            return true;
        }
        case ActionId::AiReleaseAnchors: {
            for (const auto& a : g_anchored) anchorVehicle(a.v, false);
            n = (int)g_anchored.size();
            g_anchored.clear();
            pushToast("Released " + std::to_string(n) + " anchored vehicles");
            return true;
        }
        case ActionId::AiDriversFollowMe:
            n = forNearbyDrivers(player, veh, pPos, radius, 12, false, [&](Ped d, Vehicle v) {
                if (inVeh && veh.valid()) N::PED::TASK_VEHICLE_ESCORT(d, v, veh, -1, 32.0f, styleFor(s, 786603), 8.0f);
                else N::PED::TASK_VEHICLE_FOLLOW(d, v, player, 20.0f, styleFor(s, 786603), 8);
            });
            pushToast(std::to_string(n) + " drivers now follow you as a convoy");
            return true;
        case ActionId::AiDriversRamMe:
        case ActionId::AiDriversBlockMe:
        case ActionId::AiDriversCircleMe:
        case ActionId::AiDriversFlee: {
            if (!ready(kVehMissionPed)) { pushToast("Vehicle mission AI is not available in this game build"); return true; }
            const int mission = act == ActionId::AiDriversRamMe ? kMissionRam
                              : act == ActionId::AiDriversBlockMe ? kMissionBlock
                              : act == ActionId::AiDriversCircleMe ? kMissionCircle : kMissionFlee;
            const float speed = act == ActionId::AiDriversCircleMe ? 18.0f : 40.0f;
            n = forNearbyDrivers(player, veh, pPos, radius, 12, false, [&](Ped d, Vehicle v) {
                call(kVehMissionPed, d, v, player, mission, speed, styleFor(s, 1074528293), 2.0f, 10.0f, true);
            });
            const char* what = mission == kMissionRam ? " drivers are coming to ram you"
                             : mission == kMissionBlock ? " drivers are trying to box you in"
                             : mission == kMissionCircle ? " drivers are circling you" : " drivers are fleeing from you";
            pushToast(std::to_string(n) + what);
            return true;
        }
        case ActionId::AiDriversToWaypoint: {
            if (!N::MAP::IS_WAYPOINT_ACTIVE()) { pushToast("Set a map waypoint first"); return true; }
            Vec3 wp = N::MAP::GET_WAYPOINT_COORDS();
            n = forNearbyDrivers(player, veh, pPos, radius, 12, false, [&](Ped d, Vehicle v) {
                N::PED::TASK_VEHICLE_DRIVE_TO_COORD(d, v, wp, 25.0f, 0, 0, styleFor(s, 786603), 10.0f, -1.0f);
            });
            pushToast(std::to_string(n) + " drivers heading to your waypoint");
            return true;
        }
        case ActionId::AiDriversStop:
            n = forNearbyDrivers(player, veh, pPos, radius, 40, false, [&](Ped, Vehicle v) { N::VEHICLE::BRING_VEHICLE_TO_HALT(v, 6.0f, 15); });
            pushToast(std::to_string(n) + " drivers pulling over and stopping");
            return true;
        case ActionId::AiDriversEveryoneOut:
            n = forNearbyDrivers(player, veh, pPos, radius, 20, false, [&](Ped, Vehicle v) { call(kEveryoneLeave, v, false); });
            pushToast(std::to_string(n) + " vehicles emptied");
            return true;
        case ActionId::AiDriversResume:
            n = forNearbyDrivers(player, veh, pPos, radius, 40, false, [&](Ped d, Vehicle v) {
                N::PED::TASK_VEHICLE_DRIVE_WANDER(d, v, 15.0f, 786603);
            });
            pushToast(std::to_string(n) + " drivers back to normal driving");
            return true;
        case ActionId::AiBoatsFollowMe:
        case ActionId::AiBoatsRamMe: {
            if (!ready(kBoatMission)) { pushToast("Boat AI is not available in this game build"); return true; }
            const int mission = act == ActionId::AiBoatsRamMe ? kMissionRam : kMissionFollow;
            n = forNearbyDrivers(player, veh, pPos, std::max(radius, 250.0f), 10, true, [&](Ped d, Vehicle v) {
                N::VEHICLE::SET_BOAT_ANCHOR(v, false);
                call(kBoatMission, d, v, Vehicle{}, player, Vec3{ 0.0f, 0.0f, 0.0f }, mission, 30.0f, styleFor(s, 786603), 8.0f, 0);
            });
            pushToast(std::to_string(n) + (mission == kMissionRam ? " boats are coming to ram you" : " boats now follow you"));
            return true;
        }
        default:
            return false;
    }
}


// =============================================================================================================
// Skin swap (any character) + animal morphs
// =============================================================================================================
// Mesh swap. GTA VI people are MetaPed bodies: head, body shape, skin, hands, hair and clothes are all "kits"
// streamed onto one skeleton, and the kit tables are per body type (male, female...), not per model.
// The old "Copy Look" used the outfit-collection natives, but per rage.tools _FORCE_APPLY_OUTFIT_FROM_COLLECTION_TO_PED
// only edits the collection ("the ped's own outfit does not change") and the collection never holds the body, so it
// reported apply=1 and changed nothing (ShadesScene.log 2026-12-10 13:24). The mesh swap instead reads every kit a
// donor of the new model is made of and streams those kits onto the target with the same engine call the Wardrobe
// uses, so the target keeps its ped, skeleton, tasks, locomotion, AI, seat and mission/cutscene ownership.
Native kKitData    { 0x21657BA953693A3Bull };  // _GET_EQUIPPED_ITEM_KIT_DATA_FOR_PED(Ped) -> script array {kit,state,category,?} verified-medium
Native kUsesKit    { 0xB9548C32BD16DC09ull };  // IS_META_PED_USING_COMPONENT(Ped, int kit) -> BOOL                      verified-high
Native kRemoveKit  { 0xD91AA37E72B91618ull };  // _REMOVE_OUTFIT_KIT_FROM_PED(Ped, Hash kit)                           verified-medium
Native kGettingIn  { 0xA8DDB87144F9D4D4ull };  // IS_PED_GETTING_INTO_A_VEHICLE(Ped)
Native kNoLonger   { 0xC9AB631CDA6A22BDull };  // SET_PED_AS_NO_LONGER_NEEDED(Ped*)

template <typename T, typename... A>
inline T callR(Native& n, T fallback, A... args) noexcept { return ready(n) ? shvi::invoke<T>(n.hash, args...) : fallback; }

enum class JobKind : uint8_t { Skin, BeastHead, Centaur, Mesh };

struct SwapJob {
    bool    used = false;
    JobKind kind = JobKind::Skin;
    Ped     target{};
    Vec3    pos{};
    float   heading = 0.0f;
    float   healthRatio = 1.0f;
    Hash    relGroup = 0;
    Vehicle veh{};
    int     seat = -2;
    bool    follow = false;
    bool    srcHuman = true;
    std::string label;
};
SwapJob g_jobs[kMaxJobs];

uint32_t g_seq = 0;   // one order for Undo across body swaps and mesh swaps

// Replace Body: the original is hidden and a new character takes its place. When a mission pulls a hidden
// original back, a human skin turns into a mesh swap on the original and an animal skin is worn as a costume.
struct SwapRecord {
    Ped orig; Ped repl;
    uint32_t seq = 0;
    bool srcHuman = true;
    bool standIn = false;          // mission owns the original again: it is invisible and wears the new body
    bool replHiddenInVeh = false;
    std::string label;
};
std::vector<SwapRecord> g_swaps;
std::vector<Ped>        g_hiddenOrig;

// Mesh Swap: the character keeps its own ped, skeleton, tasks and mission role; only its body parts (kits) change.
struct Kit { uint32_t kit = 0, state = 0, cat = 0; };
using KitList = std::vector<Kit>;

struct MeshRule {
    Ped      target{};
    uint64_t model = 0;            // the target's own model: finds cutscene copies and re-created story characters
    KitList  kits;                 // the new body
    KitList  orig;                 // the character's own body, for Undo
    KitList  prevKits;             // the swapped body worn before the current swap (empty = their own body)
    std::string prevLabel;
    std::vector<uint32_t> anchors; // parts that took, sampled to notice when the game resets the body
    uint32_t seq = 0;
    bool     sticky = false;       // story/mission character or the player: follows cutscene copies and re-spawns
    bool     temp = false;         // cutscene copy, dropped when the cutscene ends
    bool     active = false;       // swap finished and is being kept on
    DWORD    nextReapply = 0;
    int      reapplies = 0;
    std::string label;
};
std::vector<MeshRule> g_meshes;
constexpr size_t kMaxMeshes = 24;

// Kits are streamed a few per frame; once settled the parts that took are counted and leftovers taken off.
enum class KitPurpose : uint8_t { Swap, Undo, Keep, CutCopy, Rollback };
struct KitJob {
    Ped        target{};
    KitList    to, from;           // put `to` on, then take off what is left of `from`
    size_t     next = 0;
    int        accepted = 0;       // stream requests the engine accepted
    DWORD      settleAt = 0;
    KitPurpose purpose = KitPurpose::Swap;
    std::string label;
    // Second chance for parts that did not show up (2026-12-10 log: Mandy 3/36, Abe 2/24, Andy 4/24 on the first
    // settle while Lucia took 27/30). Missing parts are requested again, the second time with the default
    // variation, and the job keeps waiting while the count still grows.
    KitList    redo;
    size_t     redoNext = 0;
    int        pass = 0;
    int        lastTook = -1;
    Ped        donor{};            // the hidden donor stays alive until its parts are on, so they stay loaded
};
std::vector<KitJob> g_kitJobs;
constexpr int    kKitsPerTick = 4;
constexpr size_t kMaxKitJobs  = 16;

struct MeshPending { Ped src; Ped target; std::string label; DWORD due = 0; int tries = 0; };
std::vector<MeshPending> g_meshPending;

struct Hybrid { Ped host; Ped rider; bool riderIsOurs; bool beastHead; bool riderHidden = false; int level = 0; };
std::vector<Hybrid> g_hybrids;

struct Glitched {
    Ped p{};
    uint64_t model = 0;
    bool  mission = false;         // story/mission/cutscene characters get face/body morphs only, never a resize
    bool  temp = false;            // cutscene copy of a glitched character, dropped when the cutscene ends
    bool  scaled = false, scaleSuspended = false;
    float xy = 1.0f, z = 1.0f;
    std::vector<float> morphs;     // unused since v2 (morph keys never showed in game)
    int   mode = 0;                // 0 glitch (flicker), 1 giant, 2 tiny, 3 stretched, 4 squashed, 5 pancake, 6 random
    bool  flicker = false;         // size + see-through flicker
    DWORD nextFlicker = 0;
    float fxy = 1.0f, fz = 1.0f;   // size shown right now (the flicker moves it around xy/z)
};
std::vector<Glitched> g_glitched;

std::vector<Ped> g_cutsceneDone;   // cutscene copies already handled during the current cutscene

DWORD g_missionConfirmMs = 0;
Ped   g_missionConfirmPed{};
DWORD g_nextPlague = 0;
int   g_plagueCount = 0;
bool  g_plagueWasOn = false;
DWORD g_nextGlitchPlague = 0;
int   g_glitchPlagueCount = 0;
bool  g_glitchPlagueWasOn = false;
bool  g_inCutscene = false;
DWORD g_nextIntegrity = 0;
constexpr int kPlagueCap = 30;     // per switch-on: every conversion adds a ped, so keep the ped pool healthy
DWORD g_nextHybridCheck = 0;
DWORD g_nextLookCheck = 0;
DWORD g_nextReacquire = 0;
DWORD g_nextGlitchCheck = 0;

bool exists(Entity e) { return e.valid() && N::ENTITY::DOES_ENTITY_EXIST(e); }

bool isHidden(Ped p) {
    for (const auto& h : g_hiddenOrig) if (h == p) return true;
    return false;
}
bool isPending(Ped p) {
    for (const auto& j : g_jobs) if (j.used && j.target == p) return true;
    for (const auto& m : g_meshPending) if (m.target == p) return true;
    for (const auto& k : g_kitJobs) if (k.target == p && k.purpose == KitPurpose::Swap) return true;
    return false;
}
bool isOurAttachment(Ped p) {
    for (const auto& h : g_hybrids) if (h.rider == p || h.host == p) return true;
    for (const auto& r : g_swaps) if (r.standIn && r.repl == p) return true;
    return false;
}
int pendingCount() {
    int n = 0;
    for (const auto& j : g_jobs) if (j.used) ++n;
    n += (int)g_meshPending.size();
    for (const auto& k : g_kitJobs) if (k.purpose == KitPurpose::Swap) ++n;
    return n;
}

void hidePed(Ped p) {
    if (!exists(p)) return;
    if (N::ENTITY::IS_ENTITY_ATTACHED(p)) N::ENTITY::DETACH_ENTITY(p, false, false);
    N::ENTITY::SET_ENTITY_INVINCIBLE(p, true);
    N::ENTITY::SET_ENTITY_VISIBLE(p, false);
    N::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION(p, false, false);
    N::ENTITY::FREEZE_ENTITY_POSITION(p, true);
    N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, Vec3{ 0.0f, 0.0f, -500.0f });
}

// Hidden for good and handed back to the game's cleanup (temporary look donors, retired replacements).
void retirePed(Ped p) {
    if (!exists(p)) return;
    hidePed(p);
    if (ready(kNoLonger)) shvi::invoke<void>(kNoLonger.hash, &p);
}

void unhidePed(Ped p, Vec3 at, float heading) {
    if (!exists(p)) return;
    N::ENTITY::FREEZE_ENTITY_POSITION(p, false);
    N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(p, at);
    N::ENTITY::SET_ENTITY_HEADING(p, heading);
    N::ENTITY::SET_ENTITY_COLLISION(p, true, false);
    N::ENTITY::SET_ENTITY_VISIBLE(p, true);
    N::ENTITY::SET_ENTITY_INVINCIBLE(p, false);
    g_hiddenOrig.erase(std::remove(g_hiddenOrig.begin(), g_hiddenOrig.end(), p), g_hiddenOrig.end());
}

// Vehicles resized in Scene Studio must never take a ped (engine crash, see playtest 2026-12-09).
bool vehicleSafeToSeat(Vehicle v) {
    float xy = 1.0f, z = 1.0f;
    if (R::getEntityScaleNative(v, xy, z) && (std::fabs(xy - 1.0f) > 0.01f || std::fabs(z - 1.0f) > 0.01f)) return false;
    return true;
}

// ---- Mesh swap helpers ----------------------------------------------------------------------------------------
bool hasKit(const KitList& l, uint32_t k) { for (const auto& x : l) if (x.kit == k) return true; return false; }
bool hasCat(const KitList& l, uint32_t c) { for (const auto& x : l) if (x.cat == c) return true; return false; }
bool meshNativesReady() { return ready(kKitData) && ready(kUsesKit); }
bool usesKit(Ped p, uint32_t kit) { return kit && callR<int>(kUsesKit, 0, p, (int)kit) != 0; }

// MetaPed body type of a model (getMetapedType: 0 male, 1 female; animals and children have their own).
int bodyTypeOfModel(uint64_t key64) { return key64 ? (int)R::getMetapedType(key64) : -1; }
int bodyTypeOfPed(Ped p) {
    void* ptr = R::resolveEntityPtr(p);
    return ptr ? bodyTypeOfModel(R::getEntityModelHash64(ptr)) : -1;
}

// Every kit a ped is made of (body, head, skin, hands, hair, clothes). The game returns a script array
// (rage.tools: count at +0x08, element size at +0x10, elements from +0x28; 16 bytes each: kit, state, category, ?)
// that is reclaimed after the tick, so it is copied out at once with guarded reads. Each kit is then confirmed with
// IS_META_PED_USING_COMPONENT, so a wrong layout guess can never hand garbage hashes to the engine.
bool readKits(Ped p, KitList& out, std::string& why) {
    out.clear();
    if (!alive(p)) { why = "they are gone"; return false; }
    if (!meshNativesReady()) { why = "the body-part natives are missing in this game build"; return false; }
    uint64_t arr = 0;
    {
        E::ScriptCtxGuard ctx;   // the array lives in script memory: make the call from a real script context
        if (!ctx.active()) { why = "no game script context to read body parts from"; return false; }
        arr = shvi::invoke<uint64_t>(kKitData.hash, p);
    }
    if (arr < 0x10000ull) { why = "the game returned no body-part list"; return false; }
    uint8_t head[0x28]{};
    if (!E::safeReadBytes((uintptr_t)arr, head, sizeof(head))) { why = "body-part list unreadable"; return false; }
    uint32_t count = 0, elem = 0;
    std::memcpy(&count, head + 0x08, 4);
    std::memcpy(&elem, head + 0x10, 4);
    constexpr uint32_t kMaxRead = 160;
    if (count == 0 || count > kMaxRead || elem != 16) {
        char hex[0x28 * 3 + 1]{};
        for (int i = 0; i < 0x28; ++i) std::snprintf(hex + i * 3, 4, "%02X ", head[i]);
        SL::event("SKINSWAP", "body-part list has an unexpected layout (count=%u size=%u): %s", count, elem, hex);
        why = "unexpected body-part list layout (logged)";
        return false;
    }
    static uint32_t raw[kMaxRead * 4];
    if (!E::safeReadBytes((uintptr_t)arr + 0x28, raw, (size_t)count * 16)) { why = "body-part list unreadable"; return false; }
    for (uint32_t i = 0; i < count; ++i) {
        Kit k{ raw[i * 4 + 0], raw[i * 4 + 1], raw[i * 4 + 2] };
        if (!k.kit || hasKit(out, k.kit)) continue;
        if (usesKit(p, k.kit)) out.push_back(k);
    }
    if (out.size() < 3 || out.size() * 10 < (size_t)count * 6) {
        SL::event("SKINSWAP", "body-part list did not check out: %d of %u parts confirmed", (int)out.size(), count);
        why = "body-part list did not check out (logged)";
        out.clear();
        return false;
    }
    return true;
}

MeshRule* meshFor(Ped p) {
    for (auto& r : g_meshes) if (r.target == p) return &r;
    return nullptr;
}
KitJob* kitJobFor(Ped p) {
    for (auto& j : g_kitJobs) if (j.target == p) return &j;
    return nullptr;
}
void dropKitJobs(Ped p) {
    for (const auto& j : g_kitJobs) if (j.target == p && j.donor.valid()) retirePed(j.donor);
    g_kitJobs.erase(std::remove_if(g_kitJobs.begin(), g_kitJobs.end(), [p](const KitJob& j) { return j.target == p; }), g_kitJobs.end());
}

void startKitJob(Ped target, const KitList& to, const KitList& from, KitPurpose why, const std::string& label) {
    dropKitJobs(target);   // a newer job for the same character replaces the old one
    if (g_kitJobs.size() >= kMaxKitJobs) {
        if (g_kitJobs.front().donor.valid()) retirePed(g_kitJobs.front().donor);   // its hidden donor goes with it
        g_kitJobs.erase(g_kitJobs.begin());
    }
    KitJob j;
    j.target = target;
    j.to = to;
    j.from = from;
    j.purpose = why;
    j.label = label;
    g_kitJobs.push_back(std::move(j));
}

KitList addedBy(const KitList& kits, const KitList& orig) {
    KitList out;
    for (const auto& k : kits) if (!hasKit(orig, k.kit)) out.push_back(k);
    return out;
}

// Starts streaming `kits` onto the target. The character's own body is read first: no Undo, no swap.
bool startMeshSwap(Ped target, const KitList& kits, const std::string& label, std::string& why) {
    if (!alive(target)) { why = "they are gone"; return false; }
    MeshRule* r = meshFor(target);
    KitList orig, from;
    if (r) {
        orig = r->orig;                       // keep the very first body for Undo
        from = orig;
        for (const auto& k : r->kits) if (!hasKit(from, k.kit)) from.push_back(k);
        // 2026-12-11: remember the body worn now, so a swap that doesn't take goes back to it (and Undo keeps working)
        if (r->active) { r->prevKits = r->kits; r->prevLabel = r->label; }
    } else {
        if (!readKits(target, orig, why)) { why = "could not read their own body (" + why + "), so Undo would be impossible"; return false; }
        from = orig;
        if (g_meshes.size() >= kMaxMeshes) {  // the oldest swap keeps its body but stops being watched
            for (size_t i = 0; i < g_meshes.size(); ++i) if (!g_meshes[i].sticky) { g_meshes.erase(g_meshes.begin() + (long)i); break; }
            if (g_meshes.size() >= kMaxMeshes) g_meshes.erase(g_meshes.begin());
        }
        g_meshes.push_back(MeshRule{});
        r = &g_meshes.back();
        r->target = target;
        r->orig = orig;
    }
    Ped player = N::PLAYER::PLAYER_PED_ID();
    r->model = N::ENTITY::GET_ENTITY_MODEL(target);
    r->kits = kits;
    r->anchors.clear();
    r->active = false;
    r->temp = false;
    r->sticky = target == player || N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(target);
    r->seq = ++g_seq;
    r->reapplies = 0;
    r->label = label;
    startKitJob(target, kits, from, KitPurpose::Swap, label);
    SL::event("SKINSWAP", "mesh swap '%s' onto %s: %d new parts, %d own parts saved for Undo", label.c_str(),
              target == player ? "player" : (r->sticky ? "story/mission character" : "ped"), (int)kits.size(), (int)orig.size());
    return true;
}

// Reads a (hidden) donor's body and puts it on the target. Used by the donor spawn and by Replace Body when a
// mission takes its character back.
bool meshFromDonor(Ped donor, Ped target, const std::string& label, std::string& why) {
    KitList kits;
    if (!readKits(donor, kits, why)) return false;
    const int bd = bodyTypeOfPed(donor), bt = bodyTypeOfPed(target);
    if (bd >= 0 && bt >= 0 && bd != bt) { why = "different body type"; return false; }
    return startMeshSwap(target, kits, label, why);
}

void finishKitJob(const KitJob& j, int took, int removed, const std::vector<uint32_t>& tookKits) {
    const int total = (int)j.to.size();
    const DWORD now = nowMs();
    Ped player = N::PLAYER::PLAYER_PED_ID();
    MeshRule* r = meshFor(j.target);
    switch (j.purpose) {
        case KitPurpose::Swap:
        case KitPurpose::CutCopy: {
            SL::event("SKINSWAP", "mesh swap '%s'%s settled: %d/%d new parts on the character (engine took %d requests), %d old parts taken off",
                      j.label.c_str(), j.purpose == KitPurpose::CutCopy ? " (cutscene copy)" : "", took, total, j.accepted, removed);
            if (!r) return;
            if (took * 2 < total && !r->prevKits.empty() && !r->temp) {
                // A swap on top of an earlier swap didn't take: put the previous swapped body back and keep the record,
                // so they can still swap again or Undo to their own body. (Before, the record was dropped here and the
                // rollback only knew the newest parts: the character kept a mix and Undo said "nothing to undo".)
                KitList prev = r->prevKits, remove = addedBy(r->kits, r->prevKits);
                for (const auto& k : addedBy(r->kits, r->orig)) if (!hasKit(remove, k.kit) && !hasKit(prev, k.kit)) remove.push_back(k);
                const std::string prevLabel = r->prevLabel;
                r->kits = prev;
                r->label = prevLabel;
                r->prevKits.clear();
                r->active = false;
                startKitJob(j.target, prev, remove, KitPurpose::Keep, prevLabel);
                SL::event("SKINSWAP", "mesh '%s' didn't take (%d/%d) - going back to the previous swap '%s'", j.label.c_str(), took, total, prevLabel.c_str());
                pushToast("The " + j.label + " body parts are tied to that model (" + std::to_string(took) + "/" + std::to_string(total) +
                          " loaded) - keeping the " + prevLabel + " body. Undo still gives their own body back");
                return;
            }
            if (took * 2 < total) {
                // Less than half of the new body fits: put the character's own parts back instead of leaving a mix.
                const bool temp = r->temp;
                KitList orig = r->orig, added = addedBy(r->kits, r->orig);
                g_meshes.erase(g_meshes.begin() + (r - g_meshes.data()));
                if (!temp) {
                    startKitJob(j.target, orig, added, KitPurpose::Rollback, j.label);
                    // GTA VI looks kits up in the kit sets of the ped's own model (rage.tools: _REMOVE_OUTFIT_KIT_FROM_PED,
                    // IS_META_PED_USING_COMPONENT), so a story character's own parts do not load on another model.
                    SL::event("SKINSWAP", "mesh '%s': most parts belong to that model's own kit set - rolled back", j.label.c_str());
                    pushToast("The " + j.label + " body parts are tied to that model (" + std::to_string(took) + "/" + std::to_string(total) +
                              " loaded) - their own body stays. Use Swap Method: Replace Body for this one");
                }
                return;
            }
            r->active = true;
            r->nextReapply = now + 1500;
            r->anchors.clear();
            for (uint32_t k : tookKits) { if (r->anchors.size() >= 6) break; r->anchors.push_back(k); }
            if (j.purpose == KitPurpose::Swap)
                pushToast((j.target == player ? std::string("You now have the ") : std::string("They now have the ")) + j.label + " body (" +
                          std::to_string(took) + "/" + std::to_string(total) + " parts) - same character, same moves");
            return;
        }
        case KitPurpose::Keep:
            SL::event("SKINSWAP", "mesh '%s' put back on: %d/%d parts", j.label.c_str(), took, total);
            if (r) {
                r->active = true;
                if (!tookKits.empty()) r->anchors.assign(tookKits.begin(), tookKits.begin() + (long)std::min<size_t>(6, tookKits.size()));
            }
            return;
        case KitPurpose::Undo:
            SL::event("SKINSWAP", "mesh '%s' undone: %d/%d own parts back, %d new parts taken off", j.label.c_str(), took, total, removed);
            pushToast(took * 2 >= total ? (j.target == player ? std::string("You have your own body back") : std::string("They have their own body back"))
                                        : "Put back " + std::to_string(took) + "/" + std::to_string(total) + " of their own parts");
            return;
        case KitPurpose::Rollback:
            SL::event("SKINSWAP", "mesh '%s' rolled back: %d/%d own parts back", j.label.c_str(), took, total);
            return;
    }
}

// Streams a few kits per frame (each one goes through the engine's MetaPed streamer), then checks the result.
void tickKitJobs(DWORD now) {
    int budget = kKitsPerTick;
    for (size_t i = 0; i < g_kitJobs.size();) {
        KitJob& j = g_kitJobs[i];
        if (!alive(j.target)) {
            SL::event("SKINSWAP", "mesh '%s': character gone before the parts settled", j.label.c_str());
            if (j.purpose == KitPurpose::Swap || j.purpose == KitPurpose::CutCopy) {
                if (MeshRule* r = meshFor(j.target); r && !r->active && !r->sticky) g_meshes.erase(g_meshes.begin() + (r - g_meshes.data()));
            }
            if (j.donor.valid()) retirePed(j.donor);
            g_kitJobs.erase(g_kitJobs.begin() + (long)i);
            continue;
        }
        if (j.redoNext < j.redo.size()) {
            void* ptr = R::resolveEntityPtr(j.target);
            if (!ptr) { ++i; continue; }
            while (budget > 0 && j.redoNext < j.redo.size()) {
                const Kit& k = j.redo[j.redoNext++];
                --budget;
                R::streamAndApplyMetapedItem(ptr, k.kit, k.state, true);
            }
            if (j.redoNext >= j.redo.size()) j.settleAt = now + 2000;
            ++i;
            continue;
        }
        if (j.next < j.to.size()) {
            void* ptr = R::resolveEntityPtr(j.target);
            if (!ptr) { ++i; continue; }
            while (budget > 0 && j.next < j.to.size()) {
                const Kit& k = j.to[j.next++];
                --budget;
                if (R::streamAndApplyMetapedItem(ptr, k.kit, k.state, true)) ++j.accepted;
            }
            if (j.next >= j.to.size()) j.settleAt = now + 1500;   // parts stream in over the next frames
            ++i;
            continue;
        }
        if ((int)(now - j.settleAt) < 0) { ++i; continue; }

        // Settled: count the parts that took, then take off old parts the new body does not replace.
        int took = 0, removed = 0;
        std::vector<uint32_t> tookKits, tookCats;
        KitList missing;
        for (const auto& k : j.to) {
            if (!usesKit(j.target, k.kit)) { missing.push_back(k); continue; }
            ++took;
            tookKits.push_back(k.kit);
            if (k.cat) tookCats.push_back(k.cat);
        }
        if (!missing.empty() && j.pass < 4) {
            const int pass = j.pass++;
            if (pass == 0 || pass == 1) {
                if (pass == 0) {
                    char buf[8 * 30 + 1]{};
                    int n = 0;
                    for (size_t m = 0; m < missing.size() && m < 8; ++m)
                        n += std::snprintf(buf + n, sizeof(buf) - (size_t)n, "%08X/%08X/%08X ", missing[m].kit, missing[m].state, missing[m].cat);
                    SL::event("SKINSWAP", "mesh '%s': %d/%d parts on after the first wait - asking again for the rest (kit/var/slot: %s)",
                              j.label.c_str(), took, (int)j.to.size(), buf);
                }
                // Pass 0: the same request again (streaming may have dropped it). Pass 1: the 'base' state.
                j.redo = std::move(missing);
                if (pass == 1) for (auto& k : j.redo) k.state = 0x44E21C90u;   // joaat("base")
                j.redoNext = 0;
                j.lastTook = took;
                ++i;
                continue;
            }
            if (took > j.lastTook) {   // still arriving: wait a little longer
                j.lastTook = took;
                j.settleAt = now + 1500;
                ++i;
                continue;
            }
        }
        if (took * 2 >= (int)j.to.size() && ready(kRemoveKit)) {
            for (const auto& k : j.from) {
                if (!k.cat || hasKit(j.to, k.kit) || !usesKit(j.target, k.kit)) continue;   // unknown slot: leave it
                const bool slotCovered = hasCat(j.to, k.cat);
                if (slotCovered && std::find(tookCats.begin(), tookCats.end(), k.cat) == tookCats.end()) continue;   // new part for this slot didn't load
                call(kRemoveKit, j.target, (Hash)k.kit);
                ++removed;
            }
        }
        KitJob done = std::move(j);
        g_kitJobs.erase(g_kitJobs.begin() + (long)i);
        if (done.donor.valid()) retirePed(done.donor);
        finishKitJob(done, took, removed, tookKits);
    }
}

// Unload / Panic Reset: everyone gets their own parts back in one go (no settle check).
void restoreMeshNow(const MeshRule& r) {
    if (!alive(r.target)) return;
    void* ptr = R::resolveEntityPtr(r.target);
    if (!ptr) return;
    int back = 0;
    for (const auto& k : r.orig) if (!usesKit(r.target, k.kit) && R::streamAndApplyMetapedItem(ptr, k.kit, k.state, true)) ++back;
    for (const auto& k : addedBy(r.kits, r.orig))   // extras with no own part in that slot (hats, bags...)
        if (k.cat && !hasCat(r.orig, k.cat) && usesKit(r.target, k.kit)) call(kRemoveKit, r.target, (Hash)k.kit);
    SL::event("SKINSWAP", "mesh '%s' restored on unload (%d own parts re-streamed)", r.label.c_str(), back);
}

// ---- Model picking --------------------------------------------------------------------------------------------
// Picks the source model for a skin swap. kindOverride: -1 = from the menu, else 0..4 like skinSrcKind.
bool pickSkin(const ShadesState& s, int kindOverride, uint64_t& key64, std::string& label) {
    const int kind = kindOverride >= 0 ? kindOverride : std::clamp(s.skinSrcKind, 0, 4);
    uint32_t h32 = 0, packed = 0;
    if (kind == 0) {
        constexpr int cnt = (int)(sizeof(data::kCharSwapPresets) / sizeof(data::kCharSwapPresets[0]));
        const auto& cs = data::kCharSwapPresets[std::clamp(s.skinStoryIdx, 0, cnt - 1)];
        key64 = cs.hash64; label = cs.label;
        return key64 != 0;
    }
    int poolKind = (kind == 1 || kind == 3) ? 1 : 2;
    int idx = kind == 1 ? s.skinNpcIdx : (kind == 2 ? s.skinAnimalIdx : 0);
    if (kind >= 3) {
        size_t count = 0;
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            count = poolKind == 1 ? spawner::g_allNpcLabels.size() : spawner::g_allAnimalLabels.size();
        }
        if (count < 2) return false;
        idx = (int)(rnd() % count);
    }
    return spawner::getFullPoolModel(poolKind, idx, h32, key64, packed, label) && key64 != 0;
}

// Big animals for centaurs (falls back to any animal).
bool pickBigAnimal(const ShadesState& s, uint64_t& key64, std::string& label) {
    static const char* kw[] = { "horse", "deer", "cow", "bull", "boar", "gator", "alligator", "bear", "panther", "cougar", "elk" };
    std::vector<std::pair<uint32_t, std::string>> found;
    spawner::collectModelsByKeywords(2, kw, (int)(sizeof(kw) / sizeof(kw[0])), nullptr, found);
    if (!found.empty()) {
        const auto& pick = found[rnd() % found.size()];
        uint32_t packed = 0;
        if (spawner::findPedByHash32(pick.first, key64, packed) && key64) { label = pick.second; return true; }
    }
    return pickSkin(s, 4, key64, label);
}

int freeJobSlot() {
    for (int i = 0; i < kMaxJobs; ++i) if (!g_jobs[i].used) return i;
    return -1;
}

void onSkinSpawned(int tag, Entity ent, bool ok, uint32_t hash32, const std::string& label);

bool queueJob(JobKind kind, Ped target, Ped player, uint64_t key64, const std::string& label, bool srcHuman) {
    const int slot = freeJobSlot();
    if (slot < 0) return false;
    SwapJob& j = g_jobs[slot];
    j = SwapJob{};
    j.kind = kind;
    j.target = target;
    j.srcHuman = srcHuman;
    j.pos = N::ENTITY::GET_ENTITY_COORDS(target, true);
    j.heading = N::ENTITY::GET_ENTITY_HEADING(target);
    const int mx = std::max(1, N::ENTITY::GET_ENTITY_MAX_HEALTH(target));
    j.healthRatio = std::clamp((float)N::ENTITY::GET_ENTITY_HEALTH(target) / (float)mx, 0.05f, 1.0f);
    j.relGroup = N::PED::GET_PED_RELATIONSHIP_GROUP_HASH(target);
    j.follow = (j.relGroup != 0 && j.relGroup == N::PED::GET_PED_RELATIONSHIP_GROUP_HASH(player));
    j.label = label;
    if (kind == JobKind::Skin && N::PED::IS_PED_IN_ANY_VEHICLE(target)) {
        Vehicle v = N::PED::GET_VEHICLE_PED_IS_USING(target);
        if (v.valid()) {
            for (int seat = -1; seat < 10; ++seat) {
                if (N::VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, seat) == target) { j.veh = v; j.seat = seat; break; }
            }
        }
    }
    // Everything spawns 6 m under the target. Playtest 3: beast heads and centaurs spawned right ON the person, and
    // every ambient pedestrian vanished (the game removes an ambient person a new one is created inside); only
    // story characters like Lucia, which the game never removes, kept their head. Swaps always spawned underneath.
    Vec3 spawnAt{ j.pos.x, j.pos.y, j.pos.z - 6.0f };
    j.used = true;
    if (!spawner::enqueuePedSpawnByKey64(key64, label, spawnAt, j.heading, kSkinTagBase + slot, &onSkinSpawned)) {
        j.used = false;
        return false;
    }
    return true;
}

void finishSkin(SwapJob& j, Ped np) {
    Ped old = j.target;
    const bool oldOk = exists(old);
    Vec3 pos = j.pos; float hdg = j.heading;
    if (oldOk) { pos = N::ENTITY::GET_ENTITY_COORDS(old, true); hdg = N::ENTITY::GET_ENTITY_HEADING(old); }
    Vehicle v = j.veh;
    bool seatIt = v.valid() && N::ENTITY::DOES_ENTITY_EXIST(v) && oldOk && N::PED::IS_PED_IN_ANY_VEHICLE(old) && vehicleSafeToSeat(v);

    if (oldOk) { hidePed(old); g_hiddenOrig.push_back(old); }

    if (seatIt) {
        N::PED::SET_PED_INTO_VEHICLE(np, v, j.seat);
    } else {
        N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(np, pos);
        N::ENTITY::SET_ENTITY_HEADING(np, hdg);
    }
    if (j.relGroup) N::PED::SET_PED_RELATIONSHIP_GROUP_HASH(np, j.relGroup);
    const int mx = std::max(1, N::ENTITY::GET_ENTITY_MAX_HEALTH(np));
    N::ENTITY::SET_ENTITY_HEALTH(np, std::max(1, (int)(mx * j.healthRatio)));

    Ped player = N::PLAYER::PLAYER_PED_ID();
    if (seatIt && j.seat == -1) N::PED::TASK_VEHICLE_DRIVE_WANDER(np, v, 15.0f, 786603);
    else if (!seatIt && j.follow) N::PED::TASK_FOLLOW_TO_OFFSET_OF_ENTITY(np, player, Vec3{ 1.5f, -1.5f, 0.0f }, 2.0f);
    else if (!seatIt) N::PED::TASK_WANDER_STANDARD(np);

    if (oldOk) {
        SwapRecord r{ old, np };
        r.seq = ++g_seq;
        r.srcHuman = j.srcHuman;
        r.label = j.label;
        g_swaps.push_back(r);
        if (g_swaps.size() > 128) g_swaps.erase(g_swaps.begin());
    }
    SL::event("SKINSWAP", "swapped into '%s' (in vehicle=%d seat=%d follow=%d)", j.label.c_str(), seatIt ? 1 : 0, j.seat, j.follow ? 1 : 0);
}

// The donor stays invisible and frozen under the target until its body parts are read, then it is retired.
void finishMeshSpawn(SwapJob& j, Ped src) {
    N::ENTITY::SET_ENTITY_VISIBLE(src, false);
    N::ENTITY::SET_ENTITY_INVINCIBLE(src, true);
    N::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION(src, false, false);
    N::ENTITY::FREEZE_ENTITY_POSITION(src, true);
    call(kBlockEvents, src, true);
    g_meshPending.push_back({ src, j.target, j.label, nowMs() + 1200 });
}

void attachBeastHead(Ped animal, Ped host, int level = 0) {
    // Root bone + head-height offset: stays upright whatever the host is doing. Totem stacks go up 0.45 m a level.
    // v2: collision and ragdoll off on the rider, so it can't knock itself off or shove its host around.
    N::ENTITY::SET_ENTITY_COLLISION(animal, false, false);
    N::PED::SET_PED_CAN_RAGDOLL(animal, false);
    N::ENTITY::ATTACH_ENTITY_TO_ENTITY(animal, host, 0, Vec3{ 0.0f, 0.05f, 0.88f + 0.45f * (float)level }, Vec3{ 0.0f, 0.0f, 0.0f },
                                       false, false, true, true, 2);
}
void attachCentaur(Ped human, Ped animal) {
    N::ENTITY::SET_ENTITY_COLLISION(human, false, false);
    N::PED::SET_PED_CAN_RAGDOLL(human, false);
    N::ENTITY::ATTACH_ENTITY_TO_ENTITY(human, animal, 0, Vec3{ 0.0f, -0.10f, 0.62f }, Vec3{ 0.0f, 0.0f, 0.0f },
                                       false, false, true, true, 2);
}
void attachCostume(Ped costume, Ped wearer) {
    N::ENTITY::ATTACH_ENTITY_TO_ENTITY(costume, wearer, 0, Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f },
                                       false, false, false, true, 2);
}

void finishBeastHead(SwapJob& j, Ped animal) {
    Ped host = j.target;
    if (!alive(host)) {
        SL::event("MORPH", "beast head '%s': the person was gone when the animal arrived (exists=%d)", j.label.c_str(),
                  exists(host) ? 1 : 0);
        pushToast("They were gone before the head arrived - try someone else");
        retirePed(animal);
        return;
    }
    N::ENTITY::SET_ENTITY_INVINCIBLE(animal, true);
    call(kBlockEvents, animal, true);
    int level = 0;
    for (const auto& h : g_hybrids) if (h.beastHead && h.host == host) ++level;
    if (level >= 4) { retirePed(animal); return; }
    R::setEntityScaleNative(animal, 0.55f, 0.55f, true);
    attachBeastHead(animal, host, level);
    Hybrid hy{ host, animal, true, true };
    hy.level = level;
    g_hybrids.push_back(hy);
    SL::event("MORPH", "beast head '%s' attached (level %d) - attached=%d", j.label.c_str(), level,
              N::ENTITY::IS_ENTITY_ATTACHED(animal) ? 1 : 0);
}

void finishCentaur(SwapJob& j, Ped animal) {
    Ped human = j.target;
    if (!alive(human) || N::PED::IS_PED_IN_ANY_VEHICLE(human)) {
        SL::event("MORPH", "centaur '%s': the person was gone or in a vehicle when the animal arrived", j.label.c_str());
        pushToast("They were gone or got in a car before the animal arrived - try someone else");
        retirePed(animal);
        return;
    }
    call(kBlockEvents, human, true);
    call(kBlockEvents, animal, true);
    // The animal spawned underneath: bring it up to the person before they get on.
    N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(animal, N::ENTITY::GET_ENTITY_COORDS(human, true));
    N::ENTITY::SET_ENTITY_HEADING(animal, N::ENTITY::GET_ENTITY_HEADING(human));
    attachCentaur(human, animal);
    N::PED::TASK_WANDER_STANDARD(animal);
    g_hybrids.push_back({ animal, human, false, false });
    SL::event("MORPH", "centaur on '%s' - attached=%d", j.label.c_str(), N::ENTITY::IS_ENTITY_ATTACHED(human) ? 1 : 0);
}

void onSkinSpawned(int tag, Entity ent, bool ok, uint32_t /*hash32*/, const std::string& label) {
    const int slot = tag - kSkinTagBase;
    if (slot < 0 || slot >= kMaxJobs || !g_jobs[slot].used) return;
    SwapJob j = g_jobs[slot];
    g_jobs[slot].used = false;
    if (!ok || !exists(ent)) {
        pushToast("Could not load '" + label + "' - try another model");
        SL::event("SKINSWAP", "spawn failed for '%s'", label.c_str());
        return;
    }
    Ped np(ent);
    switch (j.kind) {
        case JobKind::Skin:      finishSkin(j, np); break;
        case JobKind::BeastHead: finishBeastHead(j, np); break;
        case JobKind::Centaur:   finishCentaur(j, np); break;
        case JobKind::Mesh:      finishMeshSpawn(j, np); break;
    }
}

// Playtest 2 (2026-12-11): Beast Head landed on Lucia and Body Warp kept saying "no one nearby". The menu is open
// when you press an action, so nobody is being aimed at, and the old fallback took the NEAREST person - your story
// partner standing next to you (Body Warp then skipped her as a story character). Now, in order:
//   1. the person you aim at or have locked on to right now,
//   2. the last person you aimed at or locked on to in the past 12 s (aim, open the menu, press the action),
//   3. the person closest to the middle of the screen (within ~14 degrees, up to 2x maxDist away),
//   4. the nearest person.
// Steps 3 and 4 never pick story/mission characters: aim at one to target them on purpose.
Ped   g_lastAimed{};
DWORD g_lastAimedMs = 0;

void trackAim(Ped player) {
    Entity e{};
    bool got = N::PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(0, &e) && e.valid();
    if (!got) { e = Entity{}; got = N::PLAYER::GET_PLAYER_TARGET_ENTITY(0, &e) && e.valid(); }
    if (got && N::ENTITY::IS_ENTITY_A_PED(e) && Ped(e) != player) { g_lastAimed = Ped(e); g_lastAimedMs = nowMs(); }
}

Ped pickTarget(Ped player, Vec3 pPos, float maxDist, bool humansOnly, bool onFootOnly) {
    auto usable = [&](Ped p) {
        if (!p.valid() || p == player || !alive(p) || N::PED::IS_PED_A_PLAYER(p)) return false;
        if (isHidden(p) || isPending(p) || isOurAttachment(p)) return false;
        if (humansOnly && N::PED::GET_IS_ANIMAL(p)) return false;
        if (onFootOnly && N::PED::IS_PED_IN_ANY_VEHICLE(p)) return false;
        return true;
    };
    trackAim(player);
    if (g_lastAimed.valid() && (nowMs() - g_lastAimedMs) < 12000 && usable(g_lastAimed) &&
        dist(N::ENTITY::GET_ENTITY_COORDS(g_lastAimed, true), pPos) < maxDist * 3.0f) {
        SL::event("MORPH", "target: the person you aimed at %.1f s ago (%s)", (nowMs() - g_lastAimedMs) / 1000.0f,
                  N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(g_lastAimed) ? "story character" : "pedestrian");
        return g_lastAimed;
    }

    static ShviGuid buf[512];
    const int n = E::pools::getAllPeds(buf, 512);
    const Vec3 cam = N::CAMERA::GET_GAMEPLAY_CAM_COORD();
    const Vec3 fwd = shades::math::camForward();
    Ped look{}, near_{};
    float lookScore = 1e9f, nearD = maxDist;
    for (int i = 0; i < n; ++i) {
        Ped p(buf[i]);
        if (!usable(p) || N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(p)) continue;
        const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(p, true);
        const float d = dist(at, pPos);
        if (d < nearD) { nearD = d; near_ = p; }
        if (d > maxDist * 2.0f) continue;
        const float dx = at.x - cam.x, dy = at.y - cam.y, dz = (at.z + 0.3f) - cam.z;
        const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (len < 0.5f) continue;
        const float cosA = (dx * fwd.x + dy * fwd.y + dz * fwd.z) / len;
        if (cosA < 0.97f) continue;                                          // ~14 degrees from the screen centre
        const float score = (1.0f - cosA) * 400.0f + len * 0.02f;           // centred first, then closer
        if (score < lookScore) { lookScore = score; look = p; }
    }
    if (look.valid()) SL::event("MORPH", "target: person nearest the screen centre (%.0f m away, %d people checked)",
                                dist(N::ENTITY::GET_ENTITY_COORDS(look, true), pPos), n);
    else if (near_.valid()) SL::event("MORPH", "target: nearest pedestrian (%.0f m away, nobody near the screen centre)", nearD);
    else SL::event("MORPH", "target: none found (%d people in the world list, max %.0f m)", n, maxDist);
    return look.valid() ? look : near_;
}

int collectNearby(Ped player, Vec3 pPos, float maxDist, int cap, bool humansOnly, bool onFootOnly, bool skipMission, std::vector<Ped>& out) {
    static ShviGuid buf[512];
    const int n = E::pools::getAllPeds(buf, 512);
    struct C { Ped p; float d; };
    std::vector<C> list;
    for (int i = 0; i < n; ++i) {
        Ped p(buf[i]);
        if (!p.valid() || p == player || !alive(p) || N::PED::IS_PED_A_PLAYER(p)) continue;
        if (isHidden(p) || isPending(p) || isOurAttachment(p)) continue;
        if (humansOnly && N::PED::GET_IS_ANIMAL(p)) continue;
        if (onFootOnly && N::PED::IS_PED_IN_ANY_VEHICLE(p)) continue;
        if (skipMission && N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(p)) continue;
        const float d = dist(N::ENTITY::GET_ENTITY_COORDS(p, true), pPos);
        if (d <= maxDist) list.push_back({ p, d });
    }
    std::sort(list.begin(), list.end(), [](const C& a, const C& b) { return a.d < b.d; });
    for (const auto& c : list) { if ((int)out.size() >= cap) break; out.push_back(c.p); }
    return (int)out.size();
}

// Story / mission characters: a body swap replaces the entity the mission script is holding, so ask twice.
bool confirmMission(Ped p) {
    if (!N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(p)) return true;
    if (g_missionConfirmPed == p && (nowMs() - g_missionConfirmMs) < 4000) return true;
    g_missionConfirmPed = p;
    g_missionConfirmMs = nowMs();
    pushToast("That's a story/mission character - press again within 4 s to replace their body anyway (Copy Look is the safe way)");
    return false;
}

// ---- Glitch bodies ---------------------------------------------------------------------------------------------
Glitched* glitchFor(Ped p) {
    for (auto& g : g_glitched) if (g.p == p) return &g;
    return nullptr;
}

// Unhinged Morphs v2 (2026-12-11). Playtest: "completely broken". The body morph keys never changed a body in game
// (no key names match), and their "apply" 0x27AB9E0 is the ped-creation reset that crashed the game when called
// often - the glitch upkeep called it every 150 ms in cutscenes. Every warp now uses the entity scale, which works on
// any person, plus see-through flicker for the glitch look. Story characters only flicker (resizing them can break
// their missions).
void glitchPed(Ped p, float intensity, bool safeOnly, int mode) {
    const float k = std::clamp(intensity, 0.2f, 2.0f);
    const bool mission = safeOnly || N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(p);
    if (mission && mode != 0) return;                       // nothing safe to show on story characters
    Glitched* g = glitchFor(p);
    if (!g) { g_glitched.push_back(Glitched{}); g = &g_glitched.back(); g->p = p; }
    g->model = N::ENTITY::GET_ENTITY_MODEL(p);
    g->mission = mission;
    g->temp = false;
    g->mode = mode;
    g->flicker = (mode == 0);
    g->nextFlicker = 0;
    if (mission) return;
    float xy = 1.0f, z = 1.0f;
    switch (mode) {
        case 1:  xy = z = std::clamp(1.0f + 1.0f * k, 1.3f, 3.0f); break;                                            // giant
        case 2:  xy = z = std::clamp(1.0f - 0.5f * k, 0.25f, 0.8f); break;                                           // tiny
        case 3:  xy = std::clamp(1.0f - 0.35f * k, 0.4f, 0.9f); z = std::clamp(1.0f + 0.8f * k, 1.2f, 2.6f); break;   // stretched
        case 4:  xy = std::clamp(1.0f + 0.7f * k, 1.2f, 2.4f); z = std::clamp(1.0f - 0.35f * k, 0.45f, 0.85f); break; // squashed
        case 5:  xy = std::clamp(1.0f + 0.5f * k, 1.1f, 2.0f); z = 0.3f; break;                                       // pancake
        default: xy = std::clamp(1.0f + rndF(-0.45f, 0.65f) * k, 0.35f, 2.2f);
                 z  = std::clamp(1.0f + rndF(-0.40f, 0.85f) * k, 0.35f, 2.4f); break;                                 // glitch / random
    }
    g->xy = xy; g->z = z;
    g->fxy = xy; g->fz = z;
    g->scaled = true;
    g->scaleSuspended = false;
    R::setEntityScaleNative(p, xy, z, true);
    // Ambient people stay on foot; the resize is dropped automatically if they ever get into a vehicle.
    call(kBlockEvents, p, true);
    N::PED::TASK_WANDER_STANDARD(p);
    SL::event("MORPH", "warp mode %d: scale %.2f x %.2f", mode, xy, z);
}

void unglitch(const Glitched& g) {
    if (!exists(g.p)) return;
    if (g.scaled) R::setEntityScaleNative(g.p, 1.0f, 1.0f, true);
    if (g.flicker) N::ENTITY::RESET_ENTITY_ALPHA(g.p);
    if (!g.mission) call(kBlockEvents, g.p, false);
}

// ---- Per-tick upkeep: everything below is what keeps morphs on through missions and cutscenes -------------------
void tickGlitch(DWORD now) {
    for (size_t i = 0; i < g_glitched.size();) {
        Glitched& g = g_glitched[i];
        if (!exists(g.p)) { g_glitched.erase(g_glitched.begin() + (long)i); continue; }
        if (g.scaled) {
            // Never resized inside or while climbing into a vehicle (the one combination that crashes).
            const bool vehBusy = N::PED::IS_PED_IN_ANY_VEHICLE(g.p) || callR<int>(kGettingIn, 0, g.p) != 0;
            if (vehBusy && !g.scaleSuspended) { R::setEntityScaleNative(g.p, 1.0f, 1.0f, true); g.scaleSuspended = true; }
            else if (!vehBusy && g.scaleSuspended) { g.fxy = g.xy; g.fz = g.z; R::setEntityScaleNative(g.p, g.xy, g.z, true); g.scaleSuspended = false; }
        }
        if (g.flicker && (int)(now - g.nextFlicker) >= 0) {
            // Glitch look: the body snaps between sizes and flickers see-through at random short intervals.
            g.nextFlicker = now + 70 + (rnd() % 160);
            static const int kAlpha[] = { 255, 255, 200, 120, 60 };
            N::ENTITY::SET_ENTITY_ALPHA(g.p, kAlpha[rnd() % 5], false);
            if (g.scaled && !g.scaleSuspended && (rnd() % 3) == 0) {
                g.fxy = g.xy * rndF(0.8f, 1.2f); g.fz = g.z * rndF(0.8f, 1.25f);
                R::setEntityScaleNative(g.p, g.fxy, g.fz, true);
            }
        }
        // Playtest 2: stretched / squashed / pancake bodies kept snapping back ("reset by the game" every second).
        // An even resize goes through the ped's own skeleton scale and stays; an uneven one is only a matrix scale,
        // which the game rebuilds whenever the person moves, so it is put back every frame (not while ragdolled).
        if (g.scaled && !g.scaleSuspended && std::fabs(g.fxy - g.fz) >= 0.015f && !N::PED::IS_PED_RAGDOLL(g.p))
            R::setEntityScaleNative(g.p, g.fxy, g.fz, true);
        ++i;
    }
    if ((int)(now - g_nextGlitchCheck) < 0) return;
    g_nextGlitchCheck = now + (g_inCutscene ? 150 : 1000);
    for (auto& g : g_glitched) {
        if (N::ENTITY::IS_ENTITY_DEAD(g.p)) continue;
        // Even sizes (giant / tiny) live in the ped's skeleton scale; putting the same value back is a no-op in the
        // game, so they are simply refreshed once a second in case a mission or the game reset them.
        if (g.scaled && !g.scaleSuspended && !g.flicker && std::fabs(g.xy - g.z) < 0.015f)
            R::setEntityScaleNative(g.p, g.xy, g.z, true);
    }
}

void tickHybrids(DWORD now) {
    if ((int)(now - g_nextHybridCheck) < 0) return;
    g_nextHybridCheck = now + (g_inCutscene ? 300 : 750);
    for (size_t i = 0; i < g_hybrids.size();) {
        Hybrid& h = g_hybrids[i];
        const bool hostOk = alive(h.host), riderOk = exists(h.rider);
        bool drop = !hostOk || !riderOk;
        if (!drop && !h.beastHead && N::PED::IS_PED_IN_ANY_VEHICLE(h.rider)) drop = true;   // centaur rider took a car
        if (drop) {
            if (riderOk) {
                N::ENTITY::DETACH_ENTITY(h.rider, true, true);
                if (h.riderIsOurs) retirePed(h.rider);
                else call(kBlockEvents, h.rider, false);
            }
            g_hybrids.erase(g_hybrids.begin() + (long)i);
            continue;
        }
        if (h.beastHead) {
            // Beast heads ride along everywhere; inside vehicles they are hidden instead of removed.
            const bool inV = N::PED::IS_PED_IN_ANY_VEHICLE(h.host);
            if (inV != h.riderHidden) { N::ENTITY::SET_ENTITY_VISIBLE(h.rider, !inV); h.riderHidden = inV; }
            if (!N::ENTITY::IS_ENTITY_ATTACHED(h.rider)) {
                attachBeastHead(h.rider, h.host, h.level);
                SL::event("MORPH", "beast head knocked off%s - re-attached", g_inCutscene ? " (cutscene)" : "");
            }
        } else if (!g_inCutscene && !N::ENTITY::IS_ENTITY_ATTACHED(h.rider)) {
            // Centaur: a cutscene may lift the person off; once it ends the animal walks back under them.
            N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(h.host, N::ENTITY::GET_ENTITY_COORDS(h.rider, true));
            attachCentaur(h.rider, h.host);
            SL::event("MORPH", "centaur re-joined after being split");
        }
        ++i;
    }
}

void tickSwapIntegrity(DWORD now) {
    // Stand-ins: the mission's character must stay invisible under its costume every frame (cutscenes reset it).
    for (const auto& r : g_swaps) {
        if (!r.standIn || !exists(r.orig)) continue;
        N::ENTITY::SET_ENTITY_ALPHA(r.orig, 0, false);
        N::ENTITY::SET_ENTITY_VISIBLE(r.orig, false);
    }
    if ((int)(now - g_nextIntegrity) < 0) return;
    g_nextIntegrity = now + (g_inCutscene ? 300 : 1000);
    for (size_t i = 0; i < g_swaps.size();) {
        SwapRecord& r = g_swaps[i];
        if (!exists(r.orig)) { g_swaps.erase(g_swaps.begin() + (long)i); continue; }   // the new character just carries on
        if (r.standIn) {
            if (!exists(r.repl)) {
                N::ENTITY::RESET_ENTITY_ALPHA(r.orig);
                N::ENTITY::SET_ENTITY_VISIBLE(r.orig, true);
                g_swaps.erase(g_swaps.begin() + (long)i);
                continue;
            }
            const bool inV = N::PED::IS_PED_IN_ANY_VEHICLE(r.orig);
            if (inV != r.replHiddenInVeh) { N::ENTITY::SET_ENTITY_VISIBLE(r.repl, !inV); r.replHiddenInVeh = inV; }
            if (!N::ENTITY::IS_ENTITY_ATTACHED(r.repl)) attachCostume(r.repl, r.orig);
            ++i;
            continue;
        }
        const Vec3 op = N::ENTITY::GET_ENTITY_COORDS(r.orig, true);
        if (op.z > -400.0f) {
            if (N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(r.orig)) {
                // A script pulled its character back (mission step or cutscene). The character goes back to work.
                g_hiddenOrig.erase(std::remove(g_hiddenOrig.begin(), g_hiddenOrig.end(), r.orig), g_hiddenOrig.end());
                N::ENTITY::FREEZE_ENTITY_POSITION(r.orig, false);
                N::ENTITY::SET_ENTITY_COLLISION(r.orig, true, false);
                N::ENTITY::SET_ENTITY_INVINCIBLE(r.orig, false);
                std::string why;
                if (r.srcHuman && exists(r.repl) && meshFromDonor(r.repl, r.orig, r.label, why)) {
                    // Human skin: the original takes the new body parts (same entity, so cutscenes keep it).
                    N::ENTITY::SET_ENTITY_VISIBLE(r.orig, true);
                    retirePed(r.repl);
                    SL::event("SKINSWAP", "mission took its character back%s - converted '%s' to a mesh swap", g_inCutscene ? " (cutscene)" : "", r.label.c_str());
                    g_swaps.erase(g_swaps.begin() + (long)i);
                    continue;
                }
                if (r.srcHuman && !why.empty()) SL::event("SKINSWAP", "mission took '%s' back, mesh swap not possible (%s) - worn as a costume", r.label.c_str(), why.c_str());
                if (exists(r.repl)) {
                    // Animal skin: the mission character stays invisible and wears the animal like a costume.
                    N::ENTITY::FREEZE_ENTITY_POSITION(r.repl, false);
                    N::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION(r.repl, false, false);
                    N::ENTITY::SET_ENTITY_VISIBLE(r.repl, true);
                    call(kBlockEvents, r.repl, true);
                    attachCostume(r.repl, r.orig);
                    N::ENTITY::SET_ENTITY_ALPHA(r.orig, 0, false);
                    N::ENTITY::SET_ENTITY_VISIBLE(r.orig, false);
                    r.standIn = true;
                    SL::event("SKINSWAP", "mission took its character back%s - '%s' is now worn as a costume", g_inCutscene ? " (cutscene)" : "", r.label.c_str());
                    ++i;
                    continue;
                }
                N::ENTITY::SET_ENTITY_VISIBLE(r.orig, true);
                g_swaps.erase(g_swaps.begin() + (long)i);
                continue;
            }
            hidePed(r.orig);
        }
        ++i;
    }
}

void tickMesh(DWORD now, Ped player) {
    // Donors: read their body parts once spawned, retire them, then stream the parts onto the target.
    for (size_t i = 0; i < g_meshPending.size();) {
        MeshPending& m = g_meshPending[i];
        if ((int)(now - m.due) < 0) { ++i; continue; }
        if (!alive(m.target) || !exists(m.src)) {
            retirePed(m.src);
            g_meshPending.erase(g_meshPending.begin() + (long)i);
            continue;
        }
        std::string why;
        if (meshFromDonor(m.src, m.target, m.label, why)) {
            pushToast("Fitting the " + m.label + " body...");
            if (KitJob* kj = kitJobFor(m.target)) {   // keep the donor (hidden) until its parts are on the target
                kj->donor = m.src;
                g_meshPending.erase(g_meshPending.begin() + (long)i);
                continue;
            }
        } else if (++m.tries < 3 && why.find("different body") == std::string::npos) {
            m.due = now + 1000;   // the donor's appearance may still be settling
            ++i;
            continue;
        } else {
            SL::event("SKINSWAP", "mesh swap '%s' not possible: %s", m.label.c_str(), why.c_str());
            pushToast("Mesh swap to " + m.label + " not possible: " + why);
        }
        retirePed(m.src);
        g_meshPending.erase(g_meshPending.begin() + (long)i);
    }

    tickKitJobs(now);

    if ((int)(now - g_nextLookCheck) < 0) return;
    g_nextLookCheck = now + (g_inCutscene ? 250 : 700);

    // Same character: if the game put its own parts back (cutscenes and mission outfits do), put ours back on.
    bool anySticky = false, anyLost = false;
    for (size_t i = 0; i < g_meshes.size();) {
        MeshRule& r = g_meshes[i];
        if (!exists(r.target)) {
            if (!r.sticky || r.temp) { g_meshes.erase(g_meshes.begin() + (long)i); continue; }
            anySticky = anyLost = true;
            ++i;
            continue;
        }
        if (r.sticky) anySticky = true;
        if (!r.active || N::ENTITY::IS_ENTITY_DEAD(r.target) || kitJobFor(r.target)) { ++i; continue; }
        bool lost = false;
        for (uint32_t a : r.anchors) if (!usesKit(r.target, a)) { lost = true; break; }
        if (lost && (int)(now - r.nextReapply) >= 0) {
            if (++r.reapplies > 40) {
                r.active = false;
                SL::event("SKINSWAP", "mesh '%s' keeps being reset by the game - stopped re-applying", r.label.c_str());
            } else {
                r.nextReapply = now + (g_inCutscene ? 1200 : 2500);
                r.active = false;
                startKitJob(r.target, r.kits, r.orig, KitPurpose::Keep, r.label);
                SL::event("SKINSWAP", "mesh '%s' was reset by the game%s - re-applying #%d", r.label.c_str(), g_inCutscene ? " (cutscene)" : "", r.reapplies);
            }
        }
        ++i;
    }
    bool anyMissionGlitch = false;
    for (const auto& g : g_glitched) if (g.mission && !g.temp) { anyMissionGlitch = true; break; }

    // Cutscenes can play a separate copy of a story character: every copy with the same model gets the same new
    // body or morphs, and is kept that way for the rest of the cutscene (not just once, the cutscene re-dresses it).
    if (g_inCutscene && (anySticky || anyMissionGlitch)) {
        struct CopyHit { Ped p; uint64_t model; bool mesh; size_t idx; };
        std::vector<CopyHit> hits;
        static ShviGuid buf[512];
        const int n = E::pools::getAllPeds(buf, 512);
        for (int i = 0; i < n && g_cutsceneDone.size() < 256; ++i) {
            Ped p(buf[i]);
            if (!exists(p) || std::find(g_cutsceneDone.begin(), g_cutsceneDone.end(), p) != g_cutsceneDone.end()) continue;
            const uint64_t model = N::ENTITY::GET_ENTITY_MODEL(p);
            bool done = false;
            for (size_t k = 0; k < g_meshes.size(); ++k) {
                const MeshRule& r = g_meshes[k];
                if (!r.sticky || r.temp || r.model != model || r.target == p || meshFor(p)) continue;
                hits.push_back({ p, model, true, k });
                done = true;
                break;
            }
            for (size_t k = 0; k < g_glitched.size(); ++k) {
                const Glitched& g = g_glitched[k];
                if (!g.mission || g.temp || g.model != model || g.p == p || glitchFor(p)) continue;
                hits.push_back({ p, model, false, k });
                done = true;
                break;
            }
            if (done) g_cutsceneDone.push_back(p);
        }
        for (const auto& h : hits) {
            if (h.mesh) {
                if (h.idx >= g_meshes.size() || g_meshes.size() >= kMaxMeshes) continue;
                const KitList kits = g_meshes[h.idx].kits;
                const std::string label = g_meshes[h.idx].label;
                KitList own;
                std::string why;
                if (!readKits(h.p, own, why)) own = g_meshes[h.idx].orig;
                MeshRule t;
                t.target = h.p;
                t.model = h.model;
                t.kits = kits;
                t.orig = own;
                t.temp = true;
                t.label = label;
                g_meshes.push_back(std::move(t));
                startKitJob(h.p, kits, own, KitPurpose::CutCopy, label);
                SL::event("SKINSWAP", "cutscene copy of '%s' found - fitting the new body", label.c_str());
            } else {
                if (h.idx >= g_glitched.size()) continue;
                Glitched c;
                c.p = h.p;
                c.model = h.model;
                c.mission = true;
                c.temp = true;
                c.flicker = g_glitched[h.idx].flicker;
                c.mode = g_glitched[h.idx].mode;
                if (!c.flicker) continue;                 // resizes are never put on cutscene copies
                g_glitched.push_back(std::move(c));
                SL::event("MORPH", "cutscene copy of a glitched character found - flicker kept on");
            }
        }
    }

    // Story characters that were deleted and re-created by a mission get their new body back on the new entity.
    if (!g_inCutscene && anyLost && (int)(now - g_nextReacquire) >= 0) {
        g_nextReacquire = now + 2000;
        static ShviGuid buf[512];
        const int n = E::pools::getAllPeds(buf, 512);
        for (auto& r : g_meshes) {
            if (!r.sticky || r.temp || exists(r.target)) continue;
            for (int i = 0; i < n; ++i) {
                Ped p(buf[i]);
                if (!alive(p) || N::ENTITY::GET_ENTITY_MODEL(p) != r.model || meshFor(p)) continue;
                if (p != player && !N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(p)) continue;
                r.target = p;
                r.active = false;
                startKitJob(p, r.kits, r.orig, KitPurpose::Keep, r.label);
                SL::event("SKINSWAP", "story character '%s' came back as a new entity - fitting the new body again", r.label.c_str());
                break;
            }
        }
    }
}

void tickMorphs(const ShadesState& s, Ped player, Vec3 pPos) {
    trackAim(player);
    const DWORD now = nowMs();

    const bool cut = cutscenePlaying();
    if (cut != g_inCutscene) {
        g_inCutscene = cut;
        g_cutsceneDone.clear();
        g_nextLookCheck = g_nextGlitchCheck = g_nextHybridCheck = g_nextIntegrity = now;   // react on the first frame
        if (!cut) {
            // Cutscene copies are only tracked while their cutscene plays.
            int dropped = 0;
            for (size_t i = 0; i < g_meshes.size();) {
                if (g_meshes[i].temp) { dropKitJobs(g_meshes[i].target); g_meshes.erase(g_meshes.begin() + (long)i); ++dropped; } else ++i;
            }
            for (size_t i = 0; i < g_glitched.size();) {
                if (g_glitched[i].temp) { g_glitched.erase(g_glitched.begin() + (long)i); ++dropped; } else ++i;
            }
            if (dropped) SL::event("WORLDAI", "stopped tracking %d cutscene copies", dropped);
        }
        SL::event("WORLDAI", "cutscene %s (%d swaps, %d meshes, %d hybrids, %d glitched live)", cut ? "started" : "ended",
                  (int)g_swaps.size(), (int)g_meshes.size(), (int)g_hybrids.size(), (int)g_glitched.size());
    }

    tickMesh(now, player);
    tickSwapIntegrity(now);
    tickHybrids(now);
    tickGlitch(now);

    // Glitch plague: the closest unglitched person glitches every 3 s (max 25 per switch-on).
    if (s.morphGlitchPlague != g_glitchPlagueWasOn) { g_glitchPlagueWasOn = s.morphGlitchPlague; g_glitchPlagueCount = 0; }
    if (FG_SCOPE(s.morphGlitchPlague); s.morphGlitchPlague && !g_inCutscene && (int)(now - g_nextGlitchPlague) >= 0) {
        g_nextGlitchPlague = now + 3000;
        if (g_glitchPlagueCount >= 25) {
            { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_state.morphGlitchPlague = false; }
            pushToast("Glitch Plague stopped after 25 people - switch it on again for more");
        } else {
            std::vector<Ped> nearList;
            collectNearby(player, pPos, 45.0f, 8, true, true, true, nearList);
            for (Ped p : nearList) {
                if (glitchFor(p)) continue;
                glitchPed(p, s.morphIntensity, false, 0);
                ++g_glitchPlagueCount;
                break;
            }
        }
    }

    // Animal plague: one nearby human turns into a random animal every 2.5 s (max kPlagueCap per switch-on)
    if (s.morphAnimalPlague != g_plagueWasOn) { g_plagueWasOn = s.morphAnimalPlague; g_plagueCount = 0; }
    if (FG_SCOPE(s.morphAnimalPlague); s.morphAnimalPlague && !g_inCutscene && (int)(now - g_nextPlague) >= 0) {
        g_nextPlague = now + 2500;
        if (g_plagueCount >= kPlagueCap) {
            { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_state.morphAnimalPlague = false; }
            pushToast("Animal Plague stopped after 30 people to keep the game stable - switch it on again for more");
        } else if (pendingCount() < 3) {
            std::vector<Ped> nearPeds;
            collectNearby(player, pPos, 45.0f, 1, true, true, true, nearPeds);
            uint64_t key = 0; std::string lbl;
            if (!nearPeds.empty() && pickSkin(s, 4, key, lbl) && queueJob(JobKind::Skin, nearPeds[0], player, key, lbl, false)) ++g_plagueCount;
        }
    }
}

bool handleMorphs(ActionId act, const ShadesState& s, Ped player, Vec3 pPos) {
    // Anything that spawns a character waits for the cutscene; Glitch Body (morphs only) works on cutscene actors.
    if (g_inCutscene && (act == ActionId::SkinSwapTarget || act == ActionId::MorphAnimalize ||
                         act == ActionId::MorphBeastHead || act == ActionId::MorphCentaur)) {
        pushToast("Wait for the cutscene to finish (swaps and morphs you already made stay on during it; Glitch Body works now)");
        return true;
    }
    switch (act) {
        case ActionId::SkinSwapTarget: {
            const int srcKind = std::clamp(s.skinSrcKind, 0, 4);
            const bool animalSrc = srcKind == 2 || srcKind == 4;
            // 1 = Mesh Swap (same character, new body parts), 2 = Replace Body (new character), 0 = not possible.
            // Body parts are built per body type, so a mesh swap needs the same type (male/female); animals have
            // their own skeletons and always use Replace Body.
            auto methodFor = [&](Ped t, uint64_t srcKey, bool& fellBack) -> int {
                fellBack = false;
                if (animalSrc || N::PED::GET_IS_ANIMAL(t)) return 2;
                if (s.skinMethodIdx == 2) return 2;
                const int bt = bodyTypeOfPed(t), bs = bodyTypeOfModel(srcKey);
                if (bt >= 0 && bs >= 0 && bt != bs) {
                    if (s.skinMethodIdx == 0 && t != player && !N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(t)) { fellBack = true; return 2; }
                    return 0;
                }
                return 1;
            };
            auto start = [&](Ped t, bool quiet) -> bool {
                uint64_t key = 0; std::string lbl;
                if (!pickSkin(s, -1, key, lbl)) { if (!quiet) pushToast("Model lists still loading - wait a second"); return false; }
                bool fellBack = false;
                const int method = methodFor(t, key, fellBack);
                if (method == 0) {
                    if (!quiet) pushToast("Can't mesh-swap to " + lbl + ": different body type (male and female parts are built for different skeletons). Use Swap Method: Replace Body");
                    return false;
                }
                if (method == 1) {
                    if (!meshNativesReady()) { if (!quiet) pushToast("Mesh Swap is not available in this game build - use Replace Body"); return false; }
                    const bool ok = queueJob(JobKind::Mesh, t, player, key, lbl, true);
                    if (!quiet) pushToast(ok ? "Loading the " + lbl + " body (same character, keeps their moves)..." : "Swap queue is full, wait a moment");
                    return ok;
                }
                if (fellBack && !quiet) pushToast(lbl + " has a different body type - replacing the whole character instead");
                if (t == player) {
                    // 2026-12-11: an animal (or other body type) can't be fitted onto the player's own skeleton - the
                    // bones don't match - so you become that character instead (Character Swap; Restore Original on the
                    // Player tab brings you back).
                    const bool ok = shades::features::charswap_econ::becomeModel(key, lbl, player);
                    if (!quiet) pushToast(ok ? "Becoming " + lbl + " (Player > Character Swap > Restore Original brings you back)"
                                             : "Couldn't find " + lbl + " in the loaded model list - wait a second and try again");
                    return ok;
                }
                if (!quiet && !confirmMission(t)) return false;
                const bool ok = queueJob(JobKind::Skin, t, player, key, lbl, !animalSrc);
                if (!quiet) pushToast(ok ? "Swapping their skin to " + lbl + "..." : "Swap queue is full, wait a moment");
                return ok;
            };
            if (s.skinTargetIdx == 2) {
                if (isPending(player)) { pushToast("Your last swap is still loading"); return true; }
                start(player, false);
            } else if (s.skinTargetIdx == 0) {
                Ped t = pickTarget(player, pPos, 30.0f, false, false);
                if (!t.valid()) { pushToast("Aim at someone or stand near them first"); return true; }
                start(t, false);
            } else {
                std::vector<Ped> list;
                collectNearby(player, pPos, 25.0f, 8, false, false, true, list);
                int q = 0;
                for (Ped t : list) if (start(t, true)) ++q;
                pushToast(q ? "Swapping " + std::to_string(q) + " nearby characters" : "Nobody nearby to swap (story characters are skipped here)");
            }
            return true;
        }
        case ActionId::SkinSwapUndoLast: {
            // Newest first, across body swaps and mesh swaps.
            int bestSwap = -1, bestMesh = -1;
            uint32_t bestSeq = 0;
            for (int i = 0; i < (int)g_swaps.size(); ++i) if (g_swaps[i].seq >= bestSeq) { bestSeq = g_swaps[i].seq; bestSwap = i; bestMesh = -1; }
            for (int i = 0; i < (int)g_meshes.size(); ++i)
                if (!g_meshes[i].temp && g_meshes[i].seq >= bestSeq) { bestSeq = g_meshes[i].seq; bestMesh = i; bestSwap = -1; }
            if (bestMesh >= 0) {
                MeshRule r = g_meshes[bestMesh];
                g_meshes.erase(g_meshes.begin() + bestMesh);
                dropKitJobs(r.target);
                if (!alive(r.target)) { pushToast("That character is gone"); return true; }
                startKitJob(r.target, r.orig, addedBy(r.kits, r.orig), KitPurpose::Undo, r.label);
                pushToast(r.target == player ? "Putting your own body back..." : "Putting their own body back...");
                return true;
            }
            if (bestSwap >= 0) {
                SwapRecord r = g_swaps[bestSwap];
                g_swaps.erase(g_swaps.begin() + bestSwap);
                if (!exists(r.orig)) { pushToast("That character is gone"); return true; }
                if (r.standIn) {
                    retirePed(r.repl);
                    N::ENTITY::RESET_ENTITY_ALPHA(r.orig);
                    N::ENTITY::SET_ENTITY_VISIBLE(r.orig, true);
                    pushToast("Took the costume off the story character");
                    return true;
                }
                const bool replOk = exists(r.repl);
                Vec3 at = replOk ? N::ENTITY::GET_ENTITY_COORDS(r.repl, true) : pPos;
                float hdg = replOk ? N::ENTITY::GET_ENTITY_HEADING(r.repl) : 0.0f;
                Vehicle v{}; int seat = -2;
                if (replOk && N::PED::IS_PED_IN_ANY_VEHICLE(r.repl)) {
                    v = N::PED::GET_VEHICLE_PED_IS_USING(r.repl);
                    for (int st = -1; st < 10 && v.valid(); ++st) if (N::VEHICLE::GET_PED_IN_VEHICLE_SEAT(v, st) == r.repl) { seat = st; break; }
                }
                retirePed(r.repl);
                unhidePed(r.orig, at, hdg);
                if (seat > -2 && vehicleSafeToSeat(v)) N::PED::SET_PED_INTO_VEHICLE(r.orig, v, seat);
                pushToast("Brought the original character back");
                return true;
            }
            pushToast("Nothing to undo");
            return true;
        }
        case ActionId::MorphAnimalize: {
            Ped t = pickTarget(player, pPos, 30.0f, true, false);
            if (!t.valid()) { pushToast("Aim at a person or stand near one"); return true; }
            if (!confirmMission(t)) return true;
            uint64_t key = 0; std::string lbl;
            if (!pickSkin(s, s.skinSrcKind == 2 ? 2 : 4, key, lbl)) { pushToast("Animal list still loading"); return true; }
            pushToast(queueJob(JobKind::Skin, t, player, key, lbl, false) ? "Turning them into " + lbl + "..." : "Swap queue is full");
            return true;
        }
        case ActionId::MorphBeastHead: {
            Ped t = pickTarget(player, pPos, 40.0f, true, true);
            if (!t.valid()) { pushToast("No one to target - look at a person on foot (centre of the screen) or aim at them"); return true; }
            uint64_t key = 0; std::string lbl;
            if (!pickSkin(s, s.skinSrcKind == 2 ? 2 : 4, key, lbl)) { pushToast("Animal list still loading"); return true; }
            pushToast(queueJob(JobKind::BeastHead, t, player, key, lbl, false) ? "Growing a " + lbl + " head..." : "Queue is full");
            return true;
        }
        case ActionId::MorphCentaur: {
            Ped t = pickTarget(player, pPos, 40.0f, true, true);
            if (!t.valid()) { pushToast("No one to target - look at a person on foot (centre of the screen) or aim at them"); return true; }
            uint64_t key = 0; std::string lbl;
            bool got = s.skinSrcKind == 2 ? pickSkin(s, 2, key, lbl) : pickBigAnimal(s, key, lbl);
            if (!got) { pushToast("Animal list still loading"); return true; }
            pushToast(queueJob(JobKind::Centaur, t, player, key, lbl, false) ? "Fusing them onto a " + lbl + "..." : "Queue is full");
            return true;
        }
        case ActionId::MorphGlitch: {
            std::vector<Ped> list;
            bool storyOnly = false;
            // In a cutscene the actors are usually scripted/seated and nobody can aim, so take the people around
            // the scene and only warp their face/body morphs (no resize).
            const bool cut = g_inCutscene;
            if (s.skinTargetIdx != 1) {
                Ped t = pickTarget(player, pPos, cut ? 40.0f : 30.0f, true, !cut);
                if (t.valid()) { list.push_back(t); storyOnly = N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(t); }
            } else {
                collectNearby(player, pPos, cut ? 40.0f : 50.0f, 12, true, !cut, !cut, list);
            }
            for (Ped p : list) glitchPed(p, s.morphIntensity, cut, 0);
            if (cut && !list.empty()) SL::event("MORPH", "glitched %d cutscene actors (morphs only, kept on every 150 ms)", (int)list.size());
            pushToast(list.empty() ? (cut ? "No one near the cutscene" : "No one to glitch - look at a person or aim at them, then press again")
                      : cut ? "Glitched " + std::to_string(list.size()) + " cutscene actors (face and body warp, kept on through the scene)"
                      : storyOnly ? "Story character glitched (face and body warp only, so their missions and cutscenes stay safe)"
                                  : "Glitched " + std::to_string(list.size()) + " bodies");
            return true;
        }
        case ActionId::MorphWarp: {
            if (g_inCutscene) { pushToast("Body warps wait until the cutscene ends"); return true; }
            const int mode = std::clamp(s.morphWarpIdx, 0, 5) + 1;
            std::vector<Ped> list;
            if (s.skinTargetIdx != 1) {
                Ped t = pickTarget(player, pPos, 40.0f, true, true);
                if (t.valid()) list.push_back(t);
            } else {
                collectNearby(player, pPos, 50.0f, 12, true, true, true, list);
            }
            int done = 0, story = 0;
            for (Ped p : list) {
                if (N::ENTITY::IS_ENTITY_A_MISSION_ENTITY(p)) { ++story; continue; }
                glitchPed(p, s.morphIntensity, false, mode);
                ++done;
            }
            static const char* kNames[] = { "", "giants", "tiny", "stretched", "squashed", "pancakes", "randomly warped" };
            pushToast(done > 0 ? std::to_string(done) + (done == 1 ? " person is now " : " people are now ") + kNames[mode]
                      : story > 0 ? "That's a story character - body warps skip them so their missions keep working (Glitch Body works on them)"
                      : s.skinTargetIdx == 1 ? "No one on foot within 50 m (story characters are skipped)"
                                             : "No one to warp - look at a person (centre of the screen) or aim at them, then press again");
            return true;
        }
        case ActionId::MorphTotem: {
            Ped t = pickTarget(player, pPos, 40.0f, true, true);
            if (!t.valid()) { pushToast("No one to target - look at a person on foot (centre of the screen) or aim at them"); return true; }
            int queued = 0;
            for (int k = 0; k < 3; ++k) {
                uint64_t key = 0; std::string lbl;
                if (!pickSkin(s, 4, key, lbl)) break;
                if (queueJob(JobKind::BeastHead, t, player, key, lbl, false)) ++queued;
            }
            pushToast(queued ? "Stacking " + std::to_string(queued) + " animals on their head..." : "Animal list still loading or queue full");
            return true;
        }
        case ActionId::MorphRestore: {
            int n = 0;
            for (const auto& g : g_glitched) { unglitch(g); ++n; }
            g_glitched.clear();
            for (const auto& h : g_hybrids) {
                if (!exists(h.rider)) continue;
                N::ENTITY::DETACH_ENTITY(h.rider, true, true);
                N::ENTITY::SET_ENTITY_COLLISION(h.rider, true, false);
                N::PED::SET_PED_CAN_RAGDOLL(h.rider, true);
                if (h.riderIsOurs) retirePed(h.rider); else call(kBlockEvents, h.rider, false);
                ++n;
            }
            g_hybrids.clear();
            pushToast("Restored " + std::to_string(n) + " morphed characters (swapped skins and looks stay - use Undo for those)");
            return true;
        }
        default:
            return false;
    }
}

} // namespace

void tick(ShadesState& s, HudSnapshot& snap, Ped player, Vehicle veh, bool inVeh, Vec3 pPos) {
    if (g_rng == 0x9E3779B9u) g_rng ^= GetTickCount() | 1u;
    if (!player.valid()) return;
    tickVehicleAi(s, player, veh, inVeh, pPos);
    tickMorphs(s, player, pPos);
    int meshes = 0;
    for (const auto& r : g_meshes) if (!r.temp) ++meshes;
    std::snprintf(snap.worldAiStatus, sizeof(snap.worldAiStatus), "%d anchored | %d swaps | %d meshes | %d hybrids | %d glitched%s",
        (int)g_anchored.size() + (g_myAnchoredVeh.valid() ? 1 : 0), (int)g_swaps.size(), meshes, (int)g_hybrids.size(),
        (int)g_glitched.size(), pendingCount() ? " | loading..." : "");
}

bool handleAction(ActionId act, ShadesState& s, Ped player, Vehicle veh, bool inVeh, Vec3 pPos) {
    if (handleVehicleAi(act, s, player, veh, inVeh, pPos)) return true;
    return handleMorphs(act, s, player, pPos);
}

void shutdownRestore() {
    spawner::cancelQueuedByCallback(&onSkinSpawned);
    for (auto& j : g_jobs) j.used = false;
    for (const auto& m : g_meshPending) retirePed(m.src);
    g_meshPending.clear();
    for (const auto& j : g_kitJobs) if (j.donor.valid()) retirePed(j.donor);
    g_kitJobs.clear();
    for (const auto& r : g_meshes) if (!r.temp) restoreMeshNow(r);   // everyone gets their own body back
    g_meshes.clear();
    for (const auto& r : g_swaps) {
        if (!r.standIn) continue;
        retirePed(r.repl);
        if (exists(r.orig)) { N::ENTITY::RESET_ENTITY_ALPHA(r.orig); N::ENTITY::SET_ENTITY_VISIBLE(r.orig, true); }
    }
    g_swaps.erase(std::remove_if(g_swaps.begin(), g_swaps.end(), [](const SwapRecord& r) { return r.standIn; }), g_swaps.end());
    releaseMyAnchor();
    for (const auto& a : g_anchored) anchorVehicle(a.v, false);
    g_anchored.clear();
    for (const auto& h : g_hybrids) {
        if (!exists(h.rider)) continue;
        N::ENTITY::DETACH_ENTITY(h.rider, true, true);
        if (h.riderIsOurs) retirePed(h.rider);
        else call(kBlockEvents, h.rider, false);
    }
    g_hybrids.clear();
    for (const auto& g : g_glitched) unglitch(g);
    g_glitched.clear();
    g_cutsceneDone.clear();
}

} // namespace shades::features::world_ai
