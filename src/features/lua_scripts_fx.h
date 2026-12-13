#pragma once

// Lua script runner: scripts\ShadesScripts\lua\*.lua, one sandboxed Lua 5.4 state per script.
// Design (one state per script, wait() on coroutines resumed by the script tick, an instruction budget per
// resume that pcall cannot swallow, trimmed standard library) follows the resource-scripting design of
// SixM (https://github.com/CodingRule/SixM, MIT). No SixM code is used; this is a separate C++ implementation.
// Script thread only.

#include "state.h"

#include <string>
#include <vector>

namespace shades::features::lua_scripts {

extern std::vector<std::string> g_luaLabels;   // menu list (guarded by g_mutex)

void tick(ShadesState& s, HudSnapshot& snap);
bool handleAction(ActionId act, ShadesState& s);
void stopAll();     // Panic Reset
void shutdown();    // plugin unload

} // namespace shades::features::lua_scripts
