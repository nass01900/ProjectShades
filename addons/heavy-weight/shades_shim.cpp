// ShadesMenu glue for building Heavy Weight against ScriptHookVI (not part of upstream Heavy Weight).
// ViceHook exports getGameBase; ScriptHookVI doesn't. The ShadesMenu addon host puts the game image's base in the
// SHADES_GAME_BASE environment variable (hex) before it loads an addon, and this hands it on.
#include <windows.h>
#include <cstdlib>

extern "C" void* shades_getGameBase() {
    char v[40] = {};
    if (GetEnvironmentVariableA("SHADES_GAME_BASE", v, sizeof v)) {
        if (const auto a = _strtoui64(v, nullptr, 16)) return reinterpret_cast<void*>(a);
    }
    return GetModuleHandleW(nullptr);
}
// heavy_weight.cpp calls it as a dllimport: this is the import slot it reads.
extern "C" void* (*__imp_getGameBase)() = shades_getGameBase;
