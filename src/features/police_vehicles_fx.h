#pragma once

// Police & Service Vehicles (2026-12-12), ported from Kerosene 0.11.0-alpha (MIT, ACDevkit and contributors):
// vehmods.cpp, siren.cpp (Gamen0ut's PR #70), trackers.cpp + tracker_presets.inc, vehpresets.cpp, vehcustom.cpp (nitrous,
// Marek-Codex's PR #23; offsets from letilav0/VISE, MIT). Not yet checked in game in ShadesMenu: PVEH lines in
// ShadesScene.log.
//
//  * Police Siren on any car or motorbike: the four parts every police preset shares, put on with the game's own
//    add-part routine (GAME+0x03D1E560, no kit check). The horn turns it on and off.
//  * Remove Tracker (real): the tracker is a vehicle part; it's taken off with the game's remove-part native for each
//    tracker item and the "tracker" slot, checked through the game's own slot reader, and a plain car still tracked is
//    put on one of its model's tracker-free presets (584 of 3,344 presets fit one).
//  * Police & Service versions: a police car is the plain model with a police preset (kit, lightbar, siren, livery):
//    make the car you're in that version, or spawn it.
//  * Unlimited Nitrous: the shop's nitrous part, kept full.

#include "state.h"
#include "scripthook_vi.h"
#include "native_caller.h"

#include <string>
#include <vector>

namespace shades::features::police_vehicles {

extern std::vector<std::string> g_versionLabels;   // "Police Lowline (lowline, 6 presets)", ...

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player, shvi::Vehicle veh, bool inVeh);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player, shvi::Vehicle veh, bool inVeh);
void shutdown();

// The model name of a vehicle from ShadesData\vehicles.txt ("" if unknown).
std::string modelNameOf(uint64_t key64);

} // namespace shades::features::police_vehicles
