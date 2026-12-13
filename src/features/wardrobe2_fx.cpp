// Wardrobe 2 - see wardrobe2_fx.h. Ported 2026-12-12 from Kerosene 0.11.0-alpha wardrobe.cpp / metaped.cpp (MIT).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/wardrobe2_fx.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
using shvi::Ped;

namespace shades::features::wardrobe2 {

std::vector<std::string> g_catLabels = { "-" };
std::vector<std::string> g_itemLabels = { "-" };

namespace {
struct CatCategory { const char* name; int group; const char* male; const char* female; };
struct CatItem { uint32_t id; uint16_t cat; uint16_t name, variant; uint8_t gender, flags; uint16_t parts; };
struct ExtraItem { uint32_t item, pack; int16_t cat; uint16_t name, variant; uint8_t gender, kind; };
enum : uint8_t { kExtraStory = 1, kExtraKit = 2, kExtraPhone = 3 };
enum : uint8_t { kFlagLocked = 1, kFlagAward = 2, kFlagUnsold = 4, kFlagStory = 8, kFlagNever = 16 };
#include "data/imported/wardrobe_catalog.inc"
constexpr int kCatCount = int(sizeof(kCats) / sizeof(kCats[0]));
constexpr int kItemCount = int(sizeof(kItems) / sizeof(kItems[0]));

// ---- game routines (build 1.0.2.1) -------------------------------------------------------------------------------
constexpr uint32_t kPeStamp = 0x6AF783D4u, kImageSize = 0x0B06D000u;
constexpr uint64_t kResolveRva = 0x0526E340, kMetaRva = 0x00FE83B0, kKeyRva = 0x01A67930, kResidentRva = 0x019E4DD0, kRequestRva = 0x007A0E80;
constexpr uint64_t kNewInvRva = 0x01AD8D40, kAttachRva = 0x01AD8A60, kFillRva = 0x02772770, kBuildRva = 0x027993D0, kBuiltRva = 0x0384FD20,
                   kCopy20Rva = 0x02FA9450, kFailedRva = 0x02799220, kCopy4Rva = 0x013B41F0, kNopRva = 0x00004380, kPedPoolRva = 0x0ABB6918;
constexpr uint32_t kModelInfoOff = 0x20, kGenderOff = 0x264, kGenderOther = 0xF6A70676u;
constexpr uint32_t kEcsOff = 0x9C, kCountOff = 0x160, kBlocksOff = 0x168, kEntrySize = 0x28, kCatOff = 0x54, kItemOff = 0x50,
                   kRecordOff = 0x08, kRecordScan = 0x20, kMaxComponents = 512;
constexpr uint64_t kWearNative = 0x33E80177B03DA5B6ull, kTakeOffNative = 0xD91AA37E72B91618ull;
// inventory natives
constexpr uint64_t kGetInventoryId = 0x5C09919CEC2DCB5Dull, kGuidFromItem = 0xE7A37576779202C1ull, kGetItem = 0x3B546F7668FF1710ull,
                   kGetChild = 0xD4C7C4BB3265B7A0ull, kEquip = 0x7AD89F2F8CBCEE1Dull, kPersChar = 0xE14D40F7F7B2B95Dull;
constexpr uint32_t kCharacterItem = 0x4F31C2D3u, kWardrobeItem = 0x350BCC77u, kWardrobeSlot = 0x3DABBFA7u;
constexpr uint32_t kMale = 0x28B9713Fu, kFemale = 0xF31883A7u, kLucia = 0xD058819Fu;

const uint8_t kResolveSig[] = { 0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8 };
const uint8_t kMetaSig[] = { 0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00 };
const uint8_t kKeySig[] = { 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x44, 0x89, 0xC0, 0x44, 0x89, 0xC5,
                            0x89, 0x11, 0x44, 0x89, 0x49, 0x04, 0x66, 0xC7, 0x41, 0x09 };
const uint8_t kResidentSig[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x8D, 0x7C, 0x24, 0x20, 0x48, 0x89, 0xF9, 0x48, 0x89, 0xF2, 0xE8 };
const uint8_t kRequestSig[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x4C, 0x89, 0xC8, 0x4C, 0x8B, 0x8C, 0x24, 0xB8, 0x00,
                                0x00, 0x00, 0x48, 0x89, 0xCF, 0x48, 0x8B, 0x8C, 0x24, 0xB0, 0x00, 0x00, 0x00 };
const uint8_t kNewInvSig[] = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE };
const uint8_t kAttachSig[] = { 0x41, 0xB0, 0x02, 0xE9, 0xA8, 0x03, 0x00, 0x00 };
const uint8_t kFillSig[] = { 0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0xA8 };
const uint8_t kBuildSig[] = { 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0x89, 0xCE };
const uint8_t kBuiltSig[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x44, 0x8B, 0x01, 0x49, 0x81, 0xF8, 0xFF, 0xFF, 0x01, 0x00,
                              0x0F, 0x84, 0xDA, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x15, 0xDB, 0x6B, 0x36, 0x07 };
const uint8_t kCopy20Sig[] = { 0x48, 0x85, 0xC9, 0x74, 0x0E, 0x8B, 0x02, 0x89, 0x01 };
const uint8_t kFailedSig[] = { 0x8B, 0x09, 0xE9, 0x99, 0x92, 0xFD, 0xFF };
const uint8_t kCopy4Sig[] = { 0x48, 0x85, 0xC9, 0x74, 0x04, 0x8B, 0x02, 0x89, 0x01, 0xC3 };
const uint8_t kNopSig[] = { 0xC3 };

struct Delegate { const void* ctx; uint64_t invoke, copy, destroy; };
static_assert(sizeof(Delegate) == 32, "the game copies a delegate as 32 bytes");
#pragma pack(push, 4)
struct BuiltCtx { uint32_t pedHandle, inv; uint8_t flag, pad[3]; uint32_t ref[2]; };
#pragma pack(pop)
static_assert(sizeof(BuiltCtx) == 0x14, "the completion's context is 0x14 bytes");
using ResolveFn = uint64_t(__fastcall*)(const void*);
using MetaFn = uint64_t(__fastcall*)(uint32_t);
using KeyFn = uint8_t*(__fastcall*)(uint8_t*, uint32_t, uint32_t, uint32_t);
using ResidentFn = uint8_t(__fastcall*)(const uint8_t*);
using RequestFn = void*(__fastcall*)(uint8_t*, const uint8_t*, uint32_t, const float*, const Delegate*, const Delegate*);
using NewInvFn = uint64_t(__fastcall*)(uint32_t*, uint8_t*, uint8_t);
using AttachFn = uint8_t(__fastcall*)(uint64_t, uint32_t);
using FillFn = uint64_t(__fastcall*)(uint32_t, uint64_t, const uint32_t*, uint64_t, uint64_t, uint32_t);
using BuildFn = uint8_t(__fastcall*)(uint32_t, uint8_t, const Delegate*, const Delegate*);

uint64_t g_base = 0;
int g_state = 0, g_dressOk = 0;
bool g_faulted = false;
const char* g_why = "";

// VirtualQuery is slow in this process (about 0.15 ms a call under the layer: 2026-12-12 PERF-SLOT log, the worn-pieces
// read asked ~1000 times and stalled the game 120-160 ms twice a second with the menu open). The answers are kept per
// memory region for 100 ms, so a read of many records in the same heap asks once per region. Script thread only.
struct RegionSeen { uint64_t lo = 0, hi = 0; bool ok = false; };
RegionSeen g_regions[16];
int g_regionNext = 0;
DWORD g_regionsAt = 0;
bool pageReadable(uint64_t q) {
    const DWORD now = GetTickCount();
    if (now - g_regionsAt > 100) { g_regionsAt = now; for (RegionSeen& r : g_regions) r = RegionSeen{}; }
    for (const RegionSeen& r : g_regions) if (q >= r.lo && q < r.hi) return r.ok;
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof mi)) return false;
    RegionSeen& r = g_regions[g_regionNext];
    g_regionNext = (g_regionNext + 1) % 16;
    r.lo = reinterpret_cast<uint64_t>(mi.BaseAddress);
    r.hi = r.lo + mi.RegionSize;
    r.ok = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && (mi.Protect & 0xEE);
    return r.ok;
}
bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!pageReadable(q)) return false;
    return true;
}
bool same(uint64_t rva, const uint8_t* sig, size_t n) { return readable(g_base + rva, n) && std::memcmp(reinterpret_cast<const void*>(g_base + rva), sig, n) == 0; }
bool check() {
    if (g_faulted) { g_why = "switched off after a fault this session (ShadesScene.log)"; return false; }
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = R::gameBase();
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !readable(g_base, 0x400)) { g_why = "game image not found"; return false; }
    std::memcpy(&pe, reinterpret_cast<const void*>(g_base + 0x3C), 4);
    if (pe < 0x40 || pe > 0x1000 || !readable(g_base + pe, 0x60)) { g_why = "game image unreadable"; return false; }
    std::memcpy(&stamp, reinterpret_cast<const void*>(g_base + pe + 8), 4);
    std::memcpy(&size, reinterpret_cast<const void*>(g_base + pe + 0x18 + 0x38), 4);
    if (stamp != kPeStamp || size != kImageSize) { g_why = "needs game build 1.0.2.1"; return false; }
    if (!same(kResolveRva, kResolveSig, sizeof kResolveSig) || !same(kMetaRva, kMetaSig, sizeof kMetaSig) || !same(kKeyRva, kKeySig, sizeof kKeySig) ||
        !same(kResidentRva, kResidentSig, sizeof kResidentSig) || !same(kRequestRva, kRequestSig, sizeof kRequestSig) ||
        !shviIsNativeAvailable(kWearNative) || !shviIsNativeAvailable(kTakeOffNative)) {
        g_why = "the game's clothing loader isn't where 1.0.2.1 has it";
        SL::event("WARDROBE2", "signature check failed: switched off");
        return false;
    }
    g_state = 1;
    return true;
}
bool canDress() {
    if (!check()) return false;
    if (!g_dressOk)
        g_dressOk = same(kNewInvRva, kNewInvSig, sizeof kNewInvSig) && same(kAttachRva, kAttachSig, sizeof kAttachSig) && same(kFillRva, kFillSig, sizeof kFillSig) &&
                            same(kBuildRva, kBuildSig, sizeof kBuildSig) && same(kBuiltRva, kBuiltSig, sizeof kBuiltSig) &&
                            same(kCopy20Rva, kCopy20Sig, sizeof kCopy20Sig) && same(kFailedRva, kFailedSig, sizeof kFailedSig) &&
                            same(kCopy4Rva, kCopy4Sig, sizeof kCopy4Sig) && same(kNopRva, kNopSig, sizeof kNopSig) && readable(g_base + kPedPoolRva, 8)
                        ? 1 : -1;
    if (g_dressOk < 0) SL::event("WARDROBE2", "the game's dressing routines aren't where 1.0.2.1 has them: Rebuild Look off");
    return g_dressOk > 0;
}

