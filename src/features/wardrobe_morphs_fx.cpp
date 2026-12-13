#include "features/wardrobe_morphs_fx.h"
#include "features/body_sculptor_fx.h"
#include "data/catalog_loader.h"
#include "engine/rage_engine.h"
#include "engine/script_ctx.h"
#include "natives.h"
#include "engine/native_firewall.h"
#include "engine/scene_log.h"
#include "engine/world_pools.h"
#include "engine/sig_scan.h"
#include "data/loco_motion_names.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace shvi;
namespace N = shvi::natives;
namespace R = shades::engine::rage;

namespace shades::features::wardrobe_morphs {

std::vector<std::string> g_wardrobeSlotLabels = { "(Loading 22 slots...)" };
std::vector<std::string> g_wardrobeItemLabels = { "(Loading 9,987 items...)" };
std::vector<std::string> g_outfitLabels       = { "(Loading 353 outfits...)" };
std::vector<std::string> g_tattooZoneLabels   = { "(Loading 13 zones...)" };
std::vector<std::string> g_tattooItemLabels   = { "(Loading 1,458 tattoos...)" };
std::vector<std::string> g_morphLabels        = { "(Loading 27 body morphs...)" };
std::vector<std::string> g_animCatLabels      = { "All" };
std::vector<std::string> g_animLabels         = { "(Loading 113 animations...)" };

const std::vector<const char*>& genderFilterLabels() {
    static const std::vector<const char*> k = { "Auto (Match Ped)", "All Genders", "Male (M)", "Female (F)" };
    return k;
}

struct BagDef {
    const char* label;
    uint32_t    itemHash;
};

static const BagDef kCarryBags[] = {
    { "Backpack (3D)",        R::hashes::kBagBackpack   },
    { "Duffel Bag (3D)",      R::hashes::kBagDuffel     },
    { "Stash Bag (3D)",       R::hashes::kBagStash      },
    { "Explosives Bag (3D)",  R::hashes::kBagExplosives },
    { "Tote Bag (3D)",        R::hashes::kBagTote       },
    { "Briefcase (3D)",       R::hashes::kBagBriefcase  },
    { "Cooler Box (3D)",      R::hashes::kBagCooler     },
    { "Supply Crate (3D)",    R::hashes::kBagCrate      },
    { "Wallet Prop (3D)",     R::hashes::kBagWallet     }
};

const std::vector<const char*>& carryBagLabels() {
    static std::vector<const char*> k;
    if (k.empty()) {
        for (const auto& b : kCarryBags) k.push_back(b.label);
    }
    return k;
}

struct MoveStyleDef {
    const char* label;
    uint32_t    hash;
};

static const MoveStyleDef kMoveStyles[] = {
    { "Default Locomotion", 0u },
    { "Stairs / Careful",   R::hashes::kLocoStairs },
    { "Loco Style A",       R::hashes::kLocoStyleA },
    { "Loco Style B",       R::hashes::kLocoStyleB },
    { "Loco Style C",       R::hashes::kLocoStyleC },
    { "Loco Style D",       R::hashes::kLocoStyleD }
};

// ---- Player walk styles: every motion type in the game's table (2026-12-10) --------------------------------------
// A style only works when the player's body maps that motion type (see rage::pedLocoSupport); the old fixed list of
// 6 had only one the protagonist body maps. Types the body lacks are borrowed from another body that has them
// (a male NPC's for Lucia and the other way round), which is what makes the styles unisex. Borrowed entries are
// handed back on Reset Movement Style and on unload.
struct LocoStyle { uint32_t hash; uint16_t typeIdx; std::string name; };
static std::vector<LocoStyle> g_locoStyles;          // index i+1 in the menu (0 = default)
std::vector<std::string> g_locoStyleLabels = { "Default Locomotion", "(Loading walk styles...)" };
static void* g_locoBuiltFor = nullptr;
static DWORD g_nextLocoBuild = 0;
struct LocoPatch { uintptr_t at; uint16_t oldVal; uint16_t newVal; uint32_t hash; };
static std::vector<LocoPatch> g_locoPatches;

static void buildLocoStyles(void* localPed) {
    static R::LocoMotionType types[2048];
    const int n = R::listLocoMotionTypes(types, 2048);
    if (n <= 0) return;
    if (g_locoStyles.empty()) {
        std::vector<std::pair<uint32_t, const char*>> names;
        names.reserve(data::kLocoMotionNameCandidateCount);
        for (size_t i = 0; i < data::kLocoMotionNameCandidateCount; ++i)
            names.emplace_back(shades::engine::joaat(data::kLocoMotionNameCandidates[i]), data::kLocoMotionNameCandidates[i]);
        for (int i = 0; i < n; ++i) {
            std::string nm;
            for (const auto& c : names) if (c.first == types[i].hash) { nm = c.second; break; }
            if (nm.empty()) { char b[32]; std::snprintf(b, sizeof(b), "~Motion 0x%08X", types[i].hash); nm = b; }
            else { for (auto& ch : nm) if (ch == '_') ch = ' '; if (!nm.empty()) nm[0] = (char)std::toupper((unsigned char)nm[0]); }
            g_locoStyles.push_back(LocoStyle{ types[i].hash, types[i].typeIdx, nm });
        }
        std::sort(g_locoStyles.begin(), g_locoStyles.end(), [](const LocoStyle& a, const LocoStyle& b) { return a.name < b.name; });
        for (auto& st : g_locoStyles) if (st.name[0] == '~') st.name.erase(0, 1);   // unnamed ones sort last
    }
    int native = 0, other = 0;
    std::vector<std::string> labels;
    labels.reserve(g_locoStyles.size() + 1);
    labels.emplace_back("Default Locomotion");
    for (const auto& st : g_locoStyles) {
        const int sup = R::pedLocoSupport(localPed, st.typeIdx);
        if (sup == 1) ++native; else ++other;
        labels.push_back(sup == 1 ? st.name : st.name + " (other body)");
    }
    g_locoBuiltFor = localPed;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_locoStyleLabels = std::move(labels);
    }
    shades::engine::scene_log::event("LOCO", "%d motion types in the game, %d on this body, %d from other bodies",
                                     (int)g_locoStyles.size(), native, other);
}

