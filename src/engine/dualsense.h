#pragma once

// Native PlayStation controller input (DualSense, DualSense Edge, DualShock 4) over raw HID, USB or Bluetooth.
// Read-only: it never sends output reports, so the game's own lightbar / haptics / adaptive triggers are untouched.
// One background reader thread (started on first use) keeps the latest report; readers never block on HID I/O.
// The only thing it may ask the controller is a calibration feature report over Bluetooth, which is what switches a
// controller that only sends the short report into the full one (sticks/buttons work either way; touchpad needs full).
//
// engine/gamepad.h folds this into every PadTracker (same XInput-style buttons), so all pad controls work with it.

#include <cstdint>

namespace shades::engine::dualsense {

enum Model : int { None = 0, DualSense = 1, DualSenseEdge = 2, DualShock4 = 3 };

struct State {
    bool     connected = false;
    int      model = None;
    bool     bluetooth = false;
    bool     fullReport = false;     // false = short Bluetooth report (no touchpad)
    uint8_t  lx = 128, ly = 128, rx = 128, ry = 128;   // 0..255, 128 = centre, Y down = 255
    uint8_t  l2 = 0, r2 = 0;
    uint8_t  hat = 8;                // 0 = N .. 7 = NW, 8 = released
    bool     cross = false, circle = false, square = false, triangle = false;
    bool     l1 = false, r1 = false, l3 = false, r3 = false;
    bool     create = false, options = false, ps = false, touchClick = false, mute = false;
    bool     touch[2] = { false, false };
    uint8_t  touchId[2] = { 0, 0 };
    uint16_t tx[2] = { 0, 0 }, ty[2] = { 0, 0 };
    uint16_t touchW = 1920, touchH = 1080;               // touchpad resolution (DS4: 1920 x 942)
    uint32_t reports = 0;                                // reports parsed since connect
};

// Latest state; false when no PlayStation controller is connected. Starts the reader on first call.
bool latest(State& out);
// "DualSense (USB)", "DualShock 4 (Bluetooth)", "none" ... (static string)
const char* describe();
// Script thread, at unload (not under the loader lock): stop the reader and wait for it.
void shutdown();
// DllMain: signal the reader to stop without waiting.
void emergencyStop();
// Off-game UI harness: latest() returns *s instead of the hardware (and never starts the reader). nullptr = hardware.
void setTestState(const State* s);

} // namespace shades::engine::dualsense
