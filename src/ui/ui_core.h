#pragma once

// Shared immediate-mode UI core for the Scene Studio and the Sequencer (render thread only).
//
//   * Keyboard: ONE GetAsyncKeyState snapshot per frame (edges, auto-repeat, consumption). Every panel reads the
//     same edges, so a key can never be "eaten" by one poller's stale prev-state array, and a key a panel used
//     (consume) does not also trigger the workspace (Esc clearing a selection must not exit the Studio).
//     Keys are ignored while the game window is not the foreground window (alt-tab typing).
//   * Input layering: popups register their rect each frame (addBlocker); panels underneath ask pointerBlocked()
//     before reacting, so a click on a popup never reaches the button behind it.
//   * Top layer: overlayApi() records draw calls that flushOverlay() replays at the end of the frame, above all
//     panels (popups / menus / tooltips of a panel drawn early in the frame stay on top).
//   * DrawList: record a panel's frame and replay it later (the Sequencer shows its last good frame instead of
//     vanishing when its data lock is briefly held by the script thread).

#include "nod_renderer.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace shades::ui::core {

// ---------------------------------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------------------------------
// Call exactly once at the top of every UI frame (shades_ui onRenderFrame), before any panel reads keys or blockers.
void     beginFrame(const NodInput* in);
uint64_t frameNo();
double   nowSec();                      // QueryPerformanceCounter seconds (monotonic, sub-microsecond)

// ---------------------------------------------------------------------------------------------------------
// Keyboard
// ---------------------------------------------------------------------------------------------------------
namespace kb {
void setTestSource(bool (*fn)(int vk));   // off-game UI harness: key states come from fn instead of the keyboard
void inject(int vk, bool down);           // hold a key from another device (controller pointer); read at the next beginFrame
bool focused();                         // the game window is the foreground window
bool down(int vk);
bool pressed(int vk);                   // went down this frame and not consumed
bool repeat(int vk);                    // pressed, or held >= 0.42 s and auto-repeating (~28 Hz) this frame
bool released(int vk);
void consume(int vk);                   // pressed()/repeat() return false for the rest of this key press
bool consumedHold(int vk);              // this key's current (or just released) press was consumed by a panel
bool ctrl();
bool shift();
bool alt();

enum TypeResult : int { TR_None = 0, TR_Changed = 1, TR_Enter = 2, TR_Escape = 4, TR_Tab = 8 };
// Types into a NUL-terminated buffer at its end: printable ASCII through the user's keyboard layout,
// Backspace (auto-repeat), Ctrl+Backspace deletes a word, Ctrl+V pastes one line, Ctrl+A+Backspace / Delete clears.
// Every key it reads is consumed (Backspace in a field never reaches "Back"). Returns TypeResult flags.
int  typeInto(char* buf, size_t cap, bool lowercase = false);
// Marks every key used by text entry as consumed this frame (a focused field that did not type this frame
// still owns the keyboard).
void consumeTextKeys();
} // namespace kb

// ---------------------------------------------------------------------------------------------------------
// Input layering
// ---------------------------------------------------------------------------------------------------------
void addBlocker(float x, float y, float w, float h);
bool pointerBlocked(float mx, float my);    // inside a blocker registered this frame or last frame
bool anyBlocker();                          // any blocker registered this frame or last frame

// ---------------------------------------------------------------------------------------------------------
// Draw recording
// ---------------------------------------------------------------------------------------------------------
class DrawList {
public:
    void clear();
    bool empty() const { return m_cmds.empty(); }
    size_t size() const { return m_cmds.size(); }
    // A NodDrawApi that records into this list. With tee = true every call is also drawn on `real` right away.
    // measureText always asks `real`.
    NodDrawApi recorder(const NodDrawApi* real, bool tee);
    // Draws every recorded call on `d` (clip pushes are balanced afterwards).
    void replay(const NodDrawApi* d) const;
    void swap(DrawList& o) noexcept { m_cmds.swap(o.m_cmds); m_text.swap(o.m_text); }

    // internal
    struct Cmd {
        uint8_t   op = 0;
        float     f[6]{};
        NodColor  col{};
        NodSprite spr{};
        uint32_t  text = 0;
    };
    const NodDrawApi* m_real = nullptr;
    bool              m_tee = false;
    std::vector<Cmd>  m_cmds;
    std::vector<char> m_text;
};

// The deferred top layer. Draw popups through overlayApi(d) (the returned pointer stays valid for the frame);
// flushOverlay draws and clears it. Flushing twice is harmless.
const NodDrawApi* overlayApi(const NodDrawApi* real);
void              flushOverlay(const NodDrawApi* real);
void              discardOverlay();

} // namespace shades::ui::core
