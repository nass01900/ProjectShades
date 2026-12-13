#include "features/lua_scripts_fx.h"
#include "features/phone_fx.h"
#include "engine/crash_shield.h"
#include "native_caller.h"

#include "lua.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Safety model (every rule below exists so a bad script stops itself, never the game):
//   * One lua_State per script with its own memory cap (custom allocator) and a locked-down library set:
//     base (no dofile/loadfile/load), coroutine, table, string, math, utf8. No io/os/package/debug.
//     Source is loaded as text only (binary chunks can crash the VM).
//   * __gc metamethods are refused (finalizers run with hooks off, so a looping one could not be stopped).
//   * The script body runs in a coroutine. wait(ms) yields; the script tick resumes it when due.
//   * A count hook checks every kHookEvery VM instructions: over kInstrBudget instructions or kTimeBudgetMs in
//     one resume kills the script. Once killed, the hook fires on every instruction, so pcall cannot keep it alive.
//   * Every resume / load / close runs in crash_shield::runSlot(LuaScripts). If Crash Shield has to catch a fault
//     mid-resume, that Lua state is abandoned untouched (its C stack was unwound under it).
//   * native(hash, ...) only calls hashes shviIsNativeAvailable() knows, inside its own SEH guard, and turns a
//     fault into a Lua error that ends the script.
//   * Every Lua API call made outside a protected call is one that cannot raise; the panic handler (last resort)
//     raises a fault Crash Shield catches instead of letting Lua call abort().

