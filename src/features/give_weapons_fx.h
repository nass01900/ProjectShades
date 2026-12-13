#pragma once

// Give Weapons (rebuilt 2026-12-10): gives the player any gun, a whole category or every weapon, sets ammo,
// drops a gun as a pickup and removes weapons. Replaces the old "Get Weapons & Items" give / drop buttons.
// Script thread only (tick and handleAction run inside Crash Shield slots).

#include "state.h"

#include <string>
#include <vector>

namespace shades::features::give_weapons {

// Live cycler labels for the menu (rebuilt under g_mutex).
extern std::vector<std::string> g_categoryLabels;   // "All Weapons (117)", "Pistols & Revolvers (14)", ...
extern std::vector<std::string> g_weaponLabels;     // weapons in the chosen category

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);
void shutdown();

// Adds any store ITEM (food, meds, tools, loot...) through the same inventory add the weapons use (0x2EE4C60, item at
// request+0x64, count at +0x74 for stackable items). 0 = accepted, 1 no ped, 2 no inventory, 3 refused, 4 fault /
// unsupported build. Script thread only.
int addStoreItem(shvi::Ped player, uint32_t item, int count);

} // namespace shades::features::give_weapons
