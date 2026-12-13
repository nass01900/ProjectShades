// Vehicle Customizer v2 - a mod shop built on the game's own part lists (2026-12-12).
//
// GTA VI fits cosmetic and performance parts as "mod items" in "slots". The vehicle model says which slots it has
// (_GET_MOD_SLOTS_FOR_VEHICLE) and which items fit each slot (_GET_MOD_ITEMS_IN_SLOT_ON_VEHICLE). Both read the
// model's own data (model index at entity +0x9C in the disassembly), so every part listed here fits this car.
// Items are fitted with _ADD_MOD_ITEM_TO_VEHICLE / _REMOVE_MOD_ITEM_FROM_VEHICLE and read back with
// _GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE.
//
// The lists are script arrays the game allocates in script memory (count +0x08, element size +0x10, flags +0x14,
// data +0x28: the layout Mesh Swap reads, and the one the array push at 0xE5EEE0 writes). So each call runs inside a
// ScriptCtxGuard and the array is copied out at once with guarded reads. Nothing here writes engine memory
// directly, so it works with Scene Safe Mode on.
//
// Playtest 2026-12-12 (ShadesScene.log 02:01): a car lists 368 slots / 19049 parts.
//  - Slot hashes are joaat of plain names ("bumper_f", "doors_front", "dirt"): data/vehicle_slot_names.h is
//    generated from the logged hashes by tools/gen_vehicle_slot_names.py (re-run it after playtests on new cars).
//  - Part hashes are NOT the item-database keys of data/vehicle_mod_catalog.h (0% matched), so parts are shown as
//    "Option N" and colours by the RGB _GET_PURCHASABLE_PAINT_RGB returns (named when it equals a catalog swatch).
//  - Fitting lands a frame or more later: reading the slot right after ADD showed the previous part. Every fit is
//    now checked ~0.35 s later (up to 3 tries) before it is logged as taken or refused.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "features/chopshop_fx.h"
#include "features/save_backup_fx.h"
#include "features/spawner_fx.h"
#include "data/extra_natives.h"
#include "features/shades_features.h"
#include "data/vehicle_mod_catalog.h"
#include "data/vehicle_slot_names.h"
#include "data/nod_presets_extra.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "engine/sig_scan.h"
#include "natives.h"

#include <windows.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <unordered_map>
#include <tuple>
#include <set>
#include <map>
#include <vector>

using namespace shvi;
namespace N  = shvi::natives;
namespace E  = shades::engine;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
namespace D  = shades::data;