namespace shades::features::lua_scripts {

std::vector<std::string> g_luaLabels = { "(Scanning scripts\\ShadesScripts\\lua...)" };

namespace {

namespace CS = shades::engine::crash_shield;

constexpr int         kMaxScripts     = 16;
constexpr size_t      kMaxFileBytes   = 1u << 20;     // 1 MB of source per script
constexpr size_t      kMemCapBytes    = 32u << 20;    // 32 MB of Lua heap per script
constexpr int         kHookEvery      = 1000;         // VM instructions between budget checks
constexpr uint64_t    kInstrBudget    = 5000000;      // VM instructions per resume (a few ms of work)
constexpr double      kTimeBudgetMs   = 100.0;        // wall time per resume
constexpr double      kMaxWaitMs      = 600000.0;     // wait() cap: 10 minutes
constexpr int         kMaxNativeSlots = 32;           // 64-bit argument slots per native call
constexpr int         kToastsPerSec   = 3;
constexpr int         kLogsPerSec     = 40;
constexpr size_t      kMaxToastChars  = 160;
constexpr size_t      kMaxLogChars    = 400;
constexpr const char* kEntityMt       = "shades.entity";

constexpr uint64_t kHashPlayerPedId   = 0x6471F11FF69D8A77ull;   // PLAYER::PLAYER_PED_ID
constexpr uint64_t kHashEntityCoords  = 0x6C660BB25792A0F9ull;   // ENTITY::GET_ENTITY_COORDS
// Phone / input: argument layouts as used on this game build by Pocket-iOS (FaZeBuns, MIT).
constexpr uint64_t kHashPhoneTask     = 0x7D0DA88AD501AD08ull;   // PED::IS_PED_RUNNING_MOBILE_PHONE_TASK(ped, false)
constexpr uint64_t kHashSetControl    = 0x045C4FA1175DA798ull;   // PAD::SET_CONTROL_VALUE_NEXT_FRAME(0, control, value)
constexpr size_t   kMaxTaps           = 16;                      // held controls per script
constexpr double   kMaxTapMs          = 5000.0;

enum RetKind : int { kRetInt = 0, kRetFloat, kRetBool, kRetEntity, kRetVec3 };

struct LuaEntity { uint64_t lo; uint64_t hi; };

struct Tap { uint32_t control; ULONGLONG until; };   // press(): control held at 1.0 until `until`

struct Script {
    std::string   name;
    std::string   path;
    std::string   chunkName;        // "@hello.lua" (error messages read "hello.lua:12: ...")
    lua_State*    L  = nullptr;     // the script's own state
    lua_State*    co = nullptr;     // coroutine running the script body (anchored in the registry)
    bool          done = false;
    bool          poisoned = false; // Crash Shield caught a fault mid-resume: never touch L again
    std::string   endNote;          // why it ended (toast + log)
    ULONGLONG     wakeAt = 0;
    int           pendingWaitMs = 0;
    uint64_t      instrUsed = 0;
    LARGE_INTEGER resumeStart{};
    const char*   killReason = nullptr;
    size_t        memUsed = 0;
    ULONGLONG     rateWindow = 0;
    int           toastsInWindow = 0;
    int           logsInWindow = 0;
    bool          logNoticeSent = false;
    const char*   srcPtr = nullptr; // source text, valid only while it is being loaded
    size_t        srcLen = 0;
    std::vector<Tap> taps;          // controls this script is holding down (press)
};

struct LuaFile { std::string name, path; };

static std::vector<std::unique_ptr<Script>> g_scripts;
static std::vector<LuaFile>                 g_files;
static bool                                 g_scanned = false;
static std::string                          g_lastEvent = "No Lua script started yet";
static LARGE_INTEGER                        g_qpcFreq{};

// ---------------------------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------------------------
static Script* scriptOf(lua_State* L) {
    return *static_cast<Script**>(lua_getextraspace(L));
}

static double msSince(const LARGE_INTEGER& t0) {
    if (g_qpcFreq.QuadPart == 0) QueryPerformanceFrequency(&g_qpcFreq);
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(g_qpcFreq.QuadPart);
}

static void logLine(const std::string& text) {
    shviLog(("[ShadesMenu][Lua] " + text).c_str());
}

static std::string clip(const std::string& s, size_t n) {
    return s.size() <= n ? s : s.substr(0, n) + "...";
}

static void rollRateWindow(Script* sc) {
    const ULONGLONG now = GetTickCount64();
    if (now - sc->rateWindow >= 1000) {
        sc->rateWindow = now;
        sc->toastsInWindow = 0;
        sc->logsInWindow = 0;
        sc->logNoticeSent = false;
    }
}

// Called from Lua C functions after all argument checks (nothing below raises a Lua error).
static void scriptToast(Script* sc, const char* text, size_t len) noexcept {
    try {
        rollRateWindow(sc);
        if (sc->toastsInWindow >= kToastsPerSec) return;
        ++sc->toastsInWindow;
        pushToast(clip(std::string(text, len), kMaxToastChars));
    } catch (...) {}
}

static void scriptLog(Script* sc, const char* text, size_t len) noexcept {
    try {
        rollRateWindow(sc);
        if (sc->logsInWindow >= kLogsPerSec) {
            if (!sc->logNoticeSent) {
                sc->logNoticeSent = true;
                logLine(sc->name + ": more than " + std::to_string(kLogsPerSec) + " log lines this second, dropping the rest");
            }
            return;
        }
        ++sc->logsInWindow;
        logLine(sc->name + ": " + clip(std::string(text, len), kMaxLogChars));
    } catch (...) {}
}

// ---------------------------------------------------------------------------------------------
// Guarded native call (C-ABI only inside __try: no C++ objects with destructors)
// ---------------------------------------------------------------------------------------------
enum class NativeResult { Ok, NoResult, Unavailable, Faulted };

static int nativeFaultFilter(DWORD code) {
    return (code == EXCEPTION_ACCESS_VIOLATION ||
            code == EXCEPTION_ILLEGAL_INSTRUCTION ||
            code == EXCEPTION_INT_DIVIDE_BY_ZERO ||
            code == EXCEPTION_FLT_DIVIDE_BY_ZERO ||
            code == EXCEPTION_ARRAY_BOUNDS_EXCEEDED ||
            code == EXCEPTION_PRIV_INSTRUCTION ||
            code == EXCEPTION_IN_PAGE_ERROR)
        ? EXCEPTION_EXECUTE_HANDLER
        : EXCEPTION_CONTINUE_SEARCH;
}

static NativeResult callNativeSeh(uint64_t hash, const uint64_t* args, int n, uint64_t out[2]) {
    __try {
        nativeInit(hash);
        for (int i = 0; i < n; ++i) nativePush64(args[i]);
        const uint64_t* r = nativeCall();
        if (!r) return NativeResult::NoResult;
        out[0] = r[0];   // results are read 16 bytes wide, like shvi::invoke<Vec3>/<Guid>
        out[1] = r[1];
        return NativeResult::Ok;
    } __except (nativeFaultFilter(GetExceptionCode())) {
        return NativeResult::Faulted;
    }
}

static NativeResult callNative(uint64_t hash, const uint64_t* args, int n, uint64_t out[2]) {
    out[0] = out[1] = 0;
    if (!shviIsNativeAvailable(hash)) return NativeResult::Unavailable;
    return callNativeSeh(hash, args, n, out);
}

// Raises a Lua error for a failed call. A fault also ends the script for good (pcall cannot retry it).
static int nativeError(lua_State* L, uint64_t hash, NativeResult r) {
    char hex[24];
    std::snprintf(hex, sizeof(hex), "0x%016llX", static_cast<unsigned long long>(hash));
    if (r == NativeResult::Faulted) {
        Script* sc = scriptOf(L);
        if (sc && !sc->killReason) sc->killReason = "stopped: a native call crashed and was blocked (wrong arguments?)";
        shviLog((std::string("[ShadesMenu][Lua] native ") + hex + " faulted; blocked by the script's SEH guard").c_str());
        return luaL_error(L, "native %s crashed and was blocked (wrong arguments?)", hex);
    }
    return luaL_error(L, "native %s is not available in this game build", hex);
}

// ---------------------------------------------------------------------------------------------
// Entity userdata (16-byte GUID handles)
// ---------------------------------------------------------------------------------------------
static void pushEntity(lua_State* L, uint64_t lo, uint64_t hi) {
    auto* e = static_cast<LuaEntity*>(lua_newuserdatauv(L, sizeof(LuaEntity), 0));
    e->lo = lo;
    e->hi = hi;
    luaL_setmetatable(L, kEntityMt);
}

static int l_entity_eq(lua_State* L) {
    const auto* a = static_cast<const LuaEntity*>(luaL_testudata(L, 1, kEntityMt));
    const auto* b = static_cast<const LuaEntity*>(luaL_testudata(L, 2, kEntityMt));
    lua_pushboolean(L, a && b && a->lo == b->lo && a->hi == b->hi);
    return 1;
}

static int l_entity_tostring(lua_State* L) {
    const auto* e = static_cast<const LuaEntity*>(luaL_checkudata(L, 1, kEntityMt));
    char buf[48];
    std::snprintf(buf, sizeof(buf), "entity:%016llX%016llX",
        static_cast<unsigned long long>(e->hi), static_cast<unsigned long long>(e->lo));
    lua_pushstring(L, buf);
    return 1;
}

// ---------------------------------------------------------------------------------------------
// Script API (runs inside lua_resume, i.e. protected: Lua errors are fine here)
// ---------------------------------------------------------------------------------------------
static int l_wait(lua_State* L) {
    lua_Number ms = luaL_optnumber(L, 1, 0.0);
    if (!(ms >= 0.0)) ms = 0.0;   // negative or NaN
    Script* sc = scriptOf(L);
    if (!sc || L != sc->co) return luaL_error(L, "wait() only works in the script itself, not inside coroutine.create/wrap");
    if (!lua_isyieldable(L)) return luaL_error(L, "wait() cannot be used here (inside a metamethod or sort function)");
    sc->pendingWaitMs = static_cast<int>(std::clamp(ms, 0.0, kMaxWaitMs));
    return lua_yield(L, 0);
}

static int l_toast(lua_State* L) {
    luaL_checkany(L, 1);
    size_t len = 0;
    const char* txt = luaL_tolstring(L, 1, &len);
    if (Script* sc = scriptOf(L)) scriptToast(sc, txt, len);
    return 0;
}

static int l_log(lua_State* L) {
    luaL_checkany(L, 1);
    size_t len = 0;
    const char* txt = luaL_tolstring(L, 1, &len);
    if (Script* sc = scriptOf(L)) scriptLog(sc, txt, len);
    return 0;
}

static int l_print(lua_State* L) {
    const int n = lua_gettop(L);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) luaL_addchar(&b, '\t');
        luaL_tolstring(L, i, nullptr);
        luaL_addvalue(&b);
    }
    luaL_pushresult(&b);
    size_t len = 0;
    const char* txt = lua_tolstring(L, -1, &len);
    if (Script* sc = scriptOf(L)) scriptLog(sc, txt, len);
    return 0;
}

