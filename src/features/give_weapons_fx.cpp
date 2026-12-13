#include "features/give_weapons_fx.h"

#include "data/extra_natives.h"
#include "data/give_weapons_table.h"
#include "engine/feature_guard.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "engine/sig_scan.h"
#include "natives.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

using namespace shvi;
namespace N  = shvi::natives;
namespace SE = shades::engine;
namespace SL = shades::engine::scene_log;
namespace D  = shades::data;

namespace shades::features::give_weapons {

// =====================================================================================================================
// How GTA VI gives a weapon (2026-12-10, disassembly of the game image pe-stamp 0x6AF783D4 + rage.tools data)
//
// * Weapons are store ITEMS. GET_CURRENT_PED_WEAPON reports item hashes (ShadesSession.log: 0x298D4E30 = "Duke 556",
//   0x5595784F = "Unarmed" in items.json), and HAS_PED_GOT_WEAPON / SET_CURRENT_PED_WEAPON take the same hashes.
//   The WEAPON_* type hashes (weapons.json) are weapon-info keys; giving those does nothing for store guns.
// * The scripts' give is _GIVE_WEAPON_TO_PED_WITH_OPTIONS (0xF6B90B9A3B4F8493, handler 0x4A87F20, 231 script calls).
//   It takes (Ped, 48-byte options, cancel token, task type) and returns a script Task. The options parser
//   (0x192DA80) reads: +0x10 item hash, +0x14 alternative key, +0x18 ammo mode, +0x1C ammo count, +0x20 / +0x24 / +0x2C
//   passed through (+0x24 = add reason), +0x28 equip mode. The task type is an index into the calling script's own
//   type table, which a ScriptHookVI caller does not have, so Shades does not call the native; it makes the same inner
//   call the native makes (0x192D2A0):
//       ped = 0x526E340(&guid)                  (GUID -> CPed, type-checked)
//       inv = 0x4DD470(ped->+0x9C)              (entity id -> inventory)
//       0x2EE4C60(inv + 0x190, &txId, &request, &callbacks)
//       txId == *(image + 0xAB3CD80)  -> refused
//   The add path (validator 0x2EE4920) looks the gun up by request+0x60 (a separate key table at 0xAAE38B8, used
//   for things like animal attacks) or, when that is 0, by request+0x64 through the item database (0x81790).
//   The old direct give wrote the hash at +0x60, so every store gun was "refused". Here it goes to +0x64.
// * Ammo is per ammo ITEM (items.json category "ammo"): SET_PED_AMMO_BY_TYPE(ped, ammoItem, count, reason).
// * Remove all = the game's own 0x4AA54E0(CPed*) (what REMOVE_ALL_PED_WEAPONS reaches: removes the weapon pathset
//   0x26A8A803 with reason "Default").
// =====================================================================================================================

namespace {

constexpr uint32_t kUnarmed      = 0x5595784Fu;
constexpr uint32_t kReasonPickup = 0xBC9403C8u;   // joaat("Pickup"): the reason the game's weapon pickups use
constexpr uint32_t kReasonAmmo   = 0x694CF143u;   // SET_PED_AMMO_BY_TYPE default reason (SDK)

constexpr uintptr_t kRvaResolvePed   = 0x0526E340;
constexpr uintptr_t kRvaPedInventory = 0x004DD470;
constexpr uintptr_t kRvaAddWeapon    = 0x02EE4C60;
constexpr uintptr_t kRvaInvalidTx    = 0x0AB3CD80;
constexpr uintptr_t kRvaRemoveAll    = 0x04AA54E0;

// ---- Carry limits (2026-12-11, disassembly of the capacity check 0x1614B50) --------------------------------------
// The validator 0x2EE4920 asks 0x1614B50(inv+0x190, itemDef, ...) whether there is room. That check reads the item's
// carry class ([[def+0x28]+0x10]+0x30 = 1, 2 or 3), counts what the inventory already holds of that class
// (0xD52A40) and compares it with a limit stored IN the inventory object:
//     class 3 -> [inv+0x190+0x234]   class 2 -> [inv+0x190+0x238]   class 1 -> [inv+0x190+0x244]
// The old "ignore carry limit" set request+0x81, which only skips this check at request time: the inventory still
// re-checked when the add was committed, so the gun was "accepted" and then silently dropped (log 23:58, Hawk &
// Little). Now the limits themselves are raised while the option is on and put back when it is switched off.
constexpr uintptr_t kRvaItemDef     = 0x00081790;   // item hash -> item definition (pure lookup)
constexpr uintptr_t kInvLimitOff[3] = { 0x190 + 0x244, 0x190 + 0x238, 0x190 + 0x234 };   // class 1, 2, 3
constexpr int       kRaisedLimit    = 60;

constexpr uint64_t kNatCutscenePlaying = 0x5729033625EDA6F2ull;   // _IS_CUTSCENE_PLAYING()
constexpr uint64_t kNatAmmoTypeFromWep = 0xCD94608B80152C74ull;   // GET_PED_AMMO_TYPE_FROM_WEAPON(Ped, Hash) -> Hash
constexpr uint64_t kNatAmmoByType      = 0xAA86B93EC62DDFCEull;   // GET_PED_AMMO_BY_TYPE(Ped, Hash) -> int

// ---- Build check: the engine calls are only made when this exact game build is running --------------------------
struct CodeCheck { uintptr_t rva; uint8_t bytes[16]; size_t len; };
constexpr CodeCheck kChecks[] = {
    // call sites inside the native's give (0x192D2A0): resolve ped, inventory, add weapon, invalid-tx compare
    { 0x0192D2D4, { 0xE8, 0x67, 0x10, 0x94, 0x03 }, 5 },
    { 0x0192D2E8, { 0xE8, 0x83, 0x01, 0xBB, 0xFE }, 5 },
    { 0x0192D31D, { 0xE8, 0x3E, 0x79, 0x5B, 0x01 }, 5 },
    { 0x0192D324, { 0x3B, 0x1D, 0x56, 0xFA, 0x20, 0x09 }, 6 },
    // the functions themselves
    { kRvaResolvePed,   { 0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48 }, 16 },
    { kRvaPedInventory, { 0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B }, 16 },
    { kRvaAddWeapon,    { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0xD8 }, 16 },
    { kRvaRemoveAll,    { 0x56, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x85, 0xC9, 0x74, 0x3D, 0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00 }, 16 },
};

int g_buildOk = -1;   // -1 not checked, 0 different build, 1 ok

bool buildMatches() {
    if (g_buildOk >= 0) return g_buildOk == 1;
    const uintptr_t base = SE::mainModule().base;
    bool ok = base != 0;
    for (const auto& c : kChecks) {
        if (!ok) break;
        uint8_t buf[16]{};
        ok = SE::safeReadBytes(base + c.rva, buf, c.len) && std::memcmp(buf, c.bytes, c.len) == 0;
        if (!ok) SL::event("GIVEWPN", "game code at +0x%llX differs from the researched build - engine give disabled",
                           static_cast<unsigned long long>(c.rva));
    }
    g_buildOk = ok ? 1 : 0;
    return ok;
}

// ---- The engine calls (SEH-guarded, plain data only) ------------------------------------------------------------
enum AddResult : int { kAddOk = 0, kAddNoPed = 1, kAddNoInventory = 2, kAddRefused = 3, kAddFault = 4 };

struct alignas(16) AddRequest   { uint8_t b[0xC0]; };
struct alignas(16) AddCallbacks { uint8_t b[0x80]; };

int sehAddWeapon(uintptr_t base, uint64_t lo, uint64_t hi, uint32_t item, int ammo, bool skipCapacity) {
    __try {
        alignas(16) uint64_t guid[2] = { lo, hi };
        void* ped = reinterpret_cast<void* (*)(void*)>(base + kRvaResolvePed)(guid);
        if (!ped) return kAddNoPed;
        const uint32_t entityId = *reinterpret_cast<const uint32_t*>(static_cast<uint8_t*>(ped) + 0x9C);
        void* inv = reinterpret_cast<void* (*)(uint32_t)>(base + kRvaPedInventory)(entityId);
        if (!inv) return kAddNoInventory;

        AddRequest req;
        std::memset(&req, 0, sizeof(req));
        // Request-time capacity skip (+0x81) is no longer used: the commit re-checks and silently drops the gun.
        // Ignore Carry Limit raises the inventory's own limits instead (raiseCarryLimits).
        (void)skipCapacity;
        req.b[0x28] = 1;                                                  // native equip mode 0
        *reinterpret_cast<int32_t*>(req.b + 0x2C) = 1;
        *reinterpret_cast<uint32_t*>(req.b + 0x64) = item;               // store item hash
        *reinterpret_cast<uint32_t*>(req.b + 0x70) = kReasonPickup;      // add reason
        *reinterpret_cast<int32_t*>(req.b + 0x74)  = ammo;               // ammo that comes with it
        *reinterpret_cast<uint32_t*>(req.b + 0x78) = 0xA1212100u;        // the native's default

        AddCallbacks cb;
        std::memset(&cb, 0, sizeof(cb));
        const uint32_t invalid = *reinterpret_cast<const uint32_t*>(base + kRvaInvalidTx);
        uint32_t tx = invalid;
        reinterpret_cast<void (*)(void*, uint32_t*, void*, void*)>(base + kRvaAddWeapon)(
            static_cast<uint8_t*>(inv) + 0x190, &tx, &req, &cb);
        return (tx != invalid) ? kAddOk : kAddRefused;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kAddFault;
    }
}

// Reads (and optionally writes) the three carry limits of a ped's inventory. Returns the inventory pointer or 0.
uintptr_t sehInvLimits(uintptr_t base, uint64_t lo, uint64_t hi, int out[3], const int* write) {
    __try {
        alignas(16) uint64_t guid[2] = { lo, hi };
        void* ped = reinterpret_cast<void* (*)(void*)>(base + kRvaResolvePed)(guid);
        if (!ped) return 0;
        const uint32_t entityId = *reinterpret_cast<const uint32_t*>(static_cast<uint8_t*>(ped) + 0x9C);
        auto* inv = static_cast<uint8_t*>(reinterpret_cast<void* (*)(uint32_t)>(base + kRvaPedInventory)(entityId));
        if (!inv) return 0;
        for (int i = 0; i < 3; ++i) {
            int32_t* f = reinterpret_cast<int32_t*>(inv + kInvLimitOff[i]);
            out[i] = *f;
            if (write) *f = write[i];
        }
        return reinterpret_cast<uintptr_t>(inv);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Carry class of an item (1/2/3, 0 = no class = never limited, -1 = unknown item / fault).
int sehItemClass(uintptr_t base, uint32_t item) {
    __try {
        auto* def = static_cast<uint8_t*>(reinterpret_cast<void* (*)(uint32_t)>(base + kRvaItemDef)(item));
        if (!def) return -1;
        auto* p = *reinterpret_cast<uint8_t**>(def + 0x28);
        if (!p) return 0;
        auto* q = *reinterpret_cast<uint8_t**>(p + 0x10);
        if (!q) return 0;
        return *reinterpret_cast<int32_t*>(q + 0x30);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool sehRemoveAll(uintptr_t base, uint64_t lo, uint64_t hi) {
    __try {
        alignas(16) uint64_t guid[2] = { lo, hi };
        void* ped = reinterpret_cast<void* (*)(void*)>(base + kRvaResolvePed)(guid);
        if (!ped) return false;
        reinterpret_cast<void (*)(void*)>(base + kRvaRemoveAll)(ped);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* addResultText(int r) {
    switch (r) {
        case kAddOk:          return "accepted";
        case kAddNoPed:       return "no ped behind the handle";
        case kAddNoInventory: return "ped has no inventory";
        case kAddRefused:     return "refused by the inventory (carry limit or not allowed here)";
        case kAddFault:       return "faulted (caught)";
        default:              return "?";
    }
}

int addWeapon(Ped player, uint32_t item, int ammo, bool skipCapacity) {
    if (!buildMatches()) return kAddFault;
    return sehAddWeapon(SE::mainModule().base, player.lo, player.hi, item, ammo, skipCapacity);
}

int g_limitsBuildOk = -1;
bool limitsBuildMatches() {
    if (g_limitsBuildOk >= 0) return g_limitsBuildOk == 1;
    struct C { uintptr_t rva; uint8_t b[16]; size_t n; };
    static constexpr C kC[] = {
        { 0x01614BF8, { 0x2B, 0xBE, 0x34, 0x02, 0x00, 0x00 }, 6 },   // sub edi,[rsi+0x234]  (class 3)
        { 0x01614C39, { 0x2B, 0xBE, 0x38, 0x02, 0x00, 0x00 }, 6 },   // sub edi,[rsi+0x238]  (class 2)
        { 0x01614CD4, { 0x2B, 0xBE, 0x44, 0x02, 0x00, 0x00 }, 6 },   // sub edi,[rsi+0x244]  (class 1)
        { 0x01614BC0, { 0x49, 0x8B, 0x46, 0x10, 0xBF, 0xFF, 0xFF, 0xFF, 0xFF, 0x8B, 0x40, 0x30 }, 12 },
        { kRvaItemDef, { 0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x85, 0xC9 }, 15 },
    };
    const uintptr_t base = SE::mainModule().base;
    bool ok = base != 0 && buildMatches();
    for (const auto& c : kC) {
        if (!ok) break;
        uint8_t buf[16]{};
        ok = SE::safeReadBytes(base + c.rva, buf, c.n) && std::memcmp(buf, c.b, c.n) == 0;
    }
    g_limitsBuildOk = ok ? 1 : 0;
    if (!ok) SL::event("GIVEWPN", "carry-limit code differs from the researched build - Ignore Carry Limit can't raise limits");
    return ok;
}

uintptr_t g_raisedInv = 0;       // inventory whose limits we raised
int       g_origLimits[3] = {};

// Raises the carry limits (once per inventory). Returns true when the limits are raised now.
bool raiseCarryLimits(Ped player) {
    if (!limitsBuildMatches()) return false;
    const uintptr_t base = SE::mainModule().base;
    int cur[3]{};
    const uintptr_t inv = sehInvLimits(base, player.lo, player.hi, cur, nullptr);
    if (!inv) return false;
    if (inv == g_raisedInv && cur[0] >= kRaisedLimit && cur[1] >= kRaisedLimit && cur[2] >= kRaisedLimit) return true;
    for (int i = 0; i < 3; ++i) {
        if (cur[i] < 0 || cur[i] > 1000) {   // not what we expect there: leave the memory alone
            SL::event("GIVEWPN", "carry limits look wrong (%d / %d / %d) - not touched", cur[0], cur[1], cur[2]);
            return false;
        }
    }
    if (inv != g_raisedInv) { for (int i = 0; i < 3; ++i) g_origLimits[i] = cur[i]; g_raisedInv = inv; }
    int want[3];
    for (int i = 0; i < 3; ++i) want[i] = std::max(cur[i], kRaisedLimit);
    int dummy[3]{};
    const bool ok = sehInvLimits(base, player.lo, player.hi, dummy, want) == inv;
    SL::event("GIVEWPN", "carry limits raised: class1 %d->%d, class2 %d->%d, class3 %d->%d",
              cur[0], want[0], cur[1], want[1], cur[2], want[2]);
    return ok;
}

void restoreCarryLimits(Ped player) {
    if (!g_raisedInv) return;
    const uintptr_t base = SE::mainModule().base;
    int cur[3]{};
    const uintptr_t inv = (player.valid() && base) ? sehInvLimits(base, player.lo, player.hi, cur, nullptr) : 0;
    if (inv == g_raisedInv) {
        int dummy[3]{};
        sehInvLimits(base, player.lo, player.hi, dummy, g_origLimits);
        SL::event("GIVEWPN", "carry limits put back to %d / %d / %d", g_origLimits[0], g_origLimits[1], g_origLimits[2]);
    }
    g_raisedInv = 0;
}

// What the log says when the inventory refuses: carry class and current limits (for the next round of research).
void logRefusalDetail(Ped player, uint32_t item) {
    if (!limitsBuildMatches()) return;
    const uintptr_t base = SE::mainModule().base;
    int lim[3]{};
    const int cls = sehItemClass(base, item);
    sehInvLimits(base, player.lo, player.hi, lim, nullptr);
    SL::event("GIVEWPN", "  refused item 0x%08X: carry class %d, limits class1 %d / class2 %d / class3 %d%s", item, cls,
              lim[0], lim[1], lim[2],
              (cls >= 1 && cls <= 3 && lim[cls - 1] >= kRaisedLimit) ? " - limit was NOT the reason (other inventory rule)" : "");
}

// ---- Table helpers -------------------------------------------------------------------------------------------------
const D::GiveWeaponEntry* entryForItem(uint32_t item) {
    for (const auto& e : D::kGiveWeapons) if (e.item == item) return &e;
    return nullptr;
}

bool owns(Ped p, uint32_t item) { return item && N::WEAPON::HAS_PED_GOT_WEAPON(p, item, 0, false); }

uint32_t heldItem(Ped p) {
    Hash h = 0u;
    N::WEAPON::GET_CURRENT_PED_WEAPON(p, &h);
    return h;
}

int countOwned(Ped p) {
    int n = 0;
    for (const auto& e : D::kGiveWeapons) if (owns(p, e.item)) ++n;
    return n;
}

bool isBigAmmo(uint8_t category) { return category == 6 || category == 7; }   // launchers & throwables

// Ammo for one gun: the table's ammo item, plus whatever the game says the gun uses (logged, so the table can be checked).
void giveAmmoFor(Ped p, const D::GiveWeaponEntry& e, int amount) {
    if (amount <= 0) return;
    const int n = isBigAmmo(e.category) ? std::min(amount, 25) : amount;
    uint32_t gameAmmo = 0;
    if (shviIsNativeAvailable(kNatAmmoTypeFromWep))
        gameAmmo = static_cast<uint32_t>(shvi::invoke<int>(kNatAmmoTypeFromWep, p, static_cast<int>(e.item)));
    SE::ScriptCtxGuard ctx;
    if (e.ammo) N::WEAPON::SET_PED_AMMO_BY_TYPE(p, e.ammo, n, kReasonAmmo);
    if (gameAmmo && gameAmmo != e.ammo) {
        N::WEAPON::SET_PED_AMMO_BY_TYPE(p, gameAmmo, n, kReasonAmmo);
        SL::event("GIVEWPN", "'%s': game ammo type 0x%08X differs from table 0x%08X", e.name, gameAmmo, e.ammo);
    }
}

void equip(Ped p, uint32_t item) {
    N::WEAPON::SET_CURRENT_PED_WEAPON(p, item, true, 0, false, false, 4);
}

// ---- Busy / transition check ---------------------------------------------------------------------------------------
// _IS_CUTSCENE_PLAYING faults inside the game while a load or scene transition is still setting up (world_ai note,
// ShadesScene.log 2026-12-10 14:23:27), so it is only asked once the game has been settled for 2 s, 4 times a second.
bool  g_transition = false;
bool  g_cutscene = false;
DWORD g_settledSince = 0, g_nextCutsceneAsk = 0;

bool inTransitionNow() {
    return N::WORLD::GET_IS_LOADING_SCREEN_ACTIVE() || N::STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS()
        || N::CAMERA::IS_SCREEN_FADED_OUT();
}

void updateBusyState() {
    const DWORD t = GetTickCount();
    if ((int)(t - g_nextCutsceneAsk) < 0) return;
    g_nextCutsceneAsk = t + 250;
    g_transition = inTransitionNow();
    if (g_transition) { g_settledSince = 0; return; }
    if (g_settledSince == 0) { g_settledSince = t; return; }
    if (t - g_settledSince < 2000) return;
    if (shviIsNativeAvailable(kNatCutscenePlaying)) g_cutscene = shvi::invoke<bool>(kNatCutscenePlaying);
}

const char* busyReason(Ped player) {
    if (!player.valid() || !N::ENTITY::DOES_ENTITY_EXIST(player)) return "Your character isn't ready yet";
    if (N::ENTITY::IS_ENTITY_DEAD(player)) return "Can't change weapons while you're dead";
    if (g_transition || inTransitionNow() || g_settledSince == 0) return "Wait until loading / the fade is over";
    if (g_cutscene) return "Not during a cutscene";
    return nullptr;
}

// ---- Menu lists ----------------------------------------------------------------------------------------------------
std::vector<int> g_filtered;   // table indices in the chosen category
int g_curCategory = -1;

std::vector<std::string> buildCategoryLabels() {
    std::vector<std::string> v;
    v.push_back("All Weapons (" + std::to_string(D::kGiveWeaponCount) + ")");
    for (int c = 0; c < D::kGiveWeaponCategoryCount; ++c) {
        int n = 0;
        for (const auto& e : D::kGiveWeapons) if (e.category == c) ++n;
        v.push_back(std::string(D::kGiveWeaponCategoryNames[c]) + " (" + std::to_string(n) + ")");
    }
    return v;
}

std::vector<int> filterFor(int cat) {
    std::vector<int> idx;
    for (int i = 0; i < D::kGiveWeaponCount; ++i)
        if (cat <= 0 || D::kGiveWeapons[i].category == cat - 1) idx.push_back(i);
    return idx;
}

std::vector<std::string> labelsFor(int cat, const std::vector<int>& idx) {
    std::vector<std::string> v;
    for (int i : idx) {
        const auto& e = D::kGiveWeapons[i];
        if (cat <= 0) v.push_back(std::string(e.name) + " (" + D::kGiveWeaponCategoryNames[e.category] + ")");
        else          v.push_back(e.name);
    }
    if (v.empty()) v.push_back("(nothing in this category)");
    return v;
}

void rebuildFilter(ShadesState& s) {
    const int cat = std::clamp(s.gwCategoryIdx, 0, D::kGiveWeaponCategoryCount);
    g_filtered = filterFor(cat);
    auto labels = labelsFor(cat, g_filtered);
    if (s.gwWeaponIdx >= static_cast<int>(labels.size()) || s.gwWeaponIdx < 0) s.gwWeaponIdx = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_weaponLabels = std::move(labels);
    }
    g_curCategory = s.gwCategoryIdx;
}

const D::GiveWeaponEntry* selectedEntry(const ShadesState& s) {
    if (g_filtered.empty()) return nullptr;
    return &D::kGiveWeapons[g_filtered[std::clamp(s.gwWeaponIdx, 0, static_cast<int>(g_filtered.size()) - 1)]];
}

// ---- Jobs (inventory adds land a few frames later, so every action is checked over the next ticks) -----------------
enum class JobKind { None, Give, GiveMany, Drop, RemoveHeld, RemoveAll, MaxAmmo };

struct Job {
    JobKind kind = JobKind::None;
    int stage = 0, ticks = 0;
    std::vector<int> queue;      // table indices still to send (GiveMany)
    size_t next = 0;
    std::vector<int> sent;       // add accepted, waiting to show up
    std::vector<int> refused;    // add refused right away
    int alreadyOwned = 0;
    int ammo = 0;
    bool equipAfter = false, skipCapacity = false;
    std::string what;            // "Duke 556", "Shotguns", "all weapons"
    uint32_t item = 0;
    Object dropObj{};
    int ownedBefore = 0;
    uint32_t prevHeld = 0;       // what was in the hands before a give (put back when "Put It In Your Hands" is off)
    int watch = 0;               // ticks left to watch for the game's own auto-equip
    size_t cur = 0;              // RemoveAll: index into queue
};
Job g_job;

char g_status[96] = "Pick a weapon";
int  g_statusTick = 0;

void finish(const std::string& toast) {
    if (!toast.empty()) pushToast(toast);
    g_job = Job{};
    g_statusTick = 0;   // refresh the status line now
}

bool startGive(Ped player, const D::GiveWeaponEntry& e, int ammo, bool skipCapacity, const char* why) {
    bool raised = false;
    if (skipCapacity) raised = raiseCarryLimits(player);
    const int r = addWeapon(player, e.item, ammo, skipCapacity);
    SL::event("GIVEWPN", "%s '%s' item 0x%08X ammo %d%s: %s", why, e.name, e.item, ammo,
              skipCapacity ? (raised ? " (carry limits raised)" : " (ignore carry limit - limits NOT raised)") : "",
              addResultText(r));
    if (r == kAddRefused) logRefusalDetail(player, e.item);
    return r == kAddOk;
}

// One gun: wait until it is in the inventory, then ammo + equip.
void tickGive(Ped player) {
    const auto* e = entryForItem(g_job.item);
    if (!e) { finish("Give cancelled"); return; }
    if (g_job.stage == 1) {
        // "Put It In Your Hands" is off: the game equips a weapon added with reason "Pickup" by itself, a few frames
        // after it lands. Watch for ~1.5 s and switch back to what you were holding.
        if (heldItem(player) == e->item && g_job.prevHeld != e->item) {
            equip(player, g_job.prevHeld ? g_job.prevHeld : kUnarmed);
            SL::event("GIVEWPN", "game auto-equipped '%s' - switched back to 0x%08X", e->name, g_job.prevHeld);
        }
        if (--g_job.watch <= 0) finish("");
        return;
    }
    if (g_job.ticks % 6 != 0) return;
    if (owns(player, e->item)) {
        giveAmmoFor(player, *e, g_job.ammo);
        const bool canEquip = g_job.equipAfter && !N::PED::IS_PED_IN_ANY_VEHICLE(player);
        if (canEquip) equip(player, e->item);
        SL::event("GIVEWPN", "'%s' is in the inventory after %d ticks", e->name, g_job.ticks);
        std::string t = std::string("Gave ") + e->name;
        if (e->ammo && g_job.ammo > 0) t += " + " + std::to_string(isBigAmmo(e->category) ? std::min(g_job.ammo, 25) : g_job.ammo) + " ammo";
        if (canEquip) { t += " (in your hands)"; finish(t); return; }
        pushToast(t);
        g_job.stage = 1; g_job.watch = 90;
        return;
    }
    if (g_job.ticks >= 150) {
        SL::event("GIVEWPN", "'%s' 0x%08X accepted but not in the inventory after %d ticks", e->name, e->item, g_job.ticks);
        finish(std::string("The game accepted ") + e->name + " but it never showed up (logged to ShadesScene.log)");
    }
}

// Many guns: send a few per tick, then check them all once.
void tickGiveMany(Ped player) {
    if (g_job.stage == 0) {
        for (int k = 0; k < 3 && g_job.next < g_job.queue.size(); ++k, ++g_job.next) {
            const int i = g_job.queue[g_job.next];
            const auto& e = D::kGiveWeapons[i];
            if (owns(player, e.item)) { ++g_job.alreadyOwned; continue; }
            if (startGive(player, e, g_job.ammo, g_job.skipCapacity, "batch")) g_job.sent.push_back(i);
            else g_job.refused.push_back(i);
        }
        if (g_job.next >= g_job.queue.size()) { g_job.stage = 1; g_job.ticks = 0; }
        return;
    }
    if (g_job.ticks < 60) return;   // ~1 s for the adds to land
    int landed = 0;
    std::vector<int> missing;
    for (int i : g_job.sent) {
        const auto& e = D::kGiveWeapons[i];
        if (owns(player, e.item)) { ++landed; giveAmmoFor(player, e, g_job.ammo); }
        else missing.push_back(i);
    }
    const int asked = static_cast<int>(g_job.queue.size()) - g_job.alreadyOwned;
    std::string t = "Gave " + std::to_string(landed) + " of " + std::to_string(asked) + " " + g_job.what;
    if (g_job.alreadyOwned) t += " (" + std::to_string(g_job.alreadyOwned) + " already owned)";
    const int notGiven = static_cast<int>(g_job.refused.size() + missing.size());
    if (notGiven) {
        t += " - " + std::to_string(notGiven) + " refused";
        if (!g_job.skipCapacity) t += " (slot full - turn on Ignore Carry Limit)";
        std::string names;
        for (int i : g_job.refused) names += std::string(names.empty() ? "" : ", ") + D::kGiveWeapons[i].name;
        for (int i : missing)       names += std::string(names.empty() ? "" : ", ") + D::kGiveWeapons[i].name + " (no show)";
        SL::event("GIVEWPN", "batch '%s': %d landed, %d refused/missing: %s", g_job.what.c_str(), landed, notGiven, names.c_str());
    } else {
        SL::event("GIVEWPN", "batch '%s': all %d landed", g_job.what.c_str(), landed);
    }
    if (!g_job.equipAfter && heldItem(player) != g_job.prevHeld) equip(player, g_job.prevHeld ? g_job.prevHeld : kUnarmed);
    finish(t);
}

// Drop as pickup: make sure it is owned, put it in the hands, then let the game drop it (real pickup).
void tickDrop(Ped player) {
    const auto* e = entryForItem(g_job.item);
    if (!e) { finish("Drop cancelled"); return; }
    if (N::PED::IS_PED_IN_ANY_VEHICLE(player)) {
        N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, false);
        finish(std::string("Drop cancelled - you got into a vehicle (") + e->name + " stays with you)");
        return;
    }
    switch (g_job.stage) {
        case 0:   // waiting for the give
            if (g_job.ticks % 6 != 0) return;
            if (owns(player, e->item)) { equip(player, e->item); g_job.stage = 1; g_job.ticks = 0; return; }
            if (g_job.ticks >= 150) finish(std::string("The game accepted ") + e->name + " but it never showed up (logged)");
            return;
        case 1:   // waiting for it to be in the hands
            if (heldItem(player) != e->item) {
                if (g_job.ticks % 30 == 0) equip(player, e->item);
                if (g_job.ticks < 120) return;
                SL::event("GIVEWPN", "'%s' never came into the hands (held 0x%08X) - dropping anyway", e->name, heldItem(player));
            }
            N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, true);
            g_job.dropObj = N::WEAPON::MAKE_PED_DROP_WEAPON(player);
            g_job.stage = 2; g_job.ticks = 0;
            return;
        default: {
            if (g_job.ticks < 20) return;
            N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, false);
            const bool objOk = g_job.dropObj.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_job.dropObj);
            const bool gone = !owns(player, e->item);
            SL::event("GIVEWPN", "drop '%s': object %s, still owned %s", e->name, objOk ? "exists" : "none", gone ? "no" : "yes");
            if (objOk || gone) finish(std::string("Dropped ") + e->name + " in front of you - walk over it to pick it up");
            else               finish(std::string("The game would not drop ") + e->name + " - it stays in your inventory");
            return;
        }
    }
}

void tickRemoveHeld(Ped player) {
    if (g_job.ticks < 20) return;
    N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, false);
    const auto* e = entryForItem(g_job.item);
    const std::string name = e ? e->name : "the weapon";
    if (g_job.dropObj.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_job.dropObj)) {
        shades::xnat::setEntityAsMissionEntity(g_job.dropObj, true, true);
        shades::xnat::deleteEntity(g_job.dropObj);
    }
    const bool gone = !owns(player, g_job.item);
    SL::event("GIVEWPN", "remove held 0x%08X: %s", g_job.item, gone ? "gone" : "still owned");
    finish(gone ? "Removed " + name : "The game kept " + name + " (it may be a story weapon)");
}

// Remove all. The game's own remove-all (0x4AA54E0) only clears its "default" pathset: the 23:58 and 00:01 logs show
// 4 -> 4 and 7 -> 7. Dropping the HELD weapon always worked ("remove held ... gone"), so whatever the engine call
// leaves is taken out one by one: put it in the hands, let the game drop it, delete the dropped object.
void tickRemoveAll(Ped player) {
    if (g_job.stage == 0) {
        if (g_job.ticks < 30) return;
        g_job.queue.clear();
        for (int i = 0; i < D::kGiveWeaponCount; ++i) if (owns(player, D::kGiveWeapons[i].item)) g_job.queue.push_back(i);
        SL::event("GIVEWPN", "remove all: engine call left %d of %d - dropping them one by one",
                  static_cast<int>(g_job.queue.size()), g_job.ownedBefore);
        g_job.cur = 0; g_job.stage = 1; g_job.ticks = 0;
        return;
    }
    if (N::PED::IS_PED_IN_ANY_VEHICLE(player)) { finish("Remove all stopped - get out of the vehicle and press it again"); return; }
    if (g_job.cur >= g_job.queue.size()) {
        N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, false);
        const int left = countOwned(player);
        const int removed = std::max(0, g_job.ownedBefore - left);
        SL::event("GIVEWPN", "remove all: %d owned before, %d after", g_job.ownedBefore, left);
        if (left == 0) finish("Removed all weapons (" + std::to_string(removed) + ")");
        else           finish("Removed " + std::to_string(removed) + " weapons - the game kept " + std::to_string(left) + " (story weapons)");
        return;
    }
    const auto& e = D::kGiveWeapons[g_job.queue[g_job.cur]];
    switch (g_job.stage) {
        case 1:   // put it in the hands
            equip(player, e.item);
            g_job.stage = 2; g_job.ticks = 0;
            return;
        case 2:   // wait until held, then drop
            if (heldItem(player) != e.item && g_job.ticks < 45) return;
            N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, true);
            g_job.dropObj = N::WEAPON::MAKE_PED_DROP_WEAPON(player);
            g_job.stage = 3; g_job.ticks = 0;
            return;
        default:  // delete what fell on the floor, next one
            if (g_job.ticks < 10) return;
            if (g_job.dropObj.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_job.dropObj)) {
                shades::xnat::setEntityAsMissionEntity(g_job.dropObj, true, true);
                shades::xnat::deleteEntity(g_job.dropObj);
            }
            g_job.dropObj = Object{};
            ++g_job.cur; g_job.stage = 1; g_job.ticks = 0;
            return;
    }
}

