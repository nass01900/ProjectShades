#pragma once

// Terrain Sculpt (EXPERIMENTAL, menu: Scene Creator Studio > Terrain Sculpt): raises, lowers, flattens and smooths
// the real ground COLLISION of the map around the Scene Studio reticle (or the player). It edits the game's own
// static collision meshes (type 5 BVH bounds on map instances) in place:
//   - every piece is checked before any write: code bytes, header, triangle list, and the whole BVH tree (child
//     links, subtree sizes, each leaf box holds its triangles). A piece that fails any check is left alone and logged.
//   - BVH node boxes are only ever widened, and that happens before a vertex moves, so the tree always holds the
//     triangles (nothing can fall through while the edit lands).
//   - a vertex never leaves its piece's own box (the BVH and the broadphase are sized to it), so how far you can
//     dig or raise depends on the piece: about +-9 m on flat 1 km ground tiles, far more in hills, ~0.2 m on roads.
// The visible ground does NOT change (it is drawn from GPU geometry images), so the Studio overlay draws the edited
// collision as a wireframe. Edits are undoable, and re-applied when the area streams back in (Keep Edits).
// Background and RVAs: docs/terraform_research.md. Game build: game_scarlett_master 1.0.2.1 only (code check).

#include "state.h"

#include <cstdint>
#include <string>
#include <vector>

namespace shades::features::terrain_sculpt {

enum Tool : int { ToolRaise = 0, ToolLower, ToolFlatten, ToolSmooth, ToolCount };
enum Affects : int { AffectTiles = 0, AffectGround, AffectAll, AffectCount };

struct Brush {
    float x = 0, y = 0, z = 0;   // world position (z = flatten target)
    float radius = 30.0f;        // m
    float strength = 1.0f;       // m per stroke (raise / lower), max step for flatten / smooth
    float falloff = 1.0f;        // 0 = hard edge (full strength out to the rim), 1 = soft all the way from the centre
    int   tool = ToolRaise;
    int   affects = AffectGround;
};

// Brush weight at distance t = d / radius (0..1).
double brushWeight(double t, double falloff);

struct StrokeResult {
    bool        ok = false;      // at least one vertex moved
    int         pieces = 0;      // pieces edited
    int         verts = 0;       // vertices moved
    int         refused = 0;     // pieces under the brush that failed a check (left alone)
    int         clamped = 0;     // vertices stopped at their piece's limit
    int         inBrush = 0;     // eligible vertices inside the brush
    float       roomUp = 0, roomDown = 0;   // what the biggest piece under the brush still allows at its centre
    std::string msg;
};

// ---- Testable core (no natives). base = game image base. ----------------------------------------------------------
bool         codeCheck(uintptr_t base);
// appendToLast: the changes join the previous undo step (one mouse drag = one undo).
StrokeResult applyStroke(uintptr_t base, const Brush& b, bool appendToLast = false);
void         setStrokeLogging(bool on);         // off = applyStroke writes no per-stroke log line (painting)
// Mouse ray from the render view-projection (the layout math_utils::worldToScreenNorm reads). nx, ny = 0..1 screen.
bool         screenRay(const float vp[16], float nx, float ny, double origin[3], double dir[3]);
// Nearest hit of a ray on editable map collision (pieces chosen by `affects` like a stroke). Writes nothing.
bool         raycast(uintptr_t base, const double origin[3], const double dir[3], double maxDist, int affects, double hit[3]);
int          undoLast(uintptr_t base);          // vertices put back (-1 = nothing to undo)
int          resetAll(uintptr_t base);          // vertices put back; forgets every edit
int          maintain(uintptr_t base);          // re-applies edits to pieces that streamed back in; vertices written
StrokeResult checkHere(uintptr_t base, const Brush& b);   // verifies the pieces under the brush, writes nothing
int          editedVertexCount();
int          undoDepth();
void         forgetAll();                       // drops records without touching memory (tests / version mismatch)

struct Seg3 { float a[3], b[3]; float delta; };   // delta = mean height change of the two ends (m)
struct Dot3 { float p[3]; bool edited; float delta; };
// Collision wireframe around the brush (pieces chosen like a stroke would choose them).
void gatherOverlay(uintptr_t base, const Brush& b, std::vector<Seg3>& segs, std::vector<Dot3>& dots, size_t maxSegs = 900,
                   size_t maxDots = 400);

#ifndef SHVI_STATIC
bool        handleAction(ActionId act, ShadesState& s, shvi::Ped player, shvi::Vec3 pPos);
// Every tick (any mode): keeps edits on re-streamed pieces when s.terrainKeepEdits.
void        tick(ShadesState& s, shvi::Vec3 pPos);
// Scene Studio hooks (scene_creator_fx.cpp).
void        setBrushTarget(bool valid, const shvi::Vec3& p);
bool        studioKeys(ShadesState& s, bool padApply);   // true = sculpt mode owns E / pad X this tick
// Every Studio tick: mouse brush (s.terrainMouse*), painting, and the overlay / panel readouts in snap.terrainOverlay.
void        studioFrame(ShadesState& s, const float vp[16], bool vpValid, HudSnapshot& snap);
std::string statusLine();
#endif

} // namespace shades::features::terrain_sculpt