// ---- guarded calls (no C++ objects here: SEH) -------------------------------------------------------------------------
uint64_t guardedResolve(uint64_t a, uint64_t b) {
    alignas(16) uint64_t ref[2] = { a, b };
    __try {
        return reinterpret_cast<ResolveFn>(g_base + kResolveRva)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return 0;
    }
}
uint64_t guardedMeta(uint32_t ecs) {
    __try {
        return reinterpret_cast<MetaFn>(g_base + kMetaRva)(ecs);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return 0;
    }
}
int guardedKey(uint64_t ped, uint32_t item, uint8_t* key) {
    __try {
        if (!readable(ped + kModelInfoOff, 8)) return 0;
        const uint64_t mi = *reinterpret_cast<const uint64_t*>(ped + kModelInfoOff);
        if (!readable(mi + kGenderOff, 4)) return 0;
        const uint32_t h = *reinterpret_cast<const uint32_t*>(mi + kGenderOff);
        const uint32_t gender = h != 0 && h != kGenderOther ? 1u : 0u;
        reinterpret_cast<KeyFn>(g_base + kKeyRva)(key, item, gender, 0);
        key[10] = 0x0F;   // every LOD
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
int guardedResident(const uint8_t* key) {
    __try {
        return reinterpret_cast<ResidentFn>(g_base + kResidentRva)(key) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
int guardedRequest(const uint8_t* key) {
    alignas(16) uint8_t out[16] = {};
    alignas(16) float pos[4] = {};
    alignas(16) Delegate none[2] = {};
    __try {
        reinterpret_cast<RequestFn>(g_base + kRequestRva)(out, key, 0, pos, &none[0], &none[1]);
        return std::memcmp(out, key, 12) == 0 ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
// 1 started, 0 the game said no (step in *step), -1 a fault. refs: count {item, style 0} pairs.
int guardedDress(uint64_t ped, const uint32_t* refs, uint32_t count, int* step) {
    __try {
        *step = 0;
        const uint64_t pool = *reinterpret_cast<const uint64_t*>(g_base + kPedPoolRva);
        if (!pool) return 0;
        const uint64_t base = *reinterpret_cast<const uint64_t*>(pool);
        const uint32_t size = *reinterpret_cast<const uint32_t*>(pool + 8);
        const uint64_t flags = *reinterpret_cast<const uint64_t*>(pool + 0x28);
        if (!base || !size || !flags || ped < base) return 0;
        const uint32_t idx = uint32_t((ped - base) / size) & 0x1FFFF;
        const uint32_t handle = (*reinterpret_cast<const uint32_t*>(flags + uint64_t(idx) * 4) & 0xFFFE0000u) | idx;
        *step = 1;
        uint32_t inv = 0xFFFFFFFFu;
        uint8_t created = 0;
        reinterpret_cast<NewInvFn>(g_base + kNewInvRva)(&inv, &created, 2);
        if ((inv & 0xFFFF) == 0xFFFF) return 0;
        *step = 2;
        if (!reinterpret_cast<AttachFn>(g_base + kAttachRva)(ped, inv)) return 0;
        *step = 3;
        for (uint32_t i = 0; i < count; ++i) reinterpret_cast<FillFn>(g_base + kFillRva)(inv, ped, refs + 2 * i, 0, 0, 0);
        *step = 4;
        BuiltCtx built{ handle, inv, 0, { 0, 0, 0 }, { 0u, 0u } };
        const uint32_t failedCtx = inv;
        const Delegate onBuilt{ &built, g_base + kBuiltRva, g_base + kCopy20Rva, g_base + kNopRva };
        const Delegate onFailed{ &failedCtx, g_base + kFailedRva, g_base + kCopy4Rva, g_base + kNopRva };
        if (!reinterpret_cast<BuildFn>(g_base + kBuildRva)(inv, 1, &onBuilt, &onFailed)) return 0;
        *step = 5;
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
struct Piece { uint32_t item = 0, cat = 0; uint64_t lo = 0; uint32_t hi = 0; bool hasKey = false; };
int guardedWorn(uint64_t meta, Piece* out, uint32_t max) {
    __try {
        if (!readable(meta + kCountOff, 8)) return -1;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(meta + kCountOff);
        if (count > kMaxComponents || count > max) return -1;
        for (uint32_t i = 0; i < count; ++i) {
            const uint64_t blockAt = meta + kBlocksOff + uint64_t(i / 3) * 8;
            if (!readable(blockAt, 8)) return -1;
            const uint64_t entry = *reinterpret_cast<const uint64_t*>(blockAt) + uint64_t(i % 3) * kEntrySize;
            if (!readable(entry, 16)) return -1;
            const uint64_t def = *reinterpret_cast<const uint64_t*>(entry);
            if (!readable(def + kItemOff, 8)) return -1;
            Piece& w = out[i];
            w.item = *reinterpret_cast<const uint32_t*>(def + kItemOff);
            w.cat = *reinterpret_cast<const uint32_t*>(def + kCatOff);
            w.lo = 0;
            w.hi = 0;
            w.hasKey = false;
            const uint64_t rec = *reinterpret_cast<const uint64_t*>(entry + kRecordOff);
            if (!w.item || !readable(rec, kRecordScan + 12)) continue;
            for (uint32_t o = 0; o <= kRecordScan; o += 4) {
                const uint8_t* k = reinterpret_cast<const uint8_t*>(rec + o);
                uint32_t item = 0;
                std::memcpy(&item, k, 4);
                if (item != w.item || k[11] != 0xFF) continue;
                std::memcpy(&w.lo, k, 8);
                std::memcpy(&w.hi, k + 8, 4);
                w.hasKey = true;
                break;
            }
        }
        return int(count);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
uint64_t pedObject(Ped p) { return check() && N::ENTITY::DOES_ENTITY_EXIST(p) ? guardedResolve(p.lo, p.hi) : 0; }
bool worn(Ped p, std::vector<Piece>& out) {
    out.clear();
    const uint64_t ped = pedObject(p);
    uint32_t ecs = 0;
    if (ped && readable(ped + kEcsOff, 4)) std::memcpy(&ecs, reinterpret_cast<const void*>(ped + kEcsOff), 4);
    const uint64_t meta = ecs ? guardedMeta(ecs) : 0;
    if (!meta) return false;
    std::vector<Piece> buf(kMaxComponents);
    const int n = guardedWorn(meta, buf.data(), kMaxComponents);
    if (n < 0) return false;
    out.assign(buf.begin(), buf.begin() + n);
    return true;
}

// ---- catalog ----------------------------------------------------------------------------------------------------------
const CatItem* catalog(uint32_t id) {
    static std::vector<std::pair<uint32_t, int>> idx;
    if (idx.empty()) {
        idx.reserve(size_t(kItemCount));
        for (int i = 0; i < kItemCount; ++i) idx.emplace_back(kItems[i].id, i);
        std::sort(idx.begin(), idx.end());
    }
    auto it = std::lower_bound(idx.begin(), idx.end(), std::make_pair(id, -1));
    return it != idx.end() && it->first == id ? &kItems[it->second] : nullptr;
}
bool isBody(uint32_t item) { return item == kMale || item == kFemale; }
std::string label(const CatItem& c) {
    std::string n = kStr[c.name];
    if (n.empty()) {
        char b[32];
        std::snprintf(b, sizeof b, std::string(kCats[c.cat].name) == "Outfits & Uniforms" ? "Outfit %08X" : "Item %08X", c.id);
        n = b;
    }
    if (c.variant && kStr[c.variant][0]) n += " (" + std::string(kStr[c.variant]) + ")";
    return n;
}
enum : uint32_t { kTop = 1, kLegs = 2, kOuter = 4, kVest = 8, kBra = 16, kFeet = 32, kSocks = 64, kHead = 128 };
struct Places { uint32_t places, replaces; };
Places placesOf(uint32_t item) {
    const CatItem* c = catalog(item);
    if (!c) return { 0, 0 };
    static const struct { const char* cat; uint32_t places, replaces; } kPlaces[] = {
        { "T-Shirts & Tops", kTop, kTop }, { "Shirts", kTop, kTop }, { "Sweatshirts", kTop, kTop }, { "Hoodies", kTop, kTop },
        { "Jackets & Coats", kOuter, kOuter }, { "Vests & Gilets", kVest, kVest }, { "Bras & Bikini Tops", kBra, kBra | kTop },
        { "Bodysuits & Swimsuits", kTop | kLegs | kBra, kTop | kLegs | kBra }, { "Dresses & Jumpsuits", kTop | kLegs, kTop | kLegs },
        { "Coveralls & Unitards", kTop | kLegs, kTop | kLegs }, { "Outfits & Uniforms", kTop | kLegs | kOuter | kVest, kTop | kLegs | kOuter | kVest },
        { "Pants", kLegs, kLegs }, { "Shorts", kLegs, kLegs }, { "Skirts", kLegs, kLegs }, { "Bikini Bottoms & Leggings", kLegs, kLegs },
        { "Leggings", kLegs, kLegs }, { "Shoes", kFeet, kFeet }, { "Socks", kSocks, kSocks }, { "Hats & Caps", kHead, kHead },
        { "Helmets", kHead, kHead },
    };
    for (const auto& k : kPlaces)
        if (std::strcmp(k.cat, kCats[c->parts].name) == 0) return { k.places, k.replaces };
    return { 0, 0 };
}
// True when `newItem` takes the place of `old` (same game type, or it covers where the old one sits).
bool replaces(uint32_t newItem, uint32_t old) {
    const CatItem* n = catalog(newItem);
    const CatItem* o = catalog(old);
    if (!n || !o || isBody(old)) return false;
    return n->parts == o->parts || (placesOf(newItem).replaces & placesOf(old).places) != 0;
}

// ---- the story wardrobe (inventory) -----------------------------------------------------------------------------------
struct Rec {
    alignas(16) uint8_t b[128] = {};
    const uint64_t* guid() const { return reinterpret_cast<const uint64_t*>(b); }
    uint32_t u32(int o) const { uint32_t v; std::memcpy(&v, b + o, 4); return v; }
    uint32_t item() const { return u32(0x10); }
    uint32_t slot() const { return u32(0x24); }
    bool isWorn() const { return b[0x28] != 0; }
    uint32_t kids() const { return u32(0x38); }
    bool hasParent() const { return (u32(0x14) | u32(0x18) | u32(0x1C) | u32(0x20)) != 0; }
};
struct Owned { uint32_t item = 0; bool worn = false; uint64_t guid[2] = {}; };
struct Contents { int inv = -1; int male = -1; std::vector<Owned> items; };
Contents g_c;
bool g_cOk = false;
bool get(int inv, const uint64_t* guid, Rec* r) { *r = Rec{}; return shvi::invoke<int>(kGetItem, inv, guid, r->b, 0) != 0; }
bool child(int inv, const uint64_t* guid, int i, Rec* r) { *r = Rec{}; return shvi::invoke<int>(kGetChild, inv, guid, i, r->b) != 0; }
int whoMale(Ped p) { return uint32_t(shvi::invoke<int>(kPersChar, p)) == kLucia ? 0 : 1; }
bool loadWardrobe(Ped p) {
    g_c = Contents{};
    g_cOk = false;
    if (!shviIsNativeAvailable(kGetInventoryId) || !shviIsNativeAvailable(kGetChild)) return false;
    const int inv = shvi::invoke<int>(kGetInventoryId, p);
    g_c.inv = inv;
    if (inv == -1) return false;
    alignas(16) uint64_t zero[4] = {}, g[4] = {};
    if (!shvi::invoke<int>(kGuidFromItem, inv, zero, kWardrobeItem, kWardrobeSlot, g)) return false;
    Rec r;
    for (int up = 0; up < 8 && get(inv, g, &r) && r.hasParent(); ++up) std::memcpy(g, r.b + 0x14, 16);
    const int male = whoMale(p);
    Rec root;
    if (!get(inv, g, &root)) return false;
    std::vector<Contents> found;
    for (uint32_t i = 0; i < root.kids() && i < 64; ++i) {
        Rec c;
        if (!child(inv, g, int(i), &c) || c.item() != kCharacterItem) continue;
        for (uint32_t j = 0; j < c.kids() && j < 256; ++j) {
            Rec w;
            if (!child(inv, c.guid(), int(j), &w) || w.item() != kWardrobeItem) continue;
            Contents k;
            k.inv = inv;
            for (uint32_t n = 0; n < w.kids() && n < 8192; ++n) {
                Rec e;
                if (!child(inv, w.guid(), int(n), &e)) continue;
                if (e.item() == kMale) k.male = 1;
                if (e.item() == kFemale) k.male = 0;
                Owned o;
                o.item = e.item();
                o.worn = e.isWorn();
                std::memcpy(o.guid, e.b, 16);
                k.items.push_back(o);
            }
            found.push_back(std::move(k));
        }
    }
    if (found.empty()) return false;
    size_t best = 0;
    for (size_t i = 0; i < found.size(); ++i) if (found[i].male == male) { best = i; break; }
    g_c = std::move(found[best]);
    g_cOk = true;
    return true;
}
const Owned* owned(uint32_t id) { for (const Owned& o : g_c.items) if (o.item == id) return &o; return nullptr; }
void equip(const Owned& o, bool on) {
    if (!shviIsNativeAvailable(kEquip)) return;
    alignas(16) uint64_t g[4] = { o.guid[0], o.guid[1], 0, 0 };
    shvi::invoke<int>(kEquip, g_c.inv, g, on ? 1 : 0, 0);
}

// ---- menu lists -----------------------------------------------------------------------------------------------------
int g_male = 1, g_lastCat = -1, g_lastMale = -1;
bool g_lastAll = false;
std::vector<int> g_view;
std::set<uint32_t> g_on;   // catalog pieces on you (live)
DWORD g_nextLive = 0;
std::string g_status = "Open Wardrobe 2";
bool fits(const CatItem& c, bool all) { return all || c.gender == 0 || (g_male ? c.gender == 1 : c.gender == 2); }
// The menu reads the label lists on the render thread under g_mutex: they are built aside and swapped under the lock.
void rebuildCats() {
    std::vector<std::string> labels;
    for (int c = 0; c < kCatCount; ++c) {
        int n = 0;
        for (int i = 0; i < kItemCount; ++i) n += kItems[i].cat == c;
        labels.push_back(std::string(g_male ? kCats[c].male : kCats[c].female) + (kCats[c].group ? " [hair & body]" : "") + " (" + std::to_string(n) + ")");
    }
    { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); g_catLabels.swap(labels); }
}
void rebuildItems(int cat, bool all) {
    g_view.clear();
    std::vector<std::string> labels;
    for (int i = 0; i < kItemCount; ++i) {
        const CatItem& c = kItems[i];
        if (c.cat != cat || !fits(c, all)) continue;
        g_view.push_back(i);
        std::string l = label(c);
        if (all && c.gender) l += c.gender == 1 ? " [men]" : " [women]";
        const Owned* o = g_cOk ? owned(c.id) : nullptr;
        if (g_on.count(c.id)) l += "  - ON";
        else if (o) l += "  - owned";
        if (c.flags & kFlagNever) l += " (cut?)";
        labels.push_back(l);
    }
    if (labels.empty()) labels.push_back("(nothing for this body)");
    { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); g_itemLabels.swap(labels); }
}

// ---- jobs ---------------------------------------------------------------------------------------------------------------
struct Job {
    bool on = false;
    int kind = 0;          // 1 rebuild wear, 2 piece wear, 3 remove (rebuild), 4 restore (rebuild), 5 remove (piece)
    Ped ped{};
    uint32_t item = 0;
    std::string name;
    int step = 0;
    DWORD t0 = 0, at = 0, nextAsk = 0;
    alignas(16) uint8_t key[16] = {};
    std::vector<Piece> before;   // pieces on before (to put back the ones a rebuild dropped)
};
Job g_job;
int liveDress(Ped p, const std::vector<uint32_t>& items) {
    if (!canDress()) return -2;
    const uint64_t ped = pedObject(p);
    if (!ped || items.empty()) return 0;
    std::vector<uint32_t> refs;
    for (uint32_t it : items) { refs.push_back(it); refs.push_back(0u); }
    int step = 0;
    const int r = guardedDress(ped, refs.data(), uint32_t(items.size()), &step);
    if (r < 0) SL::event("WARDROBE2", "dressing faulted at step %d: switched off", step);
    else if (!r) SL::event("WARDROBE2", "the game didn't start the build (step %d)", step);
    return r;
}
// What's on you now that the catalog knows, less what `newItem` replaces (and less `drop`).
std::vector<uint32_t> keepList(const std::vector<Piece>& on, uint32_t newItem, uint32_t drop) {
    std::vector<uint32_t> out;
    for (const Piece& q : on) {
        if (!q.item || !catalog(q.item) || isBody(q.item) || q.item == drop || q.item == newItem) continue;
        if (newItem && replaces(newItem, q.item)) continue;
        if (std::find(out.begin(), out.end(), q.item) == out.end()) out.push_back(q.item);
    }
    return out;
}
void finish(bool ok, const std::string& msg) {
    g_job.on = false;
    g_status = msg;
    pushToast("Wardrobe 2: " + msg);
    SL::event("WARDROBE2", "%s (%s)", msg.c_str(), ok ? "ok" : "not ok");
    g_nextLive = 0;
    g_lastCat = -1;   // labels again (ON / owned)
}
void putBackDropped(Ped p, const std::vector<Piece>& before) {
    std::vector<Piece> now;
    if (!worn(p, now)) return;
    std::set<uint32_t> nowItems;
    for (const Piece& q : now) nowItems.insert(q.item);
    int back = 0;
    for (const Piece& q : before)
        if (q.hasKey && !catalog(q.item) && !nowItems.count(q.item)) { shvi::invoke<int>(kWearNative, p, q.lo, uint64_t(q.hi), 1); ++back; }
    if (back) SL::event("WARDROBE2", "%d piece(s) outside the catalog put back after the rebuild", back);
}
void jobFrame(DWORD now) {
    Job& j = g_job;
    if (!N::ENTITY::DOES_ENTITY_EXIST(j.ped)) { g_job.on = false; return; }
    if ((int)(now - j.at) < 0) return;
    if (j.kind == 1 || j.kind == 3 || j.kind == 4) {
        if (j.step == 0) {
            if (!worn(j.ped, j.before)) return finish(false, "can't read what you have on");
            std::vector<uint32_t> items;
            if (j.kind == 4) {
                loadWardrobe(j.ped);
                for (const Owned& o : g_c.items) if (o.worn && !isBody(o.item)) items.push_back(o.item);
                if (items.empty()) return finish(false, "your wardrobe says nothing is worn (only Jason and Lucia have one)");
            } else {
                items = keepList(j.before, j.kind == 1 ? j.item : 0, j.kind == 3 ? j.item : 0);
                if (j.kind == 1) items.push_back(j.item);
                if (items.empty()) return finish(false, "that's the last piece on you: put another on instead");
                // the wardrobe too, so it lasts (only for pieces the character owns)
                if (g_cOk) {
                    if (const Owned* o = owned(j.item)) {
                        if (j.kind == 1) {
                            for (const Owned& w : g_c.items) if (w.worn && w.item != j.item && replaces(j.item, w.item)) equip(w, false);
                            if (!o->worn) equip(*o, true);
                        } else if (o->worn) equip(*o, false);
                    }
                }
            }
            const int r = liveDress(j.ped, items);
            if (r == -2) return finish(false, "Rebuild Look isn't available on this build: use Put On Piece");
            if (r <= 0) return finish(false, r < 0 ? "the game's dressing faulted (switched off for this session)" : "the game didn't start the build");
            SL::event("WARDROBE2", "build of %zu piece(s) started (%s %s)", items.size(), j.kind == 1 ? "wear" : j.kind == 3 ? "take off" : "restore", j.name.c_str());
            j.step = 1;
            j.at = now + 1200;
            return;
        }
        putBackDropped(j.ped, j.before);
        std::vector<Piece> after;
        worn(j.ped, after);
        bool has = false;
        for (const Piece& q : after) has = has || q.item == j.item;
        if (j.kind == 1) return finish(has, has ? j.name + " on" : j.name + " didn't show: try Put On Piece");
        if (j.kind == 3) return finish(!has, has ? j.name + " stayed on (that slot stays filled)" : j.name + " off");
        return finish(true, "dressed from your wardrobe");
    }
    if (j.kind == 2) {   // one piece by key
        if (j.step == 0) {
            const uint64_t ped = pedObject(j.ped);
            const int r = ped ? guardedKey(ped, j.item, j.key) : 0;
            uint32_t got = 0;
            std::memcpy(&got, j.key, 4);
            if (r <= 0 || got != j.item) return finish(false, "the game has no " + j.name + " for this body");
            std::vector<Piece> on;
            if (worn(j.ped, on))
                for (const Piece& q : on)
                    if (q.item != j.item && replaces(j.item, q.item)) shvi::invoke<void>(kTakeOffNative, j.ped, uint64_t(q.item));
            j.step = 1;
            j.nextAsk = now;
            return;
        }
        if (j.step == 1) {
            const int res = guardedResident(j.key);
            if (res < 0) return finish(false, "the game's loader faulted (switched off for this session)");
            if (res == 0) {
                if (now - j.t0 > 6000) return finish(false, j.name + ": its files didn't load");
                if ((int)(now - j.nextAsk) >= 0) { guardedRequest(j.key); j.nextAsk = now + 1000; }
                return;
            }
            uint64_t lo = 0;
            uint32_t hi = 0;
            std::memcpy(&lo, j.key, 8);
            std::memcpy(&hi, j.key + 8, 4);
            shvi::invoke<int>(kWearNative, j.ped, lo, uint64_t(hi), 1);
            j.step = 2;
            j.at = now + 800;
            return;
        }
        std::vector<Piece> after;
        worn(j.ped, after);
        bool has = false;
        for (const Piece& q : after) has = has || q.item == j.item;
        return finish(has, has ? j.name + " on (until the game dresses you again)" : j.name + " didn't go on");
    }
    if (j.kind == 5) {
        shvi::invoke<void>(kTakeOffNative, j.ped, uint64_t(j.item));
        if (g_cOk) if (const Owned* o = owned(j.item)) if (o->worn) equip(*o, false);
        return finish(true, j.name + " off");
    }
}
} // namespace

void tick(ShadesState& s, HudSnapshot& snap, Ped player) {
    const DWORD now = GetTickCount();
    std::snprintf(snap.wardrobe2Status, sizeof snap.wardrobe2Status, "%s", g_status.c_str());
    if (!player.valid()) return;
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;
    if (g_job.on) { jobFrame(now); return; }
    if (!g_menuOpen.load()) return;
    // twice a second while the menu is open: who you are and what's on you (for the ON marks)
    if ((int)(now - g_nextLive) >= 0) {
        g_nextLive = now + 500;
        LARGE_INTEGER f, t0, t1, t2;
        QueryPerformanceFrequency(&f);
        QueryPerformanceCounter(&t0);
        g_male = whoMale(player);
        QueryPerformanceCounter(&t1);
        std::vector<Piece> on;
        std::set<uint32_t> items;
        if (check() && worn(player, on)) for (const Piece& q : on) if (catalog(q.item)) items.insert(q.item);
        if (items != g_on) { g_on.swap(items); g_lastCat = -1; }
        QueryPerformanceCounter(&t2);
        const double whoMs = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart), wornMs = double(t2.QuadPart - t1.QuadPart) * 1000.0 / double(f.QuadPart);
        static DWORD slowAt = 0;
        if (whoMs + wornMs > 8.0 && now - slowAt > 2000) {
            slowAt = now;
            SL::event("WARDROBE2", "slow live check: who %.1f ms, worn pieces %.1f ms (%zu pieces)", whoMs, wornMs, on.size());
        }
    }
    if (g_male != g_lastMale) { g_lastMale = g_male; rebuildCats(); g_lastCat = -1; }
    const int cat = std::clamp(s.wardrobe2Cat, 0, kCatCount - 1);
    if (cat != g_lastCat || s.wardrobe2AllBodies != g_lastAll) {
        const int itemWas = s.wardrobe2Item;
        if (cat != g_lastCat && g_lastCat >= 0) s.wardrobe2Item = 0;
        g_lastCat = cat;
        g_lastAll = s.wardrobe2AllBodies;
        rebuildItems(cat, s.wardrobe2AllBodies);
        if (s.wardrobe2Item >= (int)g_view.size()) s.wardrobe2Item = 0;
        // s is this frame's copy of the menu state: the reset has to reach the menu's own value too
        if (s.wardrobe2Item != itemWas) { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.wardrobe2Item = s.wardrobe2Item; }
    }
}

bool handleAction(ActionId act, ShadesState& s, Ped player) {
    if (act != ActionId::Wardrobe2Wear && act != ActionId::Wardrobe2Remove && act != ActionId::Wardrobe2Refresh && act != ActionId::Wardrobe2RestoreOutfit) return false;
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active() || !player.valid()) return true;
    if (!check()) { pushToast(std::string("Wardrobe 2: ") + g_why); return true; }
    if (g_job.on) { pushToast("Wardrobe 2: still changing, a moment"); return true; }
    if (act == ActionId::Wardrobe2Refresh) {
        const bool ok = loadWardrobe(player);
        g_lastCat = -1;
        g_nextLive = 0;
        char b[160];
        if (ok) std::snprintf(b, sizeof b, "%s's wardrobe: %zu items owned, %d worn", g_c.male == 0 ? "Lucia" : "Jason", g_c.items.size(),
                              (int)std::count_if(g_c.items.begin(), g_c.items.end(), [](const Owned& o) { return o.worn; }));
        else std::snprintf(b, sizeof b, "no wardrobe for this ped (only Jason and Lucia have one): pieces still go on live");
        g_status = b;
        pushToast(std::string("Wardrobe 2: ") + b);
        return true;
    }
    if (!g_cOk) loadWardrobe(player);
    Job j;
    j.on = true;
    j.ped = player;
    j.t0 = j.at = GetTickCount();
    if (act == ActionId::Wardrobe2RestoreOutfit) {
        j.kind = 4;
        j.name = "your wardrobe";
        g_job = j;
        g_status = "Dressing you from your wardrobe...";
        return true;
    }
    if (s.wardrobe2Item < 0 || s.wardrobe2Item >= (int)g_view.size()) { pushToast("Wardrobe 2: pick a piece first"); return true; }
    const CatItem& c = kItems[(size_t)g_view[(size_t)s.wardrobe2Item]];
    j.item = c.id;
    j.name = label(c);
    if (isBody(c.id)) { pushToast("Wardrobe 2: that's the body: it stays"); return true; }
    if (act == ActionId::Wardrobe2Wear) j.kind = s.wardrobe2Method == 1 || !canDress() ? 2 : 1;
    else {
        if (kCats[c.cat].group == 1 && !g_on.count(c.id)) { pushToast("Wardrobe 2: " + j.name + " isn't on you"); return true; }
        if (kCats[c.cat].group == 1) { pushToast("Wardrobe 2: the game keeps hair and body pieces on: put another one on instead"); return true; }
        j.kind = s.wardrobe2Method == 1 || !canDress() ? 5 : 3;
    }
    g_job = j;
    g_status = (act == ActionId::Wardrobe2Wear ? "Putting on " : "Taking off ") + j.name + "...";
    return true;
}

void shutdown() { g_job.on = false; }

} // namespace shades::features::wardrobe2