void tickMaxAmmo(Ped player) {
    if (g_job.ticks < 20) return;
    int filled = 0;
    if (shviIsNativeAvailable(kNatAmmoByType)) {
        for (int i = 0; i < D::kGiveAmmoItemCount; ++i)
            if (shvi::invoke<int>(kNatAmmoByType, player, static_cast<int>(D::kGiveAmmoItems[i])) > 0) ++filled;
        SL::event("GIVEWPN", "max ammo: %d of %d ammo types read back above 0", filled, D::kGiveAmmoItemCount);
        finish("Ammo set: " + std::to_string(filled) + " of " + std::to_string(D::kGiveAmmoItemCount) + " ammo types now filled");
    } else {
        finish("Ammo set for all " + std::to_string(D::kGiveAmmoItemCount) + " ammo types");
    }
}

bool jobBusy() {
    if (g_job.kind == JobKind::None) return false;
    pushToast("Still busy with " + g_job.what + " - one moment");
    return true;
}

bool isThrowAmmo(uint32_t a) {
    return a == 0x2144350Eu || a == 0x9AAA64ACu || a == 0x5633F9D5u || a == 0xF84B15C2u ||   // grenades, molotov, sticky
           a == 0x96A68870u || a == 0x57BD498Fu || a == 0x67E45803u || a == 0x785B097Bu ||   // launcher rounds, spears
           a == 0x6D3194F3u || a == 0x03B11851u || a == 0x171F0CF9u || a == 0x7EE6CAA1u;      // balls, flares, shocker
}

} // namespace