static void restoreLocoPatches() {
    int back = 0;
    for (const auto& p : g_locoPatches) if (R::restoreLocoPatch(p.at, p.oldVal, p.newVal)) ++back;
    if (!g_locoPatches.empty())
        shades::engine::scene_log::event("LOCO", "handed back %d/%d borrowed motion types", back, (int)g_locoPatches.size());
    g_locoPatches.clear();
}

// Finds a body that has the type and copies its entry onto the player's body.
static bool borrowLoco(void* localPed, const LocoStyle& st) {
    static uintptr_t peds[512];
    const int n = shades::engine::pools::getAllPedPtrs(peds, 512);
    for (int i = 0; i < n; ++i) {
        void* donor = reinterpret_cast<void*>(peds[i]);
        if (donor == localPed || R::pedLocoSupport(donor, st.typeIdx) != 1) continue;
        uintptr_t at = 0;
        uint16_t oldVal = 0, newVal = 0;
        if (R::pedLocoSupport(donor, st.typeIdx, &newVal) != 1) continue;
        if (R::borrowLocoMotionType(localPed, donor, st.typeIdx, at, oldVal)) {
            g_locoPatches.push_back(LocoPatch{ at, oldVal, newVal, st.hash });
            shades::engine::scene_log::event("LOCO", "'%s' 0x%08X borrowed from another body (entry %u)", st.name.c_str(), st.hash, newVal);
            return true;
        }
    }
    shades::engine::scene_log::event("LOCO", "'%s' 0x%08X: no body nearby has it (%d peds checked)", st.name.c_str(), st.hash, n);
    return false;
}

const std::vector<const char*>& moveStyleLabels() {
    static std::vector<const char*> k;
    if (k.empty()) {
        for (const auto& m : kMoveStyles) k.push_back(m.label);
    }
    return k;
}

struct AnimalVocalDef {
    const char* label;
    uint32_t    hash;
};

static const AnimalVocalDef kAnimalVocals[] = {
    { "Bark",     0xD34E35C6u },
    { "Growl",    0xA8DC20C1u },
    { "Roar",     0x530EB520u },
    { "Hiss",     0xDD01E784u },
    { "Attack",   0xC2A65A23u },
    { "Call",     0x6273D2EDu },
    { "Warning",  0xE91F183Cu },
    { "Squawk",   0xB695B5B5u },
    { "Purr",     0xD8AC1E3Au },
    { "Scream",   0xD1956683u },
    { "Snort",    0x891F66F7u },
    { "Idle",     0x71C21326u },
    { "Pain",     0x61F50DC0u }
};

const std::vector<const char*>& animalVocalLabels() {
    static std::vector<const char*> k;
    if (k.empty()) {
        for (const auto& v : kAnimalVocals) k.push_back(v.label);
    }
    return k;
}

namespace {

static bool g_synced = false;
static int  g_curSlot = -1;
static int  g_curGender = -1;
static char g_curAutoGender = 'M';
static int  g_curTattooZone = -1;
static int  g_curAnimCat = -1;
static int  g_prevMorphIdx = -1;

static std::vector<size_t> g_filtWardrobe;
static std::vector<size_t> g_filtOutfits;
static std::vector<size_t> g_filtTattoos;
static std::vector<size_t> g_filtAnims;

// Track recently applied item hashes for custom outfit Save/Load
static std::vector<uint32_t> g_appliedWardrobeHashes;

// Pending catalog animation stream state
static uint32_t g_pendingAnimDict = 0;
static uint32_t g_pendingAnimClip = 0;
static bool     g_pendingAnimLoop = false;
static bool     g_pendingAnimUpper = false;
static int      g_pendingAnimTries = 0;
static uint32_t g_activeAnimDict = 0;

static char detectPedGender(void* localPed) {
    if (!localPed) return 'M';
    return R::isPedFemale(localPed) ? 'F' : 'M';
}

static bool genderMatches(char itemG, int filterIdx, char autoG) {
    if (filterIdx == 1) return true; // All
    char want = (filterIdx == 2) ? 'M' : ((filterIdx == 3) ? 'F' : autoG);
    return (itemG == 'U' || itemG == want);
}

static void rebuildWardrobeFilter(int slotIdx, int genderIdx, char autoG, int& itemIdxRef) {
    g_filtWardrobe.clear();
    const auto& slots = catalog::wardrobeSlots();
    const auto& items = catalog::wardrobeItems();
    if (slots.empty() || items.empty()) return;

    int si = std::clamp(slotIdx, 0, (int)slots.size() - 1);
    const std::string& wantSlot = slots[si];
    std::vector<std::string> labels;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].slot == wantSlot && genderMatches(items[i].gender, genderIdx, autoG)) {
            g_filtWardrobe.push_back(i);
            labels.push_back(items[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No items for slot/gender)");
    if (itemIdxRef >= (int)labels.size()) itemIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_wardrobeItemLabels = std::move(labels);
    }
    g_curSlot = si;
    g_curGender = genderIdx;
    g_curAutoGender = autoG;
}

