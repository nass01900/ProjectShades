#pragma once

// ============================================================================
// ShadesMenu v2.0 — Direct RAGE Engine Abstraction Layer
//
// Zero-fwScriptGuid direct C++ invocation of verified GTA VI (darner-image)
// engine internals, modeled for maximum runtime stability alongside DLSS FG.
// Every function validates module bounds, pointer ranges, and runs inside a
// pure C-ABI SEH guard so no engine edge case can ever crash the process.
// ============================================================================

#include "scripthook_vi.h"

#include <cstdint>
#include <vector>

namespace shades::engine::rage {

// Verified engine constants
namespace hashes {
    // Real TV Arcade Zombies + Relationship Groups
    constexpr uint64_t kZombiePedMale1        = 0xFBC06C02C6060292ULL; // ag_beuz_m_00
    constexpr uint64_t kZombiePedFemale1      = 0xCF33E8150110E5C8ULL; // ag_beuz_f_00
    constexpr uint64_t kZombiePedMale2        = 0x45AB7E764CE674A0ULL; // ag_beuz_m_01
    // Disassembly-verified from is_ped_protag_male (0x4B31A90) & is_ped_protag_female (0x4B31AF0):
    constexpr uint64_t kProtagModelJason      = 0xFBF1DAE41545B75DULL; // Jason (Male, Protag A)
    constexpr uint64_t kProtagModelLucia      = 0x6B13B6B43F959856ULL; // Lucia (Female, Protag B)
    constexpr uint64_t kProtagModel0          = kProtagModelJason;
    constexpr uint64_t kProtagModel1          = kProtagModelLucia;

    constexpr uint32_t kRelGroupZombie        = 0x00F2BFE2u;
    constexpr uint32_t kRelGroupPlayer        = 0x6F0783F5u;
    constexpr uint32_t kRelGroupCompanion     = 0x880E50D5u;
    constexpr uint32_t kRelGroupHatesPlayer   = 0x84DCFAADu;
    constexpr uint32_t kRelGroupCop           = 0xA49E591Cu;

    // Inventory & Currency
    constexpr uint32_t kCurrencyCash          = 0x7C407083u;
    constexpr uint32_t kSlotCashWallet        = 0x545AA73Au;
    constexpr uint32_t kSlotCashBank          = 0x3CC9BCDCu;
    constexpr uint32_t kSlotCashPocket        = 0x96F2DE61u;
    constexpr uint32_t kReasonAddItem         = 0xBC9403C8u;
    constexpr uint32_t kReasonAddWeapon       = 0xE5191663u;
    constexpr uint32_t kSlotDefault           = 0xA1212100u;
    constexpr uint32_t kSlotDuffelBag         = 0xADD53A2Du;
    constexpr uint32_t kWepCategory           = 0x26A8A803u;

    // MetaPed / Outfits / Body Morphs
    constexpr uint32_t kMetapedExprNsPrefix   = 0x833288FBu;
    constexpr uint32_t kMetapedDefaultVar     = 0x44E21C90u;
    constexpr uint32_t kOutfitDefault         = 0x2F6863DDu;
    constexpr uint32_t kOutfitStripBase       = 0x64A56FFBu;
    constexpr uint32_t kOutfitStripUnderwear  = 0x0B06CC3Au;
    constexpr uint32_t kCatDuffelBag          = 0x9EE0C21Au;
    constexpr uint32_t kCatBackpack           = 0xA0D27180u;
    constexpr uint32_t kCatBags3D             = 0x36F78B53u;

    // 9 Carry Bag Item Hashes
    constexpr uint32_t kBagBackpack           = 0x2EE67FFCu;
    constexpr uint32_t kBagDuffel             = 0x65BBF8FBu;
    constexpr uint32_t kBagStash              = 0x8C703474u;
    constexpr uint32_t kBagExplosives         = 0x07152EAEu;
    constexpr uint32_t kBagTote               = 0x40EF866Bu;
    constexpr uint32_t kBagBriefcase          = 0xEE36F420u;
    constexpr uint32_t kBagCooler             = 0x6D43D8E2u;
    constexpr uint32_t kBagCrate              = 0x95BFFB5Eu;
    constexpr uint32_t kBagWallet             = 0x396F1939u;