namespace shades::features {

std::vector<std::string> g_custGroupLabels     = { "(Get in a vehicle)" };
std::vector<std::string> g_custSlotLabels      = { "(Get in a vehicle)" };
std::vector<std::string> g_custPartLabels      = { "(Get in a vehicle)" };
std::vector<std::string> g_custPaintSlotLabels = { "(Get in a vehicle)" };
std::vector<std::string> g_custPaintLabels     = { "(Get in a vehicle)" };
std::vector<std::string> g_custLookLabels      = { "(Get in a vehicle)" };
std::vector<std::string> g_garageLabels        = { "#1 (empty)" };

namespace customizer {

namespace {

// ---- natives (rage.tools names; argument layouts checked in the handlers) --------------------------------------
struct Native { uint64_t hash; int8_t state = -1; };
bool ready(Native& n) noexcept {
    if (n.state < 0) n.state = shviIsNativeAvailable(n.hash) ? 1 : 0;
    return n.state == 1;
}

Native kModSlots     { 0x2E5604C482904422ull };  // _GET_MOD_SLOTS_FOR_VEHICLE(veh, array**)            slot hashes
Native kSlotItems    { 0xE51D7285C47A12D1ull };  // _GET_MOD_ITEMS_IN_SLOT_ON_VEHICLE(veh, slot, array**) parts that fit
Native kPresets      { 0xC16C62D9131B10A7ull };  // _GET_POSSIBLE_PRESETS_FOR_VEHICLE(veh, array**)
Native kCurItem      { 0x5F92584040AFFA8Bull };  // _GET_CURRENT_MOD_ITEM_IN_SLOT_ON_VEHICLE(veh, slot) -> item
Native kAddItem      { 0xF8D9720AB9633C40ull };  // _ADD_MOD_ITEM_TO_VEHICLE(veh, item)
Native kRemoveItem   { 0xBAF45734DD937C4Eull };  // _REMOVE_MOD_ITEM_FROM_VEHICLE(veh, item)
Native kPreload      { 0x813BB26FB97959B2ull };  // _PRELOAD_MOD_ITEM_ASSET(item)
Native kRelease      { 0xC75AFFF3EE78692Bull };  // _RELEASE_ITEM_ASSET(item)  the other half of the preload
Native kPaintRgb     { 0xCC9674C536710C5Cull };  // _GET_PURCHASABLE_PAINT_RGB(item, int*, int*, int*) -> BOOL (impl 0x4AADA80 writes 3 dwords)
Native kApplyPreset  { 0x6641A3E95C5A9BCFull };  // _APPLY_VEHICLE_PRESET_BY_HASH(veh, preset)
Native kResetDirt    { 0x64F3F1110638A77Eull };  // _RESET_ALL_VEHICLE_DIRT(veh)
Native kInteriorDirt { 0x5575CDEB38C8B5A0ull };  // _SET_INTERIOR_DIRT_LEVEL(veh, float)

// catalog subcategories "Max Performance" fits the best part of (when catalog names ever match)
constexpr uint32_t kPerfSubcats[] = { 0x5DFAF8F2u /*Engine Upgrade*/, 0x0F3A0D64u /*Transmission*/,
                                      0x67D18E29u /*Supercharger / Turbo*/, 0x75DE45B1u /*Boost*/ };
// game slot names "Max Performance" sets to their last (top) option
constexpr const char* kPerfKeys[] = { "engine", "transmission", "brakes", "boost", "induction", "turbo", "nitrous",
                                      "body_armour", "tyre_armour" };

struct Slot {
    uint32_t hash = 0;
    std::string key;                 // game name ("bumper_f") when known
    std::string name;                // menu name
    uint8_t group = D::VMG_Other;
    int subcat = -1;                 // catalog subcategory most of its parts belong to
    bool colour = false;             // parts are paints (the game gives an RGB for them)
    std::vector<uint32_t> items;     // parts that fit, game order
    uint32_t current = 0;            // fitted now (0 = empty)
    uint32_t original = 0;           // fitted when the customizer first read this car
};

struct Check { uint32_t slot; uint32_t item; DWORD due; int tries; int batch; bool toast; uint32_t before = 0; int guard = 0; };
struct Batch { std::string what; int pending = 0, ok = 0, total = 0; };

Vehicle  g_veh{};
uint64_t g_model = 0;
bool     g_have = false;             // g_slots describes g_veh
std::vector<Slot>     g_slots;
std::vector<uint8_t>  g_groups;      // groups this car has, menu order
std::vector<int>      g_slotView;    // g_slots indices in the chosen group
std::vector<int>      g_paintView;   // colour slots
std::vector<uint32_t> g_looks;
Vehicle  g_origVeh{};
std::unordered_map<uint32_t, uint32_t> g_original;   // slot -> part fitted when this car was first read
std::unordered_map<uint32_t, uint32_t> g_lastGood;   // slot -> last rim/tyre confirmed on this car (wheel guard)
std::unordered_map<uint32_t, int32_t>  g_rgb;        // part -> 0xRRGGBB, -1 = not a paint
std::vector<Check> g_checks;
std::unordered_map<int, Batch> g_batches;
int   g_nextBatch = 1;

int   g_partsTotal = 0, g_namedSlots = 0;
int   g_lastGroup = -1, g_lastSlot = -1, g_lastPart = -1, g_lastPaintSlot = -1, g_lastPaint = -1;
int   g_pendingPart = -1, g_pendingPaint = -1;
DWORD g_pendingAt = 0;
int   g_scans = 0;
bool  g_waitMenuNoted = false;
char  g_status[112] = "Get in a vehicle";

std::mt19937& rng() { static std::mt19937 r{ GetTickCount() }; return r; }

// ---- log: every fit is written; one note if the session ever reaches the ceiling --------------------------------
int g_logLines = 0;
constexpr int kLogCeiling = 20000;
void clog(const char* fmt, ...) {
    if (g_logLines > kLogCeiling) return;
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (++g_logLines > kLogCeiling) {
        SL::event("CUSTOM", "log ceiling reached (%d customizer lines this session): the customizer still works, it just stops logging", kLogCeiling);
        return;
    }
    SL::event("CUSTOM", "%s", buf);
}

// ---- names ----------------------------------------------------------------------------------------------------
const D::VehModItem* findItem(uint32_t id) {
    const D::VehModItem* b = std::begin(D::kVehModItems);
    const D::VehModItem* e = std::end(D::kVehModItems);
    const D::VehModItem* it = std::lower_bound(b, e, id, [](const D::VehModItem& a, uint32_t v) { return a.id < v; });
    return (it != e && it->id == id) ? it : nullptr;
}
const char* slotKey(uint32_t h) {
    const D::VehSlotName* b = std::begin(D::kVehSlotNames);
    const D::VehSlotName* e = std::end(D::kVehSlotNames);
    const D::VehSlotName* it = std::lower_bound(b, e, h, [](const D::VehSlotName& a, uint32_t v) { return a.hash < v; });
    return (it != e && it->hash == h) ? it->name : nullptr;
}

// "bumper_f" -> "Bumper Front", "wing_r" -> "Wing Right", "seat_lf" -> "Seat Left Front"
std::string prettyKey(const std::string& key) {
    if (key.find(' ') != std::string::npos) return key;   // hand-written name
    std::vector<std::string> t;
    for (size_t a = 0; a <= key.size();) {
        const size_t b = key.find('_', a);
        t.push_back(key.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    bool sideways = false;   // _l / _r mean left / right here, not front / rear
    for (const auto& w : t) if (w == "wing" || w == "mirror" || w == "mirrors" || w == "seat" || w == "l") sideways = true;
    std::string out;
    for (const auto& w0 : t) {
        std::string w = w0;
        if (w == "f") w = "front";
        else if (w == "r") w = sideways ? "right" : "rear";
        else if (w == "l") w = "left";
        else if (w == "lf") w = "left front";
        else if (w == "rf") w = "right front";
        else if (w == "lr") w = "left rear";
        else if (w == "rr") w = "right rear";
        else if (w == "fl") w = "front left";
        else if (w == "fr") w = "front right";
        else if (w == "rl") w = "rear left";
        bool cap = true;
        for (char& c : w) { if (cap && c >= 'a' && c <= 'z') c = (char)(c - 32); cap = (c == ' '); }
        if (!out.empty()) out += ' ';
        out += w;
    }
    return out;
}

uint8_t groupForKey(const std::string& k) {
    auto has = [&](std::initializer_list<const char*> ws) {
        for (const char* w : ws) if (k.find(w) != std::string::npos) return true;
        return false;
    };
    if (k.find(' ') != std::string::npos) return D::VMG_Paint;   // the hand-named paint slots
    if (has({ "handling", "drive", "tracker", "tags", "chassis", "cargo" })) return D::VMG_System;
    if (has({ "wear", "dirt" })) return D::VMG_Restore;
    if (has({ "paint", "livery", "sticker", "badge", "decal", "colour", "color" })) return D::VMG_Paint;
    if (has({ "light", "neon", "lamp" })) return D::VMG_Lights;
    if (has({ "rim", "tyre", "tire", "wheel", "caliper", "camber" })) return D::VMG_Wheels;
    if (has({ "seat", "steering", "speaker", "interior", "dash", "gauge", "shifter" })) return D::VMG_Interior;
    if (has({ "engine", "exhaust", "transmission", "brake", "suspension", "boost", "induction", "intake", "turbo",
              "armour", "nitrous" })) return D::VMG_Performance;
    if (has({ "bumper", "skirt", "splitter", "spoiler", "bonnet", "hood", "grill", "diffuser", "door", "wing", "boot",
              "trunk", "bullbar", "body", "roof", "plate", "window", "mirror", "catches", "fender", "arch", "scoop",
              "canard" })) return D::VMG_Body;
    return D::VMG_Accessories;
}

int32_t paintRgb(uint32_t item) {
    const auto it = g_rgb.find(item);
    if (it != g_rgb.end()) return it->second;
    int32_t rgb = -1;
    if (item && ready(kPaintRgb)) {
        int32_t r = 0, g = 0, b = 0;
        if (shvi::invoke<int>(kPaintRgb.hash, (int)item, &r, &g, &b) & 0xFF)
            rgb = ((r & 0xFF) << 16) | ((g & 0xFF) << 8) | (b & 0xFF);
    }
    g_rgb.emplace(item, rgb);
    return rgb;
}
const char* colourName(int32_t rgb) {
    static std::unordered_map<uint32_t, uint16_t> s_byRgb;
    if (s_byRgb.empty())
        for (const auto& c : D::kVehModItems) if (c.flags & 1) s_byRgb.emplace(c.rgb, c.name);
    const auto it = s_byRgb.find((uint32_t)rgb);
    return it == s_byRgb.end() ? nullptr : D::kVehModNames[it->second];
}

int optionNo(const Slot& sl, uint32_t item) {
    for (size_t i = 0; i < sl.items.size(); ++i) if (sl.items[i] == item) return (int)i + 1;
    return 0;
}
// What a part is called in the menu, toasts and log.
std::string describe(const Slot& sl, uint32_t item) {
    if (!item) return "(empty)";
    std::string s;
    char b[48];
    if (const D::VehModItem* c = findItem(item)) {
        s = D::kVehModNames[c->name];
        if (c->price) { std::snprintf(b, sizeof(b), "  $%u", c->price); s += b; }
    } else if (sl.colour && paintRgb(item) >= 0) {
        const int32_t rgb = paintRgb(item);
        const char* nm = colourName(rgb);
        std::snprintf(b, sizeof(b), "%s #%06X", nm ? nm : "Colour", (unsigned)rgb);
        s = b;
    } else {
        const int n = optionNo(sl, item);
        if (n) std::snprintf(b, sizeof(b), "Option %d", n);
        else std::snprintf(b, sizeof(b), "Part %08X", item);
        s = b;
    }
    if (item == sl.original) s += " (original)";
    return s;
}

// ---- game lists -----------------------------------------------------------------------------------------------
bool readList(uint64_t arr, std::vector<uint32_t>& out, const char* what) {
    out.clear();
    if (arr < 0x10000ull) return false;
    uint8_t head[0x28]{};
    if (!E::safeReadBytes((uintptr_t)arr, head, sizeof(head))) return false;
    uint32_t count = 0, elem = 0;
    std::memcpy(&count, head + 0x08, 4);
    std::memcpy(&elem, head + 0x10, 4);
    const uint32_t stride = (head[0x14] & 1) ? 8u : elem;
    if (count > 4096 || (stride != 4 && stride != 8 && stride != 16)) {
        static int s_bad = 0;
        if (s_bad++ < 4) {
            char hex[0x28 * 3 + 1]{};
            for (int i = 0; i < 0x28; ++i) std::snprintf(hex + i * 3, 4, "%02X ", head[i]);
            clog("%s list has an unexpected layout: %s", what, hex);
        }
        return false;
    }
    if (!count) return true;
    std::vector<uint8_t> raw((size_t)count * stride);
    if (!E::safeReadBytes((uintptr_t)arr + 0x28, raw.data(), raw.size())) return false;
    out.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t v = 0;
        std::memcpy(&v, raw.data() + (size_t)i * stride, 4);
        if (v && v != 0xFFFFFFFFu && std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return true;
}

// Calls a native whose last argument receives a game-made script array, and copies the list out.
template <typename... A>
bool gameList(Native& n, std::vector<uint32_t>& out, const char* what, A... args) {
    out.clear();
    if (!ready(n)) return false;
    E::ScriptCtxGuard ctx;
    if (!ctx.active()) return false;
    uint64_t arr = 0;
    shvi::invoke<void>(n.hash, args..., &arr);
    return readList(arr, out, what);
}

uint32_t fittedIn(Vehicle v, uint32_t slot) {
    if (!ready(kCurItem)) return 0;
    const uint32_t it = (uint32_t)shvi::invoke<int>(kCurItem.hash, v, (int)slot);
    return it == 0xFFFFFFFFu ? 0u : it;
}
Slot* slotByHash(uint32_t h) {
    for (Slot& sl : g_slots) if (sl.hash == h) return &sl;
    return nullptr;
}

// ---- menu state -----------------------------------------------------------------------------------------------
void publish(std::vector<std::string>& dst, std::vector<std::string> src) {
    if (src.empty()) src.push_back("(nothing here)");
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    dst = std::move(src);
}
void setIdx(int ShadesState::* field, int v) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_state.*field = v;
}

int itemIndex(const Slot& sl, uint32_t item) {   // menu index: 0 = empty, 1.. = parts
    return item ? optionNo(sl, item) : 0;
}
Slot* viewSlot(const std::vector<int>& view, int idx) {
    if (idx < 0 || idx >= (int)view.size()) return nullptr;
    const int si = view[idx];
    return (si >= 0 && si < (int)g_slots.size()) ? &g_slots[si] : nullptr;
}

std::vector<std::string> partLabels(const Slot& sl) {
    std::vector<std::string> v;
    v.reserve(sl.items.size() + 1);
    v.push_back(sl.current ? "(Empty - remove part)" : "[ON] (Empty)");
    for (uint32_t it : sl.items) v.push_back((it == sl.current ? "[ON] " : "") + describe(sl, it));
    return v;
}
std::string slotLabel(const Slot& sl) {
    return sl.name + " (" + std::to_string(sl.items.size()) + ") - " + describe(sl, sl.current);
}

void publishGroups() {
    std::vector<std::string> v;
    for (uint8_t g : g_groups) {
        int n = 0;
        for (const Slot& sl : g_slots) n += sl.group == g;
        v.push_back(std::string(D::kVehModGroupNames[g]) + " - " + std::to_string(n) + (n == 1 ? " slot" : " slots"));
    }
    publish(g_custGroupLabels, std::move(v));
}
void publishSlots() {
    std::vector<std::string> v;
    for (int si : g_slotView) v.push_back(slotLabel(g_slots[si]));
    publish(g_custSlotLabels, std::move(v));
}
void publishParts(int slotIdx) {
    const Slot* sl = viewSlot(g_slotView, slotIdx);
    publish(g_custPartLabels, sl ? partLabels(*sl) : std::vector<std::string>{});
}
void publishPaintSlots() {
    std::vector<std::string> v;
    for (int si : g_paintView) v.push_back(slotLabel(g_slots[si]));
    if (v.empty()) v.push_back("(No colour slots on this vehicle)");
    publish(g_custPaintSlotLabels, std::move(v));
}
void publishPaints(int paintSlotIdx) {
    const Slot* sl = viewSlot(g_paintView, paintSlotIdx);
    publish(g_custPaintLabels, sl ? partLabels(*sl) : std::vector<std::string>{});
}
void publishLooks() {
    std::vector<std::string> v;
    for (uint32_t h : g_looks) {
        const char* name = nullptr;
        for (const auto& p : data::kVehicleLookPresets) if (p.presetHash == h) { name = p.label; break; }
        char b[40];
        if (!name) { std::snprintf(b, sizeof(b), "Look %08X", h); name = b; }
        v.push_back(name);
    }
    if (v.empty()) v.push_back("(No factory looks for this vehicle)");
    publish(g_custLookLabels, std::move(v));
}

void rebuildSlotView(int groupIdx) {
    g_slotView.clear();
    if (groupIdx < 0 || groupIdx >= (int)g_groups.size()) return;
    for (int i = 0; i < (int)g_slots.size(); ++i) if (g_slots[i].group == g_groups[groupIdx]) g_slotView.push_back(i);
}

// snapCyclers: move the Part / Colour cyclers onto what is fitted now (after a button). Live Preview leaves them
// where the player scrolled, so a part the game refuses never traps the cycler.
void refreshLabels(bool snapCyclers) {
    publishSlots();
    publishParts(g_lastSlot);
    publishPaintSlots();
    publishPaints(g_lastPaintSlot);
    if (!snapCyclers) return;
    if (const Slot* sl = viewSlot(g_slotView, g_lastSlot)) { g_lastPart = itemIndex(*sl, sl->current); setIdx(&ShadesState::custPartIdx, g_lastPart); }
    if (const Slot* sl = viewSlot(g_paintView, g_lastPaintSlot)) { g_lastPaint = itemIndex(*sl, sl->current); setIdx(&ShadesState::custPaintIdx, g_lastPaint); }
}

void forgetSpread();   // Random Build 2.0 parts not fitted yet (defined with the queue below)

// _PRELOAD_MOD_ITEM_ASSET puts the part in a game table (one entry per part, no count) and keeps its asset loaded
// until _RELEASE_ITEM_ASSET takes it out again; the game's own shop scripts release every part they preloaded.
// This file used to preload and never release, so each part ever rolled stayed loaded for the whole session:
// after 220 Random Build 2.0 rolls a fixed game pool ran out and the game stopped while the player was idle
// (2026-12-13 00:41, int3 at GAME+0x3E42D40). A part is now released kPreloadHoldMs after it was last asked for:
// by then it is on the car (which holds the asset itself) or the game refused it.
constexpr DWORD kPreloadHoldMs = 12000;
constexpr int   kReleasePerFrame = 6;
std::unordered_map<uint32_t, DWORD> g_preloaded;   // part -> when to release it
int g_releasedTotal = 0;

void preloadPart(uint32_t item) {
    if (!item || !ready(kPreload)) return;
    shvi::invoke<void>(kPreload.hash, (int)item);
    if (ready(kRelease)) g_preloaded[item] = GetTickCount() + kPreloadHoldMs;
}

void processReleases(DWORD now) {
    if (g_preloaded.empty() || !ready(kRelease)) return;
    int n = 0;
    for (auto it = g_preloaded.begin(); it != g_preloaded.end() && n < kReleasePerFrame;) {
        if ((int)(now - it->second) < 0) { ++it; continue; }
        shvi::invoke<void>(kRelease.hash, (int)it->first);
        it = g_preloaded.erase(it);
        ++n; ++g_releasedTotal;
    }
}

void clearVehicle(const char* why) {
    forgetSpread();
    g_have = false;
    g_veh = Vehicle{};
    g_model = 0;
    g_slots.clear(); g_groups.clear(); g_slotView.clear(); g_paintView.clear(); g_looks.clear();
    g_checks.clear(); g_batches.clear();
    g_pendingPart = g_pendingPaint = -1;
    g_lastGroup = g_lastSlot = g_lastPart = g_lastPaintSlot = g_lastPaint = -1;
    std::snprintf(g_status, sizeof(g_status), "%s", why);
    const std::vector<std::string> none = { why };
    publish(g_custGroupLabels, none); publish(g_custSlotLabels, none); publish(g_custPartLabels, none);
    publish(g_custPaintSlotLabels, none); publish(g_custPaintLabels, none); publish(g_custLookLabels, none);
}

// ---- reading a vehicle ----------------------------------------------------------------------------------------
void onCarScanned();   // Random Build 2.0 part library (defined with the pool below)

void scan(Vehicle veh) {
    clearVehicle("Reading this vehicle...");
    g_veh = veh;
    g_model = N::ENTITY::GET_ENTITY_MODEL(veh);
    g_have = true;
    g_partsTotal = g_namedSlots = 0;
    ++g_scans;

    std::vector<uint32_t> slots;
    const bool listed = gameList(kModSlots, slots, "slot", veh);
    if (!listed || slots.empty()) {
        std::snprintf(g_status, sizeof(g_status), listed ? "The game lists no part slots for this vehicle"
                                                         : "Could not read this vehicle's parts (logged)");
        clog("scan model=%016llX: %s (natives ready slots=%d items=%d cur=%d)",
             (unsigned long long)g_model, g_status, ready(kModSlots), ready(kSlotItems), ready(kCurItem));
        const std::vector<std::string> none = { g_status };
        publish(g_custGroupLabels, none); publish(g_custSlotLabels, none); publish(g_custPartLabels, none);
        publish(g_custPaintSlotLabels, none); publish(g_custPaintLabels, none);
    } else {
        if (veh != g_origVeh) { g_original.clear(); g_lastGood.clear(); g_origVeh = veh; }
        for (uint32_t h : slots) {
            Slot sl;
            sl.hash = h;
            gameList(kSlotItems, sl.items, "part", veh, (int)h);
            sl.current = fittedIn(veh, h);
            if (sl.items.empty()) continue;   // nothing to choose from
            g_original.emplace(h, sl.current);  // keeps the first reading
            if (sl.current) g_lastGood[h] = sl.current;
            sl.original = g_original[h];
            g_partsTotal += (int)sl.items.size();

            // catalog vote (only matters if the catalog ids ever match the game's part hashes)
            int votes[256]{};
            int named = 0;
            for (uint32_t it : sl.items) if (const D::VehModItem* c = findItem(it)) { ++votes[c->subcat]; ++named; }
            int best = -1;
            for (int i = 0; i < 256; ++i) if (votes[i] && (best < 0 || votes[i] > votes[best])) best = i;
            constexpr int nSub = (int)(sizeof(D::kVehModSubcats) / sizeof(D::kVehModSubcats[0]));
            if (best >= 0 && best < nSub) sl.subcat = best;

            for (size_t i = 0; i < sl.items.size() && i < 3 && !sl.colour; ++i) sl.colour = paintRgb(sl.items[i]) >= 0;

            if (const char* key = slotKey(h)) {
                sl.key = key;
                sl.name = prettyKey(sl.key);
                sl.group = groupForKey(sl.key);
                ++g_namedSlots;
            } else if (sl.subcat >= 0) {
                sl.name = D::kVehModSubcats[sl.subcat].name;
                sl.group = D::kVehModSubcats[sl.subcat].group;
            } else {
                sl.group = sl.colour ? D::VMG_Paint : D::VMG_Other;
            }
            g_slots.push_back(std::move(sl));
        }
        // named slots first in each group, then the unnamed ones in game order
        std::stable_sort(g_slots.begin(), g_slots.end(), [](const Slot& a, const Slot& b) {
            if (a.group != b.group) return a.group < b.group;
            if (a.name.empty() != b.name.empty()) return !a.name.empty();
            return a.name < b.name;
        });
        int colourNo = 0, otherNo = 0;
        for (Slot& sl : g_slots) {
            if (!sl.name.empty()) continue;
            sl.name = sl.colour ? "Colour Slot " + std::to_string(++colourNo) : "Slot " + std::to_string(++otherNo);
        }
        for (size_t i = 0; i < g_slots.size(); ++i) {   // two slots of the same kind get numbered
            int k = 1;
            for (size_t j = i + 1; j < g_slots.size(); ++j)
                if (g_slots[j].name == g_slots[i].name) g_slots[j].name += " " + std::to_string(++k);
        }
        for (uint8_t g = 0; g < D::VMG_Count; ++g)
            for (const Slot& sl : g_slots) if (sl.group == g) { g_groups.push_back(g); break; }
        for (int i = 0; i < (int)g_slots.size(); ++i) if (g_slots[i].colour) g_paintView.push_back(i);
    }

    // factory looks: the game's own list for this car, plus our table's entries for this model
    gameList(kPresets, g_looks, "look", veh);
    for (const auto& p : data::kVehicleLookPresets)
        if (p.modelHash == g_model && std::find(g_looks.begin(), g_looks.end(), p.presetHash) == g_looks.end())
            g_looks.push_back(p.presetHash);

    if (!g_slots.empty()) {
        std::snprintf(g_status, sizeof(g_status), "%d slots (%d named) | %d parts | %d colour slots | %d looks",
                      (int)g_slots.size(), g_namedSlots, g_partsTotal, (int)g_paintView.size(), (int)g_looks.size());
        clog("scan model=%016llX: %s", (unsigned long long)g_model, g_status);
        // full slot list for the first scans: tools/gen_vehicle_slot_names.py reads these lines to name new slots
        if (g_scans <= 3) {
            for (const Slot& sl : g_slots)
                clog("  slot %08X %-28s %3d parts, fitted %08X %s [%s]", sl.hash, sl.name.c_str(), (int)sl.items.size(),
                     sl.current, describe(sl, sl.current).c_str(), D::kVehModGroupNames[sl.group]);
        }
        publishGroups();
        publishPaintSlots();
        onCarScanned();
    }
    publishLooks();

    // start every list at the top; tick() rebuilds the views from these
    setIdx(&ShadesState::custGroupIdx, 0);
    setIdx(&ShadesState::custPaintSlotIdx, 0);
    setIdx(&ShadesState::custLookIdx, 0);
    g_lastGroup = g_lastSlot = g_lastPart = g_lastPaintSlot = g_lastPaint = -1;
}

// ---- fitting --------------------------------------------------------------------------------------------------
// Playtests 2026-12-12: the 1-option "wheels" slot (975AC445) is empty on every car. Once a roll fits its part, the
// front Rims slot refuses every rim (and the front tyre goes with it) while the rear wheels keep working. The first
// customizer version never got that part to stick, which is why its random builds kept their tyres.
bool isWheelSlot(const Slot& sl) { return sl.key == "rims" || sl.key == "rims_rear" || sl.key == "tyres" || sl.key == "tyres_rear"; }
bool isFrontWheelSlot(const Slot& sl) { return sl.key == "rims" || sl.key == "tyres"; }
bool isWheelBlocker(const Slot& sl) { return sl.key == "wheels"; }
bool neverRandom(const Slot& sl) { return isWheelBlocker(sl) || sl.key == "tyre_presets" || sl.key == "tyre_presets_rear"; }
// Takes the "wheels" part off if the car has it; true when it did.
bool clearWheelBlocker() {
    for (Slot& b : g_slots) {
        if (!isWheelBlocker(b)) continue;
        const uint32_t cur = fittedIn(g_veh, b.hash);
        if (!cur || !ready(kRemoveItem)) return false;
        shvi::invoke<void>(kRemoveItem.hash, g_veh, (int)cur);
        b.current = 0;
        clog("wheel guard: took off the %s part %08X (it blocks the front rims)", b.name.c_str(), cur);
        return true;
    }
    return false;
}

// Asks the game for the part and queues a check: the game applies it a frame or more later.
// swapOld: the first build version's sequence (new part on, old part off, new part on again). Random Full Build
// needs it: with a plain ADD the tyres came off and stayed off (playtest 2026-12-12 02:39-02:43).
void fit(Slot& sl, uint32_t item, bool toast, int batch = 0, bool swapOld = false, bool counted = false) {
    const uint32_t before = sl.current;
    if (item == 0) {
        if (before && ready(kRemoveItem)) shvi::invoke<void>(kRemoveItem.hash, g_veh, (int)before);
    } else if (ready(kAddItem)) {
        preloadPart(item);
        shvi::invoke<void>(kAddItem.hash, g_veh, (int)item);
        if (swapOld && before && before != item && ready(kRemoveItem)) {
            shvi::invoke<void>(kRemoveItem.hash, g_veh, (int)before);
            shvi::invoke<void>(kAddItem.hash, g_veh, (int)item);
        }
    }
    sl.current = item;   // shown right away; the check corrects it if the game refuses
    // a newer request for the same slot replaces an older single one
    g_checks.erase(std::remove_if(g_checks.begin(), g_checks.end(),
                                  [&](const Check& c) { return c.slot == sl.hash && c.batch == 0; }), g_checks.end());
    Check c{ sl.hash, item, GetTickCount() + 350, 0, batch, toast };
    c.before = before;
    g_checks.push_back(c);
    if (batch && !counted) { Batch& b = g_batches[batch]; ++b.pending; ++b.total; }
}

// Random Build 2.0 fits its parts a few per frame. Asking for ~109 parts in one frame filled a fixed 111-entry
// table in the game about a second later (int3 at GAME+0x377A7CD, 2026-12-12 21:44).
struct Spread { uint32_t slot; uint32_t item; int batch; };
std::vector<Spread> g_spread;
constexpr size_t kSpreadPerFrame = 8;

void batchPartDone(int batch, bool ok);

// A new roll replaces whatever the last one has not fitted yet.
void dropSpread() {
    for (const Spread& q : g_spread) {
        auto b = g_batches.find(q.batch);
        if (b == g_batches.end()) continue;
        --b->second.total;
        if (--b->second.pending <= 0) g_batches.erase(b);
    }
    g_spread.clear();
}
void forgetSpread() { g_spread.clear(); }   // the batches are cleared by the caller
void queueSpread(Slot& sl, uint32_t item, int batch) {
    g_spread.push_back(Spread{ sl.hash, item, batch });
    Batch& b = g_batches[batch];
    ++b.pending; ++b.total;
}
void processSpread() {
    size_t n = 0;
    while (!g_spread.empty() && n < kSpreadPerFrame) {
        const Spread q = g_spread.front();
        g_spread.erase(g_spread.begin());
        Slot* sl = slotByHash(q.slot);
        if (!sl) { batchPartDone(q.batch, false); continue; }
        fit(*sl, q.item, false, q.batch, true, true);
        ++n;
    }
}
int newBatch(const char* what) {
    const int id = g_nextBatch++;
    g_batches[id].what = what;
    return id;
}
void finishBatchIfEmpty(int id) {   // a batch that queued nothing
    auto it = g_batches.find(id);
    if (it != g_batches.end() && it->second.total == 0) g_batches.erase(it);
}

void recordRoll(int took, int total);   // Unhinged roll log (defined after presetsDir)

void batchPartDone(int batch, bool ok) {
    auto b = g_batches.find(batch);
    if (b == g_batches.end()) return;
    b->second.ok += ok;
    if (--b->second.pending <= 0) {
        if (b->second.what == "Random build 2.0") recordRoll(b->second.ok, b->second.total);
        clog("%s: %d of %d parts took", b->second.what.c_str(), b->second.ok, b->second.total);
        pushToast(b->second.what + ": " + std::to_string(b->second.ok) + " of " +
                  std::to_string(b->second.total) + " parts fitted");
        g_batches.erase(b);
    }
}

void processChecks(DWORD now) {
    if (g_checks.empty()) return;
    bool any = false;
    std::vector<Check> requeue;   // added after the loop: push_back here would move the element `c` refers to
    for (size_t i = 0; i < g_checks.size();) {
        Check& c = g_checks[i];
        if ((int)(now - c.due) < 0) { ++i; continue; }
        Slot* sl = slotByHash(c.slot);
        if (!sl) { g_checks.erase(g_checks.begin() + i); continue; }
        const uint32_t cur = fittedIn(g_veh, c.slot);
        const bool ok = c.item ? cur == c.item : cur == 0;
        if (!ok && c.tries < 2) { ++c.tries; c.due = now + 400; ++i; continue; }
        sl->current = cur;
        any = true;
        if (ok && cur && isWheelSlot(*sl)) g_lastGood[c.slot] = cur;
        // wheel guard: asking for a rim or tyre must never leave that wheel bare. Once no newer request is waiting on
        // the slot (spam-rolling), take off the part that blocks the front rims, then try the part that was asked
        // for again, then the last rim/tyre that was on, then the car's original.
        if (!ok && cur == 0 && c.item && isWheelSlot(*sl) && c.guard < 3) {
            bool newer = false;
            for (size_t j = 0; j < g_checks.size(); ++j) if (j != i && g_checks[j].slot == c.slot) newer = true;
            for (const Check& q : requeue) if (q.slot == c.slot) newer = true;
            if (!newer && ready(kAddItem)) {
                clearWheelBlocker();
                uint32_t put = 0;
                int stage = c.guard;
                while (!put && stage < 3) {
                    ++stage;
                    const auto lg = g_lastGood.find(c.slot);
                    const uint32_t cand = stage == 1 ? c.item : stage == 2 ? (lg != g_lastGood.end() ? lg->second : 0u) : sl->original;
                    if (cand && (stage == 1 || cand != c.item)) put = cand;
                }
                if (put) {
                    preloadPart(put);
                    shvi::invoke<void>(kAddItem.hash, g_veh, (int)put);
                    sl->current = put;
                    clog("wheel guard %s: left bare, fitting %08X %s (%s)", sl->name.c_str(), put, describe(*sl, put).c_str(),
                         stage == 1 ? "the part asked for, again" : stage == 2 ? "the last one that was on" : "the original");
                    Check g{ c.slot, put, now + 450, 0, 0, false };
                    g.guard = stage;
                    requeue.push_back(g);
                } else {
                    clog("wheel guard %s: left bare and there is no earlier part to put back", sl->name.c_str());
                }
            }
        }
        const std::string want = describe(*sl, c.item);
        if (ok) clog("fit %s: %08X %s -> took", sl->name.c_str(), c.item, want.c_str());
        else clog("fit %s: %08X %s -> REFUSED, slot shows %08X %s", sl->name.c_str(), c.item, want.c_str(), cur,
                  describe(*sl, cur).c_str());
        if (c.toast)
            pushToast(ok ? (c.item ? sl->name + ": " + want : sl->name + " emptied")
                         : sl->name + ": the game refused that part (it may need another part first)");
        if (c.batch) batchPartDone(c.batch, ok);
        g_checks.erase(g_checks.begin() + i);
    }
    g_checks.insert(g_checks.end(), requeue.begin(), requeue.end());
    if (any) refreshLabels(false);
}

bool needCar(bool inVeh, Vehicle veh) {
    if (!inVeh || !veh.valid() || !N::ENTITY::DOES_ENTITY_EXIST(veh)) { pushToast("Get in a vehicle first"); return false; }
    if (!g_have || veh != g_veh) scan(veh);
    if (g_slots.empty()) { pushToast(std::string("Customizer: ") + g_status); return false; }
    return true;
}

std::string presetsDir() {
    HMODULE hm = nullptr;
    char path[MAX_PATH]{};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&presetsDir), &hm) && hm &&
        GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
        std::string dir(path);
        const size_t sl = dir.find_last_of("\\/");
        if (sl != std::string::npos) dir.resize(sl + 1);
        dir += "ShadesPresets";
        CreateDirectoryA(dir.c_str(), nullptr);
        return dir;
    }
    return ".";
}
std::string buildsFile() { return presetsDir() + "\\vehicle_builds.txt"; }

// ---- unhinged roll log ------------------------------------------------------------------------------------------
// Every finished Random Build 2.0 is written to ShadesPresets\unhinged_rolls.txt the moment its last part is
// checked:  roll <id> <date> <time> <model> <took>/<asked> <slot:part ...>   (same slot:part pairs as a saved build)
// Later lines say what the build lived through:  ok <id> alive60  (game still running 60 s later) and
// ok <id> left  (the player got out of the car and the game was still running 8 s later: the 22:12 crash point).
// A roll with no "ok" line is one the game did not survive. The unhinged build library is made from the others.
struct RollWatch { std::string id; DWORD at = 0, exitAt = 0; bool alive60 = false, left = false; };
RollWatch g_roll;
int g_rollSeq = 0;
std::string rollsFile() { return presetsDir() + "\\unhinged_rolls.txt"; }
void appendRollLine(const std::string& line) {
    std::ofstream out(rollsFile(), std::ios::app);
    out << line << "\n";
}
void recordRoll(int took, int total) {
    if (!g_have || g_slots.empty()) return;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char head[128];
    std::snprintf(head, sizeof(head), "%04d%02d%02d-%02d%02d%02d-%d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                  st.wSecond, ++g_rollSeq);
    g_roll = RollWatch{};
    g_roll.id = head;
    g_roll.at = GetTickCount();
    std::ostringstream o;
    std::snprintf(head, sizeof(head), " %04d-%02d-%02d %02d:%02d:%02d %016llX %d/%d", st.wYear, st.wMonth, st.wDay, st.wHour,
                  st.wMinute, st.wSecond, (unsigned long long)g_model, took, total);
    o << "roll " << g_roll.id << head;
    for (const Slot& sl : g_slots) {
        if (!sl.current) continue;
        char b[24];
        std::snprintf(b, sizeof(b), " %08X:%08X", sl.hash, sl.current);
        o << b;
    }
    appendRollLine(o.str());
    clog("unhinged roll %s written to ShadesPresets\\unhinged_rolls.txt", g_roll.id.c_str());
}
void rollWatch(DWORD now, bool car) {
    if (g_roll.id.empty()) return;
    if (!g_roll.alive60 && now - g_roll.at >= 60000) {
        g_roll.alive60 = true;
        appendRollLine("ok " + g_roll.id + " alive60");
    }
    if (!car && !g_roll.exitAt) g_roll.exitAt = now | 1;
    if (g_roll.exitAt && !g_roll.left && now - g_roll.exitAt >= 8000) {
        g_roll.left = true;
        appendRollLine("ok " + g_roll.id + " left");
        clog("unhinged roll %s: survived leaving the car", g_roll.id.c_str());
    }
    if (g_roll.alive60 && g_roll.left) g_roll.id.clear();
}

// ---- Random Build 2.0 (experimental): parts from every vehicle -----------------------------------------------
// The game keeps one global table of every mod item of every vehicle (rage::readAllVehicleModItems). Which record
// field holds the slot is found on the spot: the parts this car lists for each of its slots are looked up in the
// table and the dword offset that holds the slot hash in nearly all of them wins. Then every slot gets a pool of
// every part in the game for that slot. The add path (0x3D1E490 -> 0x3D1E560) only checks "already fitted /
// already pending", so foreign parts are queued like any other; whether the car shows them is what the log tells.
struct GlobalPool { bool tried = false, ok = false; std::string source; int items = 0; std::unordered_map<uint32_t, std::vector<uint32_t>> bySlot; };
GlobalPool g_pool;

// Where a record keeps its slot: o1 < 0 -> the dword at k in the record; o2 < 0 -> the dword at k of the block a
// pointer at o1 points to; else one pointer further (o1 -> o2 -> k). Playtest 04:51: no dword in the record itself
// holds the slot hash, only pointers (+0x10, +0x30, +0x50), so the search follows them up to two levels.
struct SlotPath { int o1 = -1, o2 = -1, k = -1; };
bool looksPtr(uint64_t v) { return v > 0x10000ull && v < 0x00007FFFFFFFFFFFull && (v & 7) == 0; }
bool readSlotVia(const uint8_t* rec, const SlotPath& p, uint32_t& out) {
    if (p.o1 < 0) { std::memcpy(&out, rec + p.k, 4); return true; }
    uint64_t a = 0;
    std::memcpy(&a, rec + p.o1, 8);
    if (!looksPtr(a)) return false;
    if (p.o2 >= 0) {
        uint64_t b = 0;
        if (!E::safeReadBytes((uintptr_t)a + (uintptr_t)p.o2, &b, 8) || !looksPtr(b)) return false;
        a = b;
    }
    return E::safeReadBytes((uintptr_t)a + (uintptr_t)p.k, &out, 4);
}

// Every part of every car the menu has scanned, by slot (ShadesPresets\vehicle_part_library.txt). Fallback pool.
std::string libraryFile() { return presetsDir() + "\\vehicle_part_library.txt"; }
std::unordered_map<uint32_t, std::vector<uint32_t>> loadLibrary() {
    std::unordered_map<uint32_t, std::vector<uint32_t>> lib;
    std::ifstream in(libraryFile());
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        std::string hs;
        if (!(iss >> hs)) continue;
        const uint32_t slot = (uint32_t)std::strtoul(hs.c_str(), nullptr, 16);
        auto& v = lib[slot];
        while (iss >> hs) v.push_back((uint32_t)std::strtoul(hs.c_str(), nullptr, 16));
    }
    for (auto& kv : lib) { std::sort(kv.second.begin(), kv.second.end()); kv.second.erase(std::unique(kv.second.begin(), kv.second.end()), kv.second.end()); }
    return lib;
}
void addCarToLibrary() {
    auto lib = loadLibrary();
    size_t before = 0, after = 0;
    for (const auto& kv : lib) before += kv.second.size();
    for (const Slot& sl : g_slots) { auto& v = lib[sl.hash]; v.insert(v.end(), sl.items.begin(), sl.items.end()); }
    std::ofstream out(libraryFile(), std::ios::trunc);
    for (auto& kv : lib) {
        std::sort(kv.second.begin(), kv.second.end());
        kv.second.erase(std::unique(kv.second.begin(), kv.second.end()), kv.second.end());
        after += kv.second.size();
        char b[16];
        std::snprintf(b, sizeof(b), "%08X", kv.first);
        out << b;
        for (uint32_t it : kv.second) { std::snprintf(b, sizeof(b), " %08X", it); out << b; }
        out << "\n";
    }
    if (after > before) clog("part library: +%d parts from this car (%d parts over %d slots)", (int)(after - before), (int)after, (int)lib.size());
}

void onCarScanned() {
    addCarToLibrary();
    if (g_pool.source == "every car scanned so far") g_pool = GlobalPool{};   // pick the new car's parts up next roll
}

bool buildGlobalPool() {
    if (g_pool.tried) return g_pool.ok;
    if (g_slots.empty()) return false;
    g_pool.tried = true;
    constexpr size_t RB = 0x80;
    std::vector<uint32_t> hashes;
    std::vector<uint8_t> recs;
    const int n = R::readAllVehicleModItems(hashes, recs, RB);
    std::unordered_map<uint32_t, size_t> idx;
    if (n > 0) { idx.reserve((size_t)n * 2); for (size_t i = 0; i < hashes.size(); ++i) idx.emplace(hashes[i], i); }

    // samples: up to 3 parts per slot of this car, as (slot hash, record)
    std::vector<std::pair<uint32_t, const uint8_t*>> samples;
    for (const Slot& sl : g_slots)
        for (size_t k = 0; k < sl.items.size() && k < 3; ++k) {
            const auto f = idx.find(sl.items[k]);
            if (f != idx.end()) samples.emplace_back(sl.hash, &recs[f->second * RB]);
        }
    // every path that holds the slot hash, counted once per sample
    std::map<std::tuple<int, int, int>, int> votes;
    for (const auto& sm : samples) {
        std::set<std::tuple<int, int, int>> hit;
        const uint8_t* r = sm.second;
        for (int k = 0; k < (int)RB; k += 4) { uint32_t v; std::memcpy(&v, r + k, 4); if (v == sm.first) hit.insert({ -1, -1, k }); }
        for (int o1 = 0; o1 < (int)RB; o1 += 8) {
            uint64_t a = 0;
            std::memcpy(&a, r + o1, 8);
            if (!looksPtr(a)) continue;
            uint8_t blk[0x80];
            if (!E::safeReadBytes((uintptr_t)a, blk, sizeof(blk))) continue;
            for (int k = 0; k < (int)sizeof(blk); k += 4) { uint32_t v; std::memcpy(&v, blk + k, 4); if (v == sm.first) hit.insert({ o1, -1, k }); }
            for (int o2 = 0; o2 < 0x40; o2 += 8) {
                uint64_t b = 0;
                std::memcpy(&b, blk + o2, 8);
                if (!looksPtr(b)) continue;
                uint8_t blk2[0x60];
                if (!E::safeReadBytes((uintptr_t)b, blk2, sizeof(blk2))) continue;
                for (int k = 0; k < (int)sizeof(blk2); k += 4) { uint32_t v; std::memcpy(&v, blk2 + k, 4); if (v == sm.first) hit.insert({ o1, o2, k }); }
            }
        }
        for (const auto& h : hit) ++votes[h];
    }
    std::tuple<int, int, int> best{ -1, -1, -1 };
    int bestVotes = 0;
    for (const auto& kv : votes) if (kv.second > bestVotes) { bestVotes = kv.second; best = kv.first; }
    const SlotPath path{ std::get<0>(best), std::get<1>(best), std::get<2>(best) };
    clog("2.0: global part table has %d parts; %d samples from this car; best slot path o1=%d o2=%d k=0x%X matched %d", n,
         (int)samples.size(), path.o1, path.o2, path.k, bestVotes);

    if (n > 0 && samples.size() >= 10 && bestVotes * 10 >= (int)samples.size() * 8) {
        for (size_t i = 0; i < hashes.size(); ++i) {
            uint32_t slot = 0;
            if (readSlotVia(&recs[i * RB], path, slot) && slot) g_pool.bySlot[slot].push_back(hashes[i]);
        }
        g_pool.items = n;
        g_pool.source = "every part in the game";
    } else {
        // fallback: every part of every car scanned so far (grows with each new car the customizer reads)
        g_pool.bySlot = loadLibrary();
        for (const auto& kv : g_pool.bySlot) g_pool.items += (int)kv.second.size();
        g_pool.source = "every car scanned so far";
        clog("2.0: slot field not found in the game's table - using the part library of every scanned car (%d parts)", g_pool.items);
        if (n > 0 && !samples.empty()) {
            std::string hx;
            char b[4];
            for (size_t o = 0; o < RB; ++o) { std::snprintf(b, sizeof(b), "%02X", samples[0].second[o]); hx += b; if (o % 4 == 3) hx += ' '; }
            clog("2.0: sample record (slot %08X): %s", samples[0].first, hx.c_str());
        }
    }
    if (g_pool.bySlot.empty()) return false;
    g_pool.ok = true;
    int bigger = 0, extra = 0;
    for (const Slot& sl : g_slots) {
        const auto p = g_pool.bySlot.find(sl.hash);
        if (p != g_pool.bySlot.end() && p->second.size() > sl.items.size()) { ++bigger; extra += (int)(p->second.size() - sl.items.size()); }
    }
    clog("2.0: pool = %s: %d slots; %d of this car's slots get parts from other vehicles (+%d parts)", g_pool.source.c_str(),
         (int)g_pool.bySlot.size(), bigger, extra);
    return true;
}

// ---- attached props and body swap (Random Build 3.0) ------------------------------------------------------------
// Props and swapped bodies are menu-made entities attached to the car. The game does not save them, so they cannot
// damage a save; Shades Garage stores them and puts them back. One car carries tracked props at a time.
struct Prop { int kind = 3; uint32_t model = 0; Vec3 off{}, rot{}; Entity ent{}; };   // kind 3 = prop, 0 = vehicle body
struct PropDone { int tag; Entity ent; bool ok; };
std::vector<Prop> g_props;
Vehicle g_propCar{};
bool g_bodyHidden = false;
int  g_propGen = 1;
std::mutex g_propMx;
std::vector<PropDone> g_propDone;
constexpr int kPropTagBase = 91000;   // tag = base + generation * 64 + index
constexpr int kMaxProps = 32;

void onPropSpawned(int tag, shvi::Entity ent, bool ok, uint32_t, const std::string&) {
    std::lock_guard<std::mutex> l(g_propMx);
    g_propDone.push_back({ tag - kPropTagBase, ent, ok });
}

void clearProps(bool quiet = true) {
    int n = 0;
    for (Prop& pr : g_props)
        if (pr.ent.valid() && N::ENTITY::DOES_ENTITY_EXIST(pr.ent)) { shades::xnat::deleteEntity(pr.ent); ++n; }
    if (g_bodyHidden && g_propCar.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_propCar)) N::ENTITY::SET_ENTITY_VISIBLE(g_propCar, true);
    g_bodyHidden = false;
    g_props.clear();
    g_propCar = Vehicle{};
    g_propGen = g_propGen % 500 + 1;   // late spawns of the old set are deleted when they arrive
    if (!quiet) pushToast(n ? "Removed " + std::to_string(n) + " attached prop(s)" : std::string("No attached props"));
}

// Asks the spawner for every entry of `list` and attaches each to `car` when it arrives.
void attachProps(Vehicle car, const std::vector<Prop>& list) {
    if (car != g_propCar) clearProps();
    g_propCar = car;
    const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(car, true);
    for (const Prop& src : list) {
        if ((int)g_props.size() >= kMaxProps) break;
        const int idx = (int)g_props.size();
        if (!spawner::enqueueSceneSpawn(src.kind, src.model, Vec3(at.x, at.y, at.z + 6.f + idx * 0.5f), 0.f,
                                        kPropTagBase + g_propGen * 64 + idx, &onPropSpawned)) continue;
        Prop pr = src;
        pr.ent = Entity{};
        g_props.push_back(pr);
    }
}

void processProps() {
    std::vector<PropDone> done;
    { std::lock_guard<std::mutex> l(g_propMx); done.swap(g_propDone); }
    for (PropDone& d : done) {
        const int gen = d.tag / 64, idx = d.tag % 64;
        const bool live = d.ok && d.ent.valid() && N::ENTITY::DOES_ENTITY_EXIST(d.ent);
        const bool wanted = gen == g_propGen && idx >= 0 && idx < (int)g_props.size() && g_propCar.valid() &&
                            N::ENTITY::DOES_ENTITY_EXIST(g_propCar);
        if (!live) continue;
        if (!wanted) { shades::xnat::deleteEntity(d.ent); continue; }
        Prop& pr = g_props[(size_t)idx];
        N::ENTITY::SET_ENTITY_COLLISION(d.ent, false, false, false);
        N::ENTITY::ATTACH_ENTITY_TO_ENTITY(d.ent, g_propCar, 0, pr.off, pr.rot, false, false, false, true, 2);
        pr.ent = d.ent;
        if (pr.kind == 0 && !g_bodyHidden) { N::ENTITY::SET_ENTITY_VISIBLE(g_propCar, false); g_bodyHidden = true; }
    }
    if (g_propCar.valid() && !N::ENTITY::DOES_ENTITY_EXIST(g_propCar)) clearProps();   // the car is gone
}

float frand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng()); }