static void rebuildOutfitFilter(int genderIdx, char autoG, int& outfitIdxRef) {
    g_filtOutfits.clear();
    const auto& outs = catalog::outfits();
    if (outs.empty()) return;
    std::vector<std::string> labels;
    for (size_t i = 0; i < outs.size(); ++i) {
        if (genderMatches(outs[i].gender, genderIdx, autoG)) {
            g_filtOutfits.push_back(i);
            labels.push_back(outs[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No outfits for gender)");
    if (outfitIdxRef >= (int)labels.size()) outfitIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_outfitLabels = std::move(labels);
    }
}

static void rebuildTattooFilter(int zoneIdx, int& itemIdxRef) {
    g_filtTattoos.clear();
    const auto& zones = catalog::tattooZones();
    const auto& items = catalog::tattoos();
    if (zones.empty() || items.empty()) return;

    int zi = std::clamp(zoneIdx, 0, (int)zones.size() - 1);
    const std::string& wantZone = zones[zi];
    std::vector<std::string> labels;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].zone == wantZone) {
            g_filtTattoos.push_back(i);
            labels.push_back(items[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No tattoos in zone)");
    if (itemIdxRef >= (int)labels.size()) itemIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_tattooItemLabels = std::move(labels);
    }
    g_curTattooZone = zi;
}

static void rebuildAnimFilter(int catIdx, int& animIdxRef) {
    g_filtAnims.clear();
    const auto& cats  = catalog::animCategories();
    const auto& anims = catalog::animations();
    if (anims.empty()) return;

    int ci = std::clamp(catIdx, 0, std::max(0, (int)cats.size() - 1));
    std::string wantCat = (!cats.empty()) ? cats[ci] : "All";
    std::vector<std::string> labels;
    for (size_t i = 0; i < anims.size(); ++i) {
        if (ci == 0 || wantCat == "All" || anims[i].category == wantCat) {
            g_filtAnims.push_back(i);
            labels.push_back(anims[i].name);
        }
    }
    if (labels.empty()) labels.push_back("(No animations)");
    if (animIdxRef >= (int)labels.size()) animIdxRef = 0;
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_animLabels = std::move(labels);
    }
    g_curAnimCat = ci;
}

static std::string getOutfitsDir() {
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&getOutfitsDir), &hm) && hm)
    {
        char path[MAX_PATH]{};
        if (GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
            std::string dir(path);
            size_t slash = dir.find_last_of("\\/");
            if (slash != std::string::npos) {
                dir.resize(slash + 1);
                dir += "ShadesOutfits";
                CreateDirectoryA(dir.c_str(), nullptr);
                return dir;
            }
        }
    }
    CreateDirectoryA("scripts\\ShadesOutfits", nullptr);
    return "scripts\\ShadesOutfits";
}

static void syncCatalogOnce(ShadesState& s, char autoG) {
    if (g_synced || !catalog::isLoaded()) return;
    g_synced = true;

    std::vector<std::string> slots = catalog::wardrobeSlots();
    std::vector<std::string> zones = catalog::tattooZones();
    std::vector<std::string> acats = catalog::animCategories();
    std::vector<std::string> morphs;
    for (const auto& m : catalog::bodyMorphs()) {
        morphs.push_back("[" + m.region + "] " + m.name);
    }
    if (slots.empty())  slots.push_back("(None)");
    if (zones.empty())  zones.push_back("(None)");
    if (acats.empty())  acats.push_back("All");
    if (morphs.empty()) morphs.push_back("(None)");

    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_wardrobeSlotLabels = std::move(slots);
        g_tattooZoneLabels   = std::move(zones);
        g_morphLabels        = std::move(morphs);
        g_animCatLabels      = std::move(acats);
    }
    rebuildWardrobeFilter(s.v2WardrobeSlotIdx, s.v2WardrobeGenderIdx, autoG, s.v2WardrobeItemIdx);
    rebuildOutfitFilter(s.v2WardrobeGenderIdx, autoG, s.v2OutfitIdx);
    rebuildTattooFilter(s.v2TattooZoneIdx, s.v2TattooItemIdx);
    rebuildAnimFilter(s.v2AnimCatIdx, s.v2AnimIdx);
}

// ---- Tattoos ----
// The outfit-stream call alone reported success but tattoos never showed (playtest 2026-12-09, face ones too).
// Tattoos look like owned inventory items in GTA VI (the parlors sell them), so we also add + equip the item
// through the same verified inventory request the carry bags use, and log what the game reports a moment later.
constexpr uint64_t kNatGetItemslotKitForPed = 0x8822848B713C385EULL;   // _GET_ITEMSLOT_KIT_FOR_PED(ped, slot) -> kit

struct TattooCheck {
    bool     pending = false;
    DWORD    dueMs = 0;
    uint32_t itemHash = 0, catHash = 0, before = 0;
    std::string name;
};
static TattooCheck g_tatCheck;

static uint32_t readSlotKit(Ped ped, uint32_t catHash) {
    if (!catHash || !shviIsNativeAvailable(kNatGetItemslotKitForPed)) return 0u;
    return static_cast<uint32_t>(shvi::invoke<int>(kNatGetItemslotKitForPed, ped, static_cast<int>(catHash)));
}

static void applyTattoo(void* localPed, Ped player, const catalog::TattooItemEntry& t) {
    const uint32_t before = readSlotKit(player, t.catHash);
    const bool mp  = R::streamAndApplyMetapedItem(localPed, t.itemHash, 0u, true);
    const bool add = R::invAddItem(localPed, t.itemHash, 1u);
    const bool eq  = R::invEquipItem(localPed, t.itemHash);
    shades::engine::scene_log::event("TATTOO", "apply '%s' item=0x%08X slot=0x%08X | outfit=%d invAdd=%d invEquip=%d | slotKit before=0x%08X",
        t.name.c_str(), t.itemHash, t.catHash, mp ? 1 : 0, add ? 1 : 0, eq ? 1 : 0, before);
    g_tatCheck.pending  = true;
    g_tatCheck.dueMs    = GetTickCount() + 1500;
    g_tatCheck.itemHash = t.itemHash;
    g_tatCheck.catHash  = t.catHash;
    g_tatCheck.before   = before;
    g_tatCheck.name     = t.name;
    pushToast(std::string((mp || add || eq) ? "Applying Tattoo: " : "Tattoo skipped: ") + t.name);
}

static void tickTattooCheck(Ped player) {
    if (!g_tatCheck.pending || (int)(GetTickCount() - g_tatCheck.dueMs) < 0) return;
    g_tatCheck.pending = false;
    const uint32_t after = readSlotKit(player, g_tatCheck.catHash);
    shades::engine::scene_log::event("TATTOO", "check '%s' slotKit after=0x%08X (%s)", g_tatCheck.name.c_str(), after,
        after == g_tatCheck.itemHash ? "EQUIPPED" : (after != g_tatCheck.before ? "slot changed" : "unchanged"));
}

