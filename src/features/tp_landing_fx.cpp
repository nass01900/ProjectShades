// Teleport Landing + Locations - see tp_landing_fx.h. Ported 2026-12-12 from Kerosene 0.11.0-alpha (MIT).

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/tp_landing_fx.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace N  = shvi::natives;
namespace SL = shades::engine::scene_log;
using shvi::Entity;
using shvi::Vec3;
using shvi::Guid;

namespace shades::features::tp_landing {

std::vector<std::string> g_regionLabels = { "(ShadesData\\locations.txt)" };
std::vector<std::string> g_placeLabels = { "-" };

namespace {
struct Step { float h; int ms; };
constexpr Step kSteps[] = { { 40.f, 1400 }, { 140.f, 700 }, { 8.f, 700 }, { 280.f, 600 }, { 450.f, 600 }, { 650.f, 600 }, { 850.f, 600 } };
constexpr int kGroundBudgetMs = 10000;
constexpr int kSettleMinMs = 200, kSettleMaxMs = 1500;
constexpr int kExactMinMs = 250, kExactMaxMs = 3000;
constexpr DWORD kWatchMs = 2500;
constexpr uint64_t kGroundAndNormal = 0x9CE61954D5D63565ull;   // GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD (pos, float*, float*)
constexpr uint64_t kCollisionLoaded = 0xAD4630A3414E9FF6ull;   // HAS_COLLISION_LOADED_AROUND_ENTITY (entity)

bool g_noclip = false, g_keepFrozen = false;

bool usable(Entity e) { return e.valid() && N::ENTITY::DOES_ENTITY_EXIST(e) && !N::ENTITY::IS_ENTITY_DEAD(e); }
void place(Entity e, Vec3 p) { N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, p, true, false, false); }
void hold(Entity e) { if (!g_noclip) N::ENTITY::FREEZE_ENTITY_POSITION(e, true); }
void release(Entity e) {
    if (!N::ENTITY::DOES_ENTITY_EXIST(e) || g_noclip) return;
    const bool keep = g_keepFrozen && N::ENTITY::IS_ENTITY_A_PED(e);
    N::ENTITY::FREEZE_ENTITY_POSITION(e, keep);
    N::ENTITY::SET_ENTITY_VELOCITY(e, Vec3(0, 0, 0));
}
float lift(Entity e) { return N::ENTITY::IS_ENTITY_A_PED(e) ? 1.0f : 1.3f; }
void request(float x, float y, float z) { N::WORLD::REQUEST_COLLISION_AT_COORD(Vec3(x, y, z)); }
bool groundZ(float x, float y, float* z) {
    alignas(16) float found[4] = {};
    alignas(16) float normal[4] = {};
    bool ok = false;
    if (shviIsNativeAvailable(kGroundAndNormal)) ok = shvi::invoke<int>(kGroundAndNormal, Vec3(x, y, 1000.f), found, normal) != 0;
    else ok = N::WORLD::GET_GROUND_Z_FOR_3D_COORD(Vec3(x, y, 1000.f), 0, found) != 0;
    if (!ok || !std::isfinite(found[0])) return false;
    *z = found[0];
    return true;
}
bool collisionLoaded(Entity e) { return shviIsNativeAvailable(kCollisionLoaded) && shvi::invoke<int>(kCollisionLoaded, e) != 0; }
bool waterAt(float x, float y, float ground, float* out) {
    const float refs[] = { ground + 3.f, (std::max)(ground, 0.f) + 40.f };
    for (float ref : refs) {
        float w = 0.f;
        if (!N::WEATHER::GET_WATER_HEIGHT_NO_WAVES(Vec3(x, y, ref), &w)) continue;
        if (std::isfinite(w) && w > ground + 0.3f && w < ground + 80.f && w > -20.f && w < 300.f) { *out = w; return true; }
    }
    return false;
}

enum Phase { IDLE, EXACT, FIND, SETTLE, HOME, RESCUE };
struct Job {
    Phase ph = IDLE;
    Entity e{};
    Vec3 to{};
    std::string label;
    Vec3 home{};
    float homeHeading = 0.f;
    DWORD start = 0, phaseStart = 0;
    // holds (exact / home / rescue)
    Vec3 holdAt{};
    int minMs = 0, maxMs = 0;
    DWORD probeSince = 0;
    bool gameSaid = false;
    // ground search
    std::vector<Step> steps;
    size_t step = 0;
    DWORD stepStart = 0;
    float heldAt = 0.f, cand = 0.f;
    DWORD sameSince = 0;
    int rescues = 0;
    bool quiet = false;
};
Job g_job;
struct Watch { bool on = false; Entity e{}; Vec3 at{}; float floor = 0.f; Vec3 home{}; float homeHeading = 0.f; std::string label; DWORD until = 0; int rescues = 0; };
Watch g_watch;

void watch(const Job& j, Vec3 at, float floor, int rescues) {
    g_watch = Watch{ true, j.e, at, floor, j.home, j.homeHeading, j.label, GetTickCount() + kWatchMs, rescues };
}
void startHold(Phase ph, Vec3 at, int minMs, int maxMs) {
    g_job.ph = ph;
    g_job.holdAt = at;
    g_job.minMs = minMs;
    g_job.maxMs = maxMs;
    g_job.phaseStart = GetTickCount();
    g_job.probeSince = 0;
    hold(g_job.e);
    place(g_job.e, at);
}
// One frame of a hold: true when it's done (*loaded says how).
bool holdFrame(DWORD now, bool* loaded) {
    Job& j = g_job;
    const int t = int(now - j.phaseStart);
    request(j.holdAt.x, j.holdAt.y, j.holdAt.z);
    place(j.e, j.holdAt);
    float gz;
    if (groundZ(j.holdAt.x, j.holdAt.y, &gz)) { if (!j.probeSince) j.probeSince = now; }
    else j.probeSince = 0;
    const bool game = collisionLoaded(j.e);
    if (game) j.gameSaid = true;
    const bool probeLong = j.probeSince && now - j.probeSince >= 600;
    if (t >= j.minMs && (game || probeLong)) { *loaded = true; return true; }
    if (t >= j.maxMs) { *loaded = false; return true; }
    return false;
}
void finishLanding(float ground, float z, bool water, bool seaLevel) {
    Job& j = g_job;
    const float up = water && N::ENTITY::IS_ENTITY_A_PED(j.e) ? 0.5f : lift(j.e);
    const Vec3 at(j.to.x, j.to.y, z + up);
    place(j.e, at);
    release(j.e);
    SL::event("TELEPORT", "%s: (%.1f, %.1f) ground %.1f%s found in %d ms (held at %.0f m, collision %s), put at %.1f", j.label.c_str(), j.to.x, j.to.y,
              ground, water ? (seaLevel ? ", sea level" : ", water") : "", int(GetTickCount() - j.start), j.heldAt,
              j.gameSaid ? "reported loaded" : "found by probe", at.z);
    watch(j, at, water ? (std::min)(ground, z) - 10.f : ground - 4.f, 0);
    if (!j.quiet) pushToast(std::string(water ? "Teleported to " + j.label + " (in the water)" : "Teleported to " + j.label));
    else if (water) pushToast("Landed in the water");
    j.ph = IDLE;
}

void jobFrame(DWORD now) {
    Job& j = g_job;
    if (!usable(j.e)) { if (j.e.valid()) release(j.e); j.ph = IDLE; return; }   // died or vanished while held: never leave it frozen
    switch (j.ph) {
        case EXACT: {
            bool loaded = false;
            if (!holdFrame(now, &loaded)) return;
            release(j.e);
            SL::event("TELEPORT", "%s: exact spot (%.1f, %.1f, %.1f), collision %s in %d ms", j.label.c_str(), j.to.x, j.to.y, j.to.z,
                      loaded ? (j.gameSaid ? "reported loaded" : "found by probe") : "not confirmed", int(now - j.start));
            watch(j, j.to, j.to.z - 8.f, 0);
            if (!j.quiet) pushToast("Teleported to " + j.label);
            j.ph = IDLE;
            return;
        }
        case HOME: {
            bool loaded = false;
            if (!holdFrame(now, &loaded)) return;
            N::ENTITY::SET_ENTITY_HEADING(j.e, j.homeHeading);
            release(j.e);
            j.ph = IDLE;
            return;
        }
        case RESCUE: {
            bool loaded = false;
            if (!holdFrame(now, &loaded)) return;
            release(j.e);
            watch(j, j.holdAt, g_watch.floor, j.rescues);
            j.ph = IDLE;
            return;
        }
        case FIND: {
            if (int(now - j.start) >= kGroundBudgetMs) {
                float w;
                if (waterAt(j.to.x, j.to.y, -30.f, &w)) { finishLanding(-30.f, w, true, false); return; }
                SL::event("TELEPORT", "%s: no ground at (%.1f, %.1f) after %d ms: back where you were", j.label.c_str(), j.to.x, j.to.y, kGroundBudgetMs);
                pushToast(j.label + ": the ground there didn't load (off the map?), so you're back where you were");
                startHold(HOME, j.home, kExactMinMs, kExactMaxMs);
                return;
            }
            const Step& st = j.steps[j.step % j.steps.size()];
            const Vec3 at(j.to.x, j.to.y, st.h);
            request(j.to.x, j.to.y, st.h);
            if (st.h > 60.f) request(j.to.x, j.to.y, 20.f);
            place(j.e, at);
            if (groundZ(j.to.x, j.to.y, &j.cand)) {
                j.heldAt = st.h;
                j.ph = SETTLE;
                j.phaseStart = j.sameSince = now;
                return;
            }
            if (int(now - j.stepStart) >= st.ms) { ++j.step; j.stepStart = now; }
            return;
        }
        case SETTLE: {
            const Vec3 at(j.to.x, j.to.y, j.cand + lift(j.e));
            place(j.e, at);
            request(j.to.x, j.to.y, j.cand);
            float again;
            if (groundZ(j.to.x, j.to.y, &again) && std::fabs(again - j.cand) > 0.3f) { j.cand = again; j.sameSince = now; }
            const bool loaded = collisionLoaded(j.e);
            if (loaded) j.gameSaid = true;
            const int same = int(now - j.sameSince), total = int(now - j.phaseStart);
            if (!((same >= kSettleMinMs && (loaded || total >= 600)) || total >= kSettleMaxMs)) return;
            float w;
            if (waterAt(j.to.x, j.to.y, j.cand, &w)) finishLanding(j.cand, w, true, false);
            else if (j.cand < -0.5f) finishLanding(j.cand, 0.f, true, true);   // the sea bed: the surface is sea level
            else finishLanding(j.cand, j.cand, false, false);
            return;
        }
        default: return;
    }
}

void watchFrame(DWORD now) {
    if (!g_watch.on || g_job.ph != IDLE) return;
    if ((int)(now - g_watch.until) > 0 || !usable(g_watch.e) || g_noclip) { g_watch.on = false; return; }
    const Vec3 p = N::ENTITY::GET_ENTITY_COORDS(g_watch.e, true);
    if (p.z >= g_watch.floor) return;
    const Watch w = g_watch;
    g_watch.on = false;
    SL::event("TELEPORT", "%s: sank to z %.1f (floor %.1f): %s", w.label.c_str(), p.z, w.floor, w.rescues < 2 ? "put back on top" : "going back");
    g_job = Job{};
    g_job.e = w.e;
    g_job.label = w.label;
    g_job.home = w.home;
    g_job.homeHeading = w.homeHeading;
    g_job.start = now;
    if (w.rescues < 2) {
        g_job.rescues = w.rescues + 1;
        g_watch.floor = w.floor;
        startHold(RESCUE, w.at, 500, kExactMaxMs);
    } else {
        pushToast(w.label + ": the ground there wouldn't hold you, so you're back where you were");
        startHold(HOME, w.home, kExactMinMs, kExactMaxMs);
    }
}

// ---- locations --------------------------------------------------------------------------------
struct Place { std::string name, region, district, category, flags; float x, y, z; };
std::vector<Place> g_places;
std::vector<std::string> g_regions;
std::vector<int> g_view;
int g_lastRegion = -1;
bool g_locLoaded = false;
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
std::string unquote(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
    return s;
}
void loadLocations() {
    if (g_locLoaded) return;
    g_locLoaded = true;
    std::ifstream in(asiDir() + "ShadesData\\locations.txt");
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f;
        size_t start = 0;
        for (;;) {
            const size_t p = line.find('|', start);
            f.push_back(line.substr(start, p == std::string::npos ? std::string::npos : p - start));
            if (p == std::string::npos) break;
            start = p + 1;
        }
        if (f.size() < 9) continue;
        Place pl;
        pl.x = std::strtof(f[1].c_str(), nullptr);
        pl.y = std::strtof(f[2].c_str(), nullptr);
        pl.z = std::strtof(f[3].c_str(), nullptr);
        pl.region = unquote(f[4]);
        pl.district = unquote(f[5]);
        pl.category = unquote(f[6]);
        pl.flags = unquote(f[7]);
        pl.name = unquote(f[8]);
        if (pl.name.empty() || !std::isfinite(pl.x) || !std::isfinite(pl.y) || !std::isfinite(pl.z)) continue;
        g_places.push_back(pl);
        if (std::find(g_regions.begin(), g_regions.end(), pl.region) == g_regions.end()) g_regions.push_back(pl.region);
    }
    std::sort(g_places.begin(), g_places.end(), [](const Place& a, const Place& b) {
        return a.district != b.district ? a.district < b.district : a.name < b.name;
    });
    // the menu reads these lists on the render thread under g_mutex: build aside, then swap under the lock
    std::vector<std::string> labels;
    labels.push_back("All places (" + std::to_string(g_places.size()) + ")");
    for (const std::string& r : g_regions) {
        int n = 0;
        for (const Place& p : g_places) n += p.region == r;
        labels.push_back(r + " (" + std::to_string(n) + ")");
    }
    if (g_places.empty()) labels = { "(ShadesData\\locations.txt not found: rebuild to deploy it)" };
    { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_regionLabels.swap(labels); }
    SL::event("TELEPORT", "%zu locations in %zu regions read", g_places.size(), g_regions.size());
}
void rebuildView(int region) {
    g_view.clear();
    std::vector<std::string> labels;
    const std::string want = region > 0 && region <= (int)g_regions.size() ? g_regions[(size_t)region - 1] : std::string();
    for (int i = 0; i < (int)g_places.size(); ++i) {
        const Place& p = g_places[(size_t)i];
        if (!want.empty() && p.region != want) continue;
        g_view.push_back(i);
        labels.push_back(p.name + " (" + p.district + ")");
    }
    if (labels.empty()) labels.push_back("-");
    { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_placeLabels.swap(labels); }
}
} // namespace