    // MetaPed 3D Visual Bag Hashes (instant visible 3D back/duffel meshes)
    constexpr uint32_t kMpBagBackpackM        = 0xB8574B4Cu;
    constexpr uint32_t kMpBagBackpackF        = 0x80A5EFC3u;
    constexpr uint32_t kMpBagDuffelM0         = 0xDBF0A6D5u;
    constexpr uint32_t kMpBagDuffelM1         = 0x22573335u;
    constexpr uint32_t kMpBagDuffelM2         = 0x13469514u;
    constexpr uint32_t kMpBagDuffelM3         = 0xD92A3084u;
    constexpr uint32_t kMpBagDuffelF0         = 0xC4EC49E0u;
    constexpr uint32_t kMpBagDuffelF1         = 0xEB811709u;
    constexpr uint32_t kMpBagDuffelF2         = 0x9000E03Au;
    constexpr uint32_t kMpBagDuffelF3         = 0x6FF3ABFAu;
    constexpr uint32_t kMpBagLoot0            = 0x00E75D4Au;
    constexpr uint32_t kMpBagLoot1            = 0x02AB3BFEu;
    constexpr uint32_t kMpBagLoot2            = 0x03C32022u;
    constexpr uint32_t kCatBackGear           = 0xAC82AD6Bu;

    // Stats & Temperament
    constexpr uint32_t kStatPrefixProtagA     = 0x25350E5Cu; // Jason
    constexpr uint32_t kStatPrefixProtagB     = 0xB3634B85u; // Lucia
    constexpr uint32_t kStatPrefixSpGlobal    = 0x5B5EEFFEu;
    constexpr uint32_t kTempCharKeyP0         = 0x257E5BACu; // Jason
    constexpr uint32_t kTempCharKeyP1         = 0x2FE5AF54u; // Lucia

    // UI Script Events (Mission Stage Control)
    constexpr uint32_t kUiChanPause           = 0x01C46AD2u;
    constexpr uint32_t kUiChanProgress        = 0x14B6FFAAu;
    constexpr uint32_t kUiEventItemSelected   = 0xB841988Cu;
    constexpr uint32_t kUiParamSkipStage      = 0xB0D1F534u;
    constexpr uint32_t kUiParamRestartStage   = 0x1BA4EF77u;
    constexpr uint32_t kUiParamRestartMission = 0x686063B4u;
    constexpr uint32_t kUiParamQuitMission    = 0xC9738CD6u;

    // Animal Vocals
    constexpr uint32_t kAnimalSpeechComp      = 0xE7F7816Eu;
    constexpr uint32_t kAnimalVocalCtxDefault = 0x7585D45Du;

    // Movement styles
    constexpr uint32_t kLocoStairs            = 0x12D8587Eu;
    constexpr uint32_t kLocoStyleA            = 0x0E185621u;
    constexpr uint32_t kLocoStyleB            = 0x8DA39637u;
    constexpr uint32_t kLocoStyleC            = 0xCCB21C4Eu;
    constexpr uint32_t kLocoStyleD            = 0x8B5FCAE1u;