// ---- Body shape ------------------------------------------------------------------------------------------------
// Disassembly of the game's apply (0x27AB9E0, 2026-12-10) shows it first writes the body's own default values back
// into the morph map, then rebuilds the body. The old order (write, then apply) let apply wipe what we wrote, which
// is why the sliders looked dead. Now: write, apply, write again, then a keep-on check puts the values back
// whenever the game rebuilds the body (outfit change, cutscene, reload). Sliders apply as they move.
static void*    g_morphPed      = nullptr;   // body the values were last put on
static uint64_t g_morphLogModel = 0;         // model whose morph map was logged
static int      g_morphMapCount = -2;        // morphs in that body's map (-1 no map / unreadable, -2 not read yet)
static DWORD    g_nextMorphKeep = 0;
static DWORD    g_nextLiveMorph = 0;
static int      g_morphReapplies = 0;
static float    g_lastScaleSeen = -1.0f;
static DWORD    g_nextLiveScale = 0;

static void writeStoredMorphs(void* ped, const ShadesState& s) {
    const auto& morphs = catalog::bodyMorphs();
    // 0 means "game default": apply already put the body's own value back, so only edited morphs are written.
    // (Writing 0.0 used to flatten keys whose default is 0.45 / 0.6 / 1.0.)
    for (size_t i = 0; i < morphs.size() && i < s.v2MorphValues.size(); ++i)
        if (morphs[i].exprHash && std::fabs(s.v2MorphValues[i]) > 0.001f) R::setPedBodyMorph(ped, morphs[i].exprHash, s.v2MorphValues[i]);
}

// Once per character model: which of the 27 catalog morphs this body really has (ShadesScene.log, BODYSHAPE).
static void logMorphMapOnce(void* ped) {
    const uint64_t mh = R::getEntityModelHash64(ped);
    if (mh == g_morphLogModel && g_morphMapCount != -2) return;
    g_morphLogModel = mh;
    static uint32_t hs[512];
    static float    vs[512];
    const int n = R::listPedBodyMorphs(ped, hs, vs, 512);
    g_morphMapCount = n;
    namespace SL = shades::engine::scene_log;
    if (n < 0) { SL::event("BODYSHAPE", "model %016llX: no readable body morph map", (unsigned long long)mh); return; }
    const auto& morphs = catalog::bodyMorphs();
    int found = 0;
    std::string missing, extra;
    for (const auto& m : morphs) {
        bool has = false;
        for (int i = 0; i < n && !has; ++i) has = hs[i] == m.exprHash;
        if (has) ++found; else if (missing.size() < 160) missing += (missing.empty() ? "" : ", ") + m.name;
    }
    int shown = 0;
    for (int i = 0; i < n && shown < 16; ++i) {
        bool known = false;
        for (const auto& m : morphs) if (m.exprHash == hs[i]) { known = true; break; }
        if (known) continue;
        char b[32];
        std::snprintf(b, sizeof(b), "%08X=%.2f ", hs[i], vs[i]);
        extra += b;
        ++shown;
    }
    SL::event("BODYSHAPE", "model %016llX: %d morphs in its map, %d/%d menu morphs present%s%s%s%s",
              (unsigned long long)mh, n, found, (int)morphs.size(),
              missing.empty() ? "" : " | missing: ", missing.c_str(), extra.empty() ? "" : " | other keys: ", extra.c_str());
}

// 2026-12-11: 0x27AB9E0 turned out to be the ped-creation reset (its only game caller is ped setup 0x1182DC0): it
// writes the defaults back and queues no rebuild, so it never showed our values, and calling it ~14x/s (Pulse)
// crashed the game (int3 at GAME+0x55AA57A on a worker thread). The game itself writes morph values through the
// setter and then queues a MetaPed rebuild (0x118DD90 -> 0x118DF40). Default is now "write only"; the old reset
// is opt-in (Body Refresh Method) and limited to twice a second.
static DWORD g_nextEngineReset   = 0;
static DWORD g_rebuildHoldUntil  = 0;   // Rebuild Test: keep writing values while the game rebuilds the body
static DWORD g_rebuildHoldStart  = 0;

static void applyAllStoredMorphs(void* localPed, const ShadesState& s) {
    if (!localPed) return;
    logMorphMapOnce(localPed);
    writeStoredMorphs(localPed, s);
    body_sculptor::writeAll(localPed, s);
    const DWORD now = GetTickCount();
    if (s.bodyRefreshMode == 1 && (int)(now - g_nextEngineReset) >= 0) {
        g_nextEngineReset = now + 500;
        R::applyPedBodyMorphs(localPed);
        writeStoredMorphs(localPed, s);   // the reset restores the body's defaults first: put ours back on top
        body_sculptor::writeAll(localPed, s);
    }
    g_morphPed = localPed;
    g_nextMorphKeep = now + 300;
}

static bool anyStoredMorph(const ShadesState& s) {
    for (float v : s.v2MorphValues) if (std::fabs(v) > 0.001f) return true;
    return false;
}

// Puts the values back when the game rebuilt the body (or the player became another character).
static void tickMorphKeep(void* localPed, const ShadesState& s) {
    const DWORD now = GetTickCount();
    if (!localPed || (int)(now - g_nextMorphKeep) < 0) return;
    g_nextMorphKeep = now + 300;
    if (!anyStoredMorph(s)) { g_morphPed = localPed; return; }
    bool drift = localPed != g_morphPed;
    if (!drift) {
        const auto& morphs = catalog::bodyMorphs();
        for (size_t i = 0; i < morphs.size() && i < s.v2MorphValues.size() && !drift; ++i) {
            if (std::fabs(s.v2MorphValues[i]) <= 0.001f || !morphs[i].exprHash) continue;
            float cur = 0.0f;
            if (R::getPedBodyMorph(localPed, morphs[i].exprHash, cur) && std::fabs(cur - s.v2MorphValues[i]) > 0.02f) drift = true;
        }
    }
    if (!drift) return;
    const bool newBody = localPed != g_morphPed;
    applyAllStoredMorphs(localPed, s);
    ++g_morphReapplies;
    if (newBody || g_morphReapplies <= 3 || (g_morphReapplies % 25) == 0)
        shades::engine::scene_log::event("BODYSHAPE", "%s - body morphs put back (#%d)",
                                         newBody ? "new character body" : "the game reset the body", g_morphReapplies);
}

} // namespace

