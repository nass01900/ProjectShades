#pragma once

#include "scripthook_vi.h"
#include "native_caller.h"
#include "nod_renderer.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace shades {

inline constexpr const char* kShadesVersion = "2.6.5";

enum class ActionId : uint32_t {
    None = 0,
    // Player
    HealAndRefill,
    ResetStamina,
    TriggerSpecialAbility,
    FillSpecialAllBars,
    ResetSpecialAbility,
    CleanPlayer,
    DropHeadgear,
    InstantBailOut,
    SuperHop,
    SuperDash,
    RocketSkyLaunch,
    SkyDrop300m,
    DeployParachute,
    RappelFromHeli,
    ReviveNearbyNpcs,
    ClearWanted,
    InstantEvadeLaw,
    ClearHeat,
    CancelPoliceScanner,
    RagdollFlop,
    ClearTasks,
    PlayPainVoice,
    RefillBodyArmour,
    ShatterEnemyArmour,
    RetrieveDroppedHat,
    DropAmbientProp,
    BodyPresetShredded,
    BodyPresetHeavy,
    BodyPresetAthletic,
    BodyPresetMaxBond,
    BodyForceApplySave,
    PlaySelectedEmote,
    ApplyFacialExpression,
    ClearFacialExpression,
    StartSelectedScenario,
    // Partner
    BringPartner,
    TeleportToPartner,
    HealPartner,
    ArmPartnerLoadout,
    IssuePartnerOrder,
    // Teleport
    TpWaypoint,
    TpForward,
    TpUp50m,
    TpNudgeUp3m,
    TpNudgeDown3m,
    TpNearestVeh,
    TpNearestNpc,
    TpNextToLastVeh,
    SummonLastVehAhead,
    SavePosSlot,
    LoadPosSlot,
    TpKeypad,
    RevealMapFow,
    ResetMapFow,
    ClearGpsWaypoint,
    SnapNearestCurb,
    ResetPauseMapFocus,
    // Weapons
    EquipSelectedLoadout,
    RefillActiveAmmo,
    RefillAll33Ammo,
    DropHeldWeapon,
    EmptyNearbyEnemyAmmo,
    MassDisarmHostiles,
    TriggerExplosionAhead,
    // Vehicles
    RepairAndCleanVeh,
    DeepRepairVeh,
    FactoryCleanBodywork,
    FixTyresAndWheels,
    ResetWheelsAndSusp,
    WashVehDecals,
    StealthVehicle,
    InstallNitroKit,
    InstallBulletproofWindows,
    ApplyBlackoutTint,
    CycleOfficialLookPreset,
    RandomizeNearbyTrafficPresets,
    BoostForwardNow,
    VehSuperDash,
    VehSkyLaunch,
    VehStunt360Spin,
    VehStuntBarrelRoll,
    VehInstant180,
    VehFlipUpright,
    VehHop,
    VehInstantStop,
    UnlockClearHotwire,
    StartVehEngine,
    StopVehEngine,
    CycleVehSeat,
    MoveIntoSelectedSeat,
    OpenAllDoors,
    CloseAllDoors,
    PopAllDoorsOff,
    LowerConvertibleRoof,
    RaiseConvertibleRoof,
    DetachTrailer,
    TriggerCarAlarm,
    BurstAllTyres,
    RollDownWindows,
    RollUpWindows,
    SmashAllWindows,
    StripAllGlass,
    WarpIntoLastVeh,
    SpinUpHeliBlades,
    ToggleLandingGear,
    ResetWatercraftBuoyancy,
    TrainLeaveStation,
    BlowTrainWhistle,
    RescueVehToRoad,
    UnlockCopFmRadio,
    CargobobToggleRope,
    CargobobDropCargo,
    TowHookNearest,
    TowRelease,
    TriggerScriptedStunt,
    DetonateAimedVeh,
    // World & Chaos Subfolders
    CalmWorldPanic,
    ShockwaveHulkSlam,
    ExplosionRing360,
    ExplosionBarrageAhead,
    ExplodeNearbyVehs,
    EmpBlackoutPulse,
    SonicGlassWave,
    ShatterBreakableProps,
    RepairBrokenProps,
    UnanchorStreetProps,
    TriggerAllCarAlarms,
    ExtinguishNearbyFires,
    ClearNearbyDecals,
    CrowdCowerWave,
    SleepKnockoutWave,
    CrowdHopWave,
    RagdollWaveNpcs,
    IntimidationWave,
    SkyDropCrowd,
    CitizensArrestChaos,
    MassHandcuffNpcs,
    UncuffAllNpcs,
    TriggerSyncedCrowdWave,
    EjectNearbyDrivers,
    TrafficFireDrill,
    RoadRageChaseSquad,
    LaunchNearbyVehsSky,
    WildlifeChargeSic,
    LaunchNearbyNpcsSky,
    EliminateNearbyNpcs,
    PullNearestNpc,
    LaunchNearestNpc,
    ExplodeNearestNpc,
    ToggleFreezeNearestNpc,
    AttachAimedEntity,
    DetachAllAttached,
    EraseAimedObstacle,
    RestoreErasedObstacles,
    ResetLootContainers,
    ClearNearbyArea,
    StopAllScreenFx,
    TakeHqPhoto,
    SlowMoKillCam,
    UnlockMinimapRot,
    RefillPedPop,
    RefillTrafficPop,
    DeleteAllTrains,
    // Weather & Clock
    ApplyTimePreset,
    ApplyClockTime,
    ClockHourFwd,
    ClockHourBack,
    ApplyDatePreset,
    ClearWeatherOverride,
    DryRoadsNow,
    ForceLightningFlash,
    // Radio & Audio
    SkipNextTrack,
    SeekTrackFwd30,
    SeekTrackBack30,
    RestartTrack0,
    BroadcastStationNearby,
    MuteNearbyTrafficRadios,
    UnlockAllRadios,
    SilenceNearbyNpcs,
    SkipScriptedDialogue,
    FreezeStation,
    UnfreezeStation,
    ForceRadioOn,
    ForceRadioOff,
    VehRadioOn,
    VehRadioOff,
    ScannerPlayerApb,
    ScannerVehicleApb,
    ScannerCoordDispatch,
    ScannerDispatchChirp,
    TriggerMusicCue,
    StopDynamicMusic,
    SpeakAmbientLine,
    StopActiveSpeech,
    // Experimental (100% Real SDK-Backed)
    ExpOrbitalSlamStrike,
    ExpSummonNearestRareAnimal,
    ExpWarpToNearestRareAnimal,
    ExpSummonNearestStreamedVeh,
    // Phase 2: PTFX, Object Spooner & Door Unlock (NEW)
    PtfxPlayOneShot,
    PtfxPlayBurstRing,
    PtfxStopAll,
    SpoonerSelectAimed,
    SpoonerAttachToBone,
    SpoonerToggleFreeze,
    SpoonerBringHere,
    SpoonerDetachSelected,
    SpoonerDetachAll,
    SpoonerDeleteSelected,
    UnlockNearbyDoorsNow,
    // Phase 6: Scene Creator Studio (NEW)
    SceneOpenWorkspace,
    SceneQuickPlace,
    SceneSelectAimed,
    SceneToggleFreeze,
    SceneActionTrigger,
    SceneTriggerPyroCues,
    SceneResetPositions,
    SceneClearAll,
    SceneClearAreaNow,
    SceneSnapSelectedGround,
    SceneCloneSelected,
    SceneDeleteSelected,
    SceneTpToSelected,
    SceneRecenterAnchor,
    SceneResetRotation,
    SceneApplyActorDirector,
    SceneApplyActorAll,
    SceneActorPlayEmoteNow,
    SceneActorScanVoice,
    SceneActorSpeakNow,
    SceneVehRepair,
    SceneVehToggleEngine,
    SceneVehToggleSiren,
    SceneVehFlipUpright,
    SceneVehSeatActor,
    SceneFxFireSelected,
    SceneSaveCamBookmark,
    SceneJumpCamBookmark,
    SceneLoadBuiltInScenario,
    SceneSaveToDisk,
    SceneLoadFromDisk,
    // Phase 3: Real Vehicle / NPC / Animal / Prop / Bodyguard Spawner (NEW)
    SpawnerRescanPools,
    SpawnerSpawnVehicle,
    SpawnerSpawnNpc,
    SpawnerSpawnAnimal,
    SpawnerSpawnProp,
    SpawnerSpawnBodyguards,
    SpawnerCallBodyguards,
    SpawnerDismissBodyguards,
    SpawnerDropWeaponKit,
    SpawnerDeleteLast,
    SpawnerDeleteAll,
    // Phase 4: Character Swap, Economy, Unlocks & Minigame Assist (NEW)
    CharSwapApplySelected,
    CharSwapQuickLucia,
    CharSwapQuickJason,
    CharSwapRestoreOriginal,
    MaxAllPlayerSkills,
    UnlockAllWeaponsAndAmmo,
    UnlockAllProgressionAwards,
    // Phase 5: Advanced Weapons, Vehicles, FreeCam, RT Graphics & 24 Engine Tweaks (NEW)
    VehMaxUpgradeAll,
    FreeCamTpPlayerHere,
    ResetAllEngineTweaks,
    // Phase 8: Chopshop Customizer, Expanded CharSwap + Voice Scanner, Minigame TPs & LeonidaLoader FX
    TeleportMinigame,
    TeleportPs5Place,
    TeleportPs5Secret,
    SceneActorGiveWeapon,
    ChopshopScanVehicle,
    ChopshopInstallCompat,
    ChopshopRemoveCompat,
    ChopshopInstallAllCompat,
    ChopshopApplyPaintSwatch,
    ChopshopApplyLookPreset,
    ChopshopToggleExtra,
    CharSwapApplyLiveNpc,
    CharSwapApplyLiveAnimal,
    CharSwapPossessNearest,
    CharSwapCloneSelf,
    CharSwapScanPlayerVoices,
    CharSwapSpeakScannedVoice,
    TrafficKillNearbyEngines,
    TrafficBurstNearbyTyres,
    TrafficDiscoLightsBurst,
    ZombieSpawnWalker,
    ZombieSpawnBrute,
    ZombieSpawnWave,
    ZombieClearAll,
    ZombieTeleportArena,
    ZombieEquipHunterKit,
    // Shades v2.0 — Direct Inventory Armory, Consumables, Currency, Stats & Relationship
    V2GiveCatalogWeapon,
    V2GiveAllCatalogWeapons,
    V2RemoveAllWeapons,
    V2CleanWeaponWear,
    V2AddWeaponComp,
    V2RemoveWeaponComp,
    V2GrantInventoryItem,
    V2GrantCategoryItems,
    V2CashAdd10k,
    V2CashAdd100k,
    V2CashAdd1m,
    V2CashAdd10m,
    V2StatApplyInt,
    V2StatMax,
    V2StatInc,
    V2RelApply,
    V2TempApply,
    // Shades v2.0 — Wardrobe Studio (9,987), Outfits (353), Carry Bags (9), Tattoos (1,458), Morphs (27), Anims & Vocals
    V2WardrobeApplyItem,
    V2WardrobeRemoveSlot,
    V2WardrobeRandomize,
    V2OutfitApply,
    V2OutfitStripBase,
    V2OutfitStripUnderwear,
    V2OutfitRestoreDefault,
    V2OutfitSaveCustom,
    V2OutfitLoadCustom,
    V2EquipCarryBag,
    V2RemoveCarryBag,
    V2TattooApply,
    V2TattooRemoveZone,
    V2MorphApplyCurrent,
    V2MorphResetAll,
    V2MorphPresetAthletic,
    V2MorphPresetHulk,
    V2MorphPresetCurvy,
    V2ApplyPedScale,
    V2PlayCatalogAnim,
    V2StopCatalogAnim,
    V2ApplyMoveStyle,
    V2ResetMoveStyle,
    V2PlayAnimalVocal,
    // Shades v2.0 — Missions (145), Water/Flood, World Density/FOV/LOD, Locations (152) & .ms Macros
    V2MissionLaunch,
    V2MissionSkipStage,
    V2MissionRestartStage,
    V2MissionRestart,
    V2MissionQuit,
    WorldScriptLaunch,
    WorldScriptStop,
    V2WaterPresetNormal,
    V2WaterPresetAnkle,
    V2WaterPresetFlood,
    V2WaterPresetAtlantis,
    V2WaterPresetSky,
    V2WaterPresetDry,
    V2WarpCatalogLoc,
    V2GpsCatalogLoc,
    V2MacroRescan,
    V2MacroRun,
    V2MacroStop,
    // Shades v2.0 — Vehicle Customs v2 (Direct RGB, Neon Channels, Livery, Fuel, Trackers, Unlock)
    V2VehApplyPriRgb,
    V2VehApplySecRgb,
    V2VehApplyNeon,
    V2VehApplyLivery,
    V2VehRefillFuel,
    V2VehDisableTracker,
    V2VehUnlockExclusive,
    V2VehRemoveModCat,
    // Shades Studio v2.1 — External ShadesData Catalogs & Live Engine Meta/Tuning Editor
    MetaHandlingApply,
    MetaHandlingResetStock,
    MetaHandlingPresetDrift,
    MetaHandlingPresetF1,
    MetaHandlingPresetHyper,
    MetaHandlingPresetMoon,
    MetaHandlingPresetZeroG,
    MetaHandlingPresetTank,
    MetaHandlingSaveJson,
    MetaHandlingLoadJson,
    MetaWeaponApply,
    MetaWeaponResetStock,
    MetaWeaponPresetLaser,
    MetaWeaponPresetMinigun,
    MetaWeaponPresetRailgun,
    MetaWeaponPresetKnockback,
    MetaWeaponSaveJson,
    MetaWeaponLoadJson,
    MetaAtmoApplyWeather,
    MetaAtmoApplyTimecycle,
    MetaAtmoClearTimecycle,
    MetaAtmoSaveJson,
    MetaAtmoLoadJson,
    MetaExplodeAheadTag,
    MetaTuneRadioStation,
    MetaTpInteriorMlo,
    MetaTpWorldLocation,
    MetaSpawnShadesObject,
    MetaPlayWorldScenario,
    // Shades Studio 2.0 — 3D Gizmos, BBox Snap, Parenting, Undo/Redo, Sequencer & .shades.json
    SceneUndo,
    SceneRedo,
    SceneSnapBBoxGround,
    SceneAttachToSelectedPrev,
    SceneDetachParent,
    // Shades Studio 2.3 — Experimental Blueprint Mode (Hierarchy, Bone Attach & BP Clone)
    SceneSetBlueprintRoot,
    SceneAttachToBlueprintRoot,
    SceneSnapChildToBone,
    SceneCloneBlueprint,
    SceneDetachAllChildren,
    SceneSeqAddKeyframe,
    SceneSeqClearKeyframes,
    SceneSeqPlayToggle,
    SceneApplyWorldScenario,
    SceneJumpInteriorMlo,
    SceneSpawnShadesObject,
    SceneSaveJsonProject,
    SceneLoadJsonProject,
    SceneLoadLastAutosave,
    SceneAutosaveNow,
    SceneAnimLibPlay,
    SceneAnimLibStop,
    SceneGoToSuggestedInterior,
    SceneApplyEnvPreset,
    SceneResetScale,
    // Shades Studio 2.2 — Per-Asset Capability Scanner, Safe Inspector & Scenario Compatibility Scanner
    SceneScanSelectedAsset,
    SceneAssetBreakFrag,
    SceneAssetFixFrag,
    SceneAssetResetVisuals,
    SceneVehInstallPart,
    SceneVehRemovePart,
    SceneVehMaxAllParts,
    SceneVehApplyLook,
    SceneVehApplyPriPaint,
    SceneVehApplySecPaint,
    SceneVehToggleNeon,
    SceneVehDoorsOpenAll,
    SceneVehDoorsShutAll,
    SceneNpcApplyOutfit,
    SceneNpcStripOutfit,
    SceneNpcRestoreOutfit,
    SceneNpcEquipBag,
    SceneNpcMorphAthletic,
    SceneNpcMorphHulk,
    SceneNpcMorphCurvy,
    SceneNpcMorphReset,
    SceneNpcApplyMoveStyle,
    SceneNpcCleanDamage,
    SceneAnimalSwapBreed,
    SceneAnimalPlayVocal,
    SceneActorScanScenarios,
    SceneActorStopScanScenarios,
    SceneWaterPlace,          // Studio Water FX kit: place the picked water prop / looped water emitter
    SceneWaterReset,          // Studio Water & Waves: turn the scene sea-level / wave override off
    SceneBuildingPlace,       // Content Drawer "Buildings": spawn the picked map building (with its parts)
    SceneBuildingGoThere,     // Buildings: move the Studio camera / you to where the game placed the picked building
    SceneBuildingSurveyNear,  // Buildings: sweep the streaming focus 2 km around you to find more buildings
    SceneBuildingSurveyMap,   // Buildings: sweep the whole map (long; cancellable)
    SceneBuildingSurveyStop,  // Buildings: stop a running survey
    SceneDlcUse,              // Content Browser "DLC" folder: place / go to / search the picked pack item
    HellWarpSet,              // Teleport: hidden Circles of Hell set in the sky (load guard, returns you if it isn't there)
    HellWarpRitualSite,       // Teleport: the candle site on the hill where the trip puts you back
    HellWarpHouse,            // Teleport: Circles of Hell House, Port Gellhorn
    // Settings & Runtime
    CloseStuckUiApps,
    ClearObjectiveBanner,
    ReplayObjectiveBanner,
    ForceDismissLoadingScreen,
    ResetMenuPosTopRight,
    SaveSettingsIni,
    ResetAllDefaults,
    MarkBugSnapshot,
    DumpActiveScripts,
    ResetCrashShield,
    PanicResetAll,
    ResolveConflictsNow,
    ClearBookmarks,
    ClearAllKeybinds,
    ReloadAsiPlugins,
    // rage.tools extras (Map Pins + vehicle)
    RxPinDropHere,
    RxPinFromWaypoint,
    RxPinRoute,
    RxPinTeleport,
    RxPinClear,
    RxPinClearAll,
    RxSirenChirp,
    UnloadScriptHook,
    // World AI (appended: keeps earlier action indices stable)
    AiAnchorNearby,
    AiReleaseAnchors,
    AiDriversFollowMe,
    AiDriversRamMe,
    AiDriversBlockMe,
    AiDriversCircleMe,
    AiDriversFlee,
    AiDriversToWaypoint,
    AiDriversStop,
    AiDriversEveryoneOut,
    AiDriversResume,
    AiBoatsFollowMe,
    AiBoatsRamMe,
    SkinSwapTarget,
    SkinSwapUndoLast,
    MorphAnimalize,
    MorphBeastHead,
    MorphCentaur,
    MorphGlitch,
    MorphRestore,
    // Real water (experimental) - appended after MorphRestore to keep indices stable
    WaterPlacePool,
    WaterFloodHere,
    WaterRaiseLast,
    WaterLowerLast,
    WaterRemoveLast,
    WaterClearAll,
    WaterProbe,
    // Lua scripts (scripts\ShadesScripts\lua\*.lua) - appended after WaterProbe to keep indices stable
    LuaScriptsRescan,
    LuaScriptRun,
    LuaScriptStop,
    LuaScriptReload,
    LuaScriptStopAll,
    // Real Water: whole-map flood toggle - appended last to keep indices stable
    WaterWorldFlood,
    // Give Weapons (rebuilt weapon giving, features/give_weapons_fx) - appended last to keep indices stable
    GiveWeaponSelected,
    GiveWeaponCategory,
    GiveWeaponAll,
    GiveWeaponMaxAmmo,
    GiveWeaponDropPickup,
    GiveWeaponRemoveHeld,
    GiveWeaponRemoveAll,
    // Terrain Probe (research, read-only, features/terrain_probe_fx) - appended last to keep indices stable
    TerrainProbe,
    // Body Sculptor (features/wardrobe_morphs_fx) - appended last to keep indices stable
    SculptPulsePart,
    SculptNextUntagged,
    SculptResetPart,
    SculptResetAll,
    SculptPresetLean,
    SculptPresetBulk,
    SculptPresetHeavy,
    SculptSaveProfile,
    SculptLoadProfile,
    SculptDumpMap,
    // Body Stats diagnostics (features/shades_features)
    BodyStatsDiagnostics,
    // Terrain Sculpt (features/terrain_sculpt_fx) - appended last to keep indices stable
    TerrainSculptApply,
    TerrainSculptUndo,
    TerrainSculptReset,
    TerrainSculptCheck,
    // Body Shape rebuild test (features/wardrobe_morphs_fx)
    BodyRebuildTest,
    SculptAutoIdentify,
    // Items & Consumables as real pickups (features/inventory_armory_fx) - 2026-12-11
    ItemDropAsPickup,
    ItemClearPickups,
    // Unhinged Morphs v2 (features/world_ai_fx) - 2026-12-11
    MorphWarp,
    MorphTotem,
    // Vehicle Customizer v2: game part lists (features/chopshop_fx) - 2026-12-12
    CustScan,
    CustInstallPart,
    CustRemovePart,
    CustRandomPart,
    CustApplyPaint,
    CustRandomPaint,
    CustApplyLook,
    CustRandomLook,
    CustRandomBuild,
    CustMaxPerformance,
    CustUndoAll,
    CustSaveBuild,
    CustLoadBuild,
    CustRepairWash,
    // Body Shaper Engine (body_shaper_fx)
    ShaperLearn,
    ShaperResetFace,
    ShaperResetBody,
    ShaperResetAll,
    ShaperRandomFace,
    ShaperRandomBody,
    ShaperPulseKey,
    ShaperResetKey,
    ShaperSaveProfile,
    ShaperLoadProfile,
    ShaperDumpValues,
    CustRandomBuild2,
    CustRandomBuild3,
    CustPropsRoll,
    CustPropsClear,
    CustBodySwap,
    GarageSave,
    GarageSpawn,
    GarageDelete,
    OceanWaveShapeReset,
    OceanWavePatternApply,
    OceanWaveRawReset,
    OceanResetAllWater,
    BoneScaleReset,
    BoneDumpSkeleton,
    BoneFindWriter,
    // Body Shape Pro (body_rig_fx)
    RigSelfTest,
    RigDumpControls,
    RigApplyPreset,
    RigRandomBody,
    RigResetBody,
    RigRandomFace,
    RigResetFace,
    RigResetFit,
    RigBounceOff,
    RigResetExtras,
    RigPulseExtra,
    RigResetEverything,
    // Player+ (player_plus_fx): Heat Clear, Fight Like Your Character, Animal Controls
    HeatClearRecords,
    HeatClearIdentification,
    FightCheck,
    ForceThirdPerson,
    AnimalAttack,
    AnimalJump,
    AnimalCall,
    AnimalTakeOff,
    // Police & Service Vehicles (police_vehicles_fx)
    PvAddSiren,
    PvRemoveSiren,
    PvRemoveTrackers,
    PvApplyVersion,
    PvSpawnVersion,
    PvNitrousFill,
    // Wear Their Look / Wardrobe 2
    WearLookNearest,
    WearLookAimed,
    WearLookRestore,
    WearLookSave,
    WearLookWear,
    WearLookForget,
    Wardrobe2Wear,
    Wardrobe2Remove,
    Wardrobe2Refresh,
    Wardrobe2RestoreOutfit,
    // Locations (Kerosene / gtadb data)
    LocationTeleport,
    HashOverrideReload,   // Developer & Diagnostics > Hash Check Override: re-read scripts\config\hash_overrides.txt
    // Addon host (features/addon_host_fx): the action rows of hosted addons, handed out as addons add them
    AddonAction00, AddonAction01, AddonAction02, AddonAction03, AddonAction04, AddonAction05, AddonAction06, AddonAction07,
    AddonAction08, AddonAction09, AddonAction10, AddonAction11, AddonAction12, AddonAction13, AddonAction14, AddonAction15
};

