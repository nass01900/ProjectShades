#pragma once
#include <cstddef>

// Mission capture: records the sound, effect, screen-look and map-piece calls the game's own scripts make, so the
// assets of a mission can be listed. Off by default. While on, the handlers of the natives in
// data/capture_natives.h carry an inline hook that copies the arguments and passes the call through unchanged.
namespace shades::features::native_capture {

// Script thread, every tick. Hooks go in a few per tick after `want` turns on, and all come out when it turns off.
void tick(bool& want);

// "Off" / "Recording: 41 of 42 calls hooked, 1234 calls, 87 different".
void status(char* out, size_t outLen);

void shutdown();          // menu unload on the script thread
void emergencyUnhook();   // DLL detach

} // namespace shades::features::native_capture
