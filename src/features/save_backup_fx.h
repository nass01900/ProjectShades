#pragma once

// Automatic save backups (Larp keeps exactly one version of each save, so one bad autosave used to mean the save
// was gone: 2026-12-12, an autosave written with a Random Build 2.0 car on it crashed every load).
//
// Every 30 s the save folder (<Larp>\data\<title>\saves\...\SARC00NN~*) is checked; a save that changed and has
// been quiet for a few seconds is copied whole to <Larp>\data\<title>\save_backups\auto\<clean|modded>\
// <save time>_<save name>. "modded" = written after a part from another vehicle went on a car this session.
// The two kinds are pruned separately and per save slot (newest 8 clean / 6 modded copies of each slot, then one
// copy per clock hour for 24 more hours), so neither a run of autosaves with an unhinged car on them nor the
// autosave slot itself can push out the copies of other saves. Files are only ever copied, never changed or deleted in `saves`.

namespace shades::features::savebackup {

// Script thread, every frame (cheap: does work once every 30 s).
void tick();
// A part from another vehicle was fitted: saves written from now on are filed under "modded".
void noteForeignPart();

} // namespace shades::features::savebackup