static int l_now(lua_State* L) {
    lua_pushinteger(L, static_cast<lua_Integer>(GetTickCount64()));
    return 1;
}

static int l_joaat(lua_State* L) {
    const char* s = luaL_checkstring(L, 1);
    lua_pushinteger(L, static_cast<lua_Integer>(shvi::joaat(s)));
    return 1;
}

// Player ped handle into ped[2]. Raises a Lua error if the native is missing or faulted;
// returns false when there is no player ped right now (loading, transitions).
static bool playerPed(lua_State* L, uint64_t ped[2]) {
    const NativeResult r = callNative(kHashPlayerPedId, nullptr, 0, ped);
    if (r == NativeResult::Unavailable || r == NativeResult::Faulted) nativeError(L, kHashPlayerPedId, r);
    return r == NativeResult::Ok && (ped[0] != 0 || ped[1] != 0);
}

static int l_player_ped(lua_State* L) {
    uint64_t ped[2];
    if (!playerPed(L, ped)) { lua_pushnil(L); return 1; }
    pushEntity(L, ped[0], ped[1]);
    return 1;
}

// true while the player has the phone out (the game's mobile phone task is running).
static int l_phone_is_up(lua_State* L) {
    uint64_t ped[2];
    if (!playerPed(L, ped)) { lua_pushboolean(L, 0); return 1; }
    const uint64_t args[3] = { ped[0], ped[1], 0ull };
    uint64_t out[2];
    const NativeResult r = callNative(kHashPhoneTask, args, 3, out);
    if (r == NativeResult::Unavailable || r == NativeResult::Faulted) return nativeError(L, kHashPhoneTask, r);
    lua_pushboolean(L, r == NativeResult::Ok && (out[0] & 0xFFull) != 0);
    return 1;
}

// press(control [, ms]): holds a game control (name like "INPUT_JUMP" or its hash) for ms (default 80).
// Applied by the script tick every frame through SET_CONTROL_VALUE_NEXT_FRAME until the time is up.
static int l_press(lua_State* L) {
    uint32_t control = 0;
    if (lua_type(L, 1) == LUA_TSTRING) control = shvi::joaat(lua_tostring(L, 1));
    else if (lua_isinteger(L, 1)) control = static_cast<uint32_t>(lua_tointeger(L, 1));
    else return luaL_argerror(L, 1, "control name like \"INPUT_JUMP\" or its hash expected");
    lua_Number ms = luaL_optnumber(L, 2, 80.0);
    if (!(ms >= 0.0)) ms = 0.0;
    if (ms > kMaxTapMs) ms = kMaxTapMs;
    if (!shviIsNativeAvailable(kHashSetControl)) return nativeError(L, kHashSetControl, NativeResult::Unavailable);
    Script* sc = scriptOf(L);
    if (!sc) return 0;
    const ULONGLONG until = GetTickCount64() + static_cast<ULONGLONG>(ms);
    for (auto& t : sc->taps) {
        if (t.control == control) { t.until = std::max(t.until, until); return 0; }
    }
    if (sc->taps.size() >= kMaxTaps) return luaL_error(L, "press(): already holding %d controls", static_cast<int>(kMaxTaps));
    try { sc->taps.push_back(Tap{ control, until }); } catch (...) {}
    return 0;
}

