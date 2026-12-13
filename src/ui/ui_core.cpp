// Shared immediate-mode UI core (render thread only). See ui_core.h.

#include "ui/ui_core.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace shades::ui::core {

namespace {

// ---------------------------------------------------------------------------------------------------------
// Time / frame
// ---------------------------------------------------------------------------------------------------------
double qpcInvFreq() {
    static const double inv = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart > 0 ? 1.0 / static_cast<double>(f.QuadPart) : 1e-7;
    }();
    return inv;
}

uint64_t g_frame = 0;

// ---------------------------------------------------------------------------------------------------------
// Keyboard snapshot
// ---------------------------------------------------------------------------------------------------------
struct Key {
    bool     down = false;
    bool     prev = false;
    bool     pressedNow = false;
    bool     releasedNow = false;
    bool     repeatNow = false;
    bool     consumedHold = false;     // a panel used this press (reset on the next press)
    uint64_t consumedFrame = 0;        // consume() was called this frame
    uint64_t releasedFrame = 0;
    double   nextRepeat = 0.0;
};
Key  g_keys[256];
bool g_focused = true;
HKL  g_layout = nullptr;

constexpr double kRepeatDelay = 0.42;
constexpr double kRepeatRate  = 1.0 / 28.0;

bool (*g_testKeySource)(int vk) = nullptr;   // off-game UI harness only (null in the game)
bool g_injected[256] = {};                     // keys held by the controller pointer (pad button = right click / Esc)

bool gameWindowFocused() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    const DWORD tid = GetWindowThreadProcessId(fg, &pid);
    if (pid != GetCurrentProcessId()) return false;
    g_layout = GetKeyboardLayout(tid);
    return true;
}

void snapshotKeys(double now) {
    g_focused = g_testKeySource ? true : gameWindowFocused();
    for (int vk = 1; vk < 255; ++vk) {
        Key& k = g_keys[vk];
        k.prev = k.down;
        k.down = g_testKeySource ? g_testKeySource(vk) : (g_focused && (GetAsyncKeyState(vk) & 0x8000) != 0);
        if (g_injected[vk]) k.down = true;
        k.pressedNow = k.down && !k.prev;
        k.releasedNow = !k.down && k.prev;
        k.repeatNow = false;
        if (k.pressedNow) {
            k.consumedHold = false;
            k.nextRepeat = now + kRepeatDelay;
            k.repeatNow = true;
        } else if (k.down && now >= k.nextRepeat) {
            k.repeatNow = true;
            k.nextRepeat = std::max(k.nextRepeat + kRepeatRate, now + kRepeatRate * 0.5);
        }
        if (k.releasedNow) k.releasedFrame = g_frame;
    }
}

inline Key& key(int vk) { return g_keys[vk & 0xFF]; }

// Keys that produce text
constexpr int kTypingVks[] = {
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
    '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
    VK_NUMPAD0, VK_NUMPAD1, VK_NUMPAD2, VK_NUMPAD3, VK_NUMPAD4, VK_NUMPAD5, VK_NUMPAD6, VK_NUMPAD7, VK_NUMPAD8, VK_NUMPAD9,
    VK_MULTIPLY, VK_ADD, VK_SUBTRACT, VK_DECIMAL, VK_DIVIDE,
    VK_SPACE, VK_OEM_1, VK_OEM_PLUS, VK_OEM_COMMA, VK_OEM_MINUS, VK_OEM_PERIOD, VK_OEM_2, VK_OEM_3, VK_OEM_4, VK_OEM_5,
    VK_OEM_6, VK_OEM_7, VK_OEM_8, VK_OEM_102,
};

