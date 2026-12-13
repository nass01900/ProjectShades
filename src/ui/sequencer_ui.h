#pragma once

// UE5-style Sequencer panel (BETA) for the Scene Studio bottom dock. Render thread only.

#include "state.h"
#include "nod_renderer.h"

#include <cstddef>

namespace shades::ui::seqpanel {

// Draws the full Sequencer dock inside the given rect and handles its mouse / keyboard input.
void render(const NodDrawApi* d, const NodInput* in, const HudSnapshot& hud,
            float x, float y, float w, float h, float sc, bool inputEnabled);

// Fullscreen cinematic preview. Returns true while active (the caller should draw nothing else).
bool renderCinema(const NodDrawApi* d, const NodInput* in, float sc);

// Fade-to-black / letterbox for the game view while a sequencer camera is live.
void renderViewOverlay(const NodDrawApi* d, const NodInput* in, bool menuVisible);

// Short status for the viewport strip, e.g. "> 0123 / 0300". Returns false if the sequence is empty.
bool statusLine(char* buf, size_t cap, bool& playing);

bool cinemaActive();
void togglePlay();
void onClose();

// True while the Sequencer is capturing typed text (track search or a text card). The Scene Studio should then
// ignore its own keyboard shortcuts (Backspace = Back, Ctrl+Z ...) like it does for its own search boxes.
bool wantsKeyboard();

// Controller: the Studio says each frame whether the Sequencer dock has the pad (its zone is focused).
// Then: D-pad Left/Right = frame step (L2/R2 shuttle), Up/Down = track, Cross = key, Square = play/pause,
// Triangle = select keys at the playhead (hold + D-pad = nudge), Circle = clear selection, Options = Curves,
// Create = cheat sheet, left stick = previous / next key + zoom. Cross / Square belong to the pointer while it is active.
void setPadFocus(bool focused);
// True for a frame or two after Circle was used inside the Sequencer (the Studio must not treat it as Back).
bool padBackUsed();

} // namespace shades::ui::seqpanel