static int l_player_pos(lua_State* L) {
    uint64_t ped[2];
    if (!playerPed(L, ped)) { lua_pushnil(L); return 1; }
    const uint64_t args[3] = { ped[0], ped[1], 1ull };
    uint64_t out[2];
    const NativeResult r = callNative(kHashEntityCoords, args, 3, out);
    if (r == NativeResult::Unavailable || r == NativeResult::Faulted) return nativeError(L, kHashEntityCoords, r);
    if (r == NativeResult::NoResult) { lua_pushnil(L); return 1; }
    float v[4];
    std::memcpy(v, out, sizeof(v));
    lua_pushnumber(L, v[0]);
    lua_pushnumber(L, v[1]);
    lua_pushnumber(L, v[2]);
    return 3;
}

// The phone prop in the player's hand (an entity), or nil when the phone is not out.
static int l_phone_entity(lua_State* L) {
    uint64_t ped[2];
    if (!playerPed(L, ped)) { lua_pushnil(L); return 1; }
    const uint64_t args[3] = { ped[0], ped[1], 1ull };
    uint64_t out[2];
    const NativeResult r = callNative(kHashEntityCoords, args, 3, out);
    if (r == NativeResult::Unavailable || r == NativeResult::Faulted) return nativeError(L, kHashEntityCoords, r);
    if (r == NativeResult::NoResult) { lua_pushnil(L); return 1; }
    float v[4];
    std::memcpy(v, out, sizeof(v));
    shvi::Guid phone;
    if (!features::phone::findPhoneProp(shvi::Guid(ped[0], ped[1]), shvi::Vec3(v[0], v[1], v[2]), phone)) {
        lua_pushnil(L);
        return 1;
    }
    pushEntity(L, phone.lo, phone.hi);
    return 1;
}

static uint64_t checkHash(lua_State* L, int idx) {
    if (lua_isinteger(L, idx)) return static_cast<uint64_t>(lua_tointeger(L, idx));
    if (lua_type(L, idx) == LUA_TSTRING) {
        const char* s = lua_tostring(L, idx);
        char* end = nullptr;
        const unsigned long long v = std::strtoull(s, &end, 0);
        if (end && end != s && *end == '\0') return static_cast<uint64_t>(v);
    }
    luaL_argerror(L, idx, "native hash must be an integer like 0x6471F11FF69D8A77 (or the same as a string)");
    return 0;
}

static void packFloat(uint64_t* slots, int& n, double d) {
    const float f = static_cast<float>(d);
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    slots[n++] = bits;
}

// One Lua value -> 1 or 2 64-bit argument slots (same packing as shvi::detail::pushArg).
static void packArg(lua_State* L, int i, uint64_t* slots, int& n) {
    const int argNo = i - 1;
    auto need = [&](int k) {
        if (n + k > kMaxNativeSlots) luaL_error(L, "too many native arguments (max %d slots)", kMaxNativeSlots);
    };
    switch (lua_type(L, i)) {
        case LUA_TNIL:
            need(1); slots[n++] = 0;
            break;
        case LUA_TBOOLEAN:
            need(1); slots[n++] = lua_toboolean(L, i) ? 1ull : 0ull;
            break;
        case LUA_TNUMBER:
            need(1);
            if (lua_isinteger(L, i)) slots[n++] = static_cast<uint64_t>(lua_tointeger(L, i));
            else packFloat(slots, n, lua_tonumber(L, i));
            break;
        case LUA_TSTRING:   // const char*; stays valid while the value sits on the stack during the call
            need(1); slots[n++] = reinterpret_cast<uintptr_t>(lua_tostring(L, i));
            break;
        case LUA_TUSERDATA: {
            const auto* e = static_cast<const LuaEntity*>(luaL_testudata(L, i, kEntityMt));
            if (!e) luaL_error(L, "native argument #%d: unsupported userdata", argNo);
            need(2); slots[n++] = e->lo; slots[n++] = e->hi;
            break;
        }
        case LUA_TTABLE: {  // vector {x=, y=, z=} -> Vec3 (16 bytes: x, y, z, pad)
            float v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            static const char* const kAxes[3] = { "x", "y", "z" };
            for (int a = 0; a < 3; ++a) {
                lua_getfield(L, i, kAxes[a]);
                if (!lua_isnumber(L, -1)) luaL_error(L, "native argument #%d: vector table needs numeric x, y, z", argNo);
                v[a] = static_cast<float>(lua_tonumber(L, -1));
                lua_pop(L, 1);
            }
            need(2);
            std::memcpy(&slots[n], v, sizeof(v));
            n += 2;
            break;
        }
        default:
            luaL_error(L, "native argument #%d: unsupported type %s", argNo, luaL_typename(L, i));
    }
}

