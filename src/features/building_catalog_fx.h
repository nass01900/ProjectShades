#pragma once

// Buildings for the Scene Studio Content Drawer ("Buildings" folder).
//
// GTA VI has no list of building names anywhere we can read: map archetypes are stored by hash in levels.rpf,
// rage.tools' objects.json only covers the 26,531 props, and the vi-data dumps have no map archetypes. So the
// catalog is built from the game itself: every map building the game places is an entity in its Building pool
// (pool ptr at image+0xA9EC938, 0xE0 per entity, found from the "Building" pool config hash 0x5411E15C). Reading
// that pool gives each building's model (64-bit key + 32-bit hash), its size box, where it stands and its draw
// distance. Buildings found are kept in scripts\ShadesData\buildings_found.tsv, so the list grows as you explore;
// "Survey" moves the streaming focus over the map to find the rest without moving you.
//
// How map buildings are made, and what the catalog copies from that:
//   - One building is usually several models placed on the same spot (shell, details, glass, decals). Pieces that
//     share the main model's spot and heading are stored as its parts and spawned with it, attached to it.
//   - Far away the game draws a cheap LOD model instead. A LOD sits on the same spot with almost the same size box
//     and a much longer draw distance; those are marked "Far LOD copy" and hidden from the building categories.
//   - Map buildings never move: spawned copies are frozen and get a long draw distance (they have no LOD parent).
// Layout verified against game_scarlett_master 1.0.2.1 by disassembly; disables itself on any other build.

#include "state.h"

#include <cstdint>
#include <string>
#include <vector>

namespace shades::features::buildings {

struct Part {
    uint64_t key64 = 0;
    uint32_t hash32 = 0;
    float    dx = 0.0f, dy = 0.0f, dz = 0.0f;   // offset in the main model's frame (m)
    float    dHeading = 0.0f;                   // degrees, relative to the main model
};

struct PlaceInfo {
    uint64_t          key64 = 0;
    uint32_t          hash32 = 0;
    std::string       label;
    float             minZ = 0.0f, maxZ = 0.0f;
    float             radius = 5.0f;            // half of the footprint diagonal (m)
    int               lodDist = 300;            // draw distance for the spawned copy
    shvi::Vec3        origPos{};                // where the game placed it
    float             origHeading = 0.0f;       // degrees
    bool              hereNow = false;          // seen in the latest scan around you
    std::vector<Part> parts;
};

// UI lists for the Content Drawer, rebuilt on the script thread and swapped under g_mutex.
extern std::vector<std::string> g_labels;
extern std::vector<std::string> g_subLabels;
extern std::vector<uint8_t>     g_hereNow;      // 1 = this building is around you right now
extern std::string              g_statusText;   // one line for the drawer (g_mutex)
extern bool                     g_uiSurveyActive; // a survey is running (g_mutex)

const std::vector<std::string>& categoryLabels();

// Every script tick (from scene_creator::tick): passive scans, survey steps, label rebuilds, saving.
void tick(ShadesState& s, shvi::Ped player, shvi::Vec3 pPos, bool studioOpen);

// Picked tile -> what to spawn. False if the index is stale.
bool getSelected(int uiIdx, PlaceInfo& out);

// Building lookup by 32-bit model hash (scene files store only that). lodDist may be null.
bool findByHash(uint32_t hash32, uint64_t& key64, int* lodDist);

// True when the game has this model registered right now (its map area is loaded), so it can be spawned.
bool isModelLoaded(uint64_t key64);

// Survey: sweeps the streaming focus across land (wholeMap) or a 2 km circle around center, scanning at each stop.
// freezePlayer: hold the player still meanwhile (the ground under them unloads); false when the Studio camera owns them.
bool startSurvey(bool wholeMap, shvi::Vec3 center, bool freezePlayer);
void stopSurvey(const char* why);
bool surveyActive();
// While true the survey owns SET_FOCUS_POS_AND_VEL; the studio camera must not set focus.
bool surveyOwnsFocus();
// Where a running survey has the streaming focus right now (false when no survey runs; `out` is then untouched).
bool surveyFocus(shvi::Vec3& out);

void requestScan();
int  buildingCount();

// Saves the catalog and releases the streaming focus (unload / panic).
void shutdown();

} // namespace shades::features::buildings