    // Weapon attachments / components
    constexpr uint32_t kWepCompFlashlight     = 0x0A370096u;
}

// ============================================================================
// Initialization & Direct Pointer Readers (0-cost, SEH-guarded)
// ============================================================================
bool isReady();
void* getLocalPlayerPed();       // Direct CPed* from local_player_ped global
void* getCurrentVehicle();       // Direct CVehicle* from current_vehicle global
void* resolveEntityPtr(ShviGuid guid); // Resolves any Ped/Vehicle/Object GUID -> raw fwEntity* (0x004372D0)
template <typename G, typename = decltype(G::lo), typename = decltype(G::hi)>
inline void* resolveEntityPtr(const G& g) { return resolveEntityPtr(ShviGuid{ g.lo, g.hi }); }
uint32_t getEntityId(void* ent); // Reads *(uint32_t*)(ent + 0x9C)
uint64_t getEntityModelHash64(void* ent); // Zero-GUID model hash lookup
bool isGamePaused();

// Universal Native Entity Resizer (Cars, Props, NPCs, Animals — verified from fwEntity::SetMatrix 0x0506E300 & kPedSetScaleMetab 0x029688F0)
bool setEntityScaleNative(ShviGuid entGuid, float scaleXY, float scaleZ, bool isPed);
template <typename G, typename = decltype(G::lo), typename = decltype(G::hi)>
inline bool setEntityScaleNative(const G& g, float scaleXY, float scaleZ, bool isPed) {
    return setEntityScaleNative(ShviGuid{ g.lo, g.hi }, scaleXY, scaleZ, isPed);
}
bool getEntityScaleNative(ShviGuid entGuid, float& outScaleXY, float& outScaleZ);
template <typename G, typename = decltype(G::lo), typename = decltype(G::hi)>
inline bool getEntityScaleNative(const G& g, float& outScaleXY, float& outScaleZ) {
    return getEntityScaleNative(ShviGuid{ g.lo, g.hi }, outScaleXY, outScaleZ);
}

// Per-Asset Capability Probe (SEH-guarded direct RAGE pointer inspection — cached per model hash!)
struct EntityCaps {
    bool    valid         = false;
    uint8_t entType       = 0;     // 2=Veh, 3=Ped/Animal, 4=Object
    bool    hasDrawData   = false; // fwEntity+0x28 != null -> safe for Alpha / Visible / MaterialFill / Burn
    bool    hasTintShader = false; // fwDrawData+0x18 ext 0x11 != null OR CObject+0xB4 tint bits -> safe for SET_OBJECT_TINT_INDEX
    bool    hasVehShader  = false; // kGetVehShaderEffect != null -> safe for Direct Vehicle RGB paint
    bool    hasMetabolism = false; // kGetPedMetabolismComp != null -> safe for Skeleton/Metabolism scaling
    bool    hasPhysics    = false; // fwEntity+0x38 phInst != null -> safe for Dynamic / Gravity / Collision / Kickable
    int     maxTintCount  = 32;    // Global or fallback tint palette count (clamped 1..64)
};
bool inspectEntityCapabilities(ShviGuid entGuid, EntityCaps& outCaps);
template <typename G, typename = decltype(G::lo), typename = decltype(G::hi)>
inline bool inspectEntityCapabilities(const G& g, EntityCaps& outCaps) {
    return inspectEntityCapabilities(ShviGuid{ g.lo, g.hi }, outCaps);
}

// ============================================================================
// Core Direct Ped Operations (Zero-GUID)
// ============================================================================
bool setEntityDamageProof(void* ent, uint32_t proofBit, bool enable);
bool setEntityAllProofs(void* ent, bool enable);
bool pedReplenishSilent(void* ped);
bool pedReplenishArmor(void* ped);
bool pedReplenishStamina(void* ped);
bool pedRefillSpecialBar(uint8_t protagSlot);
bool pedCleanDamage(void* ped);
bool setMaxWantedLevel(int maxLevel); // 0..6 (supports 6 stars!)
bool setWantedLevel(void* ped, int level);
bool setPedRelGroupHash(void* ped, uint32_t relHash);
bool setPedHeightCm(ShviGuid pedGuid, uint32_t heightCm);
bool setPedMetabolismScale(void* ped, float scale);
bool setPedMetabolismFull(void* ped, float val);
bool setPedMovementStyle(void* ped, uint32_t styleHash);
bool resetPedMovementStyle(void* ped);
// Locomotion motion types: the game's global list, and per-body availability (a body maps each type to an entry
// or to "none"; set_ped_movement_style silently ignores types its body lacks).
struct LocoMotionType { uint32_t hash = 0; uint16_t typeIdx = 0xFFFF; };
int  listLocoMotionTypes(LocoMotionType* out, int maxOut);                     // -1 = unavailable in this build
int  pedLocoSupport(void* ped, uint16_t typeIdx, uint16_t* objIdx = nullptr);  // 1 yes, 0 no, -1 unreadable
// Lets the ped's body use a type it lacks by copying the donor body's entry (affects every ped with that body).
bool borrowLocoMotionType(void* ped, void* donor, uint16_t typeIdx, uintptr_t& patchedAt, uint16_t& oldVal);
bool restoreLocoPatch(uintptr_t patchedAt, uint16_t oldVal, uint16_t writtenVal);
bool playAnimalVocalization(void* ped, uint32_t vocalHash, uint32_t ctxHash = hashes::kAnimalVocalCtxDefault);

// ============================================================================
// Direct Synchronous Ped Spawning (create_ped_direct + add_ped_to_world)
// ============================================================================
bool getModelIdFromHash64(uint64_t hash64, uint32_t& outModelId);
bool isModelLoadedById(uint32_t modelId);
void* createAndAddPedDirect(uint64_t modelHash64, float x, float y, float z, float headingDeg, ShviGuid* outGuid = nullptr);

// ============================================================================
// Direct Inventory Batch Transaction, Weapons & Real Currency
// ============================================================================
bool invGiveWeapon(void* ped, uint32_t weaponHash, int ammoCount, bool equipNow);
bool invAddWeaponAmmo(void* ped, uint32_t weaponHash, int ammoCount);
bool invEquipWeapon(void* ped, uint32_t weaponHash, bool forceInHand = true);
bool invRemoveAllWeapons(void* ped);
bool invAddItem(void* ped, uint32_t itemHash, uint32_t qty, uint32_t slotHash = 0u, uint32_t reason = hashes::kReasonAddItem);
bool invEquipCarryBag(void* ped, uint32_t bagItemHash);
// Generic inventory equip request (same verified request the carry bags use). Returns true if the game accepted it.
bool invEquipItem(void* ped, uint32_t itemHash);
int64_t invGetCurrencyBalance(void* ped, uint32_t slotHash);
bool invAddCash(void* ped, uint32_t amount, uint32_t slotHash = hashes::kSlotCashWallet);

bool wepSetInfAmmo(void* ped, bool enabled);
bool wepSetInfClip(void* ped, bool enabled);
bool wepRefillClipInstant(void* ped);
bool wepCleanWear(ShviGuid pedGuid);
bool wepSetNeverDegrade(ShviGuid pedGuid, bool enabled);
bool wepAddAttachment(void* ped, ShviGuid pedGuid, uint32_t compHash);
bool wepRemoveAttachment(void* ped, ShviGuid pedGuid, uint32_t compHash);
// Attach / detach on the weapon OBJECT (GET_CURRENT_PED_WEAPON_ENTITY_INDEX). 0 = done, 1 = no object behind the GUID,
// 2 = object has no attachment component, 3 = faulted (caught), -1/-2 = engine layer / build check unavailable.
int  wepObjAttachment(ShviGuid weaponObjGuid, uint32_t compHash, bool add);

// ============================================================================
// MetaPed Wardrobe, Tattoos, Outfits & Body Morphs
// ============================================================================
uint32_t getMetapedType(uint64_t pedModelHash64); // 0=male, 1=female
bool isPedFemale(void* ped); // Verified via is_ped_protag_female / is_ped_protag_male / getMetapedType
bool streamAndApplyMetapedItem(void* ped, uint32_t itemHash, uint32_t varHash = 0u, bool keepBase = true);
bool removeMetapedCategory(ShviGuid pedGuid, uint32_t catHash);
bool setPedBodyMorph(void* ped, uint32_t exprHash, float value);
bool applyPedBodyMorphs(void* ped);
// Reads a body morph value back from the ped's expression map; false when this body has no such morph.
bool getPedBodyMorph(void* ped, uint32_t exprHash, float& out);
// Lists the body morphs (0x833288FB namespace) the ped's expression map holds; -1 when it has no map.
int  listPedBodyMorphs(void* ped, uint32_t* hashesOut, float* valsOut, int maxOut);
// Body Shaper Engine (2026-12-12): the map key is the game's own (track << 32) | id, the layout of the
// 12-byte MetaPedExpression {id, track, value} entries the game writes in 0x118DE10. These read every float
// key on every track (the calls above only see track 0x833288FB) and write one exact key through the setter.
int  listPedExpressionKeys(void* ped, uint64_t* keysOut, float* valsOut, int maxOut);
bool getPedExpressionKey(void* ped, uint64_t key, float& out);
bool setPedExpressionKey(void* ped, uint64_t key, float value);

// ============================================================================
// Stats, Relationship & Temperament
// ============================================================================
bool statIsValid(uint32_t baseHash, uint32_t prefixHash);
bool statGetInt(uint32_t baseHash, uint32_t prefixHash, int& outVal);
bool statSetInt(uint32_t baseHash, uint32_t prefixHash, int val);
bool statSetFloat(uint32_t baseHash, uint32_t prefixHash, float val);
bool statSetBool(uint32_t baseHash, uint32_t prefixHash, bool val);

float getRelationshipScore();
int   getRelationshipTier();
bool  setRelationshipScore(int score);
bool  setRelationshipTier(int tier);
bool  setRelationshipFrosty(bool on);
bool  setRelationshipFrozen(bool on);
bool  getRelationshipFlags(bool& outFrosty, bool& outFrozen);

float getTemperamentScore(uint32_t charKey);
bool  setTemperamentScore(uint32_t charKey, float score);
bool  setTemperamentLock(uint32_t charKey, int lockVal);

// ============================================================================
// World, Minimap FOW, Water / Flood, Density, Camera FOV, LOD & Missions
// ============================================================================
bool setMinimapFowEnabled(bool enabled);
bool resetMinimapFow();
bool setWaterHeightOffset(float offsetMeters);
float getWaterHeightOffset();
// Base address of the loaded game image (0 when the engine layer could not initialise).
uintptr_t gameImageBase();
bool setWaterSeaState(int seaState); // -1 = default, 0..12 the game's storm levels, 13..58 hard override (bigger wave tables + lifted caps)
void restoreSeaStateLimits();        // puts the game's 12 cap back (shutdown)
// Ocean wave shape, written into the wave tables the game reads every frame (works at every sea state). Index 0 = big
// swell, 1 = medium, 2 = small waves; 1.0 = the game's own. keepSmallSharp: above 12, medium and small waves keep the
// game's top-level length instead of stretching out with the storm.
bool setOceanWaveShape(const float heightMul[3], const float lengthMul[3], bool keepSmallSharp);
// More wave table values. steepness: height x sqrt(s) and length / sqrt(s) on every band (steepness = height / length).
// speed: multiplier on shared value 3 (sent straight to the water shader every frame; not yet confirmed as speed).
// shared: one multiplier per shared value 0..14 (1 and 2 are per band and ignored here), 1 = the game's own.
bool setOceanWaveExtras(float steepness, float speed, const float shared[15]);
// Wave direction. The game's per-frame atan2(wind) call is pointed at the menu. mode 0 = game wind, 1 = fixed angle,
// 2 = wind + angle, 3 = spin from angle at spinDegPerSec. instant: skip the game's ~10 s ease towards the new angle.
bool setOceanWaveDirection(int mode, float degrees, float spinDegPerSec, bool instant);
void tickOceanWaves();               // every frame: instant direction
// Turbulence = wind fetch in km (short fetch = young, chaotic chop; long = smooth, long swell). <= 0 = game's own.
// Forces the game's fetch reader to return this value for every reader (code patch, removed with restoreOceanWaveHooks).
bool setOceanTurbulence(float fetchKm);
void restoreOceanWaveHooks();        // shutdown: takes the direction and fetch edits back out

// Skeleton of a ped (entity vtable +0xA8). slots = stored transforms; each bone maps to a slot or to -1.
struct PedSkeleton { uintptr_t skel = 0, block = 0, parent = 0; int bones = 0, slots = 0; };
bool getPedSkeleton(void* ped, PedSkeleton& out);
int  pedBoneSlot(const PedSkeleton& sk, int bone);
// One 0x30-byte transform {rotation quat, position, scale?}. second = false: the first array, true: the second one
// (what GET_WORLD_POSITION_OF_ENTITY_BONE reads).
uintptr_t pedBoneEntry(const PedSkeleton& sk, int slot, bool second);
uintptr_t gameBase();
size_t gameSize();
void resetOceanWaveTuning();         // every wave multiplier to 1; the game's own wave tables back while sea state <= 12
// Hard reset of the ocean: sea state -1, the 12 cap back, direction + turbulence code back, the game's own wave tables.
bool resetOceanToGame();
// Every enabled vehicle mod item in the game (all vehicles), from the global table _ADD_MOD_ITEM_TO_VEHICLE uses.
// hashes[i] is the item; records holds recBytes of its record each. Returns the count, -1 when unreadable.
int  readAllVehicleModItems(std::vector<uint32_t>& hashes, std::vector<uint8_t>& records, size_t recBytes);
bool setPedDensityMult(float mult);
bool setVehDensityMult(float mult);
bool setCamFovDeg(float fovDeg);
float getCamFovDeg();
bool overrideLodScaleThisFrame(float scale);
bool setThermalFxFlag(bool enabled);
bool setNightVisionFxFlag(bool enabled);

bool     requestScriptStreamByHash(uint32_t scriptHash, uint32_t& ioReqHandle, uint32_t& outStrObjIdx);
bool     isScriptStreamLoaded(uint32_t strObjIdx);
void     releaseScriptStreamHandle(uint32_t& ioReqHandle);
uint32_t startScriptByHash(uint32_t scriptHash);
bool     terminateScriptThread(uint32_t threadId);
uint32_t getActiveMissionHash();
// Launch diagnostics: 0 = unknown script name, 1 = known but not loaded, 2 = loaded, -1 fault, -2 wrong game build.
int scriptProgramState(uint32_t scriptHash);
bool     dispatchUiScriptEvent(uint32_t channelHash, uint32_t eventTypeHash, uint32_t paramHash);

// ============================================================================
// Direct Vehicle Customs v2 & Engine Utilities
// ============================================================================
bool vehicleRepairSilent(void* veh);
bool vehClearExclusiveDrivers(void* veh);
bool vehSetDoorsLockedDirect(void* veh, uint32_t lockState);
bool vehSetPrimaryRgb(void* veh, uint8_t r, uint8_t g, uint8_t b);
bool vehSetSecondaryRgb(void* veh, uint8_t r, uint8_t g, uint8_t b);
bool vehSetNeonRgb(void* veh, uint8_t r, uint8_t g, uint8_t b);
bool vehSetNeonChannels(ShviGuid vehGuid, bool left, bool right, bool front, bool back);
bool vehSetLiveryByte(ShviGuid vehGuid, int liveryIdx);
bool vehSetGripMult(ShviGuid vehGuid, float mult);
bool vehSetGravityEnabled(ShviGuid vehGuid, bool enabled);
bool vehRefillAllFuel(void* veh);
bool vehDisableTracker(void* veh);
bool vehAddModItem(ShviGuid vehGuid, uint32_t itemHash);
bool vehRemoveModItem(ShviGuid vehGuid, uint32_t itemHash);

// ============================================================================
// Safe Read-Only Ped Speech Entity Introspection (audSpeechAudioEntity)
// ============================================================================
struct PedSpeechProbe {
    uintptr_t speechEntAddr = 0;
    uint32_t  vtableRva     = 0;
    uint32_t  dwords[96]{}; // 0x000..0x17C raw snapshot (read-only SEH copy)
    bool      valid         = false;
};
bool probePedSpeechEntity(void* ped, PedSpeechProbe& out);
void formatPedSpeechProbe(const PedSpeechProbe& p, char* outBuf, size_t outCap);

} // namespace shades::engine::rage
