#pragma once

// Crash guard for cars that carry parts from other vehicles (Random Build 2.0, builds loaded onto another model).
//
// Crash seen 2026-12-12 22:12, two minutes after a Random Build 2.0, the moment the player left the car:
// ACCESS_VIOLATION read at GAME+0x2691BE3 on a game thread. The function at GAME+0x26919B0 moves an attached
// skeleton piece to another owner and copies its bone data out of the owner's array with the index
//     (the piece's root bone in the owner) - (the owner's first bone) + i.
// A part made for another vehicle has no such bone on this car, so the root bone was 0 while the owner's first
// bone was 40: index -40, read far outside the array.
//
// The guard hooks that one function. When the index would be negative or the source rows are not readable, it
// runs the game's function with the copy loop switched off (the piece keeps the bone data it already had), and a
// fault inside the function is caught instead of taking the game down. Fitting parts is not changed in any way.

namespace shades::features::partguard {

// Script thread, every frame: installs the hook once (only if the game's bytes match) and logs what it blocked.
void tick();
// Unload: takes the hook out and waits briefly for game threads still inside it. Script thread.
void shutdown();
// Game pool gauge (read only). nodesUsed / nodesCap: the fixed pool of 0x30-byte nodes at [GAME+0x98CC210] whose
// exhaustion killed the game at 00:41 on 2026-12-13 (int3 at GAME+0x3E42D40, streaming thread). preloaded: entries in
// the table _PRELOAD_MOD_ITEM_ASSET fills (count at GAME+0x8FE688C), one per part asked for and not released yet.
// False when the values cannot be read.
bool gamePools(int* nodesUsed, int* nodesCap, int* preloaded);
// DllMain fallback if shutdown() did not run.
void emergencyUnhook();

} // namespace shades::features::partguard
