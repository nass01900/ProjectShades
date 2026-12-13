// Police & Service Vehicles - see police_vehicles_fx.h. Ported 2026-12-12 from Kerosene 0.11.0-alpha (MIT).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/police_vehicles_fx.h"
#include "features/spawner_fx.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "engine/model_key.h"
#include "engine/sig_scan.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
using shvi::Ped;
using shvi::Vehicle;
using shvi::Vec3;
using shvi::Guid;

namespace shades::features::police_vehicles {

std::vector<std::string> g_versionLabels = { "(loading ShadesData\\vehicles.txt)" };

namespace {
#include "data/imported/tracker_presets.inc"

constexpr uint32_t kPeStamp = 0x6AF783D4u;
constexpr uint32_t kImageSize = 0x0B06D000u;

// ---- natives ------------------------------------------------------------------------------------
constexpr uint64_t kRemovePart = 0xBAF45734DD937C4Eull;   // (vehicle, item)
constexpr uint64_t kFitPart = 0xF8D9720AB9633C40ull;      // (vehicle, item, false)
constexpr uint64_t kGetSlot = 0x5F92584040AFFA8Bull;      // (vehicle, slot) -> item
constexpr uint64_t kPossible = 0xC16C62D9131B10A7ull;     // _GET_POSSIBLE_PRESETS_FOR_VEHICLE (vehicle, out*)
constexpr uint64_t kApplyPreset = 0x6641A3E95C5A9BCFull;  // _APPLY_VEHICLE_PRESET_BY_HASH (vehicle, preset)
constexpr uint64_t kItemsOn = 0xA94B764BC661FD57ull;      // _GET_MOD_ITEMS_ON_VEHICLE (vehicle, out*)
constexpr uint64_t kHasNitrous = 0xCAC43A3DF62352DDull;
constexpr uint64_t kSetNitrousLevel = 0xF8608BD96BB7A1E7ull;
constexpr uint64_t kNitrousCapacity = 0x20040CD6E8318D64ull;
constexpr uint32_t kSlotBoost = 0xCF237743u, kNitrousBasic = 0x587B20F4u;

bool nat(uint64_t h) { return shviIsNativeAvailable(h) != 0; }

// ---- game memory (build 1.0.2.1) ----------------------------------------------------------------
constexpr uint64_t kEntityResolveRva = 0x007BA630;
constexpr uint64_t kVehicleResolveRva = 0x00D35050;
constexpr uint64_t kModCompRva = 0x04E681D0;
constexpr uint64_t kModCompC1ERva = 0x04E68150;
constexpr uint64_t kPartGetRva = 0x01244DC0;
constexpr uint64_t kAddPartRva = 0x03D1E560;
const uint8_t kAddPartSig[] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                0x48, 0x81, 0xEC, 0x58, 0x04, 0x00, 0x00, 0x48, 0x89, 0xCE };
constexpr uint64_t kItemDatabaseBaseRva = 0x0AB83EC0;
constexpr uint64_t kModItemCatalogRva = 0x0AB83EB8;
using ResolveFn = uint64_t(__fastcall*)(const void*);
using CompFn = uint64_t(__fastcall*)(uint32_t);
using PartGetFn = void(__fastcall*)(uint32_t*, uint32_t, uint32_t);
using AddPartFn = void(__fastcall*)(uint64_t comp, uint64_t def, uint32_t flag, uint8_t b);

uint64_t g_base = 0;
int g_state = 0;     // 0 unchecked, 1 ok, -1 not this build
int g_addSig = 0;

bool pointerLike(uint64_t p) { return p >= 0x10000ull && (p >> 47) == 0; }
bool peek(uint64_t a, void* out, size_t n) {
    if (a < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = R::gameBase();
    uint32_t pe = 0, stamp = 0, size = 0;
    if (!g_base || !peek(g_base + 0x3C, &pe, 4) || pe < 0x40 || pe > 0x1000 || !peek(g_base + pe + 8, &stamp, 4) ||
        !peek(g_base + pe + 0x18 + 0x38, &size, 4))
        return false;
    if (stamp != kPeStamp || size != kImageSize) { SL::event("PVEH", "game build %08X: the part reader stays off", stamp); return false; }
    g_state = 1;
    return true;
}
uint64_t guardedResolve(uint64_t rva, uint64_t a, uint64_t b) {
    alignas(16) uint64_t guid[2] = { a, b };
    __try {
        return reinterpret_cast<ResolveFn>(g_base + rva)(guid);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
uint64_t guardedComp(uint64_t rva, uint32_t ecs) {
    __try {
        return reinterpret_cast<CompFn>(g_base + rva)(ecs);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}
bool guardedPartGet(uint32_t ecs, uint32_t slot, uint32_t* out) {
    *out = 0;
    __try {
        reinterpret_cast<PartGetFn>(g_base + kPartGetRva)(out, ecs, slot);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = 0;
        return false;
    }
}
int guardedParts(uint64_t comp, uint64_t* defs, uint32_t* hashes, int cap) {
    __try {
        const uint32_t n = *reinterpret_cast<const uint32_t*>(comp + 0x304);
        const uint64_t arr = *reinterpret_cast<const uint64_t*>(comp + 0x308);
        if (n > uint32_t(cap) || (n && !pointerLike(arr))) return -1;
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t d = reinterpret_cast<const uint64_t*>(arr)[i];
            if (!pointerLike(d)) return -1;
            defs[i] = d;
            hashes[i] = *reinterpret_cast<const uint32_t*>(d + 0x20);
        }
        return int(n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
bool guardedFindItems(const uint32_t* hashes, int n, uint64_t* out) {
    __try {
        const uint64_t cat = *reinterpret_cast<const uint64_t*>(g_base + kModItemCatalogRva);
        const uint64_t db = *reinterpret_cast<const uint64_t*>(g_base + kItemDatabaseBaseRva);
        if (!pointerLike(cat) || !pointerLike(db)) return false;
        const uint32_t count = *reinterpret_cast<const uint32_t*>(cat + 0x14);
        const uint64_t offsetsAt = *reinterpret_cast<const uint64_t*>(cat + 0x18);
        if (count == 0 || count > 262144 || !pointerLike(offsetsAt)) return false;
        const auto* offsets = reinterpret_cast<const uint32_t*>(offsetsAt);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t off = offsets[i];
            if (!off) continue;
            const auto* e = reinterpret_cast<const uint8_t*>(db + off);
            if (e[0x19] != 1) continue;
            const uint32_t h = *reinterpret_cast<const uint32_t*>(e + 0x20);
            for (int k = 0; k < n; ++k) if (h == hashes[k] && !out[k]) out[k] = db + off;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedAdd(uint64_t comp, uint64_t def) {
    __try {
        reinterpret_cast<AddPartFn>(g_base + kAddPartRva)(comp, def, 0, 1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct Info { uint64_t entity = 0, vehicle = 0, comp = 0, compC1E = 0; uint32_t ecs = 0; };
struct Part { uint64_t def; uint32_t hash; };
bool inspect(Vehicle v, Info& out) {
    out = Info{};
    if (!check() || !v.valid()) return false;
    out.entity = guardedResolve(kEntityResolveRva, v.lo, v.hi);
    out.vehicle = guardedResolve(kVehicleResolveRva, v.lo, v.hi);
    const uint64_t at = out.vehicle ? out.vehicle : out.entity;
    uint32_t ecs = 0;
    if (at && peek(at + 0x9C, &ecs, 4)) out.ecs = ecs;
    if (out.ecs) {
        out.comp = guardedComp(kModCompRva, out.ecs);
        out.compC1E = guardedComp(kModCompC1ERva, out.ecs);
    }
    return true;
}
bool slotRead(const Info& in, uint32_t slotHash, uint32_t* out) {
    *out = 0;
    return check() && in.ecs && in.comp && guardedPartGet(in.ecs, slotHash, out);
}
bool parts(const Info& in, std::vector<Part>& out) {
    out.clear();
    if (!check() || !in.compC1E) return false;
    std::vector<uint64_t> defs(1024);
    std::vector<uint32_t> hashes(1024);
    const int n = guardedParts(in.compC1E, defs.data(), hashes.data(), 1024);
    if (n < 0) return false;
    for (int i = 0; i < n; ++i) out.push_back({ defs[size_t(i)], hashes[size_t(i)] });
    return true;
}
bool addPart(const Info& in, uint64_t def) {
    if (!check() || !in.compC1E || !def) return false;
    if (!g_addSig) {
        uint8_t got[sizeof kAddPartSig] = {};
        g_addSig = peek(g_base + kAddPartRva, got, sizeof got) && std::memcmp(got, kAddPartSig, sizeof got) == 0 ? 1 : -1;
        if (g_addSig < 0) SL::event("PVEH", "the game's add-part routine isn't where 1.0.2.1 has it");
    }
    if (g_addSig < 0) return false;
    if (!guardedAdd(in.compC1E, def)) {
        g_addSig = -1;
        SL::event("PVEH", "the game's add-part routine faulted: switched off for this session");
        return false;
    }
    return true;
}

// ---- presets (natives) --------------------------------------------------------------------------
std::vector<uint32_t> readHashes(uint64_t arr) {
    std::vector<uint32_t> out;
    uint64_t count = 0;
    if (!pointerLike(arr) || !peek(arr + 0x10, &count, 8) || count == 0 || count > 1024) return out;
    std::vector<uint32_t> d(static_cast<size_t>(count));
    if (!peek(arr + 0x28, d.data(), d.size() * 4)) return out;
    for (uint32_t h : d) if (h) out.push_back(h);
    return out;
}
std::vector<uint32_t> arrayCall(uint64_t native, Vehicle v) {
    if (!v.valid() || !nat(native)) return {};
    alignas(16) uint64_t buf[8] = {};
    shvi::invoke<void>(native, v, reinterpret_cast<uint64_t>(buf));
    return readHashes(buf[0]);
}
std::vector<uint32_t> possible(Vehicle v) { return arrayCall(kPossible, v); }
std::vector<uint32_t> itemsOn(Vehicle v) { return arrayCall(kItemsOn, v); }
bool applyPreset(Vehicle v, uint32_t preset) {
    if (!v.valid() || !preset || !nat(kApplyPreset)) return false;
    shvi::invoke<void>(kApplyPreset, v, uint64_t(preset));
    return true;
}
constexpr uint32_t kBodyless[] = { 0x526BC3A0u, 0x6459677Bu, 0x691E2C3Bu };
struct Keep { uint32_t preset; uint32_t items[11]; };
constexpr Keep kKeep[] = {
    { 0x526BC3A0u, { 0xD4F4F125u, 0x88201601u, 0xF4E59FE4u, 0x44FD5428u, 0x41158B4Cu, 0x720D918Du, 0xF53E76ADu, 0xBE101AADu, 0xE2FFD230u, 0x004DED54u, 0x7633AF9Du } },
    { 0x6459677Bu, { 0xD4F4F125u, 0x88201601u, 0xF4E59FE4u, 0x44FD5428u, 0x41158B4Cu, 0x720D918Du, 0xF53E76ADu, 0xBE101AADu, 0xE2FFD230u, 0x004DED54u, 0x7633AF9Du } },
    { 0x691E2C3Bu, { 0x5CB36189u, 0xF4594156u } },
};
bool bodyless(uint32_t p) { return std::find(std::begin(kBodyless), std::end(kBodyless), p) != std::end(kBodyless); }
bool keeps(uint32_t preset, uint32_t item) {
    for (const Keep& k : kKeep)
        if (k.preset == preset)
            for (uint32_t i : k.items) if (i && i == item) return true;
    return false;
}

// ---- vehicles.txt -------------------------------------------------------------------------------
struct Version { std::string model, label; uint64_t key = 0; std::vector<uint32_t> presets; };
std::vector<Version> g_versions;
std::unordered_map<uint64_t, std::string> g_names;
bool g_loaded = false;
std::string asiDir() {
    HMODULE hm = nullptr;
    char path[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&asiDir), &hm) && GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
        std::string d(path);
        const size_t slash = d.find_last_of("\\/");
        if (slash != std::string::npos) { d.resize(slash + 1); return d; }
    }
    return "scripts\\";
}
std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        const size_t p = s.find(sep, start);
        out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) break;
        start = p + 1;
    }
    return out;
}
std::string trim(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}
void loadData() {
    if (g_loaded) return;
    g_loaded = true;
    std::ifstream in(asiDir() + "ShadesData\\vehicles.txt");
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        const auto f = split(line, '|');
        if (f.size() < 2) continue;
        std::string name = trim(f[1]);
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = char(c + 32);
        uint64_t key = f.size() >= 3 && trim(f[2]).size() > 2 ? std::strtoull(trim(f[2]).c_str(), nullptr, 16) : 0;
        if (!key) key = shades::engine::modelKey(name);
        if (!g_names.count(key)) g_names[key] = name;
        if (trim(f[0]) != "Police & Service" || f.size() < 4) continue;
        Version v;
        v.model = name;
        v.key = key;
        for (const auto& kv : split(f[3], ';')) {
            const size_t eq = kv.find('=');
            if (eq == std::string::npos) continue;
            const std::string k = trim(kv.substr(0, eq)), val = trim(kv.substr(eq + 1));
            if (k == "name") v.label = val;
            else if (k == "presets" || k == "preset")
                for (const auto& h : split(val, ',')) if (uint32_t p = uint32_t(std::strtoul(trim(h).c_str(), nullptr, 0))) v.presets.push_back(p);
        }
        if (!v.presets.empty()) g_versions.push_back(v);
    }
    // the menu reads this list on the render thread under g_mutex: build aside, swap under the lock
    std::vector<std::string> labels;
    char b[160];
    for (const Version& v : g_versions) {
        std::snprintf(b, sizeof b, "%s (%s%s)", v.label.empty() ? v.model.c_str() : v.label.c_str(), v.model.c_str(),
                      v.presets.size() > 1 ? (", " + std::to_string(v.presets.size()) + " looks").c_str() : "");
        labels.emplace_back(b);
    }
    if (labels.empty()) labels.emplace_back("(ShadesData\\vehicles.txt not found: rebuild to deploy it)");
    { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); g_versionLabels.swap(labels); }
    SL::event("PVEH", "%zu vehicle names, %zu Police & Service versions read", g_names.size(), g_versions.size());
}
uint64_t keyOf(Vehicle v) { return R::getEntityModelHash64(R::resolveEntityPtr(v)); }
std::string nameOf(Vehicle v) { loadData(); auto it = g_names.find(keyOf(v)); return it != g_names.end() ? it->second : std::string(); }

// ---- trackers -----------------------------------------------------------------------------------
constexpr uint32_t kTrackerSlot = 0x8C570222u;   // joaat("tracker")
constexpr uint32_t kTrackerItems[] = { 0x8BC8BE8Du, 0x3A402C7Eu, 0xBCD8A25Fu, 0x6CFDDD3Eu, 0x2147F71Cu };
bool isTrackerItem(uint32_t h) { return std::find(std::begin(kTrackerItems), std::end(kTrackerItems), h) != std::end(kTrackerItems); }
bool trackerPreset(uint32_t p) { return std::binary_search(std::begin(kTrackerPresets), std::end(kTrackerPresets), p); }
bool cleanPreset(uint32_t p) { return std::binary_search(std::begin(kCleanPresets), std::end(kCleanPresets), p); }
struct Look { bool known = false; uint32_t item = 0; bool fromItems = false; };
Look look(Vehicle v) {
    Look r;
    Info in;
    uint32_t item = 0;
    if (inspect(v, in) && slotRead(in, kTrackerSlot, &item) && item != kTrackerSlot) { r.known = true; r.item = item; }
    if (!r.item)
        for (uint32_t i : itemsOn(v))
            if (isTrackerItem(i)) { r.known = true; r.item = i; r.fromItems = true; break; }
    return r;
}
void removeTrackers(Vehicle v, uint32_t seen) {
    if (!v.valid() || !nat(kRemovePart)) return;
    if (seen && !isTrackerItem(seen) && seen != kTrackerSlot) shvi::invoke<void>(kRemovePart, v, uint64_t(seen));
    for (uint32_t item : kTrackerItems) shvi::invoke<void>(kRemovePart, v, uint64_t(item));
    shvi::invoke<void>(kRemovePart, v, uint64_t(kTrackerSlot));
}
bool kitMayTrack(Vehicle v) { for (uint32_t p : possible(v)) if (trackerPreset(p)) return true; return false; }
uint32_t cleanFor(Vehicle v, uint32_t salt) {
    std::vector<uint32_t> c;
    for (uint32_t p : possible(v)) if (cleanPreset(p) && !bodyless(p)) c.push_back(p);
    if (c.empty()) {
        const uint32_t m = shades::engine::joaat(nameOf(v).c_str());
        for (const ModelPreset& mp : kModelClean) if (mp.model == m && !bodyless(mp.preset)) c.push_back(mp.preset);
    }
    return c.empty() ? 0 : c[salt % c.size()];
}
struct TrackerJob { Vehicle v; bool fixed = false, loud = false; int step = 0; DWORD at = 0; int removes = 0, swaps = 0, late = 0; bool sawInItems = false, told = false; };
std::vector<TrackerJob> g_trackerJobs;
void watchTracker(Vehicle v, bool fixedVersion, bool loud) {
    if (!v.valid()) return;
    g_trackerJobs.erase(std::remove_if(g_trackerJobs.begin(), g_trackerJobs.end(), [&](const TrackerJob& j) { return j.v == v; }), g_trackerJobs.end());
    TrackerJob j;
    j.v = v;
    j.fixed = fixedVersion;
    j.loud = loud;
    j.at = GetTickCount() + (loud ? 0 : 100);
    g_trackerJobs.push_back(j);
}
void trackerTick(DWORD now) {
    for (size_t i = 0; i < g_trackerJobs.size();) {
        TrackerJob& j = g_trackerJobs[i];
        bool done = !N::ENTITY::DOES_ENTITY_EXIST(j.v);
        if (!done && (int)(now - j.at) >= 0) {
            Look l = look(j.v);
            if (l.fromItems) j.sawInItems = true;
            if (!l.known && j.sawInItems && j.step != 0) l.known = true;
            const bool tracked = l.item != 0;
            if (j.step == 0 || j.step == 2) {
                if (l.known && !tracked) {
                    if (j.step == 0 && j.loud && !j.told) pushToast("This vehicle has no tracker");
                    j.told = true;
                    if (j.late < 2) { j.at = now + (j.late++ ? 3500 : 1500); j.step = 2; }
                    else { SL::event("PVEH", "tracker: %s", j.removes ? "off, still off 5 s later" : "none"); done = true; }
                } else if (!l.known && j.step == 0 && !j.loud && !kitMayTrack(j.v)) {
                    done = true;
                } else if (j.removes >= 4) {
                    SL::event("PVEH", "tracker: the game keeps putting 0x%08X back", l.item);
                    done = true;
                } else {
                    if (tracked) SL::event("PVEH", "tracker 0x%08X fitted%s", l.item, j.step == 2 ? " again" : "");
                    removeTrackers(j.v, l.item);
                    ++j.removes;
                    j.step = 1;
                    j.at = now + 250;
                }
            } else {
                if (l.known && !tracked) {
                    if (j.loud && !j.told) pushToast(j.swaps ? "Tracker removed (the car is on a tracker-free preset now)" : "Tracker removed");
                    j.told = true;
                    SL::event("PVEH", "tracker off%s", j.swaps ? " (tracker-free preset)" : "");
                    j.step = 2;
                    j.late = 1;
                    j.at = now + 1500;
                } else if (!j.fixed && j.swaps == 0 && (tracked || kitMayTrack(j.v))) {
                    const uint32_t p = cleanFor(j.v, uint32_t(j.v.lo ^ (j.v.lo >> 32)));
                    ++j.swaps;
                    if (p && applyPreset(j.v, p)) {
                        SL::event("PVEH", "tracker: %s, tracker-free preset 0x%08X put on", tracked ? "the remove call left it on" : "the slot can't be read", p);
                        removeTrackers(j.v, 0);
                        j.at = now + 250;
                    } else {
                        SL::event("PVEH", "tracker: every preset of %s has one; only the remove call is left", nameOf(j.v).c_str());
                        j.at = now;
                    }
                } else if (tracked && j.removes < 3) {
                    removeTrackers(j.v, l.item);
                    ++j.removes;
                    j.at = now + 500;
                } else {
                    if (tracked) {
                        SL::event("PVEH", "tracker 0x%08X stays on after %d tries", l.item, j.removes);
                        if (j.loud) pushToast("Couldn't remove the tracker (the game refused)");
                    } else if (j.loud) pushToast("Remove Tracker done (this car's slot can't be read to confirm)");
                    done = true;
                }
            }
        }
        if (done) g_trackerJobs.erase(g_trackerJobs.begin() + long(i));
        else ++i;
    }
}

// ---- preset that keeps the body (Stockade / Tempesta police) -------------------------------------
struct BodyJob { Vehicle v; uint32_t preset = 0; std::vector<Part> before; int frames = 0; bool active = false; };
BodyJob g_body;
bool applyKeepingBody(Vehicle v, uint32_t preset) {
    if (!bodyless(preset)) return applyPreset(v, preset);
    Info in;
    std::vector<Part> before;
    const bool readable = inspect(v, in) && parts(in, before) && !before.empty();
    if (!applyPreset(v, preset)) return false;
    if (readable) { g_body = BodyJob{ v, preset, before, 0, true }; }
    return true;
}
void bodyTick() {
    if (!g_body.active) return;
    if (!N::ENTITY::DOES_ENTITY_EXIST(g_body.v) || ++g_body.frames > 30) { g_body.active = false; return; }
    Info in;
    std::vector<Part> now;
    if (!inspect(g_body.v, in) || !parts(in, now)) return;
    auto has = [](const std::vector<Part>& l, uint32_t h) { for (const Part& p : l) if (p.hash == h) return true; return false; };
    bool changed = false;
    for (const Part& p : g_body.before) changed = changed || !has(now, p.hash);
    for (const Part& p : now) changed = changed || !has(g_body.before, p.hash);
    if (!changed) return;
    int back = 0;
    for (const Part& p : g_body.before)
        if (!has(now, p.hash) && keeps(g_body.preset, p.hash) && addPart(in, p.def)) ++back;
    SL::event("PVEH", "preset 0x%08X: %d body part(s) put back", g_body.preset, back);
    g_body.active = false;
}

// ---- siren --------------------------------------------------------------------------------------
constexpr uint32_t kSirenParts[] = { 0x4FD248B1u, 0xE98F6CA0u, 0xECEABCD5u, 0x8B99F1D5u };
constexpr int kSirenCount = 4;
constexpr uint32_t kHashOff = 0x20;
constexpr uint64_t kTagAt8 = 0xFFFF;
uint64_t g_sirenDefs[kSirenCount] = {};
std::atomic<bool> g_sirenScanning{ false }, g_sirenAbort{ false };
std::thread g_sirenWorker;
Vehicle g_sirenCar{};
bool g_sirenPending = false;
int indexOfSiren(uint32_t h) { for (int i = 0; i < kSirenCount; ++i) if (kSirenParts[i] == h) return i; return -1; }
bool knownType(uint64_t t) { return t >= g_base && t < g_base + kImageSize; }
bool isDef(uint64_t def, int i) {
    uint64_t head[2] = {};
    uint32_t hash = 0;
    return def && peek(def, head, sizeof head) && peek(def + kHashOff, &hash, 4) && knownType(head[0]) && (head[1] & 0xFFFF) == kTagAt8 && hash == kSirenParts[i];
}
bool haveAllSiren() { for (int i = 0; i < kSirenCount; ++i) if (!isDef(g_sirenDefs[i], i)) return false; return true; }
bool sirenFromCatalog(const std::vector<Part>& car) {
    if (car.empty()) return false;
    uint32_t hashes[kSirenCount + 1];
    for (int i = 0; i < kSirenCount; ++i) hashes[i] = kSirenParts[i];
    hashes[kSirenCount] = car.front().hash;
    uint64_t found[kSirenCount + 1] = {};
    if (!guardedFindItems(hashes, kSirenCount + 1, found)) { SL::event("PVEH", "siren: the item catalog couldn't be read"); return false; }
    if (found[kSirenCount] != car.front().def) { SL::event("PVEH", "siren: the catalog's entries aren't the car's definitions: searching"); return false; }
    for (int i = 0; i < kSirenCount; ++i) if (!isDef(found[i], i)) return false;
    for (int i = 0; i < kSirenCount; ++i) g_sirenDefs[i] = found[i];
    return true;
}
void scanRange(uintptr_t lo, uintptr_t hi, uint8_t* buf, size_t& total) {
    const DWORD readable = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    const uintptr_t own = reinterpret_cast<uintptr_t>(buf);
    constexpr size_t kChunk = 0x10000;
    uintptr_t at = lo;
    MEMORY_BASIC_INFORMATION mi{};
    while (at < hi && !haveAllSiren() && !g_sirenAbort.load() && VirtualQuery(reinterpret_cast<const void*>(at), &mi, sizeof mi)) {
        const uintptr_t rb = reinterpret_cast<uintptr_t>(mi.BaseAddress), re = (std::min<uintptr_t>)(rb + mi.RegionSize, hi);
        if (re <= at) break;
        const bool ok = mi.State == MEM_COMMIT && (mi.Protect & readable) && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS));
        for (uintptr_t p = ok ? (at & ~uintptr_t(15)) : re; p < re && !g_sirenAbort.load(); p += kChunk) {
            const size_t len = size_t((std::min<uintptr_t>)(kChunk, re - p));
            if (p < own + kChunk && p + len > own) continue;
            if (!peek(p, buf, len)) continue;
            for (size_t o = 0; o + kHashOff + 4 <= len; o += 16) {
                uint32_t hash;
                std::memcpy(&hash, buf + o + kHashOff, 4);
                const int i = indexOfSiren(hash);
                if (i < 0) continue;
                uint64_t tag, type;
                std::memcpy(&tag, buf + o + 8, 8);
                std::memcpy(&type, buf + o, 8);
                if ((tag & 0xFFFF) == kTagAt8 && knownType(type) && !isDef(g_sirenDefs[i], i)) g_sirenDefs[i] = p + o;
            }
            total += len;
        }
        at = re;
    }
}
void startSirenScan(const std::vector<Part>& car) {
    if (g_sirenWorker.joinable()) g_sirenWorker.join();
    g_sirenScanning = true;
    g_sirenAbort = false;
    std::vector<uint64_t> defs;
    for (const Part& p : car) defs.push_back(p.def);
    g_sirenWorker = std::thread([defs]() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const DWORD t0 = GetTickCount();
        std::vector<uint8_t> buf(0x10000);
        size_t total = 0;
        uintptr_t lo = UINTPTR_MAX, hi = 0;
        std::vector<uintptr_t> blocks;
        for (uint64_t d : defs) {
            lo = (std::min<uintptr_t>)(lo, d);
            hi = (std::max<uintptr_t>)(hi, d);
            MEMORY_BASIC_INFORMATION mi{};
            if (blocks.size() >= 4 || !VirtualQuery(reinterpret_cast<const void*>(d), &mi, sizeof mi)) continue;
            const uintptr_t ab = reinterpret_cast<uintptr_t>(mi.AllocationBase);
            if (std::find(blocks.begin(), blocks.end(), ab) == blocks.end()) blocks.push_back(ab);
        }
        constexpr uintptr_t kNear = uintptr_t(128) << 20;
        if (hi) scanRange(lo > kNear ? lo - kNear : 0x10000, hi + kNear, buf.data(), total);
        for (uintptr_t b : blocks) if (!haveAllSiren()) scanRange(b, b + (uintptr_t(4) << 30), buf.data(), total);
        SL::event("PVEH", "siren: memory search %s, %zu MB in %.1f s", haveAllSiren() ? "found the parts" : "did NOT find the parts", total >> 20,
                  (GetTickCount() - t0) / 1000.0);
        g_sirenScanning = false;
    });
}
void sirenAddNow(Vehicle v) {
    Info in;
    std::vector<Part> now;
    if (!inspect(v, in) || !in.compC1E || !parts(in, now)) { pushToast("Police Siren: can't read this vehicle's parts"); return; }
    int added = 0, had = 0;
    for (int i = 0; i < kSirenCount; ++i) {
        bool has = false;
        for (const Part& f : now) has = has || f.hash == kSirenParts[i];
        if (has) { ++had; continue; }
        if (!addPart(in, g_sirenDefs[i])) {
            SL::event("PVEH", "siren: the game refused %08X after %d added", kSirenParts[i], added);
            pushToast("Police Siren: the game refused a part (" + std::to_string(had + added) + " of 4 on)");
            return;
        }
        ++added;
    }
    SL::event("PVEH", "siren: %d part(s) added, %d already on", added, had);
    pushToast(added ? "Police siren added: the horn turns it on and off" : "This vehicle already has a siren: use the horn");
}
void sirenAdd(Vehicle v) {
    if (g_sirenScanning.load()) { pushToast("Police Siren: still looking for the siren parts, a moment"); return; }
    Info in;
    std::vector<Part> now;
    if (!inspect(v, in) || !in.compC1E || !parts(in, now)) { pushToast("Police Siren: can't read this vehicle's parts"); return; }
    if (haveAllSiren() || sirenFromCatalog(now)) { sirenAddNow(v); return; }
    if (now.empty()) { pushToast("Police Siren: can't read this vehicle's parts"); return; }
    g_sirenCar = v;
    g_sirenPending = true;
    startSirenScan(now);
    pushToast("Police Siren: looking for the game's siren parts (a few seconds, once a session)");
}
int sirenOn(Vehicle v) {
    Info in;
    std::vector<Part> now;
    if (!inspect(v, in) || !parts(in, now)) return -1;
    int n = 0;
    for (const Part& p : now) if (indexOfSiren(p.hash) >= 0) ++n;
    return n;
}

// ---- nitrous ------------------------------------------------------------------------------------
Vehicle g_nitroCar{};
bool g_nitroFitted = false, g_nitroOverridden = false;
DWORD g_nextNitro = 0;
void nitroRelease() {
    if (g_nitroCar.valid() && N::ENTITY::DOES_ENTITY_EXIST(g_nitroCar)) {
        if (g_nitroFitted && nat(kRemovePart)) shvi::invoke<void>(kRemovePart, g_nitroCar, uint64_t(kNitrousBasic));
        if (g_nitroOverridden && nat(kNitrousCapacity)) shvi::invoke<void>(kNitrousCapacity, g_nitroCar, 0.0f);
    }
    g_nitroCar = Guid{};
    g_nitroFitted = g_nitroOverridden = false;
}
void nitroTick(const ShadesState& s, Vehicle veh, bool inVeh, DWORD now) {
    if (!s.pvNitrous || !inVeh || !veh.valid()) { if (g_nitroCar.valid()) nitroRelease(); return; }
    if (!nat(kHasNitrous) || !nat(kSetNitrousLevel)) return;
    if (veh != g_nitroCar) { nitroRelease(); g_nitroCar = veh; g_nextNitro = now; }
    if ((int)(now - g_nextNitro) < 0) return;
    g_nextNitro = now + 500;
    const bool has = shvi::invoke<int>(kHasNitrous, veh) != 0;
    if (!has && !g_nitroFitted && nat(kFitPart)) {
        shvi::invoke<void>(kFitPart, veh, uint64_t(kNitrousBasic), uint64_t(0));
        g_nitroFitted = true;
        SL::event("PVEH", "nitrous: the shop's nitrous part fitted");
        return;
    }
    if (!has && g_nitroFitted && !g_nitroOverridden && nat(kNitrousCapacity)) {
        shvi::invoke<void>(kNitrousCapacity, veh, 1.0f);
        g_nitroOverridden = true;
        SL::event("PVEH", "nitrous: the part didn't take; a capacity of its own instead");
    }
    shvi::invoke<void>(kSetNitrousLevel, veh, 1.0f);
}

// ---- versions -----------------------------------------------------------------------------------
int g_versionLook[64] = {};
struct SpawnDone { int row; Vehicle v; bool ok; };
std::mutex g_spawnMx;
std::vector<SpawnDone> g_spawned;
constexpr int kSpawnTagBase = 77000;
void onVersionSpawned(int tag, shvi::Entity ent, bool ok, uint32_t, const std::string&) {
    std::lock_guard<std::mutex> l(g_spawnMx);
    g_spawned.push_back({ tag - kSpawnTagBase, ent, ok });
}
void applyVersion(Vehicle v, int row, bool trackerOff) {
    const Version& ver = g_versions[(size_t)row];
    int& li = g_versionLook[row & 63];
    const uint32_t preset = ver.presets[size_t(li) % ver.presets.size()];
    li = (li + 1) % (int)ver.presets.size();
    if (!applyKeepingBody(v, preset)) { pushToast("This game build doesn't have the preset native"); return; }
    SL::event("PVEH", "%s: preset 0x%08X put on", ver.label.c_str(), preset);
    if (trackerOff) watchTracker(v, true, false);
    char b[160];
    std::snprintf(b, sizeof b, "%s%s", ver.label.c_str(), ver.presets.size() > 1 ? " (again for its next look)" : "");
    pushToast(b);
}

} // namespace

std::string modelNameOf(uint64_t key64) { loadData(); auto it = g_names.find(key64); return it != g_names.end() ? it->second : std::string(); }

void tick(ShadesState& s, HudSnapshot& snap, Ped player, Vehicle veh, bool inVeh) {
    loadData();
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;
    const DWORD now = GetTickCount();
    trackerTick(now);
    bodyTick();
    nitroTick(s, veh, inVeh, now);
    if (g_sirenPending && !g_sirenScanning.load()) {
        g_sirenPending = false;
        if (!haveAllSiren()) pushToast("Police Siren: the game's siren parts weren't found");
        else if (N::ENTITY::DOES_ENTITY_EXIST(g_sirenCar)) sirenAddNow(g_sirenCar);
        else pushToast("Police Siren: the vehicle is gone");
    }
    std::vector<SpawnDone> done;
    { std::lock_guard<std::mutex> l(g_spawnMx); done.swap(g_spawned); }
    for (const SpawnDone& d : done) {
        if (!d.ok || d.row < 0 || d.row >= (int)g_versions.size() || !N::ENTITY::DOES_ENTITY_EXIST(d.v)) { pushToast("Police & Service: the spawn failed"); continue; }
        applyVersion(d.v, d.row, s.pvTrackerFreeSpawns);
    }
    static DWORD nextStatus = 0;
    if ((int)(now - nextStatus) >= 0) {
        nextStatus = now + 700;
        if (!inVeh || !veh.valid()) std::snprintf(snap.pvStatus, sizeof snap.pvStatus, "Get in a vehicle");
        else {
            const Look l = look(veh);
            const int sn = sirenOn(veh);
            const std::string nm = nameOf(veh);
            std::snprintf(snap.pvStatus, sizeof snap.pvStatus, "%s | tracker: %s | siren: %s", nm.empty() ? "this vehicle" : nm.c_str(),
                          !l.known ? "?" : l.item ? "fitted" : "none", sn < 0 ? "?" : sn >= 4 ? "on (horn)" : sn > 0 ? "part" : "none");
        }
    }
}

bool handleAction(ActionId act, ShadesState& s, Ped player, Vehicle veh, bool inVeh) {
    switch (act) {
        case ActionId::PvAddSiren: case ActionId::PvRemoveSiren: case ActionId::PvRemoveTrackers: case ActionId::PvApplyVersion:
        case ActionId::PvSpawnVersion: case ActionId::PvNitrousFill: break;
        default: return false;
    }
    loadData();
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return true;
    if (act == ActionId::PvSpawnVersion) {
        if (g_versions.empty()) { pushToast("No Police & Service list (ShadesData\\vehicles.txt)"); return true; }
        const int row = std::clamp(s.pvVersionIdx, 0, (int)g_versions.size() - 1);
        uint32_t h32 = 0;
        std::string label;
        if (!spawner::findVehByKey64(g_versions[(size_t)row].key, h32, label)) {
            pushToast("The " + g_versions[(size_t)row].model + " model isn't in the live vehicle list yet (open the Vehicle Spawner once)");
            return true;
        }
        const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(player, true);
        const float h = N::ENTITY::GET_ENTITY_HEADING(player);
        const Vec3 pos(at.x - std::sin(h) * 6.f, at.y + std::cos(h) * 6.f, at.z + 0.5f);
        const float deg = h * 57.2957795f;
        if (!spawner::enqueueSceneSpawn(0, h32, pos, deg + 90.f, kSpawnTagBase + row, &onVersionSpawned)) pushToast("The spawn queue is busy");
        else pushToast("Spawning " + g_versions[(size_t)row].label + "...");
        return true;
    }
    if (!inVeh || !veh.valid()) { pushToast("Get in a vehicle first"); return true; }
    switch (act) {
        case ActionId::PvAddSiren:
            if (!check()) { pushToast("Police Siren: needs game build 1.0.2.1"); break; }
            sirenAdd(veh);
            break;
        case ActionId::PvRemoveSiren: {
            if (!nat(kRemovePart)) { pushToast("This game build doesn't have the remove-part native"); break; }
            for (uint32_t p : kSirenParts) shvi::invoke<void>(kRemovePart, veh, uint64_t(p));
            pushToast("Siren parts taken off (police cars may get them back from their preset)");
            break;
        }
        case ActionId::PvRemoveTrackers:
            watchTracker(veh, false, true);
            break;
        case ActionId::PvApplyVersion: {
            if (g_versions.empty()) { pushToast("No Police & Service list (ShadesData\\vehicles.txt)"); break; }
            const int row = std::clamp(s.pvVersionIdx, 0, (int)g_versions.size() - 1);
            if (keyOf(veh) != g_versions[(size_t)row].key) {
                const std::string nm = nameOf(veh);
                pushToast("That version is a " + g_versions[(size_t)row].model + " (you're in " + (nm.empty() ? std::string("another model") : nm) + "): use Spawn");
                break;
            }
            applyVersion(veh, row, s.pvTrackerFreeSpawns);
            break;
        }
        case ActionId::PvNitrousFill:
            if (nat(kSetNitrousLevel)) { shvi::invoke<void>(kSetNitrousLevel, veh, 1.0f); pushToast("Nitrous filled"); }
            else pushToast("This game build doesn't have the nitrous natives");
            break;
        default: break;
    }
    return true;
}

void shutdown() {
    g_sirenAbort = true;
    if (g_sirenWorker.joinable()) g_sirenWorker.join();
    g_trackerJobs.clear();
    nitroRelease();   // the fitted part and the capacity override come off with the menu
}

} // namespace shades::features::police_vehicles
