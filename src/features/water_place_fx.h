#pragma once

// Real water (experimental, menu: Experimental Stuff > Real Water): places actual engine water (swimmable, boats
// float) by giving map tiles extra water quads. Each changed tile is written highest water first, so the game's
// water lookup answers with the surface you are in. Pools and the local World Flood are flat: the game takes wave
// strength from baked ocean-depth maps at each x/y, not from the quads (see the .cpp header); the only real wave
// control is the ocean's sea state. Works on a private copy of the game's water quad list and restores the
// original on clear, unload and panic. Layout verified against game_scarlett_master 1.0.2.1; disables itself on
// any other build.

#include "state.h"

namespace shades::features::water_place {

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player, shvi::Vec3 pPos);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player, shvi::Vec3 pPos);

// Puts the game's own water list back (unload / panic). Safe to call any time.
void shutdownRestore();

} // namespace shades::features::water_place
