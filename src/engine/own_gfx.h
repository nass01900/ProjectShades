#pragma once

// ============================================================================
// Own D3D12 renderer for the Scene Studio (2026-12-13).
//
// Draws from ScriptHookVI's presentCallbackRegister callback on the game's real swap chain (after frame
// generation). The only thing taken from the game is the command queue the swap chain presents with, found
// with a short-lived ExecuteCommandLists vtable hook that is removed before the first draw. The earlier web UI
// prototype guessed the queue and crashed; this one drew in game for minutes on its first test.
//
// The UI thread records a draw list through a NodDrawApi (beginUi / endUi); the present callback draws the
// latest list. No vertex cap like ScriptHookVI's 32768: 262144 vertices, rounded rects and strokes cost one
// quad, text comes from its own font atlas (Segoe UI, mip-mapped).
//
// A fault, a device error or anything unexpected stops it for the rest of the session; uiReady() then stays
// false and the UI keeps drawing on ScriptHookVI's overlay. Log tag: OWNGFX (ShadesScene.log).
// ============================================================================

#include "nod_renderer.h"

namespace shades::engine::own_gfx {

void tick(int& mode);          // script thread, every tick: 0 = off, 1 = on. Set back to 0 after a fault
void shutdown();               // script thread, before unload
void emergencyStop();          // DllMain detach: no waits, no GPU calls
void status(char* buf, int len);

// ---- UI thread (ScriptHookVI's UI callback) ----
bool uiReady();                // true = a frame recorded now will be drawn
// Starts a frame and returns the API to draw it with. `host` is ScriptHookVI's API (icons still go there).
const NodDrawApi* beginUi(const NodDrawApi* host, float screenW, float screenH);
void endUi();                  // publishes the frame
void clearUi();                // this UI frame did not use the renderer: stop showing the last one

// ---- Thumbnails (UI thread, between beginUi and endUi). kind: 'V' vehicle, 'P' ped / animal, 'W' weapon, 'O' object ----
bool thumbsReady();            // this frame is recorded here and the picture index is loaded
bool hasThumb(char kind, uint32_t hash);
// Draws the asset's picture into a size x size box. 0 = no picture, 1 = drawn, 2 = still loading (nothing drawn).
int  drawThumb(char kind, uint32_t hash, float x, float y, float size, float alpha = 1.0f);

} // namespace shades::engine::own_gfx