static int l_native(lua_State* L) {
    const int kind = static_cast<int>(lua_tointeger(L, lua_upvalueindex(1)));
    const uint64_t hash = checkHash(L, 1);
    uint64_t slots[kMaxNativeSlots];
    int n = 0;
    const int top = lua_gettop(L);
    for (int i = 2; i <= top; ++i) packArg(L, i, slots, n);

    uint64_t out[2];
    const NativeResult r = callNative(hash, slots, n, out);
    if (r == NativeResult::Unavailable || r == NativeResult::Faulted) return nativeError(L, hash, r);
    if (r == NativeResult::NoResult) { lua_pushnil(L); return 1; }

    switch (kind) {
        case kRetFloat: {
            float f = 0.0f;
            std::memcpy(&f, out, sizeof(f));
            lua_pushnumber(L, f);
            return 1;
        }
        case kRetBool:
            lua_pushboolean(L, (out[0] & 0xFFull) != 0);
            return 1;
        case kRetEntity:
            if (out[0] == 0 && out[1] == 0) lua_pushnil(L);
            else pushEntity(L, out[0], out[1]);
            return 1;
        case kRetVec3: {
            float v[4];
            std::memcpy(v, out, sizeof(v));
            lua_pushnumber(L, v[0]);
            lua_pushnumber(L, v[1]);
            lua_pushnumber(L, v[2]);
            return 3;
        }
        default: {  // int (32-bit, sign-extended, like shvi::invoke<int>)
            int32_t v = 0;
            std::memcpy(&v, out, sizeof(v));
            lua_pushinteger(L, v);
            return 1;
        }
    }
}

// setmetatable without __gc: finalizers run with hooks switched off, so a looping one could freeze the game.
static int l_setmetatable(lua_State* L) {
    lua_settop(L, 2);
    if (lua_type(L, 2) == LUA_TTABLE) {
        lua_pushliteral(L, "__gc");
        const int t = lua_rawget(L, 2);
        lua_pop(L, 1);
        if (t != LUA_TNIL) return luaL_error(L, "__gc metamethods are not allowed in ShadesMenu scripts");
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 2, 1);
    return 1;
}

// ---------------------------------------------------------------------------------------------
// VM plumbing
// ---------------------------------------------------------------------------------------------
static void* luaAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* sc = static_cast<Script*>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        std::free(ptr);
        sc->memUsed -= std::min(old, sc->memUsed);
        return nullptr;
    }
    if (nsize > old && sc->memUsed - old + nsize > kMemCapBytes) return nullptr;   // Lua raises "not enough memory"
    void* p = std::realloc(ptr, nsize);
    if (p) sc->memUsed = sc->memUsed - old + nsize;
    return p;
}

static void luaHook(lua_State* L, lua_Debug*) {
    Script* sc = scriptOf(L);
    if (!sc) return;
    if (!sc->killReason) {
        sc->instrUsed += kHookEvery;
        if (sc->instrUsed > kInstrBudget) {
            sc->killReason = "stopped: ran too long without wait() (instruction limit)";
        } else if (msSince(sc->resumeStart) > kTimeBudgetMs) {
            sc->killReason = "stopped: held the game for over 100 ms without wait()";
        }
    }
    if (sc->killReason) {
        lua_sethook(L, luaHook, LUA_MASKCOUNT, 1);   // every instruction from now on: pcall cannot keep it alive
        luaL_error(L, "%s", sc->killReason);
    }
}

// Last resort: an error escaped every protected call. Lua would call abort() after this returns, so raise a
// fault Crash Shield's slot catches instead; that state is then abandoned.
static int luaPanic(lua_State*) {
    shviLog("[ShadesMenu][Lua] unprotected Lua error (panic) - abandoning that script's Lua state");
    RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 0;
}

static void setGlobalFn(lua_State* L, const char* name, lua_CFunction fn) {
    lua_pushcfunction(L, fn);
    lua_setglobal(L, name);
}

static void setNativeFn(lua_State* L, const char* name, int kind) {
    lua_pushinteger(L, kind);
    lua_pushcclosure(L, l_native, 1);
    lua_setglobal(L, name);
}

// Builds the sandbox and loads the chunk into the script coroutine. Runs via lua_pcall (protected).
static int l_setup(lua_State* L) {
    Script* sc = static_cast<Script*>(lua_touserdata(L, 1));

    luaL_requiref(L, LUA_GNAME, luaopen_base, 1);         lua_pop(L, 1);
    luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1); lua_pop(L, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);   lua_pop(L, 1);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);  lua_pop(L, 1);
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);   lua_pop(L, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);   lua_pop(L, 1);

    static const char* const kRemoved[] = { "dofile", "loadfile", "load" };
    for (const char* name : kRemoved) { lua_pushnil(L); lua_setglobal(L, name); }
    lua_getglobal(L, "setmetatable");
    lua_pushcclosure(L, l_setmetatable, 1);
    lua_setglobal(L, "setmetatable");

    luaL_newmetatable(L, kEntityMt);
    lua_pushcfunction(L, l_entity_eq);       lua_setfield(L, -2, "__eq");
    lua_pushcfunction(L, l_entity_tostring); lua_setfield(L, -2, "__tostring");
    lua_pushliteral(L, "locked");            lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);

    setGlobalFn(L, "wait", l_wait);
    setGlobalFn(L, "toast", l_toast);
    setGlobalFn(L, "log", l_log);
    setGlobalFn(L, "print", l_print);
    setGlobalFn(L, "now", l_now);
    setGlobalFn(L, "joaat", l_joaat);
    setGlobalFn(L, "player_ped", l_player_ped);
    setGlobalFn(L, "player_pos", l_player_pos);
    setGlobalFn(L, "phone_is_up", l_phone_is_up);
    setGlobalFn(L, "press", l_press);
    setGlobalFn(L, "phone_entity", l_phone_entity);
    setNativeFn(L, "native", kRetInt);
    setNativeFn(L, "native_float", kRetFloat);
    setNativeFn(L, "native_bool", kRetBool);
    setNativeFn(L, "native_entity", kRetEntity);
    setNativeFn(L, "native_vec3", kRetVec3);
    lua_pushstring(L, sc->name.c_str());
    lua_setglobal(L, "SCRIPT_NAME");

    sc->co = lua_newthread(L);                  // inherits the count hook
    lua_rawsetp(L, LUA_REGISTRYINDEX, sc);      // anchor it
    const int st = luaL_loadbufferx(sc->co, sc->srcPtr, sc->srcLen, sc->chunkName.c_str(), "t");
    if (st != LUA_OK) {
        lua_xmove(sc->co, L, 1);
        return lua_error(L);
    }
    return 0;
}