// Random everyday props on the roof, bonnet, boot, sides and bumpers.
bool rollProps(Vehicle car, int count) {
    static std::vector<std::pair<uint32_t, std::string>> pool;
    if (pool.empty()) {
        static const char* const kw[] = { "cone", "barrel", "chair", "sign", "crate", "box", "bin", "tv", "lamp", "plant",
            "bottle", "tyre", "tire", "cooler", "ball", "toilet", "guitar", "surf", "bench", "table", "umbrella", "flag",
            "trolley", "cart", "fridge", "speaker", "duck", "flamingo", "statue", "mannequin", "hydrant", "mailbox",
            "bbq", "grill", "ladder", "sofa", "couch", "bed", "bucket", "skate", "board", "wheel", "engine", "exhaust" };
        spawner::collectModelsByKeywords(3, kw, (int)(sizeof(kw) / sizeof(kw[0])), "", pool);
    }
    if (pool.empty()) { pushToast("Props: the prop list isn't read yet - open Spawn Props once, then roll again"); return false; }
    std::vector<Prop> list;
    for (int i = 0; i < count; ++i) {
        Prop pr;
        pr.kind = 3;
        pr.model = pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng())].first;
        switch (std::uniform_int_distribution<int>(0, 5)(rng())) {
            case 0:  pr.off = Vec3(frand(-0.6f, 0.6f), frand(-1.0f, 0.6f), frand(1.35f, 1.6f)); break;                 // roof
            case 1:  pr.off = Vec3(frand(-0.6f, 0.6f), frand(1.3f, 2.1f), frand(0.85f, 1.05f)); break;                 // bonnet
            case 2:  pr.off = Vec3(frand(-0.6f, 0.6f), frand(-2.2f, -1.5f), frand(0.9f, 1.1f)); break;                 // boot
            case 3:  pr.off = Vec3(frand(0.f, 1.f) < 0.5f ? -1.05f : 1.05f, frand(-1.6f, 1.6f), frand(0.4f, 1.0f)); break;   // sides
            case 4:  pr.off = Vec3(frand(-0.7f, 0.7f), 2.5f, frand(0.3f, 0.7f)); break;                                // front bumper
            default: pr.off = Vec3(frand(-0.7f, 0.7f), -2.5f, frand(0.3f, 0.8f)); break;                               // rear bumper
        }
        pr.rot = Vec3(frand(-0.5f, 0.5f), frand(-0.5f, 0.5f), frand(-3.14f, 3.14f));
        list.push_back(pr);
    }
    if (car == g_propCar) clearProps();   // a new roll replaces the last one
    attachProps(car, list);
    clog("props: asked for %d attached props on this car (%d queued)", count, (int)g_props.size());
    return true;
}