struct EspItem {
    float sx = 0.0f;
    float sy = 0.0f;
    float dist = 0.0f;
    int   kind = 0;     // 0=Ped, 1=Vehicle, 2=Animal, 3=Legendary/Mutated, 4=Loot
    int   hp = 0;
    int   maxHp = 0;
    char  label[64]{};
};

struct RadarDot {
    float dx = 0.0f;    // normalized -1..1 relative to player forward/right
    float dy = 0.0f;
    int   kind = 0;     // 0=Ped, 1=Vehicle, 2=Animal
};

struct SavedPos {
    bool  valid = false;
    float x = 0.0f, y = 0.0f, z = 0.0f;
};

struct SceneOutlinerRow {
    int   uid = 0;
    int   parentUid = 0;  // 0=root, >0 attached to parent entity UID
    int   realItemIdx = 0;// real index in g_items (stays valid when tree-grouped!)
    int   kind = 0;       // 0=Veh, 1=NPC, 2=Animal, 3=Prop, 4=FX
    bool  frozen = true;
    bool  invincible = false;
    bool  pending = false;
    bool  isBpRoot = false;
    int   bpChildCount = 0;
    int   attachBoneIdx = 0;
    float dist = 0.0f;
    char  label[48]{};
    char  roleTag[24]{};
};