std::vector<std::string> g_categoryLabels = buildCategoryLabels();
std::vector<std::string> g_weaponLabels   = labelsFor(0, filterFor(0));

void tick(ShadesState& s, HudSnapshot& snap, Ped player) {
    if (g_curCategory != s.gwCategoryIdx || g_filtered.empty()) rebuildFilter(s);
    updateBusyState();
    if (g_raisedInv && !s.gwIgnoreCarryLimit && g_job.kind == JobKind::None) restoreCarryLimits(player);

    if (g_job.kind != JobKind::None) {
        ++g_job.ticks;
        if (!player.valid() || !N::ENTITY::DOES_ENTITY_EXIST(player)) {
            if (g_job.ticks > 300) finish("Weapon action cancelled (character not available)");
        } else {
            switch (g_job.kind) {
                case JobKind::Give:       tickGive(player); break;
                case JobKind::GiveMany:   tickGiveMany(player); break;
                case JobKind::Drop:       tickDrop(player); break;
                case JobKind::RemoveHeld: tickRemoveHeld(player); break;
                case JobKind::RemoveAll:  tickRemoveAll(player); break;
                case JobKind::MaxAmmo:    tickMaxAmmo(player); break;
                default:                  g_job = Job{}; break;
            }
        }
    }

    // Status line: refreshed every ~1.5 s while the menu is open (117 ownership checks).
    if (g_menuOpen.load() && --g_statusTick <= 0 && player.valid() && N::ENTITY::DOES_ENTITY_EXIST(player)) {
        g_statusTick = 90;
        const uint32_t h = heldItem(player);
        const auto* e = entryForItem(h);
        const int owned = countOwned(player);
        if (g_buildOk == 0)
            std::snprintf(g_status, sizeof(g_status), "Unsupported game build - give disabled");
        else if (h == 0u || h == kUnarmed)
            std::snprintf(g_status, sizeof(g_status), "Empty hands | own %d of %d", owned, D::kGiveWeaponCount);
        else
            std::snprintf(g_status, sizeof(g_status), "Holding %s | own %d of %d", e ? e->name : "a weapon", owned, D::kGiveWeaponCount);
    }
    std::snprintf(snap.gwStatus, sizeof(snap.gwStatus), "%s", g_status);
}