// The car wears another vehicle's body: that vehicle is attached to it with no collision and the car is hidden.
bool bodySwap(Vehicle car, int choice) {
    static const char* const names[] = { "train", "bus", "truck", "boat", "plane", "heli", "tank", "" };
    static const char* const kwTrain[] = { "train", "loco", "freight", "tram", "metro" };
    static const char* const kwBus[] = { "bus", "coach" };
    static const char* const kwTruck[] = { "truck", "hauler", "phantom", "packer", "semi" };
    static const char* const kwBoat[] = { "boat", "yacht", "ship", "tug" };
    static const char* const kwPlane[] = { "plane", "jet", "cargo" };
    static const char* const kwHeli[] = { "heli", "chopper", "maverick" };
    static const char* const kwTank[] = { "tank", "apc" };
    static const char* const kwAny[] = { "" };
    const char* const* kws[] = { kwTrain, kwBus, kwTruck, kwBoat, kwPlane, kwHeli, kwTank, kwAny };
    const int counts[] = { 5, 2, 5, 4, 3, 3, 2, 1 };
    choice = std::clamp(choice, 0, 7);
    std::vector<std::pair<uint32_t, std::string>> found;
    spawner::collectModelsByKeywords(0, kws[choice], counts[choice], "", found);
    if (found.empty()) {
        pushToast(std::string("Body swap: no ") + (names[choice][0] ? names[choice] : "vehicle") +
                  " model in the live vehicle list (open Spawn Vehicles once and try again)");
        return false;
    }
    const auto& pick = found[std::uniform_int_distribution<size_t>(0, found.size() - 1)(rng())];
    clearProps();
    Prop pr;
    pr.kind = 0;
    pr.model = pick.first;
    attachProps(car, { pr });
    clog("body swap: this car wears %s (%08X)", pick.second.c_str(), pick.first);
    pushToast("Body swap: " + pick.second + " - Remove Props & Body puts the car back");
    return true;
}

