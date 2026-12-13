#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "engine/rage_engine.h"
#include "engine/sig_scan.h"
#include "engine/world_pools.h"
#include "engine/scene_log.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <cstdio>
#include <cstring>
#include <vector>
#include <excpt.h>

namespace shades::engine::rage {

namespace {

// Verified RVAs in darner-image-b99f876b74d4a77f.dll
namespace rva {
    // Globals
    constexpr uintptr_t kLocalPlayerPed          = 0x0AB56E38;
    constexpr uintptr_t kCurrentVehicle          = 0x0AB760C8;
    constexpr uintptr_t kCamFovDeg               = 0x0A02CF90;
    constexpr uintptr_t kWaterHeightOffset       = 0x0A91D744;
    constexpr uintptr_t kPedDensity1             = 0x06DD5894;
    constexpr uintptr_t kPedDensity2             = 0x06DD58A0;
    constexpr uintptr_t kPedDensity3             = 0x06DD58B8;
    constexpr uintptr_t kPedDensity4             = 0x06DD5880;
    constexpr uintptr_t kPedDensity5             = 0x06DD5888;
    constexpr uintptr_t kPedDensity6             = 0x06DD588C;
    constexpr uintptr_t kVehDensity1             = 0x06DC9B8C;
    constexpr uintptr_t kVehDensity2             = 0x06DC9B98;
    constexpr uintptr_t kThermalFxFlag           = 0x08528160;
    constexpr uintptr_t kNightVisionFxFlag       = 0x07659800;
    constexpr uintptr_t kRelTempMgr              = 0x0A94B7A8;
    constexpr uintptr_t kUiScriptEventMgr        = 0x074FC240;
    constexpr uintptr_t kIsGamePaused            = 0x07446278;
    constexpr uintptr_t kInvInvalidTxId          = 0x0AB3CD80;
    constexpr uintptr_t kInvAddItemReqVtable     = 0x0670ED20;
    constexpr uintptr_t kInvAddEquipReqVtable    = 0x0655D180;
    constexpr uintptr_t kScriptStoreModId        = 0x09DD7BD0;
    constexpr uintptr_t kScriptStoreEntries      = 0x09DD7C48;
    constexpr uintptr_t kScriptStoreBuckets      = 0x09DD7C58;
    constexpr uintptr_t kScriptStoreBucketCount  = 0x09DD7C60;
    constexpr uintptr_t kMiBitmapPtr             = 0x076D5CC0;
    constexpr uintptr_t kMiTablePtr              = 0x076D5C98;
    constexpr uintptr_t kMiStride                = 0x076D5CA0;

    // Functions
    constexpr uintptr_t kResolveEntityByGuid     = 0x004372D0;
    constexpr uintptr_t kFwEntitySetMatrix       = 0x0506E300;
    constexpr uintptr_t kGetDrawDataExt          = 0x050705D0; // fwDrawData+0x18, extId=0x11 (Tint shader ext)
    constexpr uintptr_t kGlobalTintPaletteMax    = 0x08F235DC; // Global max tint index read by 0x14374B3B5
    constexpr uintptr_t kGetModelIdFromHash64    = 0x000BF810;
    constexpr uintptr_t kIsModelLoadedById       = 0x005F30E0;
    constexpr uintptr_t kSetEntityDamageProof    = 0x0157B6C0;
    constexpr uintptr_t kPedReplenishSilent      = 0x02B83C90;
    constexpr uintptr_t kPedReplenishArmor       = 0x00C65570;
    constexpr uintptr_t kGetPedStaminaComp       = 0x050DBE50;
    constexpr uintptr_t kPedReplenishStamina     = 0x02DB1080;
    constexpr uintptr_t kPedRefillSpecialBar     = 0x00991D00;
    constexpr uintptr_t kPedCleanDamage          = 0x0586CE30;
    constexpr uintptr_t kSetMaxWantedLevel       = 0x0582F080;
    constexpr uintptr_t kSetWantedLevel          = 0x02367480;
    constexpr uintptr_t kSetPedRelGroupHash      = 0x04BE0310;
    constexpr uintptr_t kSetPedHeightCm          = 0x03E95DF0;
    constexpr uintptr_t kGetPedMetabolismComp    = 0x04E726B0;
    constexpr uintptr_t kPedSetScaleMetab        = 0x029688F0;
    constexpr uintptr_t kPedSetMetabolismFull    = 0x04BDFE50;
    constexpr uintptr_t kSetPedMovementStyle     = 0x04BE1420;
    // Locomotion motion types (disassembled 2026-12-10, image pe-stamp 0x6AF783D4): set_ped_movement_style ->
    // 0x31F88B0(locoCtrl = locoComp(ped+0x9C) + 0x1FD0, hash): archetype = [ctrl+0x158]; 0x424830([arch+0x50], hash)
    // looks the hash up in a global swiss table (group count u32 at 0x800A268, groups of 0x90 bytes at [0x800A270]:
    // 16 control bytes + 16 x {u32 hash, u16 typeIdx}), then reads the archetype's u16 table at [arch+0x50][typeIdx]:
    // 0xFFFF = "this body has no such motion type" and the style call does nothing (why only one style worked).
    // Otherwise the u16 indexes the global motion type array at [0x800A260].
    constexpr uintptr_t kGetPedLocoComp          = 0x04D9F7C0;
    constexpr uintptr_t kLocoFindMotionType      = 0x00424830;
    constexpr uintptr_t kLocoTypeGroupCount      = 0x0800A268;
    constexpr uintptr_t kLocoTypeGroups          = 0x0800A270;
    constexpr uintptr_t kResetPedMovementStyle   = 0x04BEE720;
    constexpr uintptr_t kGetPedSpeechEntDirect   = 0x04DD30B0;
    constexpr uintptr_t kGetComponentByHash      = 0x052CD000;
    constexpr uintptr_t kPlayAnimalVocalization  = 0x04123500;

    // Direct Ped Spawning
    constexpr uintptr_t kPedParamsCtor           = 0x009AC2E0;
    constexpr uintptr_t kCreatePedDirect         = 0x03B6A750;
    constexpr uintptr_t kSetPedRandomVariation   = 0x0128AC60;
    constexpr uintptr_t kAddPedToWorld           = 0x00CB5900;

    // Inventory & Weapons
    constexpr uintptr_t kGetPedInventory         = 0x050AB0D0;
    constexpr uintptr_t kGetPedInvAlt            = 0x004DD470;
    constexpr uintptr_t kGetPedAmmoComp          = 0x04EDB7B0;
    constexpr uintptr_t kInvAddWeapon            = 0x02EE4C60;
    constexpr uintptr_t kInvAddWeaponAmmo        = 0x02EE4FF0;
    constexpr uintptr_t kInvAddItemDirectSlot    = 0x02EC47E0;
    constexpr uintptr_t kInvAddItemDirect        = 0x01BDFAB0;
    constexpr uintptr_t kInvAddEquipItem         = 0x02ED5D60;
    constexpr uintptr_t kInvGetCurrencyBalance   = 0x00B1EF00;
    constexpr uintptr_t kEquipPedWeapon          = 0x04AA2E50;
    constexpr uintptr_t kRemoveAllPedWeapons     = 0x04AA54E0;
    constexpr uintptr_t kSetPedInfAmmo           = 0x01DB4130;
    constexpr uintptr_t kSetPedInfClip           = 0x02EE5150;
    constexpr uintptr_t kWepRefillInstantNative  = 0x04AA6150;
    constexpr uintptr_t kWepSetSoot              = 0x04A98D90;
    constexpr uintptr_t kWepSetDirt              = 0x04AA2480;
    constexpr uintptr_t kWepSetRust              = 0x04A98E70;
    constexpr uintptr_t kWepSetNeverDegrade      = 0x04AA24F0;
    constexpr uintptr_t kGetPedHeldWeaponObj     = 0x04A98E00;
    constexpr uintptr_t kWepGetAttachComp        = 0x04F39FD0;
    constexpr uintptr_t kWepCompListAdd          = 0x02551070;
    constexpr uintptr_t kWepCompListRemove       = 0x02551150;
    constexpr uintptr_t kWepCompApply            = 0x03B16CB0;
    constexpr uintptr_t kResolveWeaponObjGuid    = 0x0133BBD0;   // GUID -> CObject (class 0x9CEC50B6)

    // MetaPed / Wardrobe / Tattoos / Morphs
    constexpr uintptr_t kGetMetapedType              = 0x02799490;
    constexpr uintptr_t kIsPedProtagMale             = 0x04B31A90;
    constexpr uintptr_t kIsPedProtagFemale           = 0x04B31AF0;
    constexpr uintptr_t kBuildMetapedOutfitHandle12b = 0x01A678A0;
    constexpr uintptr_t kBuildMetapedHandle12b       = 0x01A67930;
    constexpr uintptr_t kStreamApplyMetapedOutfit    = 0x02797AE0;
    constexpr uintptr_t kRemoveShopItemByCat     = 0x03E99E20;
    constexpr uintptr_t kSetPedMetapedExpr       = 0x027AB8D0;
    constexpr uintptr_t kApplyPedMetapedExprs    = 0x027AB9E0;
    // Read side of the same expression set (disassembled 2026-12-10 from the b99f876b image, pe-stamp 0x6AF783D4):
    // the setter 0x27AB930 does slot = getPedExprSlot(ped+0x9C); byte idx = [0xABC3B18]; set = first of
    // slot[idx*6+0x18..+0x1D] that is not 0x1E; obj = slot[set*8+0xA0]; map = obj+0xA8. 0x552E824 reads it with
    // getter(map, (0x833288FB << 32) | hash, float* out).
    constexpr uintptr_t kGetPedExprSlot          = 0x04D9FA40;
    constexpr uintptr_t kExprSlotIdxGlobal       = 0x0ABC3B18;
    constexpr uintptr_t kExprMapGetFloat         = 0x04EFD710;

    // Stats / Relationship / Temperament
    constexpr uintptr_t kStatIdIsValid           = 0x012D0610;
    constexpr uintptr_t kStatIdIsSet             = 0x0332F740;
    constexpr uintptr_t kStatIdGetInt            = 0x00CA3610;
    constexpr uintptr_t kStatIdSetInt            = 0x0332F990;
    constexpr uintptr_t kStatIdSetFloat          = 0x0332F9D0;
    constexpr uintptr_t kStatIdSetBool           = 0x0332FA20;
    constexpr uintptr_t kGetRelationshipScore    = 0x05F18490;
    constexpr uintptr_t kGetRelationshipTier     = 0x05F184E0;
    constexpr uintptr_t kSetRelationshipScore    = 0x02851BD0;
    constexpr uintptr_t kSetRelationshipTier     = 0x02853590;
    constexpr uintptr_t kSetRelationshipFrosty   = 0x02851F70;
    constexpr uintptr_t kSetRelationshipFrozen   = 0x02852000;
    constexpr uintptr_t kGetTemperamentScore     = 0x04516290;
    constexpr uintptr_t kSetTemperamentScore     = 0x0450FB70;
    constexpr uintptr_t kSetTemperamentLock      = 0x0450FBE0;

    // World / Map / Water / Scripts / Missions
    constexpr uintptr_t kSetMinimapFowEnabled    = 0x044EDEB0;
    constexpr uintptr_t kResetMinimapFow         = 0x044F1420;
    constexpr uintptr_t kSetWaterHeightOffset    = 0x04AA1D90;
    constexpr uintptr_t kSetWaterSeaState        = 0x04AA5B40;
    // Sea state hard override (2026-12-12): the game only has wave data for Beaufort 0..12 and caps it in three places.
    constexpr uintptr_t kSeaSetterRange          = 0x04AA5B43;   // cmp eax, 0x0D   (setter: -1..12)
    constexpr uintptr_t kSeaImplRange            = 0x02E799EB;   // cmp ecx, 0x0C   (0x2E799E0 stores float + flag)
    constexpr uintptr_t kSeaReaderCap            = 0x009CB207;   // vminss xmm1,xmm1,xmm0: 0x9CB1A0 returns min(12, v)
    constexpr uintptr_t kWaveLevelTable          = 0x07C82150;
    // per-frame wave update 0x2E78890: the wave direction is atan2 of the wind vector, called through a pointer
    constexpr uintptr_t kWaveAtan2Call           = 0x02E789A2;   // FF 15 disp32: call [0x6794620]
    constexpr uintptr_t kWaveAtan2Ptr            = 0x06794620;   // import: atan2f
    constexpr uintptr_t kSeaParamsAtan2Call      = 0x0084A0EE;   // same atan2(wind) in the sea params reader 0x84A0A0
    constexpr uintptr_t kWavePrevAngle           = 0x07EC860C;   // last frame's smoothed direction (radians)
    // fetch reader 0x9CB130: weather fetch (km), or the constant 100 while the sea state override flag is set
    constexpr uintptr_t kFetchOverrideJne        = 0x009CB17C;   // 75 06: jne -> the override constant
    constexpr uintptr_t kFetchOverrideLoad       = 0x009CB184;   // C5 FA 10 05 disp32: vmovss xmm0, [100.0]
    constexpr uintptr_t kFetchConst100           = 0x06159C58;
    // Global vehicle mod item table (every part of every vehicle): 0x3D1E490 (_ADD_MOD_ITEM_TO_VEHICLE's add) looks
    // items up here: db = [kModItemDb], count u32 db+0x14, u32 offsets at [db+0x18], record = [kModItemRecBase] + off,
    // record+0x20 item hash, record+0x19 == 1 enabled.
    constexpr uintptr_t kModItemDb               = 0x0AB83EB8;
    constexpr uintptr_t kModItemRecBase          = 0x0AB83EC0;   // per wave band {levels*, u16 count}, 16 bytes; 0x3C per level
    constexpr uintptr_t kOverrideLodScale        = 0x03E57BB0;
    constexpr uintptr_t kStrRequestSet           = 0x04FEFC40;
    constexpr uintptr_t kStreamHasObjectLoaded   = 0x04DA2360;
    constexpr uintptr_t kReleaseScriptByHash     = 0x029E79D0;
    constexpr uintptr_t kStartScriptByHash       = 0x029DE990;
    constexpr uintptr_t kTerminateScriptThread   = 0x044815E0;
    constexpr uintptr_t kGetActiveMissionHash    = 0x0289E1E0;
    constexpr uintptr_t kDispatchUiScriptEvent   = 0x01B96760;