// Printable ASCII for vk under the user's layout (0 if none / dead key / non-ASCII).
char translate(int vk, bool shiftDown, bool capsOn, bool altGr) {
    BYTE ks[256]{};
    if (shiftDown) { ks[VK_SHIFT] = 0x80; ks[VK_LSHIFT] = 0x80; }
    if (capsOn) ks[VK_CAPITAL] = 0x01;
    if (altGr) { ks[VK_CONTROL] = 0x80; ks[VK_LCONTROL] = 0x80; ks[VK_MENU] = 0x80; ks[VK_RMENU] = 0x80; }
    wchar_t out[8]{};
    const UINT sc = MapVirtualKeyExW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC, g_layout);
    // flag 0x4: do not change the keyboard state (dead keys stay pending in the game's own input)
    const int n = ToUnicodeEx(static_cast<UINT>(vk), sc, ks, out, 7, 0x4, g_layout);
    if (n == 1 && out[0] >= 32 && out[0] < 127) return static_cast<char>(out[0]);
    if (n > 1 && out[n - 1] >= 32 && out[n - 1] < 127) return static_cast<char>(out[n - 1]);
    // Fallback (layout lookup failed): US layout for letters / digits / space
    if (n == 0 && !altGr) {
        if (vk >= 'A' && vk <= 'Z') return static_cast<char>((shiftDown != capsOn) ? vk : (vk - 'A' + 'a'));
        if (vk >= '0' && vk <= '9' && !shiftDown) return static_cast<char>(vk);
        if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return static_cast<char>('0' + (vk - VK_NUMPAD0));
        if (vk == VK_SPACE) return ' ';
    }
    return 0;
}

