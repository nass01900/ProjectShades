// Per-frame draw budget for ScriptHookVI's overlay. See draw_budget.h.

#include "ui/draw_budget.h"
#include "engine/scene_log.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace shades::ui::core::budget {
namespace {

struct Clip { float x0, y0, x1, y1; };

struct Panel { const char* name; uint32_t verts; };

struct State {
    const NodDrawApi* host = nullptr;
    float    sw = 1920.0f, sh = 1080.0f;
    Clip     clips[64]{};
    int      depth = 0;           // pushes recorded (may exceed 64: the extra ones reuse the last slot's rect)
    uint32_t used = 0;            // ours this frame (counted)
    uint32_t before = 0;          // already in the host buffer when this frame began (other plugins)
    bool     exact = false;       // host buffer readable: decisions use the real count
    bool     unlimited = false;   // own renderer: no 32768 cap (limits below are its own, much larger)
    uint32_t limit = 0;
    uint32_t hold = 0;            // base layer: vertices kept free for panels that are drawn later this frame
    uint32_t dropped = 0;
    uint32_t droppedTop = 0;
    uint32_t culled = 0;
    bool     top = false;
    Panel    panels[24]{};
    int      panelCount = 0;
    // last frame
    Panel    lastPanels[24]{};
    int      lastPanelCount = 0;
    uint32_t lastUsed = 0, lastDropped = 0, lastCulled = 0;
    bool     lastTopStarved = false;
};
State g;
NodDrawApi g_api{};

// ---- Exact host count -----------------------------------------------------------------------------------------
// ScriptHookVI v1.0 (the build disassembled 2026-12-12): the overlay vertex vector is {begin, end} at module +0x83938 /
// +0x83940 (32-byte vertices), cleared right before the UI callbacks run; the callback list is {fn, user} pairs at
// +0x828D8 / +0x828E0. Only used when the code that reads those globals has exactly the expected bytes, so any other
// ScriptHookVI build falls back to counting (kHostMargin).
const uintptr_t* g_vecBegin = nullptr;
const uintptr_t* g_vecEnd = nullptr;
const uintptr_t* g_cbBegin = nullptr;
const uintptr_t* g_cbEnd = nullptr;
bool g_hostProbed = false;

bool bytesAt(uintptr_t a, const unsigned char* b, size_t n) {
    __try {
        return std::memcmp(reinterpret_cast<const void*>(a), b, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void probeHost() {
    g_hostProbed = true;
    const HMODULE m = GetModuleHandleW(L"ScriptHookVI.dll");
    if (!m) return;
    const uintptr_t base = reinterpret_cast<uintptr_t>(m);
    // 18000D4FB: mov rcx,[183940] / sub rcx,[183938] (the quad push helper's size check)
    static const unsigned char kPush[] = { 0x48, 0x8B, 0x0D, 0x3E, 0x64, 0x07, 0x00, 0x48, 0x2B, 0x0D, 0x2F, 0x64, 0x07, 0x00 };
    // 18000F505: mov rdi,[1828E0] / mov rbx,[1828D8] (the UI callback loop)
    static const unsigned char kLoop[] = { 0x48, 0x8B, 0x3D, 0xD4, 0x33, 0x07, 0x00, 0x48, 0x8B, 0x1D, 0xC5, 0x33, 0x07, 0x00 };
    if (!bytesAt(base + 0xD4FB, kPush, sizeof(kPush)) || !bytesAt(base + 0xF505, kLoop, sizeof(kLoop))) {
        shades::engine::scene_log::event("UI-BUDGET", "ScriptHookVI build not recognised - counting draws (assumes %u vertices for other plugins)", kHostMargin);
        return;
    }
    g_vecBegin = reinterpret_cast<const uintptr_t*>(base + 0x83938);
    g_vecEnd = reinterpret_cast<const uintptr_t*>(base + 0x83940);
    g_cbBegin = reinterpret_cast<const uintptr_t*>(base + 0x828D8);
    g_cbEnd = reinterpret_cast<const uintptr_t*>(base + 0x828E0);
}

// Vertices in the host buffer right now, or -1 when unknown
long hostVerts() {
    if (!g_vecBegin) return -1;
    const uintptr_t b = *g_vecBegin, e = *g_vecEnd;
    if (e < b || ((e - b) & 31u) != 0 || (e - b) / 32u > 262144u) return -1;
    return static_cast<long>((e - b) / 32u);
}

int hostCallbacks() {
    if (!g_cbBegin) return -1;
    const uintptr_t b = *g_cbBegin, e = *g_cbEnd;
    if (e < b || ((e - b) & 15u) != 0 || (e - b) / 16u > 4096u) return -1;
    return static_cast<int>((e - b) / 16u);
}

constexpr uint32_t kTailMargin = 384;   // exact mode: room for plugins whose callback runs after ours

inline bool finite4(float a, float b, float c, float d) {
    return std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && std::isfinite(d);
}

// Current clip (innermost push as given - the host may not intersect nested clips, so never cull more than it shows)
inline Clip curClip() {
    Clip c{ 0.0f, 0.0f, g.sw, g.sh };
    if (g.depth > 0) {
        const Clip& k = g.clips[std::min(g.depth, 64) - 1];
        c.x0 = std::max(c.x0, k.x0); c.y0 = std::max(c.y0, k.y0);
        c.x1 = std::min(c.x1, k.x1); c.y1 = std::min(c.y1, k.y1);
    }
    return c;
}

inline bool invisible(float x0, float y0, float x1, float y1) {
    const Clip c = curClip();
    return x1 <= c.x0 || y1 <= c.y0 || x0 >= c.x1 || y0 >= c.y1 || c.x1 <= c.x0 || c.y1 <= c.y0;
}

// true = the quads fit and were counted
inline bool take(uint32_t quads) {
    const uint32_t v = quads * 6u;
    uint32_t now = g.before + g.used;
    if (g.exact) {
        const long h = hostVerts();
        if (h >= 0) now = static_cast<uint32_t>(h);
    }
    const uint32_t lim = (g.top || g.hold >= g.limit) ? (g.top ? g.limit : 0u) : g.limit - g.hold;
    if (now + v > lim) {
        if (g.top) g.droppedTop += quads; else g.dropped += quads;
        return false;
    }
    g.used += v;
    return true;
}

// The host font only has 0x20..0x7E: any other byte draws nothing (and measures as a default-width gap). Fold the
// UTF-8 punctuation the UI uses to ASCII so "Ready - Studio active" reads instead of "Ready   Studio active".
// Returns `in` when it is plain ASCII, else `buf`.
const char* asciiFold(const char* in, char* buf, size_t cap) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(in);
    bool plain = true;
    for (const unsigned char* q = p; *q; ++q) if (*q >= 0x80) { plain = false; break; }
    if (plain) return in;
    size_t o = 0;
    auto put = [&](const char* r) { for (; *r && o + 1 < cap; ++r) buf[o++] = *r; };
    while (*p && o + 1 < cap) {
        const unsigned char c = *p;
        if (c < 0x80) { buf[o++] = static_cast<char>(c); ++p; continue; }
        if (c == 0xC2 && p[1]) {
            const unsigned char d = p[1];
            put(d == 0xB7 ? "|" : d == 0xB0 ? "deg" : d == 0xB1 ? "+/-" : d == 0xA0 ? " " : d == 0xAB ? "<<" : d == 0xBB ? ">>" : "");
            p += 2; continue;
        }
        if (c == 0xC3 && p[1] == 0x97) { put("x"); p += 2; continue; }
        if (c == 0xE2 && p[1] && p[2]) {
            const unsigned d = (static_cast<unsigned>(p[1]) << 8) | p[2];
            const char* r = "";
            switch (d) {
                case 0x8093: case 0x8094: case 0x8092: case 0x8892: r = "-"; break;   // en / em dash, figure dash, minus
                case 0x80A6: r = "..."; break;
                case 0x8098: case 0x8099: r = "'"; break;
                case 0x809C: case 0x809D: r = "\""; break;
                case 0x80A2: r = "*"; break;                                         // bullet
                case 0x8690: r = "<-"; break; case 0x8692: r = "->"; break;
                case 0x8691: r = "^"; break;  case 0x8693: r = "v"; break;
                case 0x8694: r = "<->"; break;
                case 0x9C93: case 0x9C94: r = "ok"; break;                           // check marks
                case 0x9C95: case 0x9C97: r = "x"; break;
                case 0x96B6: case 0x96BA: r = ">"; break; case 0x9780: case 0x9784: r = "<"; break;
                case 0x96B2: r = "^"; break; case 0x96BC: r = "v"; break;
                case 0x96A0: case 0x96AA: r = "#"; break;
                case 0x8C98: r = "Ctrl"; break;
                default: r = ""; break;
            }
            put(r);
            p += 3; continue;
        }
        // any other multi-byte sequence: skip it whole
        ++p;
        while (*p && (*p & 0xC0) == 0x80) ++p;
    }
    buf[o] = '\0';
    return buf;
}

uint32_t glyphQuads(const char* t, size_t n) {
    uint32_t q = 0;
    for (size_t i = 0; i < n && t[i]; ++i) {
        const unsigned char c = static_cast<unsigned char>(t[i]);
        if (c > 0x20 && c <= 0x7E) ++q;
    }
    return q;
}

// ---- proxy callbacks (user = &g) ----
void pFill(void*, float x, float y, float w, float h, NodColor col, float r) {
    if (!g.host || !finite4(x, y, w, h) || w <= 0.0f || h <= 0.0f) return;
    if (invisible(x, y, x + w, y + h)) { ++g.culled; return; }
    if (!take(1)) return;
    g.host->fillRect(g.host->user, x, y, w, h, col, r);
}

void pStroke(void*, float x, float y, float w, float h, NodColor col, float t, float r) {
    if (!g.host || !finite4(x, y, w, h) || w <= 0.0f || h <= 0.0f) return;
    const float pad = std::max(1.0f, t);
    if (invisible(x - pad, y - pad, x + w + pad, y + h + pad)) { ++g.culled; return; }
    if (!take(4)) return;
    g.host->strokeRect(g.host->user, x, y, w, h, col, t, r);
}

void pText(void*, float x, float y, float sz, NodColor col, const char* text) {
    if (!g.host || !text || !*text || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(sz) || sz <= 0.0f) return;
    char fold[512];
    text = asciiFold(text, fold, sizeof(fold));
    if (!*text) return;
    const Clip c = curClip();
    const float y1 = y + sz * 1.35f;
    if (y1 <= c.y0 || y >= c.y1 || x >= c.x1 || c.x1 <= c.x0) { ++g.culled; return; }
    size_t len = std::strlen(text);
    if (len > 4096) len = 4096;
    // Cut the glyphs that would land past the clip's right edge (they cost vertices but never show)
    const char* out = text;
    char buf[512];
    const float roughW = static_cast<float>(len) * sz * 0.62f;
    if (x + roughW > c.x1 && len < sizeof(buf) && g.host->measureText) {
        const float full = g.host->measureText(g.host->user, sz, text);
        if (x + full <= c.x0) { ++g.culled; return; }
        if (x + full > c.x1) {
            // longest prefix that ends before the edge, plus the glyph that crosses it
            size_t lo = 0, hi = len;
            std::memcpy(buf, text, len);
            while (lo < hi) {
                const size_t mid = (lo + hi + 1) / 2;
                const char keep = buf[mid]; buf[mid] = '\0';
                const float w = g.host->measureText(g.host->user, sz, buf);
                buf[mid] = keep;
                if (x + w <= c.x1) lo = mid; else hi = mid - 1;
            }
            size_t n = std::min(len, lo + 1);
            buf[n] = '\0';
            out = buf;
            len = n;
        }
    } else if (x < c.x0 && g.host->measureText) {
        const float full = g.host->measureText(g.host->user, sz, text);
        if (x + full <= c.x0) { ++g.culled; return; }
    }
    const uint32_t q = glyphQuads(out, len);
    if (q == 0) return;
    if (!take(q)) return;
    g.host->drawText(g.host->user, x, y, sz, col, out);
}

float pMeasure(void*, float sz, const char* text) {
    if (!g.host || !g.host->measureText || !text) return 0.0f;
    char fold[512];
    return g.host->measureText(g.host->user, sz, asciiFold(text, fold, sizeof(fold)));
}

void pPush(void*, float x, float y, float w, float h) {
    if (!g.host) return;
    if (g.depth < 64) g.clips[g.depth] = Clip{ x, y, x + std::max(0.0f, w), y + std::max(0.0f, h) };
    ++g.depth;
    g.host->pushClip(g.host->user, x, y, w, h);
}

void pPop(void*) {
    if (!g.host) return;
    if (g.depth > 0) --g.depth;
    g.host->popClip(g.host->user);
}

void pIcon(void*, NodSprite spr, float x, float y, float sz, NodColor col) {
    if (!g.host || !finite4(x, y, sz, sz)) return;
    if (invisible(x, y, x + sz, y + sz)) { ++g.culled; return; }
    if (!take(1)) return;
    g.host->drawIcon(g.host->user, spr, x, y, sz, col);
}

void pLine(void*, float x0, float y0, float x1, float y1, float t, NodColor col) {
    if (!g.host || !finite4(x0, y0, x1, y1)) return;
    const float pad = std::max(1.0f, t);
    if (invisible(std::min(x0, x1) - pad, std::min(y0, y1) - pad, std::max(x0, x1) + pad, std::max(y0, y1) + pad)) { ++g.culled; return; }
    if (!take(1)) return;
    g.host->drawLine(g.host->user, x0, y0, x1, y1, t, col);
}

double nowSec() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

} // namespace

const NodDrawApi* begin(const NodDrawApi* host, float screenW, float screenH, bool unlimited) {
    if (!host) return host;
    g.host = host;
    g.sw = (std::isfinite(screenW) && screenW > 16.0f) ? screenW : 1920.0f;
    g.sh = (std::isfinite(screenH) && screenH > 16.0f) ? screenH : 1080.0f;
    g.unlimited = unlimited;
    if (!g_hostProbed) probeHost();
    g.depth = 0;
    g.used = 0;
    const long h = unlimited ? -1 : hostVerts();
    g.exact = h >= 0;
    g.before = g.exact ? static_cast<uint32_t>(std::min<long>(h, kHostVerts)) : 0;
    g.dropped = 0;
    g.droppedTop = 0;
    g.culled = 0;
    g.top = false;
    g.hold = 0;
    g.limit = g.exact ? kHostVerts - kTailMargin - kTopReserve : kHostVerts - kHostMargin - kTopReserve;
    if (unlimited) g.limit = kOwnVerts - kOwnTopReserve;
    g.panelCount = 0;
    static bool s_logged = false;
    if (!s_logged) {
        s_logged = true;
        if (g.exact)
            shades::engine::scene_log::event("UI-BUDGET", "ScriptHookVI overlay found: %d UI callback(s) registered, %u of %u vertices used before ShadesMenu",
                                             hostCallbacks(), g.before, kHostVerts);
    }
    g_api.user = &g;
    g_api.fillRect = pFill;
    g_api.strokeRect = pStroke;
    g_api.drawText = pText;
    g_api.measureText = pMeasure;
    g_api.pushClip = pPush;
    g_api.popClip = pPop;
    g_api.drawIcon = pIcon;
    g_api.drawLine = pLine;
    return &g_api;
}

void enterTopLayer() {
    g.top = true;
    g.hold = 0;
    g.limit = g.exact ? kHostVerts - kTailMargin : kHostVerts - kHostMargin;
    if (g.unlimited) g.limit = kOwnVerts;
}

void setHold(uint32_t verts) { g.hold = verts; }

uint32_t room() {
    uint32_t now = g.before + g.used;
    if (g.exact) {
        const long h = hostVerts();
        if (h >= 0) now = static_cast<uint32_t>(h);
    }
    const uint32_t lim = g.top ? g.limit : (g.hold >= g.limit ? 0u : g.limit - g.hold);
    return now >= lim ? 0u : lim - now;
}

uint32_t lastPanelVerts(const char* name) {
    if (!name) return 0;
    for (int i = 0; i < g.lastPanelCount; ++i)
        if (g.lastPanels[i].name && std::strcmp(g.lastPanels[i].name, name) == 0) return g.lastPanels[i].verts;
    return 0;
}

uint32_t used() {
    if (g.exact) {
        const long h = hostVerts();
        if (h >= static_cast<long>(g.before)) return static_cast<uint32_t>(h) - g.before;
    }
    return g.used;
}

void notePanel(const char* name, uint32_t verts) {
    if (!name) return;
    for (int i = 0; i < g.panelCount; ++i) if (g.panels[i].name == name) { g.panels[i].verts += verts; return; }
    if (g.panelCount < 24) g.panels[g.panelCount++] = Panel{ name, verts };
}

void end() {
    // exact mode: the real count is what matters (also catches any cost the model gets wrong)
    if (g.exact) {
        const long h = hostVerts();
        if (h >= static_cast<long>(g.before)) {
            const uint32_t real = static_cast<uint32_t>(h) - g.before;
            static double s_driftLog = -100.0;
            if (real > g.used + 600 && nowSec() - s_driftLog > 60.0) {
                s_driftLog = nowSec();
                shades::engine::scene_log::event("UI-BUDGET", "draw cost model is low: counted %u, host holds %u (budget follows the host count)", g.used, real);
            }
            g.used = real;
        }
    }
    g.lastUsed = g.used;
    g.lastDropped = g.dropped + g.droppedTop;
    g.lastCulled = g.culled;
    g.lastTopStarved = g.droppedTop > 0;
    std::copy(g.panels, g.panels + g.panelCount, g.lastPanels);
    g.lastPanelCount = g.panelCount;
    static double s_lastLog = -100.0;
    if ((g.dropped > 0 || g.droppedTop > 0) && nowSec() - s_lastLog > 10.0) {
        s_lastLog = nowSec();
        // heaviest panels first
        Panel p[24];
        const int n = g.panelCount;
        std::copy(g.panels, g.panels + n, p);
        std::sort(p, p + n, [](const Panel& a, const Panel& b) { return a.verts > b.verts; });
        char heavy[256];
        size_t o = 0;
        heavy[0] = '\0';
        for (int i = 0; i < n && i < 6 && o + 40 < sizeof(heavy); ++i)
            o += static_cast<size_t>(std::snprintf(heavy + o, sizeof(heavy) - o, "%s%s %u", i ? ", " : "", p[i].name, p[i].verts));
        shades::engine::scene_log::event("UI-BUDGET", "frame used %u (+%u other plugins) of %u overlay vertices, dropped %u quads (popup layer %u), culled %u | %s",
                                         g.used, g.before, kHostVerts, g.dropped, g.droppedTop, g.culled, heavy[0] ? heavy : "-");
    }
    g.host = nullptr;
}

uint32_t lastUsed() { return g.lastUsed; }
uint32_t lastDropped() { return g.lastDropped; }
bool     lastTopStarved() { return g.lastTopStarved; }
uint32_t lastCulled() { return g.lastCulled; }

int lastPanels(const char** names, uint32_t* verts, int max) {
    int n = 0;
    for (int i = 0; i < g.lastPanelCount && n < max; ++i, ++n) { names[n] = g.lastPanels[i].name; verts[n] = g.lastPanels[i].verts; }
    return n;
}

} // namespace shades::ui::core::budget
