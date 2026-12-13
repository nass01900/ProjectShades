#pragma once

// Player+ (2026-12-12): four player features ported from Kerosene 0.11.0-alpha (MIT, ACDevkit and contributors).
// Not yet checked in game in ShadesMenu: the log tags are HEAT, FPVIEW, FIGHTAS and ANIMAL in ShadesScene.log.
//
//  * Heat Clear: the police records of a search (Kerosene heat.cpp, Gamen0ut's research): the heat tier is zeroed and
//    the description icons (clothing, appearance, vehicle) can be hidden. The records are found by a scan of the game's
//    writable memory on a worker thread; writes are compare-and-swap only, and a record is checked again before each.
//  * Game First Person: the game's own first-person view (Kerosene firstperson.cpp, found by ChuangHoward902's
//    first-person-native, MIT): the camera component's requested mode (+0xA8) set to 2. Game build 1.0.2.1 only.
//  * Fight Like Your Character: when the Character Swap puts you in another ped, your brawling style, attributes,
//    player health config, side, personality and weapons go with you, and the four flags that block a player's melee
//    are cleared (Kerosene asplayer.cpp).
//  * Animal Controls: as an animal, R / pad B attacks (a pounce and a bite), Space / pad A jumps (birds take off and
//    land), E / pad X calls; birds fly toward where the camera looks (Kerosene animals.cpp).

#include "state.h"
#include "scripthook_vi.h"
#include "native_caller.h"

#include <cstdint>
#include <vector>

namespace shades::features::player_plus {

void heatTick(ShadesState& s, HudSnapshot& snap);
void firstPersonTick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
void animalsTick(ShadesState& s, HudSnapshot& snap, shvi::Ped player);
bool handleAction(ActionId act, ShadesState& s, shvi::Ped player);
void shutdown();

// Fight Like Your Character. capture() reads the ped you are before control moves, apply() gives it to the ped you
// become. Script thread, inside a script context. Both do nothing while the option is off.
struct FighterSnapshot {
    bool valid = false;
    shvi::Ped from{};
    uint32_t group = 0, home = 0, personality = 0, brawl = 0;
    int maxHealth = 0, health = 0;
    int ranks[16] = {};
    std::vector<uint32_t> weapons;
};
FighterSnapshot captureFighter(shvi::Ped you);
void applyFighter(shvi::Ped np, const FighterSnapshot& snap);

} // namespace shades::features::player_plus