bool handleAction(ActionId act, ShadesState& s, Ped player) {
    switch (act) {
        case ActionId::GiveWeaponSelected:
        case ActionId::GiveWeaponCategory:
        case ActionId::GiveWeaponAll:
        case ActionId::GiveWeaponMaxAmmo:
        case ActionId::GiveWeaponDropPickup:
        case ActionId::GiveWeaponRemoveHeld:
        case ActionId::GiveWeaponRemoveAll:
        case ActionId::V2GiveCatalogWeapon:       // old buttons (bookmarks / keybinds / Lua) now land here
        case ActionId::V2GiveAllCatalogWeapons:
        case ActionId::V2RemoveAllWeapons:
            break;
        default:
            return false;
    }
    if (g_curCategory != s.gwCategoryIdx || g_filtered.empty()) rebuildFilter(s);
    if (const char* why = busyReason(player)) { pushToast(why); return true; }
    if (jobBusy()) return true;

    bool equipAfter = false, skipCap = false;
    if (FG_SCOPE(s.gwEquipOnGive); s.gwEquipOnGive) equipAfter = true;
    if (FG_SCOPE(s.gwIgnoreCarryLimit); s.gwIgnoreCarryLimit) skipCap = true;
    const int ammo = std::clamp(s.gwAmmo, 0, 999);

    switch (act) {
        case ActionId::GiveWeaponSelected:
        case ActionId::V2GiveCatalogWeapon: {
            const auto* e = selectedEntry(s);
            if (!e) { pushToast("Pick a weapon first"); return true; }
            if (!buildMatches()) { pushToast("This game version isn't supported by Give Weapons (logged)"); return true; }
            if (owns(player, e->item)) {
                giveAmmoFor(player, *e, ammo);
                if (equipAfter && !N::PED::IS_PED_IN_ANY_VEHICLE(player)) equip(player, e->item);
                pushToast(std::string("You already have ") + e->name + (e->ammo && ammo > 0 ? " - ammo topped up" : ""));
                return true;
            }
            const uint32_t prevHeld = heldItem(player);
            if (!startGive(player, *e, ammo, skipCap, "give")) {
                pushToast(std::string("The game refused ") + e->name + (skipCap ? " - not a carry-limit block (details in ShadesScene.log)" : " - your slot for it is full: turn on Ignore Carry Limit"));
                return true;
            }
            g_job = Job{};
            g_job.kind = JobKind::Give;
            g_job.item = e->item; g_job.what = e->name; g_job.ammo = ammo; g_job.equipAfter = equipAfter;
            g_job.prevHeld = prevHeld;
            return true;
        }
        case ActionId::GiveWeaponCategory:
        case ActionId::GiveWeaponAll:
        case ActionId::V2GiveAllCatalogWeapons: {
            if (!buildMatches()) { pushToast("This game version isn't supported by Give Weapons (logged)"); return true; }
            const bool all = act != ActionId::GiveWeaponCategory || s.gwCategoryIdx <= 0;
            g_job = Job{};
            g_job.kind = JobKind::GiveMany;
            g_job.queue = all ? filterFor(0) : g_filtered;
            g_job.what = all ? std::string("weapons") : std::string(D::kGiveWeaponCategoryNames[std::clamp(s.gwCategoryIdx - 1, 0, D::kGiveWeaponCategoryCount - 1)]);
            g_job.ammo = ammo; g_job.skipCapacity = skipCap;
            g_job.equipAfter = equipAfter; g_job.prevHeld = heldItem(player);
            pushToast("Giving " + std::to_string(g_job.queue.size()) + " " + g_job.what + "...");
            return true;
        }
        case ActionId::GiveWeaponMaxAmmo: {
            const int bullets = ammo > 0 ? ammo : 999;
            {
                SE::ScriptCtxGuard ctx;
                for (int i = 0; i < D::kGiveAmmoItemCount; ++i) {
                    const uint32_t a = D::kGiveAmmoItems[i];
                    N::WEAPON::SET_PED_AMMO_BY_TYPE(player, a, isThrowAmmo(a) ? 25 : bullets, kReasonAmmo);
                }
            }
            N::WEAPON::REFILL_AMMO_IN_CURRENT_PED_WEAPON(player);
            g_job = Job{};
            g_job.kind = JobKind::MaxAmmo; g_job.what = "ammo";
            return true;
        }
        case ActionId::GiveWeaponDropPickup: {
            const auto* e = selectedEntry(s);
            if (!e) { pushToast("Pick a weapon first"); return true; }
            if (N::PED::IS_PED_IN_ANY_VEHICLE(player)) { pushToast("Get out of the vehicle to drop a weapon"); return true; }
            g_job = Job{};
            g_job.kind = JobKind::Drop; g_job.item = e->item; g_job.what = e->name;
            if (owns(player, e->item)) {
                equip(player, e->item);
                g_job.stage = 1;
                pushToast(std::string("Dropping your ") + e->name + "...");
                return true;
            }
            if (!buildMatches() || !startGive(player, *e, ammo, skipCap, "drop")) {
                g_job = Job{};
                pushToast(std::string("The game refused ") + e->name + (skipCap ? "" : " - try Ignore Carry Limit"));
                return true;
            }
            pushToast(std::string("Getting ") + e->name + " ready to drop...");
            return true;
        }
        case ActionId::GiveWeaponRemoveHeld: {
            const uint32_t h = heldItem(player);
            if (h == 0u || h == kUnarmed) { pushToast("Nothing in your hands to remove"); return true; }
            if (N::PED::IS_PED_IN_ANY_VEHICLE(player)) { pushToast("Get out of the vehicle first"); return true; }
            g_job = Job{};
            g_job.kind = JobKind::RemoveHeld; g_job.item = h;
            const auto* e = entryForItem(h);
            g_job.what = e ? e->name : "the weapon";
            N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(player, true);
            g_job.dropObj = N::WEAPON::MAKE_PED_DROP_WEAPON(player);
            return true;
        }
        case ActionId::GiveWeaponRemoveAll:
        case ActionId::V2RemoveAllWeapons: {
            if (!buildMatches()) { pushToast("This game version isn't supported by Give Weapons (logged)"); return true; }
            const int before = countOwned(player);
            if (!sehRemoveAll(SE::mainModule().base, player.lo, player.hi)) {
                pushToast("Could not reach your inventory - nothing removed (logged)");
                SL::event("GIVEWPN", "remove all: engine call failed");
                return true;
            }
            g_job = Job{};
            g_job.kind = JobKind::RemoveAll; g_job.what = "removing weapons"; g_job.ownedBefore = before;
            return true;
        }
        default:
            return false;
    }
}

int addStoreItem(Ped player, uint32_t item, int count) {
    if (!player.valid() || !item) return kAddNoPed;
    const int r = addWeapon(player, item, std::clamp(count, 1, 999), false);
    SL::event("ITEMS", "add store item 0x%08X x%d: %s", item, count, addResultText(r));
    if (r == kAddRefused) logRefusalDetail(player, item);
    return r;
}

void shutdown() {
    // a drop / remove job cut short leaves "any weapon may be dropped" switched on for the player
    if (g_job.kind == JobKind::Drop || g_job.kind == JobKind::RemoveHeld || g_job.kind == JobKind::RemoveAll) {
        const Ped p = N::PLAYER::PLAYER_PED_ID();
        if (p.valid()) N::WEAPON::SET_ALLOW_ANY_WEAPON_DROP(p, false);
    }
    g_job = Job{};
    if (g_raisedInv) restoreCarryLimits(N::PLAYER::PLAYER_PED_ID());
}

} // namespace shades::features::give_weapons