// ---- Shades Garage: 20 saved vehicles (model + every part + props), spawned back as they were -----------------------
// ShadesPresets\shades_garage.txt, one line per slot:
//   car <slot> <model16> <name_with_underscores> <slot:part ...> <@kind,model,ox,oy,oz,rx,ry,rz ...>
constexpr int kGarageSlots = 20;
constexpr int kGarageTagBase = 90000;
struct GarageCar { uint64_t model = 0; std::string name; std::vector<std::pair<uint32_t, uint32_t>> parts; std::vector<Prop> props; };
std::string garageFile() { return presetsDir() + "\\shades_garage.txt"; }
std::map<int, GarageCar> g_garage;
bool g_garageRead = false;
struct GarageApply { bool active = false; Vehicle veh{}; GarageCar car; int slot = 0; DWORD until = 0; } g_garageApply;
std::vector<PropDone> g_garageDone;   // spawned garage cars (same lock as props)

void onGarageSpawned(int tag, shvi::Entity ent, bool ok, uint32_t, const std::string&) {
    std::lock_guard<std::mutex> l(g_propMx);
    g_garageDone.push_back({ tag - kGarageTagBase, ent, ok });
}

void garageLabels() {
    std::vector<std::string> v;
    for (int i = 1; i <= kGarageSlots; ++i) {
        const auto it = g_garage.find(i);
        std::string l = "#" + std::to_string(i) + " ";
        if (it == g_garage.end()) l += "(empty)";
        else {
            int fitted = 0;
            for (const auto& pp : it->second.parts) if (pp.second) ++fitted;
            l += it->second.name + " - " + std::to_string(fitted) + " parts";
            if (!it->second.props.empty()) l += ", " + std::to_string(it->second.props.size()) + " props";
        }
        v.push_back(l);
    }
    publish(g_garageLabels, v);
}