bool busy() { return g_job.ph != IDLE; }

void shutdown() {
    if (g_job.ph != IDLE && g_job.e.valid()) release(g_job.e);
    g_job.ph = IDLE;
}

bool begin(Entity ent, Vec3 pos, bool findGround, const std::string& label) {
    if (g_job.ph != IDLE) { pushToast("Still teleporting"); return false; }
    if (!usable(ent)) { pushToast("Can't teleport right now"); return false; }
    g_watch.on = false;
    g_job = Job{};
    g_job.e = ent;
    g_job.to = pos;
    g_job.label = label.empty() ? std::string("there") : label;
    g_job.quiet = label.empty();
    g_job.home = N::ENTITY::GET_ENTITY_COORDS(ent, true);
    g_job.homeHeading = N::ENTITY::GET_ENTITY_HEADING(ent);
    g_job.start = GetTickCount();
    if (!findGround) { startHold(EXACT, pos, kExactMinMs, kExactMaxMs); return true; }
    g_job.steps.assign(std::begin(kSteps), std::end(kSteps));
    if (pos.z > 1.f) g_job.steps.insert(g_job.steps.begin(), Step{ pos.z + 30.f, 700 });   // the spot's own height first
    g_job.ph = FIND;
    g_job.stepStart = g_job.start;
    hold(ent);
    return true;
}