struct TracebackCtx { lua_State* co; const char* msg; };

static int l_traceback(lua_State* L) {
    const auto* c = static_cast<const TracebackCtx*>(lua_touserdata(L, 1));
    luaL_traceback(L, c->co, c->msg, 0);
    return 1;
}

static std::string tracebackOf(Script* sc, const std::string& msg) {
    std::string out = msg;
    if (!sc->L || !lua_checkstack(sc->L, 3)) return out;
    TracebackCtx c{ sc->co, msg.c_str() };
    lua_pushcfunction(sc->L, l_traceback);
    lua_pushlightuserdata(sc->L, &c);
    if (lua_pcall(sc->L, 1, 1, 0) == LUA_OK && lua_type(sc->L, -1) == LUA_TSTRING) out = lua_tostring(sc->L, -1);
    lua_pop(sc->L, 1);
    return out;
}

// Runs inside crash_shield::runSlot(LuaScripts).
static void resumeScript(Script* sc) {
    sc->instrUsed = 0;
    sc->pendingWaitMs = 0;
    QueryPerformanceCounter(&sc->resumeStart);
    int nres = 0;
    const int st = lua_resume(sc->co, nullptr, 0, &nres);
    if (st == LUA_YIELD) {   // wait(ms), or a bare coroutine.yield() (= wait(0))
        lua_pop(sc->co, nres);
        sc->wakeAt = GetTickCount64() + static_cast<ULONGLONG>(sc->pendingWaitMs);
        if (sc->killReason) {   // killed (e.g. a blocked native fault) but pcall'd it and yielded: end it now
            sc->done = true;
            sc->endNote = sc->killReason;
            logLine(sc->name + " " + sc->killReason);
        }
        return;
    }
    sc->done = true;
    if (st == LUA_OK) {
        sc->endNote = "finished";
        return;
    }
    std::string msg = (lua_type(sc->co, -1) == LUA_TSTRING) ? lua_tostring(sc->co, -1) : "(error value is not a string)";
    if (sc->killReason) {
        sc->endNote = sc->killReason;
        logLine(sc->name + " " + sc->killReason);
        return;
    }
    sc->endNote = "error: " + msg;
    logLine(sc->name + " error:\n" + tracebackOf(sc, msg));
}

static void closeState(Script* sc) {
    lua_State* L = sc->L;
    sc->L = nullptr;
    sc->co = nullptr;
    if (!L) return;
    if (sc->poisoned || CS::isQuarantined(CS::Slot::LuaScripts)) {
        logLine(sc->name + ": Lua state left unclosed after a caught fault (" + std::to_string(sc->memUsed / 1024) + " KB)");
        return;
    }
    if (!sc->killReason) sc->killReason = "stopped";   // anything still running during close ends at once
    if (!CS::runSlot(CS::Slot::LuaScripts, [L] { lua_close(L); })) {
        logLine(sc->name + ": fault while closing the Lua state; left unclosed");
    }
}

// ---------------------------------------------------------------------------------------------
// Files, labels, lifecycle
// ---------------------------------------------------------------------------------------------
static std::string luaDir() {
    std::string base = "scripts";
    HMODULE hm = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&luaDir), &hm) && hm)
    {
        char path[MAX_PATH]{};
        const DWORD n = GetModuleFileNameA(hm, path, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::string dir(path);
            const size_t slash = dir.find_last_of("\\/");
            if (slash != std::string::npos) base = dir.substr(0, slash);
        }
    }
    const std::string scripts = base + "\\ShadesScripts";
    const std::string lua     = scripts + "\\lua";
    CreateDirectoryA(scripts.c_str(), nullptr);
    CreateDirectoryA(lua.c_str(), nullptr);
    return lua;
}

static bool endsWithLua(const char* name) {
    const size_t n = std::strlen(name);
    return n > 4 && _stricmp(name + n - 4, ".lua") == 0;
}

static Script* findRunning(const std::string& path) {
    for (auto& up : g_scripts) {
        if (!up->done && _stricmp(up->path.c_str(), path.c_str()) == 0) return up.get();
    }
    return nullptr;
}