void tick(ShadesState& s, HudSnapshot& snap, Ped player) {
    void* localPed = R::getLocalPlayerPed();
    tickTattooCheck(player);
    char autoG = detectPedGender(localPed);
    syncCatalogOnce(s, autoG);

    if (g_synced) {
        bool genderChanged = (s.v2WardrobeGenderIdx != g_curGender) ||
                             (s.v2WardrobeGenderIdx == 0 && autoG != g_curAutoGender);
        if (s.v2WardrobeSlotIdx != g_curSlot || genderChanged) {
            rebuildWardrobeFilter(s.v2WardrobeSlotIdx, s.v2WardrobeGenderIdx, autoG, s.v2WardrobeItemIdx);
        }
        if (genderChanged) {
            rebuildOutfitFilter(s.v2WardrobeGenderIdx, autoG, s.v2OutfitIdx);
        }
        if (s.v2TattooZoneIdx != g_curTattooZone) {
            rebuildTattooFilter(s.v2TattooZoneIdx, s.v2TattooItemIdx);
        }
        if (s.v2AnimCatIdx != g_curAnimCat) {
            rebuildAnimFilter(s.v2AnimCatIdx, s.v2AnimIdx);
        }

        // Sync displayed morph slider value when switching which morph is selected
        int mi = std::clamp(s.v2MorphIdx, 0, (int)s.v2MorphValues.size() - 1);
        if (mi != g_prevMorphIdx) {
            g_prevMorphIdx = mi;
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            g_state.v2MorphValue = s.v2MorphValues[mi];
        } else if (localPed) {
            // Live slider: moving "Morph Intensity" reshapes the body right away (no Apply press needed).
            const auto& morphs = catalog::bodyMorphs();
            const DWORD now = GetTickCount();
            if (mi < (int)morphs.size() && (int)(now - g_nextLiveMorph) >= 0) {
                const float val = std::clamp(s.v2MorphValue, morphs[mi].minVal, morphs[mi].maxVal);
                if (std::fabs(val - s.v2MorphValues[mi]) > 0.001f) {
                    g_nextLiveMorph = now + 60;
                    s.v2MorphValues[mi] = val;
                    {
                        std::lock_guard<std::recursive_mutex> lk(g_mutex);
                        g_state.v2MorphValues[mi] = val;
                    }
                    applyAllStoredMorphs(localPed, s);
                }
            }
        }

        // Live body scale: the slider applies as it moves (the first value seen is only remembered).
        if (localPed) {
            const float sc = std::clamp(s.v2PedScale, 0.5f, 2.0f);
            const DWORD now = GetTickCount();
            if (g_lastScaleSeen < 0.0f) g_lastScaleSeen = sc;
            else if (std::fabs(sc - g_lastScaleSeen) > 0.001f && (int)(now - g_nextLiveScale) >= 0) {
                g_nextLiveScale = now + 80;
                g_lastScaleSeen = sc;
                R::setPedMetabolismScale(localPed, sc);
            }
        }
        tickMorphKeep(localPed, s);

        if (localPed && localPed != g_locoBuiltFor && (int)(GetTickCount() - g_nextLocoBuild) >= 0) {
            g_nextLocoBuild = GetTickCount() + 3000;
            buildLocoStyles(localPed);
        }
    }

    // Body Sculptor: per-part edits, pulse, Muscle/Fat offsets and its own keep-on check.
    if (body_sculptor::tick(s, snap, localPed) && localPed) applyAllStoredMorphs(localPed, s);

    // Rebuild Test: the default outfit was just put on, which makes the game rebuild the body. Write our values
    // every tick while that runs so the rebuild finds them, then report whether they are still in the map.
    if (g_rebuildHoldUntil && localPed) {
        writeStoredMorphs(localPed, s);
        body_sculptor::writeAll(localPed, s);
        if ((int)(GetTickCount() - g_rebuildHoldUntil) >= 0) {
            g_rebuildHoldUntil = 0;
            shades::engine::scene_log::event("BODYSHAPE", "rebuild test finished after %u ms - values held; did the body change? (tell Claude)",
                                             (unsigned)(GetTickCount() - g_rebuildHoldStart));
            pushToast("Rebuild test done - did the body shape change?");
        }
    }

    // Async streaming for 113 catalog animations
    if (g_pendingAnimDict != 0) {
        shades::engine::ScriptCtxGuard ctx;
        if (ctx.active()) {
            if (N::STREAMING::HAS_ANIM_DICT_LOADED(g_pendingAnimDict)) {
                if (!g_pendingAnimUpper) FW::CLEAR_PED_TASKS(player, false);
                uint64_t flags = (g_pendingAnimLoop ? 1ULL : 0ULL) | (g_pendingAnimUpper ? 48ULL : 0ULL);
                FW::TASK_PLAY_ANIM(player, g_pendingAnimDict, g_pendingAnimClip, 0.25f, 0.25f, -1, flags, 0.0f, 1.0f);
                if (g_activeAnimDict != 0 && g_activeAnimDict != g_pendingAnimDict) {
                    N::STREAMING::REMOVE_ANIM_DICT(g_activeAnimDict);
                }
                g_activeAnimDict = g_pendingAnimDict;
                g_pendingAnimDict = 0;
                pushToast("Animation playing!");
            } else if (++g_pendingAnimTries >= 180) {
                g_pendingAnimDict = 0;
                pushToast("Animation stream timed out");
            } else if ((g_pendingAnimTries % 30) == 0) {
                N::STREAMING::REQUEST_ANIM_DICT(g_pendingAnimDict);
            }
        }
    }
}

