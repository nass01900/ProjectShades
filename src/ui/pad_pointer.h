#pragma once

// Controller pointer for the Scene Studio: the Studio and the Sequencer are mouse-driven (UE5-style tools), so on a
// controller a virtual mouse drives them.
//   - PlayStation touchpad (DualSense / DualShock 4, read natively): slide = move, click = left click (two fingers on
//     the pad while clicking = right click), two-finger swipe up / down = mouse wheel.
//   - Right stick (any controller, Xbox too): move. L2 held = precise (slow).
//   - While the pointer is active: Cross / A = left button (hold to drag), Square / X = right button,
//     Circle / B = Esc (closes popups / typing / selection, otherwise the Studio's own Back).
//   - Moving the real mouse or pressing the D-pad hands control back (D-pad = zone navigation as before).
// Render thread only. In the workspace only (the sticks fly the camera when the menu is closed).

#include "nod_renderer.h"
#include "engine/gamepad.h"

namespace shades::ui::padptr {

// Once per UI frame, before ui::core::beginFrame (key injections are read by its snapshot).
void apply(NodInput& in, const shades::engine::gamepad::PadState& pad, float dt, bool workspaceVisible, float sc);
bool active();                 // the controller is driving the mouse this frame
bool ownsFaceButtons();        // Cross / Square / Circle are mouse buttons / Esc this frame
void drawPointer(const NodDrawApi* d, float sc);   // call last (it draws on the overlay layer)

} // namespace shades::ui::padptr
