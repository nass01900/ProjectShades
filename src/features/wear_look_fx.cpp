// Wear Their Look - see wear_look_fx.h. Ported 2026-12-12 from Kerosene 0.11.0-alpha (MIT).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/wear_look_fx.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "engine/world_pools.h"
#include "engine/model_key.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
using shvi::Ped;
using shvi::Vec3;

namespace shades::features::wear_look {

std::vector<std::string> g_catLabels = { "(ShadesData\\peds.txt)" };
std::vector<std::string> g_modelLabels = { "-" };

namespace {
constexpr uint32_t kPeStamp = 0x6AF783D4u, kImageSize = 0x0B06D000u;
constexpr uint64_t kResolveRva = 0x0526E340, kModelRva = 0x000BF810, kLookRva = 0x05B56080, kRecordRva = 0x02778940,
                   kDressRva = 0x019E4E60, kResidentRva = 0x019E4DD0, kRequestRva = 0x007A0E80, kMetaRva = 0x00FE83B0;
constexpr uint32_t kModelInfoOff = 0x20, kFiledOff = 0x21C, kStampOff = 0x3D8, kNoModel = 0x3FFFFF;
constexpr uint32_t kEcsOff = 0x9C, kCountOff = 0x160, kBlocksOff = 0x168, kEntrySize = 0x28, kCatOff = 0x54, kItemOff = 0x50,
                   kRecordOff = 0x08, kRecordScan = 0x20, kMaxComponents = 512;
constexpr uint8_t kWholeLook = 2;
constexpr uint64_t kWearNative = 0x33E80177B03DA5B6ull, kTakeOffNative = 0xD91AA37E72B91618ull;

const uint8_t kResolveSig[] = { 0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8 };
const uint8_t kModelSig[] = { 0x56, 0x57, 0x55, 0x53, 0x48, 0x85, 0xC9, 0x74, 0x4B, 0x44, 0x8B, 0x15 };
const uint8_t kLookSig[] = { 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0xC7, 0x41, 0x08, 0x00, 0x00, 0x03, 0xFF };
const uint8_t kRecordSig[] = { 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x74, 0x24, 0x28, 0x48, 0x89, 0xCA };
const uint8_t kDressSig[] = { 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x90, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xB4, 0x24, 0xD8, 0x00, 0x00, 0x00 };
const uint8_t kResidentSig[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x48, 0x8D, 0x7C, 0x24, 0x20 };
const uint8_t kRequestSig[] = { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x4C, 0x89, 0xC8, 0x4C, 0x8B, 0x8C, 0x24, 0xB8, 0x00,
                                0x00, 0x00, 0x48, 0x89, 0xCF, 0x48, 0x8B, 0x8C, 0x24, 0xB0, 0x00, 0x00, 0x00 };
const uint8_t kMetaSig[] = { 0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x06, 0x00 };

struct Delegate { const void* ctx; uint64_t invoke, copy, destroy; };
static_assert(sizeof(Delegate) == 32, "the game copies a delegate as 32 bytes");
using ResolveFn = uint64_t(__fastcall*)(const void*);
using ModelFn = uint64_t(__fastcall*)(uint64_t, uint32_t*, uint8_t);
using LookFn = uint8_t*(__fastcall*)(uint8_t*, uint32_t, uint32_t);
using RecordFn = uint64_t(__fastcall*)(const uint8_t*);
using DressFn = uint8_t(__fastcall*)(uint64_t, const uint8_t*, uint8_t, uint64_t, const Delegate*, const Delegate*);
using ResidentFn = uint8_t(__fastcall*)(const uint8_t*);
using RequestFn = void*(__fastcall*)(uint8_t*, const uint8_t*, uint32_t, const float*, const Delegate*, const Delegate*);
using MetaFn = uint64_t(__fastcall*)(uint32_t);

uint64_t g_base = 0;
int g_state = 0;   // 0 unchecked, 1 ready, -1 not this build
bool g_faulted = false;
const char* g_why = "";

bool readable(uint64_t p, size_t n) {
    if (p < 0x10000 || p + n < p) return false;
    MEMORY_BASIC_INFORMATION mi;
    for (uint64_t q = p & ~0xFFFull; q < p + n; q += 0x1000)
        if (!VirtualQuery(reinterpret_cast<void*>(q), &mi, sizeof mi) || mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            !(mi.Protect & 0xEE))
            return false;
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
    if (!same(kResolveRva, kResolveSig, sizeof kResolveSig) || !same(kModelRva, kModelSig, sizeof kModelSig) || !same(kLookRva, kLookSig, sizeof kLookSig) ||
        !same(kRecordRva, kRecordSig, sizeof kRecordSig) || !same(kDressRva, kDressSig, sizeof kDressSig) ||
        !same(kResidentRva, kResidentSig, sizeof kResidentSig) || !same(kRequestRva, kRequestSig, sizeof kRequestSig) ||
        !same(kMetaRva, kMetaSig, sizeof kMetaSig) || !shviIsNativeAvailable(kWearNative) || !shviIsNativeAvailable(kTakeOffNative)) {
        g_why = "the game's look routines aren't where 1.0.2.1 has them";
        SL::event("WEARLOOK", "signature check failed: switched off");
        return false;
    }
    g_state = 1;
    return true;
}

// ---- guarded calls (no C++ objects in these: SEH) ---------------------------------------------------------------
uint64_t guardedResolve(uint64_t a, uint64_t b) {
    alignas(16) uint64_t ref[2] = { a, b };
    __try {
        return reinterpret_cast<ResolveFn>(g_base + kResolveRva)(ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return 0;
    }
}
int guardedModel(uint64_t key, uint32_t* number, uint64_t* record) {
    __try {
        uint32_t n = kNoModel;
        const uint64_t r = reinterpret_cast<ModelFn>(g_base + kModelRva)(key, &n, 1);
        *number = n & kNoModel;
        *record = r;
        return r && *number != kNoModel ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
int guardedLook(uint32_t number, uint32_t index, uint8_t* key16) {
    __try {
        std::memset(key16, 0, 16);
        reinterpret_cast<LookFn>(g_base + kLookRva)(key16, number, index);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
int guardedResident(const uint8_t* key16) {
    __try {
        return reinterpret_cast<ResidentFn>(g_base + kResidentRva)(key16) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
int guardedRequest(const uint8_t* key16) {
    alignas(16) uint8_t out[16] = {};
    alignas(16) float pos[4] = {};
    alignas(16) Delegate none[2] = {};
    __try {
        reinterpret_cast<RequestFn>(g_base + kRequestRva)(out, key16, 0, pos, &none[0], &none[1]);
        return std::memcmp(out, key16, 12) == 0 ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
    }
}
int guardedDress(uint64_t ped, const uint8_t* key16) {
    alignas(16) Delegate none[2] = {};
    __try {
        const uint64_t record = reinterpret_cast<RecordFn>(g_base + kRecordRva)(key16);
        if (!readable(record + kStampOff, 8)) return 2;
        const uint64_t stamp = *reinterpret_cast<const uint64_t*>(record + kStampOff);
        return reinterpret_cast<DressFn>(g_base + kDressRva)(ped, key16, kWholeLook, stamp, &none[0], &none[1]) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faulted = true;
        return -1;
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

uint64_t modelInfo(uint64_t ped) {
    uint64_t info = 0;
    if (ped && readable(ped + kModelInfoOff, 8)) std::memcpy(&info, reinterpret_cast<const void*>(ped + kModelInfoOff), 8);
    return info;
}
bool worn(Ped p, std::vector<Piece>& out) {
    out.clear();
    if (!check() || !N::ENTITY::DOES_ENTITY_EXIST(p)) return false;
    const uint64_t ped = guardedResolve(p.lo, p.hi);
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

// ---- a model's looks --------------------------------------------------------------------------------------------
struct Donor { uint32_t number = 0, filed = 0; uint64_t record = 0; std::vector<uint32_t> ids; };
std::map<uint64_t, Donor> g_donors;   // by model key
// 1 read, 0 the game has no such model loaded in its list / no looks, -1 failed.
int donorOf(uint64_t key, Donor& out) {
    auto it = g_donors.find(key);
    if (it != g_donors.end()) { out = it->second; return out.ids.empty() ? 0 : 1; }
    Donor d;
    const int r = guardedModel(key, &d.number, &d.record);
    if (r < 0) return -1;
    if (!r) return 0;
    if (readable(d.record + kFiledOff, 4)) std::memcpy(&d.filed, reinterpret_cast<const void*>(d.record + kFiledOff), 4);
    alignas(16) uint8_t k[16];
    for (int i = 0; d.filed && i < 128; ++i) {
        if (guardedLook(d.number, uint32_t(i), k) < 0) return -1;
        uint32_t id = 0, under = 0;
        std::memcpy(&id, k, 4);
        std::memcpy(&under, k + 4, 4);
        if (!id || under != d.filed || (i > 0 && id == d.ids.front())) break;
        d.ids.push_back(id);
    }
    g_donors[key] = d;
    SL::event("WEARLOOK", "model %016llX: number %u, filed under %08X, %zu looks", (unsigned long long)key, d.number, d.filed, d.ids.size());
    out = d;
    return d.ids.empty() ? 0 : 1;
}

// ---- peds.txt -----------------------------------------------------------------------------------------------------
struct Model { std::string name; uint64_t key; };
std::vector<std::string> g_cats;
std::vector<std::vector<Model>> g_models;
std::map<uint64_t, std::string> g_names;
bool g_loaded = false;
int g_lastCat = -1;
std::string asiDir() {
    HMODULE hm = nullptr;
    char path[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(&asiDir), &hm) &&
        GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
        std::string d(path);
        const size_t slash = d.find_last_of("\\/");
        if (slash != std::string::npos) { d.resize(slash + 1); return d; }
    }
    return "scripts\\";
}
void loadModels() {
    if (g_loaded) return;
    g_loaded = true;
    std::ifstream in(asiDir() + "ShadesData\\peds.txt");
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        const size_t bar = line.find('|');
        if (bar == std::string::npos) continue;
        std::string cat = line.substr(0, bar), name = line.substr(bar + 1);
        if (cat.rfind("Animals", 0) == 0) continue;
        const size_t bar2 = name.find('|');
        if (bar2 != std::string::npos) name.resize(bar2);
        for (char& c : name) if (c >= 'A' && c <= 'Z') c = char(c + 32);
        if (name.empty()) continue;
        auto ci = std::find(g_cats.begin(), g_cats.end(), cat);
        size_t idx = size_t(ci - g_cats.begin());
        if (ci == g_cats.end()) { g_cats.push_back(cat); g_models.emplace_back(); }
        const uint64_t key = shades::engine::modelKey(name);
        g_models[idx].push_back({ name, key });
        g_names[key] = name;
    }
    // the menu reads the label lists on the render thread under g_mutex: build aside, swap under the lock
    std::vector<std::string> labels;
    for (size_t i = 0; i < g_cats.size(); ++i) labels.push_back(g_cats[i] + " (" + std::to_string(g_models[i].size()) + ")");
    if (labels.empty()) labels.push_back("(ShadesData\\peds.txt not found: rebuild to deploy it)");
    { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); g_catLabels.swap(labels); }
    SL::event("WEARLOOK", "%zu model categories read", g_cats.size());
}
std::string nameOf(uint64_t key) { auto it = g_names.find(key); if (it != g_names.end()) return it->second; char b[24]; std::snprintf(b, sizeof b, "%016llX", (unsigned long long)key); return b; }

// ---- the wear job -------------------------------------------------------------------------------------------------
struct Job {
    bool on = false;
    Ped ped{};
    uint64_t donor = 0;
    int index = 0;
    alignas(16) uint8_t key[16] = {};
    DWORD t0 = 0, nextTry = 0, nextAsk = 0;
    int calls = 0, asks = 0, refusals = 0, last = 2;
    bool quiet = false;
};
Job g_job;
struct Current { bool on = false; uint64_t pedModel = 0, donor = 0; int index = 0; std::set<uint32_t> expect; DWORD expectAt = 0; };
Current g_cur;
std::vector<Piece> g_before;   // what you wore before your first look this session
uint64_t g_beforeModel = 0;
DWORD g_lastApply = 0, g_winStart = 0, g_nextWatch = 0;
int g_winCount = 0;
bool g_paused = false;
std::string g_status = "Your own look";

bool startWear(Ped p, uint64_t donor, int index, bool quiet) {
    if (!check()) { pushToast(std::string("Wear Their Look: ") + g_why); return false; }
    if (g_job.on) { if (!quiet) pushToast("Wear Their Look: still putting a look on"); return false; }
    Donor d;
    const int r = donorOf(donor, d);
    if (r < 0) { if (!quiet) pushToast("Wear Their Look: the game's looks couldn't be read just now: try again"); g_donors.erase(donor); return false; }
    if (r == 0) { if (!quiet) pushToast("Wear Their Look: " + nameOf(donor) + " has no looks of its own (or isn't in the game's model list)"); return false; }
    if (index < 0 || index >= (int)d.ids.size()) { if (!quiet) pushToast("That model has looks 0 to " + std::to_string(d.ids.size() - 1)); return false; }
    Job j;
    j.on = true;
    j.ped = p;
    j.donor = donor;
    j.index = index;
    j.quiet = quiet;
    if (guardedLook(d.number, uint32_t(index), j.key) < 0) { if (!quiet) pushToast("Wear Their Look: the game's looks couldn't be read just now: try again"); return false; }
    uint32_t got = 0, under = 0;
    std::memcpy(&got, j.key, 4);
    std::memcpy(&under, j.key + 4, 4);
    if (got != d.ids[(size_t)index] || under != d.filed) { g_donors.erase(donor); if (!quiet) pushToast("Wear Their Look: that model's looks changed: try again"); return false; }
    // What you wore before your first look: kept for Restore.
    const uint64_t self = R::getEntityModelHash64(R::resolveEntityPtr(p));
    if (!g_cur.on || g_beforeModel != self) {
        std::vector<Piece> now;
        if (worn(p, now) && !now.empty()) { g_before = now; g_beforeModel = self; }
    }
    j.t0 = j.nextAsk = GetTickCount();
    j.nextTry = j.t0 + 750;
    g_job = j;
    g_status = "Putting on " + nameOf(donor) + " look " + std::to_string(index) + "...";
    return true;
}
void jobFrame(DWORD now) {
    Job& j = g_job;
    if (!N::ENTITY::DOES_ENTITY_EXIST(j.ped)) { j.on = false; g_status = "The ped is gone"; return; }
    const int resident = guardedResident(j.key);
    if (resident < 0) { j.on = false; pushToast("Wear Their Look: the game's loader faulted (switched off for this session)"); return; }
    if (resident == 0 && (int)(now - j.nextAsk) >= 0) {
        const int r = guardedRequest(j.key);
        ++j.asks;
        j.nextAsk = now + 1000;
        if (r < 0) { j.on = false; pushToast("Wear Their Look: the game's loader faulted (switched off for this session)"); return; }
        j.refusals = r ? 0 : j.refusals + 1;
        if (j.refusals >= 3) { j.on = false; g_status = "The game wouldn't load that look"; if (!j.quiet) pushToast("Wear Their Look: the game wouldn't load that look"); return; }
    }
    if (resident == 1 && !j.calls && (int)(j.nextTry - now) > 0) j.nextTry = now;
    if ((int)(now - j.nextTry) >= 0) {
        const uint64_t ped = guardedResolve(j.ped.lo, j.ped.hi);
        if (!ped) { j.on = false; return; }
        j.last = guardedDress(ped, j.key);
        ++j.calls;
        if (j.last < 0) { j.on = false; pushToast("Wear Their Look: the game's dressing faulted (switched off for this session)"); return; }
        if (j.last == 1) {
            SL::event("WEARLOOK", "%s look %d on after %.2f s, %d call(s), %d ask(s)", nameOf(j.donor).c_str(), j.index, (now - j.t0) / 1000.0, j.calls, j.asks);
            g_cur.on = true;
            g_cur.pedModel = R::getEntityModelHash64(R::resolveEntityPtr(j.ped));
            g_cur.donor = j.donor;
            g_cur.index = j.index;
            g_cur.expect.clear();
            g_cur.expectAt = now + 1500;   // its pieces, read once they're all on
            g_lastApply = now;
            g_status = "Wearing " + nameOf(j.donor) + " look " + std::to_string(j.index);
            if (!j.quiet) pushToast("Wearing " + nameOf(j.donor) + " look " + std::to_string(j.index));
            j.on = false;
            return;
        }
        j.nextTry = now + 250;
    }
    if (now - j.t0 >= 10000) {
        SL::event("WEARLOOK", "%s look %d not put on after 10 s: %d calls, %d asks, last %s", nameOf(j.donor).c_str(), j.index, j.calls, j.asks,
                  j.last == 2 ? "no outfit record" : "not taken");
        g_status = j.last == 2 ? "Its files didn't load" : "The game didn't take it";
        if (!j.quiet) pushToast("Wear Their Look: " + g_status);
        j.on = false;
    }
}

// ---- Keep It On -----------------------------------------------------------------------------------------------------
void watchFrame(const ShadesState& s, Ped me, DWORD now) {
    if (!g_cur.on || g_job.on || (int)(now - g_nextWatch) < 0) return;
    g_nextWatch = now + 500;
    if (R::getEntityModelHash64(R::resolveEntityPtr(me)) != g_cur.pedModel) return;   // another character now
    std::vector<Piece> on;
    if (!worn(me, on)) return;
    if (g_cur.expect.empty()) {
        if ((int)(now - g_cur.expectAt) < 0) return;
        for (const Piece& p : on) if (p.item) g_cur.expect.insert(p.item);
        SL::event("WEARLOOK", "the look's %zu pieces noted", g_cur.expect.size());
        return;
    }
    if (!s.wearLookKeep || g_paused) return;
    size_t still = 0;
    for (const Piece& p : on) still += g_cur.expect.count(p.item);
    if (still * 2 >= g_cur.expect.size()) return;
    if (now - g_lastApply < 3000) return;
    if (now - g_winStart > 60000) { g_winStart = now; g_winCount = 0; }
    if (++g_winCount > 5) {
        g_paused = true;
        g_status = "Paused: the game keeps changing your look (a scripted outfit?)";
        pushToast("Wear Their Look: the game keeps changing your look, so Keep It On is paused (wear it again to resume)");
        return;
    }
    SL::event("WEARLOOK", "the game changed the look (%zu of %zu pieces left): putting it back", still, g_cur.expect.size());
    const auto keep = g_cur.expect;
    if (startWear(me, g_cur.donor, g_cur.index, true)) g_cur.expect = keep;
    g_lastApply = now;
}

// ---- Restore ------------------------------------------------------------------------------------------------------
struct RestoreJob { bool on = false; Ped ped{}; int step = 0; DWORD at = 0, t0 = 0; };
RestoreJob g_restore;
void restoreFrame(DWORD now) {
    RestoreJob& r = g_restore;
    if (!N::ENTITY::DOES_ENTITY_EXIST(r.ped)) { r.on = false; return; }
    if ((int)(now - r.at) < 0) return;
    if (r.step == 0) {   // ask for every piece you wore
        int asked = 0, in = 0, keyed = 0;
        for (const Piece& p : g_before) {
            if (!p.hasKey) continue;
            ++keyed;
            alignas(16) uint8_t k[16] = {};
            std::memcpy(k, &p.lo, 8);
            std::memcpy(k + 8, &p.hi, 4);
            const int res = guardedResident(k);
            if (res == 1) ++in;
            else if (res == 0) { guardedRequest(k); ++asked; }
        }
        if (in < keyed && now - r.t0 < 5000) { r.at = now + 250; return; }
        for (const Piece& p : g_before)
            if (p.hasKey) shvi::invoke<int>(kWearNative, r.ped, p.lo, uint64_t(p.hi), 1);
        SL::event("WEARLOOK", "restore: %d of %d pieces back on (%d asked for)", in, keyed, asked);
        r.step = 1;
        r.at = now + 600;
        return;
    }
    // take off the look's pieces in categories you had nothing in
    std::set<uint32_t> items, cats;
    for (const Piece& p : g_before) { items.insert(p.item); cats.insert(p.cat); }
    std::vector<Piece> on;
    int off = 0;
    if (worn(r.ped, on))
        for (const Piece& p : on)
            if (p.item && !items.count(p.item) && !cats.count(p.cat)) { shvi::invoke<void>(kTakeOffNative, r.ped, uint64_t(p.item)); ++off; }
    SL::event("WEARLOOK", "restore pass %d: %d piece(s) of the look taken off", r.step, off);
    if (r.step++ < 2) { r.at = now + 1500; return; }
    r.on = false;
    g_status = "Your own look";
    pushToast("Your own look is back");
}

// ---- saved looks ----------------------------------------------------------------------------------------------------
std::string iniPath() { return asiDir() + "ShadesWearLook.ini"; }
std::map<uint64_t, std::pair<std::string, int>> g_saved;   // protagonist model key -> donor name, look
bool g_savedLoaded = false, g_autoDone = false;
DWORD g_controlSince = 0;
void loadSaved() {
    if (g_savedLoaded) return;
    g_savedLoaded = true;
    std::ifstream in(iniPath());
    std::string line;
    while (std::getline(in, line)) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        const uint64_t who = std::strtoull(line.substr(0, eq).c_str(), nullptr, 16);
        const std::string v = line.substr(eq + 1);
        const size_t comma = v.find(',');
        if (!who || comma == std::string::npos) continue;
        g_saved[who] = { v.substr(0, comma), std::atoi(v.c_str() + comma + 1) };
    }
}
void writeSaved() {
    std::ofstream out(iniPath(), std::ios::trunc);
    out << "# Wear Their Look: protagonist model key = model name, look number (written by ShadesMenu)\n";
    for (const auto& kv : g_saved) {
        char b[32];
        std::snprintf(b, sizeof b, "%016llX", (unsigned long long)kv.first);
        out << b << "=" << kv.second.first << "," << kv.second.second << "\n";
    }
}

Ped nearestNpc(Ped me, float reach) {
    const Vec3 at = N::ENTITY::GET_ENTITY_COORDS(me, true);
    alignas(16) ShviGuid buf[256];
    const int n = shades::engine::pools::getAllPeds(buf, 256);
    Ped best{};
    float bd = reach;
    for (int i = 0; i < n; ++i) {
        Ped p(buf[i]);
        if (p == me || !N::ENTITY::DOES_ENTITY_EXIST(p) || !N::PED::IS_PED_HUMAN(p)) continue;
        const Vec3 o = N::ENTITY::GET_ENTITY_COORDS(p, true);
        const float d = std::sqrt((o.x - at.x) * (o.x - at.x) + (o.y - at.y) * (o.y - at.y) + (o.z - at.z) * (o.z - at.z));
        if (d < bd) bd = d, best = p;
    }
    return best;
}
// One of the looks of that NPC's model whose files are in (the one it wears is among them); pressing again on the
// same model goes to the next one.
uint64_t g_npcModel = 0;
int g_npcCycle = 0;
void wearFromNpc(Ped me, Ped npc) {
    if (!npc.valid()) { pushToast("No one near enough"); return; }
    const uint64_t key = R::getEntityModelHash64(R::resolveEntityPtr(npc));
    Donor d;
    const int r = donorOf(key, d);
    if (r <= 0) { pushToast("Wear Their Look: " + nameOf(key) + (r < 0 ? ": the looks couldn't be read" : " has no looks of its own")); return; }
    std::vector<int> in;
    for (int i = 0; i < (int)d.ids.size(); ++i) {
        alignas(16) uint8_t k[16];
        if (guardedLook(d.number, uint32_t(i), k) <= 0) continue;
        if (guardedResident(k) == 1) in.push_back(i);
    }
    if (key != g_npcModel) { g_npcModel = key; g_npcCycle = 0; }
    const int idx = in.empty() ? 0 : in[size_t(g_npcCycle++) % in.size()];
    if (startWear(me, key, idx, false) && in.size() > 1) pushToast(nameOf(key) + ": " + std::to_string(in.size()) + " looks loaded near you, press again for the next");
}
} // namespace

void tick(ShadesState& s, HudSnapshot& snap, Ped player) {
    loadModels();
    loadSaved();
    if (s.wearLookCat != g_lastCat || g_modelLabels.empty()) {
        g_lastCat = s.wearLookCat;
        std::vector<std::string> labels;
        if (s.wearLookCat >= 0 && s.wearLookCat < (int)g_models.size())
            for (const Model& m : g_models[(size_t)s.wearLookCat]) labels.push_back(m.name);
        if (labels.empty()) labels.push_back("-");
        s.wearLookModel = 0;
        // swap under the lock, and reset the menu's own index (s is only this frame's copy of the menu state)
        { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); g_modelLabels.swap(labels); shades::g_state.wearLookModel = 0; }
    }
    const DWORD now = GetTickCount();
    std::snprintf(snap.wearLookStatus, sizeof snap.wearLookStatus, "%s", g_status.c_str());
    if (!player.valid()) return;
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;
    if (g_job.on) jobFrame(now);
    else if (g_restore.on) restoreFrame(now);
    else watchFrame(s, player, now);
    // A saved look goes back on once you've been in control 4 s (after a load).
    if (!g_autoDone && !g_job.on && check()) {
        const bool control = !N::CAMERA::IS_SCREEN_FADED_OUT() && !N::STREAMING::IS_PLAYER_SWITCH_IN_PROGRESS();
        if (!control) g_controlSince = 0;
        else if (!g_controlSince) g_controlSince = now;
        else if (now - g_controlSince > 4000) {
            g_autoDone = true;
            const uint64_t self = R::getEntityModelHash64(R::resolveEntityPtr(player));
            auto it = g_saved.find(self);
            if (it != g_saved.end()) {
                SL::event("WEARLOOK", "saved look %s %d going back on", it->second.first.c_str(), it->second.second);
                startWear(player, shades::engine::modelKey(it->second.first), it->second.second, true);
            }
        }
    }
}

bool handleAction(ActionId act, ShadesState& s, Ped player) {
    if (act != ActionId::WearLookWear && act != ActionId::WearLookNearest && act != ActionId::WearLookAimed && act != ActionId::WearLookRestore &&
        act != ActionId::WearLookSave && act != ActionId::WearLookForget)
        return false;
    loadModels();
    loadSaved();
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active() || !player.valid()) return true;
    if (!check()) { pushToast(std::string("Wear Their Look: ") + g_why); return true; }
    g_paused = false;
    g_winCount = 0;
    switch (act) {
        case ActionId::WearLookWear: {
            if (s.wearLookCat < 0 || s.wearLookCat >= (int)g_models.size() || g_models[(size_t)s.wearLookCat].empty()) { pushToast("Pick a model first"); break; }
            const auto& list = g_models[(size_t)s.wearLookCat];
            const Model& m = list[(size_t)std::clamp(s.wearLookModel, 0, (int)list.size() - 1)];
            startWear(player, m.key, std::max(0, s.wearLookIndex), false);
            break;
        }
        case ActionId::WearLookNearest: wearFromNpc(player, nearestNpc(player, 30.f)); break;
        case ActionId::WearLookAimed: {
            shvi::Entity e{};
            if (!N::PLAYER::GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(0, &e) || !e.valid() || !N::ENTITY::IS_ENTITY_A_PED(e)) { pushToast("Aim at someone first (hold aim, then press)"); break; }
            wearFromNpc(player, Ped(e));
            break;
        }
        case ActionId::WearLookRestore:
            if (g_before.empty()) { pushToast("You haven't worn a look this session"); break; }
            if (g_beforeModel != R::getEntityModelHash64(R::resolveEntityPtr(player))) { pushToast("That look belongs to the other character: switch back first"); break; }
            if (g_job.on) { pushToast("Still putting a look on"); break; }
            g_cur = Current{};
            g_restore = RestoreJob{ true, player, 0, GetTickCount(), GetTickCount() };
            g_status = "Putting your own look back...";
            break;
        case ActionId::WearLookSave: {
            if (!g_cur.on) { pushToast("Wear a look first"); break; }
            g_saved[g_cur.pedModel] = { nameOf(g_cur.donor), g_cur.index };
            writeSaved();
            pushToast("Saved: " + nameOf(g_cur.donor) + " look " + std::to_string(g_cur.index) + " goes back on after a load");
            break;
        }
        case ActionId::WearLookForget: {
            const uint64_t self = R::getEntityModelHash64(R::resolveEntityPtr(player));
            if (g_saved.erase(self)) { writeSaved(); pushToast("This character's saved look is forgotten"); }
            else pushToast("This character has no saved look");
            break;
        }
        default: break;
    }
    return true;
}

void shutdown() {
    g_job.on = false;
    g_restore.on = false;
}

} // namespace shades::features::wear_look