void pasteInto(char* buf, size_t cap, size_t& len, bool lowercase) {
    if (!OpenClipboard(nullptr)) return;
    if (HANDLE h = GetClipboardData(CF_TEXT)) {
        if (const char* p = static_cast<const char*>(GlobalLock(h))) {
            for (const char* c = p; *c && *c != '\r' && *c != '\n' && len + 1 < cap; ++c) {
                const unsigned char u = static_cast<unsigned char>(*c);
                if (u < 32 || u > 126) continue;
                buf[len++] = lowercase ? static_cast<char>(std::tolower(u)) : static_cast<char>(u);
            }
            buf[len] = '\0';
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

// ---------------------------------------------------------------------------------------------------------
// Blockers
// ---------------------------------------------------------------------------------------------------------
struct Rect { float x, y, w, h; };
std::vector<Rect> g_blockCur, g_blockPrev;

// ---------------------------------------------------------------------------------------------------------
// Draw recording
// ---------------------------------------------------------------------------------------------------------
enum Op : uint8_t { OpFill = 1, OpStroke, OpText, OpPush, OpPop, OpIcon, OpLine };

DrawList&  overlayList() { static DrawList l; return l; }
NodDrawApi g_overlayApi{};

DrawList::Cmd& push(DrawList* l, uint8_t op) {
    l->m_cmds.emplace_back();
    DrawList::Cmd& c = l->m_cmds.back();
    c.op = op;
    return c;
}

void rFill(void* u, float x, float y, float w, float h, NodColor col, float r) {
    auto* l = static_cast<DrawList*>(u);
    auto& c = push(l, OpFill); c.f[0] = x; c.f[1] = y; c.f[2] = w; c.f[3] = h; c.f[4] = r; c.col = col;
    if (l->m_tee && l->m_real) l->m_real->fillRect(l->m_real->user, x, y, w, h, col, r);
}
void rStroke(void* u, float x, float y, float w, float h, NodColor col, float t, float r) {
    auto* l = static_cast<DrawList*>(u);
    auto& c = push(l, OpStroke); c.f[0] = x; c.f[1] = y; c.f[2] = w; c.f[3] = h; c.f[4] = t; c.f[5] = r; c.col = col;
    if (l->m_tee && l->m_real) l->m_real->strokeRect(l->m_real->user, x, y, w, h, col, t, r);
}
void rText(void* u, float x, float y, float sz, NodColor col, const char* t) {
    auto* l = static_cast<DrawList*>(u);
    if (!t) t = "";
    auto& c = push(l, OpText); c.f[0] = x; c.f[1] = y; c.f[2] = sz; c.col = col;
    c.text = static_cast<uint32_t>(l->m_text.size());
    const size_t n = std::strlen(t);
    l->m_text.insert(l->m_text.end(), t, t + n);
    l->m_text.push_back('\0');
    if (l->m_tee && l->m_real) l->m_real->drawText(l->m_real->user, x, y, sz, col, t);
}
float rMeasure(void* u, float sz, const char* t) {
    auto* l = static_cast<DrawList*>(u);
    return (l->m_real && l->m_real->measureText) ? l->m_real->measureText(l->m_real->user, sz, t ? t : "") : 0.0f;
}
void rPush(void* u, float x, float y, float w, float h) {
    auto* l = static_cast<DrawList*>(u);
    auto& c = push(l, OpPush); c.f[0] = x; c.f[1] = y; c.f[2] = w; c.f[3] = h;
    if (l->m_tee && l->m_real) l->m_real->pushClip(l->m_real->user, x, y, w, h);
}
void rPop(void* u) {
    auto* l = static_cast<DrawList*>(u);
    push(l, OpPop);
    if (l->m_tee && l->m_real) l->m_real->popClip(l->m_real->user);
}
void rIcon(void* u, NodSprite s, float x, float y, float sz, NodColor col) {
    auto* l = static_cast<DrawList*>(u);
    auto& c = push(l, OpIcon); c.f[0] = x; c.f[1] = y; c.f[2] = sz; c.col = col; c.spr = s;
    if (l->m_tee && l->m_real) l->m_real->drawIcon(l->m_real->user, s, x, y, sz, col);
}
void rLine(void* u, float x0, float y0, float x1, float y1, float t, NodColor col) {
    auto* l = static_cast<DrawList*>(u);
    auto& c = push(l, OpLine); c.f[0] = x0; c.f[1] = y0; c.f[2] = x1; c.f[3] = y1; c.f[4] = t; c.col = col;
    if (l->m_tee && l->m_real) l->m_real->drawLine(l->m_real->user, x0, y0, x1, y1, t, col);
}

} // namespace

// =========================================================================================================
// Frame
// =========================================================================================================
double nowSec() {
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<double>(c.QuadPart) * qpcInvFreq();
}

uint64_t frameNo() { return g_frame; }

void beginFrame(const NodInput* in) {
    (void)in;
    ++g_frame;
    snapshotKeys(nowSec());
    g_blockPrev.swap(g_blockCur);
    g_blockCur.clear();
    // An overlay that was recorded but never flushed (its panel faulted) is dropped, never accumulated
    discardOverlay();
}

// =========================================================================================================
// Keyboard
// =========================================================================================================
namespace kb {
void setTestSource(bool (*fn)(int vk)) { g_testKeySource = fn; }
void inject(int vk, bool down) { if (vk > 0 && vk < 256) g_injected[vk] = down; }
bool focused() { return g_focused; }
bool down(int vk) { return key(vk).down; }
bool pressed(int vk) { const Key& k = key(vk); return k.pressedNow && k.consumedFrame != g_frame; }
bool repeat(int vk) { const Key& k = key(vk); return k.repeatNow && k.consumedFrame != g_frame; }
bool released(int vk) { return key(vk).releasedNow; }
void consume(int vk) { Key& k = key(vk); k.consumedFrame = g_frame; if (k.down || k.releasedNow) k.consumedHold = true; }
bool consumedHold(int vk) {
    const Key& k = key(vk);
    if (!k.consumedHold) return false;
    return k.down || (g_frame - k.releasedFrame) <= 3;
}
bool ctrl() { return key(VK_CONTROL).down && !key(VK_RMENU).down; }   // AltGr reports Ctrl+Alt: not a shortcut
bool shift() { return key(VK_SHIFT).down; }
bool alt() { return key(VK_MENU).down; }

void consumeTextKeys() {
    for (int vk : kTypingVks) if (key(vk).down || key(vk).releasedNow) consume(vk);
    for (int vk : { VK_BACK, VK_DELETE, VK_RETURN, VK_ESCAPE, VK_TAB })
        if (key(vk).down || key(vk).releasedNow) consume(vk);
}

int typeInto(char* buf, size_t cap, bool lowercase) {
    if (!buf || cap < 2) return TR_None;
    size_t len = 0;
    while (len < cap - 1 && buf[len] != '\0') ++len;
    buf[len] = '\0';
    int r = TR_None;
    const bool altGr = key(VK_RMENU).down || (key(VK_CONTROL).down && key(VK_MENU).down);
    const bool ctl = key(VK_CONTROL).down && !altGr;

    if (pressed(VK_RETURN)) r |= TR_Enter;
    if (pressed(VK_ESCAPE)) r |= TR_Escape;
    if (pressed(VK_TAB)) r |= TR_Tab;
    if (repeat(VK_BACK) || repeat(VK_DELETE)) {
        if (len > 0) {
            if (ctl) {   // delete the last word (and the spaces before it)
                while (len > 0 && buf[len - 1] == ' ') --len;
                while (len > 0 && buf[len - 1] != ' ') --len;
            } else {
                --len;
            }
            buf[len] = '\0';
            r |= TR_Changed;
        }
    }
    if (ctl && pressed('V')) {
        const size_t before = len;
        pasteInto(buf, cap, len, lowercase);
        if (len != before) r |= TR_Changed;
    }
    if (!ctl) {
        const bool sh = key(VK_SHIFT).down;
        const bool caps = (GetKeyState(VK_CAPITAL) & 1) != 0;
        for (int vk : kTypingVks) {
            if (!repeat(vk)) continue;
            char ch = translate(vk, sh, caps, altGr);
            if (!ch) continue;
            if (lowercase) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (len + 1 < cap) { buf[len++] = ch; buf[len] = '\0'; r |= TR_Changed; }
        }
    }
    consumeTextKeys();
    return r;
}
} // namespace kb

// =========================================================================================================
// Blockers
// =========================================================================================================
void addBlocker(float x, float y, float w, float h) {
    if (!(w > 0.0f) || !(h > 0.0f)) return;
    if (g_blockCur.size() < 64) g_blockCur.push_back(Rect{ x, y, w, h });
}

bool pointerBlocked(float mx, float my) {
    for (const Rect& r : g_blockCur) if (mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h) return true;
    for (const Rect& r : g_blockPrev) if (mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h) return true;
    return false;
}

bool anyBlocker() { return !g_blockCur.empty() || !g_blockPrev.empty(); }

// =========================================================================================================
// DrawList
// =========================================================================================================
void DrawList::clear() {
    m_cmds.clear();
    m_text.clear();
}

NodDrawApi DrawList::recorder(const NodDrawApi* real, bool tee) {
    m_real = real;
    m_tee = tee;
    NodDrawApi a{};
    a.user = this;
    a.fillRect = rFill; a.strokeRect = rStroke; a.drawText = rText; a.measureText = rMeasure;
    a.pushClip = rPush; a.popClip = rPop; a.drawIcon = rIcon; a.drawLine = rLine;
    return a;
}

void DrawList::replay(const NodDrawApi* d) const {
    if (!d) return;
    int depth = 0;
    for (const Cmd& c : m_cmds) {
        switch (c.op) {
            case OpFill:   d->fillRect(d->user, c.f[0], c.f[1], c.f[2], c.f[3], c.col, c.f[4]); break;
            case OpStroke: d->strokeRect(d->user, c.f[0], c.f[1], c.f[2], c.f[3], c.col, c.f[4], c.f[5]); break;
            case OpText:
                if (c.text < m_text.size()) d->drawText(d->user, c.f[0], c.f[1], c.f[2], c.col, m_text.data() + c.text);
                break;
            case OpPush:   ++depth; d->pushClip(d->user, c.f[0], c.f[1], c.f[2], c.f[3]); break;
            case OpPop:    if (depth > 0) { --depth; d->popClip(d->user); } break;
            case OpIcon:   d->drawIcon(d->user, c.spr, c.f[0], c.f[1], c.f[2], c.col); break;
            case OpLine:   d->drawLine(d->user, c.f[0], c.f[1], c.f[2], c.f[3], c.f[4], c.col); break;
            default: break;
        }
    }
    while (depth > 0) { --depth; d->popClip(d->user); }
}

// =========================================================================================================
// Overlay
// =========================================================================================================
const NodDrawApi* overlayApi(const NodDrawApi* real) {
    DrawList& l = overlayList();
    if (l.m_cmds.size() > 20000) l.clear();   // runaway guard
    g_overlayApi = l.recorder(real, false);
    return &g_overlayApi;
}

void flushOverlay(const NodDrawApi* real) {
    DrawList& l = overlayList();
    if (l.empty()) return;
    l.replay(real);
    l.clear();
}

void discardOverlay() { overlayList().clear(); }

} // namespace shades::ui::core