void garageRead() {
    if (g_garageRead) return;
    g_garageRead = true;
    g_garage.clear();
    std::ifstream in(garageFile());
    std::string ln;
    while (std::getline(in, ln)) {
        std::istringstream is(ln);
        std::string tag, model, tok;
        int slot = 0;
        GarageCar c;
        if (!(is >> tag >> slot >> model >> c.name) || tag != "car" || slot < 1 || slot > kGarageSlots) continue;
        c.model = std::strtoull(model.c_str(), nullptr, 16);
        std::replace(c.name.begin(), c.name.end(), '_', ' ');
        while (is >> tok) {
            if (tok[0] == '@') {
                Prop pr;
                unsigned m = 0;
                if (sscanf_s(tok.c_str(), "@%d,%x,%f,%f,%f,%f,%f,%f", &pr.kind, &m, &pr.off.x, &pr.off.y, &pr.off.z,
                             &pr.rot.x, &pr.rot.y, &pr.rot.z) == 8) { pr.model = m; c.props.push_back(pr); }
            } else {
                unsigned a = 0, b = 0;
                if (sscanf_s(tok.c_str(), "%x:%x", &a, &b) == 2) c.parts.push_back({ a, b });
            }
        }
        if (c.model) g_garage[slot] = std::move(c);
    }
    garageLabels();
}

bool garageWrite() {
    std::ofstream out(garageFile(), std::ios::trunc);
    for (const auto& kv : g_garage) {
        const GarageCar& c = kv.second;
        std::string nm = c.name.empty() ? "vehicle" : c.name;
        std::replace(nm.begin(), nm.end(), ' ', '_');
        char b[96];
        std::snprintf(b, sizeof(b), "car %d %016llX ", kv.first, (unsigned long long)c.model);
        out << b << nm;
        for (const auto& pp : c.parts) { std::snprintf(b, sizeof(b), " %08X:%08X", pp.first, pp.second); out << b; }
        for (const Prop& pr : c.props) {
            std::snprintf(b, sizeof(b), " @%d,%08X,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", pr.kind, pr.model, pr.off.x, pr.off.y,
                          pr.off.z, pr.rot.x, pr.rot.y, pr.rot.z);
            out << b;
        }
        out << "\n";
    }
    return (bool)out;
}

// The spawned garage car has been read: fit every saved part (parts from other vehicles included, as Random Build
// 2.0 fits them) and put the props back.
void garageApplyNow() {
    GarageApply& a = g_garageApply;
    a.active = false;
    const int b = newBatch(("Garage #" + std::to_string(a.slot)).c_str());
    clearWheelBlocker();
    int foreign = 0, missing = 0;
    for (const auto& pp : a.car.parts) {
        Slot* sl = slotByHash(pp.first);
        if (!sl) { ++missing; continue; }
        if (sl->current == pp.second) continue;
        if (isWheelBlocker(*sl) && pp.second) continue;                      // would block the front rims
        if (isFrontWheelSlot(*sl) && pp.second == 0 && sl->current) continue;   // saved while bare
        if (pp.second && std::find(sl->items.begin(), sl->items.end(), pp.second) == sl->items.end()) ++foreign;
        queueSpread(*sl, pp.second, b);
    }
    const auto bt = g_batches.find(b);
    const int queued = bt == g_batches.end() ? 0 : bt->second.total;
    finishBatchIfEmpty(b);
    if (foreign > 0) savebackup::noteForeignPart();
    if (!a.car.props.empty()) attachProps(a.veh, a.car.props);
    clog("garage %d: %d parts asked (%d from other vehicles, %d slots this car lacks), %d props", a.slot, queued, foreign,
         missing, (int)a.car.props.size());
    pushToast("Garage #" + std::to_string(a.slot) + ": " + a.car.name + " - fitting " + std::to_string(queued) + " parts");
    refreshLabels(true);
}

void garageTick(DWORD now) {
    garageRead();
    std::vector<PropDone> done;
    { std::lock_guard<std::mutex> l(g_propMx); done.swap(g_garageDone); }
    for (PropDone& d : done) {
        if (!d.ok || !d.ent.valid() || !N::ENTITY::DOES_ENTITY_EXIST(d.ent)) { pushToast("Garage: the vehicle could not be spawned"); g_garageApply.active = false; continue; }
        if (!g_garageApply.active || d.tag != g_garageApply.slot) continue;
        g_garageApply.veh = d.ent;
        g_garageApply.until = now + 20000;
        N::PED::SET_PED_INTO_VEHICLE(N::PLAYER::PLAYER_PED_ID(), g_garageApply.veh, -1);
    }
    if (g_garageApply.active && g_garageApply.until && (int)(now - g_garageApply.until) > 0) {
        g_garageApply.active = false;
        pushToast("Garage: the car was spawned but its parts could not be fitted (get in it and load again)");
    }
}

} // namespace