void tick(ShadesState& s, HudSnapshot& snap) {
    g_noclip = s.noclip;
    g_keepFrozen = s.freezePos;
    loadLocations();
    if (s.locationCat != g_lastRegion) { g_lastRegion = s.locationCat; rebuildView(s.locationCat); s.locationIdx = 0; }
    const int i = s.locationIdx >= 0 && s.locationIdx < (int)g_view.size() ? g_view[(size_t)s.locationIdx] : -1;
    if (i >= 0) {
        const Place& p = g_places[(size_t)i];
        std::snprintf(snap.locationInfo, sizeof snap.locationInfo, "%s, %s | %s%s%s", p.district.c_str(), p.region.c_str(), p.category.c_str(),
                      p.flags.empty() ? "" : " | ", p.flags.c_str());
    } else std::snprintf(snap.locationInfo, sizeof snap.locationInfo, "-");
    if (g_job.ph == IDLE && !g_watch.on) return;
    shades::engine::ScriptCtxGuard ctx;
    if (!ctx.active()) return;
    const DWORD now = GetTickCount();
    if (g_job.ph != IDLE) jobFrame(now);
    else watchFrame(now);
}

bool handleAction(ActionId act, ShadesState& s, Entity moveEnt) {
    if (act != ActionId::LocationTeleport) return false;
    loadLocations();
    const int i = s.locationIdx >= 0 && s.locationIdx < (int)g_view.size() ? g_view[(size_t)s.locationIdx] : -1;
    if (i < 0) { pushToast("Pick a place first"); return true; }
    const Place& p = g_places[(size_t)i];
    begin(moveEnt, Vec3(p.x, p.y, p.z), p.z == 0.f, p.name);
    return true;
}

} // namespace shades::features::tp_landing
