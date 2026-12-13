#include "features/addon_host_fx.h"

#include "engine/crash_shield.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/script_ctx.h"
#include "../third_party/kerosene_sdk/kerosene_addon.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <memory>

namespace shades::features::addon_host {
namespace {

namespace SL = shades::engine::scene_log;
namespace CSH = shades::engine::crash_shield;

constexpr int kActionSlots = 16;
constexpr size_t kMaxItems = 1024, kMaxMenus = 64, kMaxJobs = 64;

struct Addon;

struct Item {
    Addon* owner = nullptr;
    uint32_t menu = 0;         // handle of the page it is on
    UiKind kind = UiKind::Info;
    char label[KEROSENE_MAX_LABEL + 1] = "";
    char desc[KEROSENE_MAX_DESCRIPTION + 1] = "";
    char fmt[48] = "%.2f";
    bool b = false, bSent = false;
    float f = 0, fSent = 0, fMin = 0, fMax = 1, fStep = 0.1f;
    int i = 0, iSent = 0, iMin = 0, iMax = 10, iStep = 1;
    std::vector<std::string> options;
    uint32_t link = 0;         // Folder: the page it opens
    int actionSlot = -1;
    bool hidden = false, saved = false;
    char info[192] = "";       // what the menu shows (g_mutex)
    char infoNext[192] = "";   // the addon's latest text (script thread), copied to info when the menu isn't drawing
    void* user = nullptr;
    KeroActionFn onAction = nullptr;
    KeroToggleFn onToggle = nullptr;
    KeroIntFn onInt = nullptr;
    KeroFloatFn onFloat = nullptr;
    KeroTextFn onInfo = nullptr;
};

struct Menu { Addon* owner = nullptr; char title[KEROSENE_MAX_LABEL + 1] = ""; };
struct Sub { uint32_t type; KeroEventFn fn; void* user; };
struct Job { KeroJobFn fn; void* user; };

struct Addon {
    HMODULE mod = nullptr;
    std::string file, dir;
    KeroseneAddonInfoV1 info{};
    KeroseneApiV1 api{};
    KeroseneAddonShutdownFn shutdownFn = nullptr;
    KeroTickFn tickFn = nullptr;
    void* tickUser = nullptr;
    std::vector<Sub> subs;
    std::vector<Job> jobs;
    std::map<std::string, std::string> values;   // values.ini
    bool valuesDirty = false;
    bool active = false, faulted = false;
};

// Handles are index + 1. deque: rows never move, the menu keeps pointers into them.
std::deque<Item> g_items;
std::deque<Menu> g_menus;
std::vector<std::unique_ptr<Addon>> g_addons;
Item* g_actionItem[kActionSlots] = {};
uint32_t g_version = 0;
bool g_loaded = false, g_prevMenuOpen = false;
double g_infoAt = 0;
bool g_infoDirty = false;
std::string g_status = "Not loaded yet";

Addon* A(void* ctx) { return static_cast<Addon*>(ctx); }
Item* itemOf(Addon* a, KeroItem h) {
    if (!a || h == 0 || h > g_items.size()) return nullptr;
    Item& it = g_items[h - 1];
    return it.owner == a ? &it : nullptr;
}
Menu* menuOf(Addon* a, KeroMenu h) {
    if (!a || h == 0 || h > g_menus.size()) return nullptr;
    Menu& m = g_menus[h - 1];
    return m.owner == a ? &m : nullptr;
}
void put(char* dst, size_t cap, const char* src) { std::snprintf(dst, cap, "%s", src ? src : ""); }

// A Kerosene number format has exactly one conversion; anything else would read a missing argument.
void safeFmt(char* dst, size_t cap, const char* fmt, bool isFloat) {
    int conv = 0;
    bool ok = fmt && fmt[0];
    for (const char* p = ok ? fmt : ""; *p && ok; ++p) {
        if (*p != '%') continue;
        if (p[1] == '%') { ++p; continue; }
        ++p;
        while (*p && std::strchr("+- #0123456789.", *p)) ++p;
        if (!*p || !std::strchr(isFloat ? "fge" : "di", *p)) { ok = false; break; }
        ++conv;
    }
    put(dst, cap, (ok && conv == 1) ? fmt : (isFloat ? "%.2f" : "%d"));
}

std::string valueKey(const Item& it) {
    const Menu* m = (it.menu && it.menu <= g_menus.size()) ? &g_menus[it.menu - 1] : nullptr;
    return std::string(m ? m->title : "") + "/" + it.label;
}
void loadValues(Addon& a) {
    std::ifstream in(a.dir + "values.ini");
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.rfind('=');
        if (eq != std::string::npos && eq > 0) a.values[line.substr(0, eq)] = line.substr(eq + 1);
    }
}
void saveValues(Addon& a) {
    std::ofstream out(a.dir + "values.ini", std::ios::trunc);
    for (const auto& kv : a.values) out << kv.first << "=" << kv.second << "\n";
    a.valuesDirty = false;
}
void noteValue(Item& it) {
    if (!it.saved || !it.owner) return;
    char v[32] = "";
    if (it.kind == UiKind::Toggle) std::snprintf(v, sizeof v, "%d", it.b ? 1 : 0);
    else if (it.kind == UiKind::Float) std::snprintf(v, sizeof v, "%g", it.f);
    else if (it.kind == UiKind::Int || it.kind == UiKind::List) std::snprintf(v, sizeof v, "%d", it.i);
    else return;
    it.owner->values[valueKey(it)] = v;
    it.owner->valuesDirty = true;
}
void dropRow(Item& it) {
    it.hidden = true;
    if (it.actionSlot >= 0) { g_actionItem[it.actionSlot] = nullptr; it.actionSlot = -1; }
    it.owner = nullptr;
}

// ---- the API table (script thread; rows are added and retitled under g_mutex because the menu reads them) ----------
// Returns the new row, which is always the last one: its handle is g_items.size().
Item* addItem(void* ctx, KeroMenu menu, UiKind kind, const char* label, const char* desc) {
    Addon* a = A(ctx);
    if (!menuOf(a, menu) || g_items.size() >= kMaxItems) return nullptr;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_items.emplace_back();
    Item& it = g_items.back();
    it.owner = a; it.menu = menu; it.kind = kind;
    put(it.label, sizeof it.label, label);
    put(it.desc, sizeof it.desc, desc);
    ++g_version;
    return &it;
}
KeroItem newest() { return KeroItem(g_items.size()); }

int32_t KEROSENE_CALL apiRegisterTick(void* c, KeroTickFn fn, void* user) {
    if (!c) return KEROSENE_BAD_ARG;
    A(c)->tickFn = fn; A(c)->tickUser = user;
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiUnregister(void* c) {
    if (!c) return KEROSENE_BAD_ARG;
    A(c)->active = false;
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiPostJob(void* c, const char*, KeroJobFn fn, void* user) {
    if (!c || !fn) return KEROSENE_BAD_ARG;
    if (A(c)->jobs.size() >= kMaxJobs) return KEROSENE_QUEUE_FULL;
    A(c)->jobs.push_back({fn, user});
    return KEROSENE_OK;
}
KeroMenu KEROSENE_CALL apiMenuCreate(void* c, const char* title) {
    if (!c || g_menus.size() >= kMaxMenus) return 0;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_menus.emplace_back();
    g_menus.back().owner = A(c);
    put(g_menus.back().title, sizeof g_menus.back().title, title);
    ++g_version;
    return KeroMenu(g_menus.size());
}
int32_t KEROSENE_CALL apiMenuSetVisible(void* c, KeroMenu m, int32_t vis) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    Addon* a = A(c);
    if (!menuOf(a, m)) return KEROSENE_BAD_HANDLE;
    for (Item& it : g_items)   // a hidden page: the rows that open it go
        if (it.owner == a && it.kind == UiKind::Folder && it.link == m) it.hidden = !vis;
    return KEROSENE_OK;
}
KeroItem KEROSENE_CALL apiAddAction(void* c, KeroMenu m, const char* l, const char* d, KeroActionFn fn, void* user) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    Item* it = addItem(c, m, UiKind::Action, l, d);
    if (!it) return 0;
    it->onAction = fn; it->user = user;
    for (int k = 0; k < kActionSlots; ++k)
        if (!g_actionItem[k]) { g_actionItem[k] = it; it->actionSlot = k; break; }
    if (it->actionSlot < 0) SL::event("ADDON", "'%s': no free action slot (%d in use): the row is left out", it->label, kActionSlots);
    return newest();
}
KeroItem KEROSENE_CALL apiAddToggle(void* c, KeroMenu m, const char* l, const char* d, int32_t initial, KeroToggleFn fn, void* user) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    Item* it = addItem(c, m, UiKind::Toggle, l, d);
    if (!it) return 0;
    it->b = it->bSent = initial != 0; it->onToggle = fn; it->user = user;
    return newest();
}
KeroItem KEROSENE_CALL apiAddInt(void* c, KeroMenu m, const char* l, const char* d, int32_t initial, int32_t mn, int32_t mx, int32_t step,
                                 const char* fmt, KeroIntFn fn, void* user) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    Item* it = addItem(c, m, UiKind::Int, l, d);
    if (!it) return 0;
    if (mn > mx) std::swap(mn, mx);   // std::clamp with min > max is undefined
    it->i = it->iSent = std::clamp(initial, mn, mx); it->iMin = mn; it->iMax = mx; it->iStep = step > 0 ? step : 1; it->onInt = fn; it->user = user;
    safeFmt(it->fmt, sizeof it->fmt, fmt, false);
    return newest();
}
KeroItem KEROSENE_CALL apiAddFloat(void* c, KeroMenu m, const char* l, const char* d, float initial, float mn, float mx, float step,
                                   const char* fmt, KeroFloatFn fn, void* user) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    Item* it = addItem(c, m, UiKind::Float, l, d);
    if (!it) return 0;
    if (mn > mx) std::swap(mn, mx);
    it->f = it->fSent = std::clamp(initial, mn, mx); it->fMin = mn; it->fMax = mx; it->fStep = step > 0 ? step : 0.1f; it->onFloat = fn; it->user = user;
    safeFmt(it->fmt, sizeof it->fmt, fmt, true);
    return newest();
}
KeroItem KEROSENE_CALL apiAddList(void* c, KeroMenu m, const char* l, const char* d, const char* const* options, uint32_t n, int32_t initial,
                                  KeroIntFn fn, void* user) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    if (!options || n == 0 || n > KEROSENE_MAX_OPTIONS) return 0;
    Item* it = addItem(c, m, UiKind::List, l, d);
    if (!it) return 0;
    for (uint32_t k = 0; k < n; ++k) it->options.emplace_back(options[k] ? options[k] : "");
    it->i = it->iSent = std::clamp<int>(initial, 0, int(n) - 1); it->onInt = fn; it->user = user;
    return newest();
}
KeroItem KEROSENE_CALL apiAddLink(void* c, KeroMenu m, const char* l, const char* d, KeroMenu target) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    if (!menuOf(A(c), target)) return 0;
    Item* it = addItem(c, m, UiKind::Folder, l, d);
    if (!it) return 0;
    it->link = target;
    return newest();
}
KeroItem KEROSENE_CALL apiAddInfo(void* c, KeroMenu m, const char* l, const char* d, KeroTextFn fn, void* user) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    Item* it = addItem(c, m, UiKind::Info, l, d);
    if (!it) return 0;
    it->onInfo = fn; it->user = user;
    return newest();
}
KeroItem KEROSENE_CALL apiAddHeader(void* c, KeroMenu m, const char* l) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    return addItem(c, m, UiKind::Header, l, "") ? newest() : 0;
}
KeroItem KEROSENE_CALL apiAddTextInput(void* c, KeroMenu m, const char* l, const char* d, const char*, const char* initial, KeroStringFn, void*) {
    std::lock_guard<std::recursive_mutex> lk(g_mutex);   // the menu reads rows on the render thread: a row is published whole
    // No text prompt in this host yet: the row shows its text and cannot be edited.
    Item* it = addItem(c, m, UiKind::Info, l, d);
    if (!it) return 0;
    put(it->info, sizeof it->info, initial);
    return newest();
}
int32_t KEROSENE_CALL apiSetLabel(void* c, KeroItem h, const char* l) {
    Item* it = itemOf(A(c), h);
    if (!it) return KEROSENE_BAD_HANDLE;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    put(it->label, sizeof it->label, l);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetBadge(void* c, KeroItem h, int32_t) { return itemOf(A(c), h) ? KEROSENE_OK : KEROSENE_BAD_HANDLE; }
int32_t KEROSENE_CALL apiSetToggle(void* c, KeroItem h, int32_t v) {
    Item* it = itemOf(A(c), h);
    if (!it || it->kind != UiKind::Toggle) return KEROSENE_BAD_HANDLE;
    it->b = it->bSent = v != 0; noteValue(*it);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetInt(void* c, KeroItem h, int32_t v) {
    Item* it = itemOf(A(c), h);
    if (!it || it->kind != UiKind::Int) return KEROSENE_BAD_HANDLE;
    it->i = it->iSent = std::clamp(v, it->iMin, it->iMax); noteValue(*it);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetFloat(void* c, KeroItem h, float v) {
    Item* it = itemOf(A(c), h);
    if (!it || it->kind != UiKind::Float) return KEROSENE_BAD_HANDLE;
    it->f = it->fSent = std::clamp(v, it->fMin, it->fMax); noteValue(*it);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetList(void* c, KeroItem h, int32_t v) {
    Item* it = itemOf(A(c), h);
    if (!it || it->kind != UiKind::List || it->options.empty()) return KEROSENE_BAD_HANDLE;
    it->i = it->iSent = std::clamp<int>(v, 0, int(it->options.size()) - 1); noteValue(*it);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiItemRemove(void* c, KeroItem h) {
    Item* it = itemOf(A(c), h);
    if (!it) return KEROSENE_BAD_HANDLE;
    dropRow(*it);
    return KEROSENE_OK;
}
void KEROSENE_CALL apiNotify(void* c, const char* utf8) {
    if (!c || !utf8) return;
    pushToast(std::string(A(c)->info.name) + ": " + utf8);
}
void KEROSENE_CALL apiLog(void* c, int32_t level, const char* utf8) {
    if (!c || !utf8) return;
    SL::event("ADDON", "[%s]%s %s", A(c)->info.id, level == KEROSENE_LOG_ERROR ? " ERROR:" : level == KEROSENE_LOG_WARNING ? " warning:" : "", utf8);
}
int32_t KEROSENE_CALL apiSubscribe(void* c, uint32_t type, KeroEventFn fn, void* user) {
    if (!c || !fn || A(c)->subs.size() >= KEROSENE_MAX_SUBSCRIPTIONS) return 0;
    A(c)->subs.push_back({type, fn, user});
    return int32_t(A(c)->subs.size());
}
int32_t KEROSENE_CALL apiUnsubscribe(void* c, int32_t h) {
    if (!c || h <= 0 || size_t(h) > A(c)->subs.size()) return KEROSENE_BAD_HANDLE;
    A(c)->subs[size_t(h) - 1].fn = nullptr;
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiMenuClear(void* c, KeroMenu m) {
    Addon* a = A(c);
    if (!menuOf(a, m)) return KEROSENE_BAD_HANDLE;
    for (Item& it : g_items)
        if (it.owner == a && it.menu == m) dropRow(it);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetVisible(void* c, KeroItem h, int32_t vis) {
    Item* it = itemOf(A(c), h);
    if (!it) return KEROSENE_BAD_HANDLE;
    it->hidden = !vis;
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetDescription(void* c, KeroItem h, const char* d) {
    Item* it = itemOf(A(c), h);
    if (!it) return KEROSENE_BAD_HANDLE;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    put(it->desc, sizeof it->desc, d);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiGetDataDir(void* c, char* out, uint32_t cap) {
    if (!c || !out) return KEROSENE_BAD_ARG;
    if (A(c)->dir.size() + 1 > cap) return KEROSENE_LIMIT;
    std::memcpy(out, A(c)->dir.c_str(), A(c)->dir.size() + 1);
    return KEROSENE_OK;
}
uint32_t KEROSENE_CALL apiGetState(void*) { return g_menuOpen.load() ? uint32_t(KEROSENE_STATE_MENU_OPEN) : 0u; }
// No shared vehicle / ped / location lists in this host yet.
int32_t KEROSENE_CALL apiAddData(void*, int32_t, const char*, const char*, uint64_t) { return KEROSENE_ERROR; }
int32_t KEROSENE_CALL apiAddLocation(void*, const char*, float, float, float, const char*, const char*, const char*) { return KEROSENE_ERROR; }
int32_t KEROSENE_CALL apiSetText(void* c, KeroItem h, const char* t) {
    Item* it = itemOf(A(c), h);
    if (!it || it->kind != UiKind::Info || it->onInfo) return KEROSENE_BAD_HANDLE;
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    put(it->info, sizeof it->info, t);
    return KEROSENE_OK;
}
int32_t KEROSENE_CALL apiSetSaved(void* c, KeroItem h, int32_t saved) {
    Item* it = itemOf(A(c), h);
    if (!it) return KEROSENE_BAD_HANDLE;
    it->saved = saved != 0;
    if (!it->saved) return KEROSENE_OK;
    const auto hit = A(c)->values.find(valueKey(*it));
    if (hit == A(c)->values.end()) return KEROSENE_OK;
    // The stored value goes in now; "sent" stays as it was, so the callback gets it on the next tick.
    const char* v = hit->second.c_str();
    if (it->kind == UiKind::Toggle) it->b = std::atoi(v) != 0;
    else if (it->kind == UiKind::Float) it->f = std::clamp(float(std::atof(v)), it->fMin, it->fMax);
    else if (it->kind == UiKind::Int) it->i = std::clamp(std::atoi(v), it->iMin, it->iMax);
    else if (it->kind == UiKind::List && !it->options.empty()) it->i = std::clamp<int>(std::atoi(v), 0, int(it->options.size()) - 1);
    return KEROSENE_OK;
}

void fillApi(Addon& a) {
    KeroseneApiV1& p = a.api;
    p.size = sizeof(KeroseneApiV1);
    p.abi_major = KEROSENE_ADDON_ABI_MAJOR; p.abi_minor = KEROSENE_ADDON_ABI_MINOR;
    p.init_reason = KEROSENE_INIT_FIRST_START;
    p.kerosene_major = 0; p.kerosene_minor = 11; p.kerosene_patch = 0;   // the API level this host speaks
    p.game_build = 0;
    p.kerosene_version = "0.11.0 (ShadesMenu addon host)";
    p.context = &a;
    p.register_tick = apiRegisterTick; p.unregister_addon = apiUnregister; p.post_job = apiPostJob;
    p.menu_create = apiMenuCreate; p.menu_set_visible = apiMenuSetVisible;
    p.add_action = apiAddAction; p.add_toggle = apiAddToggle; p.add_int = apiAddInt; p.add_float = apiAddFloat;
    p.add_list = apiAddList; p.add_link = apiAddLink; p.add_info = apiAddInfo;
    p.item_set_label = apiSetLabel; p.item_set_badge = apiSetBadge; p.item_set_toggle = apiSetToggle;
    p.item_set_int = apiSetInt; p.item_set_float = apiSetFloat; p.item_set_list = apiSetList; p.item_remove = apiItemRemove;
    p.notify = apiNotify; p.log = apiLog; p.subscribe = apiSubscribe; p.unsubscribe = apiUnsubscribe;
    p.menu_clear = apiMenuClear; p.item_set_visible = apiSetVisible; p.item_set_description = apiSetDescription;
    p.get_data_dir = apiGetDataDir; p.get_state = apiGetState; p.add_data = apiAddData; p.add_location = apiAddLocation;
    p.add_header = apiAddHeader; p.add_text_input = apiAddTextInput; p.item_set_text = apiSetText; p.item_set_saved = apiSetSaved;
}

// ---- loading -------------------------------------------------------------------------------------------------------
std::string addonsDir() {
    char path[MAX_PATH] = "";
    HMODULE hm = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(&g_version), &hm);
    GetModuleFileNameA(hm, path, MAX_PATH);
    std::string base(path);
    const size_t cut = base.find_last_of("\\/");
    return (cut == std::string::npos ? std::string(".") : base.substr(0, cut)) + "\\ShadesAddons\\";
}

void stop(Addon& a, const char* why) {
    a.active = false;
    a.faulted = true;
    SL::event("ADDON", "[%s] stopped for this session: %s", a.info.id, why);
    pushToast(std::string(a.info.name) + " addon stopped: " + why);
}

// Runs one addon call under the crash shield; false (and the addon stopped) when it faulted.
template <class Fn> bool guarded(Addon& a, const char* what, Fn&& fn) {
    // Addons call natives that need a real game script behind them (the persistent-character ones return nothing on
    // ScriptHookVI's own fiber: Heavy Weight then saw Lucia as "not Jason or Lucia"). The guard lends a live game
    // script for the call; the crash shield sits inside it so the guard always unwinds.
    // A paused slot (three faults in a row) is not this addon crashing: skip the call, don't stop the addon.
    if (CSH::isQuarantined(CSH::Slot::Addons)) return false;
    shades::engine::ScriptCtxGuard ctx;
    // The crash shield only handles hardware faults. A C++ exception thrown inside an addon (bad_alloc, out_of_range...)
    // would otherwise leave the script entirely, so it is caught here, on the addon's side of the call.
    bool threw = false;
    const bool ok = CSH::runSlot(CSH::Slot::Addons, [&]() { try { fn(); } catch (...) { threw = true; } });
    if (ok && !threw) return true;
    stop(a, what);
    return false;
}

void loadOne(const std::string& dir, const std::string& file) {
    auto up = std::make_unique<Addon>();
    Addon& a = *up;
    a.file = file;
    a.mod = LoadLibraryA((dir + file).c_str());
    if (!a.mod) { SL::event("ADDON", "%s: could not be loaded (error %lu)", file.c_str(), GetLastError()); return; }
    const auto infoFn = reinterpret_cast<KeroseneAddonInfoFn>(GetProcAddress(a.mod, "kerosene_addon_info"));
    const auto initFn = reinterpret_cast<KeroseneAddonInitFn>(GetProcAddress(a.mod, "kerosene_addon_init"));
    a.shutdownFn = reinterpret_cast<KeroseneAddonShutdownFn>(GetProcAddress(a.mod, "kerosene_addon_shutdown"));
    a.info.size = sizeof a.info;
    int32_t infoRc = KEROSENE_ERROR;   // the first call into the DLL: guarded like every other one
    if (infoFn && initFn) CSH::runSlot(CSH::Slot::Addons, [&]() { try { infoRc = infoFn(&a.info); } catch (...) { infoRc = KEROSENE_ERROR; } });
    if (!infoFn || !initFn || infoRc != KEROSENE_OK || a.info.abi_major != KEROSENE_ADDON_ABI_MAJOR) {
        SL::event("ADDON", "%s: not a Kerosene addon for API %u.x", file.c_str(), KEROSENE_ADDON_ABI_MAJOR);
        FreeLibrary(a.mod);
        return;
    }
    a.info.id[KEROSENE_MAX_ID] = a.info.name[KEROSENE_MAX_LABEL] = a.info.version[32] = 0;
    for (const char* p = a.info.id; *p; ++p)
        if (!std::isalnum(static_cast<unsigned char>(*p)) && !std::strchr("._-", *p)) { a.info.id[0] = 0; break; }
    bool bad = a.info.id[0] == 0;
    for (const auto& o : g_addons) bad = bad || std::strcmp(o->info.id, a.info.id) == 0;
    if (bad) { SL::event("ADDON", "%s: bad or duplicate id", file.c_str()); FreeLibrary(a.mod); return; }
    a.dir = dir + a.info.id + "\\";
    CreateDirectoryA(a.dir.c_str(), nullptr);
    loadValues(a);
    fillApi(a);
    a.active = true;
    Addon* raw = up.get();
    { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_addons.push_back(std::move(up)); }   // the menu walks g_addons
    int32_t rc = KEROSENE_ERROR;
    const bool ran = guarded(*raw, "it crashed while starting", [&]() { rc = initFn(&raw->api); });
    if (ran && rc != KEROSENE_OK) { raw->active = false; SL::event("ADDON", "[%s] start failed (code %d)", raw->info.id, rc); }
    if (raw->active) SL::event("ADDON", "[%s] %s %s started from %s", raw->info.id, raw->info.name, raw->info.version, file.c_str());
}

void loadAll() {
    g_loaded = true;
    char v[40];
    std::snprintf(v, sizeof v, "%llx", static_cast<unsigned long long>(shades::engine::rage::gameBase()));
    SetEnvironmentVariableA("SHADES_GAME_BASE", v);   // read by an addon's getGameBase shim
    const std::string dir = addonsDir();
    WIN32_FIND_DATAA fd{};
    const HANDLE h = FindFirstFileA((dir + "*.dll").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            // "*.dll" also matches 8.3 short names (Foo.dll_off, Foo.dllx): only real .dll files are loaded
            const size_t fl = std::strlen(fd.cFileName);
            const bool isDll = fl > 4 && _stricmp(fd.cFileName + fl - 4, ".dll") == 0;
            if (isDll && !(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) loadOne(dir, fd.cFileName);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    std::string names;
    for (const auto& a : g_addons)
        if (a->active) names += (names.empty() ? "" : ", ") + std::string(a->info.name) + " " + a->info.version;
    SL::event("ADDON", "host ready: %s (folder %s)", names.empty() ? "no addons" : names.c_str(), dir.c_str());
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_status = names.empty() ? "None (addon DLLs go in scripts\\ShadesAddons)" : names;
    ++g_version;
}

void sendEvent(uint32_t type) {
    KeroEventV1 ev{};
    ev.size = sizeof ev; ev.type = type; ev.time = double(GetTickCount64()) / 1000.0;
    for (auto& up : g_addons) {
        Addon& a = *up;
        for (size_t k = 0; k < a.subs.size() && a.active; ++k) {
            const Sub s = a.subs[k];
            if (s.fn && s.type == type) guarded(a, "it crashed in an event", [&]() { s.fn(s.user, &ev); });
        }
    }
}

// ---- timing: which part of an addon costs frame time (ADDON-PERF lines) ------------------------------------------------
double nowMs() {
    static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return double(c.QuadPart) * 1000.0 / double(f.QuadPart);
}
struct Perf { double tick = 0, info = 0, changes = 0, worstTick = 0, worstInfo = 0; int slow = 0; };
Perf g_perf;

// What the menu changed since the last tick goes to the addon's callbacks.
void sendChanges(Addon& a) {
    for (size_t k = 0; k < g_items.size() && a.active; ++k) {
        Item& it = g_items[k];
        if (it.owner != &a) continue;
        if (it.kind == UiKind::Toggle && it.b != it.bSent) {
            const bool v = it.b; it.bSent = v; noteValue(it);
            if (it.onToggle) guarded(a, "it crashed in a switch", [&]() { it.onToggle(it.user, v ? 1 : 0); });
        } else if (it.kind == UiKind::Float && it.f != it.fSent) {
            const float v = it.f; it.fSent = v; noteValue(it);
            if (it.onFloat) guarded(a, "it crashed in a slider", [&]() { it.onFloat(it.user, v); });
        } else if ((it.kind == UiKind::Int || it.kind == UiKind::List) && it.i != it.iSent) {
            const int v = it.i; it.iSent = v; noteValue(it);
            if (it.onInt) guarded(a, "it crashed in a list", [&]() { it.onInt(it.user, v); });
        }
    }
}

void refreshInfo(Addon& a) {
    shades::engine::ScriptCtxGuard ctx;   // one game-script context for all the rows
    for (size_t k = 0; k < g_items.size() && a.active; ++k) {
        Item& it = g_items[k];
        if (it.owner != &a || it.kind != UiKind::Info || !it.onInfo || it.hidden) continue;
        char buf[sizeof it.info] = "";
        if (!CSH::runSlot(CSH::Slot::Addons, [&]() { it.onInfo(it.user, buf, uint32_t(sizeof buf)); })) { stop(a, "it crashed writing a status line"); return; }
        buf[sizeof buf - 1] = 0;
        if (std::memcmp(it.infoNext, buf, sizeof buf) != 0) { std::memcpy(it.infoNext, buf, sizeof buf); g_infoDirty = true; }
    }
}

// The new status texts go to the rows the menu reads. Never waits for the menu: while the overlay is drawing it holds
// g_mutex for most of a frame, and waiting for it here (once per row, as the first version did) stalled the game's
// script thread several times a second with the menu open. If the menu has the lock, the texts go over on a later tick.
void publishInfo() {
    if (!g_infoDirty) return;
    std::unique_lock<std::recursive_mutex> lk(g_mutex, std::try_to_lock);
    if (!lk.owns_lock()) return;
    for (Item& it : g_items)
        if (it.kind == UiKind::Info && it.onInfo) std::memcpy(it.info, it.infoNext, sizeof it.info);
    g_infoDirty = false;
}

void addRows(Addon* a, uint32_t menu, std::vector<UiRow>& out, std::vector<uint32_t>& path) {
    for (size_t k = 0; k < g_items.size(); ++k) {
        Item& it = g_items[k];
        if (it.owner != a || it.menu != menu) continue;
        UiRow r;
        r.kind = it.kind; r.label = it.label; r.desc = it.desc; r.fmt = it.fmt; r.hidden = &it.hidden;
        switch (it.kind) {
            case UiKind::Toggle: r.b = &it.b; break;
            case UiKind::Float: r.f = &it.f; r.fMin = it.fMin; r.fMax = it.fMax; r.fStep = it.fStep; break;
            case UiKind::Int: r.i = &it.i; r.iMin = it.iMin; r.iMax = it.iMax; r.iStep = it.iStep; break;
            case UiKind::List: r.i = &it.i; r.options = &it.options; break;
            case UiKind::Action:
                if (it.actionSlot < 0) continue;
                r.action = ActionId(uint32_t(ActionId::AddonAction00) + uint32_t(it.actionSlot));
                break;
            case UiKind::Info: r.infoId = int(k); break;
            case UiKind::Folder:
                if (std::find(path.begin(), path.end(), it.link) != path.end()) continue;   // a link back up: no loop
                path.push_back(it.link);
                addRows(a, it.link, r.children, path);
                path.pop_back();
                break;
            default: break;
        }
        out.push_back(std::move(r));
    }
}

} // namespace

uint32_t version() { return g_version; }

std::string statusText() { return g_status; }

std::string infoText(int id) {
    if (id < 0 || size_t(id) >= g_items.size()) return "";
    return g_items[size_t(id)].info;
}

void describe(std::vector<UiRow>& out) {
    out.clear();
    for (const auto& up : g_addons) {
        Addon* a = up.get();
        if (!a->active) continue;
        // The first page an addon made is its entry; pages nothing links to follow it as folders.
        std::vector<uint32_t> mine, linked;
        for (uint32_t m = 1; m <= g_menus.size(); ++m) if (g_menus[m - 1].owner == a) mine.push_back(m);
        for (const Item& it : g_items) if (it.owner == a && it.kind == UiKind::Folder) linked.push_back(it.link);
        if (mine.empty()) continue;
        UiRow root;
        root.kind = UiKind::Folder; root.label = g_menus[mine[0] - 1].title; root.desc = a->info.version;
        std::vector<uint32_t> path{mine[0]};
        addRows(a, mine[0], root.children, path);
        for (size_t k = 1; k < mine.size(); ++k) {
            if (std::find(linked.begin(), linked.end(), mine[k]) != linked.end()) continue;
            UiRow f;
            f.kind = UiKind::Folder; f.label = g_menus[mine[k] - 1].title; f.desc = "";
            std::vector<uint32_t> p2{mine[k]};
            addRows(a, mine[k], f.children, p2);
            root.children.push_back(std::move(f));
        }
        out.push_back(std::move(root));
    }
}

void tick(ShadesState&, HudSnapshot&) {
    if (!g_loaded) {
        if (!shades::engine::rage::gameBase()) return;
        loadAll();
    }
    static ULONGLONG last = GetTickCount64();
    const ULONGLONG now = GetTickCount64();
    const double dt = std::clamp(double(now - last) / 1000.0, 0.0, 0.25);
    last = now;

    const bool open = g_menuOpen.load();
    if (open != g_prevMenuOpen) { g_prevMenuOpen = open; sendEvent(open ? KEROSENE_EVENT_MENU_OPENED : KEROSENE_EVENT_MENU_CLOSED); }

    const double t = double(now) / 1000.0;
    const bool info = t >= g_infoAt;
    if (info) g_infoAt = t + (open ? 0.2 : 1.0);
    // A hitch: this tick came much later than a frame should. How much of the frame before it was addon time?
    static double lastStart = 0, lastAddonMs = 0, perfLogAt = 0;
    const double start = nowMs();
    const double gap = lastStart > 0 ? start - lastStart : 0;
    if (gap > 45.0 && gap < 5000.0 && start >= perfLogAt) {
        perfLogAt = start + 400.0;
        SL::event("ADDON-PERF", "hitch: %.0f ms between ticks, addons took %.1f ms of the tick before (tick %.1f, status lines %.1f, changes %.1f) | menu %s",
                  gap, lastAddonMs, g_perf.tick, g_perf.info, g_perf.changes, open ? "open" : "closed");
    }
    lastStart = start;
    g_perf.tick = g_perf.info = g_perf.changes = 0;
    for (auto& up : g_addons) {
        Addon& a = *up;
        if (!a.active) continue;
        const double t0 = nowMs();
        sendChanges(a);
        g_perf.changes += nowMs() - t0;
        if (a.active && !a.jobs.empty()) {
            std::vector<Job> jobs;
            jobs.swap(a.jobs);
            for (const Job& j : jobs) if (a.active) guarded(a, "it crashed in a job", [&]() { j.fn(j.user); });
        }
        const double t1 = nowMs();
        if (a.active && a.tickFn) guarded(a, "it crashed in its tick", [&]() { a.tickFn(a.tickUser, dt); });
        const double t2 = nowMs();
        if (a.active && info) refreshInfo(a);
        const double t3 = nowMs();
        g_perf.tick += t2 - t1; g_perf.info += t3 - t2;
        if (t2 - t1 > 6.0 || t3 - t2 > 6.0) {
            static double slowLogAt = 0;
            if (t3 >= slowLogAt) {
                slowLogAt = t3 + 400.0;
                SL::event("ADDON-PERF", "[%s] slow: its tick took %.1f ms, its status lines %.1f ms | menu %s", a.info.id, t2 - t1, t3 - t2, open ? "open" : "closed");
            }
        }
        if (a.valuesDirty) saveValues(a);
    }
    publishInfo();
    lastAddonMs = nowMs() - start;
}

bool handleAction(ActionId act) {
    const uint32_t id = uint32_t(act), first = uint32_t(ActionId::AddonAction00);
    if (id < first || id >= first + uint32_t(kActionSlots)) return false;
    Item* it = g_actionItem[id - first];
    if (it && it->owner && it->owner->active && it->onAction) {
        Addon& a = *it->owner;
        guarded(a, "it crashed in an action", [&]() { it->onAction(it->user); });
    }
    return true;
}

void effectsOff() { sendEvent(KEROSENE_EVENT_EFFECTS_OFF); }

void shutdown() {
    for (auto& up : g_addons) {
        Addon& a = *up;
        if (a.valuesDirty) saveValues(a);
        // A faulted addon is left in memory: its hooks may still be in the game.
        if (a.faulted || !a.mod) continue;
        if (a.active && a.shutdownFn) CSH::runSlot(CSH::Slot::Addons, [&]() { a.shutdownFn(); });
        a.active = false;
        FreeLibrary(a.mod);
        a.mod = nullptr;
    }
}

} // namespace shades::features::addon_host