struct SceneFxMarker {
    float sx = 0.5f, sy = 0.5f;
    float dist = 0.0f;
    bool  selected = false;
    char  label[32]{};
    int   fxType = 0;                 // 0 pyro, 1 light, 2 fog, 3 PP zone (BETA)
    float col[3]{ 1.0f, 1.0f, 1.0f }; // light color
    bool  boxValid = false;           // PP zone wire box (all 8 corners on screen)
    float bx[8]{}, by[8]{};
};

// Terrain Sculpt (Landscape mode) brush + collision wireframe in normalized screen coords, plus the panel readouts
// (features/terrain_sculpt_fx).
struct TerrainOverlay {
    static constexpr int kRing = 40;
    bool  active = false;                   // Landscape mode is on
    bool  unsupported = false;              // game build failed the code check
    bool  brushValid = false;               // the brush is on editable ground
    bool  painting = false;
    bool  showMesh = true;
    bool  ringValid = false, innerValid = false, centerValid = false;
    float ringX[kRing]{}, ringY[kRing]{};   // outer ring (-1 = point off screen)
    float innX[kRing]{}, innY[kRing]{};     // full-strength ring (falloff starts here)
    float cx = 0.0f, cy = 0.0f;             // brush centre
    std::vector<float> segs;                // x0, y0, x1, y1, height change (m) per collision edge
    std::vector<float> dots;                // x, y, edited (0/1), height change (m) per collision point in the brush
    int   ptsInBrush = 0, editedPts = 0, undoSteps = 0;
    float roomUp = -1.0f, roomDown = -1.0f, brushZ = 0.0f;
    char  label[112]{};
    char  status[200]{};
};

struct HudSnapshot {
    // Player telemetry
    float px = 0.0f, py = 0.0f, pz = 0.0f;
    float headingDeg = 0.0f;
    float speedMps = 0.0f;
    int   hp = 0, maxHp = 0;
    float armour = 0.0f;
    float stamina = 0.0f, maxStamina = 100.0f;
    bool  inVehicle = false;
    bool  isOutside = true;
    float vehEngHp = 100.0f, vehBodyHp = 100.0f;
    int   wantedScore = 0;
    bool  witnessesActive = false;

    // World / Clock / Weather / Radio telemetry
    int   clockH = 12, clockM = 0;
    bool  use24h = true, useMetric = true;
    float windSpeed = 0.0f, rainLevel = 0.0f, cityDensity = 0.0f;
    char  radioStationName[64] = "Off / Tuning";
    float trackElapsed = 0.0f, trackDuration = 0.0f;
    uint32_t trackHash = 0;
    bool  radioActive = false;
    bool  musicPlaying = false;

    // Runtime pools
    int   poolPeds = 0, poolVehs = 0, poolObjs = 0, streamReqs = 0;
    bool  poolsReady = false;
    uint32_t nativeCount = 0;
    uint64_t scriptTicks = 0;
    float scriptTickMs = 0.0f;
    bool  controllerConnected = false;

    // Aimed entity inspector
    bool     hasAimedEntity = false;
    uint64_t aimedModelHash = 0;
    int      aimedType = 0; // 1=Ped, 2=Vehicle, 3=Object
    int      aimedHp = 0, aimedMaxHp = 0;
    float    aimedDist = 0.0f, aimedSpeed = 0.0f;
    char     aimedName[64]{};

    // Proximity keypad
    bool  hasNearKeypad = false;
    float nearKeypadDist = 0.0f;
    char  nearKeypadLabel[64]{};
    char  nearKeypadCode[16]{};

    // Phase 2: PTFX & Spooner live status
    int   activePtfxCount = 0;
    char  spoonerSummary[64] = "None (aim or select)";
    // Phase 3: Spawner live status
    bool  spawnerRoutesReady = false;
    char  spawnerStatus[80] = "Scanning model pools...";
    // Phase 4: CharSwap live status
    char  charSwapStatus[48] = "Original";
    // Phase 5: Hitmarker & Engine Tweaks telemetry
    float hitmarkerAlpha = 0.0f;
    int   activeEngineTweaks = 0;

    // Phase 6: Scene Creator Studio live HUD & 3D overlay telemetry
    bool  sceneActive = false;
    bool  sceneFrozen = true;
    bool  sceneStudioCam = false;
    int   sceneActorCount = 0;
    int   sceneVehCount = 0;
    int   scenePropCount = 0;
    int   sceneFxCount = 0;
    int   scenePendingSpawns = 0;
    int   sceneSelKind = -1; // -1=none, 0=Veh, 1=NPC, 2=Animal, 3=Prop, 4=FX
    uint8_t sceneCamBookmarksMask = 0;
    char  sceneName[64] = "Untitled Scene";
    char  sceneSelSummary[80] = "None selected";
    uint32_t sceneSelHash      = 0;          // model hash of the selected scene item (asset preview)
    uint32_t sceneDeckHash     = 0;          // model currently picked in the asset deck (asset preview)
    int      sceneDeckKind     = -1;         // 0=veh 1=npc 2=animal 3=prop
    char     sceneDeckLabel[64]{};
    bool  sceneReticleValid = false;
    float sceneReticleSX = 0.5f;
    float sceneReticleSY = 0.5f;
    float sceneReticleDist = 0.0f;
    // Projected 3D Reticle ground ring (8 points) + facing arrow tip
    bool  sceneReticleRingValid = false;
    float sceneReticleRingX[8]{};
    float sceneReticleRingY[8]{};
    float sceneReticleArrowX = 0.5f;
    float sceneReticleArrowY = 0.5f;
    // Selected entity 3D bounding box + world-space XYZ axis gizmo!
    bool  sceneSelBoxValid = false;
    float sceneSelBoxSX = 0.5f;
    float sceneSelBoxSY = 0.5f;
    float sceneSelBoxW = 48.0f;
    float sceneSelBoxH = 64.0f;
    char  sceneSelBoxLabel[64]{};
    bool  sceneGizmoValid = false;
    float sceneGizmoOX = 0.5f, sceneGizmoOY = 0.5f;
    float sceneGizmoXX = 0.5f, sceneGizmoXY = 0.5f;
    float sceneGizmoYX = 0.5f, sceneGizmoYY = 0.5f;
    float sceneGizmoZX = 0.5f, sceneGizmoZY = 0.5f;
    // Live Outliner rows & 3D FX emitter beacons
    std::vector<SceneOutlinerRow> sceneOutliner;
    std::vector<SceneFxMarker>    sceneFxMarkers;
    TerrainOverlay                terrainOverlay;
    // Per-NPC Scanned Speech Metadata
    int   sceneSpeechValidCount = 0;   // 0 = unscanned (all bank), >0 = verified working lines for this NPC model
    char  sceneSpeechCurLabel[64]{};
    char  sceneSpeechStatus[48]{};

    // Crash Shield live telemetry
    int   crashShieldSaved = 0;
    char  crashShieldLast[96] = "Active (0 faults blocked)";

    // Body & Relationship live engine readout
    char  bodyStatsReadout[96] = "Syncing live stats...";

    // Phase 8 live readouts (Player Voice Scanner, Chopshop Customizer, Chaos Mode)
    int   playerVoiceValidCount = 0;
    char  playerVoiceScanStatus[64] = "Not scanned (Click Scan Voicelines)";
    char  chopshopStatus[80] = "Enter a vehicle & click Scan Parts";
    char  custStatus[112] = "Get in a vehicle";
    char  custSlotInfo[112] = "";
    char  custPaintInfo[112] = "";
    char  shaperStatus[160] = "Open Body Shaper Engine";
    char  shaperFaceInfo[256] = "";
    char  shaperBodyInfo[256] = "";
    char  shaperKeyInfo[200] = "";
    char  boneStatus[200] = "Open Bone Scaler";
    char  rigStatus[200] = "Open Body Shape Pro";
    char  rigPoseStatus[160] = "";
    char  rigExtraInfo[160] = "";
    // Player+ (player_plus_fx)
    char  heatStatus[128] = "-";
    char  fpStatus[96] = "Off";
    char  animalStatus[128] = "not an animal";
    char  fightStatus[160] = "-";
    // Police & Service Vehicles, Wear Their Look, Wardrobe 2, Locations
    char  pvStatus[160] = "-";
    char  wearLookStatus[160] = "-";
    char  wardrobe2Status[200] = "Open Wardrobe 2";
    char  locationInfo[160] = "-";
    char  chaosEventLabel[64] = "Idle";
    char  zombieStatus[64] = "0 alive | 0 killed";
    char  zombieRoundStatus[96] = "Off";

    // Shades v2.0 live telemetry readouts
    char  gwStatus[96] = "Pick a weapon";   // Give Weapons status line
    char  v2CatalogStatus[96] = "Loading external catalog...";
    char  v2CashReadout[96]   = "Wallet: -- | Bank: -- | Pocket: --";
    char  v2StatReadout[64]   = "Select a stat";
    char  v2RelReadout[96]    = "Bond: -- | Jason: -- | Lucia: --";
    char  v2MissionStatus[80] = "Active Mission: Free Roam";
    char  wsStatus[96] = "Pick something to start";
    char  v2MacroStatus[80]   = "Idle (scripts\\ShadesScripts\\*.ms)";

