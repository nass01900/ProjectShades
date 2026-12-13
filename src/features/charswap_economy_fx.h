#pragma once

#include "state.h"
#include <string>
#include <vector>

namespace shades::features::charswap_econ {

// Live scanned working voicelines for the active player / swapped NPC character!
extern std::vector<std::string> g_playerVoiceLabels;

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped playerPed, shvi::Vehicle veh, shvi::Vec3 pPos, float pHeading);
// Turns the player into this model (Character Swap). False if the model isn't in the loaded ped list.
bool becomeModel(uint64_t key64, const std::string& label, shvi::Ped playerPed);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped playerPed, shvi::Vehicle veh, shvi::Vec3 pPos, float pHeading);
void shutdown();

} // namespace shades::features::charswap_econ
