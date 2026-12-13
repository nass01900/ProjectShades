#pragma once

// Wear Their Look (2026-12-12), ported from Kerosene 0.11.0-alpha looks.cpp / wearlook.cpp (MIT).
// Not yet checked in game in ShadesMenu: WEARLOOK lines in ShadesScene.log.
//
// You stay Jason or Lucia (missions, phone, money, voice and fighting stay yours) and wear one of another model's own
// looks, head, hair, body and clothes, through the game's whole-look dressing: the model's record (0x000BF810), look N
// as a MetaPed key (0x05B56080), its files requested (0x007A0E80) and polled (0x019E4DD0), then DirectEquipItem mode 2
// (0x019E4E60) with the outfit record's stamp (0x02778940 +0x3D8). Every routine's first bytes are checked against
// build 1.0.2.1 and every call is under SEH; a fault switches the feature off for the session.
//
// Keep It On: the game dresses you again by itself (cutscenes, safe houses, respawns). Twice a second the pieces on
// you are compared with the look's; when most are gone, the look goes back on (at most 5 times a minute, then it
// pauses and says so).
// Restore: what you wore before your first look this session is put back piece by piece, and pieces of the look in
// categories you had nothing in (a hat) are taken off. Pieces are never taken off from a category you had a piece in.
// Save: the look comes back on after a load (ShadesWearLook.ini, per protagonist model).

#include "state.h"
#include "scripthook_vi.h"
#include "native_caller.h"

#include <string>
#include <vector>

namespace shades::features::wear_look {

extern std::vector<std::string> g_catLabels;
extern std::vector<std::string> g_modelLabels;

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);
void shutdown();

} // namespace shades::features::wear_look