static void rebuildLabels() {
    std::vector<std::string> labels;
    labels.reserve(g_files.size());
    for (const auto& f : g_files) labels.push_back(findRunning(f.path) ? f.name + "  (running)" : f.name);
    if (labels.empty()) labels.push_back("(No .lua files in scripts\\ShadesScripts\\lua)");
    std::lock_guard<std::recursive_mutex> lk(g_mutex);
    g_luaLabels = std::move(labels);
}

static void scanFiles() {
    const std::string dir = luaDir();
    std::vector<LuaFile> files;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dir + "\\*.lua").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && endsWithLua(fd.cFileName)) {
                files.push_back(LuaFile{ fd.cFileName, dir + "\\" + fd.cFileName });
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    std::sort(files.begin(), files.end(), [](const LuaFile& a, const LuaFile& b) {
        return _stricmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    g_files = std::move(files);
    g_scanned = true;
    rebuildLabels();
}

static bool readSource(const std::string& path, std::string& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;
    ifs.seekg(0, std::ios::end);
    const std::streamoff size = ifs.tellg();
    if (size < 0 || static_cast<size_t>(size) > kMaxFileBytes) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<size_t>(size));
    if (size > 0) ifs.read(out.data(), size);
    return static_cast<bool>(ifs) || ifs.eof();
}

static void setEvent(const std::string& text) {
    g_lastEvent = clip(text, 120);
}

static void startScript(const LuaFile& f) {
    if (findRunning(f.path)) { pushToast(f.name + " is already running (use Reload to restart it)"); return; }
    if (static_cast<int>(g_scripts.size()) >= kMaxScripts) {
        pushToast("Lua: " + std::to_string(kMaxScripts) + " scripts already running - stop one first");
        return;
    }
    if (CS::isQuarantined(CS::Slot::LuaScripts)) {
        pushToast("Lua scripts are paused by Crash Shield (Settings: reset Crash Shield to re-enable)");
        return;
    }
    std::string src;
    if (!readSource(f.path, src)) { pushToast("Could not read " + f.name + " (missing, or over 1 MB)"); return; }
    const size_t bom = (src.size() >= 3 && std::memcmp(src.data(), "\xEF\xBB\xBF", 3) == 0) ? 3 : 0;

    auto sc = std::make_unique<Script>();
    sc->name = f.name;
    sc->path = f.path;
    sc->chunkName = "@" + f.name;
    sc->srcPtr = src.data() + bom;
    sc->srcLen = src.size() - bom;

    lua_State* L = lua_newstate(&luaAlloc, sc.get());
    if (!L) { pushToast("Lua: out of memory starting " + f.name); return; }
    *static_cast<Script**>(lua_getextraspace(L)) = sc.get();
    lua_atpanic(L, &luaPanic);
    lua_sethook(L, &luaHook, LUA_MASKCOUNT, kHookEvery);
    sc->L = L;

    int st = LUA_ERRRUN;
    std::string err;
    const bool ran = CS::runSlot(CS::Slot::LuaScripts, [&] {
        lua_pushcfunction(L, &l_setup);
        lua_pushlightuserdata(L, sc.get());
        st = lua_pcall(L, 1, 0, 0);
        if (st != LUA_OK) {
            err = (lua_type(L, -1) == LUA_TSTRING) ? lua_tostring(L, -1) : "could not load the script";
            lua_pop(L, 1);
        }
    });
    sc->srcPtr = nullptr;
    sc->srcLen = 0;
    if (!ran) {
        sc->poisoned = true;
        closeState(sc.get());
        pushToast("Lua: Crash Shield blocked a fault while loading " + f.name);
        setEvent(f.name + ": fault while loading");
        return;
    }
    if (st != LUA_OK) {
        closeState(sc.get());
        logLine(f.name + " failed to load: " + err);
        pushToast("Lua error in " + clip(err, 110));
        setEvent(f.name + ": " + err);
        return;
    }
    sc->wakeAt = 0;   // first resume on the next script tick
    logLine("started " + f.name);
    pushToast("Started " + f.name);
    setEvent("Started " + f.name);
    g_scripts.push_back(std::move(sc));
    rebuildLabels();
}

static void removeScript(size_t i) {
    Script* sc = g_scripts[i].get();
    closeState(sc);
    g_scripts.erase(g_scripts.begin() + static_cast<std::ptrdiff_t>(i));
}

static bool stopByPath(const std::string& path) {
    for (size_t i = 0; i < g_scripts.size(); ++i) {
        if (_stricmp(g_scripts[i]->path.c_str(), path.c_str()) == 0) {
            const std::string name = g_scripts[i]->name;
            removeScript(i);
            logLine("stopped " + name);
            setEvent("Stopped " + name);
            return true;
        }
    }
    return false;
}

static void stopEverything(const char* why) {
    if (g_scripts.empty()) return;
    const size_t n = g_scripts.size();
    while (!g_scripts.empty()) removeScript(g_scripts.size() - 1);
    logLine(std::string("stopped all scripts (") + std::to_string(n) + ", " + why + ")");
    setEvent("Stopped all scripts");
}

// Holds every control a running script press()ed, once per script tick (the value lasts one frame).
static void applyTaps() {
    const ULONGLONG now = GetTickCount64();
    uint32_t oneBits = 0;
    const float one = 1.0f;
    std::memcpy(&oneBits, &one, sizeof(oneBits));
    for (auto& up : g_scripts) {
        Script* sc = up.get();
        if (sc->done || sc->taps.empty()) continue;
        sc->taps.erase(std::remove_if(sc->taps.begin(), sc->taps.end(),
            [now](const Tap& t) { return now >= t.until; }), sc->taps.end());
        for (const Tap& t : sc->taps) {
            const uint64_t args[3] = { 0ull, t.control, oneBits };
            uint64_t out[2];
            if (callNative(kHashSetControl, args, 3, out) == NativeResult::Faulted) {
                sc->taps.clear();
                if (!sc->killReason) sc->killReason = "stopped: holding a control crashed and was blocked";
                break;
            }
        }
    }
}

static const LuaFile* selectedFile(const ShadesState& s) {
    if (g_files.empty()) return nullptr;
    const int idx = std::clamp(s.luaScriptIdx, 0, static_cast<int>(g_files.size()) - 1);
    return &g_files[static_cast<size_t>(idx)];
}

} // anonymous namespace

