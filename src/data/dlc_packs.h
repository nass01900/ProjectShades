#pragma once
// ============================================================================
// Content Browser "DLC" packs: hand-made collections of everything that belongs to one piece of game
// content (characters, props, effects, screen looks, animation sets, places), so it can be found in
// one folder instead of across six.
//
// Pack 0, "Satanic Mission Stuff": the Circles of Hell drug trip (script circlesofhelldrugtrip, tag
// "dtchdt"). Names come from the rage.tools data (peds.json kits, objects.json, ptfx.json,
// timecycles.json, animations.json). "seen live" marks what was read out of the running game's pools
// while the mission ran on 2026-12-13; the rest is listed in the data under the mission's tags.
// The game has no sound names; the sound entries are hashes read out of the mission's script.
// ============================================================================
#include <cstdint>

namespace shades::data {

enum class DlcKind : uint8_t {
    Character = 0,   // name = ped model (NPC pool)
    Animal,          // name = animal model
    Prop,            // name = object model (26k list)
    LoopFx,          // value = index into the Studio's looped-effect presets (hell fire range)
    ScreenLook,      // name = timecycle modifier (placed as a post-process zone)
    AnimSet,         // name = Animation Library search words
    Place,           // x/y/z = where to go; value 1 = a set in the sky that needs a load guard
    Sound,           // value = index into kSoundPresets (placed as a Sound zone you walk into)
};

// ---- Sounds for the Studio's Sound zones ----
// GTA VI ships no sound names: scripts carry hashes only. These were read out of the Circles of Hell script
// (story000_script, program circlesofhelldrugtrip, its static initialiser at 0x19193 and the calls around
// 0x44E3 / 0x4888 / 0x8915), so the labels say how the mission uses each one, not what it sounds like.
// New sounds go at the END: saved scenes store the index.
enum class SoundMode : uint8_t {
    LoopEverywhere = 0,   // item of a sound set, switched on "from frontend": heard everywhere while you are in the zone
    LoopOnPlayer,         // item of a sound set, switched on "from entity" on the player
    OneShot,              // sound of a sound bank, played once each time you enter the zone
    MusicCue,             // music event, triggered once each time you enter the zone (the game decides when it ends)
    SetLoop,              // sound of a sound-set object (AUDIO_SOUND_SET_*): starts when you enter, stopped when you leave
};
struct SoundPreset {
    const char* label;
    const char* sub;
    SoundMode   mode;
    int         assetKind;   // _AUDIO_ASSET_CREATE kind (the script uses 2 and 0); unused for bank sounds / music
    uint32_t    owner;       // sound set hash or sound bank hash
    uint32_t    sound;       // item / sound / music event hash
};
inline constexpr SoundPreset kSoundPresets[] = {
    { "Hell Trip Loop: Stage 1",  "Looped, mission stage 1",          SoundMode::LoopEverywhere, 2, 0x9B820932u, 0x55298194u },
    { "Hell Trip Loop: Stage 2",  "Looped, mission stage 2",          SoundMode::LoopEverywhere, 2, 0x9B820932u, 0x8DC63FA2u },
    { "Hell Trip Loop: Stage 3",  "Looped, mission stage 3",          SoundMode::LoopEverywhere, 2, 0x9B820932u, 0xC0B38C83u },
    { "Hell Trip Loop: On You",   "Looped on the player (trip start)", SoundMode::LoopOnPlayer,  0, 0x279DCB99u, 0x77F1C2D4u },
    { "Hell Stinger 1",           "One shot, mission step 4",         SoundMode::OneShot, 0, 0x9BF3C618u, 0x3B2696E5u },
    { "Hell Stinger 2",           "One shot, mission step 5",         SoundMode::OneShot, 0, 0x9BF3C618u, 0x2AE3A3F7u },
    { "Hell Stinger 3",           "One shot, mission step 6",         SoundMode::OneShot, 0, 0x9BF3C618u, 0x1490AF57u },
    { "Hell Stinger 4",           "One shot, mission step 7",         SoundMode::OneShot, 0, 0x9BF3C618u, 0xEA667A67u },
    { "Hell Stinger 5",           "One shot, mission step 8",         SoundMode::OneShot, 0, 0x9BF3C618u, 0x0115B863u },
    { "Hell Stinger 6",           "One shot, mission step 9",         SoundMode::OneShot, 0, 0x9BF3C618u, 0x6FD3333Bu },
    { "Hell Stinger 7",           "One shot, in the bank's list",     SoundMode::OneShot, 0, 0x9BF3C618u, 0x306A3219u },
    { "Hell Trip Music Cue",      "Music event, ends when the game says", SoundMode::MusicCue, 0, 0u, 0xC8CB171Cu },
    // ---- Added 2026-12-14. Bank sounds 8-10: the rest of the stinger bank's own table (read from the game's audio
    //      metadata). The others: what the mission's script passed to the game (Mission Capture, house + ritual part).
    { "Hell Stinger 8",           "One shot, in the bank's list",     SoundMode::OneShot, 0, 0x9BF3C618u, 0x83B45BC2u },
    { "Hell Stinger 9",           "One shot, in the bank's list",     SoundMode::OneShot, 0, 0x9BF3C618u, 0xA13BC422u },
    { "Hell Stinger 10",          "One shot, in the bank's list",     SoundMode::OneShot, 0, 0x9BF3C618u, 0xAD4278B6u },
    { "Ritual House Hit",         "One shot, played 3 times at the house", SoundMode::OneShot, 0, 0x2059F5A2u, 0x9A754A3Du },
    { "Mission Loop A",           "Looped; the mission plays it on a character or prop", SoundMode::LoopEverywhere, 0, 0xBF9F26FAu, 0xE58A622Bu },
    { "Mission Loop B",           "Looped; the mission plays it on a character or prop", SoundMode::LoopEverywhere, 6, 0x77248B65u, 0xC73D9C0Bu },
    { "Mission Loop C",           "Looped; the mission plays it on a character or prop", SoundMode::LoopEverywhere, 6, 0xF3278820u, 0x750BA2FEu },
    { "Mission Loop D",           "Looped, same set as Loop C",       SoundMode::LoopEverywhere, 6, 0xF3278820u, 0xD9277F3Cu },
    { "Ritual Walk Loop",         "Looped 45 s on the way to the ritual (sound set)", SoundMode::SetLoop, 0, 0xD3835AC4u, 0xC74B1C5Bu },
};
constexpr int kSoundPresetCount = static_cast<int>(sizeof(kSoundPresets) / sizeof(kSoundPresets[0]));

struct DlcItem {
    DlcKind     kind;
    const char* label;
    const char* sub;     // second tile line
    const char* name;    // model / modifier / search words (see DlcKind)
    int         value;
    float       x, y, z;
};

struct DlcPack {
    const char*    folder;     // name in the folder tree
    const char*    about;      // one line under the breadcrumb
    const DlcItem* items;
    int            count;
};

constexpr uint32_t dlcJoaat(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        h += static_cast<uint8_t>(c); h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}

// Model hash of an item: "hash_XXXXXXXX" (a model the game data gives no name for) or the hash of its name.
constexpr uint32_t dlcModelHash(const char* s) {
    if (s[0] == 'h' && s[1] == 'a' && s[2] == 's' && s[3] == 'h' && s[4] == '_') {
        uint32_t v = 0; int n = 0;
        for (const char* c = s + 5; *c; ++c, ++n) {
            const uint32_t d = (*c >= '0' && *c <= '9') ? static_cast<uint32_t>(*c - '0')
                             : (*c >= 'A' && *c <= 'F') ? static_cast<uint32_t>(*c - 'A' + 10)
                             : (*c >= 'a' && *c <= 'f') ? static_cast<uint32_t>(*c - 'a' + 10) : 16u;
            if (d > 15u) return dlcJoaat(s);
            v = (v << 4) | d;
        }
        if (n == 8) return v;
    }
    return dlcJoaat(s);
}

// Category dropdown of the DLC folder. Index 0 = everything; the others map to kinds below.
inline constexpr const char* kDlcCategoryNames[] = {
    "All", "Characters", "Props", "Fire FX", "Screen Looks", "Animations", "Places", "Sounds",
};
constexpr int kDlcCategoryCount = static_cast<int>(sizeof(kDlcCategoryNames) / sizeof(kDlcCategoryNames[0]));

constexpr int dlcCategoryOf(DlcKind k) {
    return k == DlcKind::Character || k == DlcKind::Animal ? 1
         : k == DlcKind::Prop ? 2
         : k == DlcKind::LoopFx ? 3
         : k == DlcKind::ScreenLook ? 4
         : k == DlcKind::AnimSet ? 5
         : k == DlcKind::Place ? 6 : 7;
}
inline constexpr const char* kDlcKindTags[] = { "NPC", "ANM", "PRP", "FX", "LOOK", "ANIM", "GO", "SFX" };
inline constexpr const char* kDlcKindVerbs[] = { "+ Place", "+ Place", "+ Place", "+ Place", "+ Place", "Find Anims", "Go There", "+ Place" };

// Where the mission happens (read from the running game on 2026-12-13).
constexpr float kHellSetX = -7551.1f, kHellSetY = 6457.5f, kHellSetZ = 127.6f;       // sky set, 105 x 105 m, z 121..146
constexpr float kHellRitualX = -4846.0f, kHellRitualY = 5096.1f, kHellRitualZ = 127.8f;   // candle site on the hill
constexpr float kHellHouseX = -6337.2f, kHellHouseY = 4373.2f, kHellHouseZ = 12.6f;       // Circles of Hell House

inline constexpr DlcItem kSatanicItems[] = {
    // ---- Places ----
    { DlcKind::Place, "Hell Set (hidden, in the sky)", "Floats 130 m over the sea, Zephyr Islands", "", 1, kHellSetX, kHellSetY, kHellSetZ },
    { DlcKind::Place, "Ritual Site (candles)",         "Hilltop where the trip puts you back",       "", 0, kHellRitualX, kHellRitualY, kHellRitualZ },
    { DlcKind::Place, "Circles of Hell House",         "Port Gellhorn, the house on the map",        "", 0, kHellHouseX, kHellHouseY, kHellHouseZ },

    // ---- Sounds (ids from the mission script; placed as Sound zones) ----
    { DlcKind::Sound, "Hell Trip Loop: Stage 1", "Looped while you are in the zone", "", 0, 0, 0, 0 },
    { DlcKind::Sound, "Hell Trip Loop: Stage 2", "Looped while you are in the zone", "", 1, 0, 0, 0 },
    { DlcKind::Sound, "Hell Trip Loop: Stage 3", "Looped while you are in the zone", "", 2, 0, 0, 0 },
    { DlcKind::Sound, "Hell Trip Loop: On You",  "Looped on the player in the zone", "", 3, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 1",          "Plays once when you enter",        "", 4, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 2",          "Plays once when you enter",        "", 5, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 3",          "Plays once when you enter",        "", 6, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 4",          "Plays once when you enter",        "", 7, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 5",          "Plays once when you enter",        "", 8, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 6",          "Plays once when you enter",        "", 9, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 7",          "Plays once when you enter",        "", 10, 0, 0, 0 },
    { DlcKind::Sound, "Hell Trip Music Cue",     "Music; the game decides when it ends", "", 11, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 8",          "Plays once when you enter",        "", 12, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 9",          "Plays once when you enter",        "", 13, 0, 0, 0 },
    { DlcKind::Sound, "Hell Stinger 10",         "Plays once when you enter",        "", 14, 0, 0, 0 },
    { DlcKind::Sound, "Ritual House Hit",        "Plays once when you enter",        "", 15, 0, 0, 0 },
    { DlcKind::Sound, "Mission Loop A",          "Looped while you are in the zone", "", 16, 0, 0, 0 },
    { DlcKind::Sound, "Mission Loop B",          "Looped while you are in the zone", "", 17, 0, 0, 0 },
    { DlcKind::Sound, "Mission Loop C",          "Looped while you are in the zone", "", 18, 0, 0, 0 },
    { DlcKind::Sound, "Mission Loop D",          "Looped while you are in the zone", "", 19, 0, 0, 0 },
    { DlcKind::Sound, "Ritual Walk Loop",        "Looped while you are in the zone", "", 20, 0, 0, 0 },

    // ---- Characters (the four demons are complete ped kits; the boss is the one you called Satan) ----
    { DlcKind::Character, "Satan (Demon Boss)",   "ex_dtchdt_m_01, seen live", "ex_dtchdt_m_01", 0, 0, 0, 0 },
    { DlcKind::Character, "Slow Demon",           "ex_dtchdt_m_00, helmet and horns", "ex_dtchdt_m_00", 0, 0, 0, 0 },
    { DlcKind::Character, "Fast Demon (Demoness)", "ex_dtchdt_m_02, long nails", "ex_dtchdt_m_02", 0, 0, 0, 0 },
    { DlcKind::Character, "Exploder Demon",       "ex_dtchdt_m_03", "ex_dtchdt_m_03", 0, 0, 0, 0 },
    { DlcKind::Animal,    "Ritual Goat",          "crm_goat_alpine_f_00, 12 seen live", "crm_goat_alpine_f_00", 0, 0, 0, 0 },
    { DlcKind::Animal,    "Hell Goat (mission look)", "crm_goat_dtchdt_m_00, may not spawn alone", "crm_goat_dtchdt_m_00", 0, 0, 0, 0 },

    // ---- Fire FX: looped emitters (anm_fire / scr_discoverables, "dtg" = the mission's fire set) ----
    { DlcKind::LoopFx, "Pentagram Fire",      "anm_fire_dtg_pentagram, looped", "", 0, 0, 0, 0 },
    { DlcKind::LoopFx, "Ritual Bonfire",      "anm_fire_dtg_bonfire, looped", "", 1, 0, 0, 0 },
    { DlcKind::LoopFx, "Fire Line",           "anm_fire_dtg_linear, looped", "", 2, 0, 0, 0 },
    { DlcKind::LoopFx, "Burning Tree",        "anm_fire_dtg_tree, looped", "", 3, 0, 0, 0 },
    { DlcKind::LoopFx, "Hand Flame",          "anm_fire_dtg_hand, looped", "", 4, 0, 0, 0 },
    { DlcKind::LoopFx, "Burning Body Fire",   "scr_dis_dtg_ped_fire, looped", "", 5, 0, 0, 0 },
    { DlcKind::LoopFx, "Burning Limb Fire",   "scr_dis_dtg_ped_fire_limb, looped", "", 6, 0, 0, 0 },
    { DlcKind::LoopFx, "Ember Smoke",         "scr_dis_dtg_ped_ember_smoke, looped", "", 7, 0, 0, 0 },
    { DlcKind::LoopFx, "Mission Bonfire",     "scr_story0_coh_dt_bonfire, looped (the ritual site)", "", 8, 0, 0, 0 },

    // ---- Screen looks (timecycle modifiers; placed as a post-process zone you walk into) ----
    { DlcKind::ScreenLook, "Hell Trip",                 "hellTrip, full look", "hellTrip", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Hell Trip (animated)",      "hellTrip_animated", "hellTrip_animated", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Hell Trip 2",               "hell2Trip, full look", "hell2Trip", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Hell Trip 2 (world)",       "hell2TripWorld", "hell2TripWorld", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Hell Trip 2 (post FX)",     "hellTrip2_postFX", "hellTrip2_postFX", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Hell Trip 2 (animated)",    "hellTrip2_animated", "hellTrip2_animated", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Circle of Hell Base",       "ExConDrugs_CircleHell_Base", "ExConDrugs_CircleHell_Base", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Devil's Tramping Ground",   "excon_devils_tramping_ground", "excon_devils_tramping_ground", 0, 0, 0, 0 },
    { DlcKind::ScreenLook, "Mission Lighting",          "MISSION_circHellDrugTrip_Opt", "MISSION_circHellDrugTrip_Opt", 0, 0, 0, 0 },

    // ---- Animation sets (searches the Animation Library; play them from an actor's Details panel) ----
    { DlcKind::AnimSet, "Demons",                "ig8_demons, 12 clips",             "dtchdt ig8_demons", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Demon Characters",      "ig8_demons@chr_demons, 9 clips",   "dtchdt chr_demons", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Metalheads: Garage",    "ig1_metalheads_garage, 28 clips",  "dtchdt ig1_metalheads_garage", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Metalheads: Van",       "ig2_metalheads_van, 14 clips",     "dtchdt ig2_metalheads_van", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Trip Intro 1",          "ig3_intro_01, 32 clips",           "dtchdt ig3_intro_01", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Trip Intro 2",          "ig4_intro_02, 32 clips with rs1",  "dtchdt ig4_intro_02", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Trip Failed",           "ig5_fail, 4 clips",                "dtchdt ig5_fail", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Trip Complete",         "ig6_complete, 8 clips",            "dtchdt ig6_complete", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Return From Hell",      "ig7_return, 30 clips",             "dtchdt ig7_return", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Intro (SRL)",           "ig11_srl_intro, 6 clips",          "dtchdt ig11_srl_intro", 0, 0, 0, 0 },
    { DlcKind::AnimSet, "Everything (175 clips)", "All 11 sets of the mission",      "dtchdt", 0, 0, 0, 0 },

    // ---- Props seen live at the set or the ritual site ----
    { DlcKind::Prop, "Fire Light",              "gi_proxy_fire, 37 seen live", "gi_proxy_fire", 0, 0, 0, 0 },
    { DlcKind::Prop, "Fire Light (Small)",      "gi_proxy_fire_small", "gi_proxy_fire_small", 0, 0, 0, 0 },
    { DlcKind::Prop, "Fire Light (Large)",      "gi_proxy_fire_large", "gi_proxy_fire_large", 0, 0, 0, 0 },
    { DlcKind::Prop, "Fire Light (With FX)",    "gi_proxy_fire_vfx", "gi_proxy_fire_vfx", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle 1",                "prop_am_candle_01a, seen live", "prop_am_candle_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle 4",                "prop_am_candle_04a, seen live", "prop_am_candle_04a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle 4 (B)",            "prop_am_candle_04b, seen live", "prop_am_candle_04b", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle 5",                "prop_am_candle_05a, seen live", "prop_am_candle_05a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle 6",                "prop_am_candle_06a, seen live", "prop_am_candle_06a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle 7",                "prop_am_candle_07a, seen live", "prop_am_candle_07a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Chickee Hut Part 13",     "prefab_am_chickee_part013, seen live", "prefab_am_chickee_part013", 0, 0, 0, 0 },
    { DlcKind::Prop, "Chickee Hut Part 15",     "prefab_am_chickee_part015, seen live", "prefab_am_chickee_part015", 0, 0, 0, 0 },
    { DlcKind::Prop, "Shipwreck Debris",        "prefab_am_shipwreck_debris_01, seen live", "prefab_am_shipwreck_debris_01", 0, 0, 0, 0 },
    { DlcKind::Prop, "Burnt Cushion",           "prop_am_rub_fire_damaged_cushion_02a, seen live", "prop_am_rub_fire_damaged_cushion_02a", 0, 0, 0, 0 },
    // ---- Hell set pieces: models with no name in the game data, caught in the set during the mission (2026-12-13).
    //      Sizes are width x depth x height from the model itself. Whether they place outside the mission is untested. ----
    { DlcKind::Prop, "Hell Set Piece 01 (16 m tall)",  "3.4 x 3.5 x 16.4 m, unnamed model",  "hash_08755F52", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 02 (15 m tall)",  "2.8 x 2.6 x 14.8 m, unnamed model",  "hash_945A525A", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 03 (9 m tall)",   "3.3 x 1.6 x 9.4 m, unnamed model",   "hash_16914E7D", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 04 (11 m tall)",  "4.6 x 5.1 x 10.6 m, unnamed model",  "hash_966F2331", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 05 (10 m tall)",  "5.9 x 5.9 x 10.2 m, unnamed model",  "hash_24C2EAE0", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 06 (21 m tall)",  "11.6 x 10.7 x 20.8 m, unnamed model", "hash_264D6D10", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 07 (16 m long)",  "16.1 x 2.9 x 1.3 m, unnamed model",  "hash_3B236B2F", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 08 (11 m long)",  "3.0 x 10.8 x 2.8 m, unnamed model",  "hash_53652625", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 09",              "5.1 x 6.4 x 2.3 m, unnamed model",   "hash_4CBA6598", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 10",              "5.0 x 4.1 x 3.4 m, unnamed model",   "hash_A8C4E935", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 11",              "4.5 x 3.8 x 2.0 m, unnamed model",   "hash_A2F63802", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 12",              "3.2 x 4.8 x 1.1 m, unnamed model",   "hash_E9F25AD5", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 13",              "3.0 x 2.8 x 2.1 m, unnamed model",   "hash_A295AE10", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 14",              "3.3 x 2.9 x 2.0 m, unnamed model",   "hash_638C2815", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 15",              "2.7 x 2.2 x 3.3 m, unnamed model",   "hash_5514E2F4", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 16",              "1.8 x 1.7 x 2.5 m, unnamed model",   "hash_F2431D52", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 17 (flat)",       "2.3 x 2.8 x 0.3 m, unnamed model",   "hash_AAA09504", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 18",              "1.4 x 3.5 x 0.8 m, unnamed model",   "hash_F31F4E1D", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 19 (small)",      "1.4 x 0.6 x 0.7 m, unnamed model",   "hash_2C0022E8", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 20 (small)",      "0.5 x 0.4 x 0.3 m, unnamed model",   "hash_D6DED544", 0, 0, 0, 0 },
    { DlcKind::Prop, "Hell Set Piece 21 (small)",      "0.4 x 0.3 x 0.3 m, unnamed model",   "hash_12AA973A", 0, 0, 0, 0 },
    // ---- Props listed for the drug trip / ritual theme in the game data ----
    { DlcKind::Prop, "Drug Trip Log",           "prop_am_excon_drugtrip_log_01a", "prop_am_excon_drugtrip_log_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Drug Trip Chair",         "prop_am_drugtripchair_01", "prop_am_drugtripchair_01", 0, 0, 0, 0 },
    { DlcKind::Prop, "Sacrificial Knife (Gold)", "prop_am_excon_gold_sacrificialknife_01a", "prop_am_excon_gold_sacrificialknife_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Ritual Candle Row",       "prop_am_candle_ritual_row_01a", "prop_am_candle_ritual_row_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Candle Holder",           "prop_am_excon_candle_holder_01a", "prop_am_excon_candle_holder_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle A",         "prop_am_candle_voodoo_01a", "prop_am_candle_voodoo_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle B",         "prop_am_candle_voodoo_01b", "prop_am_candle_voodoo_01b", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle C",         "prop_am_candle_voodoo_01c", "prop_am_candle_voodoo_01c", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle D",         "prop_am_candle_voodoo_01d", "prop_am_candle_voodoo_01d", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle E",         "prop_am_candle_voodoo_01e", "prop_am_candle_voodoo_01e", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle F",         "prop_am_candle_voodoo_01f", "prop_am_candle_voodoo_01f", 0, 0, 0, 0 },
    { DlcKind::Prop, "Voodoo Candle G",         "prop_am_candle_voodoo_01g", "prop_am_candle_voodoo_01g", 0, 0, 0, 0 },
    { DlcKind::Prop, "Coffin",                  "prop_am_excon_coffin_01a", "prop_am_excon_coffin_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Fake Grave",              "prop_am_excon_fakegrave_01a", "prop_am_excon_fakegrave_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Box Tomb",                "prop_am_boxtomb_01a", "prop_am_boxtomb_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Box Tomb 2",              "prop_am_boxtomb_02a", "prop_am_boxtomb_02a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Giant Skull",             "prop_am_excon_halloween_skull_xl_01a", "prop_am_excon_halloween_skull_xl_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Halloween Skull",         "prop_am_halloween_skull_01a", "prop_am_halloween_skull_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Human Skull (Male)",      "prefab_am_cs_skull_male_01", "prefab_am_cs_skull_male_01", 0, 0, 0, 0 },
    { DlcKind::Prop, "Human Skull (Female)",    "prefab_am_cs_skull_female_01", "prefab_am_cs_skull_female_01", 0, 0, 0, 0 },
    { DlcKind::Prop, "Skull Ornament",          "prop_am_orn_skull_01a", "prop_am_orn_skull_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Skull Ornament 2",        "prop_am_orn_skull_02a", "prop_am_orn_skull_02a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Deer Skull Trophy",       "prop_am_trophy_deer_skull_01a", "prop_am_trophy_deer_skull_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Satan's Spit Whiskey",    "prop_am_whiskey_satanspit_bottle_01a", "prop_am_whiskey_satanspit_bottle_01a", 0, 0, 0, 0 },
    { DlcKind::Prop, "Cult Sign",               "prop_am_sign_cellericacult_01a", "prop_am_sign_cellericacult_01a", 0, 0, 0, 0 },
};

inline constexpr DlcPack kDlcPacks[] = {
    { "Satanic Mission Stuff", "Circles of Hell drug trip: demons, fire, screen looks, animation sets, props and the hidden set",
      kSatanicItems, static_cast<int>(sizeof(kSatanicItems) / sizeof(kSatanicItems[0])) },
};
constexpr int kDlcPackCount = static_cast<int>(sizeof(kDlcPacks) / sizeof(kDlcPacks[0]));

} // namespace shades::data