    // Shades Studio v2.1 live telemetry (ShadesData + Live Meta Editor + Sequencer)
    char  sdataStatus[128]      = "Loading ShadesData packs...";
    char  metaVehReadout[112]   = "Enter a vehicle to inspect live handling";
    char  metaWepReadout[112]   = "Hold a weapon to inspect live ballistics";
    char  metaAtmoReadout[96]   = "Weather: Default | TC: None";
    int   sceneUndoCount        = 0;
    int   sceneRedoCount        = 0;
    int   sceneSeqKeyframeCount = 0;
    bool  sceneSeqPlaying       = false;
    float sceneSeqPlayTime      = 0.0f;
    float sceneSeqTotalDur      = 0.0f;
    char  sceneSelParentLabel[48] = "None (Root)";
    char  sceneSelBBoxInfo[64]    = "--";
    // Experimental Blueprint Mode live HUD telemetry
    int   sceneActiveBpRootUid    = 0;
    char  sceneActiveBpLabel[48]  = "None";
    bool  sceneSelIsBpRoot        = false;
    int   sceneSelParentUid       = 0;
    int   sceneSelBpChildCount    = 0;
    // Per-Asset Capability Scanner & Per-Actor Scenario Scanner live HUD telemetry
    bool     sceneAssetScanned     = false;
    uint32_t sceneAssetCapMask     = 0u; // bit0=DrawData/Alpha, 1=Tint, 2=Fragment, 3=Physics, 4=Burn, 5=MatFill, 6=VehShader, 7=Metabolism
    int      sceneAssetMaxTint     = 16;
    char     sceneAssetSummary[96] = "Not scanned — click Scan Asset";
    int      sceneScenValidCount   = 0;  // 0=unscanned, >0=verified compatible scenarios for this NPC/Animal model
    bool     sceneScenScanning     = false;
    char     sceneScenStatus[64]   = "1,536 Scenarios (Click Scan)";
    char     sceneScenCurLabel[64]{};

    // ESP + Radar
    std::vector<EspItem>  espItems;
    std::vector<RadarDot> radarDots;

    // rage.tools extras: Map Pin beacons (kind = slot index, hp = 1 when selected) + selected-pin readout
    std::vector<EspItem>  rxPinBeacons;
    char  rxPinInfo[128] = "No pin in this slot yet";

    // World AI: vehicle AI / anchors, skin swap, unhinged morphs
    char  worldAiStatus[96] = "Idle";
    char  waterStatus[96] = "No placed water";

    // Lua scripts
    char  luaStatus[112] = "None running";
    char  luaLastEvent[128] = "No Lua script started yet";
    char  phoneStatus[96] = "Off";        // World > In-Game Phone

    // Developer & Diagnostics > Hash Check Override (features/hash_override_fx)
    char  hashOvrStatus[160]   = "Off";
    char  hashOvrActivity[96]  = "No queries seen yet";
    char  hashOvrList[160]     = "Not loaded yet";

    // Body Sculptor
    char  sculptStatus[128] = "No body parts scanned yet";
};

struct ShadesState {
    // ---- UI Appearance & Redesign Controls ----
    int   themeIdx = 0;        // 0=Midnight, 1=Vice, 2=Ember, 3=Emerald, 4=Stealth, 5=Nod Slate
    int   layoutIdx = 0;       // 0=Sidebar Rail, 1=Top Tabs, 2=Compact Trainer
    int   bannerStyleIdx = 0;  // 0=Neon Pulse, 1=Cyber Scanline, 2=Minimal Glass, 3=Carbon Sharp
    float cornerRadius = 11.0f;
    float panelAlpha = 0.91f;
    float uiScale = 1.00f;
    float menuPosX = 3.0f;     // 0..100 %
    float menuPosY = 8.0f;     // 0..100 %
    bool  expShimmer = true;
    bool  expActiveHud = true;
    bool  expSpring = true;
    bool  expCompact = false;
    bool  menuAdvancedMode = false;   // false = Simple mode (hides expert-only folders/options)

    // ---- Player ----
    bool  godMode = false;
    bool  autoHeal = false;
    bool  allDamageProofs = false;
    bool  bulletproofInVeh = false;
    bool  ironJaw = false;
    bool  fireFallDrownImmunity = false;
    bool  antiGrabNoKo = false;
    bool  explosionStunImmunity = false;
    bool  preventSeatShuffle = false;
    bool  blockPhoneInput = false;
    bool  silentFootsteps = false;
    bool  infStamina = false;
    float staminaRechargeMult = 1.0f;
    bool  infSpecialMeter = false;
    bool  infBreath = false;
    bool  noRagdoll = false;
    bool  noHeadshotCrit = false;
    bool  mutePainAudio = false;
    bool  invisiblePlayer = false;
    bool  ghostPlayer = false;
    bool  noCollisionPlayer = false;
    bool  everyoneIgnores = false;
    float healthRegenMult = 1.0f;
    int   maxHealthBoost = 0;
    float animMoveSpeed = 1.0f;
    float aiDamageTakenMult = 1.0f;
    float personalTimeScale = 1.0f;
    bool  infFocusVision = false;
    bool  autoOpenParachute = false;
    bool  noDecalsPlayer = false;
    float pedGlowEmissive = -1.0f;
    float wetnessHeight = 0.0f;
    float sweatIntensity = 0.0f;
    int   relLevelSave = 2;
    int   relScoreSave = 65;
    int   bodyMuscleSave = 50;
    int   bodyWeightSave = 50;
    int   strengthStatSave = 50;
    int   bodyHealthStatSave = 50;
    int   bodyStaminaStatSave = 50;
    bool  bodyAutoLockSave = true;
    bool  bodyStatsLoadedFromIni = false;

    // Body Sculptor (per-part deltas/tags live in ShadesBodyParts.ini, not here)
    int   sculptPartIdx = 0;          // index into discovered part list
    float sculptPartValue = 0.0f;     // delta from game default (0 = game default)
    bool  sculptExtreme = false;      // widen part range from +/-1.5 to +/-5
    int   sculptRegionIdx = 0;        // tag: body region of selected part
    int   sculptKindIdx = 0;          // tag: shape kind (Muscle/Fat/Shape/...)
    float sculptMuscleOffset = 0.0f;  // whole-body offset applied to Muscle-tagged parts
    float sculptFatOffset = 0.0f;     // whole-body offset applied to Fat-tagged parts
    bool  sculptLinkBodyStats = true; // Muscle/Weight sliders also drive the offsets above
    int   sculptProfileSlot = 0;      // 0..9
    int   bodyRefreshMode = 0;        // 0 = write morph values only, 1 = also call the engine body reset (0x27AB9E0, max 2/s)
    bool  sculptKeepOn = true;        // re-apply sculpt every tick / after model change

    // Movement & Combat
    bool  superRun = false;
    float superRunSpeed = 14.0f;
    bool  unlockInteriorSprint = false;
    bool  autoSprintRun = false;
    bool  skydiveAutoBail = false;
    bool  meleeAutoBlock = false;
    bool  noEnemyMeleeSwings = false;
    bool  controllableRagdoll = false;
    bool  walkOnWater = false;
    float superJumpMult = 1.0f;
    bool  superSwim = false;
    bool  bowlingBallCrowd = false;
    bool  hostileKillAura = false;
    bool  superPunch = false;
    bool  explosiveMelee = false;
    bool  playerOutlineGlow = false;

    // Partner
    bool  partnerGodMode = false;
    bool  partnerInfAmmo = false;
    bool  partnerOverdrive = false;
    int   partnerOrderIdx = 0;

    // Wanted & Law
    bool  neverWanted = false;
    bool  antiArrest = false;
    bool  disablePoliceDispatch = false;
    bool  disableLawEscalation = false;
    bool  noCrimeReports = false;
    bool  offDutyCops = false;
    bool  politeCarjack = false;
    bool  friendlyGangs = false;
    int   factionDisguiseIdx = 0;
    bool  stormtrooperAi = false;
    bool  gangWars = false;
    int   wantedLevel = 0;
    int   maxWantedCap = 5;
    float wantedDifficulty = -0.1f;

    // Emotes, Facial & Scenarios
    int   emoteIdx = 0;
    bool  loopEmote = true;
    int   facialExprIdx = 0;
    int   scenarioIdx = 0;

    // Actions & QOL
    bool  drunkWalk = false;
    bool  injuredLimp = false;
    bool  combatActionStance = false;
    int   painVoiceIdx = 0;
    bool  inf6SlotArmour = false;
    int   defenseTierIdx = 0;
    bool  upperBodyOnly = false;
    bool  infWaterEndurance = false;
    bool  noDownedWrithing = false;
    bool  antiGrapple = false;
    bool  antiCarjack = false;
    bool  autoUnlockLockedVeh = false;
    bool  silentBreakIn = false;
    bool  handsFreeAutoWalk = false;
    int   capsuleModeIdx = 0;
    bool  stiffNoIk = false;
    bool  spotlessClean = false;
    bool  keepEngineOnExit = false;
    bool  agileVehEntry = false;
    bool  wildlifeTruce = false;
    bool  ignoreAutoDoors = false;
    bool  disableVibration = false;

    // ---- Teleport ----
    float tpForwardDist = 10.0f;
    int   savedSlotIdx = 0;
    std::array<SavedPos, 5> savedSlots{};
    int   keypadIdx = 0;
    bool  keypadProximityHud = false;
    bool  noclip = false;
    float noclipSpeed = 25.0f;
    bool  noclipGroundSnap = true;
    bool  freezePos = false;
    bool  zeroPlayerGravity = false;
    bool  lockInteriorRoom = false;
    bool  pauseMapZoomLock = false;

    // ---- Weapons ----
    int   loadoutKitIdx = 19; // SWAT Tactical
    bool  noReload = false;
    bool  infAllAmmo = false;
    float accuracyFloor = 1.0f;
    bool  oneTapHeadshots = false;
    bool  headshotLockOffset = false;
    bool  targetLockThruCover = false;
    bool  flashlightAlwaysOn = false;
    bool  enemyBlanksAura = false;
    bool  trophySystem = false;
    bool  returnToSenderShield = false;
    bool  hideHeldWeapon = false;
    int   explosionTypeIdx = 10; // Grenade
    int   specialGunIdx = 0;     // 0=Off, 1..21 full NodMenu special guns
    int   customVfxBlastIdx = 0; // 0..5 kCustomVfxBlasts
    bool  gravityGun = false;
    bool  adsBulletTime = false;
    float bulletImpactVfxScale = 1.0f;
    bool  enemiesDropWeapons = false;
    bool  autoExtinguishFire = false;
    bool  aimAssistAds = false;
    int   aimTargetZoneIdx = 0;
    int   aimPriorityIdx = 0;
    bool  aimIgnoreAllies = true;
    bool  aimLosCheck = true;
    int   gameTargetingModeIdx = 3;
    float aimFovDeg = 14.0f;
    float aimSmoothness = 0.25f;
    float aimMaxDist = 120.0f;
    bool  showAimFovCircle = false;
    bool  showCenterCrosshair = false;

