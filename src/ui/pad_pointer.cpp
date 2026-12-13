// Controller pointer for the Scene Studio. See pad_pointer.h.

#include "ui/pad_pointer.h"
#include "ui/ui_core.h"
#include "engine/dualsense.h"
#include "engine/scene_log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>

namespace shades::ui::padptr {
namespace {

namespace G = shades::engine::gamepad;
namespace UC = shades::ui::core;

bool  g_active = false;
bool  g_owns = false;
float g_x = 0.0f, g_y = 0.0f;
float g_lastRealX = -1.0f, g_lastRealY = -1.0f;
bool  g_prevLmb = false;
bool  g_lmbDown = false;
// touchpad
bool     g_tPrev = false;
uint8_t  g_tPrevId = 0;
uint16_t g_tPrevX = 0, g_tPrevY = 0;
bool     g_twoPrev = false;
float    g_twoPrevY = 0.0f;
float    g_wheelAcc = 0.0f;
bool     g_padClickPrev = false;
bool     g_padClickRight = false;   // decided when the click goes down (two fingers = right)

void releaseInjected() {
    UC::kb::inject(VK_RBUTTON, false);
    UC::kb::inject(VK_ESCAPE, false);
}

void deactivate() {
    g_active = false;
    g_prevLmb = false;
    g_lmbDown = false;
    releaseInjected();
}

void activate(const NodInput& in) {
    if (g_active) return;
    g_active = true;
    // start where the real pointer is (or the centre if it never moved)
    g_x = (in.mouseX > 0.0f || in.mouseY > 0.0f) ? in.mouseX : in.screenW * 0.5f;
    g_y = (in.mouseX > 0.0f || in.mouseY > 0.0f) ? in.mouseY : in.screenH * 0.5f;
}

} // namespace

// One log line when a PlayStation controller appears, changes report mode or goes away (playtest check)
static void logController() {
    static int s_lastModel = -1;
    static bool s_lastBt = false, s_lastFull = false, s_lastConn = false;
    shades::engine::dualsense::State ps;
    const bool conn = shades::engine::dualsense::latest(ps);
    if (conn == s_lastConn && (!conn || (ps.model == s_lastModel && ps.bluetooth == s_lastBt && ps.fullReport == s_lastFull))) return;
    if (conn)
        shades::engine::scene_log::event("PAD", "%s connected natively (%s report%s)", shades::engine::dualsense::describe(),
                                         ps.fullReport ? "full" : "short", ps.fullReport ? ", touchpad on" : " - touchpad off until it switches");
    else if (s_lastConn)
        shades::engine::scene_log::event("PAD", "PlayStation controller gone (falling back to XInput)");
    s_lastConn = conn; s_lastModel = ps.model; s_lastBt = ps.bluetooth; s_lastFull = ps.fullReport;
}

void apply(NodInput& in, const G::PadState& pad, float dt, bool workspaceVisible, float sc) {
    g_owns = false;
    logController();
    if (!workspaceVisible) {
        if (g_active) deactivate();
        g_tPrev = g_twoPrev = false;
        g_lastRealX = g_lastRealY = -1.0f;
        return;
    }
    if (!std::isfinite(dt) || dt <= 0.0f) dt = 0.016f;
    dt = std::min(dt, 0.05f);
    const float W = std::max(1.0f, in.screenW), H = std::max(1.0f, in.screenH);

    // A real mouse move takes the pointer back
    if (g_lastRealX >= 0.0f && (std::fabs(in.mouseX - g_lastRealX) > 3.0f || std::fabs(in.mouseY - g_lastRealY) > 3.0f)) {
        if (g_active) deactivate();
    }
    g_lastRealX = in.mouseX; g_lastRealY = in.mouseY;

    if (pad.connected && (pad.pressed(G::kDpadUp) || pad.pressed(G::kDpadDown) || pad.pressed(G::kDpadLeft) || pad.pressed(G::kDpadRight))) {
        if (g_active) deactivate();   // D-pad = zone navigation
    }

    // Right stick
    if (pad.connected) {
        const float sx = pad.rx, sy = pad.ry;
        const float mag = std::sqrt(sx * sx + sy * sy);
        if (mag > 0.0f) {
            activate(in);
            const float precise = pad.lt > 0.30f ? 0.30f : 1.0f;
            const float speed = (260.0f + 1500.0f * mag * mag) * std::max(0.7f, sc) * precise;   // px / s at full tilt
            g_x += (sx / mag) * mag * speed * dt;
            g_y -= (sy / mag) * mag * speed * dt;
        }
    }

    // PlayStation touchpad
    shades::engine::dualsense::State ps;
    const bool hasTouch = shades::engine::dualsense::latest(ps) && ps.fullReport && ps.touchW > 0;
    if (hasTouch) {
        const bool one = ps.touch[0] && !ps.touch[1];
        const bool two = ps.touch[0] && ps.touch[1];
        if (one) {
            if (g_tPrev && ps.touchId[0] == g_tPrevId) {
                const float dx = static_cast<float>(static_cast<int>(ps.tx[0]) - static_cast<int>(g_tPrevX));
                const float dy = static_cast<float>(static_cast<int>(ps.ty[0]) - static_cast<int>(g_tPrevY));
                const float dist = std::sqrt(dx * dx + dy * dy);
                if (dist > 0.0f && dist < 600.0f) {   // ignore jumps (lift + touch elsewhere with the same id)
                    if (!g_active && dist > 2.0f) activate(in);
                    if (g_active) {
                        const float base = W * 0.85f / static_cast<float>(ps.touchW);   // one swipe across ~ most of the screen
                        const float accel = 1.0f + std::min(2.0f, dist / 28.0f);
                        g_x += dx * base * accel;
                        g_y += dy * base * accel;
                    }
                }
            }
            g_tPrev = true; g_tPrevId = ps.touchId[0]; g_tPrevX = ps.tx[0]; g_tPrevY = ps.ty[0];
        } else {
            g_tPrev = false;
        }
        if (two) {
            const float ay = 0.5f * (static_cast<float>(ps.ty[0]) + static_cast<float>(ps.ty[1]));
            if (g_twoPrev) {
                g_wheelAcc += -(ay - g_twoPrevY) / 70.0f;   // ~70 touch units per wheel notch, swipe up = scroll up
                if (std::fabs(g_wheelAcc) >= 1.0f) {
                    activate(in);
                    const float notches = std::trunc(g_wheelAcc);
                    in.mouseWheel += notches;
                    g_wheelAcc -= notches;
                }
            }
            g_twoPrev = true; g_twoPrevY = ay;
        } else {
            g_twoPrev = false;
            g_wheelAcc = 0.0f;
        }
        if (ps.touchClick && !g_padClickPrev) {
            activate(in);
            g_padClickRight = two;
        }
        g_padClickPrev = ps.touchClick;
    } else {
        g_tPrev = g_twoPrev = false;
        g_padClickPrev = false;
    }

    if (!g_active) { releaseInjected(); g_prevLmb = false; return; }

    g_x = std::clamp(g_x, 0.0f, W - 1.0f);
    g_y = std::clamp(g_y, 0.0f, H - 1.0f);
    const bool touchLeft = hasTouch && ps.touchClick && !g_padClickRight;
    const bool touchRight = hasTouch && ps.touchClick && g_padClickRight;
    const bool lmb = (pad.connected && pad.held(G::kBtnA)) || touchLeft;
    const bool rmb = (pad.connected && pad.held(G::kBtnX)) || touchRight;
    in.mouseX = g_x;
    in.mouseY = g_y;
    in.hasPointer = 1;
    in.mouseDown = lmb ? 1 : 0;
    in.mousePressed = (lmb && !g_prevLmb) ? 1 : 0;
    in.mouseReleased = (!lmb && g_prevLmb) ? 1 : 0;
    g_prevLmb = lmb;
    g_lmbDown = lmb;
    UC::kb::inject(VK_RBUTTON, rmb);
    UC::kb::inject(VK_ESCAPE, pad.connected && pad.held(G::kBtnB));
    in.navAccept = 0;   // Cross is the mouse button here, not "activate the focused widget"
    g_owns = true;
}

bool active() { return g_active; }
bool ownsFaceButtons() { return g_owns; }

void drawPointer(const NodDrawApi* d, float sc) {
    if (!g_active || !d) return;
    const NodDrawApi* od = UC::overlayApi(d);
    if (!od) return;
    sc = std::max(0.7f, sc);
    const float r0 = 8.0f * sc, r1 = 5.5f * sc;
    od->fillRect(od->user, g_x - r0, g_y - r0, 2.0f * r0, 2.0f * r0, NodColor{ 0.0f, 0.0f, 0.0f, 0.55f }, r0);
    od->fillRect(od->user, g_x - r1, g_y - r1, 2.0f * r1, 2.0f * r1,
                 g_lmbDown ? NodColor{ 0.24f, 0.62f, 1.0f, 1.0f } : NodColor{ 0.95f, 0.95f, 0.97f, 0.95f }, r1);
    od->fillRect(od->user, g_x - 1.5f * sc, g_y - 1.5f * sc, 3.0f * sc, 3.0f * sc, NodColor{ 0.05f, 0.05f, 0.06f, 1.0f }, 1.5f * sc);
}

} // namespace shades::ui::padptr