// ---- per frame ------------------------------------------------------------------------------------------------
void tick(const ShadesState& s, Vehicle veh, bool inVeh, HudSnapshot& snap) {
    const DWORD now = GetTickCount();
    const bool car = inVeh && veh.valid() && N::ENTITY::DOES_ENTITY_EXIST(veh);
    rollWatch(now, car);
    processReleases(now);   // also with no car: parts preloaded for the last one still have to go
    processProps();
    garageTick(now);
    if (!car) {
        if (g_have || g_waitMenuNoted) clearVehicle("Get in a vehicle");
        g_waitMenuNoted = false;
    } else if (!g_have || veh != g_veh) {
        // read the part lists only while the menu is open: nothing runs for players who never use it
        if (shades::g_menuOpen.load() || (g_garageApply.active && veh == g_garageApply.veh)) { g_waitMenuNoted = false; scan(veh); }
        else {
            // A different car with the menu closed: drop the last car's lists first, so a spread or part check queued
            // for it cannot go on calling part natives on a vehicle you already left.
            if (g_have) clearVehicle("Open the menu to read this vehicle");
            if (!g_waitMenuNoted) { g_waitMenuNoted = true; std::snprintf(g_status, sizeof(g_status), "Open the menu to read this vehicle"); }
        }
    }

    if (g_garageApply.active && g_have && car && veh == g_garageApply.veh && !g_slots.empty()) garageApplyNow();

    if (g_have && !g_slots.empty()) {
        // category -> slot -> part (index 0 = empty slot)
        const int gi = g_groups.empty() ? 0 : std::clamp(s.custGroupIdx, 0, (int)g_groups.size() - 1);
        int forcedSlot = -1;
        if (gi != g_lastGroup) {
            g_lastGroup = gi;
            rebuildSlotView(gi);
            publishSlots();
            forcedSlot = 0;
            setIdx(&ShadesState::custSlotIdx, 0);
            g_lastSlot = -1;
        }
        const int si = forcedSlot >= 0 ? forcedSlot
                                       : std::clamp(s.custSlotIdx, 0, std::max(0, (int)g_slotView.size() - 1));
        if (si != g_lastSlot) {
            g_lastSlot = si;
            publishParts(si);
            const Slot* sl = viewSlot(g_slotView, si);
            g_lastPart = sl ? itemIndex(*sl, sl->current) : 0;
            setIdx(&ShadesState::custPartIdx, g_lastPart);
            g_pendingPart = -1;
        } else if (s.custPartIdx != g_lastPart) {
            g_lastPart = s.custPartIdx;
            if (s.custLivePreview) { g_pendingPart = g_lastPart; g_pendingAt = now + 220; }
        }

        // colour slot -> colour
        const int pi = std::clamp(s.custPaintSlotIdx, 0, std::max(0, (int)g_paintView.size() - 1));
        if (pi != g_lastPaintSlot) {
            g_lastPaintSlot = pi;
            publishPaints(pi);
            const Slot* sl = viewSlot(g_paintView, pi);
            g_lastPaint = sl ? itemIndex(*sl, sl->current) : 0;
            setIdx(&ShadesState::custPaintIdx, g_lastPaint);
            g_pendingPaint = -1;
        } else if (s.custPaintIdx != g_lastPaint) {
            g_lastPaint = s.custPaintIdx;
            if (s.custLivePreview) { g_pendingPaint = g_lastPaint; g_pendingAt = now + 220; }
        }

        // Live Preview: fit once the cycler rests for a moment (fast scrolling streams only the last part)
        if ((g_pendingPart >= 0 || g_pendingPaint >= 0) && (int)(now - g_pendingAt) >= 0) {
            if (g_pendingPart >= 0) {
                if (Slot* sl = viewSlot(g_slotView, g_lastSlot)) {
                    const int k = g_pendingPart;
                    if (k >= 0 && k <= (int)sl->items.size()) fit(*sl, k ? sl->items[k - 1] : 0u, false);
                }
                g_pendingPart = -1;
            }
            if (g_pendingPaint >= 0) {
                if (Slot* sl = viewSlot(g_paintView, g_lastPaintSlot)) {
                    const int k = g_pendingPaint;
                    if (k >= 0 && k <= (int)sl->items.size()) fit(*sl, k ? sl->items[k - 1] : 0u, false);
                }
                g_pendingPaint = -1;
            }
            refreshLabels(false);
        }
        processSpread();
        processChecks(now);
    }

    std::snprintf(snap.custStatus, sizeof(snap.custStatus), "%s", g_status);
    const Slot* ps = viewSlot(g_slotView, g_lastSlot);
    if (ps) std::snprintf(snap.custSlotInfo, sizeof(snap.custSlotInfo), "%s: %s", ps->name.c_str(), describe(*ps, ps->current).c_str());
    else std::snprintf(snap.custSlotInfo, sizeof(snap.custSlotInfo), "-");
    const Slot* cs = viewSlot(g_paintView, g_lastPaintSlot);
    if (cs) std::snprintf(snap.custPaintInfo, sizeof(snap.custPaintInfo), "%s: %s", cs->name.c_str(), describe(*cs, cs->current).c_str());
    else std::snprintf(snap.custPaintInfo, sizeof(snap.custPaintInfo), "-");
}