    // Vehicle Customs v2
    constexpr uintptr_t kVehicleRepairSilent     = 0x01D1B1C0;
    constexpr uintptr_t kGetVehSeatMgr           = 0x04EB3780;
    constexpr uintptr_t kVehClearExclDrivers     = 0x04119BC0;
    constexpr uintptr_t kVehSetDoorsLockedDirect = 0x04A9D2E0;
    constexpr uintptr_t kGetVehShaderEffect      = 0x04F56F90;
    constexpr uintptr_t kCommitVehColor          = 0x050B6BD0;
    constexpr uintptr_t kVehSetNeonChannels      = 0x04A9E430;
    constexpr uintptr_t kVehSetLiveryByte        = 0x04AA3BB0;
    constexpr uintptr_t kVehSetGripMult          = 0x04A9D6C0;
    constexpr uintptr_t kVehSetGravityEnabled    = 0x04A9D5B0;
    constexpr uintptr_t kGetVehFuelComp          = 0x050572A0;
    constexpr uintptr_t kVehRefillFuelTank       = 0x03D2E580;
    constexpr uintptr_t kVehSetAllFuelTanks      = 0x03D31940;
    constexpr uintptr_t kGetVehTrackerComp       = 0x04FC0920;
    constexpr uintptr_t kVehAddModItemNative     = 0x04ABE000;
    constexpr uintptr_t kVehRemoveModItemNative  = 0x04AA5360;
}

struct RageState {
    bool      checked = false;
    bool      ready   = false;
    uintptr_t base    = 0;
    size_t    size    = 0;
};

static RageState g_rage{};

inline bool isValidPtr(const void* p) {
    uintptr_t a = reinterpret_cast<uintptr_t>(p);
    return (a >= 0x10000ULL && a <= 0x7FFFFFFEFFFFULL && (a & 3ULL) == 0);
}

inline uintptr_t fnAddr(uintptr_t off) {
    if (!g_rage.ready || off == 0 || off + 16 >= g_rage.size) return 0;
    return g_rage.base + off;
}

// First bytes of an engine function, compared before the first call (SEH-guarded read).
static bool sehBytesMatch(uintptr_t addr, const uint8_t* want, size_t n) {
    if (!addr) return false;
    __try {
        return std::memcmp(reinterpret_cast<const void*>(addr), want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool ensureInit() {
    if (g_rage.checked) return g_rage.ready;
    g_rage.checked = true;
    const auto& mod = mainModule();
    if (!mod.base || mod.size < 0x0AC00000ULL) {
        shviLog("[ShadesMenu] DirectRAGE: main module too small or missing; direct layer disabled.");
        g_rage.ready = false;
        return false;
    }
    g_rage.base = mod.base;
    g_rage.size = mod.size;

    // Byte sanity check on verified anchor functions to confirm exact binary build match
    bool ok1 = isInMainText(mod.base + rva::kSetEntityDamageProof);
    bool ok2 = matchPatternAt(mod.base + rva::kSetMinimapFowEnabled, "56");
    bool ok3 = matchPatternAt(mod.base + rva::kSetWaterHeightOffset, "C5 FA 11");
    g_rage.ready = (ok1 && (ok2 || ok3));
    char buf[192]{};
    std::snprintf(buf, sizeof(buf),
        "[ShadesMenu] DirectRAGE: ready=%d base=0x%llX size=0x%llX anchors=(%d,%d,%d)",
        g_rage.ready ? 1 : 0,
        static_cast<unsigned long long>(g_rage.base),
        static_cast<unsigned long long>(g_rage.size),
        ok1 ? 1 : 0, ok2 ? 1 : 0, ok3 ? 1 : 0);
    shviLog(buf);
    return g_rage.ready;
}

// Pure C-ABI SEH helper structures
struct StatId12 {
    uint32_t base;
    uint32_t perm;
    uint32_t prefix;
};

struct alignas(16) InvWeaponAddDesc {
    uint8_t bytes[0x90];
};

struct alignas(16) InvEmptyCb68 {
    uint8_t bytes[0x70];
};

struct alignas(16) InvAddItemReq {
    uintptr_t vtable;       // +0x00 (0x0670ED20)
    uint64_t  slotOrZero;   // +0x08 (MUST be 0 for 0x1BDFAB0!)
    uint32_t  reason;       // +0x10
    uint8_t   pad14[4];     // +0x14
    uint32_t  itemHash;     // +0x18
    uint32_t  quantity;     // +0x1C
    uint64_t  arr1Meta;     // +0x20 (cap/count=0)
    void*     arr1Ptr;      // +0x28
    uint64_t  arr2Meta;     // +0x30 (cap/count=0)
    void*     arr2Ptr;      // +0x38
};

// Verified from callers 0x1D3F216 & 0x2DC9391 of inv_add_equip_item (0x2ED5D60)
struct alignas(16) InvEquipBagReq {
    uintptr_t vtable;       // +0x00 (0x0655D180)
    uint64_t  zero08;       // +0x08 (0)
    uint32_t  reason;       // +0x10 (0xBC9403C8)
    uint8_t   pad14[4];     // +0x14 (0)
    uint32_t  itemHash;     // +0x18
    uint32_t  equipFlags;   // +0x1C (0x0001FFFF)
    uint64_t  arrMeta;      // +0x20 (0)
    void*     arrPtr;       // +0x28 (0)
};

// Verified from callers 0x4ABDB06 & 0x4AA4F51 of wep_comp_list_add/remove & wep_comp_apply
struct alignas(16) WepCompChangeList {
    uint32_t addCap;        // +0x000 = 0x28
    uint32_t addCount;      // +0x004 = 0
    uint8_t  addBuf[0x140]; // +0x008 .. +0x147
    uint32_t remCap;        // +0x148 = 0x28
    uint32_t remCount;      // +0x14C = 0
    uint8_t  remBuf[0x140]; // +0x150 .. +0x28F
};

struct ScriptHashEntry {
    uint32_t hash;
    int32_t  slotIdx;
    int32_t  nextIdx;
};

struct alignas(16) Mat34V {
    float r[4];
    float f[4];
    float u[4];
    float p[4];
};

// ============================================================================
// Pure SEH Workers (zero C++ destructors inside __try)
// ============================================================================

static bool sehCallVoidPtr(uintptr_t addr, void* a1) {
    if (!addr || !isValidPtr(a1)) return false;
    __try {
        reinterpret_cast<void(*)(void*)>(addr)(a1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallDamageProof(uintptr_t addr, void* ent, uint32_t bit, bool on) {
    if (!addr || !isValidPtr(ent)) return false;
    __try {
        reinterpret_cast<void(*)(void*, uint32_t, uint8_t)>(addr)(ent, bit, on ? 1u : 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallPedStamina(uintptr_t getComp, uintptr_t replenish, uint32_t entId) {
    if (!getComp || !replenish || !entId) return false;
    __try {
        void* comp = reinterpret_cast<void*(*)(uint32_t)>(getComp)(entId);
        if (!isValidPtr(comp)) return false;
        reinterpret_cast<void(*)(void*)>(replenish)(comp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallU8(uintptr_t addr, uint8_t v) {
    if (!addr) return false;
    __try {
        reinterpret_cast<void(*)(uint8_t)>(addr)(v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallU32(uintptr_t addr, uint32_t v) {
    if (!addr) return false;
    __try {
        reinterpret_cast<void(*)(uint32_t)>(addr)(v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallPtrU32(uintptr_t addr, void* p, uint32_t v) {
    if (!addr || !isValidPtr(p)) return false;
    __try {
        reinterpret_cast<void(*)(void*, uint32_t)>(addr)(p, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallGuidU32(uintptr_t addr, ShviGuid g, uint32_t v) {
    if (!addr || (g.lo == 0 && g.hi == 0)) return false;
    __try {
        reinterpret_cast<void(*)(const ShviGuid*, uint32_t)>(addr)(&g, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallGuidFloat(uintptr_t addr, ShviGuid g, float v) {
    if (!addr || (g.lo == 0 && g.hi == 0)) return false;
    __try {
        reinterpret_cast<void(*)(const ShviGuid*, float)>(addr)(&g, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallGuidBool(uintptr_t addr, ShviGuid g, bool v) {
    if (!addr || (g.lo == 0 && g.hi == 0)) return false;
    __try {
        reinterpret_cast<void(*)(const ShviGuid*, uint8_t)>(addr)(&g, v ? 1u : 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallPtrFloat(uintptr_t addr, void* p, float v) {
    if (!addr || !isValidPtr(p)) return false;
    __try {
        reinterpret_cast<void(*)(void*, float)>(addr)(p, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehCallFloat(uintptr_t addr, float v) {
    if (!addr) return false;
    __try {
        reinterpret_cast<void(*)(float)>(addr)(v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* sehResolveEntityByGuid(uintptr_t addr, ShviGuid g) {
    if (!addr || (g.lo == 0 && g.hi == 0)) return nullptr;
    __try {
        void* ent = reinterpret_cast<void*(*)(const ShviGuid*)>(addr)(&g);
        return isValidPtr(ent) ? ent : nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool sehSetEntityMatrixScale(uintptr_t setMatFn, void* ent, float scaleXY, float scaleZ) {
    if (!setMatFn || !isValidPtr(ent)) return false;
    __try {
        alignas(16) uint8_t mat[64]{};
        std::memcpy(mat, reinterpret_cast<const uint8_t*>(ent) + 0x40, 64);
        // Verified from 0x142968980 / 0x142968AAC: fwEntity+0x5C stores (scaleXY - 1.0f), +0x6C stores (scaleZ - 1.0f)
        *reinterpret_cast<float*>(mat + 0x1C) = scaleXY - 1.0f;
        *reinterpret_cast<float*>(mat + 0x2C) = scaleZ  - 1.0f;
        reinterpret_cast<void(*)(void*, const void*, uint8_t, uint8_t, uint8_t)>(setMatFn)(ent, mat, 1u, 0u, 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehGetEntityMatrixScale(void* ent, float* outXY, float* outZ) {
    if (!isValidPtr(ent) || !outXY || !outZ) return false;
    __try {
        float dXY = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(ent) + 0x5C);
        float dZ  = *reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(ent) + 0x6C);
        if (!std::isfinite(dXY) || !std::isfinite(dZ)) return false;
        *outXY = 1.0f + dXY;
        *outZ  = 1.0f + dZ;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehInspectEntityCaps(void* ent, uintptr_t getDrawExtFn, uintptr_t tintMaxAddr,
                                 uintptr_t getVehShaderFn, uintptr_t getMetabCompFn, EntityCaps* out) {
    if (!isValidPtr(ent) || !out) return false;
    *out = EntityCaps{};
    __try {
        const uint8_t* raw = reinterpret_cast<const uint8_t*>(ent);
        uint32_t w9c = *reinterpret_cast<const uint32_t*>(raw + 0x9C);
        uint8_t eType = static_cast<uint8_t>((w9c >> 17) & 0x1Fu);
        out->valid   = true;
        out->entType = eType;

        void* drawData = *reinterpret_cast<void* const*>(raw + 0x28);
        out->hasDrawData = isValidPtr(drawData);

        void* phInst = *reinterpret_cast<void* const*>(raw + 0x38);
        out->hasPhysics = isValidPtr(phInst);

        if (eType == 4u && out->hasDrawData && getDrawExtFn) {
            void* ext = reinterpret_cast<void*(*)(void*, uint32_t)>(getDrawExtFn)(
                reinterpret_cast<uint8_t*>(drawData) + 0x18, 0x11u);
            if (isValidPtr(ext)) {
                out->hasTintShader = true;
                uint32_t gMax = 32u;
                if (tintMaxAddr) {
                    uint32_t v = *reinterpret_cast<const uint32_t*>(tintMaxAddr);
                    if (v >= 2u && v <= 128u) gMax = v;
                }
                out->maxTintCount = static_cast<int>(gMax);
            } else {
                // CObject+0xB4 fallback tint palette works on objects with custom shader effects
                out->hasTintShader = true;
                out->maxTintCount = 16;
            }
        }
        if (eType == 2u && out->hasDrawData && getVehShaderFn) {
            // Verified from sehSetVehShaderRgb: kGetVehShaderEffect takes drawHandler (*(veh + 0x28)), NOT CVehicle*!
            void* se = reinterpret_cast<void*(*)(void*)>(getVehShaderFn)(drawData);
            out->hasVehShader = isValidPtr(se);
        }
        if (eType == 3u && getMetabCompFn && w9c != 0u) {
            void* mc = reinterpret_cast<void*(*)(uint32_t)>(getMetabCompFn)(w9c);
            out->hasMetabolism = isValidPtr(mc);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehSetMetabScale(uintptr_t getComp, uintptr_t setScale, uint32_t entId, float scale) {
    if (!getComp || !setScale || !entId) return false;
    __try {
        void* comp = reinterpret_cast<void*(*)(uint32_t)>(getComp)(entId);
        if (!isValidPtr(comp)) return false;
        reinterpret_cast<void(*)(void*, float)>(setScale)(comp, scale);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehSetWantedLevel(uintptr_t addr, void* ped, int lvl) {
    if (!addr || !isValidPtr(ped)) return false;
    __try {
        reinterpret_cast<void(*)(void*, int, int, int, uint8_t)>(addr)(ped, lvl, 0, 0, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehPlayAnimalVocal(uintptr_t getSpeech, uintptr_t getCompHash, uintptr_t playVocal,
                               uint32_t pedEntId, uint32_t vocalHash, uint32_t ctxHash) {
    if (!getSpeech || !getCompHash || !playVocal || !pedEntId) return false;
    __try {
        void* speechEnt = reinterpret_cast<void*(*)(uint32_t)>(getSpeech)(pedEntId);
        if (!isValidPtr(speechEnt)) return false;
        void* animalComp = reinterpret_cast<void*(*)(void*, uint32_t)>(getCompHash)(speechEnt, hashes::kAnimalSpeechComp);
        if (!isValidPtr(animalComp)) return false;
        reinterpret_cast<void(*)(void*, uint32_t, uint32_t)>(playVocal)(animalComp, vocalHash, ctxHash);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehProbeSpeechEnt(uintptr_t getSpeech, uint32_t pedEntId, uintptr_t modBase, size_t modSize, PedSpeechProbe* out) {
    if (!getSpeech || !pedEntId || !out) return false;
    __try {
        void* speechEnt = reinterpret_cast<void*(*)(uint32_t)>(getSpeech)(pedEntId);
        if (!isValidPtr(speechEnt)) return false;
        out->speechEntAddr = reinterpret_cast<uintptr_t>(speechEnt);
        uintptr_t vt = *reinterpret_cast<const uintptr_t*>(speechEnt);
        if (modBase && vt >= modBase && vt < modBase + modSize) {
            out->vtableRva = static_cast<uint32_t>(vt - modBase);
        }
        std::memcpy(out->dwords, speechEnt, sizeof(out->dwords));
        out->valid = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehGetModelId(uintptr_t addr, uint64_t hash64, uint32_t* outId) {
    if (!addr || !outId) return false;
    __try {
        uint32_t id = 0xFFFFFFFFu;
        void* mi = reinterpret_cast<void*(*)(uint64_t, uint32_t*, uint32_t)>(addr)(hash64, &id, 0u);
        if (mi != nullptr && id != 0xFFFFFFFFu && (id & 0x3FFFFFu) != 0x3FFFFFu) {
            *outId = id;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehIsModelLoaded(uintptr_t addr, uint32_t modelId) {
    if (!addr) return false;
    __try {
        return reinterpret_cast<uint8_t(*)(uint32_t)>(addr)(modelId) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* sehCreateAndAddPed(uintptr_t ctorFn, uintptr_t createFn, uintptr_t varFn, uintptr_t addFn,
                                uint32_t modelId, const Mat34V* mat) {
    if (!ctorFn || !createFn || !addFn || !mat) return nullptr;
    __try {
        alignas(16) uint8_t params[512]{};
        uint32_t mid = modelId;
        reinterpret_cast<void*(*)(void*, const uint32_t*, const Mat34V*)>(ctorFn)(params, &mid, mat);
        *reinterpret_cast<uint16_t*>(params + 0x00) = 1;
        *reinterpret_cast<uint32_t*>(params + 0x04) = 7;
        params[0x08] = 6;
        *reinterpret_cast<uint32_t*>(params + 0x60) = 0x01010100u;
        params[0x64] = 1;
        params[0x6D] = 1;
        params[0x73] = 1;
        void* ped = reinterpret_cast<void*(*)(void*)>(createFn)(params);
        if (!isValidPtr(ped)) {
            std::memset(params, 0, sizeof(params));
            reinterpret_cast<void*(*)(void*, const uint32_t*, const Mat34V*)>(ctorFn)(params, &mid, mat);
            *reinterpret_cast<uint16_t*>(params + 0x00) = 1;
            *reinterpret_cast<uint32_t*>(params + 0x04) = 7;
            params[0x08] = 0x22u;
            *reinterpret_cast<uint32_t*>(params + 0x60) = 0x01010100u;
            params[0x64] = 1;
            params[0x6D] = 1;
            params[0x73] = 1;
            ped = reinterpret_cast<void*(*)(void*)>(createFn)(params);
        }
        if (!isValidPtr(ped)) return nullptr;
        if (varFn) {
            reinterpret_cast<void(*)(void*, uint32_t, uint8_t)>(varFn)(ped, 0u, 0u);
        }
        reinterpret_cast<void(*)(void*, uint8_t, uint8_t, void*, void*, uint8_t)>(addFn)(ped, 1u, 1u, nullptr, nullptr, 0u);
        return ped;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static uint32_t readInvalidTxId(uintptr_t invalidTxAddr) {
    uint32_t inv = 0xFFFFFFFFu;
    if (invalidTxAddr) safeRead<uint32_t>(invalidTxAddr, inv);
    return inv;
}

static bool sehInvGiveWeapon(uintptr_t getInvFn, uintptr_t addWepFn, uintptr_t addAmmoFn,
                             uintptr_t addSlotFn, uintptr_t equipFn, uintptr_t invalidTxAddr,
                             void* ped, uint32_t entId, uint32_t weaponHash, int ammoCount, bool equipNow) {
    if (!getInvFn || !addWepFn || !isValidPtr(ped) || !entId || !weaponHash) return false;
    uint32_t invalidTx = readInvalidTxId(invalidTxAddr);
    __try {
        void* invBase = reinterpret_cast<void*(*)(uint32_t)>(getInvFn)(entId);
        if (!isValidPtr(invBase)) return false;

        // Verified from darner-image callers 0x192D31D, 0x1FB84E7, 0x4AA084B:
        // inv_add_weapon (0x2EE4C60) & inv_add_weapon_ammo (0x2EE4FF0) take CWeaponInventory = invBase + 0x190!
        void* wepInv = reinterpret_cast<uint8_t*>(invBase) + 0x190;

        InvWeaponAddDesc desc{};
        *reinterpret_cast<uint32_t*>(desc.bytes + 0x60) = weaponHash;
        *reinterpret_cast<uint32_t*>(desc.bytes + 0x68) = hashes::kReasonAddWeapon;
        *reinterpret_cast<uint32_t*>(desc.bytes + 0x70) = hashes::kReasonAddWeapon;
        *reinterpret_cast<int32_t*>(desc.bytes + 0x74)  = ammoCount;
        desc.bytes[0x80] = 1u;
        desc.bytes[0x81] = 0u;

        InvEmptyCb68 cb{};
        uint32_t txId = invalidTx;
        reinterpret_cast<void(*)(void*, uint32_t*, void*, void*)>(addWepFn)(wepInv, &txId, &desc, &cb);
        bool ok = (txId != invalidTx && txId != 0u);

        // Fallback for melee / thrown / tool items in the 142-weapon catalog that live in general inventory slots
        if (!ok && addSlotFn) {
            uint8_t flag = 0u;
            uint32_t slotTx = invalidTx;
            reinterpret_cast<void(*)(void*, uint32_t*, uint32_t, int64_t, uint32_t, uint8_t*)>(addSlotFn)(
                invBase, &slotTx, weaponHash, 1LL, hashes::kReasonAddWeapon, &flag);
            ok = (slotTx != invalidTx && slotTx != 0u);
        }

        if (addAmmoFn && ammoCount > 0) {
            uint32_t ammoTx = invalidTx;
            reinterpret_cast<void(*)(void*, uint32_t*, uint32_t, int64_t, uint32_t)>(addAmmoFn)(
                wepInv, &ammoTx, weaponHash, static_cast<int64_t>(ammoCount), hashes::kReasonAddWeapon);
        }
        if (equipNow && equipFn) {
            reinterpret_cast<void(*)(void*, uint32_t, uint8_t, uint32_t, uint8_t)>(equipFn)(
                ped, weaponHash, 1u, 0u, 0u);
        }
        return ok;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehInvAddAmmo(uintptr_t getInvFn, uintptr_t addAmmoFn, uintptr_t invalidTxAddr,
                          uint32_t entId, uint32_t weaponHash, int ammoCount) {
    if (!getInvFn || !addAmmoFn || !entId || !weaponHash) return false;
    uint32_t invalidTx = readInvalidTxId(invalidTxAddr);
    __try {
        void* invBase = reinterpret_cast<void*(*)(uint32_t)>(getInvFn)(entId);
        if (!isValidPtr(invBase)) return false;
        void* wepInv = reinterpret_cast<uint8_t*>(invBase) + 0x190;
        uint32_t txId = invalidTx;
        reinterpret_cast<void(*)(void*, uint32_t*, uint32_t, int64_t, uint32_t)>(addAmmoFn)(
            wepInv, &txId, weaponHash, static_cast<int64_t>(ammoCount), hashes::kReasonAddWeapon);
        return (txId != invalidTx && txId != 0u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehInvEquipWeapon(uintptr_t equipFn, void* ped, uint32_t weaponHash, bool forceInHand) {
    if (!equipFn || !isValidPtr(ped) || !weaponHash) return false;
    __try {
        reinterpret_cast<void(*)(void*, uint32_t, uint8_t, uint32_t, uint8_t)>(equipFn)(
            ped, weaponHash, forceInHand ? 1u : 0u, 0u, 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehInvAddItem(uintptr_t getInvAltFn, uintptr_t addSlotFn, uintptr_t addItemDirectFn,
                          uintptr_t reqVtable, uintptr_t invalidTxAddr,
                          uint32_t entId, uint32_t itemHash, uint32_t qty, uint32_t reason) {
    if (!getInvAltFn || (!addSlotFn && !addItemDirectFn) || !entId || !itemHash || qty == 0) return false;
    uint32_t invalidTx = readInvalidTxId(invalidTxAddr);
    __try {
        void* invAlt = reinterpret_cast<void*(*)(uint32_t)>(getInvAltFn)(entId);
        if (!isValidPtr(invAlt)) return false;

        // Primary path: inv_add_item_direct_slot (0x2EC47E0) — auto-resolves valid slot(s) via 0x8F8C70 & commits batch TX!
        if (addSlotFn) {
            uint8_t flag = 0u;
            uint32_t txId = invalidTx;
            reinterpret_cast<void(*)(void*, uint32_t*, uint32_t, int64_t, uint32_t, uint8_t*)>(addSlotFn)(
                invAlt, &txId, itemHash, static_cast<int64_t>(qty), reason, &flag);
            if (txId != invalidTx && txId != 0u) return true;
        }

        // Fallback path: inv_add_item_direct (0x1BDFAB0) with slotOrZero=0 & commit flag 0x02 (verified in 0x1BDFA40)!
        if (addItemDirectFn && reqVtable) {
            InvAddItemReq req{};
            req.vtable     = reqVtable;
            req.slotOrZero = 0ULL;
            req.reason     = reason;
            req.itemHash   = itemHash;
            req.quantity   = qty;
            uint32_t txId = invalidTx;
            reinterpret_cast<void(*)(void*, uint32_t*, const InvAddItemReq*, uint8_t)>(addItemDirectFn)(
                invAlt, &txId, &req, 0x02u);
            if (txId != invalidTx && txId != 0u) return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehInvEquipBag(uintptr_t getInvAltFn, uintptr_t addEquipFn, uintptr_t equipVtable,
                           uintptr_t invalidTxAddr, uint32_t entId, uint32_t bagItemHash) {
    if (!getInvAltFn || !addEquipFn || !equipVtable || !entId || !bagItemHash) return false;
    uint32_t invalidTx = readInvalidTxId(invalidTxAddr);
    __try {
        void* invAlt = reinterpret_cast<void*(*)(uint32_t)>(getInvAltFn)(entId);
        if (!isValidPtr(invAlt)) return false;
        // Exact ABI verified from callers 0x1D3F294 & 0x2DC9410:
        // vtable=0x0655D180, +0x08=0, +0x10=0xBC9403C8, +0x18=bagItemHash, +0x1C=0x1FFFF, arg4=0
        InvEquipBagReq req{};
        req.vtable     = equipVtable;
        req.zero08     = 0ULL;
        req.reason     = hashes::kReasonAddItem;
        req.itemHash   = bagItemHash;
        req.equipFlags = 0x0001FFFFu;
        uint32_t txId = invalidTx;
        reinterpret_cast<void(*)(void*, uint32_t*, const InvEquipBagReq*, uint8_t)>(addEquipFn)(
            invAlt, &txId, &req, 0u);
        return (txId != invalidTx && txId != 0u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static int64_t sehInvGetCurrency(uintptr_t getInvAltFn, uintptr_t getBalFn, uint32_t entId, uint32_t slotHash) {
    if (!getInvAltFn || !getBalFn || !entId) return -1;
    __try {
        void* invAlt = reinterpret_cast<void*(*)(uint32_t)>(getInvAltFn)(entId);
        if (!isValidPtr(invAlt)) return -1;
        return reinterpret_cast<int64_t(*)(void*, uint32_t, uint32_t)>(getBalFn)(
            invAlt, hashes::kCurrencyCash, slotHash);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static bool sehWepFlagOnInvMgr(uintptr_t getInvFn, uintptr_t flagFn, uintptr_t getAmmoCompFn,
                               uint32_t entId, bool enabled, bool syncAmmoCompClipBit) {
    if (!getInvFn || !flagFn || !entId) return false;
    __try {
        void* invBase = reinterpret_cast<void*(*)(uint32_t)>(getInvFn)(entId);
        if (!isValidPtr(invBase)) return false;
        // Verified from callers 0x1FB84E7 & 0x4AA084B: set_ped_inf_ammo & set_ped_inf_clip take CWeaponInventory = invBase + 0x190!
        void* wepInv = reinterpret_cast<uint8_t*>(invBase) + 0x190;
        reinterpret_cast<void(*)(void*, uint8_t)>(flagFn)(wepInv, enabled ? 1u : 0u);
        if (syncAmmoCompClipBit && getAmmoCompFn) {
            void* ammoComp = reinterpret_cast<void*(*)(uint32_t)>(getAmmoCompFn)(entId);
            if (isValidPtr(ammoComp)) {
                uint32_t* flagsPtr = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(ammoComp) + 0x15D4);
                uint32_t v = *flagsPtr;
                if (enabled) v |= 0x800u;
                else         v &= ~0x800u;
                *flagsPtr = v;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehWepAttachment(uintptr_t getHeldObjFn, uintptr_t getAttachFn, uintptr_t listOpFn, uintptr_t applyFn,
                             ShviGuid pedGuid, uint32_t compHash) {
    if (!getHeldObjFn || !getAttachFn || !listOpFn || !applyFn || !compHash) return false;
    __try {
        void* wepObj = reinterpret_cast<void*(*)(const ShviGuid*)>(getHeldObjFn)(&pedGuid);
        if (!isValidPtr(wepObj)) return false;
        uint32_t wepEntId = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(wepObj) + 0x9C);
        void* attachComp = reinterpret_cast<void*(*)(uint32_t)>(getAttachFn)(wepEntId);
        if (!isValidPtr(attachComp)) return false;

        // Verified from callers 0x4ABDB06 (add) & 0x4AA4F51 (remove):
        // Build stack WepCompChangeList with addCap=0x28 (+0x00) and remCap=0x28 (+0x148),
        // push compHash via listOpFn(&list, compHash), then call wep_comp_apply(attachComp, &list)!
        WepCompChangeList list{};
        list.addCap = 0x28u;
        list.remCap = 0x28u;
        reinterpret_cast<void(*)(void*, uint32_t)>(listOpFn)(&list, compHash);
        reinterpret_cast<void(*)(void*, void*)>(applyFn)(attachComp, &list);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Weapon OBJECT route (2026-12-11): exactly what the game's own natives do.
// _ADD_WEAPON_OBJECT_COMPONENTS (handler 0x4A7E7C0 -> 0x4ABDAB0) and _REMOVE_WEAPON_OBJECT_COMPONENT
// (0x4A8D440 -> 0x4AA4F10) resolve the weapon OBJECT's GUID with 0x133BBD0 (type-checked CObject), take its
// attachment component 0x4F39FD0(obj+0x9C), push the hash into the change list and apply 0x3B16CB0.
// Neither checks whether the gun "accepts" the part: that check (_CAN_WEAPON_GUID_ACCEPT_COMPONENT) only lives in
// the scripts' shop menus. The old route passed the PED's GUID to 0x4A98E00, which never gave back the weapon
// object, so every attach said "hold a compatible weapon".
static int sehWepObjAttachment(uintptr_t resolveObjFn, uintptr_t getAttachFn, uintptr_t listOpFn, uintptr_t applyFn,
                               ShviGuid objGuid, uint32_t compHash) {
    if (!resolveObjFn || !getAttachFn || !listOpFn || !applyFn || !compHash) return -1;
    __try {
        alignas(16) ShviGuid g = objGuid;
        void* wepObj = reinterpret_cast<void*(*)(const ShviGuid*)>(resolveObjFn)(&g);
        if (!isValidPtr(wepObj)) return 1;
        uint32_t wepEntId = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(wepObj) + 0x9C);
        void* attachComp = reinterpret_cast<void*(*)(uint32_t)>(getAttachFn)(wepEntId);
        if (!isValidPtr(attachComp)) return 2;
        WepCompChangeList list{};
        list.addCap = 0x28u;
        list.remCap = 0x28u;
        reinterpret_cast<void(*)(void*, uint32_t)>(listOpFn)(&list, compHash);
        reinterpret_cast<void(*)(void*, void*)>(applyFn)(attachComp, &list);
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 3;
    }
}

static bool sehIsPedProtag(uintptr_t fn, void* ped) {
    if (!fn || !isValidPtr(ped)) return false;
    __try {
        return reinterpret_cast<uint8_t(*)(void*)>(fn)(ped) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t sehGetMetapedType(uintptr_t fn, uint64_t hash64) {
    if (!fn || !hash64) return 0u;
    __try {
        return reinterpret_cast<uint32_t(*)(uint64_t)>(fn)(hash64);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

static bool sehStreamAndApplyMetaped(uintptr_t buildItemFn, uintptr_t buildOutfitFn, uintptr_t streamApplyFn,
                                     void* ped, uint32_t itemHash, uint32_t mpType, uint32_t varHash, bool keepBase) {
    if (!streamApplyFn || (!buildItemFn && !buildOutfitFn) || !isValidPtr(ped) || !itemHash) return false;
    __try {
        alignas(16) uint8_t handle12[16]{};
        // Verified against darner-image callers (0x24b129e outfits, 0x2b8f034 & 0x384ff5e items/tattoos):
        // - 0x1A678A0 handles both outfits (type 0) and default-variation items (type 1)
        // - 0x1A67930 handles individual items & tattoos with optional variation hash
        // Both zero handle12[0..7] via 0x1451e8820 if the hash is invalid for this ped's mpType.
        if (!keepBase && varHash == 0u && buildOutfitFn) {
            reinterpret_cast<void(*)(uint8_t*, uint32_t, uint32_t)>(buildOutfitFn)(handle12, itemHash, mpType);
            if (*reinterpret_cast<const uint32_t*>(handle12) == 0u && buildItemFn) {
                std::memset(handle12, 0, sizeof(handle12));
                reinterpret_cast<void(*)(uint8_t*, uint32_t, uint32_t, uint32_t)>(buildItemFn)(
                    handle12, itemHash, mpType, varHash);
            }
        } else {
            if (buildItemFn) {
                reinterpret_cast<void(*)(uint8_t*, uint32_t, uint32_t, uint32_t)>(buildItemFn)(
                    handle12, itemHash, mpType, varHash);
            }
            if (*reinterpret_cast<const uint32_t*>(handle12) == 0u && buildOutfitFn) {
                std::memset(handle12, 0, sizeof(handle12));
                reinterpret_cast<void(*)(uint8_t*, uint32_t, uint32_t)>(buildOutfitFn)(handle12, itemHash, mpType);
            }
        }

        // Caller 0x384ff6b check: never submit an invalidated handle (dword[0] == 0) to the streamer!
        if (*reinterpret_cast<const uint32_t*>(handle12) == 0u) return false;
        handle12[0x0A] = 0x0Fu; // Full LOD mask (matches Rockstar callers 0x384ff67 & 0x1A67A44)

        // CRITICAL ABI REQUIREMENT verified in 0x140b46b78 (inside global MetaPed streamer mutex 0x147895a98):
        //   vmovaps xmm1, xmmword ptr [arg6]
        // Arg 6 MUST be a non-null 16-byte aligned float[4] zero vector! Passing nullptr faults while
        // holding the global MetaPed critical section, deadlocking/crashing the game on SEH unwind.
        alignas(16) uint8_t outHandle12[16]{};
        alignas(16) float   zeroVec4[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        reinterpret_cast<void(*)(uint8_t*, void*, uint8_t, const uint8_t*, uint8_t, const float*)>(streamApplyFn)(
            outHandle12, ped, 1u, handle12, 2u, zeroVec4);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Finds the ped's MetaPed expression map exactly the way the game's setter does (see kGetPedExprSlot).
static uintptr_t sehPedExprMap(uintptr_t slotFn, uintptr_t idxGlobal, void* ped) {
    if (!slotFn || !idxGlobal || !isValidPtr(ped)) return 0;
    __try {
        const uint32_t pidx = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(ped) + 0x9C);
        const uint8_t* slot = reinterpret_cast<const uint8_t*(*)(uint32_t)>(slotFn)(pidx);
        if (!slot) return 0;
        const uint32_t off = static_cast<uint32_t>(*reinterpret_cast<const uint8_t*>(idxGlobal)) * 6u;
        for (uint32_t k = 0; k < 6; ++k) {
            const uint8_t set = slot[off + 0x18 + k];
            if (set == 0x1E) continue;
            const uint8_t* obj = *reinterpret_cast<const uint8_t* const*>(slot + static_cast<size_t>(set) * 8 + 0xA0);
            return obj ? reinterpret_cast<uintptr_t>(obj + 0xA8) : 0;
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

static bool sehExprMapGet(uintptr_t getFn, uintptr_t map, uint64_t key, float& out) {
    if (!getFn || !map) return false;
    __try {
        // The getter leaves the output alone when the key is missing: a NaN sentinel tells the two apart.
        float v = std::numeric_limits<float>::quiet_NaN();
        reinterpret_cast<void(*)(uintptr_t, uint64_t, float*)>(getFn)(map, key, &v);
        if (v != v) return false;
        out = v;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Read-only walk of the map's buckets (layout from the setter 0x4F82240: +0x28 bucket count, +0x30 16-byte
// buckets {key, desc}, +0x48 value storage; desc & 0x3C00.. == 0x1400.. marks a float at storage + (desc & 0x3FFFFFF)).
static int sehExprMapList(uintptr_t map, uint32_t nsPrefix, uint32_t* hashes, float* vals, int maxOut) {
    if (!map || !hashes || !vals || maxOut <= 0) return 0;
    int n = 0;
    __try {
        const uint32_t count = *reinterpret_cast<const uint32_t*>(map + 0x28);
        const uint8_t* buckets = *reinterpret_cast<const uint8_t* const*>(map + 0x30);
        const uint8_t* store = *reinterpret_cast<const uint8_t* const*>(map + 0x48);
        if (!buckets || !store || count == 0 || count > 0x10000) return 0;
        for (uint32_t i = 0; i < count && n < maxOut; ++i) {
            const uint64_t key  = *reinterpret_cast<const uint64_t*>(buckets + static_cast<size_t>(i) * 16);
            const uint64_t desc = *reinterpret_cast<const uint64_t*>(buckets + static_cast<size_t>(i) * 16 + 8);
            if (!key || static_cast<uint32_t>(key >> 32) != nsPrefix) continue;
            if ((desc & 0x3C00000000000000ull) != 0x1400000000000000ull) continue;
            hashes[n] = static_cast<uint32_t>(key);
            vals[n]   = *reinterpret_cast<const float*>(store + (desc & 0x3FFFFFFull));
            ++n;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// Every float key on every track (same walk as sehExprMapList, without the track filter).
static int sehExprMapListAll(uintptr_t map, uint64_t* keys, float* vals, int maxOut) {
    if (!map || !keys || !vals || maxOut <= 0) return 0;
    int n = 0;
    __try {
        const uint32_t count = *reinterpret_cast<const uint32_t*>(map + 0x28);
        const uint8_t* buckets = *reinterpret_cast<const uint8_t* const*>(map + 0x30);
        const uint8_t* store = *reinterpret_cast<const uint8_t* const*>(map + 0x48);
        if (!buckets || !store || count == 0 || count > 0x10000) return 0;
        for (uint32_t i = 0; i < count && n < maxOut; ++i) {
            const uint64_t key  = *reinterpret_cast<const uint64_t*>(buckets + static_cast<size_t>(i) * 16);
            const uint64_t desc = *reinterpret_cast<const uint64_t*>(buckets + static_cast<size_t>(i) * 16 + 8);
            if (!key || (desc & 0x3C00000000000000ull) != 0x1400000000000000ull) continue;
            const float v = *reinterpret_cast<const float*>(store + (desc & 0x3FFFFFFull));
            if (v != v) continue;
            keys[n] = key;
            vals[n] = v;
            ++n;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

static bool sehSetExprKey(uintptr_t setExprFn, void* ped, uint64_t key, float value) {
    if (!setExprFn || !isValidPtr(ped) || !key) return false;
    __try {
        reinterpret_cast<void(*)(void*, uint64_t, float)>(setExprFn)(ped, key, value);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehSetPedBodyMorph(uintptr_t setExprFn, void* ped, uint32_t exprHash, float value) {
    if (!setExprFn || !isValidPtr(ped) || !exprHash) return false;
    __try {
        // RAGE namespace-qualified 64-bit expression key: (nsPrefix << 32) | exprHash
        uint64_t keyA = (static_cast<uint64_t>(hashes::kMetapedExprNsPrefix) << 32) | static_cast<uint64_t>(exprHash);
        reinterpret_cast<void(*)(void*, uint64_t, float)>(setExprFn)(ped, keyA, value);
        // Also try raw 32-bit key in case the ped table stores unprefixed keys (hash lookup is no-op on miss)
        uint64_t keyB = static_cast<uint64_t>(exprHash);
        reinterpret_cast<void(*)(void*, uint64_t, float)>(setExprFn)(ped, keyB, value);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStatIsValid(uintptr_t fn, const StatId12* id) {
    if (!fn || !id) return false;
    __try {
        return reinterpret_cast<uint8_t(*)(const StatId12*)>(fn)(id) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStatGetInt(uintptr_t isValidFn, uintptr_t getIntFn, const StatId12* id, int* outVal) {
    if (!isValidFn || !getIntFn || !id || !outVal) return false;
    __try {
        if (reinterpret_cast<uint8_t(*)(const StatId12*)>(isValidFn)(id) == 0) return false;
        *outVal = reinterpret_cast<int(*)(const StatId12*)>(getIntFn)(id);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStatSetInt(uintptr_t isValidFn, uintptr_t setIntFn, const StatId12* id, int val) {
    if (!isValidFn || !setIntFn || !id) return false;
    __try {
        if (reinterpret_cast<uint8_t(*)(const StatId12*)>(isValidFn)(id) == 0) return false;
        reinterpret_cast<void(*)(const StatId12*, int, uint64_t)>(setIntFn)(id, val, 1ULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStatSetFloat(uintptr_t isValidFn, uintptr_t setFloatFn, const StatId12* id, float val) {
    if (!isValidFn || !setFloatFn || !id) return false;
    __try {
        if (reinterpret_cast<uint8_t(*)(const StatId12*)>(isValidFn)(id) == 0) return false;
        reinterpret_cast<void(*)(const StatId12*, float, uint64_t)>(setFloatFn)(id, val, 1ULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStatSetBool(uintptr_t isValidFn, uintptr_t setBoolFn, const StatId12* id, bool val) {
    if (!isValidFn || !setBoolFn || !id) return false;
    __try {
        if (reinterpret_cast<uint8_t(*)(const StatId12*)>(isValidFn)(id) == 0) return false;
        reinterpret_cast<void(*)(const StatId12*, uint8_t, uint64_t)>(setBoolFn)(id, val ? 1u : 0u, 1ULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehSetVehShaderRgb(uintptr_t getFxFn, uintptr_t commitFn, void* veh, size_t rgbOff,
                               uint8_t r, uint8_t g, uint8_t b) {
    if (!getFxFn || !commitFn || !isValidPtr(veh)) return false;
    __try {
        void* drawHandler = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(veh) + 0x28);
        if (!isValidPtr(drawHandler)) return false;
        void* fx = reinterpret_cast<void*(*)(void*)>(getFxFn)(drawHandler);
        if (!isValidPtr(fx)) return false;
        float* col = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(fx) + rgbOff);
        col[0] = static_cast<float>(r) / 255.0f;
        col[1] = static_cast<float>(g) / 255.0f;
        col[2] = static_cast<float>(b) / 255.0f;
        reinterpret_cast<void(*)(void*)>(commitFn)(fx);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehSetVehNeonChannels(uintptr_t fn, ShviGuid g, bool l, bool r, bool f, bool b) {
    if (!fn || (g.lo == 0 && g.hi == 0)) return false;
    __try {
        reinterpret_cast<void(*)(const ShviGuid*, uint8_t, uint8_t, uint8_t, uint8_t)>(fn)(
            &g, l ? 1u : 0u, r ? 1u : 0u, f ? 1u : 0u, b ? 1u : 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehClearExclDrivers(uintptr_t getSeatFn, uintptr_t clearFn, uint32_t vehEntId) {
    if (!getSeatFn || !clearFn || !vehEntId) return false;
    __try {
        void* seatMgr = reinterpret_cast<void*(*)(uint32_t)>(getSeatFn)(vehEntId);
        if (!isValidPtr(seatMgr)) return false;
        reinterpret_cast<void(*)(void*)>(clearFn)(seatMgr);
        // Also clear block-entry flag at +0x41 & seat lock at +0xF4C
        uint8_t* sm = reinterpret_cast<uint8_t*>(seatMgr);
        sm[0x41] = 0;
        *reinterpret_cast<uint32_t*>(sm + 0xF4C) = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehRefillVehFuel(uintptr_t getFuelFn, uintptr_t setAllFn, uintptr_t refillOneFn, uint32_t vehEntId) {
    if (!getFuelFn || !vehEntId) return false;
    __try {
        void* fuelComp = reinterpret_cast<void*(*)(uint32_t)>(getFuelFn)(vehEntId);
        if (!isValidPtr(fuelComp)) return false;
        // Read tank count/array if present, or call refill directly
        if (refillOneFn) {
            reinterpret_cast<void(*)(void*)>(refillOneFn)(fuelComp);
        }
        if (setAllFn) {
            uint8_t* fc = reinterpret_cast<uint8_t*>(fuelComp);
            uint32_t count = *reinterpret_cast<uint32_t*>(fc + 0x0C);
            void* arr      = *reinterpret_cast<void**>(fc + 0x10);
            if (count > 0 && count <= 8 && isValidPtr(arr)) {
                reinterpret_cast<void(*)(uint32_t, void*, float)>(setAllFn)(count, arr, 100.0f);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehDisableVehTracker(uintptr_t getTrackerFn, uint32_t vehEntId) {
    if (!getTrackerFn || !vehEntId) return false;
    __try {
        void* comp = reinterpret_cast<void*(*)(uint32_t)>(getTrackerFn)(vehEntId);
        if (!isValidPtr(comp)) return false;
        uint8_t* c = reinterpret_cast<uint8_t*>(comp);
        // Verified offsets from rvas.json: veh_tracker_timer_off=0x160, veh_tracker_flags_off=0x168
        *reinterpret_cast<float*>(c + 0x160)    = 0.0f;
        *reinterpret_cast<uint32_t*>(c + 0x168) = 0u;
        uint32_t arrCnt = *reinterpret_cast<uint32_t*>(c + 0x14);
        uint8_t* arrPtr = *reinterpret_cast<uint8_t**>(c + 0x18);
        if (arrCnt > 0 && arrCnt <= 16 && isValidPtr(arrPtr)) {
            for (uint32_t i = 0; i < arrCnt; ++i) {
                *reinterpret_cast<uint32_t*>(arrPtr + static_cast<size_t>(i) * 0x30 + 0x24) = 0u;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehLookupScriptStrObjIdx(uintptr_t base, uint32_t scriptHash, uint32_t* outStrObjIdx) {
    if (!base || !scriptHash || !outStrObjIdx) return false;
    __try {
        uint32_t numBuckets = *reinterpret_cast<const uint32_t*>(base + rva::kScriptStoreBucketCount);
        const int32_t* buckets = *reinterpret_cast<const int32_t* const*>(base + rva::kScriptStoreBuckets);
        const ScriptHashEntry* entries = *reinterpret_cast<const ScriptHashEntry* const*>(base + rva::kScriptStoreEntries);
        uint32_t modId = *reinterpret_cast<const uint32_t*>(base + rva::kScriptStoreModId);
        if (numBuckets == 0u || !isValidPtr(buckets) || !isValidPtr(entries)) return false;

        int32_t cur = buckets[scriptHash % numBuckets];
        int guard = 0;
        while (cur >= 0 && guard++ < 64) {
            if (entries[cur].hash == scriptHash) {
                int32_t rawIdx = entries[cur].slotIdx;
                if (rawIdx < 0) return false;
                uint32_t slot = static_cast<uint32_t>(rawIdx) & 0x3FFFFFu;
                if (slot == 0x3FFFFFu) return false;
                *outStrObjIdx = (slot + modId) & 0x0FFFFFFFu;
                return (*outStrObjIdx != 0x0FFFFFFFu);
            }
            cur = entries[cur].nextIdx;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStrRequestSet(uintptr_t fn, uint32_t* ioReqHandle, uint32_t strObjIdx, uint32_t flags) {
    if (!fn || !ioReqHandle) return false;
    __try {
        reinterpret_cast<void(*)(uint32_t*, uint32_t, uint32_t)>(fn)(ioReqHandle, strObjIdx, flags);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool sehStreamHasObjectLoaded(uintptr_t fn, uint32_t strObjIdx) {
    if (!fn || strObjIdx == 0x0FFFFFFFu) return false;
    __try {
        uint32_t idx = strObjIdx;
        return reinterpret_cast<uint8_t(*)(const uint32_t*)>(fn)(&idx) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uint32_t sehStartScript(uintptr_t fn, uint32_t scriptHash) {
    if (!fn || !scriptHash) return 0u;
    __try {
        // Verified from caller 0x2F5A225: arg2 MUST be a non-null 32-byte zeroed launch-params struct!
        alignas(16) uint8_t launchParams[32]{};
        return reinterpret_cast<uint32_t(*)(uint32_t, const void*)>(fn)(scriptHash, launchParams);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

// Launch diagnostics (2026-12-11): replicates the program lookup of 0x29DE990 (script name map -> script store slot)
// without starting anything. 0 = name not in the map, 1 = known but its program is not loaded, 2 = loaded, -1 = fault.
static int sehScriptProgramState(uintptr_t base, uintptr_t slotFn, uint32_t hash) {
    __try {
        const uintptr_t buckets = *reinterpret_cast<const uintptr_t*>(base + 0x9DD7C58);
        const uint32_t  nBucket = *reinterpret_cast<const uint32_t*>(base + 0x9DD7C60);
        const uintptr_t entries = *reinterpret_cast<const uintptr_t*>(base + 0x9DD7C48);
        if (!buckets || !entries || nBucket == 0u) return 0;
        uint32_t e = reinterpret_cast<const uint32_t*>(buckets)[hash % nBucket];
        for (int guard = 0; e != 0xFFFFFFFFu && guard < 4096; ++guard) {
            const uint32_t* ent = reinterpret_cast<const uint32_t*>(entries + static_cast<uintptr_t>(e) * 12u);
            if (ent[0] == hash) {
                uint32_t idx = ent[1];
                if (idx == 0xFFFFFFFFu || (idx & 0x3FFFFFu) == 0x3FFFFFu) return 0;
                const uint32_t gen = *reinterpret_cast<const uint32_t*>(base + 0x9DD7BD4);
                const uint32_t handle = ((gen & 0x3Fu) << 22) | (idx & 0x3FFFFFu);
                void** slot = reinterpret_cast<void**(*)(void*, uint32_t)>(slotFn)(reinterpret_cast<void*>(base + 0x9DD7BC8), handle);
                return (slot && *slot) ? 2 : 1;
            }
            e = ent[2];
        }
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

static uint32_t sehGetActiveMission(uintptr_t fn) {
    if (!fn) return 0u;
    __try {
        return reinterpret_cast<uint32_t(*)()>(fn)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

static bool sehDispatchUiEvent(uintptr_t mgrAddr, uintptr_t fn,
                               uint32_t channelHash, uint32_t eventTypeHash, uint32_t paramHash) {
    if (!mgrAddr || !fn) return false;
    __try {
        void* mgr = *reinterpret_cast<void* const*>(mgrAddr);
        if (!isValidPtr(mgr)) {
            // Manager may be embedded directly at mgrAddr
            mgr = reinterpret_cast<void*>(mgrAddr);
        }
        struct UiEventPayload {
            uint32_t eventType;
            uint32_t param0;
            uint32_t param1;
            uint32_t param2;
            uint64_t pad[4];
        };
        UiEventPayload ev{};
        ev.eventType = eventTypeHash;
        ev.param0    = paramHash;
        reinterpret_cast<void(*)(void*, uint32_t, const UiEventPayload*)>(fn)(mgr, channelHash, &ev);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace

// ============================================================================
// Public API Implementations
// ============================================================================

bool isReady() {
    return ensureInit();
}

void* getLocalPlayerPed() {
    if (!ensureInit()) return nullptr;
    uintptr_t ptr = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kLocalPlayerPed, ptr)) return nullptr;
    return isValidPtr(reinterpret_cast<void*>(ptr)) ? reinterpret_cast<void*>(ptr) : nullptr;
}

void* getCurrentVehicle() {
    if (!ensureInit()) return nullptr;
    uintptr_t ptr = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kCurrentVehicle, ptr)) return nullptr;
    return isValidPtr(reinterpret_cast<void*>(ptr)) ? reinterpret_cast<void*>(ptr) : nullptr;
}

uint32_t getEntityId(void* ent) {
    if (!isValidPtr(ent)) return 0u;
    uint32_t id = 0u;
    safeRead<uint32_t>(reinterpret_cast<uintptr_t>(ent) + 0x9C, id);
    return id;
}

uint64_t getEntityModelHash64(void* ent) {
    if (!ensureInit() || !isValidPtr(ent)) return 0ULL;
    uintptr_t arch = 0;
    if (!safeRead<uintptr_t>(reinterpret_cast<uintptr_t>(ent) + 0x20, arch) || !isValidPtr(reinterpret_cast<void*>(arch)))
        return 0ULL;
    // Direct archetype hash read (verified in darner-image 0x24b1284: mov rcx, [arch + 0x60])
    uint64_t directHash = 0ULL;
    if (safeRead<uint64_t>(arch + 0x60, directHash) && directHash != 0ULL) {
        return directHash;
    }
    uint32_t rawIdx = 0;
    if (!safeRead<uint32_t>(arch + 0x5C, rawIdx)) return 0ULL;
    uint32_t idx = rawIdx & 0x3FFFFFu;
    if (idx >= 0x3FFFFFu) return 0ULL;

    uintptr_t bitmap = 0, table = 0;
    uint32_t stride = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kMiBitmapPtr, bitmap) ||
        !safeRead<uintptr_t>(g_rage.base + rva::kMiTablePtr, table) ||
        !safeRead<uint32_t>(g_rage.base + rva::kMiStride, stride))
        return 0ULL;
    if (!isValidPtr(reinterpret_cast<void*>(bitmap)) || !isValidPtr(reinterpret_cast<void*>(table)) || stride < 8u || stride > 0x100u)
        return 0ULL;

    uint8_t bmByte = 0;
    if (!safeRead<uint8_t>(bitmap + (idx >> 3), bmByte)) return 0ULL;
    if (((bmByte >> (idx & 7u)) & 1u) == 0u) return 0ULL;

    uintptr_t miPtr = 0;
    if (!safeRead<uintptr_t>(table + static_cast<uint64_t>(idx) * stride, miPtr) || !isValidPtr(reinterpret_cast<void*>(miPtr)))
        return 0ULL;

    uint64_t hash64 = 0ULL;
    safeRead<uint64_t>(miPtr + 0x60, hash64);
    return hash64;
}

bool isGamePaused() {
    if (!ensureInit()) return false;
    uint8_t paused = 0;
    safeRead<uint8_t>(g_rage.base + rva::kIsGamePaused, paused);
    return paused != 0;
}

// ---- Core Direct Ped ----

bool setEntityDamageProof(void* ent, uint32_t proofBit, bool enable) {
    if (!ensureInit()) return false;
    return sehCallDamageProof(fnAddr(rva::kSetEntityDamageProof), ent, proofBit, enable);
}

bool setEntityAllProofs(void* ent, bool enable) {
    if (!ensureInit() || !isValidPtr(ent)) return false;
    bool any = false;
    for (uint32_t bit = 0; bit <= 7; ++bit) {
        any |= setEntityDamageProof(ent, bit, enable);
    }
    return any;
}

bool pedReplenishSilent(void* ped) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kPedReplenishSilent), ped);
}

bool pedReplenishArmor(void* ped) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kPedReplenishArmor), ped);
}

bool pedReplenishStamina(void* ped) {
    if (!ensureInit()) return false;
    return sehCallPedStamina(fnAddr(rva::kGetPedStaminaComp), fnAddr(rva::kPedReplenishStamina), getEntityId(ped));
}

bool pedRefillSpecialBar(uint8_t protagSlot) {
    if (!ensureInit()) return false;
    return sehCallU8(fnAddr(rva::kPedRefillSpecialBar), protagSlot);
}

bool pedCleanDamage(void* ped) {
    if (!ensureInit()) return false;
    uint32_t id = getEntityId(ped);
    if (!id) return false;
    return sehCallU32(fnAddr(rva::kPedCleanDamage), id);
}

bool setMaxWantedLevel(int maxLevel) {
    if (!ensureInit()) return false;
    if (maxLevel < 0) maxLevel = 0;
    if (maxLevel > 6) maxLevel = 6;
    return sehCallU32(fnAddr(rva::kSetMaxWantedLevel), static_cast<uint32_t>(maxLevel));
}

bool setWantedLevel(void* ped, int level) {
    if (!ensureInit()) return false;
    if (level < 0) level = 0;
    if (level > 6) level = 6;
    if (level == 6) setMaxWantedLevel(6);
    return sehSetWantedLevel(fnAddr(rva::kSetWantedLevel), ped, level);
}

bool setPedRelGroupHash(void* ped, uint32_t relHash) {
    if (!ensureInit()) return false;
    return sehCallPtrU32(fnAddr(rva::kSetPedRelGroupHash), ped, relHash);
}

bool setPedHeightCm(ShviGuid pedGuid, uint32_t heightCm) {
    if (!ensureInit()) return false;
    return sehCallGuidU32(fnAddr(rva::kSetPedHeightCm), pedGuid, heightCm);
}

bool setPedMetabolismScale(void* ped, float scale) {
    if (!ensureInit()) return false;
    return sehSetMetabScale(fnAddr(rva::kGetPedMetabolismComp), fnAddr(rva::kPedSetScaleMetab), getEntityId(ped), scale);
}

void* resolveEntityPtr(ShviGuid guid) {
    if (!ensureInit()) return nullptr;
    return sehResolveEntityByGuid(fnAddr(rva::kResolveEntityByGuid), guid);
}

bool setEntityScaleNative(ShviGuid entGuid, float scaleXY, float scaleZ, bool isPed) {
    if (!ensureInit()) return false;
    if (!std::isfinite(scaleXY) || !std::isfinite(scaleZ)) return false;
    if (scaleXY < 0.15f) scaleXY = 0.15f;
    if (scaleXY > 5.00f) scaleXY = 5.00f;
    if (scaleZ  < 0.15f) scaleZ  = 0.15f;
    if (scaleZ  > 5.00f) scaleZ  = 5.00f;

    void* ent = resolveEntityPtr(entGuid);
    if (!isValidPtr(ent)) return false;

    bool ok = false;
    if (isPed && std::fabs(scaleXY - scaleZ) < 0.015f) {
        // Primary path for uniform NPCs/Animals: GTA VI's native Metabolism/Skeleton scale (updates skeleton + capsule + matrix!)
        ok = sehSetMetabScale(fnAddr(rva::kGetPedMetabolismComp), fnAddr(rva::kPedSetScaleMetab), getEntityId(ent), scaleXY);
    }
    // Always apply fwEntity::SetMatrix (0x0506E300) for Vehicles, Props, non-uniform Peds, or Animals without MetabolismComp!
    if (!ok || !isPed || std::fabs(scaleXY - scaleZ) >= 0.015f) {
        ok = sehSetEntityMatrixScale(fnAddr(rva::kFwEntitySetMatrix), ent, scaleXY, scaleZ) || ok;
    }
    return ok;
}

bool getEntityScaleNative(ShviGuid entGuid, float& outScaleXY, float& outScaleZ) {
    outScaleXY = 1.0f;
    outScaleZ  = 1.0f;
    if (!ensureInit()) return false;
    void* ent = resolveEntityPtr(entGuid);
    if (!isValidPtr(ent)) return false;
    return sehGetEntityMatrixScale(ent, &outScaleXY, &outScaleZ);
}

bool inspectEntityCapabilities(ShviGuid entGuid, EntityCaps& outCaps) {
    outCaps = EntityCaps{};
    if (!ensureInit()) return false;
    void* ent = resolveEntityPtr(entGuid);
    if (!isValidPtr(ent)) return false;
    return sehInspectEntityCaps(
        ent,
        fnAddr(rva::kGetDrawDataExt),
        g_rage.base + rva::kGlobalTintPaletteMax,
        fnAddr(rva::kGetVehShaderEffect),
        fnAddr(rva::kGetPedMetabolismComp),
        &outCaps);
}

bool setPedMetabolismFull(void* ped, float val) {
    if (!ensureInit()) return false;
    return sehCallPtrFloat(fnAddr(rva::kPedSetMetabolismFull), ped, val);
}

bool setPedMovementStyle(void* ped, uint32_t styleHash) {
    if (!ensureInit()) return false;
    return sehCallPtrU32(fnAddr(rva::kSetPedMovementStyle), ped, styleHash);
}

bool resetPedMovementStyle(void* ped) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kResetPedMovementStyle), ped);
}

// ---- Locomotion motion types (see kGetPedLocoComp) -------------------------------------------------------------
static bool locoReady() {
    static int8_t s_ok = -1;
    if (s_ok < 0) {
        // The find function's own rip-relative loads prove the two table globals for this build.
        static const uint8_t kFind[]  = { 0x56, 0x57, 0x44, 0x8B, 0x15, 0x2F, 0x5A, 0xBE, 0x07 };
        static const uint8_t kFind2[] = { 0x4C, 0x8B, 0x05, 0x25, 0x5A, 0xBE, 0x07 };
        static const uint8_t kComp[]  = { 0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00 };
        static const uint8_t kStyle[] = { 0x56, 0x48, 0x83, 0xEC, 0x30, 0x89, 0x54, 0x24, 0x2C, 0x48, 0x8B, 0x81, 0x58, 0x01, 0x00, 0x00 };
        s_ok = (ensureInit() &&
                sehBytesMatch(fnAddr(rva::kLocoFindMotionType), kFind, sizeof(kFind)) &&
                sehBytesMatch(fnAddr(rva::kLocoFindMotionType + 0x14), kFind2, sizeof(kFind2)) &&
                sehBytesMatch(fnAddr(rva::kGetPedLocoComp), kComp, sizeof(kComp)) &&
                sehBytesMatch(fnAddr(0x031F88B0), kStyle, sizeof(kStyle))) ? 1 : 0;
    }
    return s_ok == 1;
}

static int sehListLocoTypes(uintptr_t countAddr, uintptr_t groupsAddr, LocoMotionType* out, int maxOut) {
    int n = 0;
    __try {
        const uint32_t groups = *reinterpret_cast<const uint32_t*>(countAddr);
        const uint8_t* tab = *reinterpret_cast<const uint8_t* const*>(groupsAddr);
        if (!tab || groups == 0 || groups > 4096) return 0;
        for (uint32_t g = 0; g < groups && n < maxOut; ++g) {
            const uint8_t* grp = tab + static_cast<size_t>(g) * 0x90;
            for (int k = 0; k < 16 && n < maxOut; ++k) {
                if (grp[k] & 0x80) continue;   // empty / deleted slot
                const uint32_t h = *reinterpret_cast<const uint32_t*>(grp + 0x10 + k * 8);
                if (!h || (h & 0x7F) != grp[k]) continue;
                out[n].hash = h;
                out[n].typeIdx = *reinterpret_cast<const uint16_t*>(grp + 0x14 + k * 8);
                ++n;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return n;
}

// The ped's archetype table: u16 per global motion type.
static uint16_t* sehPedLocoTable(uintptr_t compFn, void* ped) {
    if (!compFn || !isValidPtr(ped)) return nullptr;
    __try {
        const uint32_t pidx = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(ped) + 0x9C);
        const uint8_t* comp = reinterpret_cast<const uint8_t*(*)(uint32_t)>(compFn)(pidx);
        if (!comp) return nullptr;
        const uint8_t* arch = *reinterpret_cast<const uint8_t* const*>(comp + 0x1FD0 + 0x158);
        if (!arch) return nullptr;
        return *reinterpret_cast<uint16_t* const*>(arch + 0x50);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static bool sehReadU16(const uint16_t* p, uint16_t& out) {
    __try { out = *p; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static bool sehWriteU16Checked(uint16_t* p, uint16_t expect, uint16_t val) {
    // Only heap data (archetype tables), never the game image; no protection change: a read-only page makes the
    // SEH-guarded write fail instead of being unprotected.
    const uintptr_t a = reinterpret_cast<uintptr_t>(p);
    if (a < 0x10000ULL || a > 0x7FFFFFFEFFFFULL || (a & 1ULL) || (a >= g_rage.base && a < g_rage.base + g_rage.size)) return false;
    uint16_t cur = 0;
    if (!safeReadBytes(a, &cur, sizeof(cur)) || cur != expect) return false;
    return safeWriteBytes(a, &val, sizeof(val));
}

int listLocoMotionTypes(LocoMotionType* out, int maxOut) {
    if (!out || maxOut <= 0 || !locoReady()) return -1;
    return sehListLocoTypes(fnAddr(rva::kLocoTypeGroupCount), fnAddr(rva::kLocoTypeGroups), out, maxOut);
}

int pedLocoSupport(void* ped, uint16_t typeIdx, uint16_t* objIdx) {
    if (!locoReady() || typeIdx == 0xFFFF) return -1;
    uint16_t* tbl = sehPedLocoTable(fnAddr(rva::kGetPedLocoComp), ped);
    uint16_t v = 0xFFFF;
    if (!tbl || !sehReadU16(tbl + typeIdx, v)) return -1;
    if (objIdx) *objIdx = v;
    return v != 0xFFFF ? 1 : 0;
}

bool borrowLocoMotionType(void* ped, void* donor, uint16_t typeIdx, uintptr_t& patchedAt, uint16_t& oldVal) {
    patchedAt = 0;
    if (!locoReady() || typeIdx == 0xFFFF) return false;
    uint16_t* mine = sehPedLocoTable(fnAddr(rva::kGetPedLocoComp), ped);
    uint16_t* theirs = sehPedLocoTable(fnAddr(rva::kGetPedLocoComp), donor);
    if (!mine || !theirs || mine == theirs) return false;
    uint16_t cur = 0, give = 0xFFFF;
    if (!sehReadU16(mine + typeIdx, cur) || !sehReadU16(theirs + typeIdx, give)) return false;
    if (cur != 0xFFFF || give == 0xFFFF) return false;
    if (!sehWriteU16Checked(mine + typeIdx, 0xFFFF, give)) return false;
    patchedAt = reinterpret_cast<uintptr_t>(mine + typeIdx);
    oldVal = 0xFFFF;
    return true;
}

bool restoreLocoPatch(uintptr_t patchedAt, uint16_t oldVal, uint16_t writtenVal) {
    if (!patchedAt) return false;
    return sehWriteU16Checked(reinterpret_cast<uint16_t*>(patchedAt), writtenVal, oldVal);
}

bool playAnimalVocalization(void* ped, uint32_t vocalHash, uint32_t ctxHash) {
    if (!ensureInit()) return false;
    return sehPlayAnimalVocal(
        fnAddr(rva::kGetPedSpeechEntDirect),
        fnAddr(rva::kGetComponentByHash),
        fnAddr(rva::kPlayAnimalVocalization),
        getEntityId(ped), vocalHash, ctxHash);
}

bool probePedSpeechEntity(void* ped, PedSpeechProbe& out) {
    out = PedSpeechProbe{};
    if (!ensureInit() || !ped) return false;
    return sehProbeSpeechEnt(
        fnAddr(rva::kGetPedSpeechEntDirect),
        getEntityId(ped),
        g_rage.base, g_rage.size, &out);
}

void formatPedSpeechProbe(const PedSpeechProbe& p, char* outBuf, size_t outCap) {
    if (!outBuf || outCap == 0) return;
    if (!p.valid) {
        std::snprintf(outBuf, outCap, "speechEnt=null");
        return;
    }
    int pos = std::snprintf(outBuf, outCap, "ent=0x%llX vt=+0x%X",
        static_cast<unsigned long long>(p.speechEntAddr), p.vtableRva);
    // Emit non-trivial 32-bit hash-like fields (skip vtable at 0x00..0x04 and obvious small ints/zeroes)
    int emitted = 0;
    for (int i = 2; i < 96 && emitted < 14 && pos > 0 && static_cast<size_t>(pos + 24) < outCap; ++i) {
        uint32_t v = p.dwords[i];
        if (v < 0x10000u || v == 0xFFFFFFFFu || v == 0x3F800000u || v == 0xBF800000u) continue;
        // Skip upper half of canonical user-mode 64-bit pointer (0x00000001..0x00007FFF) when paired with aligned low dword
        if ((i & 1) == 1 && v <= 0x00007FFFu) continue;
        int n = std::snprintf(outBuf + pos, outCap - static_cast<size_t>(pos), " +0x%X=0x%08X", i * 4, v);
        if (n <= 0) break;
        pos += n;
        ++emitted;
    }
}

// ---- Direct Ped Spawning ----

bool getModelIdFromHash64(uint64_t hash64, uint32_t& outModelId) {
    if (!ensureInit()) return false;
    return sehGetModelId(fnAddr(rva::kGetModelIdFromHash64), hash64, &outModelId);
}

bool isModelLoadedById(uint32_t modelId) {
    if (!ensureInit()) return false;
    return sehIsModelLoaded(fnAddr(rva::kIsModelLoadedById), modelId);
}

void* createAndAddPedDirect(uint64_t modelHash64, float x, float y, float z, float headingDeg, ShviGuid* outGuid) {
    if (!ensureInit()) return nullptr;
    uint32_t modelId = 0xFFFFFFFFu;
    if (!getModelIdFromHash64(modelHash64, modelId)) return nullptr;
    if (!isModelLoadedById(modelId)) return nullptr;

    float rad = headingDeg * 0.0174532925f;
    float c = std::cos(rad);
    float s = std::sin(rad);
    Mat34V mat{};
    mat.r[0] =  c; mat.r[1] = s; mat.r[2] = 0.0f; mat.r[3] = 0.0f;
    mat.f[0] = -s; mat.f[1] = c; mat.f[2] = 0.0f; mat.f[3] = 0.0f;
    mat.u[0] = 0.0f; mat.u[1] = 0.0f; mat.u[2] = 1.0f; mat.u[3] = 0.0f;
    mat.p[0] = x; mat.p[1] = y; mat.p[2] = z; mat.p[3] = 1.0f;

    void* ped = sehCreateAndAddPed(
        fnAddr(rva::kPedParamsCtor),
        fnAddr(rva::kCreatePedDirect),
        fnAddr(rva::kSetPedRandomVariation),
        fnAddr(rva::kAddPedToWorld),
        modelId, &mat);

    if (ped && outGuid) {
        pools::buildEntityGuid(reinterpret_cast<uintptr_t>(ped), *outGuid);
    }
    return ped;
}

// ---- Inventory, Weapons & Currency ----

bool invGiveWeapon(void* ped, uint32_t weaponHash, int ammoCount, bool equipNow) {
    if (!ensureInit()) return false;
    return sehInvGiveWeapon(
        fnAddr(rva::kGetPedInventory),
        fnAddr(rva::kInvAddWeapon),
        fnAddr(rva::kInvAddWeaponAmmo),
        fnAddr(rva::kInvAddItemDirectSlot),
        fnAddr(rva::kEquipPedWeapon),
        g_rage.base + rva::kInvInvalidTxId,
        ped, getEntityId(ped), weaponHash, ammoCount, equipNow);
}

bool invAddWeaponAmmo(void* ped, uint32_t weaponHash, int ammoCount) {
    if (!ensureInit()) return false;
    return sehInvAddAmmo(
        fnAddr(rva::kGetPedInventory),
        fnAddr(rva::kInvAddWeaponAmmo),
        g_rage.base + rva::kInvInvalidTxId,
        getEntityId(ped), weaponHash, ammoCount);
}

bool invEquipWeapon(void* ped, uint32_t weaponHash, bool forceInHand) {
    if (!ensureInit()) return false;
    return sehInvEquipWeapon(fnAddr(rva::kEquipPedWeapon), ped, weaponHash, forceInHand);
}

bool invRemoveAllWeapons(void* ped) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kRemoveAllPedWeapons), ped);
}

bool invAddItem(void* ped, uint32_t itemHash, uint32_t qty, uint32_t slotHash, uint32_t reason) {
    (void)slotHash;
    if (!ensureInit()) return false;
    return sehInvAddItem(
        fnAddr(rva::kGetPedInvAlt),
        fnAddr(rva::kInvAddItemDirectSlot),
        fnAddr(rva::kInvAddItemDirect),
        g_rage.base + rva::kInvAddItemReqVtable,
        g_rage.base + rva::kInvInvalidTxId,
        getEntityId(ped), itemHash, qty, reason);
}

bool invEquipItem(void* ped, uint32_t itemHash) {
    if (!ensureInit() || !isValidPtr(ped) || !itemHash) return false;
    return sehInvEquipBag(
        fnAddr(rva::kGetPedInvAlt),
        fnAddr(rva::kInvAddEquipItem),
        g_rage.base + rva::kInvAddEquipReqVtable,
        g_rage.base + rva::kInvInvalidTxId,
        getEntityId(ped), itemHash);
}

bool invEquipCarryBag(void* ped, uint32_t bagItemHash) {
    if (!ensureInit() || !isValidPtr(ped) || !bagItemHash) return false;
    // 1) Add carry bag item to inventory (if not already owned)
    bool added = invAddItem(ped, bagItemHash, 1u, 0u, hashes::kReasonAddItem);
    // 2) Equip via verified inv_add_equip_item (0x2ED5D60, vtable 0x0655D180, flags 0x1FFFF)
    bool equipped = sehInvEquipBag(
        fnAddr(rva::kGetPedInvAlt),
        fnAddr(rva::kInvAddEquipItem),
        g_rage.base + rva::kInvAddEquipReqVtable,
        g_rage.base + rva::kInvInvalidTxId,
        getEntityId(ped), bagItemHash);
    // 3) Also stream the matching 3D MetaPed visual mesh onto the ped so the bag is immediately visible in 3D!
    bool fem = isPedFemale(ped);
    uint32_t mpVis = 0u;
    if (bagItemHash == hashes::kBagBackpack) {
        mpVis = fem ? hashes::kMpBagBackpackF : hashes::kMpBagBackpackM;
    } else if (bagItemHash == hashes::kBagDuffel) {
        mpVis = fem ? hashes::kMpBagDuffelF0 : hashes::kMpBagDuffelM0;
    } else if (bagItemHash == hashes::kBagStash) {
        mpVis = fem ? hashes::kMpBagDuffelF1 : hashes::kMpBagDuffelM1;
    } else if (bagItemHash == hashes::kBagExplosives) {
        mpVis = fem ? hashes::kMpBagDuffelF2 : hashes::kMpBagDuffelM2;
    } else if (bagItemHash == hashes::kBagTote) {
        mpVis = fem ? hashes::kMpBagDuffelF3 : hashes::kMpBagDuffelM3;
    } else if (bagItemHash == hashes::kBagBriefcase || bagItemHash == hashes::kBagCooler || bagItemHash == hashes::kBagCrate) {
        mpVis = hashes::kMpBagLoot0;
    }
    bool vis = (mpVis != 0u) ? streamAndApplyMetapedItem(ped, mpVis, 0u, true) : false;
    return equipped || vis || added;
}

int64_t invGetCurrencyBalance(void* ped, uint32_t slotHash) {
    if (!ensureInit()) return -1;
    return sehInvGetCurrency(fnAddr(rva::kGetPedInvAlt), fnAddr(rva::kInvGetCurrencyBalance), getEntityId(ped), slotHash);
}

bool invAddCash(void* ped, uint32_t amount, uint32_t slotHash) {
    if (!ensureInit() || amount == 0) return false;
    return invAddItem(ped, hashes::kCurrencyCash, amount, slotHash, hashes::kReasonAddItem);
}

bool wepSetInfAmmo(void* ped, bool enabled) {
    if (!ensureInit()) return false;
    return sehWepFlagOnInvMgr(fnAddr(rva::kGetPedInventory), fnAddr(rva::kSetPedInfAmmo), 0, getEntityId(ped), enabled, false);
}

bool wepSetInfClip(void* ped, bool enabled) {
    if (!ensureInit()) return false;
    return sehWepFlagOnInvMgr(
        fnAddr(rva::kGetPedInventory),
        fnAddr(rva::kSetPedInfClip),
        fnAddr(rva::kGetPedAmmoComp),
        getEntityId(ped), enabled, true);
}

bool wepRefillClipInstant(void* ped) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kWepRefillInstantNative), ped);
}

bool wepCleanWear(ShviGuid pedGuid) {
    if (!ensureInit()) return false;
    bool a = sehCallGuidFloat(fnAddr(rva::kWepSetSoot), pedGuid, 0.0f);
    bool b = sehCallGuidFloat(fnAddr(rva::kWepSetDirt), pedGuid, 0.0f);
    bool c = sehCallGuidFloat(fnAddr(rva::kWepSetRust), pedGuid, 0.0f);
    return a || b || c;
}

bool wepSetNeverDegrade(ShviGuid pedGuid, bool enabled) {
    if (!ensureInit()) return false;
    return sehCallGuidBool(fnAddr(rva::kWepSetNeverDegrade), pedGuid, enabled);
}

bool wepAddAttachment(void* ped, ShviGuid pedGuid, uint32_t compHash) {
    (void)ped;
    if (!ensureInit()) return false;
    return sehWepAttachment(
        fnAddr(rva::kGetPedHeldWeaponObj),
        fnAddr(rva::kWepGetAttachComp),
        fnAddr(rva::kWepCompListAdd),
        fnAddr(rva::kWepCompApply),
        pedGuid, compHash);
}

bool wepRemoveAttachment(void* ped, ShviGuid pedGuid, uint32_t compHash) {
    (void)ped;
    if (!ensureInit()) return false;
    return sehWepAttachment(
        fnAddr(rva::kGetPedHeldWeaponObj),
        fnAddr(rva::kWepGetAttachComp),
        fnAddr(rva::kWepCompListRemove),
        fnAddr(rva::kWepCompApply),
        pedGuid, compHash);
}

int wepObjAttachment(ShviGuid weaponObjGuid, uint32_t compHash, bool add) {
    if (!ensureInit()) return -1;
    static int s_ok = -1;
    if (s_ok < 0) s_ok = matchPatternAt(fnAddr(rva::kResolveWeaponObjGuid), "56 48 83 EC 20 E8") ? 1 : 0;
    if (s_ok != 1) return -2;
    return sehWepObjAttachment(
        fnAddr(rva::kResolveWeaponObjGuid),
        fnAddr(rva::kWepGetAttachComp),
        fnAddr(add ? rva::kWepCompListAdd : rva::kWepCompListRemove),
        fnAddr(rva::kWepCompApply),
        weaponObjGuid, compHash);
}

// ---- MetaPed Wardrobe, Tattoos, Outfits & Morphs ----

uint32_t getMetapedType(uint64_t pedModelHash64) {
    if (!ensureInit()) return 0u;
    return sehGetMetapedType(fnAddr(rva::kGetMetapedType), pedModelHash64);
}

bool isPedFemale(void* ped) {
    if (!ensureInit() || !isValidPtr(ped)) return false;
    if (sehIsPedProtag(fnAddr(rva::kIsPedProtagFemale), ped)) return true;
    if (sehIsPedProtag(fnAddr(rva::kIsPedProtagMale), ped))   return false;
    uint64_t mh = getEntityModelHash64(ped);
    if (mh == hashes::kProtagModelLucia) return true;
    if (mh == hashes::kProtagModelJason) return false;
    return getMetapedType(mh) == 1u;
}

bool streamAndApplyMetapedItem(void* ped, uint32_t itemHash, uint32_t varHash, bool keepBase) {
    if (!ensureInit() || !isValidPtr(ped) || !itemHash) return false;
    uint64_t model64 = getEntityModelHash64(ped);
    uint32_t mpType = getMetapedType(model64);
    return sehStreamAndApplyMetaped(
        fnAddr(rva::kBuildMetapedHandle12b),
        fnAddr(rva::kBuildMetapedOutfitHandle12b),
        fnAddr(rva::kStreamApplyMetapedOutfit),
        ped, itemHash, mpType, varHash, keepBase);
}

bool removeMetapedCategory(ShviGuid pedGuid, uint32_t catHash) {
    if (!ensureInit() || !catHash) return false;
    return sehCallGuidU32(fnAddr(rva::kRemoveShopItemByCat), pedGuid, catHash);
}

bool setPedBodyMorph(void* ped, uint32_t exprHash, float value) {
    if (!ensureInit()) return false;
    return sehSetPedBodyMorph(fnAddr(rva::kSetPedMetapedExpr), ped, exprHash, value);
}

bool applyPedBodyMorphs(void* ped) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kApplyPedMetapedExprs), ped);
}

// The read helpers call two engine functions the rest of the module never used: check their first bytes
// against the image they were read from before the first call (a different game build gets "unavailable").
static bool morphReadReady() {
    static int8_t s_ok = -1;
    if (s_ok < 0) {
        static const uint8_t kSlot[] = { 0x48, 0x83, 0xEC, 0x28, 0xE8 };
        static const uint8_t kGet[]  = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53 };
        s_ok = (sehBytesMatch(fnAddr(rva::kGetPedExprSlot), kSlot, sizeof(kSlot)) &&
                sehBytesMatch(fnAddr(rva::kExprMapGetFloat), kGet, sizeof(kGet))) ? 1 : 0;
    }
    return s_ok == 1;
}

bool getPedBodyMorph(void* ped, uint32_t exprHash, float& out) {
    if (!ensureInit() || !exprHash || !morphReadReady()) return false;
    const uintptr_t map = sehPedExprMap(fnAddr(rva::kGetPedExprSlot), fnAddr(rva::kExprSlotIdxGlobal), ped);
    if (!map) return false;
    const uint64_t key = (static_cast<uint64_t>(hashes::kMetapedExprNsPrefix) << 32) | static_cast<uint64_t>(exprHash);
    return sehExprMapGet(fnAddr(rva::kExprMapGetFloat), map, key, out);
}

int listPedBodyMorphs(void* ped, uint32_t* hashesOut, float* valsOut, int maxOut) {
    if (!ensureInit() || !morphReadReady()) return -1;
    const uintptr_t map = sehPedExprMap(fnAddr(rva::kGetPedExprSlot), fnAddr(rva::kExprSlotIdxGlobal), ped);
    if (!map) return -1;
    return sehExprMapList(map, hashes::kMetapedExprNsPrefix, hashesOut, valsOut, maxOut);
}

int listPedExpressionKeys(void* ped, uint64_t* keysOut, float* valsOut, int maxOut) {
    if (!ensureInit() || !morphReadReady()) return -1;
    const uintptr_t map = sehPedExprMap(fnAddr(rva::kGetPedExprSlot), fnAddr(rva::kExprSlotIdxGlobal), ped);
    if (!map) return -1;
    return sehExprMapListAll(map, keysOut, valsOut, maxOut);
}

bool getPedExpressionKey(void* ped, uint64_t key, float& out) {
    if (!ensureInit() || !key || !morphReadReady()) return false;
    const uintptr_t map = sehPedExprMap(fnAddr(rva::kGetPedExprSlot), fnAddr(rva::kExprSlotIdxGlobal), ped);
    if (!map) return false;
    return sehExprMapGet(fnAddr(rva::kExprMapGetFloat), map, key, out);
}

bool setPedExpressionKey(void* ped, uint64_t key, float value) {
    if (!ensureInit()) return false;
    return sehSetExprKey(fnAddr(rva::kSetPedMetapedExpr), ped, key, value);
}

// ---- Stats, Relationship & Temperament ----

bool statIsValid(uint32_t baseHash, uint32_t prefixHash) {
    if (!ensureInit()) return false;
    StatId12 id{ baseHash, 0u, prefixHash };
    return sehStatIsValid(fnAddr(rva::kStatIdIsValid), &id);
}

bool statGetInt(uint32_t baseHash, uint32_t prefixHash, int& outVal) {
    if (!ensureInit()) return false;
    StatId12 id{ baseHash, 0u, prefixHash };
    return sehStatGetInt(fnAddr(rva::kStatIdIsValid), fnAddr(rva::kStatIdGetInt), &id, &outVal);
}

bool statSetInt(uint32_t baseHash, uint32_t prefixHash, int val) {
    if (!ensureInit()) return false;
    StatId12 id{ baseHash, 0u, prefixHash };
    return sehStatSetInt(fnAddr(rva::kStatIdIsValid), fnAddr(rva::kStatIdSetInt), &id, val);
}

bool statSetFloat(uint32_t baseHash, uint32_t prefixHash, float val) {
    if (!ensureInit()) return false;
    StatId12 id{ baseHash, 0u, prefixHash };
    return sehStatSetFloat(fnAddr(rva::kStatIdIsValid), fnAddr(rva::kStatIdSetFloat), &id, val);
}

bool statSetBool(uint32_t baseHash, uint32_t prefixHash, bool val) {
    if (!ensureInit()) return false;
    StatId12 id{ baseHash, 0u, prefixHash };
    return sehStatSetBool(fnAddr(rva::kStatIdIsValid), fnAddr(rva::kStatIdSetBool), &id, val);
}

float getRelationshipScore() {
    if (!ensureInit()) return 0.0f;
    uintptr_t fn = fnAddr(rva::kGetRelationshipScore);
    if (!fn) return 0.0f;
    __try {
        return reinterpret_cast<float(*)()>(fn)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0.0f;
    }
}

int getRelationshipTier() {
    if (!ensureInit()) return 0;
    uintptr_t fn = fnAddr(rva::kGetRelationshipTier);
    if (!fn) return 0;
    __try {
        return reinterpret_cast<int(*)()>(fn)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool setRelationshipScore(int score) {
    if (!ensureInit()) return false;
    uintptr_t fn = fnAddr(rva::kSetRelationshipScore);
    if (!fn) return false;
    __try {
        reinterpret_cast<void(*)(int, uint32_t)>(fn)(score, 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool setRelationshipTier(int tier) {
    if (!ensureInit()) return false;
    return sehCallU32(fnAddr(rva::kSetRelationshipTier), static_cast<uint32_t>(tier));
}

bool setRelationshipFrosty(bool on) {
    if (!ensureInit()) return false;
    if (on) {
        uintptr_t fn = fnAddr(rva::kSetRelationshipFrosty);
        if (!fn) return false;
        __try { reinterpret_cast<void(*)()>(fn)(); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    uintptr_t mgr = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kRelTempMgr, mgr) || !isValidPtr(reinterpret_cast<void*>(mgr)))
        return false;
    return safeWrite<uint8_t>(mgr + 0x190, 0u);
}

bool setRelationshipFrozen(bool on) {
    if (!ensureInit()) return false;
    if (on) {
        uintptr_t fn = fnAddr(rva::kSetRelationshipFrozen);
        if (!fn) return false;
        __try { reinterpret_cast<void(*)()>(fn)(); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    uintptr_t mgr = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kRelTempMgr, mgr) || !isValidPtr(reinterpret_cast<void*>(mgr)))
        return false;
    return safeWrite<uint8_t>(mgr + 0x191, 0u);
}

bool getRelationshipFlags(bool& outFrosty, bool& outFrozen) {
    outFrosty = false; outFrozen = false;
    if (!ensureInit()) return false;
    uintptr_t mgr = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kRelTempMgr, mgr) || !isValidPtr(reinterpret_cast<void*>(mgr)))
        return false;
    uint8_t f0 = 0, f1 = 0;
    safeRead<uint8_t>(mgr + 0x190, f0);
    safeRead<uint8_t>(mgr + 0x191, f1);
    outFrosty = (f0 != 0);
    outFrozen = (f1 != 0);
    return true;
}

float getTemperamentScore(uint32_t charKey) {
    if (!ensureInit()) return 0.0f;
    uintptr_t fn = fnAddr(rva::kGetTemperamentScore);
    if (!fn) return 0.0f;
    __try {
        return reinterpret_cast<float(*)(uint32_t)>(fn)(charKey);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0.0f;
    }
}

bool setTemperamentScore(uint32_t charKey, float score) {
    if (!ensureInit()) return false;
    uintptr_t fn = fnAddr(rva::kSetTemperamentScore);
    if (!fn) return false;
    __try {
        reinterpret_cast<void(*)(uint32_t, float)>(fn)(charKey, score);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool setTemperamentLock(uint32_t charKey, int lockVal) {
    if (!ensureInit()) return false;
    uintptr_t fn = fnAddr(rva::kSetTemperamentLock);
    if (!fn) return false;
    __try {
        reinterpret_cast<void(*)(uint32_t, int)>(fn)(charKey, lockVal);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ---- World, Map FOW, Water, Density, FOV, LOD & Missions ----

bool setMinimapFowEnabled(bool enabled) {
    if (!ensureInit()) return false;
    uintptr_t fn = fnAddr(rva::kSetMinimapFowEnabled);
    if (!fn) return false;
    __try {
        reinterpret_cast<void(*)(uint8_t, uint32_t)>(fn)(enabled ? 1u : 0u, 0u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool resetMinimapFow() {
    if (!ensureInit()) return false;
    return sehCallU32(fnAddr(rva::kResetMinimapFow), 0u);
}

bool setWaterHeightOffset(float offsetMeters) {
    if (!ensureInit()) return false;
    if (offsetMeters < -100.0f) offsetMeters = -100.0f;
    if (offsetMeters >  120.0f) offsetMeters =  120.0f;
    return sehCallFloat(fnAddr(rva::kSetWaterHeightOffset), offsetMeters);
}

uintptr_t gameImageBase() {
    return ensureInit() ? g_rage.base : 0;
}

float getWaterHeightOffset() {
    if (!ensureInit()) return 0.0f;
    float v = 0.0f;
    safeRead<float>(g_rage.base + rva::kWaterHeightOffset, v);
    return v;
}

// ---- Sea state hard override ----
// The per-frame wave update (0x2E78890, called from 0x26226D1) reads the sea state through 0x9CB1A0, which caps it at
// 12.0, then 0xC17A20 interpolates each of the 3 ocean wave bands from a level table (0xC17D40 bounds-checks against
// the table's count, 13 levels). Above 12 we: give each band a 59-level table (levels 0..12 copied, 13..58 continued
// along the 11 -> 12 trend for every value that grows with the storm, the rest held at level 12), and lift the three
// caps. The bigger tables are VirtualAlloc'd and never freed, so they stay valid even after the menu unloads; the code
// patches are put back at shutdown. Every patch checks the original bytes first and is skipped if they differ.
namespace {
constexpr int kSeaMax = 58;
constexpr size_t kWaveLevelSize = 0x3C;
bool g_seaPatched = false, g_seaPatchFailed = false;

// Each wave band's level holds 15 floats. From the code that reads them (0xC17A20 copies, 0x2E78890 uses):
//   [0] band 0 only -> output +4;  [1] per band -> output +0x24.. (wave height);  [2] per band -> output +0xC..,
//   divided into a constant by 0x2E78890 (wave length);  [3..14] band 0 only -> output +0x48.. (shared shape values).
// Our tables live in VirtualAlloc'd blocks: a header with the game's own levels (so a menu reload can find them
// again), then the 59 levels the game reads. Every level is rebuilt from the game's levels and the wave shape below.
constexpr size_t kWaveNf = kWaveLevelSize / 4;
constexpr size_t kWaveOrigMax = 32;
constexpr size_t kWaveHdr = 64 + kWaveOrigMax * kWaveLevelSize;   // header + room for the game's own levels
constexpr uint32_t kWaveMagic = 0x56574853u;                       // 'SHWV'
uint8_t* g_waveBlock[3] = {};        // block base (header); the game's pointer is g_waveBlock + kWaveHdr
int      g_waveOrigCnt[3] = {};
uintptr_t g_waveGamePtr[3] = {};     // the table the game had before ours (kept in the header at +8 too)
int      g_waveRank[3] = { 0, 1, 2 }; // band -> 0 big swell, 1 medium, 2 small (by its level-12 length)
float    g_waveHeightMul[3] = { 1.0f, 1.0f, 1.0f }, g_waveLengthMul[3] = { 1.0f, 1.0f, 1.0f };   // by rank
bool     g_waveKeepSharp = true, g_waveDumped = false;
float    g_waveSteep = 1.0f;                 // height x sqrt(s), length / sqrt(s): steepness = height / length
float    g_waveShared[kWaveLevelSize / 4] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };   // band 0 shared values (not 1, 2)

const float* waveOrig(int b) { return reinterpret_cast<const float*>(g_waveBlock[b] + 64); }
float* waveLevels(int b) { return reinterpret_cast<float*>(g_waveBlock[b] + kWaveHdr); }

void fillWaveBand(int b) {
    const int cnt = g_waveOrigCnt[b];
    if (!g_waveBlock[b] || cnt < 2) return;
    const float* src = waveOrig(b);
    float* dst = waveLevels(b);
    const float* last = src + (size_t)(cnt - 1) * kWaveNf;
    const float* prev = src + (size_t)(cnt - 2) * kWaveNf;
    const int rank = g_waveRank[b];
    for (int L = 0; L <= kSeaMax; ++L)
        for (size_t f = 0; f < kWaveNf; ++f) {
            float v;
            if (L < cnt) v = src[(size_t)L * kWaveNf + f];
            else {
                const float slope = last[f] - prev[f];
                const bool grow = slope > 0.0f && last[f] == last[f] && !(f == 2 && rank > 0 && g_waveKeepSharp);
                v = grow ? last[f] + slope * (float)(L - (cnt - 1)) : last[f];
            }
            if (f == 1) v *= g_waveHeightMul[rank] * std::sqrt(g_waveSteep);
            else if (f == 2) v *= g_waveLengthMul[rank] / std::sqrt(g_waveSteep);
            else if (b == 0) v *= g_waveShared[f];   // only band 0's copy of the shared values is read
            dst[(size_t)L * kWaveNf + f] = v;
        }
}

void dumpWaveTables() {
    if (g_waveDumped) return;
    g_waveDumped = true;
    static const char* kRank[3] = { "big swell", "medium", "small" };
    for (int b = 0; b < 3; ++b) {
        if (!g_waveBlock[b]) continue;
        shades::engine::scene_log::event("WAVES", "band %d = %s waves, %d game levels (value 1 = height, 2 = length)", b, kRank[g_waveRank[b]], g_waveOrigCnt[b]);
        for (int L = 0; L < g_waveOrigCnt[b]; ++L) {
            const float* e = waveOrig(b) + (size_t)L * kWaveNf;
            char line[320];
            int n = std::snprintf(line, sizeof(line), "  b%d L%02d:", b, L);
            for (size_t f = 0; f < kWaveNf && n < (int)sizeof(line) - 12; ++f) n += std::snprintf(line + n, sizeof(line) - (size_t)n, " %.3g", e[f]);
            shades::engine::scene_log::event("WAVES", "%s", line);
        }
    }
}

// Puts our tables in for all 3 ocean bands (or re-adopts ours after a menu reload). True when all 3 are ours.
bool installWaveTables() {
    int ok = 0;
    bool fresh = false;
    for (int b = 0; b < 3; ++b) {
        const uintptr_t ent = g_rage.base + rva::kWaveLevelTable + (uintptr_t)b * 16;
        uintptr_t ptr = 0; uint16_t cnt = 0;
        if (!safeRead<uintptr_t>(ent, ptr) || !safeRead<uint16_t>(ent + 8, cnt) || !ptr) continue;
        if (g_waveBlock[b] && ptr == reinterpret_cast<uintptr_t>(g_waveBlock[b]) + kWaveHdr) { ++ok; continue; }
        if (cnt >= kSeaMax + 1) {
            // a block from before a menu reload: adopt it if the header is ours
            uint32_t magic = 0, oc = 0;
            const uintptr_t blk = ptr - kWaveHdr;
            if (safeRead<uint32_t>(blk, magic) && magic == kWaveMagic && safeRead<uint32_t>(blk + 4, oc) && oc >= 2 && oc <= kWaveOrigMax) {
                g_waveBlock[b] = reinterpret_cast<uint8_t*>(blk);
                g_waveOrigCnt[b] = (int)oc;
                safeRead<uintptr_t>(blk + 8, g_waveGamePtr[b]);
                fresh = true;
                ++ok;
                continue;
            }
            // the first override version's table (no header): its levels 0..12 are the game's own, copied as they were
            cnt = 13;
        }
        if (cnt < 2 || cnt > kWaveOrigMax) continue;
        if (!g_waveBlock[b]) {
            g_waveBlock[b] = static_cast<uint8_t*>(VirtualAlloc(nullptr, kWaveHdr + (kSeaMax + 1) * kWaveLevelSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
            if (!g_waveBlock[b]) continue;
        }
        if (!safeReadBytes(ptr, g_waveBlock[b] + 64, (size_t)cnt * kWaveLevelSize)) continue;   // the game's levels (fresh copy)
        const uint32_t hdr[2] = { kWaveMagic, (uint32_t)cnt };
        std::memcpy(g_waveBlock[b], hdr, sizeof(hdr));
        std::memcpy(g_waveBlock[b] + 8, &ptr, sizeof(ptr));
        g_waveGamePtr[b] = ptr;
        g_waveOrigCnt[b] = cnt;
        fresh = true;
        ++ok;
    }
    if (fresh) {
        // rank the bands by their length at the game's top level: longest = big swell
        float len[3] = {};
        for (int b = 0; b < 3; ++b) if (g_waveBlock[b] && g_waveOrigCnt[b] >= 1) len[b] = waveOrig(b)[(size_t)(g_waveOrigCnt[b] - 1) * kWaveNf + 2];
        for (int b = 0; b < 3; ++b) { int r = 0; for (int c = 0; c < 3; ++c) if (len[c] > len[b] || (len[c] == len[b] && c < b)) ++r; g_waveRank[b] = r; }
        dumpWaveTables();
    }
    for (int b = 0; b < 3; ++b) {
        if (!g_waveBlock[b] || !g_waveOrigCnt[b]) continue;
        fillWaveBand(b);
        const uintptr_t ent = g_rage.base + rva::kWaveLevelTable + (uintptr_t)b * 16;
        uintptr_t ptr = 0;
        const uintptr_t mine = reinterpret_cast<uintptr_t>(g_waveBlock[b]) + kWaveHdr;
        if (safeRead<uintptr_t>(ent, ptr) && ptr != mine) {
            // pointer first, then the count: the reader loads the count before the pointer
            if (safeWrite<uintptr_t>(ent, mine)) safeWrite<uint16_t>(ent + 8, (uint16_t)(kSeaMax + 1));
        }
    }
    return ok == 3;
}

struct CodePatch { uintptr_t rva; uint8_t orig[4]; uint8_t mine[4]; size_t len; };
CodePatch g_seaPatches[] = {
    { rva::kSeaSetterRange, { 0x83, 0xF8, 0x0D }, { 0x83, 0xF8, (uint8_t)(kSeaMax + 1) }, 3 },
    { rva::kSeaImplRange,   { 0x83, 0xF9, 0x0C }, { 0x83, 0xF9, (uint8_t)kSeaMax }, 3 },
    { rva::kSeaReaderCap,   { 0xC5, 0xF2, 0x5D, 0xC8 }, { 0xC5, 0xF8, 0x28, 0xC8 }, 4 },   // vmovaps xmm1, xmm0
};

bool patchSeaLimits() {
    if (g_seaPatched) return true;
    if (g_seaPatchFailed) return false;
    for (const CodePatch& c : g_seaPatches) {
        uint8_t cur[4] = {};
        if (!safeReadBytes(g_rage.base + c.rva, cur, c.len) ||
            (std::memcmp(cur, c.orig, c.len) != 0 && std::memcmp(cur, c.mine, c.len) != 0)) {
            g_seaPatchFailed = true;
            shades::engine::scene_log::event("WATER", "sea state override: code at GAME+0x%llX is not what this build expects - limit stays 12",
                                             (unsigned long long)c.rva);
            return false;
        }
    }
    for (const CodePatch& c : g_seaPatches) patchBytes(g_rage.base + c.rva, c.mine, c.len);
    g_seaPatched = true;
    shades::engine::scene_log::event("WATER", "sea state override on: limit 12 -> %d (3 code caps lifted)", kSeaMax);
    return true;
}
} // namespace

bool setWaterSeaState(int seaState) {
    if (!ensureInit()) return false;
    if (seaState < -1) seaState = -1;
    if (seaState > kSeaMax) seaState = kSeaMax;
    if (seaState > 12) {
        static bool loggedBands = false;
        const bool bands = installWaveTables();
        if (!bands || !patchSeaLimits()) seaState = 12;
        else if (!loggedBands) { loggedBands = true; shades::engine::scene_log::event("WATER", "wave level tables extended to %d levels (3 ocean bands)", kSeaMax + 1); }
    }
    return sehCallU32(fnAddr(rva::kSetWaterSeaState), static_cast<uint32_t>(seaState));
}

int readAllVehicleModItems(std::vector<uint32_t>& hashes, std::vector<uint8_t>& records, size_t recBytes) {
    hashes.clear(); records.clear();
    if (!ensureInit() || recBytes < 0x24) return -1;
    uintptr_t db = 0, recBase = 0, offs = 0;
    uint32_t count = 0;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kModItemDb, db) || !db) return -1;
    if (!safeRead<uintptr_t>(g_rage.base + rva::kModItemRecBase, recBase) || !recBase) return -1;
    if (!safeRead<uint32_t>(db + 0x14, count) || !safeRead<uintptr_t>(db + 0x18, offs) || !offs || !count || count > 400000) return -1;
    std::vector<uint32_t> o(count);
    if (!safeReadBytes(offs, o.data(), (size_t)count * 4)) return -1;
    std::vector<uint8_t> buf(recBytes);
    records.reserve((size_t)count * recBytes);
    for (uint32_t off : o) {
        if (!off || !safeReadBytes(recBase + off, buf.data(), recBytes)) continue;
        uint32_t h = 0;
        std::memcpy(&h, buf.data() + 0x20, 4);
        if (!h || buf[0x19] != 1) continue;
        hashes.push_back(h);
        records.insert(records.end(), buf.begin(), buf.end());
    }
    return (int)hashes.size();
}

bool setOceanWaveShape(const float heightMul[3], const float lengthMul[3], bool keepSmallSharp) {
    if (!ensureInit()) return false;
    bool changed = keepSmallSharp != g_waveKeepSharp;
    for (int r = 0; r < 3; ++r) {
        const float h = std::isfinite(heightMul[r]) ? std::clamp(heightMul[r], 0.0f, 20.0f) : 1.0f;
        const float l = std::isfinite(lengthMul[r]) ? std::clamp(lengthMul[r], 0.1f, 10.0f) : 1.0f;
        changed |= h != g_waveHeightMul[r] || l != g_waveLengthMul[r];
        g_waveHeightMul[r] = h; g_waveLengthMul[r] = l;
    }
    g_waveKeepSharp = keepSmallSharp;
    const bool ok = installWaveTables();
    if (changed)
        shades::engine::scene_log::event("WAVES", "wave shape: height big %.2f / medium %.2f / small %.2f, length %.2f / %.2f / %.2f, small kept sharp %d -> %s",
                                         g_waveHeightMul[0], g_waveHeightMul[1], g_waveHeightMul[2], g_waveLengthMul[0], g_waveLengthMul[1],
                                         g_waveLengthMul[2], keepSmallSharp ? 1 : 0, ok ? "written to the game's wave tables" : "wave tables not reachable");
    return ok;
}

namespace {
// ---- near block: data the game's own instructions read after we point them at it (RIP-relative, +-2 GB) ----
uint8_t* g_nearBlock = nullptr;
uint8_t* nearBlock() {
    if (g_nearBlock || !g_rage.base) return g_nearBlock;
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    uintptr_t a = (g_rage.base & ~(gran - 1)) - gran;
    for (int i = 0; i < 20000 && a > gran && g_rage.base - a < 0x60000000ull; ++i, a -= gran) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<void*>(a), &mbi, sizeof(mbi))) continue;
        if (mbi.State != MEM_FREE) { a = (reinterpret_cast<uintptr_t>(mbi.AllocationBase) & ~(gran - 1)); continue; }
        void* p = VirtualAlloc(reinterpret_cast<void*>(a), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (p) { g_nearBlock = static_cast<uint8_t*>(p); break; }
    }
    shades::engine::scene_log::event("WAVES", "near data block %s (%p)", g_nearBlock ? "ready" : "NOT FOUND", g_nearBlock);
    return g_nearBlock;
}
// Swaps one aligned dword of game code in a single write, so a game thread never runs half an edit.
bool patchCodeDword(uintptr_t addr, uint32_t value) {
    if ((addr & 3) != 0) return false;
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(addr), 4, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
    InterlockedExchange(reinterpret_cast<volatile LONG*>(addr), static_cast<LONG>(value));
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), 4, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(addr), 4);
    return true;
}
constexpr size_t kNearAtan2Slot = 0x00, kNearFetch = 0x10;

// ---- wave direction: the game's atan2(wind) call goes through our slot to this ----
volatile int   g_dirMode = 0;            // 0 game, 1 fixed, 2 wind + offset, 3 spin
volatile float g_dirAngle = 0.0f, g_dirSpin = 0.0f, g_dirLast = 0.0f;
volatile bool  g_dirInstant = true;
ULONGLONG      g_dirSpinStart = 0;
bool           g_dirHooked = false, g_dirFailed = false;
uintptr_t      g_dirOrigPtr = 0;
constexpr float kPi = 3.14159265358979f, kTwoPi = 6.28318530717959f;
float wrapPi(float a) { a = std::fmod(a + kPi, kTwoPi); if (a < 0) a += kTwoPi; return a - kPi; }

float waveAtan2Hook(float y, float x) {
    const float game = std::atan2(y, x);
    const int mode = g_dirMode;
    if (mode <= 0) return game;
    float a = g_dirAngle;
    if (mode == 2) a = game + g_dirAngle;
    else if (mode == 3) a = g_dirAngle + g_dirSpin * (float)(GetTickCount64() - g_dirSpinStart) * 0.001f;
    a = wrapPi(a);
    g_dirLast = a;
    return a;
}

// both readers of the wind angle for the sea: the wave update and the sea params reader (0x84A0A0)
const uintptr_t kDirSites[2] = { rva::kWaveAtan2Call, rva::kSeaParamsAtan2Call };
int32_t g_dirOrigDisps[2] = {};
bool    g_dirSiteOn[2] = {};

bool installDirHook() {
    if (g_dirHooked) return true;
    if (g_dirFailed || !g_rage.base) return false;
    bool valid[2] = {};
    for (int i = 0; i < 2; ++i) {
        const uintptr_t site = g_rage.base + kDirSites[i];
        uint8_t cur[6] = {};
        if (!safeReadBytes(site, cur, 6) || cur[0] != 0xFF || cur[1] != 0x15) continue;
        std::memcpy(&g_dirOrigDisps[i], cur + 2, 4);
        valid[i] = site + 6 + (intptr_t)g_dirOrigDisps[i] == g_rage.base + rva::kWaveAtan2Ptr;
    }
    uint8_t* nb = valid[0] ? nearBlock() : nullptr;
    if (!nb) {
        g_dirFailed = true;
        shades::engine::scene_log::event("WAVES", "wave direction: code at GAME+0x%llX is not what this build expects - no direction override",
                                         (unsigned long long)rva::kWaveAtan2Call);
        return false;
    }
    safeRead<uintptr_t>(g_rage.base + rva::kWaveAtan2Ptr, g_dirOrigPtr);
    *reinterpret_cast<void**>(nb + kNearAtan2Slot) = reinterpret_cast<void*>(&waveAtan2Hook);
    int on = 0;
    for (int i = 0; i < 2; ++i) {
        if (!valid[i]) continue;
        const uintptr_t site = g_rage.base + kDirSites[i];
        const intptr_t nd = reinterpret_cast<intptr_t>(nb + kNearAtan2Slot) - (intptr_t)(site + 6);
        if (nd == (int32_t)nd && patchCodeDword(site + 2, (uint32_t)(int32_t)nd)) { g_dirSiteOn[i] = true; ++on; }
    }
    if (!g_dirSiteOn[0]) {
        g_dirFailed = true;
        shades::engine::scene_log::event("WAVES", "wave direction: could not point the call at the menu");
        return false;
    }
    g_dirHooked = true;
    shades::engine::scene_log::event("WAVES", "wave direction hook on: %d of 2 wind angle calls now ask the menu", on);
    return true;
}
void removeDirHook() {
    if (!g_dirHooked) return;
    g_dirMode = 0;
    // the slot goes back to the real atan2 first, so a call already on its way never lands in an unloaded menu
    if (g_nearBlock && g_dirOrigPtr) *reinterpret_cast<uintptr_t*>(g_nearBlock + kNearAtan2Slot) = g_dirOrigPtr;
    for (int i = 0; i < 2; ++i)
        if (g_dirSiteOn[i]) { patchCodeDword(g_rage.base + kDirSites[i] + 2, (uint32_t)g_dirOrigDisps[i]); g_dirSiteOn[i] = false; }
    g_dirHooked = false;
}

// ---- turbulence: the fetch (km of open water the wind has blown over) the wave spectrum is built from ----
bool g_fetchOn = false, g_fetchFailed = false;
int32_t g_fetchOrigDisp = 0;
bool setFetch(float km) {
    if (!g_rage.base) return false;
    if (km <= 0.0f) {
        if (!g_fetchOn) return true;
        const uint8_t jne = 0x75;
        patchBytes(g_rage.base + rva::kFetchOverrideJne, &jne, 1);
        patchCodeDword(g_rage.base + rva::kFetchOverrideLoad + 4, (uint32_t)g_fetchOrigDisp);
        g_fetchOn = false;
        shades::engine::scene_log::event("WAVES", "turbulence back to the game's own fetch");
        return true;
    }
    if (g_fetchFailed) return false;
    uint8_t* nb = nearBlock();
    if (!nb) return false;
    *reinterpret_cast<volatile float*>(nb + kNearFetch) = km;
    if (g_fetchOn) return true;
    uint8_t j[2] = {}, ld[8] = {};
    const uintptr_t jAt = g_rage.base + rva::kFetchOverrideJne, ldAt = g_rage.base + rva::kFetchOverrideLoad;
    int32_t disp = 0;
    bool ok = safeReadBytes(jAt, j, 2) && safeReadBytes(ldAt, ld, 8) && j[0] == 0x75 && j[1] == 0x06 &&
              ld[0] == 0xC5 && ld[1] == 0xFA && ld[2] == 0x10 && ld[3] == 0x05;
    if (ok) { std::memcpy(&disp, ld + 4, 4); ok = ldAt + 8 + (intptr_t)disp == g_rage.base + rva::kFetchConst100; }
    const intptr_t nd = reinterpret_cast<intptr_t>(nb + kNearFetch) - (intptr_t)(ldAt + 8);
    if (!ok || nd != (int32_t)nd) {
        g_fetchFailed = true;
        shades::engine::scene_log::event("WAVES", "turbulence: fetch code at GAME+0x%llX is not what this build expects", (unsigned long long)rva::kFetchOverrideJne);
        return false;
    }
    g_fetchOrigDisp = disp;
    // the load first (it only runs on the override path), then the branch that makes every read take it
    if (!patchCodeDword(ldAt + 4, (uint32_t)(int32_t)nd)) { g_fetchFailed = true; return false; }
    const uint8_t jmp = 0xEB;
    patchBytes(jAt, &jmp, 1);
    g_fetchOn = true;
    shades::engine::scene_log::event("WAVES", "turbulence on: wave fetch forced to %.1f km", km);
    return true;
}
} // namespace

namespace {
// Every wave multiplier back to 1. With the 12 cap in place the game gets its own tables back (count first, then the
// pointer: a reader that sees the new count with our pointer still has all 59 levels). Past 12 ours stay, refilled.
int resetWaveTables() {
    for (int r = 0; r < 3; ++r) { g_waveHeightMul[r] = 1.0f; g_waveLengthMul[r] = 1.0f; }
    for (float& m : g_waveShared) m = 1.0f;
    g_waveSteep = 1.0f;
    g_waveKeepSharp = true;
    int back = 0;
    for (int b = 0; b < 3; ++b) {
        if (!g_waveBlock[b] || !g_waveOrigCnt[b]) continue;
        fillWaveBand(b);
        if (g_seaPatched || !g_waveGamePtr[b]) continue;
        const uintptr_t ent = g_rage.base + rva::kWaveLevelTable + (uintptr_t)b * 16;
        uintptr_t ptr = 0;
        if (!safeRead<uintptr_t>(ent, ptr) || ptr != reinterpret_cast<uintptr_t>(g_waveBlock[b]) + kWaveHdr) continue;
        // only if the game's old table still holds the levels we copied from it
        std::vector<uint8_t> chk((size_t)g_waveOrigCnt[b] * kWaveLevelSize);
        if (!safeReadBytes(g_waveGamePtr[b], chk.data(), chk.size()) || std::memcmp(chk.data(), g_waveBlock[b] + 64, chk.size()) != 0) continue;
        safeWrite<uint16_t>(ent + 8, (uint16_t)g_waveOrigCnt[b]);
        safeWrite<uintptr_t>(ent, g_waveGamePtr[b]);
        ++back;
    }
    return back;
}
} // namespace

void resetOceanWaveTuning() {
    if (!g_rage.base) return;
    resetWaveTables();
}

bool resetOceanToGame() {
    if (!ensureInit()) return false;
    sehCallU32(fnAddr(rva::kSetWaterSeaState), static_cast<uint32_t>(-1));   // the game's own sea state
    restoreSeaStateLimits();                                                // the 12 cap back
    removeDirHook();
    setFetch(0.0f);
    const int back = resetWaveTables();
    shades::engine::scene_log::event("WAVES", "hard reset: sea state default, 12 cap back, direction + turbulence code back, %d of 3 game wave tables back", back);
    return true;
}

bool setOceanWaveExtras(float steepness, float speed, const float shared[15]) {
    if (!ensureInit()) return false;
    const float st = std::isfinite(steepness) ? std::clamp(steepness, 0.1f, 8.0f) : 1.0f;
    bool changed = st != g_waveSteep;
    g_waveSteep = st;
    for (int f = 0; f < 15; ++f) {
        float m = (f == 1 || f == 2) ? 1.0f : (shared && std::isfinite(shared[f]) ? std::clamp(shared[f], 0.0f, 20.0f) : 1.0f);
        if (f == 3) m *= std::isfinite(speed) ? std::clamp(speed, 0.0f, 20.0f) : 1.0f;
        changed |= m != g_waveShared[f];
        g_waveShared[f] = m;
    }
    const bool ok = installWaveTables();
    if (changed)
        shades::engine::scene_log::event("WAVES", "wave extras: steepness %.2f, value 3 (speed test) x%.2f, value 0 (wind) x%.2f -> %s", st,
                                         g_waveShared[3], g_waveShared[0], ok ? "written" : "wave tables not reachable");
    return ok;
}

bool setOceanWaveDirection(int mode, float degrees, float spinDegPerSec, bool instant) {
    if (!ensureInit()) return false;
    if (mode <= 0) { g_dirMode = 0; return true; }
    if (!installDirHook()) return false;
    const int oldMode = g_dirMode;
    g_dirAngle = degrees * (kPi / 180.0f);
    g_dirSpin = spinDegPerSec * (kPi / 180.0f);
    g_dirInstant = instant;
    if (mode == 3 && oldMode != 3) g_dirSpinStart = GetTickCount64();
    g_dirMode = std::clamp(mode, 1, 3);
    return true;
}

void tickOceanWaves() {
    if (!g_rage.base || !g_dirHooked || g_dirMode <= 0 || !g_dirInstant) return;
    // the game eases its direction towards the target over ~10 s; "instant" sets last frame's angle to the target
    const float last = g_dirLast;
    safeWrite<float>(g_rage.base + rva::kWavePrevAngle, last);
}

bool setOceanTurbulence(float fetchKm) {
    if (!ensureInit()) return false;
    return setFetch(fetchKm);
}

void restoreOceanWaveHooks() {
    if (!g_rage.base) return;
    removeDirHook();
    setFetch(0.0f);
}

// ---- skeleton (Bone Scaler) ----
// GET_WORLD_POSITION_OF_ENTITY_BONE (0x5DAAD60 -> 0x4FB4F10): entity vtable +0xA8 = its skeleton; skel+0x1D4 bone
// count, skel+0x1D8 stored transforms (N), skel+0 pose block, skel+8 parent (world) matrix. Pose block:
// +0x30 first array [N] x 0x30, then a second array [N] x 0x30 (the one the native reads), then u16 bone -> slot.
// A transform is 0x30 bytes: rotation quaternion, position, third vector (scale, to be confirmed in game).
namespace {
uintptr_t sehVirtual0(void* obj, size_t off) {
    __try {
        const uintptr_t vt = *reinterpret_cast<uintptr_t*>(obj);
        if (vt < g_rage.base || vt >= g_rage.base + g_rage.size) return 0;
        const uintptr_t fn = *reinterpret_cast<uintptr_t*>(vt + off);
        if (fn < g_rage.base || fn >= g_rage.base + g_rage.size) return 0;
        return reinterpret_cast<uintptr_t (*)(void*)>(fn)(obj);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
} // namespace

bool getPedSkeleton(void* ped, PedSkeleton& out) {
    out = PedSkeleton{};
    if (!ensureInit() || !isValidPtr(ped)) return false;
    const uintptr_t skel = sehVirtual0(ped, 0xA8);
    if (!skel) return false;
    uintptr_t block = 0, parent = 0;
    int bones = 0, slots = 0;
    if (!safeRead<uintptr_t>(skel, block) || !safeRead<uintptr_t>(skel + 8, parent) || !safeRead<int>(skel + 0x1D4, bones) ||
        !safeRead<int>(skel + 0x1D8, slots) || !block || bones <= 0 || bones > 4096 || slots <= 0 || slots > 4096)
        return false;
    out.skel = skel; out.block = block; out.parent = parent; out.bones = bones; out.slots = slots;
    return true;
}

int pedBoneSlot(const PedSkeleton& sk, int bone) {
    if (!sk.block || bone < 0 || bone >= sk.bones) return -1;
    int16_t slot = -1;
    if (!safeRead<int16_t>(sk.block + 0x30 + (uintptr_t)sk.slots * 0x60 + (uintptr_t)bone * 2, slot)) return -1;
    return (slot >= 0 && slot < sk.slots) ? slot : -1;
}

uintptr_t pedBoneEntry(const PedSkeleton& sk, int slot, bool second) {
    if (!sk.block || slot < 0 || slot >= sk.slots) return 0;
    // local pose [N] at +0, one root entry, object pose [N] after it (BuildBonePose GAME+0x4DA5740)
    return sk.block + (second ? 0x30 + (uintptr_t)sk.slots * 0x30 : 0) + (uintptr_t)slot * 0x30;
}

uintptr_t gameBase() { return g_rage.base; }
size_t gameSize() { return g_rage.size; }

void restoreSeaStateLimits() {
    if (!g_seaPatched || !g_rage.base) return;
    for (const CodePatch& c : g_seaPatches) patchBytes(g_rage.base + c.rva, c.orig, c.len);
    g_seaPatched = false;
}

bool setPedDensityMult(float mult) {
    if (!ensureInit()) return false;
    if (mult < 0.0f) mult = 0.0f;
    if (mult > 4.0f) mult = 4.0f;
    bool ok = true;
    ok &= safeWrite<float>(g_rage.base + rva::kPedDensity1, mult);
    ok &= safeWrite<float>(g_rage.base + rva::kPedDensity2, mult);
    ok &= safeWrite<float>(g_rage.base + rva::kPedDensity3, mult);
    ok &= safeWrite<float>(g_rage.base + rva::kPedDensity4, mult);
    ok &= safeWrite<float>(g_rage.base + rva::kPedDensity5, mult);
    ok &= safeWrite<float>(g_rage.base + rva::kPedDensity6, mult);
    return ok;
}

bool setVehDensityMult(float mult) {
    if (!ensureInit()) return false;
    if (mult < 0.0f) mult = 0.0f;
    if (mult > 4.0f) mult = 4.0f;
    bool ok = true;
    ok &= safeWrite<float>(g_rage.base + rva::kVehDensity1, mult);
    ok &= safeWrite<float>(g_rage.base + rva::kVehDensity2, mult);
    return ok;
}

bool setCamFovDeg(float fovDeg) {
    if (!ensureInit()) return false;
    if (fovDeg < 20.0f) fovDeg = 20.0f;
    if (fovDeg > 115.0f) fovDeg = 115.0f;
    return safeWrite<float>(g_rage.base + rva::kCamFovDeg, fovDeg);
}

float getCamFovDeg() {
    if (!ensureInit()) return 50.0f;
    float v = 50.0f;
    safeRead<float>(g_rage.base + rva::kCamFovDeg, v);
    return v;
}

bool overrideLodScaleThisFrame(float scale) {
    if (!ensureInit()) return false;
    if (scale < 0.25f) scale = 0.25f;
    if (scale > 5.0f)  scale = 5.0f;
    return sehCallFloat(fnAddr(rva::kOverrideLodScale), scale);
}

bool setThermalFxFlag(bool enabled) {
    if (!ensureInit()) return false;
    return safeWrite<uint8_t>(g_rage.base + rva::kThermalFxFlag, enabled ? 1u : 0u);
}

bool setNightVisionFxFlag(bool enabled) {
    if (!ensureInit()) return false;
    return safeWrite<uint8_t>(g_rage.base + rva::kNightVisionFxFlag, enabled ? 1u : 0u);
}

bool requestScriptStreamByHash(uint32_t scriptHash, uint32_t& ioReqHandle, uint32_t& outStrObjIdx) {
    outStrObjIdx = 0x0FFFFFFFu;
    if (!ensureInit() || !scriptHash) return false;
    if (!sehLookupScriptStrObjIdx(g_rage.base, scriptHash, &outStrObjIdx)) return false;
    if (sehStreamHasObjectLoaded(fnAddr(rva::kStreamHasObjectLoaded), outStrObjIdx)) {
        return true;
    }
    return sehStrRequestSet(fnAddr(rva::kStrRequestSet), &ioReqHandle, outStrObjIdx, 0x28u);
}

bool isScriptStreamLoaded(uint32_t strObjIdx) {
    if (!ensureInit() || strObjIdx == 0x0FFFFFFFu) return false;
    return sehStreamHasObjectLoaded(fnAddr(rva::kStreamHasObjectLoaded), strObjIdx);
}

void releaseScriptStreamHandle(uint32_t& ioReqHandle) {
    if (!ensureInit() || ioReqHandle == 0x0FFFFFFFu) return;
    sehStrRequestSet(fnAddr(rva::kStrRequestSet), &ioReqHandle, 0x0FFFFFFFu, 0u);
    ioReqHandle = 0x0FFFFFFFu;
}

uint32_t startScriptByHash(uint32_t scriptHash) {
    if (!ensureInit()) return 0u;
    return sehStartScript(fnAddr(rva::kStartScriptByHash), scriptHash);
}

bool terminateScriptThread(uint32_t threadId) {
    if (!ensureInit() || !threadId) return false;
    return sehCallU32(fnAddr(rva::kTerminateScriptThread), threadId);
}

int scriptProgramState(uint32_t scriptHash) {
    if (!ensureInit() || !scriptHash) return -1;
    // the lookup above is copied from 0x29DE990: only trust it on the build it was read from
    static const uint8_t kSig[] = { 0x56, 0x48, 0x83, 0xEC, 0x20, 0x4C, 0x8B, 0x05 };
    if (std::memcmp(reinterpret_cast<const void*>(g_rage.base + rva::kStartScriptByHash), kSig, sizeof(kSig)) != 0) return -2;
    return sehScriptProgramState(g_rage.base, fnAddr(0x04DA24A0), scriptHash);
}

uint32_t getActiveMissionHash() {
    if (!ensureInit()) return 0u;
    return sehGetActiveMission(fnAddr(rva::kGetActiveMissionHash));
}

bool dispatchUiScriptEvent(uint32_t channelHash, uint32_t eventTypeHash, uint32_t paramHash) {
    if (!ensureInit()) return false;
    return sehDispatchUiEvent(
        g_rage.base + rva::kUiScriptEventMgr,
        fnAddr(rva::kDispatchUiScriptEvent),
        channelHash, eventTypeHash, paramHash);
}

// ---- Vehicle Customs v2 ----

bool vehicleRepairSilent(void* veh) {
    if (!ensureInit()) return false;
    return sehCallVoidPtr(fnAddr(rva::kVehicleRepairSilent), veh);
}

bool vehClearExclusiveDrivers(void* veh) {
    if (!ensureInit()) return false;
    return sehClearExclDrivers(fnAddr(rva::kGetVehSeatMgr), fnAddr(rva::kVehClearExclDrivers), getEntityId(veh));
}

bool vehSetDoorsLockedDirect(void* veh, uint32_t lockState) {
    if (!ensureInit()) return false;
    return sehCallPtrU32(fnAddr(rva::kVehSetDoorsLockedDirect), veh, lockState);
}

bool vehSetPrimaryRgb(void* veh, uint8_t r, uint8_t g, uint8_t b) {
    if (!ensureInit()) return false;
    return sehSetVehShaderRgb(fnAddr(rva::kGetVehShaderEffect), fnAddr(rva::kCommitVehColor), veh, 0x154, r, g, b);
}

bool vehSetSecondaryRgb(void* veh, uint8_t r, uint8_t g, uint8_t b) {
    if (!ensureInit()) return false;
    return sehSetVehShaderRgb(fnAddr(rva::kGetVehShaderEffect), fnAddr(rva::kCommitVehColor), veh, 0x134, r, g, b);
}

bool vehSetNeonRgb(void* veh, uint8_t r, uint8_t g, uint8_t b) {
    if (!ensureInit()) return false;
    return sehSetVehShaderRgb(fnAddr(rva::kGetVehShaderEffect), fnAddr(rva::kCommitVehColor), veh, 0x124, r, g, b);
}

bool vehSetNeonChannels(ShviGuid vehGuid, bool left, bool right, bool front, bool back) {
    if (!ensureInit()) return false;
    return sehSetVehNeonChannels(fnAddr(rva::kVehSetNeonChannels), vehGuid, left, right, front, back);
}

bool vehSetLiveryByte(ShviGuid vehGuid, int liveryIdx) {
    if (!ensureInit()) return false;
    return sehCallGuidU32(fnAddr(rva::kVehSetLiveryByte), vehGuid, static_cast<uint32_t>(liveryIdx));
}

bool vehSetGripMult(ShviGuid vehGuid, float mult) {
    if (!ensureInit()) return false;
    return sehCallGuidFloat(fnAddr(rva::kVehSetGripMult), vehGuid, mult);
}

bool vehSetGravityEnabled(ShviGuid vehGuid, bool enabled) {
    if (!ensureInit()) return false;
    return sehCallGuidBool(fnAddr(rva::kVehSetGravityEnabled), vehGuid, enabled);
}

bool vehRefillAllFuel(void* veh) {
    if (!ensureInit()) return false;
    return sehRefillVehFuel(
        fnAddr(rva::kGetVehFuelComp),
        fnAddr(rva::kVehSetAllFuelTanks),
        fnAddr(rva::kVehRefillFuelTank),
        getEntityId(veh));
}

bool vehDisableTracker(void* veh) {
    if (!ensureInit()) return false;
    return sehDisableVehTracker(fnAddr(rva::kGetVehTrackerComp), getEntityId(veh));
}

bool vehAddModItem(ShviGuid vehGuid, uint32_t itemHash) {
    if (!ensureInit()) return false;
    return sehCallGuidU32(fnAddr(rva::kVehAddModItemNative), vehGuid, itemHash);
}

bool vehRemoveModItem(ShviGuid vehGuid, uint32_t itemHash) {
    if (!ensureInit()) return false;
    return sehCallGuidU32(fnAddr(rva::kVehRemoveModItemNative), vehGuid, itemHash);
}

} // namespace shades::engine::rage
