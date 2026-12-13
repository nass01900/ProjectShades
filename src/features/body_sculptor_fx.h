#pragma once

// Body Sculptor: per-part body shape control built on the live 0x833288FB morph map.
// Every key the body really has is listed, can be swung back and forth (Pulse) to see what it moves,
// tagged with a Region and Kind (saved in ShadesBodyParts.ini), and driven by whole-body Muscle / Fat offsets.

#include "state.h"

#include <string>
#include <vector>

namespace shades::features::body_sculptor {

extern std::vector<std::string> g_partLabels;   // guarded by g_mutex

const std::vector<const char*>& regionLabels();
const std::vector<const char*>& kindLabels();

// Script thread. Returns true when the body morphs must be re-applied (the caller runs its apply sequence,
// which calls writeAll() twice).
bool tick(ShadesState& s, HudSnapshot& snap, void* localPed);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);

// Writes base + delta for every edited part (and restores parts that were just reset).
void writeAll(void* ped, const ShadesState& s);
// True while any part carries a non-zero delta or a pulse is running.
bool active(const ShadesState& s);
// True when the game reset an edited part.
bool drifted(void* ped, const ShadesState& s);
void shutdown();

} // namespace shades::features::body_sculptor
