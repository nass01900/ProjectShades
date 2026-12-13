#pragma once

// Addon host (2026-12-12): runs addons written for Kerosene's addon API 1.1 (third_party/kerosene_sdk/kerosene_addon.h,
// MIT) inside ShadesMenu. Each addon is its own DLL in scripts\ShadesAddons with its data in scripts\ShadesAddons\<id>\.
// First addon: Heavy Weight (github.com/sweetbellly/heavy-weight-kerosene, GPL-3.0), built unchanged from
// addons\heavy-weight by addons\build_addons.ps1. The addon's code stays in its DLL; nothing of it is in ShadesMenu.
//
// The addon's pages become folders under Addons. Its callbacks, tick and info texts run on the script thread
// (Kerosene's "UI fiber" promise); the menu only reads and writes the values kept here. A fault inside an addon
// (crash shield slot Addons) stops that addon for the session.
// Not yet checked in game: ADDON lines in ShadesScene.log.

#include "state.h"

#include <string>
#include <vector>

namespace shades::features::addon_host {

enum class UiKind { Header, Toggle, Float, Int, List, Action, Info, Folder };

// One row for the menu tree. Every pointer stays valid until the plugin unloads.
struct UiRow {
    UiKind kind = UiKind::Info;
    const char* label = "";
    const char* desc = "";
    const char* fmt = "%.2f";
    bool* b = nullptr;
    float* f = nullptr;
    int* i = nullptr;
    float fMin = 0, fMax = 1, fStep = 0.1f;
    int iMin = 0, iMax = 10, iStep = 1;
    std::vector<std::string>* options = nullptr;
    ActionId action = ActionId::None;
    const bool* hidden = nullptr;
    int infoId = -1;              // for infoText()
    std::vector<UiRow> children;  // Folder
};

// Menu side (call with g_mutex held).
uint32_t version();                    // changes when pages or rows were added: rebuild the tree
void describe(std::vector<UiRow>& out);
std::string infoText(int infoId);
std::string statusText();

// Script thread.
void tick(ShadesState& s, HudSnapshot& snap);
bool handleAction(ActionId act);
void effectsOff();   // Panic Reset
void shutdown();

} // namespace shades::features::addon_host
