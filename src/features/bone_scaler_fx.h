#pragma once
// Bone Scaler: scales single rig bones (head, neck, spine, arms, hands, legs, feet). An inline hook on the game's
// bone builder (GAME+0x4DA5740) rescales the player's bones every time the game rebuilds them. BONES lines in
// ShadesScene.log: hook install, rotation check, override check. Hook version 2026-12-12, unverified in game.

#include "state.h"

#include <vector>

namespace shades::features::bone_scaler {

constexpr int kParts = 15;
const std::vector<const char*>& partNames();

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);
void shutdown();
void emergencyUnhook();   // DLL detach: takes the bone hook out if shutdown did not

// Shared skeleton hook (BuildBonePose GAME+0x4DA5740), for Body Shape Pro's face, bounce and clothes fit.
// ensurePoseHook installs it once (script thread). The callback runs on game threads after the game posed ANY
// skeleton and before the Bone Scaler's own rescale; it must filter by skeleton and catch its own faults.
bool ensurePoseHook(const char** err);
void setPosePreCallback(void (*fn)(uintptr_t skel));

} // namespace shades::features::bone_scaler
