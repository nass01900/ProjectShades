#pragma once

// In-game phone (menu: World > In-Game Phone). Ideas and game facts from Pocket-iOS for GTA VI (FaZeBuns, MIT):
// the phone prop's model, the "is the phone out" native, and the function that places attached objects.
//
// Phone Landscape turns the phone in your character's hand 90 degrees while it is out. It needs a hook on the
// game's ComputeAttachedWorldMatrix, which is only installed the first time the option is switched on, only if
// the game's bytes match exactly, and is taken out again when ShadesMenu unloads.

#include "state.h"

namespace shades::features::phone {

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player, shvi::Vec3 pPos);

// The player's phone prop near `pos` right now (fresh object pool scan), as a script handle. Script thread only.
bool findPhoneProp(shvi::Ped player, shvi::Vec3 pos, shvi::Guid& out);

// Unload: takes the hook out and waits briefly for game threads still inside it. Script thread.
void shutdown();
// DllMain fallback if shutdown() did not run: takes the hook out without waiting.
void emergencyUnhook();

} // namespace shades::features::phone
