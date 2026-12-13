#pragma once

#include "state.h"
#include <string>
#include <vector>

namespace shades::features {

extern std::vector<std::string> g_chopshopCompatLabels;
extern std::vector<std::string> g_chopshopPresetLabels;
extern std::vector<std::string> g_custGroupLabels;      // Vehicle Customizer v2 live lists
extern std::vector<std::string> g_custSlotLabels;
extern std::vector<std::string> g_custPartLabels;
extern std::vector<std::string> g_custPaintSlotLabels;
extern std::vector<std::string> g_custPaintLabels;
extern std::vector<std::string> g_custLookLabels;
extern std::vector<std::string> g_garageLabels;   // Shades Garage: 20 slots

// Gives any of the 106 individual GTA VI weapons (from kIndividualWeapons) to player or NPC!
bool giveIndividualWeaponToPed(shvi::Ped ped, int weaponIdx, bool isPlayer);

void tickFeatures();
void shutdownRestore();

} // namespace shades::features
