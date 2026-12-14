#include "ui/shades_logo.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace shades::ui {

namespace {
#include "data/shades_logo.inc"

// ScriptHookVI's overlay holds 32768 vertices per frame for everything (6 per rectangle). The baked logo is 2581
// rectangles = ~15.5k vertices at full detail, which alone pushed the Studio past the limit (panels drawn after it
// vanished). So the logo is resampled to the size it is actually shown at: about one rectangle per screen pixel
// row-run, colours quantised so neighbouring pixels merge, and a hard cap on the rectangle count.
// Rectangle cap by shown height: ~26 per pixel row (Studio bar ~20 px = ~520 rects / 3.1k vertices, menu header
// 42 px = ~1100 / 6.6k - the plain menu uses ~9k of the 32k, the Studio is the tight one).
// A small logo (the Studio bar) gets far fewer: at ~20 px it is an emblem, and its 520 rectangles were costing the
// Studio more vertices than the whole Outliner (ShadesScene.log 2026-12-13: MenuBar 4572 of 32768).
int maxRectsFor(int h) { return h <= 26 ? std::clamp(h * 9, 120, 240) : std::clamp(h * 26, 300, 1200); }

struct Px { float r, g, b, a; };   // premultiplied

const std::vector<Px>& sourcePixels() {
    static std::vector<Px> px;
    if (!px.empty()) return px;
    px.assign(static_cast<size_t>(kLogoW) * kLogoH, Px{ 0, 0, 0, 0 });
    for (const LogoRect& r : kLogoRects) {
        const float a = static_cast<float>(r.rgba & 0xFFu) / 255.0f;
        const Px p{ static_cast<float>((r.rgba >> 24) & 0xFFu) / 255.0f * a,
                    static_cast<float>((r.rgba >> 16) & 0xFFu) / 255.0f * a,
                    static_cast<float>((r.rgba >> 8) & 0xFFu) / 255.0f * a, a };
        for (int yy = r.y; yy < r.y + r.h && yy < kLogoH; ++yy)
            for (int xx = r.x; xx < r.x + r.w && xx < kLogoW; ++xx) px[static_cast<size_t>(yy) * kLogoW + xx] = p;
    }
    return px;
}

struct Baked {
    int key = 0;                 // requested pixel height (cache key)
    int gridH = 0, gridW = 0;    // resampled grid actually baked
    std::vector<LogoRect> rects;
};

// Resamples to gridH rows (box filter), quantises to `bits` per channel and merges equal horizontal runs.
void bake(Baked& out, int gridH, int bits) {
    const auto& src = sourcePixels();
    gridH = std::clamp(gridH, 4, kLogoH);
    const int gridW = std::max(4, static_cast<int>(std::lround(static_cast<float>(gridH) * kLogoW / kLogoH)));
    out.gridH = gridH;
    out.gridW = gridW;
    out.rects.clear();
    const float sx = static_cast<float>(kLogoW) / gridW, sy = static_cast<float>(kLogoH) / gridH;
    const int levels = (1 << bits) - 1;
    auto q = [&](float v) { return static_cast<uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * levels)); };
    auto expand = [&](uint32_t v) { return static_cast<uint32_t>(std::lround(static_cast<float>(v) * 255.0f / levels)); };
    std::vector<uint32_t> row(static_cast<size_t>(gridW));
    for (int gy = 0; gy < gridH; ++gy) {
        for (int gx = 0; gx < gridW; ++gx) {
            const int x0 = static_cast<int>(gx * sx), x1 = std::max(x0 + 1, static_cast<int>((gx + 1) * sx));
            const int y0 = static_cast<int>(gy * sy), y1 = std::max(y0 + 1, static_cast<int>((gy + 1) * sy));
            Px acc{ 0, 0, 0, 0 };
            int n = 0;
            for (int yy = y0; yy < y1 && yy < kLogoH; ++yy)
                for (int xx = x0; xx < x1 && xx < kLogoW; ++xx) {
                    const Px& p = src[static_cast<size_t>(yy) * kLogoW + xx];
                    acc.r += p.r; acc.g += p.g; acc.b += p.b; acc.a += p.a; ++n;
                }
            if (n == 0 || acc.a / n < 0.06f) { row[gx] = 0; continue; }
            const float a = acc.a / n;
            const uint32_t qa = std::max<uint32_t>(1, q(a));
            row[gx] = (q(acc.r / acc.a) << 24) | (q(acc.g / acc.a) << 16) | (q(acc.b / acc.a) << 8) | qa;
        }
        for (int gx = 0; gx < gridW;) {
            const uint32_t c = row[gx];
            int run = 1;
            while (gx + run < gridW && row[gx + run] == c) ++run;
            if (c != 0) {
                const uint32_t rgba = (expand((c >> 24) & 0xFFu) << 24) | (expand((c >> 16) & 0xFFu) << 16) |
                                      (expand((c >> 8) & 0xFFu) << 8) | expand(c & 0xFFu);
                out.rects.push_back(LogoRect{ static_cast<uint8_t>(gx), static_cast<uint8_t>(gy), static_cast<uint8_t>(run), 1, rgba });
            }
            gx += run;
        }
    }
    // merge identical runs that stack vertically (same x, width, colour on consecutive rows)
    std::vector<LogoRect> merged;
    merged.reserve(out.rects.size());
    for (const LogoRect& r : out.rects) {
        bool done = false;
        for (auto it = merged.rbegin(); it != merged.rend() && it->y + it->h >= r.y; ++it) {
            if (it->x == r.x && it->w == r.w && it->rgba == r.rgba && it->y + it->h == r.y) { ++it->h; done = true; break; }
        }
        if (!done) merged.push_back(r);
    }
    out.rects.swap(merged);
}

