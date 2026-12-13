#pragma once

// World AI: vehicle AI + anchors for every vehicle type, skin swap for any character (not just the player),
// and the "unhinged" morphs (animalize, beast heads, centaurs, glitch bodies). Script thread only.

#include "state.h"

namespace shades::features::world_ai {

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player, shvi::Vehicle veh, bool inVeh, shvi::Vec3 pPos);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player, shvi::Vehicle veh, bool inVeh, shvi::Vec3 pPos);

// Releases anchors, brings hidden originals back and removes attached hybrids (unload / shutdown).
void shutdownRestore();

} // namespace shades::features::world_ai
