#pragma once

// Hash Check Override (Settings > Developer & Diagnostics), a debug tool.
//
// It hooks one game native of the form BOOL NATIVE(Hash): the native's handler thunk, so every caller (game
// scripts and ScriptHookVI plugins) goes through it. While the option is on, a hash listed in
// scripts\config\hash_overrides.txt makes the native return TRUE; every other hash goes to the game's own handler.
//
// GTA VI has no IS_DLC_PRESENT: its DLC namespace holds only the two loading-screen natives. The default target is
// MISC::_IS_CONTENT_COLLECTION_AVAILABLE (0x42123B112A826BCC), the content query that takes one hash. A
// `native = 0x<16 hex digits>` line in the file picks any other one-hash BOOL native (239 in this game build).
//
// The handler is found by the native hash its thunk carries, and the hook goes in only if the thunk is exactly the
// one-hash-to-BOOL shape (inline_hook::installJccTail). Nothing is hooked until the option is first switched on;
// switching it off takes the hook out again.

#include "state.h"

namespace shades::features::hash_override {

// Reads scripts\config\hash_overrides.txt (written with a comment header if missing). Startup and the Reload
// button. Script thread.
void reloadList(bool toast);

void tick(ShadesState& s, HudSnapshot& snap);

// Unload: takes the hook out and waits briefly for game threads still inside it. Script thread.
void shutdown();
// DllMain fallback if shutdown() did not run: takes the hook out without waiting.
void emergencyUnhook();

} // namespace shades::features::hash_override