    // ---- Vehicles ----
    bool  vehInvincible = false;
    bool  vehBulletproofTyres = false;
    bool  vehInfFuel = false;
    bool  vehNoEngineFires = false;
    bool  vehNoContactExplode = false;
    bool  vehAutoSkipHotwire = false;
    bool  vehAutoRepairClean = false;
    bool  vehAutoFlip = false;
    bool  vehSeatbelt = false;
    bool  vehAntiMissileLock = false;
    bool  vehNoEngineWear = false;
    bool  boatNeverSinks = false;
    bool  vehInvisible = false;
    bool  vehGhost = false;
    float vehDirtOverride = -0.1f;
    float vehMudOverride = -0.1f;
    float vehWetOverride = -0.1f;
    float vehWearOverride = -0.1f;
    float vehLightIntensity = 1.0f;
    int   vehLightRgbIdx = 0;
    bool  hornBoost = false;
    float hornBoostSpeed = 65.0f;
    bool  vehRocketHorn = false;
    bool  cruiseControl = false;
    float cruiseSpeedKmh = 120.0f;
    bool  autopilotWaypoint = false;
    bool  chauffeurWander = false;
    float autopilotSpeed = 25.0f;
    float vehPowerMult = 1.0f;
    float vehBoostForwardSpeed = 55.0f;
    float vehSpeedLimiter = 0.0f;
    bool  ghostThroughTraffic = false;
    bool  flamingTires = false;
    int   gearboxLockIdx = 0;
    bool  burnoutMode = false;
    bool  handbrakeLock = false;
    bool  vehBrakeLock = false;
    bool  superBrake = false;
    bool  trafficPlowAura = false;
    bool  ghostSirenTrafficPart = false;
    bool  propSmashingRam = false;
    bool  loweredStance = false;
    bool  muscleWheelie = false;
    bool  slipstreamDraft = false;
    bool  doorsNeverBreak = false;
    bool  antiClimbHull = false;
    bool  boatAnchorLock = false;
    bool  boatKeepAnchorDriving = false;
    float boatStabilityScalar = -0.1f;
    bool  boatIgnoreShallow = false;
    bool  hydraulicsBounce = false;
    float vehFrictionOverride = -1.0f;
    bool  driveOnWater = false;
    bool  heliFlightAssist = false;
    bool  muteStallWarning = false;
    bool  vehHoodView = false;
    int   headlightsModeIdx = 0;
    bool  cabinLight = false;
    bool  hazardLights = false;
    bool  sirenActive = false;
    bool  sirenNoDriver = false;
    bool  muteSirens = false;
    bool  dancingDoors = false;
    int   targetSeatIdx = 0;
    float trainSpeedOverride = -5.0f;
    bool  trainStopsAtStations = true;
    bool  trainDestruction = false;
    bool  dynamicUnderglow = false;
    int   underglowColorIdx = 0;
    float airBrakeDragMult = 1.0f;
    int   elsLightbarStage = 0;
    bool  taxiRoofLight = false;
    bool  forceHdVehicle = false;
    bool  impactShockwaveBumper = false;
    bool  untargetableAntiTheft = false;
    bool  autoUnlockCopRadio = false;
    float vtolNozzleTilt = -0.1f;
    float forkliftHeight = -0.1f;
    float towArmHeight = -0.1f;
    int   scriptedStuntIdx = 0;

    // ---- World & Chaos Subfolders ----
    float worldTimeScale = 1.0f;
    int   worldGravityIdx = 0;
    float aiMeleeDamageScale = 1.0f;
    bool  cityBlackout = false;
    int   trafficChaosIdx = 0;
    bool  quicksandTraffic = false;
    bool  foliageClearerAura = false;
    bool  calmCity = false;
    bool  allPedsFlee = false;
    float trafficChaosRange = 150.0f;   // Traffic Chaos reach (was a fixed 55 m)
    float crowdControlRange = 90.0f;    // Make All NPCs Flee / Calm City reach
    int   foliageEffectIdx = 0;         // 0 remove, 1 flatten, 2 blow apart, 3 push aside
    float foliageRadius = 25.0f;

    // Chaos Subfolder 1: Gravity, Vortex & Force Fields
    bool  tornadoVortex = false;
    bool  repelForceField = false;
    bool  vehicleMagnet = false;
    bool  pedGravityOrbit = false;
    bool  smartLootMagnet = false;
    bool  worldZeroGFloat = false;
    bool  freezeNearbyWorld = false;
    bool  navmeshCrowdBubble = false;
    bool  buoyantRagdolls = false;

    // Chaos Subfolder 2: Explosions, EMP & Destruction
    bool  meteorShower = false;

    // Chaos Subfolder 3: Crowd Chaos, Auras & Waves
    bool  npcRiotMode = false;
    bool  npcDanceParty = false;
    bool  drunkCityAura = false;
    bool  pacifyHandsUpAura = false;
    bool  piedPiperCrowd = false;
    bool  stareDownAura = false;
    bool  iceSlideCorpses = false;
    int   syncedCrowdWaveIdx = 0;

    // Chaos Subfolder 4: Traffic, Drivers & Squad Tactics
    bool  policeFreeSanctuary = false;
    bool  publicEnemyBullseye = false;

    // Chaos Subfolder 5: Wildlife & Hunter Tracking
    bool  tameWildlife = false;
    int   avianFlockIdx = 0;
    bool  hunterTrackingTrails = false;

    // Camera, Visuals, ESP & Chams
    bool  nightVision = false;
    bool  focusScreenFx = false;
    int   fpsClarityPresetIdx = 0;
    bool  autoClearScreenGrade = false;
    bool  forceFirstPerson = false;
    int   followCamDistIdx = 0;
    bool  noCameraShake = false;
    int   gameplayCamRigIdx = 0;
    bool  hardLockFollowDist = false;

    int   espDrawModeIdx = 0; // 0=DX12 Slate, 1=OOTB Game Sprites, 2=Both
    int   espColorThemeIdx = 0;
    bool  espPeds = false;
    bool  espVehicles = false;
    bool  espItems = false;
    bool  espWildlife = false;
    bool  espShowNames = true;
    bool  espNamedLootOnly = true;
    bool  espSnaplines = false;
    bool  chams3d = false;
    int   chamsHaloRadius = 3;
    float espMaxDist = 150.0f;
    int   espSyncTrim = 0;

    // Population
    bool  ghostHighway = false;
    bool  distantTrafficLod = false;
    float pedDensity = 1.0f;
    float trafficDensity = 1.0f;
    float parkedDensity = 1.0f;
    float movingTrafficDensity = 1.0f;
    float scenarioPedDensity = 1.0f;
    bool  randomCops = true;
    bool  randomTrains = true;
    bool  randomBoats = true;

    // ---- Weather & Clock ----
    int   timePresetIdx = 3;
    int   clockHour = 17;
    int   clockMinute = 30;
    bool  freezeClock = false;
    bool  syncSystemClock = false;
    int   clockSpeedIdx = 2;
    int   datePresetIdx = 1;
    bool  lockWeather = false;
    bool  zeusStormAura = false;
    float windSpeed = -1.0f;
    float rainIntensity = -0.1f;
    float roadWetness = -0.1f;
    float puddleLevel = -0.1f;
    bool  calmOcean = false;
    float waveCalmDecay = 1.0f;

    // ---- Radio ----
    int   musicCueIdx = 0;
    int   ambientSpeechIdx = 0;
    bool  mobileRadio = false;
    bool  mutePoliceScanner = false;
    bool  muteNpcChatterAura = false;
    float stereoGain = 1.0f;
    bool  persistentCarConv = false;
    bool  muteScriptedNpcChatter = false;
    bool  vehHornEnabled = true;

    // ---- New Features (Experimental — 100% Real SDK-Backed) ----
    bool  expTimeFreezeBubble = false;
    float expBubbleRadius = 18.0f;
    bool  expDominoTraffic = false;
    float expDominoImpulse = 38.0f;

    // ---- Phase 2: PTFX 2.0, Ghost Rider 2.0, Spooner & Auto-Doors ----
    int   ptfxOneShotIdx = 0;
    int   ptfxLoopPresetIdx = 0;
    int   ptfxImpactPresetIdx = 0;
    float ptfxScale = 1.0f;            // Expanded: 0.1x - 25.0x
    int   ptfxAmount = 1;              // Burst / emitter count: 1 - 20
    float ptfxSpreadRadius = 0.0f;     // Radial spread: 0 - 15 m
    float ptfxHeightOffset = 0.35f;    // Vertical offset: -3 - +12 m
    float ptfxAutoPulseFreq = 0.0f;    // 0 = OFF, else 0.05s - 3.0s auto-pulse interval
    int   ptfxMotionModeIdx = 0;       // 0=Static, 1=Orbit Ring, 2=Behind Trail, 3=Rain From Sky, 4=Fountain Ring
    float ptfxMotionSpeed = 2.0f;      // 0.5x - 8.0x
    int   ptfxColorPresetIdx = 0;      // 0=Native FX color, 1..11 custom RGB tint
    bool  ptfxRainbowMode = false;     // Live HSV rainbow cycle on active loops
    bool  ptfxBodyAura = false;
    bool  ptfxWheelTrails = false;
    bool  ptfxGhostRider = false;
    int   ptfxGhostStyleIdx = 0;       // Any of the 32 loop presets
    int   ptfxGhostBoneModeIdx = 3;    // 0=Head Only, 1=Head+Hands, 2=Full Body, 3=Full Body+Wheels
    bool  ptfxGhostScorchTrail = false;
    bool  ptfxImpactEnabled = false;
    int   ptfxImpactAmount = 1;        // 1 - 8 bursts per bullet impact
    int   spoonerBoneIdx = 0;
    float spoonerOffsetZ = 0.0f;
    float spoonerRotYaw = 0.0f;
    bool  autoUnlockDoors = false;

