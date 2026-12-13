// Off-game UI harness for the Scene Studio + Sequencer.
//
// Runs the REAL ShadesMenu UI code (shades::ui::onRenderFrame) against a GDI+ implementation of NodDrawApi and
// a scripted mouse / keyboard, then saves PNG screenshots. No game, no ScriptHookVI (see shvi_stubs.cpp).
//
//   ui_harness.exe <script.txt> <outDir>
//
// Script commands (one per line, # = comment):
//   size W H | dpi S | workspace | seqdemo | seltrack N | frames N | move X Y | click X Y | dclick X Y
//   rclick X Y | down X Y | up X Y | drag X0 Y0 X1 Y1 N | key NAME | ctrlkey NAME | shiftkey NAME | type TEXT
//   wheel X Y D | navback | shot NAME | print | studiocam 0/1 | menu 0/1
// Key names: ESC BACK DEL SPACE ENTER TAB LEFT RIGHT UP DOWN HOME END F1..F12, single letters / digits.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include "state.h"
#include "nod_renderer.h"
#include "ui/shades_ui.h"
#include "ui/ui_core.h"
#include "engine/scene_log.h"
#include "features/sequencer_fx.h"
#include "engine/dualsense.h"
#include "ui/draw_budget.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(lib, "gdiplus.lib")

using namespace Gdiplus;

// ============================================================================
// GDI+ canvas implementing NodDrawApi
// ============================================================================
struct Canvas {
    Bitmap*   bmp = nullptr;
    Graphics* g = nullptr;
    FontFamily* fam = nullptr;
    std::map<int, Font*> fonts;
    std::vector<RectF> clips;
    StringFormat* fmt = nullptr;
    int W = 1920, H = 1080;
    uint64_t calls = 0;
    int clipImbalance = 0;
    // ScriptHookVI's overlay (disassembly 2026-12-12): one 32768-vertex buffer per frame, 6 vertices per quad,
    // a quad that does not fit is silently skipped. fillRect / drawLine / drawIcon = 1 quad, strokeRect = 4,
    // drawText = 1 per byte in 0x21..0x7E (spaces and non-ASCII draw nothing). Emulated here so shots match the game.
    bool     budgetOn = true;
    uint32_t verts = 0;          // this frame
    uint32_t dropped = 0;        // quads skipped this frame
    uint64_t firstDropCall = 0;  // call index of the first skipped quad this frame (0 = none)
    uint32_t lastVerts = 0, lastDropped = 0, peakVerts = 0;
};
static Canvas g_cv;