void tick(ShadesState& s, HudSnapshot& snap) {
    (void)s;
    if (!g_scanned) scanFiles();

    const bool paused = CS::isQuarantined(CS::Slot::LuaScripts);
    if (!paused && !g_scripts.empty()) {
        const ULONGLONG now = GetTickCount64();
        for (auto& up : g_scripts) {
            Script* sc = up.get();
            if (sc->done || now < sc->wakeAt) continue;
            if (CS::isQuarantined(CS::Slot::LuaScripts)) break;
            if (!CS::runSlot(CS::Slot::LuaScripts, [sc] { resumeScript(sc); })) {
                sc->poisoned = true;   // the VM was unwound mid-instruction: never touch this state again
                sc->done = true;
                sc->endNote = "stopped: Crash Shield caught a fault inside it";
            }
        }
        applyTaps();
        bool changed = false;
        for (size_t i = 0; i < g_scripts.size();) {
            Script* sc = g_scripts[i].get();
            if (!sc->done) { ++i; continue; }
            const std::string note = sc->name + " " + sc->endNote;
            if (sc->endNote == "finished") pushToast("Lua: " + sc->name + " finished");
            else                           pushToast("Lua: " + clip(note, 140));
            setEvent(note);
            removeScript(i);
            changed = true;
        }
        if (changed) rebuildLabels();
    }

    if (paused) {
        std::snprintf(snap.luaStatus, sizeof(snap.luaStatus), "Paused by Crash Shield (%zu loaded) - reset it in Settings", g_scripts.size());
    } else if (g_scripts.empty()) {
        std::snprintf(snap.luaStatus, sizeof(snap.luaStatus), "None running (%zu .lua file%s found)",
            g_files.size(), g_files.size() == 1 ? "" : "s");
    } else {
        std::string names;
        for (const auto& up : g_scripts) {
            if (!names.empty()) names += ", ";
            names += up->name;
        }
        std::snprintf(snap.luaStatus, sizeof(snap.luaStatus), "%zu running: %s", g_scripts.size(), names.c_str());
    }
    std::snprintf(snap.luaLastEvent, sizeof(snap.luaLastEvent), "%s", g_lastEvent.c_str());
}

bool handleAction(ActionId act, ShadesState& s) {
    switch (act) {
        case ActionId::LuaScriptsRescan:
            scanFiles();
            pushToast("Found " + std::to_string(g_files.size()) + " .lua script(s) in scripts\\ShadesScripts\\lua");
            return true;
        case ActionId::LuaScriptRun: {
            if (g_files.empty()) scanFiles();
            const LuaFile* f = selectedFile(s);
            if (!f) { pushToast("No .lua scripts in scripts\\ShadesScripts\\lua"); return true; }
            startScript(*f);
            return true;
        }
        case ActionId::LuaScriptStop: {
            const LuaFile* f = selectedFile(s);
            if (!f || !stopByPath(f->path)) { pushToast("That script is not running"); return true; }
            rebuildLabels();
            pushToast("Stopped " + f->name);
            return true;
        }
        case ActionId::LuaScriptReload: {
            const LuaFile* sel = selectedFile(s);
            if (!sel) { scanFiles(); pushToast("No .lua scripts in scripts\\ShadesScripts\\lua"); return true; }
            const LuaFile f = *sel;   // copy: the rescan below replaces g_files
            stopByPath(f.path);
            scanFiles();
            bool stillThere = false;
            for (const auto& g : g_files) if (_stricmp(g.path.c_str(), f.path.c_str()) == 0) { stillThere = true; break; }
            if (!stillThere) { pushToast(f.name + " is gone from the folder"); return true; }
            startScript(f);   // reads the file from disk again
            return true;
        }
        case ActionId::LuaScriptStopAll:
            if (g_scripts.empty()) { pushToast("No Lua scripts are running"); return true; }
            stopEverything("menu");
            rebuildLabels();
            pushToast("Stopped all Lua scripts");
            return true;
        default:
            return false;
    }
}

void stopAll() {
    stopEverything("panic reset");
    if (g_scanned) rebuildLabels();
}

void shutdown() {
    stopEverything("unload");
}

} // namespace shades::features::lua_scripts