    // ---- Phase 6: Scene Creator Studio ----
    bool  sceneWorkspaceOpen = false;  // Dedicated 4-zone Director Studio mode!
    bool  sceneStudioCam = false;
    float sceneStudioCamSpeed = 18.0f;
    bool  sceneShowReticle = true;
    // Terrain Sculpt / Studio Landscape mode (EXPERIMENTAL, features/terrain_sculpt_fx): edits map ground collision
    bool  terrainSculptMode = false;
    int   terrainTool = 0;             // 0 raise, 1 lower, 2 flatten, 3 smooth
    float terrainRadius = 60.0f;       // m (map collision has a point every ~25-50 m on open ground)
    float terrainStrength = 3.0f;      // m per second while painting (one menu "Apply" = one second)
    float terrainFalloff = 0.6f;       // 0 hard edge .. 1 soft from the centre
    int   terrainAffects = 1;          // 0 ground tiles only, 1 ground (terrain + roads, no walls), 2 all map collision
    bool  terrainKeepEdits = true;     // re-apply edits when the area streams back in
    bool  terrainShowMesh = true;      // collision wireframe in Scene Studio
    // Studio workspace mouse brush (written by the UI thread, read by the script thread)
    bool  terrainMouseValid = false;   // the cursor is over the open 3D viewport
    float terrainMouseNX = 0.5f, terrainMouseNY = 0.5f;
    bool  terrainPaintDown = false;    // left mouse held after a press inside the viewport
    bool  terrainPaintInvert = false;  // Shift held
    bool  sceneShowDirectorHud = true;
    bool  sceneFrozen = true;
    float sceneSlowMo = 1.0f;
    float sceneReticleDist = 14.0f;
    int   scenePlaceKindIdx = 0;       // 0=Vehicle, 1=NPC/Actor, 2=Animal, 3=Prop, 4=PTFX Emitter
    float scenePlaceHeading = 0.0f;
    bool  scenePlaceFrozen = true;
    int   sceneSelectedIdx = 0;
    float sceneEditPosStep = 0.5f;
    float sceneEditOffX = 0.0f;        // Live relative slider offset X (-20..+20 m)
    float sceneEditOffY = 0.0f;        // Live relative slider offset Y (-20..+20 m)
    float sceneEditOffZ = 0.0f;        // Live relative slider offset Z (-10..+25 m)
    float sceneEditPitch = 0.0f;
    float sceneEditRoll = 0.0f;
    float sceneEditYaw = 0.0f;
    bool  sceneEditFrozen = true;
    bool  sceneEditInvincible = false;
    int   sceneEditFxPresetIdx = 0;
    float sceneEditFxScale = 2.0f;
    float sceneEditFxPulse = 0.65f;
    // Scene FX subtypes (BETA) — Details mirror of the selected FX item (kind 4)
    int   sceneEditFxType = 0;          // 0 = Pyro, 1 = Point Light, 2 = Fog Volume, 3 = Post-Process Zone (read-only in UI)
    float sceneEditFxR = 1.0f, sceneEditFxG = 0.85f, sceneEditFxB = 0.65f;
    float sceneEditFxRange = 8.0f;      // light range (m)
    float sceneEditFxIntensity = 4.0f;  // light intensity
    float sceneEditFxExtX = 8.0f, sceneEditFxExtY = 8.0f, sceneEditFxExtZ = 4.0f;   // PP zone half size (m)
    float sceneEditFxFeather = 3.0f;    // PP zone edge blend (m)
    float sceneEditFxStrength = 1.0f;   // PP zone strength / fog opacity
    int   sceneEditFxTcIdx = 0;         // PP zone timecycle (index into the ShadesData timecycle list)
    int   sceneEditFxFogIdx = 0;        // fog preset
    int   sceneActorKitIdx = 19;       // SWAT Tactical default
    int   sceneActorAnimIdx = 0;
    int   sceneActorFactionIdx = 0;    // 0=Neutral, 1=Player Ally, 2=Faction A, 3=Faction B, 4=Police, 5=Hostile
    int   sceneActorRoleIdx = 0;       // 0=Stand Guard, 1=Patrol, 2=Attack Player, 3=A vs B Shootout, 4=Flee, 5=Follow Player, 6=Drive Veh, 7=Dance/Emote
    int   sceneActorSpeechIdx = 0;
    int   sceneActorSpeechVar = 0;     // 0..6 Delivery Style (Force/Standard/Shouted/etc.)
    int   sceneActorSpeechTake = 0;    // 0=Auto, 1..20 specific voice line variation/take
    int   sceneCamBookmarkIdx = 0;     // 0..5 (6 Camera Bookmarks)
    int   sceneScenarioIdx = 0;        // 0..11 (12 Built-In 1-Click Scenarios)
    int   sceneDiskSlotIdx = 0;        // Save/Load slot index (dynamic list)

    // ---- Phase 3: Spawner (NEW) ----
    int   spawnerVehCatIdx = 0;
    int   spawnerVehIdx = 0;
    bool  spawnerVehInside = true;
    bool  spawnerVehUnlocked = true;
    int   spawnerNpcCatIdx = 0;
    int   spawnerNpcIdx = 0;
    int   spawnerAnimalCatIdx = 0;
    int   spawnerAnimalIdx = 0;
    int   spawnerPropCatIdx = 0;
    int   spawnerPropIdx = 0;
    int   spawnerBgCount = 2;
    int   spawnerBgKitIdx = 0;
    int   spawnerDropKitIdx = 19;      // Separate from Bodyguard Weapon Kit!
    bool  spawnerBgInvincible = true;

    // ---- Phase 4: Character Swap, Economy & Minigames (NEW) ----
    int   charSwapIdx = 0;
    bool  richNpcDrops = false;
    int   npcDropCashAmount = 25000;
    bool  instantHoldPrompts = false;

    // ---- Phase 5: Advanced Weapons, Vehicle Fly, FreeCam, RT & 24 Engine Tweaks (NEW) ----
    bool  wpnOneHitKill = false;
    bool  wpnNonLethal = false;
    bool  wpnTriggerbot = false;
    bool  wpnHitmarkers = true;
    bool  vehFlyMode = false;
    float vehFlySpeed = 32.0f;
    bool  freeCamEnabled = false;
    float freeCamSpeed = 24.0f;
    bool  gfxHideHud = false;
    bool  gfxThermalVision = false;
    bool  gfxDisableRtRefl = false;
    std::array<bool, 25> engineTweaks{};

    // ---- Phase 8: Chopshop Customizer, Expanded CharSwap + Voice Scanner, Minigames & LeonidaLoader FX ----
    int   minigameLocIdx = 0;
    int   ps5PlaceIdx = 0;
    int   ps5SecretIdx = 0;
    int   sceneActorWeaponIdx = 33;     // Specific weapon for Scene Creator NPCs
    int   chopshopCompatIdx = 0;
    int   chopshopPresetIdx = 0;
    int   chopshopPaintSwatchIdx = 1;   // Vice Sunset Pink
    int   chopshopExtraSlot = 1;
    // Vehicle Customizer v2 (menu indices into the live part lists of the current vehicle)
    int   custGroupIdx = 0;
    int   custSlotIdx = 0;
    int   custPartIdx = 0;
    int   custPaintSlotIdx = 0;
    int   custPaintIdx = 0;
    int   custLookIdx = 0;
    int   custBuildSlot = 1;
    int   custPropCount = 8;
    int   custBodyIdx = 0;
    int   garageSlotIdx = 0;
    bool  custLivePreview = true;
    // Body Shaper Engine: 20 region sliders (0..7 face, 8..19 body, -100..+100), Fine Tune, options
    float shaperRegion[20] = {};
    float shaperStrength = 1.0f;
    float shaperSize = 1.0f;
    int   shaperKeyIdx = 0;
    float shaperKeyValue = 0.0f;
    int   shaperKeyRegion = 0;
    int   shaperProfileSlot = 1;
    bool  shaperKeepOn = true;
    bool  shaperShowAll = false;
    // Body Shape Pro (body_rig_fx): percent on top of the character's own body; kept per character in ShadesBodyRig.ini
    bool  rigOverdrive = true;       // sliders past 100% (up to 600%) really go past the game's own range
    float rigFat = 0.0f;             // Body Fat master (-100..600): every fat control at once
    float rigMuscle = 0.0f;          // Body Muscle master (-100..600)
    float rigBody[36] = {};          // the 36 named body controls (-100..600)
    float rigSize = 100.0f;          // whole body size, percent (50..600)
    float rigFace[30] = {};          // face sliders (-100..300)
    float rigFit[8] = {};            // clothes fit, centimetres
    float rigBounce[4] = { 0.0f, 0.0f, 50.0f, 50.0f };   // breast, butt, softness, settling (percent)
    int   rigPresetIdx = 0;
    int   rigExtraIdx = 0;
    float rigExtraValue = 0.0f;      // Extra Controls: amount for the selected unnamed control (-100..600)
    // Player+ (player_plus_fx)
    bool  heatFaceIcon = true;       // police description: appearance icon (hair, face, hat, glasses)
    bool  heatOutfitIcon = true;     // clothing icon (shirt, trousers)
    bool  heatCarIcon = true;        // vehicle icon
    bool  fpGameView = false;        // the game's own first-person view (camera component request)
    bool  fpInVehicles = false;
    bool  fightAsCharacter = true;   // Character Swap: carry your fighting over to the ped you become
    bool  fightCopyFlags = false;    // ... and every config flag / combat attribute that differs (EXP)
    bool  animalControls = true;     // as an animal: R attack, Space jump / fly, E call
    // Police & Service Vehicles (police_vehicles_fx)
    int   pvVersionIdx = 0;          // service version of the current car (police, sheriff, taxi...)
    bool  pvNitrous = false;         // Unlimited Nitrous: the shop's nitrous part, kept full
    bool  pvTrackerFreeSpawns = true; // Police & Service spawns: take the tracker off
    // Wear Their Look / Wardrobe 2
    bool  wearLookKeep = true;       // keep the look on (put back twice a second if the game changes it)
    int   wardrobe2Cat = 0;
    int   wardrobe2Item = 0;
    int   wardrobe2Method = 0;       // 0 Rebuild Look (Kerosene's default), 1 Put On Piece
    bool  wardrobe2AllBodies = false; // list men's and women's pieces
    int   wearLookCat = 0;
    int   wearLookModel = 0;
    int   wearLookIndex = 0;
    // Locations
    int   locationCat = 0;
    int   locationIdx = 0;
    // Bone Scaler (bone_scaler_fx): per part, 1 = normal
    bool  boneScaleOn = true;
    int   boneScaleMethod = 0;       // 0 natural (size carries to attached bones), 1 push out, 2 this bone only
    float boneSize[15]   = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float boneLength[15] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float boneThick[15]  = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    float vehRainbowSpeed = 1.2f;
    int   charSwapLiveNpcIdx = 0;
    int   charSwapLiveAnimalIdx = 0;
    bool  charSwapAutoScanVoices = true;
    int   charSwapVoiceIdx = 0;
    bool  zombieApocalypse = false;
    bool  zombieHordeAuto = false;
    bool  zombieShamblers = true;
    bool  zombieAtmosphere = false;
    int   zombieWaveSize = 8;
    float zombieSpeedMult = 1.15f;
    int   zombieHealth = 200;
    bool  zombieRounds = false;          // Zombie Rounds mode (50 rounds, miniboss every 6)
    int   zombieRoundDifficulty = 1;     // 0 Easy, 1 Normal, 2 Hard, 3 Nightmare
    bool  chaosModeEnabled = false;
    float chaosIntervalSec = 12.0f;
    bool  blackHoleGun = false;
    bool  shootVehiclesGun = false;

    // ---- Give Weapons (features/give_weapons_fx) ----
    int   gwCategoryIdx = 0;           // 0 = all, 1.. = data::kGiveWeaponCategoryNames
    int   gwWeaponIdx = 0;
    int   gwAmmo = 240;                // ammo given with each gun
    bool  gwEquipOnGive = true;
    bool  gwIgnoreCarryLimit = false;  // the game's own "force" give mode (skips the carry-capacity check)

    // ---- Shades v2.0: Inventory Armory, Consumables, Currency, Stats & Relationship ----
    int   v2WepCatalogIdx = 0;         // unused since Give Weapons replaced the old catalog give
    int   v2WepCompIdx = 0;
    // Combat Modes (Weapons > Combat Modes, 2026-12-11): react to hits you land (meta_tuning_fx hit tracker)
    bool  cbFireRounds = false;
    bool  cbStunRounds = false;
    bool  cbVampireRounds = false;
    bool  cbDisintegrateKill = false;
    bool  cbCashPerKill = false;
    int   cbCashPerKillAmount = 100;
    bool  v2WepCompAnyGun = false;   // list every attachment in the game, not only the ones made for the held gun
    bool  v2WeaponNeverDegrade = false;
    int   v2InvCatIdx = 0;
    int   v2InvItemIdx = 0;
    int   v2InvQty = 10;
    int   v2CashSlotIdx = 0;       // 0=Wallet, 1=Bank, 2=Pocket
    int   v2StatCatIdx = 0;
    int   v2StatPrefixIdx = 0;     // 0=Auto Active Protag, 1=Jason, 2=Lucia, 3=SP Global
    int   v2StatIdx = 0;
    int   v2StatValue = 100;
    int   v2RelScore = 75;
    int   v2RelTier = 2;
    bool  v2RelFrosty = false;
    bool  v2RelFrozen = false;
    float v2TempJason = 50.0f;
    bool  v2TempJasonLock = false;
    float v2TempLucia = 50.0f;
    bool  v2TempLuciaLock = false;

