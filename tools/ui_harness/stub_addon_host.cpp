// Harness only: stand-in for features/addon_host_fx.cpp when it is skipped (-Skip addon_host_fx), so the menu tree
// can still be built while that file is mid-edit. No addons are hosted in the harness.
#include "features/addon_host_fx.h"

namespace shades::features::addon_host {
uint32_t version() { return 0; }
void describe(std::vector<UiRow>&) {}
std::string infoText(int) { return {}; }
std::string statusText() { return "Addons: not loaded (UI harness)"; }
void tick(ShadesState&, HudSnapshot&) {}
bool handleAction(ActionId) { return false; }
void effectsOff() {}
void shutdown() {}
} // namespace shades::features::addon_host