// ---- actions --------------------------------------------------------------------------------------------------
bool handleAction(ActionId act, ShadesState& s, Vehicle veh, bool inVeh) {
    switch (act) {
    case ActionId::CustScan:
        if (!inVeh || !veh.valid()) { pushToast("Get in a vehicle first"); return true; }
        scan(veh);
        pushToast(std::string("Customizer: ") + g_status);
        return true;

    case ActionId::CustInstallPart:
    case ActionId::CustRemovePart:
    case ActionId::CustRandomPart: {
        if (!needCar(inVeh, veh)) return true;
        Slot* sl = viewSlot(g_slotView, std::clamp(s.custSlotIdx, 0, std::max(0, (int)g_slotView.size() - 1)));
        if (!sl) { pushToast("Pick a slot first"); return true; }
        uint32_t item = 0;
        if (act == ActionId::CustInstallPart) {
            const int k = std::clamp(s.custPartIdx, 0, (int)sl->items.size());
            item = k ? sl->items[k - 1] : 0u;
        } else if (act == ActionId::CustRandomPart) {
            std::uniform_int_distribution<size_t> d(0, sl->items.size() - 1);
            item = sl->items[d(rng())];
            if (item == sl->current && sl->items.size() > 1) item = sl->items[(d(rng()) + 1) % sl->items.size()];
        }
        fit(*sl, item, true);
        refreshLabels(true);
        return true;
    }

    case ActionId::CustApplyPaint:
    case ActionId::CustRandomPaint: {
        if (!needCar(inVeh, veh)) return true;
        if (g_paintView.empty()) { pushToast("This vehicle has no colour slots"); return true; }
        if (act == ActionId::CustApplyPaint) {
            Slot* sl = viewSlot(g_paintView, std::clamp(s.custPaintSlotIdx, 0, (int)g_paintView.size() - 1));
            if (!sl) return true;
            const int k = std::clamp(s.custPaintIdx, 0, (int)sl->items.size());
            fit(*sl, k ? sl->items[k - 1] : 0u, true);
        } else {
            const int b = newBatch("Random colours");
            for (int si : g_paintView) {
                Slot& sl = g_slots[si];
                fit(sl, sl.items[std::uniform_int_distribution<size_t>(0, sl.items.size() - 1)(rng())], false, b);
            }
            finishBatchIfEmpty(b);
        }
        refreshLabels(true);
        return true;
    }

    case ActionId::CustApplyLook:
    case ActionId::CustRandomLook: {
        if (!inVeh || !veh.valid()) { pushToast("Get in a vehicle first"); return true; }
        if (!g_have || veh != g_veh) scan(veh);
        if (g_looks.empty()) { pushToast("The game has no factory looks for this vehicle"); return true; }
        int k = std::clamp(s.custLookIdx, 0, (int)g_looks.size() - 1);
        if (act == ActionId::CustRandomLook) {
            k = std::uniform_int_distribution<int>(0, (int)g_looks.size() - 1)(rng());
            setIdx(&ShadesState::custLookIdx, k);
        }
        const uint32_t h = g_looks[k];
        if (ready(kApplyPreset)) shvi::invoke<void>(kApplyPreset.hash, veh, (int)h);
        std::string name;
        {
            std::lock_guard<std::recursive_mutex> lk(g_mutex);
            if (k < (int)g_custLookLabels.size()) name = g_custLookLabels[k];
        }
        clog("look %08X %s applied", h, name.c_str());
        // a look changes many slots: read them all again once it has landed
        for (Slot& sl : g_slots) sl.current = fittedIn(veh, sl.hash);
        refreshLabels(true);
        pushToast("Factory look: " + name);
        return true;
    }

    case ActionId::CustRandomBuild:
    case ActionId::CustMaxPerformance:
    case ActionId::CustUndoAll: {
        if (!needCar(inVeh, veh)) return true;
        const char* what = act == ActionId::CustRandomBuild ? "Random build"
                         : act == ActionId::CustMaxPerformance ? "Max performance" : "Undo all";
        const int b = newBatch(what);
        // the first build version fitted in slot-hash order; Random Full Build keeps that order (tyres depend on it)
        if (act == ActionId::CustRandomBuild) clearWheelBlocker();
        std::vector<Slot*> order;
        for (Slot& sl : g_slots) order.push_back(&sl);
        if (act == ActionId::CustRandomBuild)
            std::sort(order.begin(), order.end(), [](const Slot* x, const Slot* y) { return x->hash < y->hash; });
        for (Slot* sp : order) {
            Slot& sl = *sp;
            uint32_t item = sl.current;
            if (act == ActionId::CustRandomBuild) {
                // never randomise system slots (handling, drive, tracker...), wear, or slots we can't name
                if (sl.group == D::VMG_System || sl.group == D::VMG_Restore || sl.group == D::VMG_Looks ||
                    sl.group == D::VMG_Other || neverRandom(sl)) continue;
                item = sl.items[std::uniform_int_distribution<size_t>(0, sl.items.size() - 1)(rng())];
            } else if (act == ActionId::CustMaxPerformance) {
                const bool perfKey = !sl.key.empty() &&
                    std::find_if(std::begin(kPerfKeys), std::end(kPerfKeys), [&](const char* k) { return sl.key == k; }) != std::end(kPerfKeys);
                const bool perfCat = sl.subcat >= 0 &&
                    std::find(std::begin(kPerfSubcats), std::end(kPerfSubcats), D::kVehModSubcats[sl.subcat].hash) != std::end(kPerfSubcats);
                if (!perfKey && !perfCat) continue;
                item = sl.items.back();   // the game lists upgrades bottom-up: the last option is the top one
                uint32_t bestPrice = 0;
                for (uint32_t it : sl.items)
                    if (const D::VehModItem* c = findItem(it)) if (c->price >= bestPrice) { bestPrice = c->price; item = it; }
            } else {
                item = sl.original;
            }
            if (item == sl.current) continue;
            fit(sl, item, false, b, act == ActionId::CustRandomBuild);
        }
        const auto bt = g_batches.find(b);
        const int queued = bt == g_batches.end() ? 0 : bt->second.total;
        finishBatchIfEmpty(b);
        if (queued == 0) {
            if (act == ActionId::CustMaxPerformance) pushToast("Max performance: nothing to fit (already maxed, or no engine / transmission / brake slots)");
            else if (act == ActionId::CustUndoAll) pushToast("Nothing to undo: the car is as it was");
            else pushToast("Random build: nothing to change");
        } else {
            clog("%s: asked for %d parts", what, queued);
        }
        refreshLabels(true);
        return true;
    }

    case ActionId::CustRandomBuild2: {
        if (!needCar(inVeh, veh)) return true;
        if (!buildGlobalPool()) {
            pushToast("Random Build 2.0: could not read the game's part table yet (see ShadesScene.log)");
            return true;
        }
        dropSpread();   // a roll still being fitted is replaced by this one
        const int b = newBatch("Random build 2.0");
        clearWheelBlocker();
        std::vector<Slot*> order;
        for (Slot& sl : g_slots) order.push_back(&sl);
        std::sort(order.begin(), order.end(), [](const Slot* x, const Slot* y) { return x->hash < y->hash; });
        int foreign = 0;
        for (Slot* sp : order) {
            Slot& sl = *sp;
            if (sl.group == D::VMG_System || sl.group == D::VMG_Restore || sl.group == D::VMG_Looks ||
                sl.group == D::VMG_Other || neverRandom(sl)) continue;
            const auto p = g_pool.bySlot.find(sl.hash);
            const std::vector<uint32_t>& pool = (p != g_pool.bySlot.end() && !p->second.empty()) ? p->second : sl.items;
            const uint32_t item = pool[std::uniform_int_distribution<size_t>(0, pool.size() - 1)(rng())];
            if (item == sl.current) continue;
            if (std::find(sl.items.begin(), sl.items.end(), item) == sl.items.end()) ++foreign;
            queueSpread(sl, item, b);   // fitted a few per frame by processSpread()
        }
        const auto bt = g_batches.find(b);
        const int queued = bt == g_batches.end() ? 0 : bt->second.total;
        finishBatchIfEmpty(b);
        if (queued == 0) pushToast("Random build 2.0: nothing to change");
        else {
            if (foreign > 0) savebackup::noteForeignPart();
            clog("Random build 2.0 (pool: %s): asked for %d parts, %d of them from other vehicles", g_pool.source.c_str(), queued, foreign);
            pushToast("Random build 2.0: " + std::to_string(queued) + " parts, " + std::to_string(foreign) + " from other vehicles");
        }
        refreshLabels(true);
        return true;
    }

    case ActionId::CustRandomBuild3: {
        if (!needCar(inVeh, veh)) return true;
        handleAction(ActionId::CustRandomBuild2, s, veh, inVeh);
        rollProps(veh, std::clamp(s.custPropCount, 1, 24));
        return true;
    }
    case ActionId::CustPropsRoll:
        if (!needCar(inVeh, veh)) return true;
        if (rollProps(veh, std::clamp(s.custPropCount, 1, 24))) pushToast("Props: " + std::to_string((int)g_props.size()) + " on the way");
        return true;
    case ActionId::CustPropsClear:
        clearProps(false);
        return true;
    case ActionId::CustBodySwap:
        if (!needCar(inVeh, veh)) return true;
        bodySwap(veh, s.custBodyIdx);
        return true;

    case ActionId::GarageSave: {
        if (!needCar(inVeh, veh)) return true;
        garageRead();
        const int slot = std::clamp(s.garageSlotIdx, 0, kGarageSlots - 1) + 1;
        GarageCar c;
        c.model = g_model;
        uint32_t h32 = 0;
        if (!spawner::findVehByKey64(g_model, h32, c.name) || c.name.empty()) c.name = "vehicle";
        for (const Slot& sl : g_slots) c.parts.push_back({ sl.hash, sl.current });
        if (veh == g_propCar) c.props = g_props;
        const size_t nProps = c.props.size();
        g_garage[slot] = std::move(c);
        const bool ok = garageWrite();
        garageLabels();
        clog("garage %d: saved model %016llX, %d slots, %d props", slot, (unsigned long long)g_model, (int)g_slots.size(), (int)nProps);
        pushToast(ok ? "Garage #" + std::to_string(slot) + " saved" + (nProps ? " with " + std::to_string(nProps) + " props" : std::string())
                     : std::string("Could not write ShadesPresets\\shades_garage.txt"));
        return true;
    }
    case ActionId::GarageSpawn: {
        garageRead();
        const int slot = std::clamp(s.garageSlotIdx, 0, kGarageSlots - 1) + 1;
        const auto it = g_garage.find(slot);
        if (it == g_garage.end()) { pushToast("Garage #" + std::to_string(slot) + " is empty - save a car there first"); return true; }
        uint32_t h32 = 0;
        std::string label;
        if (!spawner::findVehByKey64(it->second.model, h32, label)) {
            pushToast("Garage: that model isn't in the live vehicle list yet (open Spawn Vehicles once, then try again)");
            return true;
        }
        const Ped me = N::PLAYER::PLAYER_PED_ID();
        const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true);
        const float h = N::ENTITY::GET_ENTITY_HEADING(me);
        const Vec3 pos(at.x - std::sin(h) * 6.f, at.y + std::cos(h) * 6.f, at.z + 0.5f);
        if (!spawner::enqueueSceneSpawn(0, h32, pos, h * 57.2957795f, kGarageTagBase + slot, &onGarageSpawned)) {
            pushToast("Garage: the spawn queue is busy, try again");
            return true;
        }
        g_garageApply = GarageApply{};
        g_garageApply.active = true;
        g_garageApply.car = it->second;
        g_garageApply.slot = slot;
        pushToast("Garage #" + std::to_string(slot) + ": spawning " + it->second.name);
        return true;
    }
    case ActionId::GarageDelete: {
        garageRead();
        const int slot = std::clamp(s.garageSlotIdx, 0, kGarageSlots - 1) + 1;
        if (!g_garage.erase(slot)) { pushToast("Garage #" + std::to_string(slot) + " is already empty"); return true; }
        garageWrite();
        garageLabels();
        pushToast("Garage #" + std::to_string(slot) + " emptied");
        return true;
    }

    case ActionId::CustSaveBuild:
    case ActionId::CustLoadBuild: {
        if (!needCar(inVeh, veh)) return true;
        const int slotNo = std::clamp(s.custBuildSlot, 1, 10);
        std::vector<std::string> lines;
        {
            std::ifstream in(buildsFile());
            std::string ln;
            while (std::getline(in, ln)) if (!ln.empty()) lines.push_back(ln);
        }
        const std::string key = "build " + std::to_string(slotNo) + " ";
        char m[24];
        std::snprintf(m, sizeof(m), "%016llX", (unsigned long long)g_model);
        if (act == ActionId::CustSaveBuild) {
            std::ostringstream o;
            o << key << m;
            for (const Slot& sl : g_slots) {
                char b[24];
                std::snprintf(b, sizeof(b), " %08X:%08X", sl.hash, sl.current);
                o << b;
            }
            lines.erase(std::remove_if(lines.begin(), lines.end(), [&](const std::string& l) { return l.rfind(key, 0) == 0; }), lines.end());
            lines.push_back(o.str());
            std::ofstream out(buildsFile(), std::ios::trunc);
            for (const auto& l : lines) out << l << "\n";
            pushToast(out ? "Saved build #" + std::to_string(slotNo) + " (" + std::to_string(g_slots.size()) + " slots)"
                          : std::string("Could not write ShadesPresets\\vehicle_builds.txt"));
            clog("saved build %d for model %s (%d slots)", slotNo, m, (int)g_slots.size());
            return true;
        }
        const auto it = std::find_if(lines.begin(), lines.end(), [&](const std::string& l) { return l.rfind(key, 0) == 0; });
        if (it == lines.end()) { pushToast("Build #" + std::to_string(slotNo) + " is empty - save one first"); return true; }
        std::istringstream in(it->substr(key.size()));
        std::string model, pair;
        in >> model;
        const int b = newBatch(("Build #" + std::to_string(slotNo)).c_str());
        int skipped = 0, guarded = 0;
        clearWheelBlocker();
        while (in >> pair) {
            unsigned slotHash = 0, item = 0;
            if (sscanf_s(pair.c_str(), "%x:%x", &slotHash, &item) != 2) continue;
            Slot* sl = slotByHash(slotHash);
            if (!sl || (item && std::find(sl->items.begin(), sl->items.end(), item) == sl->items.end())) { ++skipped; continue; }
            if (isWheelBlocker(*sl) && item) { ++guarded; continue; }              // would block the front rims
            if (isFrontWheelSlot(*sl) && item == 0 && sl->current) { ++guarded; continue; }   // saved while bare
            if (sl->current == item) continue;
            fit(*sl, item, false, b);
        }
        const auto bt = g_batches.find(b);
        const int queued = bt == g_batches.end() ? 0 : bt->second.total;
        finishBatchIfEmpty(b);
        clog("load build %d (saved on %s, this car %s): %d parts asked, %d don't fit, %d wheel parts kept on", slotNo, model.c_str(), m, queued, skipped, guarded);
        if (queued == 0) pushToast("Build #" + std::to_string(slotNo) + ": already fitted" + (skipped ? " (" + std::to_string(skipped) + " parts don't fit this car)" : std::string()));
        else if (skipped || model != m) pushToast("Build #" + std::to_string(slotNo) + ": " + std::to_string(skipped) + " parts don't fit this car" + (model != m ? " (saved on another model)" : ""));
        refreshLabels(true);
        return true;
    }

    case ActionId::CustRepairWash:
        if (!inVeh || !veh.valid()) { pushToast("Get in a vehicle first"); return true; }
        N::VEHICLE::SET_VEHICLE_FIXED(veh);
        N::VEHICLE::SET_VEHICLE_DIRT_LEVEL(veh, 0.0f);
        N::VEHICLE::SET_VEHICLE_MUD_LEVEL(veh, 0.0f);
        if (ready(kResetDirt)) shvi::invoke<void>(kResetDirt.hash, veh);
        if (ready(kInteriorDirt)) shvi::invoke<void>(kInteriorDirt.hash, veh, 0.0f);
        N::VEHICLE::REMOVE_DECALS_FROM_VEHICLE(veh);
        pushToast("Repaired and washed");
        return true;

    default:
        return false;
    }
}

} // namespace customizer
} // namespace shades::features