    // ---- Shades v2.0: Wardrobe (9,987), Outfits (353), Carry Bags, Tattoos (1,458), Morphs (27), Anims & Vocals ----
    int   v2WardrobeSlotIdx = 0;
    int   v2WardrobeGenderIdx = 0; // 0=Auto Match Ped, 1=All, 2=Male, 3=Female
    int   v2WardrobeItemIdx = 0;
    int   v2OutfitIdx = 0;
    int   v2CustomOutfitSlot = 1;  // 1..10
    int   v2CarryBagIdx = 0;       // 0..8 (9 real 3D bags)
    int   v2TattooZoneIdx = 0;
    int   v2TattooItemIdx = 0;
    int   v2MorphIdx = 0;
    float v2MorphValue = 0.0f;
    std::array<float, 32> v2MorphValues{};
    float v2PedScale = 1.0f;
    int   v2AnimCatIdx = 0;
    int   v2AnimIdx = 0;
    int   v2MoveStyleIdx = 0;
    int   v2AnimalVocalIdx = 0;

    // ---- Shades v2.0: Missions (145), Water/Flood, World Density/FOV/LOD, Locations (152) & .ms Macros ----
    int   v2MissionChapIdx = 0;
    int   v2MissionIdx = 0;
    int   wsCatIdx = 0;          // Encounters & Side Content: category
    int   wsIdx = 0;             // Encounters & Side Content: entry in that category
    float v2WaterOffset = 0.0f;    // -100..+120 m
    int   v2SeaState = -1;         // -1=default, 0..12 game, 13..58 hard override
    // Ocean wave shape (rage::setOceanWaveShape): 0 big swell, 1 medium, 2 small; 1.0 = the game's own
    float oceanWaveHeight[3] = { 1.0f, 1.0f, 1.0f };
    float oceanWaveLength[3] = { 1.0f, 1.0f, 1.0f };
    bool  oceanKeepSmallSharp = true;
    // Wave motion (rage::setOceanWaveExtras / setOceanWaveDirection / setOceanTurbulence)
    float oceanWaveSteep = 1.0f;       // height / length ratio
    float oceanWaveSpeed = 1.0f;       // shared value 3 (speed test)
    int   oceanTurbulence = -1;        // -1 game, 0 smooth long swell .. 100 chaotic chop (wind fetch 1000 km .. 1 km)
    int   oceanDirMode = 0;            // 0 game wind, 1 fixed, 2 wind + offset, 3 spinning
    int   oceanDirDeg = 0;
    float oceanDirSpin = 20.0f;        // deg/s
    bool  oceanDirInstant = true;
    float oceanWaveRaw[15] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    int   oceanPattern = 0;
    bool  v2GhostTown = false;
    float v2CamFovDeg = 0.0f;      // 0=Game Default, 25..115 deg
    float v2LodScale = 1.0f;       // 0.5..4.0x
    int   v2LocCatIdx = 0;
    int   v2LocIdx = 0;
    int   v2MacroIdx = 0;

    // ---- Shades v2.0: Vehicle Customs v2 (Direct RGB, Neon, Livery, Fuel, Trackers, Unlock) ----
    int   v2VehPriR = 255, v2VehPriG = 40, v2VehPriB = 130;
    int   v2VehSecR = 20,  v2VehSecG = 210, v2VehSecB = 255;
    bool  v2VehRainbowDirect = false;
    bool  v2VehRainbowSec = false;
    bool  v2NeonLeft = false, v2NeonRight = false, v2NeonFront = false, v2NeonBack = false;
    int   v2NeonR = 0, v2NeonG = 240, v2NeonB = 255;
    bool  v2VehRainbowNeon = false;
    int   v2VehLiveryIdx = 0;
    bool  v2AutoDisableTracker = false;
    bool  v2AutoUnlockExclusive = false;
    int   v2VehModCatIdx = 0;

    // ---- Shades Studio v2.1: Live Engine Meta & Tuning Editor (CHandlingData / CWeapon / Atmosphere / ShadesData) ----
    bool  metaVehLiveEnabled   = false;
    float metaVehGripMult      = 1.0f;    // Direct physComp +0x444 (0.1..5.0)
    float metaVehTopSpeedMod   = 1.0f;    // Direct physComp +0x460 (0.2..5.0)
    float metaVehTransSpeed    = 1.0f;    // Direct transComp +0x8C (0.2..4.0)
    float metaVehFlatMaxVel    = 0.0f;    // 0=Stock, or live CHandlingData +0x9C override (m/s)
    float metaVehGravity       = 9.8f;    // Direct set_veh_gravity (-15.0..+30.0)
    float metaVehAccelBoost    = 0.0f;    // Extra longitudinal drive force (0..40)
    float metaVehBrakeBoost    = 1.0f;    // Brake multiplier (0.2..5.0)
    float metaVehDownforce     = 0.0f;    // Speed-scaled vertical downforce (0..30)
    float metaVehDriftSlip     = 0.0f;    // Rear yaw slip assist (0..3.0)
    int   metaVehPresetSlot    = 1;       // 1..10 JSON slots
    // Handling Studio v2 (2026-12-11): values in the game's own units
    float metaVehTopSpeedPct   = 0.0f;    // MODIFY_VEHICLE_TOP_SPEED percent (-50..+100)
    float metaVehSteerBoost    = 0.0f;    // extra turn rate from steering input (0..3)
    float metaVehStability     = 0.0f;    // anti-roll / anti-spin damping (0..1)
    bool  metaVehAirControl    = false;   // steer + pitch the car in the air
    bool  metaVehLaunchControl = false;   // hold brake + gas, release brake to launch
    bool  metaVehDriftTyres    = false;   // SET_VEHICLE_REDUCE_GRIP
    bool  metaVehNoSpeedCap    = false;   // lift the entity max speed cap

    bool  metaWepLiveEnabled   = false;
    float metaWepDamageMult    = 1.0f;    // 0.1..20.0x
    float metaWepFireRateMult  = 1.0f;    // 1.0..8.0x
    float metaWepKnockback     = 0.0f;    // Extra hit impulse (0..60)
    float metaWepSpreadFloor   = 1.0f;    // 0.0..2.0
    bool  metaWepNoRecoil      = false;
    int   metaWepProjModeIdx   = 0;       // 0=Stock, 1=Explosive, 2=Fire, 3=Railgun, 4=WaterJet, 5=Flare, 6=Shockwave
    int   metaWepPresetSlot    = 1;       // 1..10 JSON slots

    int   metaWeatherCatIdx    = 0;       // 0=All, 1=base, 2=americas, 3=summer, 4=autumn, 5=spring, 6=mission
    int   metaWeatherIdx       = 0;       // Index into filtered 168 GTA VI weathers
    int   metaTimecycleIdx     = 0;       // Index into searchable 4,564 timecycles
    float metaTimecycleStrength = 1.0f;   // 0.0..2.0
    float metaTimecycleTransSec = 1.5f;   // 0.0..10.0s
    int   metaAtmoPresetSlot   = 1;       // 1..10 JSON slots

    int   metaExpTagIdx        = 0;       // Index into all 68 GTA VI explosions
    float metaExpRadiusScale   = 1.0f;    // 0.2..5.0
    float metaExpCamShake      = 0.5f;    // 0.0..3.0
    int   metaRadioIdx         = 0;       // Index into all 143 GTA VI radio stations (incl. hidden!)
    int   metaInteriorIdx      = 0;       // Index into 1,357 positioned MLO interiors
    int   metaWorldLocIdx      = 0;       // Index into 879 positioned world locations
    int   metaObjGroupIdx      = 0;       // Index into 204 ShadesData object sets
    int   metaObjIdx           = 0;       // Index into 26,531 objects
    int   metaScenarioIdx      = 0;       // Index into 1,536 named GTA VI scenarios