const Baked& bakedFor(float h) {
    static Baked cache[6];
    static int next = 0;
    const int want = std::clamp(static_cast<int>(std::lround(h)), 4, kLogoH);
    for (const Baked& b : cache) if (b.key == want) return b;
    Baked& b = cache[next];
    next = (next + 1) % 6;
    // fewer rows / colour levels until it fits the cap
    int gh = want, bits = 4;
    for (int tries = 0; tries < 12; ++tries) {
        bake(b, gh, bits);
        if (static_cast<int>(b.rects.size()) <= maxRectsFor(want)) break;
        if (bits > 3) --bits; else gh = std::max(4, gh * 4 / 5);
    }
    b.key = want;
    return b;
}

} // namespace

float shadesLogoWidth(float h) {
    return h * static_cast<float>(kLogoW) / static_cast<float>(kLogoH);
}

float drawShadesLogo(const NodDrawApi* d, float x, float y, float h, float alpha) {
    if (!d || !d->fillRect || h <= 1.0f || alpha <= 0.01f) return shadesLogoWidth(h);
    const Baked& b = bakedFor(h);
    if (b.rects.empty()) return shadesLogoWidth(h);
    const float w = shadesLogoWidth(h);
    const float s = h / static_cast<float>(std::max(b.gridH, 1)), sxw = w / static_cast<float>(std::max(b.gridW, 1));
    const float pad = 0.35f;
    for (const LogoRect& r : b.rects) {
        NodColor c{
            static_cast<float>((r.rgba >> 24) & 0xFFu) / 255.0f,
            static_cast<float>((r.rgba >> 16) & 0xFFu) / 255.0f,
            static_cast<float>((r.rgba >> 8) & 0xFFu) / 255.0f,
            static_cast<float>(r.rgba & 0xFFu) / 255.0f * alpha
        };
        d->fillRect(d->user, x + r.x * sxw, y + r.y * s, r.w * sxw + pad, r.h * s + pad, c, 0.0f);
    }
    return w;
}

} // namespace shades::ui
