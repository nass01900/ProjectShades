#pragma once

// Body Shaper Engine (2026-12-12): face and body shaping built on the ped's MetaPed expression map.
//
// What is new compared to the Legacy Body Sculptor (body_sculptor_fx, left as it was):
//  - every float value on every track: the map key is the game's own (track << 32) | id (the 12-byte
//    MetaPedExpression {id, track, value} entries 0x118DE10 writes), where the legacy code only saw track 0x833288FB;
//  - "Learn My Body": each value is pushed + - - + (drift cancels), bones are measured in a body frame built from the
//    named skeleton bones and face bones against the head bone, and only moves the two halves agree on count (v2,
//    after slow motion turned out to shrink every change). Each value then gets a region (face: forehead & brows, eyes, nose, cheeks, mouth, jaw, ears; body: neck ... feet), a kind
//    (size, width, height, depth) and a sign so that + always means bigger / wider / higher / further forward;
//  - one slider per region drives every value proven to move that region. Values that move no bone are never put on
//    a slider (they stay in Fine Tune, where any value can still be set or assigned to a region by hand);
//  - write-only through the game's own setter (0x27AB8D0), never the ped-creation reset that crashed before.
//    Keep Shape On re-writes values only when the game put them back to its default (never fights other writers).
// Saved in ShadesBodyShaper.ini next to the .asi (learned map per character model, region sliders, edits, profiles).

#include "state.h"

#include <string>
#include <vector>

namespace shades::features::body_shaper {

constexpr int kRegionCount = 20;
constexpr int kFaceRegions = 8;   // regions 0..7 are the head and face, 8..19 the body

extern std::vector<std::string> g_keyLabels;   // Fine Tune list, guarded by g_mutex

const std::vector<const char*>& regionNames();      // kRegionCount names
const std::vector<const char*>& assignLabels();     // "Auto (learned)", the regions, "Ignore"

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);
void shutdown();

} // namespace shades::features::body_shaper
