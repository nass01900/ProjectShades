#pragma once

// Teleport Landing + Locations (2026-12-12), ported from Kerosene 0.11.0-alpha teleport.cpp / locations.cpp (MIT).
// Not yet checked in game in ShadesMenu: TELEPORT lines in ShadesScene.log.
//
// Why: the old teleport asked for the ground once. Far away the ground's collision hasn't streamed in yet, so it fell
// back to a rough height and you could land under hills or fall through the map. Now the entity is frozen and held low
// over the spot (40 m, then 140, 8, 280, 450, 650, 850 m in turn) while the collision streams in around it, the ground
// is probed from 1,000 m down every frame, it's held just above the ground until the answer settles, water puts it on
// the surface, no ground at all takes it back where it started, and for 2.5 s after landing a sink through the ground
// puts it back on top (twice, then home). Everything runs one step a frame from tick().
//
// Locations: the 1,414 places of ShadesData\locations.txt ("GTA VI Landmarks Data", CC BY 4.0, gtadb.org and
// contributors, reformatted by Kerosene), by region.

#include "state.h"
#include "scripthook_vi.h"
#include "native_caller.h"

#include <string>
#include <vector>

namespace shades::features::tp_landing {

extern std::vector<std::string> g_regionLabels;
extern std::vector<std::string> g_placeLabels;

// Starts a landing at pos. findGround: pos.z is only a hint (a waypoint); else pos is an exact spot, held until its
// collision has loaded. Returns false (and toasts) while another landing runs.
bool begin(shvi::Entity ent, shvi::Vec3 pos, bool findGround, const std::string& label);
bool busy();
void shutdown();   // unload: lets go of an entity held mid-teleport

void tick(ShadesState& s, HudSnapshot& snap);
bool handleAction(ActionId act, ShadesState& s, shvi::Entity moveEnt);

} // namespace shades::features::tp_landing
