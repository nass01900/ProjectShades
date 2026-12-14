#pragma once
// Game sound bank catalog: scripts\ShadesData\sound_banks.bin.
// Every sound bank the game's audio metadata lists (type 0x31 objects of its game-object block), each with the
// hashes of its sounds. Read out of the running game once, off line. The game ships no sound names, so a sound
// is "Bank XXXXXXXX / YYYYYYYY" (bank hash / sound hash).
//
// Sound zone presets continue after the built-in table: preset = kSoundPresetCount + catalog sound index.
// A saved scene keeps the label, so soundPresetByLabel() finds the sound again if the catalog file changes.
#include <cstdint>
#include "data/dlc_packs.h"

namespace shades::data {

struct SoundBankRow { uint32_t hash, first, count; };

int          soundBankCount();                    // 0 when the catalog file is missing or damaged
SoundBankRow soundBank(int bank);                 // clamped
int          soundCatalogCount();                 // sounds of all banks
int          soundPresetTotal();                  // kSoundPresetCount + soundCatalogCount()
SoundPreset  soundPresetAt(int preset);           // any preset index, clamped
int          soundPresetBank(int preset);         // bank index of a catalog preset, -1 for a built-in one
int          soundPresetOf(int bank, int indexInBank);
int          soundPresetByLabel(const char* label);   // "... Bank XXXXXXXX / YYYYYYYY" -> preset, -1 when it is not one

} // namespace shades::data
