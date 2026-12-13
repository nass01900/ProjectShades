#pragma once

// Per-frame draw budget for ScriptHookVI's overlay renderer (render thread only).
//
// Found by disassembling ScriptHookVI.dll (2026-12-12): the overlay keeps ONE vertex buffer of 32768 vertices per
// frame for every plugin. Each quad costs 6 vertices and a quad that does not fit is skipped without any error:
//   fillRect / drawLine / drawIcon = 1 quad, strokeRect = 4 quads, drawText = 1 quad per byte in 0x21..0x7E
//   (spaces and non-ASCII bytes draw nothing).
// So whatever a busy frame draws LAST silently disappears - in the Studio that was the Details column, the
// dropdowns and the Delete confirm (invisible popups that still own the input = "the UI stops responding").
//
// begin() wraps the host API for one frame:
//   * draws that are fully outside the current clip rect or the screen cost nothing (culled),
//   * text running past the clip's right edge is cut to the glyphs that can show,
//   * normal panels may use (cap - host margin - top reserve); enterTopLayer() unlocks the reserve for popups,
//     the confirm modal, tooltips and the controller pointer, which are drawn last,
//   * end() logs a throttled UI-BUDGET line (with the heaviest panels) when anything was dropped.

#include "nod_renderer.h"

#include <cstdint>

namespace shades::ui::core::budget {

constexpr uint32_t kHostVerts  = 32768;   // ScriptHookVI overlay vertex buffer, per frame, all plugins together
constexpr uint32_t kHostMargin = 1536;    // left for ScriptHookVI's own drawing and other plugins
constexpr uint32_t kTopReserve = 6144;    // popups / modal / tooltips / pointer

// Wraps `host` for this frame and returns the API every panel should draw with. Call once per UI frame.
const NodDrawApi* begin(const NodDrawApi* host, float screenW, float screenH);
// From here on the frame may use the top reserve (call right before drawing popups / the modal / the overlay).
void enterTopLayer();
// Ends the frame: stats for the next frame + the throttled UI-BUDGET log line.
void end();

uint32_t used();                  // vertices sent to the host so far this frame
void     notePanel(const char* staticName, uint32_t verts);   // per-panel use (name must be a string literal)

// Last finished frame
uint32_t lastUsed();
uint32_t lastDropped();           // quads skipped by the budget (base + top)
bool     lastTopStarved();        // something in the top layer (popup / modal) did not fit
uint32_t lastCulled();            // draws skipped because they were invisible (no cost)
// Last frame's per-panel use (debug / harness): fills up to max entries, returns the count.
int      lastPanels(const char** names, uint32_t* verts, int max);

} // namespace shades::ui::core::budget
