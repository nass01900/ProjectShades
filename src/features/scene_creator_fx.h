#pragma once

#include "state.h"
#include <string>
#include <vector>

namespace shades::features::scene_creator {

// Dynamic UI dropdown lists (protected by g_mutex)
extern std::vector<std::string> g_outlinerLabels;
extern std::vector<std::string> g_diskSceneLabels;
extern std::vector<std::string> g_actorSpeechLabels;
extern std::vector<std::string> g_actorScenarioLabels;
extern int                      g_actorScenCat;        // Actor Director scenario category (UI writes)
extern std::vector<std::string> g_actorScenCatLabels;  // guarded by g_mutex
extern std::vector<std::string> g_sceneVehPartLabels;
extern std::vector<std::string> g_sceneVehLookLabels;

// Static option lists for Scene Creator UI
const std::vector<const char*>& scenarioLabels();
const std::vector<const char*>& placeKindLabels();
const std::vector<const char*>& actorFactionLabels();
const std::vector<const char*>& actorRoleLabels();
const std::vector<const char*>& camBookmarkLabels();
const std::vector<std::string>& envPresetLabels();
// Scene FX volumes (BETA): preset lists for fxType 1 = Point Light, 2 = Fog Volume
int fxPresetCount(int fxType);
const char* fxPresetLabel(int fxType, int idx);
// Sound zones: play this preset now, as if the view had just entered a zone that uses it (Details panel "Play").
void soundAudition(int preset);

// Initializes default dropdown entries and scans ShadesScenes\ directory
void initDefaults();

// Bumped every time the Details fields are reloaded from the selected item (new selection, delete, undo...).
// The tick write-back copies every Details field to the UI state when this changed during the tick.
unsigned uiResyncSerial();

// Runs every script tick
void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped playerPed, shvi::Vehicle veh, shvi::Vec3 pPos, float pHeading);

// Handles Scene Creator ActionIds; returns true if handled.
bool handleAction(ActionId act, ShadesState& s, shvi::Ped playerPed, shvi::Vehicle veh, shvi::Vec3 pPos, float pHeading);

// Cleanly stops studio cam, clears focus, and removes active scene FX on unload.
void shutdown();

} // namespace shades::features::scene_creator
