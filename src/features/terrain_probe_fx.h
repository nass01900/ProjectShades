#pragma once

// Terrain Probe (research, menu: Experimental Stuff > Real Terrain (Research)): read-only. Writes what the engine
// holds for the ground around the player to ShadesScene.log (tag TERRAIN): the physics bounds under you (type,
// box, heightfield grid, composite children), the streamed min/max height tile, and the terrain renderer's state.
// It never writes game memory and never calls game functions. Background: docs/terraform_research.md.
// Addresses are for game_scarlett_master 1.0.2.1; on any other build the code check fails and nothing is read.

#include "state.h"

#include <cstdint>

namespace shades::features::terrain_probe {

bool handleAction(ActionId act, ShadesState& s, shvi::Ped player, shvi::Vec3 pPos);

// Testable core (no natives). base = game image base, playerPed = CPed* (0 if unknown).
struct ProbeIn {
    uintptr_t base = 0;
    uintptr_t playerPed = 0;
    float px = 0, py = 0, pz = 0;
    bool  groundOk = false;      // GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD answered
    float groundZ = 0;
    float normal[3] = { 0, 0, 0 };
};
struct ProbeOut {
    bool sigsOk = false;
    int  instances = 0;          // live physics instances seen
    int  underMe = 0;            // bounds whose box holds the player's x/y
    int  heightfields = 0;       // heightfield bounds found anywhere in the level (incl. composite children under me)
    int  groundType = -1;        // type of the smallest bound found under the ground point (-1 none)
    bool  groundTri = false;     // a map collision triangle was decoded under the player
    float groundTriZ = 0;        // its height at the player's x/y
};
ProbeOut runProbe(const ProbeIn& in);

} // namespace shades::features::terrain_probe
