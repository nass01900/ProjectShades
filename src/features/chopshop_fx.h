#pragma once

// Vehicle Chopshop Customizer: per-model compatible recipe scanner, look presets, swatches & extras.

#include "state.h"
#include "natives.h"

namespace shades::features::chopshop {

void tick(shvi::Vehicle veh, bool inVeh, HudSnapshot& snap);
bool handleAction(ActionId act, ShadesState& s, shvi::Vehicle veh, bool inVeh);

} // namespace shades::features::chopshop

// Vehicle Customizer v2 (features/vehicle_customizer_fx.cpp): mod shop on the game's own part lists.
namespace shades::features::customizer {

void tick(const ShadesState& s, shvi::Vehicle veh, bool inVeh, HudSnapshot& snap);
bool handleAction(ActionId act, ShadesState& s, shvi::Vehicle veh, bool inVeh);

} // namespace shades::features::customizer