    // ---- Shades Studio 2.0: Interactive Viewport Gizmo, Click-Select, Parenting & Sequencer ----
    bool  sceneLocalSpace      = false;   // false=World XYZ, true=Entity Local XYZ
    bool  sceneBBoxSnapOnPlace = true;    // Auto-align bottom of bbox to ground on placement
    int   sceneSeqDurPerKf     = 4;       // Seconds per camera spline segment (1..20s)
    bool  sceneSeqLoop         = true;
    int   sceneJsonSlotIdx     = 0;
    // Live UI -> Script interactive viewport drag/click bridge (protected by g_mutex)
    float sceneDragDeltaX      = 0.0f;    // Accumulated world-space delta from mouse gizmo drag
    float sceneDragDeltaY      = 0.0f;
    float sceneDragDeltaZ      = 0.0f;
    float sceneDragRotYaw      = 0.0f;
    bool  sceneViewportClickPending = false;
    float sceneViewportClickNX = 0.5f;    // Normalized 0..1 screen coords for click-to-select
    float sceneViewportClickNY = 0.5f;
    // Native Entity Resizer (Cars, Props, NPCs, Animals — fwEntity::SetMatrix +0x5C/+0x6C & Metabolism Scale)
    float sceneEditScale       = 1.0f;    // Uniform scale (0.20x .. 5.00x)
    float sceneEditScaleXY     = 1.0f;    // Width/Depth XY scale (0.20x .. 5.00x)
    float sceneEditScaleZ      = 1.0f;    // Height Z scale (0.20x .. 5.00x)
    float liveVehScale         = 1.0f;    // Live current-vehicle resizer outside Scene Studio (0.25x .. 4.00x)
    // Scene Studio Idle Cinematic Cam Prevention + Per-Asset Inspector Properties
    bool  nativeFirewall       = true;    // Native Firewall: gate risky task/speech natives (defer/block unsafe calls)
    bool  crashRecovery        = true;    // Last-resort crash recovery: abort a crashing game function instead of dying
    bool  sceneShowPreview     = true;    // Scene Studio: show the asset picture card (rage.tools renders)
    bool  sceneAutosave        = true;    // Scene Editor: periodic auto-save + crash backups to ShadesScenes\_autosave
    int   sceneAutosaveMin     = 3;       // Minutes between auto-saves (1..30)
    bool  sceneSafeMode        = true;    // Scene Editor: block direct engine-memory writes (resets ON every session)
    bool  sceneDisableIdleCam  = true;    // Blocks GTA VI's automatic AFK/idle cinematic camera while Scene Studio is open!
    bool  sceneEditVisible     = true;
    bool  sceneEditCollision   = true;
    bool  sceneEditDynamic     = false;
    bool  sceneEditGravity     = true;
    bool  sceneEditKickable    = false;
    float sceneEditAlpha       = 255.0f;  // 0..255 opacity
    float sceneEditTintIdx     = 0.0f;    // 0..31 object tint / material palette index
    float sceneEditBurnLevel   = 0.0f;    // 0.0..1.0 prop char/burn level
    float sceneEditMatFill     = 0.0f;    // 0.0..1.0 material fill level
    float sceneEditLodDist     = 300.0f;  // 50..2000m LOD distance
    float sceneEditBreakScale  = 1.0f;    // 0.2..5.0x prop fragment break scale
    float sceneEditVehDirt     = 0.0f;    // 0.0..1.0 vehicle dirt level
    float sceneEditVehLivery   = 0.0f;    // 0..24 vehicle livery index
    bool  sceneEditVehNeonOn   = false;   // vehicle 4-channel neon toggle
    int   sceneEditVehPaintIdx = 0;       // 0..15 primary RGB paint swatch
    int   sceneEditVehSecIdx   = 0;       // 0..15 secondary RGB paint swatch
    int   sceneEditVehNeonIdx  = 0;       // 0..15 neon RGB swatch
    int   sceneVehPartIdx      = 0;       // Index into scanned compatible vehicle mods
    int   sceneVehLookIdx      = 0;       // Index into matching vehicle look presets
    int   sceneNpcOutfitIdx    = 0;       // Index into 353 GTA VI outfits
    int   sceneNpcBagIdx       = 0;       // Index into 9 carry bags
    int   sceneNpcMoveIdx      = 0;       // Index into movement styles
    int   sceneAnimalBreedIdx  = 0;       // Index into 261 GTA VI animal species/breeds
    int   sceneAnimalVocalIdx  = 0;       // Index into 7 animal vocalizations
    int   sceneActorScenIdx    = 0;       // Index into actor's scanned/compatible scenarios (or filtered list)
    int   sceneFxTypeIdx       = 0;        // Content Drawer FX folder: 0 Pyro, 1 Point Light, 2 Fog Volume, 3 PP Zone (BETA)
    int   sceneLightPresetIdx  = 0;
    int   sceneFogPresetIdx    = 0;
    int   scenePpTcIdx         = 0;        // timecycle picked for a new PP zone
    int   sceneEnvPresetIdx    = 0;        // Scene Look preset (weather + time of day)
    char  sceneAnimSearch[48]{};          // Animation Library search text (478k clips)
    int   sceneAnimLibIdx      = 0;        // Selected row in the Animation Library results
    bool  sceneAnimLibLoop     = true;     // Loop the picked clip (off = play once and hold the last frame)
    char  sceneScenSearch[48]{};          // Live search filter string for scenarios (shared UI -> scene_creator)
    // Shades Studio 2.3 — Experimental Blueprint Mode (Hierarchy, Outliner Drag-Attach & Bone Slots)
    bool  sceneBlueprintMode     = false; // Enables Blueprint Mode strip, badges & Outliner drag-attach
    bool  sceneBpAutoAttachPlace = false; // Auto-attach newly placed entities to active Blueprint Head
    int   sceneEditAttachBoneIdx = 0;     // 0=Root, 1=Head, 2=RHand, 3=LHand, 4=Pelvis, 5=Spine, 6=Feet
    bool  sceneEditAttachCol     = false; // Collision toggle on attached Blueprint child (default OFF)
    bool  sceneBpDragPending     = false; // UI -> Script bridge for Outliner Drag-and-Drop Attach/Detach
    int   sceneBpDragSrcUid      = 0;
    int   sceneBpDragDstUid      = 0;     // 0 = Detach to World Root
    // Studio Water FX kit (water EFFECTS only: real swimmable water is baked into the map and can't be moved)
    int   sceneWaterKitIdx       = 0;     // picked tile in the Content Drawer "Water FX" folder
    bool  sceneWaterOn           = false; // scene Water & Waves override active (reset on workspace close / Clear Scene)
    float sceneWaterLevel        = 0.0f;  // sea level offset added on top of the World setting, -20..+30 m
    float sceneWaveLevel         = -1.0f; // ocean wave strength: -1 = game default, 0..12 (Beaufort scale)
    // Content Drawer "Buildings" folder (catalog read from the game's Building pool, see building_catalog_fx.h)
    int   sceneBuildingIdx       = 0;     // picked tile
    int   sceneBuildingCatIdx    = 0;     // category dropdown
    bool  sceneBuildingWithParts = true;  // spawn the pieces that stand on the same spot (details, glass) attached
    float sceneBuildingYaw       = 0.0f;  // extra heading for the next placement, degrees
    // Content Browser "DLC" folder (data/dlc_packs.h)
    int   sceneDlcPackIdx        = 0;     // which pack (subfolder)
    int   sceneDlcItemIdx        = 0;     // picked item, index into the pack's item list
    int   sceneDlcCatIdx         = 0;     // category dropdown (0 = All)
    bool  sceneHoldStatic        = true;  // static NPCs / animals: reactions off + put back on their mark (Feature Guard can turn it off)
    int   ownGfxMode             = 0;     // Scene Studio on the own D3D12 renderer (engine/own_gfx): 0 classic overlay, 1 own (session only, never saved)
    bool  nativeCapture          = false; // Mission capture: record the game's sound / effect / look / map calls (session only, never saved)
    bool  sceneSoundSpatial      = true;  // Sound zones play from the zone's spot (false = same volume everywhere, the old way)
    bool  sceneSoundZones        = true;  // placed Sound zones play (BETA; Feature Guard turns this off if the audio calls fault)
    // ---- Settings ----
    bool  lockControlsOpen = true;
    bool  controllerMenuNav = true;
    bool  controllerOpenCombo = true;
    bool  showMiniHud = true;
    bool  autoMatchUnits = true;
    bool  showTacticalRadar = false;
    bool  showTopCompass = true;
    bool  showAimInspector = false;
    bool  minimapZoomOverride = false;
    bool  hideAltimeter = false;
    bool  hideInfoCards = false;
    bool  movieSubtitles = true;
    bool  autoClearSpinner = false;
    bool  showLiveBlipSprite = false;
    int   extraToggleKeyIdx = 0;
    bool  sessionTelemetryLog = false;

    // ---- rage.tools extras (features/rage_extras_fx.cpp) ----
    bool  rxHealthBuff = false;
    bool  rxStaminaBuff = false;
    bool  rxAbilityBuff = false;
    bool  rxStayCleanDry = false;
    bool  rxLawIgnore = false;
    float rxNoiseMult = 1.0f;        // footstep / movement noise heard by NPCs (1 = game default)
    float rxVehDefense = 1.0f;       // damage you take while in a vehicle (1 = game default)
    bool  rxMuteSpeech = false;
    bool  rxDrunkVoice = false;
    bool  rxUnderwaterGuns = false;
    bool  rxNoWeaponBlock = false;
    bool  rxEngineShield = false;
    bool  rxRigidWheels = false;
    bool  rxPolitePeds = false;
    float rxShockRange = 1.0f;       // how far crowds notice gunshots / crashes (1 = game default)
    bool  rxDistantSirens = false;
    bool  rxSnowCover = false;
    float rxSnowAmount = 0.6f;
    int   rxSnowSourceIdx = 0;   // 0 Hail weather (the game's full-map snow), 1 script override only
    bool  rxPinBeacons = true;
    int   rxPinIdx = 0;
    std::array<SavedPos, 8> rxMapPins{};

    // World AI (session only, not saved): vehicle AI & anchors
    bool  aiAnchorMyVeh = false;
    int   aiPartyIdx = 0;          // Traffic Party mode (0 off)
    bool  vehDoorChaos = false;     // nearby cars flap their doors
    bool  vehLightShow = false;     // nearby cars flash lights in a wave
    bool  vehMyDoorChaos = false;   // your own car's doors dance
    float aiTrafficRadius = 100.0f;
    bool  aiDriverOverride = false;
    int   aiDriveStyleIdx = 0;
    float aiDriverAggro = 0.5f;
    float aiDriverAbility = 1.0f;
    float aiDriverRacing = 0.0f;
    float aiDriverCruise = 0.0f;      // 0 = leave speed alone
    // Skin swap (any character)
    int   skinSrcKind = 0;            // 0 story, 1 NPC, 2 animal, 3 random human, 4 random animal
    int   skinStoryIdx = 0;
    int   skinNpcIdx = 0;
    int   skinAnimalIdx = 0;
    int   skinTargetIdx = 0;          // 0 aimed or nearest, 1 everyone nearby, 2 myself
    int   skinMethodIdx = 0;          // 0 auto, 1 copy look onto the same character, 2 replace with a new body
    // Unhinged morphs
    bool  morphAnimalPlague = false;
    float morphIntensity = 1.0f;
    int   morphWarpIdx = 0;           // Body Warp shape: Giant, Tiny, Stretched, Squashed, Pancake, Random
    bool  morphGlitchPlague = false;  // every few seconds the closest person glitches
    // Real water (experimental, session only)
    float waterPoolSize = 40.0f;      // metres, square
    float waterPoolDepth = 3.0f;      // surface height above your feet
    bool  waterPoolAhead = true;      // place in front of you instead of on top of you
    bool  waterRising = false;        // the last pool keeps rising
    float waterRiseSpeed = 0.5f;      // metres per second
    float waterPoolLength = 40.0f;    // metres north-south (Water Size is east-west)
    bool  waterPoolRound = false;     // round / oval instead of a rectangle
    int   waterLookIdx = 0;           // 0 copy the closest water, 1 copy the ocean
    float waterRiseMax = 40.0f;       // Rising Flood stops this far above where the water started
    bool  waterSwell = false;         // placed water slowly rises and falls
    float waterSwellHeight = 0.4f;    // metres up and down
    float waterSwellPeriod = 6.0f;    // seconds for one swell
    float waterFloodRadius = 1200.0f; // World Flood reach around you, metres
    bool  waterWaveMesh = true;       // cover placed water with the game's animated Vice Beach water model
    float waterWaveMeshZ = 0.0f;      // Wave Surface height relative to the swim surface, metres
    // Lua scripts
    int   luaScriptIdx = 0;           // selected file in scripts\ShadesScripts\lua
    bool  phoneLandscape = false;     // World > In-Game Phone: turn the phone in the hand sideways (features/phone_fx)
    bool  hashCheckOverride = false;  // Developer & Diagnostics: debug hook, listed hashes make one BOOL NATIVE(Hash) return TRUE
};

struct ToastEntry {
    std::string text;
    float timer = 2.6f;
    float maxTime = 2.6f;
    float slide = 28.0f;
};

struct KeybindEntry {
    uint32_t    vk = 0;
    std::string itemLabel;
};

// Shared globals protected by g_mutex
extern std::recursive_mutex      g_mutex;   // recursive: the UI frame holds it, and nested locks (toasts, label syncs) must not throw
extern ShadesState               g_state;
extern HudSnapshot               g_hud;
extern std::vector<ActionId>     g_pendingActions;
extern std::vector<ToastEntry>   g_toasts;
extern std::vector<std::string>  g_bookmarks;
extern std::vector<KeybindEntry> g_keybinds;
extern std::atomic<bool>         g_menuOpen;
extern const NodHostBridge*      g_bridge;

inline void pushAction(ActionId id) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_pendingActions.push_back(id);
}

namespace features::telemetry { void logToast(const std::string& msg); }
namespace engine::scene_log { void event(const char* tag, const char* fmt, ...); }

inline void pushToast(const std::string& msg) {
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_toasts.insert(g_toasts.begin(), ToastEntry{ msg, 2.6f, 2.6f, 28.0f });
        if (g_toasts.size() > 3) g_toasts.pop_back();
    }
    features::telemetry::logToast(msg);
    engine::scene_log::event("TOAST", "%s", msg.c_str());
}

void saveConfigIni(bool showToast = true);
void requestConfigSave();
void loadConfigIni();
void resetStateDefaults();

} // namespace shades
