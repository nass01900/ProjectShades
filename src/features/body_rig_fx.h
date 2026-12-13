#pragma once

// Body Shape Pro (2026-12-12): Jason's and Lucia's real body controls, face shape, clothes fit and bounce.
//
// What it writes, and why this is new for ShadesMenu:
//  - Body controls. A ped's body is shaped by named controls (fat and muscle per body part, breasts, hips...), each a
//    float in the RIG's live parameter store, NOT in the MetaPed expression map our Body Shaper / Body Sculptor write.
//    The store: ped +0x9C entity id -> 0x04D9FA40 -> component slots by three type indices -> store; entries of type
//    0x2DEEFADD are the body controls; the game's setter 0x04F95310(store, id, value) writes one. None of the 54 ids
//    below ever showed up in our Learn My Body data, which is why fat and muscle never showed.
//  - Face shape, clothes fit and bounce: head, garment and breast / butt bones moved on top of the game's own pose,
//    through the Bone Scaler's hook on BuildBonePose (one shared hook), then the game's own transform rebuild
//    0x04DA4DB0.
//  - Size: the game's own ped scale (metabolism component), the same path the resizer uses.
// Our twist on it: every body slider and the size go up to 600% (Overdrive), Body Fat / Body Muscle masters, presets,
// the rig's unnamed controls in Extra Controls, and a Rig Self-Test that proves in the log whether a write took.
//
// Credits: the body-control store chain, setter and bone lookup are the research of KLVS and Z-ROX, as used by the
// Modmee Character Editor (Modmee) and re-written in Kerosene (MIT, ACDevkit and the Kerosene contributors); the
// controls' names come from SixNG by holdmysocks (OpenVI by TheoBIET). Game build 1.0.2.1 (PE stamp 0x6AF783D4) only:
// every routine's first bytes are checked before it is called. Saved in ShadesBodyRig.ini next to the .asi.

#include "state.h"

#include <string>
#include <vector>

namespace shades::features::body_rig {

constexpr int kControls = 36;
constexpr int kGroups   = 6;
constexpr int kFace     = 30;
constexpr int kFaceSect = 6;
constexpr int kFit      = 8;
constexpr int kBounce   = 4;

struct ControlInfo { const char* key; const char* label; int group; unsigned more, less; int kind; };  // kind 0 shape, 1 fat, 2 muscle
struct FaceInfo    { const char* key; const char* label; int section; };
struct FitInfo     { const char* key; const char* label; const char* desc; float lo; };
struct BounceInfo  { const char* key; const char* label; const char* desc; float hi, def; };

const ControlInfo& control(int i);
const FaceInfo&    face(int i);
const FitInfo&     fit(int i);
const BounceInfo&  bounce(int i);
const char*        groupName(int g);
const char*        groupDesc(int g);
const char*        faceSectionName(int f);
const std::vector<const char*>& presetNames();

extern std::vector<std::string> g_extraLabels;   // Extra Controls list (rig controls without a name)

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);
void shutdown();   // before bone_scaler::shutdown(): detaches the pose callback, puts the character's own body back

} // namespace shades::features::body_rig