bool handleAction(ActionId act, ShadesState& s, Ped player) {
    void* localPed = R::getLocalPlayerPed();
    switch (act) {
        case ActionId::V2WardrobeApplyItem: {
            if (g_filtWardrobe.empty() || !localPed) { pushToast("Wardrobe catalog loading..."); return true; }
            int idx = std::clamp(s.v2WardrobeItemIdx, 0, (int)g_filtWardrobe.size() - 1);
            const auto& item = catalog::wardrobeItems()[g_filtWardrobe[idx]];
            bool ok = R::streamAndApplyMetapedItem(localPed, item.itemHash, 0u, true);
            if (ok) {
                g_appliedWardrobeHashes.push_back(item.itemHash);
                if (g_appliedWardrobeHashes.size() > 32) g_appliedWardrobeHashes.erase(g_appliedWardrobeHashes.begin());
            }
            pushToast(std::string(ok ? "Streaming & Equipping: " : "Wardrobe apply skipped: ") + item.name);
            return true;
        }
        case ActionId::V2WardrobeRemoveSlot: {
            if (g_filtWardrobe.empty()) { pushToast("Select a slot first"); return true; }
            const auto& item = catalog::wardrobeItems()[g_filtWardrobe[0]];
            bool ok = R::removeMetapedCategory(ShviGuid{ player.lo, player.hi }, item.catHash);
            pushToast(std::string(ok ? "Removed slot: " : "Could not remove slot: ") + item.slot);
            return true;
        }
        case ActionId::V2WardrobeRandomize: {
            if (!localPed || !catalog::isLoaded()) { pushToast("Catalog still loading..."); return true; }
            static const char* kRandSlots[] = { "hair", "hats", "shades", "jackets", "shirts", "pants", "shoes" };
            char autoG = detectPedGender(localPed);
            const auto& all = catalog::wardrobeItems();
            int applied = 0;
            g_appliedWardrobeHashes.clear();
            for (const char* sl : kRandSlots) {
                std::vector<uint32_t> cands;
                for (const auto& it : all) {
                    if (it.slot == sl && genderMatches(it.gender, s.v2WardrobeGenderIdx, autoG)) {
                        cands.push_back(it.itemHash);
                    }
                }
                if (!cands.empty()) {
                    uint32_t pick = cands[static_cast<size_t>(std::rand()) % cands.size()];
                    if (R::streamAndApplyMetapedItem(localPed, pick, 0u, true)) {
                        g_appliedWardrobeHashes.push_back(pick);
                        ++applied;
                    }
                }
            }
            pushToast("Randomized outfit (" + std::to_string(applied) + " pieces streaming)!");
            return true;
        }
        case ActionId::V2OutfitApply: {
            if (g_filtOutfits.empty() || !localPed) { pushToast("Outfit catalog loading..."); return true; }
            int idx = std::clamp(s.v2OutfitIdx, 0, (int)g_filtOutfits.size() - 1);
            const auto& o = catalog::outfits()[g_filtOutfits[idx]];
            bool ok = R::streamAndApplyMetapedItem(localPed, o.hash, 0u, false);
            pushToast(std::string(ok ? "Applying Outfit: " : "Outfit skipped: ") + o.name);
            return true;
        }
        case ActionId::V2OutfitStripBase: {
            if (localPed) R::streamAndApplyMetapedItem(localPed, R::hashes::kOutfitStripBase, 0u, false);
            pushToast("Applied base body outfit");
            return true;
        }
        case ActionId::V2OutfitStripUnderwear: {
            if (localPed) R::streamAndApplyMetapedItem(localPed, R::hashes::kOutfitStripUnderwear, 0u, false);
            pushToast("Stripped to underwear");
            return true;
        }
        case ActionId::V2OutfitRestoreDefault: {
            if (localPed) R::streamAndApplyMetapedItem(localPed, R::hashes::kOutfitDefault, 0u, false);
            pushToast("Restored default outfit");
            return true;
        }
        case ActionId::V2OutfitSaveCustom: {
            int slot = std::clamp(s.v2CustomOutfitSlot, 1, 10);
            std::string path = getOutfitsDir() + "\\outfit_" + std::to_string(slot) + ".txt";
            std::ofstream ofs(path);
            if (!ofs.is_open()) { pushToast("Failed to save outfit slot " + std::to_string(slot)); return true; }
            for (uint32_t h : g_appliedWardrobeHashes) ofs << "item " << std::hex << h << "\n";
            const auto& morphs = catalog::bodyMorphs();
            for (size_t i = 0; i < morphs.size() && i < s.v2MorphValues.size(); ++i) {
                if (std::fabs(s.v2MorphValues[i]) > 0.001f) {
                    ofs << "morph " << std::dec << i << " " << s.v2MorphValues[i] << "\n";
                }
            }
            ofs << "scale " << std::dec << s.v2PedScale << "\n";
            pushToast("Saved custom outfit to Slot #" + std::to_string(slot));
            return true;
        }
        case ActionId::V2OutfitLoadCustom: {
            if (!localPed) return true;
            int slot = std::clamp(s.v2CustomOutfitSlot, 1, 10);
            std::string path = getOutfitsDir() + "\\outfit_" + std::to_string(slot) + ".txt";
            std::ifstream ifs(path);
            if (!ifs.is_open()) { pushToast("No saved outfit in Slot #" + std::to_string(slot)); return true; }
            std::string line;
            int itemsLoaded = 0;
            g_appliedWardrobeHashes.clear();
            s.v2MorphValues.fill(0.0f);
            const auto& morphs = catalog::bodyMorphs();
            while (std::getline(ifs, line)) {
                std::istringstream iss(line);
                std::string kind;
                iss >> kind;
                if (kind == "item") {
                    uint32_t h = 0;
                    if ((iss >> std::hex >> h) && h != 0 && itemsLoaded < 32) {
                        R::streamAndApplyMetapedItem(localPed, h, 0u, true);
                        g_appliedWardrobeHashes.push_back(h);
                        ++itemsLoaded;
                    }
                } else if (kind == "morph") {
                    size_t idx = 0; float val = 0.0f;
                    if ((iss >> idx >> val) && std::isfinite(val) && idx < s.v2MorphValues.size()) {
                        float lo = -1.0f, hi = 1.0f;
                        if (idx < morphs.size()) { lo = morphs[idx].minVal; hi = morphs[idx].maxVal; }
                        s.v2MorphValues[idx] = std::clamp(val, lo, hi);
                    }
                } else if (kind == "scale") {
                    float sc = 1.0f;
                    if ((iss >> sc) && std::isfinite(sc)) {
                        s.v2PedScale = std::clamp(sc, 0.5f, 2.0f);
                        R::setPedMetabolismScale(localPed, s.v2PedScale);
                    }
                }
            }
            applyAllStoredMorphs(localPed, s);
            g_prevMorphIdx = -1;
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_state.v2MorphValues = s.v2MorphValues;
                g_state.v2PedScale = s.v2PedScale;
            }
            pushToast("Loaded Outfit Slot #" + std::to_string(slot) + " (" + std::to_string(itemsLoaded) + " items)");
            return true;
        }
        case ActionId::V2EquipCarryBag: {
            if (!localPed) return true;
            constexpr int n = (int)(sizeof(kCarryBags) / sizeof(kCarryBags[0]));
            const auto& b = kCarryBags[std::clamp(s.v2CarryBagIdx, 0, n - 1)];
            bool ok = R::invEquipCarryBag(localPed, b.itemHash);
            pushToast(std::string(ok ? "Equipped 3D Bag: " : "Bag equip attempt: ") + b.label);
            return true;
        }
        case ActionId::V2RemoveCarryBag: {
            R::removeMetapedCategory(ShviGuid{ player.lo, player.hi }, R::hashes::kCatDuffelBag);
            R::removeMetapedCategory(ShviGuid{ player.lo, player.hi }, R::hashes::kCatBackpack);
            R::removeMetapedCategory(ShviGuid{ player.lo, player.hi }, R::hashes::kCatBags3D);
            R::removeMetapedCategory(ShviGuid{ player.lo, player.hi }, R::hashes::kCatBackGear);
            pushToast("Removed equipped carry bags");
            return true;
        }
        case ActionId::V2TattooApply: {
            if (g_filtTattoos.empty() || !localPed) { pushToast("Tattoo catalog loading..."); return true; }
            int idx = std::clamp(s.v2TattooItemIdx, 0, (int)g_filtTattoos.size() - 1);
            applyTattoo(localPed, player, catalog::tattoos()[g_filtTattoos[idx]]);
            return true;
        }
        case ActionId::V2TattooRemoveZone: {
            if (g_filtTattoos.empty()) { pushToast("Select a tattoo zone first"); return true; }
            const auto& t = catalog::tattoos()[g_filtTattoos[0]];
            bool ok = R::removeMetapedCategory(ShviGuid{ player.lo, player.hi }, t.catHash);
            pushToast(std::string(ok ? "Cleared tattoos in zone: " : "Could not clear zone: ") + t.zone);
            return true;
        }
        case ActionId::V2MorphApplyCurrent: {
            const auto& morphs = catalog::bodyMorphs();
            if (morphs.empty() || !localPed) { pushToast("Body morphs loading..."); return true; }
            int idx = std::clamp(s.v2MorphIdx, 0, (int)morphs.size() - 1);
            float val = std::clamp(s.v2MorphValue, morphs[idx].minVal, morphs[idx].maxVal);
            if (idx < (int)s.v2MorphValues.size()) s.v2MorphValues[idx] = val;
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_state.v2MorphValues = s.v2MorphValues;
            }
            applyAllStoredMorphs(localPed, s);
            float back = 0.0f;
            const bool has = R::getPedBodyMorph(localPed, morphs[idx].exprHash, back);
            char msg[160]{};
            if (has || g_morphMapCount < 0)
                std::snprintf(msg, sizeof(msg), "Morph: %s = %.2f", morphs[idx].name.c_str(), val);
            else
                std::snprintf(msg, sizeof(msg), "Morph: %s = %.2f - this body has no '%s' morph (see ShadesScene.log)",
                              morphs[idx].name.c_str(), val, morphs[idx].name.c_str());
            pushToast(msg);
            return true;
        }
        case ActionId::BodyRebuildTest: {
            if (!localPed) { pushToast("No player body found"); return true; }
            if (!anyStoredMorph(s) && !body_sculptor::active(s)) {
                pushToast("Set a Body Part amount first (Body Sculptor), then run the test");
                return true;
            }
            writeStoredMorphs(localPed, s);
            body_sculptor::writeAll(localPed, s);
            const bool ok = R::streamAndApplyMetapedItem(localPed, R::hashes::kOutfitDefault, 0u, false);
            g_rebuildHoldStart = GetTickCount();
            g_rebuildHoldUntil = g_rebuildHoldStart + 4000;
            shades::engine::scene_log::event("BODYSHAPE", "rebuild test: default outfit %s, holding sculpt values for 4 s",
                                             ok ? "requested" : "request FAILED");
            pushToast(ok ? "Rebuilding your body with the default outfit - watch the shape for 4 s"
                         : "Could not request the outfit rebuild (see ShadesScene.log)");
            return true;
        }
        case ActionId::V2MorphResetAll: {
            s.v2MorphValues.fill(0.0f);
            s.v2MorphValue = 0.0f;
            s.v2PedScale = 1.0f;
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_state.v2MorphValues = s.v2MorphValues;
                g_state.v2MorphValue = 0.0f;
                g_state.v2PedScale = 1.0f;
            }
            if (localPed) {
                applyAllStoredMorphs(localPed, s);
                R::setPedMetabolismScale(localPed, 1.0f);
            }
            pushToast("Body morphs & scale back to the game default");
            return true;
        }
        case ActionId::V2MorphPresetAthletic:
        case ActionId::V2MorphPresetHulk:
        case ActionId::V2MorphPresetCurvy: {
            const auto& morphs = catalog::bodyMorphs();
            if (morphs.empty() || !localPed) return true;
            s.v2MorphValues.fill(0.0f);
            for (size_t i = 0; i < morphs.size() && i < s.v2MorphValues.size(); ++i) {
                const std::string& nm = morphs[i].name;
                if (act == ActionId::V2MorphPresetAthletic) {
                    if (nm.find("Abs") != std::string::npos || nm.find("Shoulders") != std::string::npos ||
                        nm.find("Chest") != std::string::npos || nm.find("Bicep") != std::string::npos ||
                        nm.find("Back") != std::string::npos) s.v2MorphValues[i] = 0.75f;
                    else if (nm.find("Waist") != std::string::npos || nm.find("Belly") != std::string::npos) s.v2MorphValues[i] = -0.35f;
                } else if (act == ActionId::V2MorphPresetHulk) {
                    if (nm.find("Waist") != std::string::npos || nm.find("Belly") != std::string::npos) s.v2MorphValues[i] = 0.25f;
                    else s.v2MorphValues[i] = std::min(1.35f, morphs[i].maxVal);
                } else if (act == ActionId::V2MorphPresetCurvy) {
                    if (nm.find("Hip") != std::string::npos || nm.find("Thigh") != std::string::npos ||
                        nm.find("Butt") != std::string::npos || nm.find("Chest") != std::string::npos ||
                        nm.find("Breast") != std::string::npos) s.v2MorphValues[i] = 1.0f;
                    else if (nm.find("Waist") != std::string::npos) s.v2MorphValues[i] = -0.55f;
                }
            }
            applyAllStoredMorphs(localPed, s);
            {
                const int sel = std::clamp(s.v2MorphIdx, 0, (int)s.v2MorphValues.size() - 1);
                s.v2MorphValue = s.v2MorphValues[sel];          // keep the live slider in step with the preset
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                g_state.v2MorphValues = s.v2MorphValues;
                g_state.v2MorphValue  = s.v2MorphValue;
            }
            pushToast(act == ActionId::V2MorphPresetHulk ? "Applied Bodybuilder / Hulk Morph Preset!"
                    : (act == ActionId::V2MorphPresetCurvy ? "Applied Curvy Morph Preset!" : "Applied Athletic Morph Preset!"));
            return true;
        }
        case ActionId::V2ApplyPedScale: {
            if (!localPed) return true;
            float sc = std::clamp(s.v2PedScale, 0.5f, 2.0f);
            bool ok = R::setPedMetabolismScale(localPed, sc);
            g_lastScaleSeen = sc;
            char msg[64]{};
            std::snprintf(msg, sizeof(msg), ok ? "Applied Ped Scale: %.2fx" : "Scale applied (%.2fx)", sc);
            pushToast(msg);
            return true;
        }
        case ActionId::V2PlayCatalogAnim: {
            if (g_filtAnims.empty()) { pushToast("Animations catalog loading..."); return true; }
            int idx = std::clamp(s.v2AnimIdx, 0, (int)g_filtAnims.size() - 1);
            const auto& a = catalog::animations()[g_filtAnims[idx]];
            g_pendingAnimDict  = a.dictHash;
            g_pendingAnimClip  = a.clipHash;
            g_pendingAnimLoop  = a.looped || s.loopEmote;
            g_pendingAnimUpper = a.upperBody || s.upperBodyOnly;
            g_pendingAnimTries = 0;
            {
                shades::engine::ScriptCtxGuard ctx;
                N::STREAMING::REQUEST_ANIM_DICT(g_pendingAnimDict);
            }
            pushToast("Streaming anim: " + a.name);
            return true;
        }
        case ActionId::V2StopCatalogAnim: {
            g_pendingAnimDict = 0;
            FW::CLEAR_PED_TASKS(player, false);
            if (g_activeAnimDict) {
                N::STREAMING::REMOVE_ANIM_DICT(g_activeAnimDict);
                g_activeAnimDict = 0;
            }
            pushToast("Stopped animation");
            return true;
        }
        case ActionId::V2ApplyMoveStyle: {
            if (!localPed) return true;
            if (g_locoStyles.empty()) {   // motion type table unreadable in this build: the old fixed list
                constexpr int n = (int)(sizeof(kMoveStyles) / sizeof(kMoveStyles[0]));
                const auto& m = kMoveStyles[std::clamp(s.v2MoveStyleIdx, 0, n - 1)];
                if (m.hash == 0u) R::resetPedMovementStyle(localPed);
                else              R::setPedMovementStyle(localPed, m.hash);
                pushToast(std::string("Movement Style: ") + m.label);
                return true;
            }
            const int idx = std::clamp(s.v2MoveStyleIdx, 0, (int)g_locoStyles.size());
            if (idx == 0) { R::resetPedMovementStyle(localPed); pushToast("Movement Style: Default"); return true; }
            const LocoStyle& st = g_locoStyles[(size_t)idx - 1];
            const int sup = R::pedLocoSupport(localPed, st.typeIdx);
            bool borrowed = false;
            if (sup == 0) {
                borrowed = borrowLoco(localPed, st);
                if (!borrowed) {
                    pushToast(st.name + ": no character nearby has this style to borrow - try near other people");
                    return true;
                }
            }
            R::setPedMovementStyle(localPed, st.hash);
            shades::engine::scene_log::event("LOCO", "style '%s' 0x%08X applied (%s)", st.name.c_str(), st.hash,
                                             sup == 1 ? "own body" : (borrowed ? "borrowed" : "unknown support"));
            pushToast("Movement Style: " + st.name + (borrowed ? " (borrowed from another body)" : ""));
            return true;
        }
        case ActionId::V2ResetMoveStyle: {
            if (localPed) R::resetPedMovementStyle(localPed);
            restoreLocoPatches();
            pushToast("Movement style reset to default");
            return true;
        }
        case ActionId::V2PlayAnimalVocal: {
            if (!localPed) return true;
            constexpr int n = (int)(sizeof(kAnimalVocals) / sizeof(kAnimalVocals[0]));
            const auto& v = kAnimalVocals[std::clamp(s.v2AnimalVocalIdx, 0, n - 1)];
            bool ok = R::playAnimalVocalization(localPed, v.hash);
            pushToast(std::string(ok ? "Animal Vocal: " : "Morph into an animal first for: ") + v.label);
            return true;
        }
        default:
            return false;
    }
}

void shutdown() {
    if (!g_locoPatches.empty()) {
        if (void* p = R::getLocalPlayerPed()) R::resetPedMovementStyle(p);
        restoreLocoPatches();
    }
    g_pendingAnimDict = 0;
    if (g_activeAnimDict) {
        N::STREAMING::REMOVE_ANIM_DICT(g_activeAnimDict);
        g_activeAnimDict = 0;
    }
}

} // namespace shades::features::wardrobe_morphs