static Color toColor(NodColor c) {
    auto b = [](float v) { return static_cast<BYTE>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return Color(b(c.a), b(c.r), b(c.g), b(c.b));
}
static std::wstring widen(const char* s) {
    if (!s) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    std::wstring w(n > 0 ? n - 1 : 0, L'\0');
    if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
    return w;
}
static Font* fontFor(float px) {
    const int key = static_cast<int>(std::lround(std::max(4.0f, px) * 10.0f));
    auto it = g_cv.fonts.find(key);
    if (it != g_cv.fonts.end()) return it->second;
    Font* f = new Font(g_cv.fam, key / 10.0f, FontStyleRegular, UnitPixel);
    g_cv.fonts[key] = f;
    return f;
}
static void roundPath(GraphicsPath& p, float x, float y, float w, float h, float r) {
    r = std::min(r, std::min(w, h) * 0.5f);
    if (r < 0.6f) { p.AddRectangle(RectF(x, y, w, h)); return; }
    const float d = r * 2.0f;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}
static bool bad(float v) { return !std::isfinite(v) || std::fabs(v) > 1e6f; }
static constexpr uint32_t kHostVerts = 32768;
// true = this many quads fit (consumed); false = the host would drop them
static bool takeQuads(uint32_t quads) {
    if (!g_cv.budgetOn) { g_cv.verts += quads * 6; return true; }
    if (g_cv.verts + quads * 6 > kHostVerts) {
        g_cv.dropped += quads;
        if (!g_cv.firstDropCall) g_cv.firstDropCall = g_cv.calls;
        return false;
    }
    g_cv.verts += quads * 6;
    return true;
}
static uint32_t glyphQuads(const char* t) {
    uint32_t n = 0;
    for (; t && *t; ++t) { const unsigned char c = static_cast<unsigned char>(*t); if (c > 0x20 && c <= 0x7E) ++n; }
    return n;
}

static void cFill(void*, float x, float y, float w, float h, NodColor c, float r) {
    ++g_cv.calls;
    if (bad(x) || bad(y) || bad(w) || bad(h) || w <= 0 || h <= 0) return;
    if (!takeQuads(1)) return;
    SolidBrush br(toColor(c));
    if (r > 0.6f) { GraphicsPath p; roundPath(p, x, y, w, h, r); g_cv.g->FillPath(&br, &p); }
    else g_cv.g->FillRectangle(&br, x, y, w, h);
}
static void cStroke(void*, float x, float y, float w, float h, NodColor c, float t, float r) {
    ++g_cv.calls;
    if (bad(x) || bad(y) || bad(w) || bad(h) || w <= 0 || h <= 0) return;
    if (!takeQuads(4)) return;
    Pen pen(toColor(c), std::max(0.5f, t));
    if (r > 0.6f) { GraphicsPath p; roundPath(p, x, y, w, h, r); g_cv.g->DrawPath(&pen, &p); }
    else g_cv.g->DrawRectangle(&pen, x, y, w, h);
}
static void cText(void*, float x, float y, float sz, NodColor c, const char* t) {
    ++g_cv.calls;
    if (!t || !*t || bad(x) || bad(y) || bad(sz)) return;
    if (!takeQuads(glyphQuads(t))) return;
    SolidBrush br(toColor(c));
    const std::wstring w = widen(t);
    g_cv.g->DrawString(w.c_str(), -1, fontFor(sz), PointF(x, y), g_cv.fmt, &br);
}
static float cMeasure(void*, float sz, const char* t) {
    if (!t || !*t || bad(sz)) return 0.0f;
    const std::wstring w = widen(t);
    RectF out;
    g_cv.g->MeasureString(w.c_str(), -1, fontFor(sz), PointF(0, 0), g_cv.fmt, &out);
    return out.Width;
}
static void applyClip() {
    if (g_cv.clips.empty()) g_cv.g->ResetClip();
    else g_cv.g->SetClip(g_cv.clips.back());
}
static void cPush(void*, float x, float y, float w, float h) {
    RectF r(x, y, std::max(0.0f, w), std::max(0.0f, h));
    if (!g_cv.clips.empty()) RectF::Intersect(r, r, g_cv.clips.back());
    g_cv.clips.push_back(r);
    applyClip();
}
static void cPop(void*) {
    if (g_cv.clips.empty()) { ++g_cv.clipImbalance; return; }
    g_cv.clips.pop_back();
    applyClip();
}
static void cIcon(void*, NodSprite, float x, float y, float sz, NodColor c) {
    ++g_cv.calls;
    if (!takeQuads(1)) return;
    SolidBrush br(toColor(c));
    g_cv.g->FillEllipse(&br, x, y, sz, sz);
}
static void cLine(void*, float x0, float y0, float x1, float y1, float t, NodColor c) {
    ++g_cv.calls;
    if (bad(x0) || bad(y0) || bad(x1) || bad(y1)) return;
    if (!takeQuads(1)) return;
    Pen pen(toColor(c), std::max(0.5f, t));
    g_cv.g->DrawLine(&pen, x0, y0, x1, y1);
}

static void canvasInit(int W, int H) {
    delete g_cv.g; delete g_cv.bmp;
    g_cv.W = W; g_cv.H = H;
    g_cv.bmp = new Bitmap(W, H, PixelFormat32bppARGB);
    g_cv.g = Graphics::FromImage(g_cv.bmp);
    g_cv.g->SetSmoothingMode(SmoothingModeAntiAlias);
    g_cv.g->SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    if (!g_cv.fam) g_cv.fam = new FontFamily(L"Segoe UI");
    if (!g_cv.fmt) {
        g_cv.fmt = StringFormat::GenericTypographic()->Clone();
        g_cv.fmt->SetFormatFlags(g_cv.fmt->GetFormatFlags() | StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);
    }
}

static void drawBackdrop() {
    // A fake "game frame": sky gradient + ground, so translucent panels read like in game
    LinearGradientBrush sky(PointF(0, 0), PointF(0, static_cast<float>(g_cv.H) * 0.6f), Color(255, 120, 160, 200), Color(255, 210, 190, 160));
    g_cv.g->ResetClip();
    g_cv.g->FillRectangle(&sky, 0, 0, g_cv.W, g_cv.H);
    SolidBrush ground(Color(255, 70, 80, 60));
    g_cv.g->FillRectangle(&ground, 0.0f, g_cv.H * 0.6f, static_cast<float>(g_cv.W), g_cv.H * 0.4f);
}

static int pngClsid(CLSID* clsid) {
    UINT num = 0, size = 0;
    GetImageEncodersSize(&num, &size);
    if (size == 0) return -1;
    std::vector<BYTE> buf(size);
    auto* info = reinterpret_cast<ImageCodecInfo*>(buf.data());
    GetImageEncoders(num, size, info);
    for (UINT i = 0; i < num; ++i) if (wcscmp(info[i].MimeType, L"image/png") == 0) { *clsid = info[i].Clsid; return 0; }
    return -1;
}

// ============================================================================
// Scripted input
// ============================================================================
static bool g_keys[256]{};
static bool testKey(int vk) { return vk > 0 && vk < 256 && g_keys[vk]; }

static NodInput g_in{};
static float g_dpi = 1.0f;
static int   g_faults = 0;
static uint64_t g_frames = 0;

static int vkFromName(const std::string& n) {
    if (n == "ESC") return VK_ESCAPE;     if (n == "BACK") return VK_BACK;  if (n == "DEL") return VK_DELETE;
    if (n == "SPACE") return VK_SPACE;    if (n == "ENTER") return VK_RETURN; if (n == "TAB") return VK_TAB;
    if (n == "LEFT") return VK_LEFT;      if (n == "RIGHT") return VK_RIGHT; if (n == "UP") return VK_UP; if (n == "DOWN") return VK_DOWN;
    if (n == "HOME") return VK_HOME;      if (n == "END") return VK_END;
    if (n.size() >= 2 && n[0] == 'F' && std::isdigit(static_cast<unsigned char>(n[1]))) return VK_F1 + std::atoi(n.c_str() + 1) - 1;
    if (n.size() == 1) return std::toupper(static_cast<unsigned char>(n[0]));
    return 0;
}

static bool sehFrame(NodDrawApi* api, NodInput* in, unsigned long* code) {
    __try {
        shades::ui::onRenderFrame(api, in, nullptr);
        return true;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

extern "C" int g_harnessFakeVP;
static bool g_seqTick = false;
static bool sehSeqTick() {
    __try {
        shades::sequencer::TickCtx ctx;
        ctx.dt = 1.0f / 60.0f;
        ctx.menuOpen = shades::g_menuOpen.load();
        ctx.studioCam = true;
        ctx.enabled = true;
        shades::sequencer::tick(ctx);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static NodDrawApi g_api{};
static void frame() {
    if (g_seqTick && !sehSeqTick()) { ++g_faults; std::printf("  !! SEQUENCER TICK FAULT at frame %llu\n", static_cast<unsigned long long>(g_frames)); }
    drawBackdrop();
    g_cv.clips.clear();
    g_cv.verts = 0; g_cv.dropped = 0; g_cv.firstDropCall = 0;
    g_in.screenW = static_cast<float>(g_cv.W);
    g_in.screenH = static_cast<float>(g_cv.H);
    g_in.dt = 1.0f / 60.0f;
    g_in.dpiScale = g_dpi;
    g_in.hasPointer = 1;
    unsigned long code = 0;
    if (!sehFrame(&g_api, &g_in, &code)) {
        ++g_faults;
        std::printf("  !! FRAME FAULT 0x%08lX at frame %llu\n", code, static_cast<unsigned long long>(g_frames));
    }
    if (!g_cv.clips.empty()) { std::printf("  !! clip stack left %zu pushed at frame %llu\n", g_cv.clips.size(), static_cast<unsigned long long>(g_frames)); }
    g_cv.lastVerts = g_cv.verts; g_cv.lastDropped = g_cv.dropped;
    if (g_cv.verts > g_cv.peakVerts) g_cv.peakVerts = g_cv.verts;
    ++g_frames;
    // one-shot input
    g_in.mousePressed = 0;
    g_in.mouseReleased = 0;
    g_in.mouseWheel = 0.0f;
    g_in.navBack = g_in.navAccept = g_in.navUp = g_in.navDown = g_in.navLeft = g_in.navRight = 0;
    g_in.tabNext = g_in.tabPrev = g_in.toggleMenu = 0;
}

static void frames(int n) { for (int i = 0; i < n; ++i) frame(); }

// ---- Fake DualSense (the real reader never starts in the harness) ----
static shades::engine::dualsense::State g_ds;
static bool* dsButton(const std::string& n) {
    if (n == "cross") return &g_ds.cross;       if (n == "circle") return &g_ds.circle;
    if (n == "square") return &g_ds.square;     if (n == "triangle") return &g_ds.triangle;
    if (n == "l1") return &g_ds.l1;             if (n == "r1") return &g_ds.r1;
    if (n == "l3") return &g_ds.l3;             if (n == "r3") return &g_ds.r3;
    if (n == "options") return &g_ds.options;   if (n == "create") return &g_ds.create;
    if (n == "ps") return &g_ds.ps;             if (n == "tpclick") return &g_ds.touchClick;
    return nullptr;
}
static uint8_t dsHat(const std::string& n) {
    if (n == "up") return 0; if (n == "right") return 2; if (n == "down") return 4; if (n == "left") return 6; return 8;
}
static void padCmd(std::istringstream& ss, const std::string& cmd) {
    if (cmd == "padon") { g_ds = {}; g_ds.connected = true; g_ds.model = 1; g_ds.fullReport = true; return; }
    if (cmd == "padoff") { g_ds.connected = false; return; }
    if (cmd == "pad") {            // pad NAME [frames held]  (D-pad: up/down/left/right)
        std::string n; int held = 1; ss >> n >> held;
        if (bool* b = dsButton(n)) { *b = true; frames(std::max(1, held)); *b = false; frame(); return; }
        const uint8_t h = dsHat(n);
        if (h != 8) { g_ds.hat = h; frames(std::max(1, held)); g_ds.hat = 8; frame(); return; }
        std::printf("  unknown pad button %s\n", n.c_str());
        return;
    }
    if (cmd == "padhold") { std::string n; int v = 0; ss >> n >> v; if (bool* b = dsButton(n)) *b = v != 0; else g_ds.hat = v ? dsHat(n) : 8; return; }
    if (cmd == "stick") {          // stick l|r X Y FRAMES   (X, Y in -1..1, Y up = +1)
        std::string w; float sx = 0, sy = 0; int n = 1; ss >> w >> sx >> sy >> n;
        auto enc = [](float v, bool inv) { const float c = std::clamp(inv ? -v : v, -1.0f, 1.0f); return static_cast<uint8_t>(std::clamp(128.0f + c * 127.0f, 0.0f, 255.0f)); };
        uint8_t& ax = (w == "l") ? g_ds.lx : g_ds.rx;
        uint8_t& ay = (w == "l") ? g_ds.ly : g_ds.ry;
        ax = enc(sx, false); ay = enc(sy, true);
        frames(std::max(1, n));
        ax = 128; ay = 128; frame();
        return;
    }
    if (cmd == "trig") { std::string w; float v = 0; int n = 1; ss >> w >> v >> n; uint8_t& t = (w == "l") ? g_ds.l2 : g_ds.r2;
        t = static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f); frames(std::max(1, n)); t = 0; frame(); return; }
    if (cmd == "swipe") {          // swipe X0 Y0 X1 Y1 FRAMES  (touchpad units 1920 x 1080, one finger)
        float x0, y0, x1, y1; int n = 10; ss >> x0 >> y0 >> x1 >> y1 >> n;
        g_ds.touch[0] = true; g_ds.touchId[0] = static_cast<uint8_t>((g_ds.touchId[0] + 1) & 0x7F);
        for (int i = 0; i <= n; ++i) {
            g_ds.tx[0] = static_cast<uint16_t>(x0 + (x1 - x0) * i / n); g_ds.ty[0] = static_cast<uint16_t>(y0 + (y1 - y0) * i / n);
            frame();
        }
        g_ds.touch[0] = false; frame();
        return;
    }
}

static void moveTo(float x, float y) { g_in.mouseX = x; g_in.mouseY = y; }
static void press() { g_in.mouseDown = 1; g_in.mousePressed = 1; }
static void release() { g_in.mouseDown = 0; g_in.mouseReleased = 1; }

static void tapKey(int vk, int mod = 0) {
    if (mod) g_keys[mod] = true;
    if (mod) frame();
    g_keys[vk] = true;
    if (vk == VK_ESCAPE || vk == VK_BACK) g_in.navBack = 1;
    if (vk == VK_RETURN) g_in.navAccept = 1;
    if (vk == VK_TAB) g_in.tabNext = 1;
    frame();
    g_keys[vk] = false;
    frame();
    if (mod) { g_keys[mod] = false; frame(); }
}

// Random input soak: clicks, drags, right-clicks, wheel, keys (with modifiers) all over the screen.
// Reopens the workspace (and sometimes the Sequencer) whenever a key closed it.
static uint32_t g_rng = 12345u;
static uint32_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
static float rndf(float a, float b) { return a + (b - a) * static_cast<float>(rnd() % 100000u) / 100000.0f; }
static void fuzz(int n, bool seqBias) {
    static const int kKeys[] = { VK_ESCAPE, VK_BACK, VK_DELETE, VK_SPACE, VK_RETURN, VK_TAB, VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN,
                                 VK_HOME, VK_END, 'Z', 'Y', 'C', 'V', 'D', 'K', 'F', 'A', 'S', 'X', 'G', 'R', '1', '5', VK_OEM_COMMA, VK_OEM_PERIOD };
    int reopened = 0;
    for (int i = 0; i < n; ++i) {
        {
            std::lock_guard<std::recursive_mutex> lk(shades::g_mutex);
            if (!shades::g_state.sceneWorkspaceOpen || !shades::g_menuOpen.load()) { shades::g_menuOpen.store(true); shades::g_state.sceneWorkspaceOpen = true; ++reopened; }
        }
        const float W = static_cast<float>(g_cv.W), H = static_cast<float>(g_cv.H);
        // seqBias: most of the pointer activity lands on the bottom dock
        auto px = [&]() { return rndf(0, W); };
        auto py = [&]() { return (seqBias && (rnd() % 4u) != 0u) ? rndf(H * 0.62f, H) : rndf(0, H); };
        const uint32_t op = rnd() % 100u;
        if (op < 30) { moveTo(px(), py()); frame(); }
        else if (op < 55) { moveTo(px(), py()); frame(); press(); frame(); release(); frame(); }
        else if (op < 62) {   // drag
            const float x0 = px(), y0 = py(), x1 = px(), y1 = py();
            moveTo(x0, y0); frame(); press(); frame();
            const int st = 2 + static_cast<int>(rnd() % 8u);
            for (int k = 1; k <= st; ++k) { moveTo(x0 + (x1 - x0) * k / st, y0 + (y1 - y0) * k / st); frame(); }
            release(); frame();
        }
        else if (op < 70) { moveTo(px(), py()); frame(); g_keys[VK_RBUTTON] = true; frame(); g_keys[VK_RBUTTON] = false; frame(); }
        else if (op < 76) { moveTo(px(), py()); g_in.mouseWheel = (rnd() & 1u) ? 1.0f : -1.0f; frame(); }
        else if (op < 79) { moveTo(px(), py()); frame(); press(); frame(); release(); frame(); press(); frame(); release(); frame(); }   // double-click
        else if (op < 95) {
            const int vk = kKeys[rnd() % (sizeof(kKeys) / sizeof(kKeys[0]))];
            const uint32_t m = rnd() % 6u;
            tapKey(vk, m == 0 ? VK_CONTROL : (m == 1 ? VK_SHIFT : 0));
        }
        else if (op < 97) { g_keys[VK_MBUTTON] = true; moveTo(px(), py()); frame(); moveTo(px(), py()); frame(); g_keys[VK_MBUTTON] = false; frame(); }
        else { frames(3); }
        if (seqBias && (i % 400) == 0) {   // keep the Sequencer dock open most of the time
            std::lock_guard<std::recursive_mutex> lk(shades::g_mutex);
            if (shades::g_state.sceneWorkspaceOpen) { moveTo(156, H - 11); frame(); press(); frame(); release(); frame(); }
        }
    }
    // let any held state settle
    for (int k = 0; k < 256; ++k) g_keys[k] = false;
    g_in.mouseDown = 0;
    frames(4);
    if (n > 1) std::printf("  fuzz %d ops done (workspace reopened %d times)\n", n, reopened);
}

// Controller soak: random buttons / D-pad / sticks / triggers / touchpad (1-2 fingers, clicks) mixed with mouse fuzz.
static void padFuzz(int n) {
    g_ds = {}; g_ds.connected = true; g_ds.model = 1; g_ds.fullReport = true; g_ds.hat = 8;
    g_ds.lx = g_ds.ly = g_ds.rx = g_ds.ry = 128;
    bool* btns[] = { &g_ds.cross, &g_ds.circle, &g_ds.square, &g_ds.triangle, &g_ds.l1, &g_ds.r1, &g_ds.l3, &g_ds.r3,
                     &g_ds.options, &g_ds.create, &g_ds.touchClick };
    const int nb = static_cast<int>(sizeof(btns) / sizeof(btns[0]));
    for (int i = 0; i < n; ++i) {
        const uint32_t op = rnd() % 100u;
        if (op < 30) { bool* b = btns[rnd() % nb]; *b = !*b; }                       // toggle a button (holds until toggled back)
        else if (op < 45) g_ds.hat = static_cast<uint8_t>(rnd() % 9u);              // D-pad incl. diagonals / release
        else if (op < 58) { uint8_t* a[] = { &g_ds.lx, &g_ds.ly, &g_ds.rx, &g_ds.ry }; *a[rnd() % 4u] = static_cast<uint8_t>((rnd() % 3u) == 0 ? 128u : rnd() % 256u); }
        else if (op < 66) { (rnd() & 1u ? g_ds.l2 : g_ds.r2) = static_cast<uint8_t>((rnd() % 3u) == 0 ? 0u : rnd() % 256u); }
        else if (op < 82) {                                                           // touch: 0, 1 or 2 fingers, random walk
            const uint32_t f = rnd() % 3u;
            g_ds.touch[0] = f >= 1; g_ds.touch[1] = f >= 2;
            for (int t = 0; t < 2; ++t) {
                if ((rnd() % 8u) == 0) g_ds.touchId[t] = static_cast<uint8_t>(rnd() & 0x7Fu);
                g_ds.tx[t] = static_cast<uint16_t>(std::clamp(static_cast<int>(g_ds.tx[t]) + static_cast<int>(rnd() % 161u) - 80, 0, 1919));
                g_ds.ty[t] = static_cast<uint16_t>(std::clamp(static_cast<int>(g_ds.ty[t]) + static_cast<int>(rnd() % 161u) - 80, 0, 1079));
            }
        }
        else if (op < 86) g_ds.connected = !g_ds.connected || (rnd() % 4u) != 0;     // brief disconnects
        else if (op < 96) { fuzz(1, true); continue; }                                // mouse / keyboard noise (also reopens)
        else { for (bool* b : btns) *b = false; g_ds.hat = 8; g_ds.l2 = g_ds.r2 = 0; g_ds.lx = g_ds.ly = g_ds.rx = g_ds.ry = 128; }
        frames(1 + static_cast<int>(rnd() % 3u));
        {
            std::lock_guard<std::recursive_mutex> lk(shades::g_mutex);
            if (!shades::g_state.sceneWorkspaceOpen || !shades::g_menuOpen.load()) { shades::g_menuOpen.store(true); shades::g_state.sceneWorkspaceOpen = true; }
        }
    }
    g_ds = {}; g_ds.connected = false; g_ds.hat = 8;
    frames(4);
    std::printf("  padfuzz %d ops done\n", n);
}

static void seqDemo() {
    namespace SQ = shades::sequencer;
    SQ::Guard g(100000);
    if (!g) { std::printf("  seqdemo: no lock\n"); return; }
    auto& q = SQ::seq();
    q.tracks.clear();
    q.fps = 30; q.startFrame = 0; q.endFrame = 300;
    if (SQ::Track* t = SQ::addTrack(SQ::TrackType::Camera, "Shot Cam A")) {
        const float xs[] = { -10.0f, 0.0f, 15.0f, 22.0f }, zs[] = { 5.0f, 8.0f, 6.0f, 12.0f }, yaws[] = { 0.0f, 35.0f, 80.0f, 140.0f };
        const int fr[] = { 0, 90, 180, 280 };
        for (int i = 0; i < 4; ++i) {
            SQ::setKey(t->ch[0], fr[i], xs[i], SQ::Interp::Cubic);
            SQ::setKey(t->ch[1], fr[i], 30.0f + i * 4.0f, SQ::Interp::Cubic);
            SQ::setKey(t->ch[2], fr[i], zs[i], SQ::Interp::Cubic);
            SQ::setKey(t->ch[5], fr[i], yaws[i], SQ::Interp::EaseInOut);
            SQ::setKey(t->ch[6], fr[i], 50.0f - i * 5.0f, SQ::Interp::Linear);
        }
    }
    SQ::addTrack(SQ::TrackType::CameraCuts, "Camera Cuts");
    if (SQ::Track* t = SQ::addTrack(SQ::TrackType::Fade, "Fade")) {
        SQ::setKey(t->ch[0], 0, 1.0f, SQ::Interp::Linear);
        SQ::setKey(t->ch[0], 30, 0.0f, SQ::Interp::Linear);
        SQ::setKey(t->ch[0], 260, 0.0f, SQ::Interp::Linear);
        SQ::setKey(t->ch[0], 300, 1.0f, SQ::Interp::Linear);
    }
    if (SQ::Track* t = SQ::addTrack(SQ::TrackType::TimeOfDay, "Time of Day")) {
        SQ::setKey(t->ch[0], 0, 18.0f, SQ::Interp::Cubic);
        SQ::setKey(t->ch[0], 300, 21.5f, SQ::Interp::Cubic);
    }
    if (SQ::Track* t = SQ::addTrack(SQ::TrackType::Text, "Subtitles")) {
        SQ::Section s; s.start = 40; s.end = 120; s.text = "Vice City, 1986."; t->sections.push_back(s);
        SQ::Section s2; s2.start = 150; s2.end = 230; s2.text = "Lucia had one rule."; s2.style = 1; t->sections.push_back(s2);
    }
    if (SQ::Track* t = SQ::addTrack(SQ::TrackType::Event, "Events")) {
        SQ::EventKey e; e.frame = 120; e.type = 0; t->events.push_back(e);
    }
    SQ::markDirty();
    if (!q.tracks.empty()) SQ::transport().selTrackId = q.tracks.front().id;
    std::printf("  seqdemo: %zu tracks\n", q.tracks.size());
}

// Fake scene content in the HUD snapshot (the script tick never runs here, so nothing overwrites it)
static void fakeScene(int sel) {
    std::lock_guard<std::recursive_mutex> lk(shades::g_mutex);
    auto& h = shades::g_hud;
    static const char* kLabels[] = { "Lucia (Hero)", "Getaway Cheetah", "Bodyguard 1", "Bodyguard 2", "Alligator", "Palm Tree 03",
                                     "Fire Barrel", "Police Cruiser", "Jason", "Dock Crane Light" };
    static const int kKinds[] = { 1, 0, 1, 1, 2, 3, 4, 0, 1, 3 };
    static const char* kRoles[] = { "Hero", "", "Guard", "Guard", "", "", "", "Cop", "Ally", "" };
    h.sceneOutliner.clear();
    for (int i = 0; i < 10; ++i) {
        shades::SceneOutlinerRow r;
        r.uid = i + 1; r.realItemIdx = i; r.kind = kKinds[i];
        r.parentUid = (i == 3) ? 3 : (i == 9 ? 8 : 0);
        r.frozen = (i % 3) != 0; r.invincible = (i == 0); r.dist = 4.0f + 3.5f * i;
        std::snprintf(r.label, sizeof(r.label), "%s", kLabels[i]);
        std::snprintf(r.roleTag, sizeof(r.roleTag), "%s", kRoles[i]);
        h.sceneOutliner.push_back(r);
    }
    h.sceneActorCount = 10; h.sceneVehCount = 2; h.scenePropCount = 2; h.sceneFxCount = 1;
    if (sel >= 0 && sel < 10) {
        h.sceneSelKind = kKinds[sel];
        std::snprintf(h.sceneSelSummary, sizeof(h.sceneSelSummary), "%s  (uid %d)", kLabels[sel], sel + 1);
        h.sceneSelBoxValid = true; h.sceneSelBoxSX = 0.42f; h.sceneSelBoxSY = 0.45f; h.sceneSelBoxW = 70.0f; h.sceneSelBoxH = 150.0f;
        std::snprintf(h.sceneSelBoxLabel, sizeof(h.sceneSelBoxLabel), "%s", kLabels[sel]);
        h.sceneGizmoValid = true; h.sceneGizmoOX = 0.42f; h.sceneGizmoOY = 0.52f;
        h.sceneGizmoXX = 0.47f; h.sceneGizmoXY = 0.55f; h.sceneGizmoYX = 0.38f; h.sceneGizmoYY = 0.55f; h.sceneGizmoZX = 0.42f; h.sceneGizmoZY = 0.44f;
        shades::g_state.sceneSelectedIdx = sel;
    } else {
        h.sceneSelKind = -1;
    }
}

static void selTrack(int n) {
    namespace SQ = shades::sequencer;
    SQ::Guard g(100000);
    if (!g) return;
    auto& q = SQ::seq();
    if (n >= 0 && n < (int)q.tracks.size()) SQ::transport().selTrackId = q.tracks[n].id;
}

static void printState() {
    std::lock_guard<std::recursive_mutex> lk(shades::g_mutex);
    std::printf("  state: menuOpen=%d workspace=%d frames=%llu faults=%d calls(last run)=%llu clipImbalance=%d\n",
        shades::g_menuOpen.load() ? 1 : 0, shades::g_state.sceneWorkspaceOpen ? 1 : 0,
        static_cast<unsigned long long>(g_frames), g_faults, static_cast<unsigned long long>(g_cv.calls), g_cv.clipImbalance);
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 3) { std::printf("usage: ui_harness <script.txt> <outDir>\n"); return 2; }
    GdiplusStartupInput gsi;
    ULONG_PTR tok = 0;
    GdiplusStartup(&tok, &gsi, nullptr);
    CreateDirectoryA(argv[2], nullptr);
    CLSID png{};
    pngClsid(&png);

    canvasInit(1920, 1080);
    g_api.user = nullptr;
    g_api.fillRect = cFill; g_api.strokeRect = cStroke; g_api.drawText = cText; g_api.measureText = cMeasure;
    g_api.pushClip = cPush; g_api.popClip = cPop; g_api.drawIcon = cIcon; g_api.drawLine = cLine;
    shades::ui::core::kb::setTestSource(&testKey);
    g_ds.connected = false;
    shades::engine::dualsense::setTestState(&g_ds);   // fake controller only (no HID reader, no real pad)
    std::printf("[harness] scene_log init\n");
    shades::engine::scene_log::init("harness");
    std::printf("[harness] initMenuTree\n");
    shades::ui::initMenuTree();
    std::printf("[harness] ready\n");
    g_in.mouseX = 960; g_in.mouseY = 540;

    std::ifstream f(argv[1]);
    if (!f) { std::printf("cannot open %s\n", argv[1]); return 2; }
    std::string line;
    int lineNo = 0;
    while (std::getline(f, line)) {
        ++lineNo;
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string cmd; ss >> cmd;
        if (cmd == "size") { int w, h; ss >> w >> h; canvasInit(w, h); }
        else if (cmd == "dpi") { ss >> g_dpi; }
        else if (cmd == "menu") { int v; ss >> v; shades::g_menuOpen.store(v != 0); }
        else if (cmd == "workspace") {
            shades::g_menuOpen.store(true);
            { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.sceneWorkspaceOpen = true; }
            frames(20);
        }
        else if (cmd == "studiocam") { int v; ss >> v; std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.sceneStudioCam = v != 0; }
        else if (cmd == "seqdemo") seqDemo();
        else if (cmd == "seqtick") { int v = 0; ss >> v; g_seqTick = v != 0; g_harnessFakeVP = v != 0 ? 1 : 0; }
        else if (cmd == "padon" || cmd == "padoff" || cmd == "pad" || cmd == "padhold" || cmd == "stick" || cmd == "trig" || cmd == "swipe") padCmd(ss, cmd);
        else if (cmd == "fakescene") { int sel = -1; ss >> sel; fakeScene(sel); }
        else if (cmd == "seltrack") { int n; ss >> n; selTrack(n); }
        else if (cmd == "frames") { int n; ss >> n; frames(n); }
        else if (cmd == "move") { float x, y; ss >> x >> y; moveTo(x, y); frame(); }
        else if (cmd == "click") { float x, y; ss >> x >> y; moveTo(x, y); frame(); press(); frame(); release(); frame(); }
        else if (cmd == "dclick") { float x, y; ss >> x >> y; moveTo(x, y); frame(); press(); frame(); release(); frame(); press(); frame(); release(); frame(); }
        else if (cmd == "rclick") { float x, y; ss >> x >> y; moveTo(x, y); frame(); g_keys[VK_RBUTTON] = true; frame(); g_keys[VK_RBUTTON] = false; frame(); }
        else if (cmd == "down") { float x, y; ss >> x >> y; moveTo(x, y); press(); frame(); }
        else if (cmd == "up") { float x, y; ss >> x >> y; moveTo(x, y); release(); frame(); }
        else if (cmd == "drag") {
            float x0, y0, x1, y1; int n = 10; ss >> x0 >> y0 >> x1 >> y1 >> n;
            moveTo(x0, y0); frame(); press(); frame();
            for (int i = 1; i <= n; ++i) { moveTo(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n); frame(); }
            release(); frame();
        }
        else if (cmd == "dragshot") {   // drag but take a shot before releasing
            float x0, y0, x1, y1; int n = 10; std::string nm; ss >> x0 >> y0 >> x1 >> y1 >> n >> nm;
            moveTo(x0, y0); frame(); press(); frame();
            for (int i = 1; i <= n; ++i) { moveTo(x0 + (x1 - x0) * i / n, y0 + (y1 - y0) * i / n); frame(); }
            const std::string path = std::string(argv[2]) + "\\" + nm + ".png";
            g_cv.bmp->Save(widen(path.c_str()).c_str(), &png, nullptr);
            std::printf("  shot %s\n", path.c_str());
            release(); frame();
        }
        else if (cmd == "key") { std::string n; ss >> n; tapKey(vkFromName(n)); }
        else if (cmd == "ctrlkey") { std::string n; ss >> n; tapKey(vkFromName(n), VK_CONTROL); }
        else if (cmd == "shiftkey") { std::string n; ss >> n; tapKey(vkFromName(n), VK_SHIFT); }
        else if (cmd == "type") {
            std::string rest; std::getline(ss, rest);
            if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
            for (char c : rest) {
                const int vk = (c == ' ') ? VK_SPACE : std::toupper(static_cast<unsigned char>(c));
                g_keys[vk] = true; frame(); g_keys[vk] = false; frame();
            }
        }
        else if (cmd == "wheel") { float x, y, dd; ss >> x >> y >> dd; moveTo(x, y); g_in.mouseWheel = dd; frame(); }
        else if (cmd == "navback") { g_in.navBack = 1; frame(); frames(2); }
        else if (cmd == "shot") {
            std::string nm; ss >> nm;
            g_cv.calls = 0;
            frame();
            const std::string path = std::string(argv[2]) + "\\" + nm + ".png";
            g_cv.bmp->Save(widen(path.c_str()).c_str(), &png, nullptr);
            std::printf("  shot %s (%llu draw calls)\n", path.c_str(), static_cast<unsigned long long>(g_cv.calls));
        }
        else if (cmd == "crop") {   // crop NAME X Y W H: one frame, then save only that region
            std::string nm; int cx = 0, cy = 0, cw = 0, ch = 0; ss >> nm >> cx >> cy >> cw >> ch;
            frame();
            cx = std::clamp(cx, 0, g_cv.W - 1); cy = std::clamp(cy, 0, g_cv.H - 1);
            cw = std::clamp(cw, 1, g_cv.W - cx); ch = std::clamp(ch, 1, g_cv.H - cy);
            Bitmap* part = g_cv.bmp->Clone(Rect(cx, cy, cw, ch), PixelFormat32bppARGB);
            const std::string path = std::string(argv[2]) + "\\" + nm + ".png";
            if (part) { part->Save(widen(path.c_str()).c_str(), &png, nullptr); delete part; }
            std::printf("  crop %s\n", path.c_str());
        }
        else if (cmd == "padfuzz") { int n = 1000; uint32_t seed = 1; ss >> n >> seed; g_rng = seed ? seed : 1u; padFuzz(n); }
        else if (cmd == "fuzz") { int n = 1000; uint32_t seed = 1; int sb = 0; ss >> n >> seed >> sb; g_rng = seed ? seed : 1u; fuzz(n, sb != 0); }
        else if (cmd == "print") printState();
        else if (cmd == "budget") {   // budget [on|off]: report the last frame's host vertex use
            std::string a; ss >> a;
            if (a == "off") g_cv.budgetOn = false; else if (a == "on") g_cv.budgetOn = true;
            std::printf("  budget: last frame %u / %u verts (%u quads), dropped %u quads, peak %u, emulation %s\n",
                        g_cv.lastVerts, kHostVerts, g_cv.lastVerts / 6, g_cv.lastDropped, g_cv.peakVerts, g_cv.budgetOn ? "on" : "off");
            namespace B = shades::ui::core::budget;
            std::printf("  proxy: used %u, dropped %u quads (top starved %d), culled %u draws\n", B::lastUsed(), B::lastDropped(), B::lastTopStarved() ? 1 : 0, B::lastCulled());
            const char* nm[24]; uint32_t vv[24];
            const int pn = B::lastPanels(nm, vv, 24);
            for (int i = 0; i < pn; ++i) std::printf("    %-22s %6u\n", nm[i], vv[i]);
        }
        else std::printf("  line %d: unknown command '%s'\n", lineNo, cmd.c_str());
    }
    printState();
    std::printf("DONE frames=%llu faults=%d\n", static_cast<unsigned long long>(g_frames), g_faults);
    std::fflush(stdout);
    TerminateProcess(GetCurrentProcess(), g_faults ? 1u : 0u);   // skip static teardown (game-side threads / statics)
    return g_faults ? 1 : 0;
}
