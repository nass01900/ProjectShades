#pragma once
// GENERATED 2026-12-10 from rage.tools items.json (build xboxsx-930), category "weapon" (Unarmed left out).
// The hash is the store ITEM hash: GET_CURRENT_PED_WEAPON reports these (0x298D4E30 = Duke 556 in ShadesSession.log),
// HAS_PED_GOT_WEAPON / SET_CURRENT_PED_WEAPON take them, and the inventory add request reads them at +0x64.
// ammo = the ammo ITEM given with it (items.json category "ammo"), 0 = none (melee, tools, balls).
#include <cstdint>

namespace shades::data {

inline constexpr const char* kGiveWeaponCategoryNames[] = {
    "Pistols & Revolvers",
    "SMGs",
    "Shotguns",
    "Rifles",
    "Sniper Rifles",
    "Machine Guns",
    "Launchers & Special",
    "Throwables",
    "Melee",
    "Tools & Sports",
};
inline constexpr int kGiveWeaponCategoryCount = 10;

struct GiveWeaponEntry { uint32_t item; const char* name; uint8_t category; uint32_t ammo; };

inline constexpr GiveWeaponEntry kGiveWeapons[] = {
    { 0x63701876u, "Duke 1922", 0, 0x743D4F54u },
    { 0x63900E61u, "Duke Mustang .357", 0, 0x64356159u },
    { 0x29EB8AE0u, "Fairview Kalinga .50", 0, 0x743D4F54u },
    { 0xB46F4EFEu, "Girardi ES18", 0, 0x743D4F54u },
    { 0x362C337Eu, "Girardi ES9", 0, 0x743D4F54u },
    { 0xB0942FB7u, "Hawk & Little .38", 0, 0x64356159u },
    { 0x796A1F2Au, "Hawk & Little Morgan", 0, 0x64356159u },
    { 0x5875B5DCu, "Klose K17", 0, 0x743D4F54u },
    { 0x58A6DAA2u, "Klose K17 MCD", 0, 0x743D4F54u },
    { 0x7F0243FEu, "Pistol (generic)", 0, 0x743D4F54u },
    { 0x9FCAD864u, "Schlamm DRX", 0, 0x743D4F54u },
    { 0xA96D4140u, "Scorpio Akulus", 0, 0x64356159u },
    { 0xA0F6D6A7u, "Scorpio Nipper .38", 0, 0x743D4F54u },
    { 0x40C2BFB8u, "Wortham WCR1", 0, 0x64356159u },
    { 0x78F78BADu, "AdB PD-90", 1, 0x6C7D23B8u },
    { 0x5EA6E528u, "BZI Vatra", 1, 0x6C7D23B8u },
    { 0x3B209582u, "Deever Tech DSG", 1, 0x6C7D23B8u },
    { 0x42A2194Au, "Schlamm DW-9", 1, 0x6C7D23B8u },
    { 0x9B877501u, "Vom Feuer VF5", 1, 0x6C7D23B8u },
    { 0xEDDA1BF8u, "Vom Feuer VF5C", 1, 0x6C7D23B8u },
    { 0x241C85A2u, "Wortham W-10", 1, 0x6C7D23B8u },
    { 0x817F229Bu, "Zhang Wu Type 9", 1, 0x6C7D23B8u },
    { 0x73C0E6BDu, "Fortune & Son Gorse 425", 2, 0x90083D3Bu },
    { 0xF238661Cu, "Fortune & Son Moreland 850", 2, 0x90083D3Bu },
    { 0x2E40179Cu, "Girardi AZ1200", 2, 0x90083D3Bu },
    { 0xA4C51AAEu, "Girardi Super400", 2, 0x90083D3Bu },
    { 0x218CBD7Du, "Girardi Verro", 2, 0x90083D3Bu },
    { 0x8A47693Cu, "Goodwin Comshot 12", 2, 0x90083D3Bu },
    { 0x62315124u, "Kozlov KVGA-12", 2, 0x90083D3Bu },
    { 0x6EE185ACu, "Mason & Keen Longshot", 2, 0x90083D3Bu },
    { 0xDD26FA33u, "Mason & Keen Shortstraw", 2, 0x90083D3Bu },
    { 0xE33BF980u, "Shotgun (generic)", 2, 0x90083D3Bu },
    { 0x3A7F4DE1u, "Shrewsbury Drifter", 2, 0x90083D3Bu },
    { 0xF6A49C8Cu, "Shrewsbury Hobo", 2, 0x90083D3Bu },
    { 0xD20C3144u, "AdB FRA", 3, 0x0D05319Fu },
    { 0xA13BCF8Eu, "Assault Rifle (generic)", 3, 0x0D05319Fu },
    { 0x298D4E30u, "Duke 556", 3, 0x0D05319Fu },
    { 0xE685E32Fu, "Hawk & Little Mediator", 3, 0x7BCB8955u },
    { 0x1CDD313Eu, "Hillinger Heathen", 3, 0x0D05319Fu },
    { 0xACBF3E81u, "Hillinger M306", 3, 0x7BCB8955u },
    { 0xCF339C0Du, "Hillinger M306 TMR", 3, 0x7BCB8955u },
    { 0x01B42DD9u, "Kozlov Hind", 3, 0x0D05319Fu },
    { 0x5DD5E66Du, "Kozlov KZ-59", 3, 0x0D05319Fu },
    { 0xB371B958u, "Vom Feuer VF-G1", 3, 0x0D05319Fu },
    { 0x77080F3Eu, "Wortham W-14", 3, 0x7BCB8955u },
    { 0x5694B416u, "Wortham W-22", 3, 0x0FBFDA6Fu },
    { 0xF6F083A9u, "Fairview FF-50", 4, 0x4C98087Bu },
    { 0x2F824957u, "Fairview FF-SR", 4, 0x4C98087Bu },
    { 0x13A8DC79u, "Fortune & Son Laird 350", 4, 0x4C98087Bu },
    { 0x3DB03763u, "Shrewsbury SM-69", 4, 0x4C98087Bu },
    { 0xC4E9D4EDu, "Shrewsbury SMS-01", 4, 0x4C98087Bu },
    { 0xD1882243u, "AdB M350", 5, 0x6AA1343Fu },
    { 0xF2FB85F4u, "Goodwin LMG 6", 5, 0x6AA1343Fu },
    { 0x9C7767FEu, "Arras Bullhead", 6, 0x785B097Bu },
    { 0xCECD88ABu, "Arras Flasher", 6, 0x171F0CF9u },
    { 0xF591E1D5u, "Coil Shocker", 6, 0x7EE6CAA1u },
    { 0x7115D13Au, "Deever Tech GLR40", 6, 0x57BD498Fu },
    { 0x1FEF3CBDu, "Hauners H-AT #1", 6, 0x96A68870u },
    { 0x5DDF8E20u, "Hauners H-AT (H-AT Launcher)", 6, 0x96A68870u },
    { 0x9A605B86u, "Hillinger Boomer", 6, 0x57BD498Fu },
    { 0x82ACE2D4u, "Flash Grenade", 7, 0x9AAA64ACu },
    { 0xC24E18BFu, "Frag Grenade", 7, 0x2144350Eu },
    { 0x517AB3F0u, "Molotov", 7, 0x5633F9D5u },
    { 0x25EAE03Cu, "Sticky Bomb", 7, 0xF84B15C2u },
    { 0xA856495Au, "Aluminum Bat", 8, 0x00000000u },
    { 0x29E48687u, "Baseball Bat", 8, 0x00000000u },
    { 0x304358EDu, "Baton", 8, 0x00000000u },
    { 0xE9578D10u, "Brass Knuckles", 8, 0x00000000u },
    { 0x8D6185FCu, "Bushcraft Knife", 8, 0x00000000u },
    { 0x98E79C22u, "Chef's Knife", 8, 0x00000000u },
    { 0x3BB4EDF6u, "Claw Hammer #1", 8, 0x00000000u },
    { 0x573FE73Au, "Claw Hammer #2", 8, 0x00000000u },
    { 0xF59F9D17u, "Claw Hammer (Hammer)", 8, 0x00000000u },
    { 0xD5B28DE0u, "Cleaver", 8, 0x00000000u },
    { 0x92B24A47u, "Club Hammer", 8, 0x00000000u },
    { 0x4969611Cu, "Combat Knife", 8, 0x00000000u },
    { 0xD39BACD9u, "Crowbar", 8, 0x00000000u },
    { 0xEC26DA4Au, "Diving Knife", 8, 0x00000000u },
    { 0xBB98E9A9u, "EDC Knife", 8, 0x00000000u },
    { 0x1F1A340Cu, "Fillet Knife", 8, 0x00000000u },
    { 0x0208AC5Fu, "Golf Club (Driver)", 8, 0x00000000u },
    { 0x2B14D923u, "Golf Club (Iron)", 8, 0x00000000u },
    { 0x74FBF8D2u, "Golf Club (Mini Putter)", 8, 0x00000000u },
    { 0x1D1EABBBu, "Golf Club (Putter)", 8, 0x00000000u },
    { 0x6D3C24F6u, "Golf Club (Wedge)", 8, 0x00000000u },
    { 0x6B992EEEu, "Hunting Knife", 8, 0x00000000u },
    { 0xED6E6008u, "Machete", 8, 0x00000000u },
    { 0x72E7B75Cu, "Mallet", 8, 0x00000000u },
    { 0x2EDAFB4Bu, "Pipe", 8, 0x00000000u },
    { 0x2ADA4BA0u, "Pipe Wrench #1", 8, 0x00000000u },
    { 0xDC972F17u, "Pipe Wrench (Wrench)", 8, 0x00000000u },
    { 0x25DCBACCu, "Pool Cue", 8, 0x00000000u },
    { 0x57DF654Fu, "Shovel #1", 8, 0x00000000u },
    { 0xCD41EFD4u, "Shovel #2", 8, 0x00000000u },
    { 0xFB1F3128u, "Shovel #3", 8, 0x00000000u },
    { 0x027DF103u, "Sledgehammer", 8, 0x00000000u },
    { 0x44B3E022u, "Spade", 8, 0x00000000u },
    { 0xA17B7528u, "Survival Knife", 8, 0x00000000u },
    { 0x3DEF9F33u, "Switchblade", 8, 0x00000000u },
    { 0x7B806ACEu, "Tennis Racket", 8, 0x00000000u },
    { 0xC64CC482u, "Torque Wrench", 8, 0x00000000u },
    { 0x8A545EC9u, "Vegetable Knife", 8, 0x00000000u },
    { 0x535741A4u, "Wrench #1", 8, 0x00000000u },
    { 0x6531E559u, "Wrench #2", 8, 0x00000000u },
    { 0x665A20B5u, "Basketball", 9, 0x00000000u },
    { 0x9B1C613Cu, "Binoculars #1", 9, 0x00000000u },
    { 0xA120AF7Bu, "Binoculars #2", 9, 0x00000000u },
    { 0xA6023444u, "Camera", 9, 0x00000000u },
    { 0xB77A8708u, "Easter Egg", 9, 0x00000000u },
    { 0xCCCA787Du, "Fishing Rod", 9, 0x00000000u },
    { 0xEBA4BBDEu, "Flashlight", 9, 0x00000000u },
    { 0x300AEA9Fu, "Football", 9, 0x00000000u },
    { 0xA2FB1CAEu, "Gas Can", 9, 0x00000000u },
    { 0xD17E2826u, "Metal Detector", 9, 0x00000000u },
    { 0x9BFBEA47u, "Mini Football", 9, 0x00000000u },
    { 0xC35C9BF1u, "Volleyball", 9, 0x00000000u },
    { 0x48281305u, "Wheee Disc", 9, 0x00000000u },
};
inline constexpr int kGiveWeaponCount = static_cast<int>(sizeof(kGiveWeapons) / sizeof(kGiveWeapons[0]));

// Every ammo item in the game data (25), for "Max Ammo".
inline constexpr uint32_t kGiveAmmoItems[] = {
    0x0D05319Fu,   // Assault Rifle Ammo
    0x7EE6CAA1u,   // Coil Shocker Charge
    0x171F0CF9u,   // Flare Gun Ammo
    0x9AAA64ACu,   // Flash Grenade
    0x2144350Eu,   // Frag Grenade
    0x6D3194F3u,   // Golf Ball
    0x57BD498Fu,   // Grenade Launcher Ammo
    0x67E45803u,   // Homing Launcher Ammo
    0x6AA1343Fu,   // Machine Gun Ammo
    0x5633F9D5u,   // Molotov
    0x743D4F54u,   // Pistol Ammo
    0x3DF292D0u,   // prop_am_pu_ammo_box_shotgun_nonleth_01b
    0x64356159u,   // Revolver Ammo
    0x96A68870u,   // RPG Ammo
    0x30240037u,   // Rubber Assault Rifle Ammo
    0xC2A7045Au,   // Rubber Pistol Ammo
    0x90083D3Bu,   // Shotgun Ammo
    0x0FBFDA6Fu,   // Small Game Rifle Ammo
    0x6C7D23B8u,   // SMG Ammo
    0x4C98087Bu,   // Sniper Rifle Ammo
    0x8328416Bu,   // Sniper Rifle Non-Lethal Ammo
    0x785B097Bu,   // Speargun Ammo
    0xF84B15C2u,   // Sticky Bomb
    0x7BCB8955u,   // Tactical Rifle Ammo
    0x03B11851u,   // Tennis Ball
};
inline constexpr int kGiveAmmoItemCount = static_cast<int>(sizeof(kGiveAmmoItems) / sizeof(kGiveAmmoItems[0]));

} // namespace shades::data
