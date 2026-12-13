#include "features/inventory_armory_fx.h"
#include "engine/feature_guard.h"
#include "data/catalog_loader.h"
#include "data/shades_data.h"
#include "data/item_props.h"
#include "data/extra_natives.h"
#include "features/give_weapons_fx.h"
#include "features/spawner_fx.h"
#include "data/gta6_tables.h"
#include "data/nod_presets_extra.h"
#include "engine/rage_engine.h"
#include "engine/script_ctx.h"
#include "engine/sig_scan.h"
#include "engine/scene_log.h"
#include "natives.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

using namespace shvi;
namespace N = shvi::natives;
namespace R = shades::engine::rage;

namespace shades::features::inventory_armory {

std::vector<std::string> g_wepCompLabels    = { "Tactical Flashlight (Standard)" };
std::vector<std::string> g_invCatLabels     = { "All" };
std::vector<std::string> g_invItemLabels    = { "(Loading 241 items...)" };
std::vector<std::string> g_statCatLabels    = { "All" };
std::vector<std::string> g_statLabels       = { "(Loading 214 stats...)" };

// Weapon giving moved to features/give_weapons_fx (rebuilt 2026-12-10). The old give / drop code here wrote the
// gun into the request slot the game reads as a separate key table, so store guns were always refused.

const std::vector<const char*>& cashSlotLabels() {
    static const std::vector<const char*> k = { "Wallet", "Bank Account", "Pocket Cash" };
    return k;
}

const std::vector<const char*>& statPrefixLabels() {
    static const std::vector<const char*> k = { "Auto (Active Protag)", "Jason (Protag A)", "Lucia (Protag B)", "SP Global" };
    return k;
}

struct WepCompDef {
    const char* label;
    uint32_t    hash;
};

static const WepCompDef kWepComps[] = {
    { "Tactical Flashlight (Standard)", R::hashes::kWepCompFlashlight },
    { "Accessory: Flashlight 2",        0x134E29FEu },
    { "Magazine: Extended Mag",         0x2F68482Cu },
    { "Magazine: Standard Mag",         0x08AC41C7u },
    { "Muzzle: Compensator",            0x40FA16B8u },
    { "Muzzle: Suppressor",             0x91F589DFu },
    { "Muzzle: Suppressor 2",           0x68553697u },
    { "Optic: Mini Holo Sight",         0xEB644A7Bu },
    { "Sights: Improved Sights",        0xE5C06049u },
    { "Sights: Standard Sights",        0xA500EB8Eu },
    { "Trigger: Fast-Fire Trigger",     0x2F54897Fu }
};

const std::vector<const char*>& weaponCompLabels() {
    static std::vector<const char*> k;
    if (k.empty()) {
        for (const auto& c : kWepComps) k.push_back(c.label);
    }
    return k;
}

namespace {

static bool g_catalogSynced = false;
static int  g_curInvCat = -1;
static int  g_curStatCat = -1;
static int  g_pollCounter = 0;
static bool g_prevNeverDegrade = false;
static uint32_t g_lastHeldWepForComp = 0xFFFFFFFFu;
static bool g_armorySyncedForComp = false;

struct DynCompEntry {
    uint32_t    hash = 0;
    std::string label;
};
static std::vector<DynCompEntry> g_activeWepComps;

static bool g_compListAnyGun = false;

static void rebuildWeaponCompsForHeld(uint32_t heldHash, int& compIdxRef, bool anyGun = g_compListAnyGun) {
    g_activeWepComps.clear();
    g_compListAnyGun = anyGun;
    std::vector<std::string> labels;
    std::vector<const shades::sdata::WeaponAttachEntry*> matched;
    if (anyGun && shades::sdata::isArmoryReady()) {
        // Every part in the game, once each, so any of them can go on whatever is in your hands.
        std::unordered_map<uint32_t, bool> seen;
        for (const auto& a : shades::sdata::weaponAttachments()) {
            if (!a.compHash || seen.count(a.compHash)) continue;
            seen[a.compHash] = true;
            matched.push_back(&a);
        }
        std::sort(matched.begin(), matched.end(), [](const auto* x, const auto* y) {
            if (x->slot != y->slot) return x->slot < y->slot;
            return x->label < y->label;
        });
    } else if (shades::sdata::isArmoryReady() && heldHash != 0u) {
        shades::sdata::getAttachmentsForWeapon(heldHash, matched);
    }
    if (!matched.empty()) {
        for (const auto* a : matched) {
            std::string lbl = "[" + a->slot + "] " + a->label;
            g_activeWepComps.push_back(DynCompEntry{ a->compHash, lbl });
            labels.push_back(lbl);
        }
    } else {
        for (const auto& c : kWepComps) {
            g_activeWepComps.push_back(DynCompEntry{ c.hash, c.label });
            labels.emplace_back(c.label);
        }
    }
    if (compIdxRef >= static_cast<int>(labels.size())) compIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_wepCompLabels = std::move(labels);
    }
    g_lastHeldWepForComp = heldHash;
    g_armorySyncedForComp = shades::sdata::isArmoryReady();
}

static std::vector<size_t> g_filtInvIndices;
static std::vector<size_t> g_filtStatIndices;

static char g_cashBuf[96] = "Wallet: -- | Bank: -- | Pocket: --";
static char g_statBuf[64] = "Select a stat";
static char g_relBuf[96]  = "Bond: -- | Jason: -- | Lucia: --";

static uint32_t resolveCashSlotHash(int slotIdx) {
    switch (slotIdx) {
        case 1:  return R::hashes::kSlotCashBank;
        case 2:  return R::hashes::kSlotCashPocket;
        default: return R::hashes::kSlotCashWallet;
    }
}

static uint32_t resolveStatPrefix(int prefixIdx, void* localPed) {
    if (prefixIdx == 1) return R::hashes::kStatPrefixProtagA;
    if (prefixIdx == 2) return R::hashes::kStatPrefixProtagB;
    if (prefixIdx == 3) return R::hashes::kStatPrefixSpGlobal;
    if (R::isPedFemale(localPed)) return R::hashes::kStatPrefixProtagB;
    return R::hashes::kStatPrefixProtagA;
}

static void rebuildInvFilter(int catIdx, int& itemIdxRef) {
    g_filtInvIndices.clear();
    const auto& cats  = catalog::inventoryCategories();
    const auto& items = catalog::inventoryItems();
    if (items.empty()) return;

    int ci = std::clamp(catIdx, 0, std::max(0, (int)cats.size() - 1));
    std::string wantCat = (!cats.empty()) ? cats[ci] : "All";
    std::vector<std::string> labels;
    for (size_t i = 0; i < items.size(); ++i) {
        if (ci == 0 || wantCat == "All" || items[i].category == wantCat) {
            g_filtInvIndices.push_back(i);
            labels.push_back(items[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No items in category)");
    if (itemIdxRef >= (int)labels.size()) itemIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_invItemLabels = std::move(labels);
    }
    g_curInvCat = ci;
}

static void rebuildStatFilter(int catIdx, int& statIdxRef) {
    g_filtStatIndices.clear();
    const auto& cats  = catalog::statCategories();
    const auto& stats = catalog::stats();
    if (stats.empty()) return;

    int ci = std::clamp(catIdx, 0, std::max(0, (int)cats.size() - 1));
    std::string wantCat = (!cats.empty()) ? cats[ci] : "All";
    std::vector<std::string> labels;
    for (size_t i = 0; i < stats.size(); ++i) {
        if (ci == 0 || wantCat == "All" || stats[i].category == wantCat) {
            g_filtStatIndices.push_back(i);
            labels.push_back(stats[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No stats in category)");
    if (statIdxRef >= (int)labels.size()) statIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_statLabels = std::move(labels);
    }
    g_curStatCat = ci;
}

static void syncCatalogOnce(ShadesState& s) {
    if (g_catalogSynced || !catalog::isLoaded()) return;
    g_catalogSynced = true;

    std::vector<std::string> invCats  = catalog::inventoryCategories();
    std::vector<std::string> statCats = catalog::statCategories();
    if (invCats.empty())  invCats.push_back("All");
    if (statCats.empty()) statCats.push_back("All");

    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_invCatLabels     = std::move(invCats);
        g_statCatLabels    = std::move(statCats);
    }
    rebuildInvFilter(s.v2InvCatIdx, s.v2InvItemIdx);
    rebuildStatFilter(s.v2StatCatIdx, s.v2StatIdx);
}

static void grantCashAmount(int slotIdx, uint32_t amount) {
    void* ped = R::getLocalPlayerPed();
    if (!ped) { pushToast("Player ped not ready"); return; }
    uint32_t slotHash = resolveCashSlotHash(slotIdx);
    const char* slotName = cashSlotLabels()[std::clamp(slotIdx, 0, 2)];
    int64_t beforeBal = R::invGetCurrencyBalance(ped, slotHash);
    if (R::invAddCash(ped, amount, slotHash)) {
        g_pollCounter = 60; // force immediate balance readout refresh
        int64_t afterBal = R::invGetCurrencyBalance(ped, slotHash);
        char logBuf[160]{};
        std::snprintf(logBuf, sizeof(logBuf), "[ShadesMenu] DirectCash +%u slot=0x%08X before=%lld after=%lld",
            amount, slotHash, (long long)beforeBal, (long long)afterBal);
        shviLog(logBuf);
        char buf[128]{};
        if (afterBal > beforeBal) {
            std::snprintf(buf, sizeof(buf), "Added $%lld to %s (Now $%lld)",
                (long long)(afterBal - beforeBal), slotName, (long long)afterBal);
        } else {
            std::snprintf(buf, sizeof(buf), "%s balance unchanged ($%lld) — slot locked in this state/ped",
                slotName, (long long)afterBal);
        }
        pushToast(buf);
    } else {
        pushToast("Direct cash grant unavailable on current ped");
    }
}

// ---- Items as real pickups (2026-12-11) -----------------------------------------------------------------------------
// The user's idea: the grant claimed success but nothing showed in the inventory, so the item is also put in the world
// as its OWN prop (items.json "name" is the item's world model, e.g. Adrenaline = prop_am_pen_injector_02a; 124 of the
// 241 catalog items have one, the rest use a loot bag). Walking over it adds it through the same inventory add the
// guns use (give_weapons::addStoreItem), then the prop is removed.
constexpr uint32_t kFallbackPickupProp = 0x80BB56B0u;   // prop_am_pu_ammo_bag_01a
struct ItemPickup { Object obj{}; uint32_t item = 0; int qty = 1; std::string name; DWORD born = 0; bool hinted = false; };
struct PendingPickup { uint32_t item = 0; int qty = 1; std::string name; bool used = false; };
static std::vector<ItemPickup>    g_itemPickups;
static PendingPickup              g_pendingPickups[16];

static uint32_t propForItem(uint32_t item) {
    for (int i = 0; i < shades::data::kItemPropCount; ++i)
        if (shades::data::kItemProps[i].item == item) return shades::data::kItemProps[i].prop;
    return 0u;
}

static void onItemPickupSpawned(int tag, shvi::Entity ent, bool ok, uint32_t hash32, const std::string& label) {
    (void)label;
    if (tag < 0 || tag >= 16) return;
    PendingPickup& pp = g_pendingPickups[tag];
    if (!pp.used) return;
    pp.used = false;
    if (!ok || !ent.valid()) {
        pushToast("Couldn't place " + pp.name + " (its model didn't load)");
        shades::engine::scene_log::event("ITEMS", "pickup prop 0x%08X for '%s' failed to spawn", hash32, pp.name.c_str());
        return;
    }
    Object o{}; o.lo = ent.lo; o.hi = ent.hi;
    N::ENTITY::PLACE_OBJECT_ON_GROUND_PROPERLY(o);
    g_itemPickups.push_back(ItemPickup{ o, pp.item, pp.qty, pp.name, GetTickCount(), false });
    pushToast(pp.name + " is on the ground in front of you - walk over it to pick it up");
}

static void tickItemPickups(Ped player) {
    if (g_itemPickups.empty() || !player.valid()) return;
    if (N::PED::IS_PED_IN_ANY_VEHICLE(player)) return;
    const Vec3 pp = N::ENTITY::GET_ENTITY_COORDS(player, true);
    for (size_t i = 0; i < g_itemPickups.size();) {
        auto& ip = g_itemPickups[i];
        if (!ip.obj.valid() || !N::ENTITY::DOES_ENTITY_EXIST(ip.obj)) { g_itemPickups.erase(g_itemPickups.begin() + i); continue; }
        const Vec3 op = N::ENTITY::GET_ENTITY_COORDS(ip.obj, true);
        const float dx = op.x - pp.x, dy = op.y - pp.y, dz = op.z - pp.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 < 1.6f * 1.6f) {
            int r = give_weapons::addStoreItem(player, ip.item, ip.qty);
            bool ok = (r == 0);
            if (!ok) { void* lp = R::getLocalPlayerPed(); if (lp) ok = R::invAddItem(lp, ip.item, static_cast<uint32_t>(ip.qty)); }
            shades::xnat::setEntityAsMissionEntity(ip.obj, true, true);
            shades::xnat::deleteEntity(ip.obj);
            pushToast(ok ? ("Picked up " + std::to_string(ip.qty) + "x " + ip.name)
                         : ("Picked up " + ip.name + " - the game refused to store it (logged)"));
            g_itemPickups.erase(g_itemPickups.begin() + i);
            continue;
        }
        ++i;
    }
}

static void clearItemPickups() {
    for (auto& ip : g_itemPickups) {
        if (ip.obj.valid() && N::ENTITY::DOES_ENTITY_EXIST(ip.obj)) {
            shades::xnat::setEntityAsMissionEntity(ip.obj, true, true);
            shades::xnat::deleteEntity(ip.obj);
        }
    }
    g_itemPickups.clear();
}

} // namespace

void tick(ShadesState& s, HudSnapshot& snap, Ped player) {
    syncCatalogOnce(s);
    tickItemPickups(player);
    if (g_catalogSynced) {
        if (s.v2InvCatIdx != g_curInvCat)   rebuildInvFilter(s.v2InvCatIdx, s.v2InvItemIdx);
        if (s.v2StatCatIdx != g_curStatCat) rebuildStatFilter(s.v2StatCatIdx, s.v2StatIdx);
    }

    // Dynamic per-weapon GTA VI attachment catalog refresh (1,353 attachments across 43 weapons)
    Hash curHeld = 0u;
    N::WEAPON::GET_CURRENT_PED_WEAPON(player, &curHeld);
    if (curHeld != g_lastHeldWepForComp || s.v2WepCompAnyGun != g_compListAnyGun ||
        (shades::sdata::isArmoryReady() && !g_armorySyncedForComp)) {
        rebuildWeaponCompsForHeld(curHeld, s.v2WepCompIdx, s.v2WepCompAnyGun);
    }

    // Never Degrade Weapon continuous/edge apply
    if (FG_SCOPE(s.v2WeaponNeverDegrade); s.v2WeaponNeverDegrade || g_prevNeverDegrade) {
        R::wepSetNeverDegrade(ShviGuid{ player.lo, player.hi }, s.v2WeaponNeverDegrade);
        g_prevNeverDegrade = s.v2WeaponNeverDegrade;
    }

    // Refresh live Currency, Relationship, Temperament & Selected Stat at ~1 Hz (zero FPS cost!)
    if (++g_pollCounter >= 60) {
        g_pollCounter = 0;
        void* ped = R::getLocalPlayerPed();
        if (ped && R::isReady()) {
            int64_t wallet = R::invGetCurrencyBalance(ped, R::hashes::kSlotCashWallet);
            int64_t bank   = R::invGetCurrencyBalance(ped, R::hashes::kSlotCashBank);
            int64_t pocket = R::invGetCurrencyBalance(ped, R::hashes::kSlotCashPocket);
            if (wallet >= 0 || bank >= 0 || pocket >= 0) {
                std::snprintf(g_cashBuf, sizeof(g_cashBuf), "Wallet: $%lld | Bank: $%lld | Pocket: $%lld",
                    (long long)(wallet >= 0 ? wallet : 0),
                    (long long)(bank   >= 0 ? bank   : 0),
                    (long long)(pocket >= 0 ? pocket : 0));
            }

            float bondScore = R::getRelationshipScore();
            int   bondTier  = R::getRelationshipTier();
            bool  frosty = false, frozen = false;
            R::getRelationshipFlags(frosty, frozen);
            float tJ = R::getTemperamentScore(R::hashes::kTempCharKeyP0);
            float tL = R::getTemperamentScore(R::hashes::kTempCharKeyP1);
            std::snprintf(g_relBuf, sizeof(g_relBuf), "Bond: %.0f (T%d%s%s) | J:%.0f L:%.0f",
                bondScore, bondTier, frosty ? " Frosty" : "", frozen ? " Frozen" : "", tJ, tL);

            if (!g_filtStatIndices.empty()) {
                int idx = std::clamp(s.v2StatIdx, 0, (int)g_filtStatIndices.size() - 1);
                const auto& st = catalog::stats()[g_filtStatIndices[idx]];
                uint32_t pref = resolveStatPrefix(s.v2StatPrefixIdx, ped);
                int curVal = 0;
                if (R::statGetInt(st.hash, pref, curVal)) {
                    std::snprintf(g_statBuf, sizeof(g_statBuf), "%s = %d", st.name.c_str(), curVal);
                } else if (R::statGetInt(st.hash, R::hashes::kStatPrefixSpGlobal, curVal)) {
                    std::snprintf(g_statBuf, sizeof(g_statBuf), "%s = %d (SP)", st.name.c_str(), curVal);
                } else {
                    std::snprintf(g_statBuf, sizeof(g_statBuf), "%s (0x%08X)", st.name.c_str(), st.hash);
                }
            }
        }
    }

    std::snprintf(snap.v2CatalogStatus, sizeof(snap.v2CatalogStatus), "%s", catalog::statusText());
    std::snprintf(snap.v2CashReadout,   sizeof(snap.v2CashReadout),   "%s", g_cashBuf);
    std::snprintf(snap.v2StatReadout,   sizeof(snap.v2StatReadout),   "%s", g_statBuf);
    std::snprintf(snap.v2RelReadout,    sizeof(snap.v2RelReadout),    "%s", g_relBuf);
}

bool handleAction(ActionId act, ShadesState& s, Ped player) {
    void* localPed = R::getLocalPlayerPed();
    switch (act) {
        case ActionId::V2CleanWeaponWear: {
            bool ok = R::wepCleanWear(ShviGuid{ player.lo, player.hi });
            pushToast(ok ? "Weapon cleaned (0% soot, dirt & rust)!" : "Hold a weapon to clean it");
            return true;
        }
        case ActionId::V2AddWeaponComp:
        case ActionId::V2RemoveWeaponComp: {
            if (g_activeWepComps.empty()) {
                Hash curH = 0u;
                N::WEAPON::GET_CURRENT_PED_WEAPON(player, &curH);
                rebuildWeaponCompsForHeld(curH, s.v2WepCompIdx);
            }
            if (g_activeWepComps.empty()) { pushToast("Attachment list is still loading"); return true; }
            const auto& c = g_activeWepComps[std::clamp(s.v2WepCompIdx, 0, static_cast<int>(g_activeWepComps.size()) - 1)];
            const bool add = (act == ActionId::V2AddWeaponComp);
            Hash held = 0u;
            N::WEAPON::GET_CURRENT_PED_WEAPON(player, &held);
            if (held == 0u || held == 0x5595784Fu) { pushToast("Take a gun out first (it has to be in your hands)"); return true; }
            // The weapon OBJECT in the hands, the same thing the game's own attach native works on.
            Object wo = N::WEAPON::GET_CURRENT_PED_WEAPON_ENTITY_INDEX(player, 0);
            if (!wo.valid() && shviIsNativeAvailable(0x4BFA2EE339598764ull))   // GET_WEAPON_OBJECT_FROM_PED
                wo = shvi::invoke<Object>(0x4BFA2EE339598764ull, player);
            int r = wo.valid() ? R::wepObjAttachment(ShviGuid{ wo.lo, wo.hi }, c.hash, add) : 1;
            if (r != 0) {   // last resort: the old ped route
                bool ok = add ? R::wepAddAttachment(localPed, ShviGuid{ player.lo, player.hi }, c.hash)
                              : R::wepRemoveAttachment(localPed, ShviGuid{ player.lo, player.hi }, c.hash);
                if (ok) r = 0;
            }
            shades::engine::scene_log::event("WEPCOMP", "%s 0x%08X '%s' on held 0x%08X (object %s): result %d",
                add ? "attach" : "detach", c.hash, c.label.c_str(), held, wo.valid() ? "found" : "missing", r);
            if (r == 0) pushToast(std::string(add ? "Attached: " : "Removed: ") + c.label +
                                  (s.v2WepCompAnyGun ? " (forced - parts made for other guns may float or not show)" : ""));
            else if (r == 1) pushToast("Couldn't find the gun model in your hands - aim it once and try again");
            else             pushToast("The game's attachment code isn't reachable on this version (logged)");
            return true;
        }
        case ActionId::V2GrantInventoryItem: {
            if (g_filtInvIndices.empty() || !localPed) { pushToast("Inventory catalog still loading..."); return true; }
            int idx = std::clamp(s.v2InvItemIdx, 0, (int)g_filtInvIndices.size() - 1);
            const auto& item = catalog::inventoryItems()[g_filtInvIndices[idx]];
            uint32_t qty = static_cast<uint32_t>(std::clamp(s.v2InvQty, 1, 99));
            // Same inventory add the guns use (it works for store items); the old direct slot add is the fallback.
            int r = give_weapons::addStoreItem(player, item.hash, static_cast<int>(qty));
            bool ok = (r == 0) || R::invAddItem(localPed, item.hash, qty);
            pushToast(r == 0 ? ("The game accepted " + std::to_string(qty) + "x " + item.name + " - if it isn't in your inventory, use Drop as Pickup")
                     : ok   ? ("Sent " + std::to_string(qty) + "x " + item.name + " (old route) - if nothing shows, use Drop as Pickup")
                            : ("The game refused " + item.name + " - try Drop as Pickup"));
            return true;
        }
        case ActionId::V2GrantCategoryItems: {
            if (g_filtInvIndices.empty() || !localPed) { pushToast("Inventory catalog still loading..."); return true; }
            int added = 0;
            for (size_t idx : g_filtInvIndices) {
                const auto& item = catalog::inventoryItems()[idx];
                uint32_t qty = static_cast<uint32_t>(std::clamp(item.defaultQty, 1, 50));
                if (give_weapons::addStoreItem(player, item.hash, static_cast<int>(qty)) == 0 || R::invAddItem(localPed, item.hash, qty)) ++added;
            }
            pushToast("The game accepted " + std::to_string(added) + " of " + std::to_string(g_filtInvIndices.size()) + " items in this category");
            return true;
        }
        case ActionId::ItemDropAsPickup: {
            if (g_filtInvIndices.empty()) { pushToast("Inventory catalog still loading..."); return true; }
            if (N::PED::IS_PED_IN_ANY_VEHICLE(player)) { pushToast("Get out of the vehicle to drop an item"); return true; }
            if (g_itemPickups.size() >= 24) { pushToast("24 items are already lying around - pick some up or Clear Dropped Items"); return true; }
            int idx = std::clamp(s.v2InvItemIdx, 0, (int)g_filtInvIndices.size() - 1);
            const auto& item = catalog::inventoryItems()[g_filtInvIndices[idx]];
            int slot = -1;
            for (int k = 0; k < 16; ++k) if (!g_pendingPickups[k].used) { slot = k; break; }
            if (slot < 0) { pushToast("Still placing the last items - one moment"); return true; }
            uint32_t prop = propForItem(item.hash);
            const bool own = prop != 0u;
            if (!own) prop = kFallbackPickupProp;
            Vec3 p = N::ENTITY::GET_ENTITY_COORDS(player, true);
            Vec3 f = N::ENTITY::GET_ENTITY_FORWARD_VECTOR(player);
            Vec3 at{ p.x + f.x * 2.2f, p.y + f.y * 2.2f, p.z - 0.4f, 0.0f };
            g_pendingPickups[slot] = PendingPickup{ item.hash, std::clamp(s.v2InvQty, 1, 99), item.name, true };
            if (!spawner::enqueueSceneSpawn(3, prop, at, 0.0f, slot, &onItemPickupSpawned) &&
                !(own && spawner::enqueueSceneSpawn(3, kFallbackPickupProp, at, 0.0f, slot, &onItemPickupSpawned))) {
                g_pendingPickups[slot].used = false;
                pushToast("Couldn't load a model for " + item.name + " right now");
                return true;
            }
            shades::engine::scene_log::event("ITEMS", "drop '%s' 0x%08X x%d as prop 0x%08X (%s)", item.name.c_str(), item.hash,
                g_pendingPickups[slot].qty, prop, own ? "its own model" : "loot bag");
            return true;
        }
        case ActionId::ItemClearPickups: {
            const size_t n = g_itemPickups.size();
            clearItemPickups();
            pushToast("Removed " + std::to_string(n) + " dropped items");
            return true;
        }
        case ActionId::V2CashAdd10k:  grantCashAmount(s.v2CashSlotIdx, 10000u);    return true;
        case ActionId::V2CashAdd100k: grantCashAmount(s.v2CashSlotIdx, 100000u);   return true;
        case ActionId::V2CashAdd1m:   grantCashAmount(s.v2CashSlotIdx, 1000000u);  return true;
        case ActionId::V2CashAdd10m:  grantCashAmount(s.v2CashSlotIdx, 10000000u); return true;
        case ActionId::V2StatApplyInt:
        case ActionId::V2StatMax:
        case ActionId::V2StatInc: {
            if (g_filtStatIndices.empty()) { pushToast("Stat catalog still loading..."); return true; }
            int idx = std::clamp(s.v2StatIdx, 0, (int)g_filtStatIndices.size() - 1);
            const auto& st = catalog::stats()[g_filtStatIndices[idx]];
            uint32_t pref = resolveStatPrefix(s.v2StatPrefixIdx, localPed);
            int targetVal = s.v2StatValue;
            if (act == ActionId::V2StatMax) {
                targetVal = 100000;
            } else if (act == ActionId::V2StatInc) {
                int cur = 0;
                R::statGetInt(st.hash, pref, cur);
                targetVal = cur + 10;
            }
            bool ok = R::statSetInt(st.hash, pref, targetVal);
            if (!ok) ok = R::statSetInt(st.hash, R::hashes::kStatPrefixSpGlobal, targetVal);
            if (!ok) ok = R::statSetFloat(st.hash, pref, static_cast<float>(targetVal));
            g_pollCounter = 60;
            pushToast(std::string(ok ? "Stat updated: " : "Stat write skipped: ") + st.name + " -> " + std::to_string(targetVal));
            return true;
        }
        case ActionId::V2RelApply: {
            R::setRelationshipFrosty(false);
            R::setRelationshipFrozen(false);
            R::setRelationshipTier(std::clamp(s.v2RelTier, 0, 3));
            R::setRelationshipScore(std::clamp(s.v2RelScore, -100, 100));
            if (FG_SCOPE(s.v2RelFrosty); s.v2RelFrosty) R::setRelationshipFrosty(true);
            if (FG_SCOPE(s.v2RelFrozen); s.v2RelFrozen) R::setRelationshipFrozen(true);
            g_pollCounter = 60;
            pushToast("Applied Relationship Bond Score & Tier!");
            return true;
        }
        case ActionId::V2TempApply: {
            R::setTemperamentScore(R::hashes::kTempCharKeyP0, s.v2TempJason);
            R::setTemperamentLock(R::hashes::kTempCharKeyP0, s.v2TempJasonLock ? 1 : 0);
            R::setTemperamentScore(R::hashes::kTempCharKeyP1, s.v2TempLucia);
            R::setTemperamentLock(R::hashes::kTempCharKeyP1, s.v2TempLuciaLock ? 1 : 0);
            g_pollCounter = 60;
            pushToast("Applied Jason & Lucia Temperament!");
            return true;
        }
        default:
            return false;
    }
}

void shutdown() {
    g_prevNeverDegrade = false;
    spawner::cancelQueuedByCallback(&onItemPickupSpawned);
    clearItemPickups();
}

} // namespace shades::features::inventory_armory
