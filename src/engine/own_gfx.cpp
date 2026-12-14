#include "engine/own_gfx.h"
#include "engine/scene_log.h"
#include "scripthook_vi.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <intrin.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace shades::engine::own_gfx {

namespace {

#define GLOG(...) ::shades::engine::scene_log::event("OWNGFX", __VA_ARGS__)

template <class T> void rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

double nowMs() {
    static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}

void moduleNameOf(const void* addr, char* out, size_t len) {
    out[0] = 0;
    HMODULE m = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(addr), &m) && m) {
        char path[MAX_PATH];
        const DWORD n = GetModuleFileNameA(m, path, sizeof(path));
        if (n) {
            const char* base = path;
            for (const char* p = path; *p; ++p) if (*p == '\\' || *p == '/') base = p + 1;
            std::snprintf(out, len, "%s+0x%llX", base, (unsigned long long)((uintptr_t)addr - (uintptr_t)m));
            return;
        }
    }
    std::snprintf(out, len, "%p", addr);
}

// ---------------------------------------------------------------------------------------------
// Shared state
// ---------------------------------------------------------------------------------------------
enum class Stage : int { Off, WaitPresent, FindQueue, Preparing, Ready, Stopped };

std::atomic<int>         g_mode{ 0 };            // what the present callback should do (0 = nothing)
std::atomic<bool>        g_registered{ false };
std::atomic<bool>        g_dead{ false };        // fault or device error: off for the rest of the session
std::atomic<bool>        g_ready{ false };       // font + pipeline exist: UI frames can be recorded
std::atomic<int>         g_cbInFlight{ 0 };
std::atomic<bool>        g_frameBusy{ false };   // presents can come from two threads: never run two at once
std::atomic<int>         g_stage{ (int)Stage::Off };
std::atomic<const char*> g_reason{ "" };
std::atomic<uint64_t>    g_presents{ 0 };
std::atomic<uint64_t>    g_drawn{ 0 };
std::atomic<uint64_t>    g_skippedBusy{ 0 };
std::atomic<uint64_t>    g_uiFrames{ 0 };
std::atomic<uint32_t>    g_lastVerts{ 0 };
std::atomic<uint32_t>    g_droppedQuads{ 0 };
int                      g_tickMode = 0;         // script thread

void stopWith(const char* why) {
    g_ready.store(false, std::memory_order_release);
    g_reason.store(why, std::memory_order_release);
    g_stage.store((int)Stage::Stopped, std::memory_order_release);
    g_dead.store(true, std::memory_order_release);
    GLOG("stopped for this session: %s", why);
}

// ---------------------------------------------------------------------------------------------
// Finding the queue the swap chain presents with (short-lived ExecuteCommandLists vtable hook).
// A submit on a DIRECT queue with ScriptHookVI's Present hook on the stack = the present path's queue.
// ---------------------------------------------------------------------------------------------
using PFN_ECL = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
constexpr int kEclVtblIndex = 10;   // IUnknown 3 + ID3D12Object 4 + DeviceChild 1 + Update/CopyTileMappings 2

PFN_ECL             g_origEcl = nullptr;
std::atomic<void**> g_eclSlot{ nullptr };
std::atomic<bool>   g_hookLive{ false };
std::atomic<int>    g_hookInFlight{ 0 };
uintptr_t           g_shviLo = 0, g_shviHi = 0;

struct QueueRec {
    std::atomic<ID3D12CommandQueue*> q{ nullptr };
    std::atomic<int>      type{ -1 };
    std::atomic<uint32_t> hits{ 0 };
    std::atomic<uint32_t> shviHits{ 0 };
};
QueueRec                         g_queues[16];
std::atomic<ID3D12CommandQueue*> g_shviQueue{ nullptr };
std::atomic<uint32_t>            g_shviStable{ 0 };     // submits in a row on the same queue
std::atomic<uint32_t>            g_shviChanges{ 0 };
std::atomic<uint32_t>            g_shviTid{ 0 };
std::atomic<uint32_t>            g_walks{ 0 };

bool calledByShvi(void* directRet) {
    const uintptr_t a = (uintptr_t)directRet;
    if (a >= g_shviLo && a < g_shviHi) return true;
    if (g_walks.fetch_add(1, std::memory_order_relaxed) > 20000) return false;   // capped: can never cost much
    void* frames[10];
    const USHORT n = RtlCaptureStackBackTrace(1, 10, frames, nullptr);
    for (USHORT i = 0; i < n; ++i) {
        const uintptr_t f = (uintptr_t)frames[i];
        if (f >= g_shviLo && f < g_shviHi) return true;
    }
    return false;
}

void noteQueue(ID3D12CommandQueue* q, void* ret) {
    QueueRec* rec = nullptr;
    for (auto& r : g_queues) {
        ID3D12CommandQueue* cur = r.q.load(std::memory_order_acquire);
        if (cur == q) { rec = &r; break; }
        if (cur == nullptr) {
            ID3D12CommandQueue* expected = nullptr;
            if (r.q.compare_exchange_strong(expected, q, std::memory_order_acq_rel)) {
                const D3D12_COMMAND_QUEUE_DESC d = q->GetDesc();
                r.type.store((int)d.Type, std::memory_order_release);
                rec = &r;
                break;
            }
            if (expected == q) { rec = &r; break; }
        }
    }
    if (!rec) return;
    rec->hits.fetch_add(1, std::memory_order_relaxed);
    if (rec->type.load(std::memory_order_acquire) != (int)D3D12_COMMAND_LIST_TYPE_DIRECT) return;
    if (!g_shviLo || !calledByShvi(ret)) return;
    rec->shviHits.fetch_add(1, std::memory_order_relaxed);
    if (g_shviQueue.load(std::memory_order_acquire) != q) {
        g_shviQueue.store(q, std::memory_order_release);
        g_shviStable.store(1, std::memory_order_release);
        g_shviTid.store(GetCurrentThreadId(), std::memory_order_release);
        const uint32_t ch = g_shviChanges.fetch_add(1, std::memory_order_relaxed);
        if (ch >= 1 && ch < 8) GLOG("present path queue CHANGED to %p (thread %lu)", (void*)q, GetCurrentThreadId());
    } else {
        g_shviStable.fetch_add(1, std::memory_order_relaxed);
    }
}

void STDMETHODCALLTYPE hkExecuteCommandLists(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* lists) {
    g_hookInFlight.fetch_add(1, std::memory_order_acq_rel);
    if (q && g_hookLive.load(std::memory_order_relaxed)) noteQueue(q, _ReturnAddress());
    g_origEcl(q, n, lists);
    g_hookInFlight.fetch_sub(1, std::memory_order_acq_rel);
}

bool installQueueHook() {
    if (g_eclSlot.load()) return true;
    ID3D12Device* dev = nullptr;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev))) || !dev) {
        GLOG("queue hook: D3D12CreateDevice failed");
        return false;
    }
    D3D12_COMMAND_QUEUE_DESC qd{};
    qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ID3D12CommandQueue* q = nullptr;
    if (FAILED(dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q))) || !q) {
        dev->Release();
        GLOG("queue hook: CreateCommandQueue failed");
        return false;
    }
    void** vtbl = *reinterpret_cast<void***>(q);
    void** slot = &vtbl[kEclVtblIndex];
    DWORD old = 0;
    bool ok = false;
    if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
        g_origEcl = reinterpret_cast<PFN_ECL>(*slot);
        g_hookLive.store(true, std::memory_order_release);
        InterlockedExchangePointer(slot, reinterpret_cast<void*>(&hkExecuteCommandLists));
        DWORD tmp = 0;
        VirtualProtect(slot, sizeof(void*), old, &tmp);
        g_eclSlot.store(slot, std::memory_order_release);
        ok = true;
    }
    q->Release();
    dev->Release();
    if (!ok) GLOG("queue hook: VirtualProtect failed");
    return ok;
}

// wait = false under the loader lock
void removeQueueHook(bool wait) {
    g_hookLive.store(false, std::memory_order_release);
    void** slot = g_eclSlot.exchange(nullptr, std::memory_order_acq_rel);
    if (!slot) return;
    if (*slot == reinterpret_cast<void*>(&hkExecuteCommandLists)) {
        DWORD old = 0;
        if (VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &old)) {
            InterlockedExchangePointer(slot, reinterpret_cast<void*>(g_origEcl));
            DWORD tmp = 0;
            VirtualProtect(slot, sizeof(void*), old, &tmp);
        }
    } else if (wait) {
        GLOG("queue hook: another module hooked after us, slot left alone (pass-through)");
    }
    if (wait) {
        for (int i = 0; i < 200 && g_hookInFlight.load(std::memory_order_acquire) > 0; ++i) Sleep(1);
        Sleep(2);   // lets a thread between the counter and its return leave our code
    }
}

// ---------------------------------------------------------------------------------------------
// Draw list (UI thread records, present thread draws)
// ---------------------------------------------------------------------------------------------
constexpr UINT   kSlots    = 4;
constexpr UINT   kMaxVerts = 262144;
constexpr double kListMaxAgeMs = 2500.0;     // UI stopped publishing (a long game hitch): its last frame stays up this
                                             // long. Was 300 ms: every script-thread stall made the Studio blink away.
                                             // Closing the Studio clears the frame at once (clearUi), so nothing lingers.

// uv: textured = atlas coords; solid = position inside the shape, from its centre, in pixels.
// ex: x,y = half size, z = corner radius, w = stroke thickness (0 = filled). ex.x = -1 glyph, -2 picture (premultiplied).
struct Vtx { float x, y, u, v; uint32_t rgba; float ex[4]; };
static_assert(sizeof(Vtx) == 36, "vertex layout");

struct Cmd { uint32_t first, count; float x0, y0, x1, y1; uint32_t tex; };   // tex: 0 = font atlas, 1 = thumbnail atlas

struct DrawList {
    std::vector<Vtx> verts;
    std::vector<Cmd> cmds;
    float  w = 0.0f, h = 0.0f;
    double madeMs = 0.0;
};

std::mutex g_listMx;
DrawList   g_readyList;            // under g_listMx
uint64_t   g_readyGen = 0;         // under g_listMx
bool       g_readyValid = false;   // under g_listMx

// ---- Font (built once on the worker thread, read-only afterwards) ----
constexpr int   kAtlasW = 1024, kAtlasH = 1024, kAtlasMips = 4;
constexpr float kFontEm = 40.0f;

struct Glyph { float u0, v0, u1, v1, xoff, yoff, w, h, adv; bool draw; };
struct Font {
    Glyph                glyph[256]{};
    std::vector<uint8_t> mip[kAtlasMips];    // RGBA8
    bool                 cpuReady = false;
} g_font;

bool buildFontCpu() {
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return false;
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = kAtlasW;
    bi.bmiHeader.biHeight = -kAtlasH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HFONT font = CreateFontW(-(int)kFontEm, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                             CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    if (!bmp || !bits || !font) {
        if (font) DeleteObject(font);
        if (bmp) DeleteObject(bmp);
        DeleteDC(dc);
        return false;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    HGDIOBJ oldFont = SelectObject(dc, font);
    std::memset(bits, 0, (size_t)kAtlasW * kAtlasH * 4);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    SetTextAlign(dc, TA_LEFT | TA_TOP);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);

    const int pad = 8, margin = 2;                 // pad keeps mip levels from bleeding between glyphs
    const int cellH = tm.tmHeight + margin * 2;
    int x = pad, y = pad;
    int placed = 0;
    for (int cp = 0x20; cp <= 0xFF; ++cp) {
        if (cp >= 0x7F && cp < 0xA0) continue;
        ABC abc{};
        if (!GetCharABCWidthsW(dc, (UINT)cp, (UINT)cp, &abc)) {
            INT wdt = 0;
            GetCharWidth32W(dc, (UINT)cp, (UINT)cp, &wdt);
            abc.abcA = 0; abc.abcB = (UINT)std::max(wdt, 0); abc.abcC = 0;
        }
        const int bw = (int)abc.abcB + margin * 2;
        if (x + bw + pad > kAtlasW) { x = pad; y += cellH + pad; }
        if (y + cellH + pad > kAtlasH) break;
        const wchar_t ch = (wchar_t)cp;
        TextOutW(dc, x + margin - abc.abcA, y + margin, &ch, 1);
        Glyph& gl = g_font.glyph[cp];
        gl.u0 = (float)x / kAtlasW;            gl.v0 = (float)y / kAtlasH;
        gl.u1 = (float)(x + bw) / kAtlasW;     gl.v1 = (float)(y + cellH) / kAtlasH;
        gl.xoff = (float)(abc.abcA - margin);  gl.yoff = (float)-margin;
        gl.w = (float)bw;                      gl.h = (float)cellH;
        gl.adv = (float)(abc.abcA + (int)abc.abcB + abc.abcC);
        gl.draw = cp != 0x20 && cp != 0xA0;
        x += bw + pad;
        ++placed;
    }
    GdiFlush();

    // Level 0: white with the glyph coverage as alpha. Lower levels: box filter of the alpha.
    const uint8_t* src = static_cast<const uint8_t*>(bits);
    g_font.mip[0].resize((size_t)kAtlasW * kAtlasH * 4);
    for (size_t i = 0, n = (size_t)kAtlasW * kAtlasH; i < n; ++i) {
        uint8_t* o = &g_font.mip[0][i * 4];
        o[0] = o[1] = o[2] = 255;
        o[3] = src[i * 4 + 1];
    }
    for (int l = 1; l < kAtlasMips; ++l) {
        const int w = kAtlasW >> l, h = kAtlasH >> l, pw = kAtlasW >> (l - 1);
        g_font.mip[l].resize((size_t)w * h * 4);
        const uint8_t* p = g_font.mip[l - 1].data();
        for (int yy = 0; yy < h; ++yy)
            for (int xx = 0; xx < w; ++xx) {
                const size_t s0 = ((size_t)(yy * 2) * pw + xx * 2) * 4, s1 = s0 + (size_t)pw * 4;
                uint8_t* o = &g_font.mip[l][((size_t)yy * w + xx) * 4];
                o[0] = o[1] = o[2] = 255;
                o[3] = (uint8_t)((p[s0 + 3] + p[s0 + 7] + p[s1 + 3] + p[s1 + 7] + 2) / 4);
            }
    }
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);
    DeleteObject(font);
    DeleteObject(bmp);
    DeleteDC(dc);
    g_font.cpuReady = placed > 150;
    GLOG("font atlas: %d glyphs, line height %ld px at %d px em", placed, tm.tmHeight, (int)kFontEm);
    return g_font.cpuReady;
}

// ---- UI-thread recorder ----
struct Clip { float x0, y0, x1, y1; };
struct Recorder {
    DrawList          list;
    Clip              clips[64]{};
    int               depth = 0;
    const NodDrawApi* host = nullptr;
    uint32_t          dropped = 0;
    bool              open = false;
} g_rec;
NodDrawApi g_uiApi{};

inline bool finite4(float a, float b, float c, float d) { return std::isfinite(a) && std::isfinite(b) && std::isfinite(c) && std::isfinite(d); }

inline uint32_t packColor(NodColor c) {
    auto ch = [](float v) -> uint32_t { return (uint32_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return ch(c.r) | (ch(c.g) << 8) | (ch(c.b) << 16) | (ch(c.a) << 24);
}

inline Clip curClip() {
    if (g_rec.depth <= 0) return Clip{ 0.0f, 0.0f, g_rec.list.w, g_rec.list.h };
    return g_rec.clips[std::min(g_rec.depth, 64) - 1];
}

// Returns room for one quad (6 vertices) in the command of the current clip, or nullptr when full.
Vtx* quadSlot(uint32_t tex = 0) {
    auto& l = g_rec.list;
    if (l.verts.size() + 6 > kMaxVerts) { ++g_rec.dropped; return nullptr; }
    const Clip c = curClip();
    if (l.cmds.empty() || l.cmds.back().tex != tex || l.cmds.back().x0 != c.x0 || l.cmds.back().y0 != c.y0 || l.cmds.back().x1 != c.x1 || l.cmds.back().y1 != c.y1) {
        if (!l.cmds.empty() && l.cmds.back().count == 0) l.cmds.pop_back();
        l.cmds.push_back(Cmd{ (uint32_t)l.verts.size(), 0, c.x0, c.y0, c.x1, c.y1, tex });
    }
    const size_t at = l.verts.size();
    l.verts.resize(at + 6);
    l.cmds.back().count += 6;
    return &l.verts[at];
}

void uFill(void*, float x, float y, float w, float h, NodColor col, float rounding) {
    if (!finite4(x, y, w, h) || w <= 0.0f || h <= 0.0f || col.a <= 0.0f) return;
    Vtx* v = quadSlot();
    if (!v) return;
    const float hw = w * 0.5f, hh = h * 0.5f;
    const float r = std::isfinite(rounding) ? std::clamp(rounding, 0.0f, std::min(hw, hh)) : 0.0f;
    const uint32_t c = packColor(col);
    const Vtx a{ x, y, -hw, -hh, c, { hw, hh, r, 0.0f } }, b{ x + w, y, hw, -hh, c, { hw, hh, r, 0.0f } };
    const Vtx d{ x, y + h, -hw, hh, c, { hw, hh, r, 0.0f } }, e{ x + w, y + h, hw, hh, c, { hw, hh, r, 0.0f } };
    v[0] = a; v[1] = b; v[2] = d; v[3] = d; v[4] = b; v[5] = e;
}

void uStroke(void*, float x, float y, float w, float h, NodColor col, float thickness, float rounding) {
    if (!finite4(x, y, w, h) || w <= 0.0f || h <= 0.0f || col.a <= 0.0f) return;
    Vtx* v = quadSlot();
    if (!v) return;
    const float hw = w * 0.5f, hh = h * 0.5f;
    const float r = std::isfinite(rounding) ? std::clamp(rounding, 0.0f, std::min(hw, hh)) : 0.0f;
    const float t = std::isfinite(thickness) ? std::max(thickness, 1.0f) : 1.0f;
    const uint32_t c = packColor(col);
    const Vtx a{ x, y, -hw, -hh, c, { hw, hh, r, t } }, b{ x + w, y, hw, -hh, c, { hw, hh, r, t } };
    const Vtx d{ x, y + h, -hw, hh, c, { hw, hh, r, t } }, e{ x + w, y + h, hw, hh, c, { hw, hh, r, t } };
    v[0] = a; v[1] = b; v[2] = d; v[3] = d; v[4] = b; v[5] = e;
}

void uLine(void*, float x0, float y0, float x1, float y1, float thickness, NodColor col) {
    if (!finite4(x0, y0, x1, y1) || col.a <= 0.0f) return;
    const float dx = x1 - x0, dy = y1 - y0;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.01f) return;
    Vtx* v = quadSlot();
    if (!v) return;
    const float ht = (std::isfinite(thickness) ? std::max(thickness, 1.0f) : 1.0f) * 0.5f, hl = len * 0.5f;
    const float ux = dx / len, uy = dy / len, nx = -uy, ny = ux;
    const float cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
    const float el = hl + 1.0f, et = ht + 1.0f;               // one pixel wider all round, so the edge is smooth
    const uint32_t c = packColor(col);
    auto mk = [&](float sl, float st) {
        return Vtx{ cx + ux * el * sl + nx * et * st, cy + uy * el * sl + ny * et * st, el * sl, et * st, c, { hl, ht, 0.0f, 0.0f } };
    };
    const Vtx a = mk(-1, -1), b = mk(1, -1), d = mk(-1, 1), e = mk(1, 1);
    v[0] = a; v[1] = b; v[2] = d; v[3] = d; v[4] = b; v[5] = e;
}

// Latin-1 from UTF-8 (anything else is skipped, like ScriptHookVI's font)
inline int nextChar(const unsigned char*& p) {
    const unsigned char c = *p++;
    if (c < 0x80) return c;
    if ((c == 0xC2 || c == 0xC3) && (*p & 0xC0) == 0x80) { const int cp = ((c & 0x1F) << 6) | (*p & 0x3F); ++p; return cp; }
    while ((*p & 0xC0) == 0x80) ++p;
    return -1;
}

float uMeasure(void*, float sizePx, const char* text) {
    if (!text || !std::isfinite(sizePx) || sizePx <= 0.0f) return 0.0f;
    const float s = sizePx / kFontEm;
    float w = 0.0f;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p;) {
        const int cp = nextChar(p);
        if (cp >= 0x20 && cp <= 0xFF) w += g_font.glyph[cp].adv * s;
    }
    return w;
}

void uText(void*, float x, float y, float sizePx, NodColor col, const char* text) {
    if (!text || !*text || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(sizePx) || sizePx <= 0.0f || col.a <= 0.0f) return;
    const float s = sizePx / kFontEm;
    const uint32_t c = packColor(col);
    const Clip clip = curClip();
    float pen = std::floor(x + 0.5f);
    const float top = std::floor(y + 0.5f);
    if (top > clip.y1 || top + sizePx * 1.6f < clip.y0) return;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p;) {
        const int cp = nextChar(p);
        if (cp < 0x20 || cp > 0xFF) continue;
        const Glyph& gl = g_font.glyph[cp];
        if (gl.draw && gl.w > 0.0f) {
            const float gx = pen + gl.xoff * s, gy = top + gl.yoff * s, gw = gl.w * s, gh = gl.h * s;
            if (gx > clip.x1) break;                               // the rest is right of the clip
            if (gx + gw >= clip.x0) {
                Vtx* v = quadSlot();
                if (!v) return;
                const Vtx a{ gx, gy, gl.u0, gl.v0, c, { -1.0f, 0.0f, 0.0f, 0.0f } }, b{ gx + gw, gy, gl.u1, gl.v0, c, { -1.0f, 0.0f, 0.0f, 0.0f } };
                const Vtx d{ gx, gy + gh, gl.u0, gl.v1, c, { -1.0f, 0.0f, 0.0f, 0.0f } }, e{ gx + gw, gy + gh, gl.u1, gl.v1, c, { -1.0f, 0.0f, 0.0f, 0.0f } };
                v[0] = a; v[1] = b; v[2] = d; v[3] = d; v[4] = b; v[5] = e;
            }
        }
        pen += gl.adv * s;
    }
}

void uPush(void*, float x, float y, float w, float h) {
    Clip c{ x, y, x + std::max(0.0f, w), y + std::max(0.0f, h) };
    if (!finite4(c.x0, c.y0, c.x1, c.y1)) c = Clip{ 0.0f, 0.0f, 0.0f, 0.0f };
    const Clip p = curClip();
    c.x0 = std::max(c.x0, p.x0); c.y0 = std::max(c.y0, p.y0);
    c.x1 = std::max(c.x0, std::min(c.x1, p.x1)); c.y1 = std::max(c.y0, std::min(c.y1, p.y1));
    if (g_rec.depth < 64) g_rec.clips[g_rec.depth] = c;
    else g_rec.clips[63] = c;
    ++g_rec.depth;
}

void uPop(void*) {
    if (g_rec.depth > 0) --g_rec.depth;
}

// Icons are ScriptHookVI's own sprites: they stay on its overlay (drawn above this renderer).
void uIcon(void*, NodSprite sprite, float x, float y, float sizePx, NodColor col) {
    if (g_rec.host && g_rec.host->drawIcon) g_rec.host->drawIcon(g_rec.host->user, sprite, x, y, sizePx, col);
}

// ---------------------------------------------------------------------------------------------
// Thumbnails: scripts\ShadesData\thumbs (tools\fetch_thumbnails.ps1). 192 px pictures, 64 per WebP sheet.
// UI thread asks for a picture -> loader thread decodes its sheet (WIC) and cuts the cell out -> present
// thread copies it into a cell of the thumbnail atlas. 256 pictures are kept, least recently shown go first.
// ---------------------------------------------------------------------------------------------
constexpr int kThumbPx = 192, kThumbCols = 16, kThumbCount = kThumbCols * kThumbCols, kThumbAtlas = kThumbPx * kThumbCols;
constexpr int kThumbUploadsPerFrame = 4;

struct ThumbSlot { uint64_t key = 0; uint64_t lastUse = 0; uint8_t state = 0; };   // 0 empty, 1 loading, 2 ready
struct ThumbReq  { uint64_t key; uint32_t pic; int slot; };
struct ThumbDone { int slot; uint64_t key; std::vector<uint8_t> px0, px1; };       // premultiplied BGRA, 192 and 96 px

std::mutex                              g_thMx;
std::condition_variable                 g_thCv;
ThumbSlot                               g_thSlots[kThumbCount];        // under g_thMx
std::unordered_map<uint64_t, int>       g_thMap;                       // under g_thMx
std::unordered_set<uint64_t>            g_thBad;                       // under g_thMx: sheet missing / unreadable
std::vector<ThumbReq>                   g_thReqs;                      // under g_thMx, newest last
std::deque<ThumbDone>                   g_thDone;                      // under g_thMx
std::vector<std::pair<uint64_t, uint32_t>> g_thIndex;                  // sorted, read-only once g_thIndexReady
std::atomic<bool>                       g_thIndexReady{ false };
std::atomic<bool>                       g_thAtlasReady{ false };
std::atomic<bool>                       g_thRun{ false };
std::atomic<uint32_t>                   g_thLoaded{ 0 };
std::thread                             g_thThread;
std::wstring                            g_thDir;

inline uint64_t thumbKey(char kind, uint32_t hash) { return ((uint64_t)(uint8_t)kind << 32) | hash; }

std::wstring thumbsDir() {
    HMODULE m = nullptr;
    wchar_t buf[MAX_PATH];
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&thumbsDir), &m) && m && GetModuleFileNameW(m, buf, MAX_PATH) > 0) {
        std::wstring p(buf);
        const size_t cut = p.find_last_of(L"\\/");
        if (cut != std::wstring::npos) return p.substr(0, cut + 1) + L"ShadesData\\thumbs\\";
    }
    return L"scripts\\ShadesData\\thumbs\\";
}

bool thumbLoadIndex(const std::wstring& dir) {
    FILE* f = _wfopen((dir + L"index.bin").c_str(), L"rb");
    if (!f) return false;
    uint32_t hdr[3]{};
    bool ok = fread(hdr, 4, 3, f) == 3 && hdr[0] == 0x49544853u /* "SHTI" */ && hdr[1] == 1 && hdr[2] > 0 && hdr[2] < 2000000u;
    std::vector<uint32_t> raw;
    if (ok) {
        raw.resize((size_t)hdr[2] * 2);
        ok = fread(raw.data(), 4, raw.size(), f) == raw.size();
    }
    fclose(f);
    if (!ok) return false;
    g_thIndex.clear();
    g_thIndex.reserve(hdr[2]);
    for (uint32_t i = 0; i < hdr[2]; ++i) {
        const uint32_t hash = raw[(size_t)i * 2], kp = raw[(size_t)i * 2 + 1];
        g_thIndex.emplace_back(thumbKey((char)(kp >> 24), hash), kp & 0x00FFFFFFu);
    }
    std::sort(g_thIndex.begin(), g_thIndex.end());
    return true;
}

// -1 = no picture for this asset
int thumbPicture(uint64_t key) {
    if (!g_thIndexReady.load(std::memory_order_acquire)) return -1;
    auto it = std::lower_bound(g_thIndex.begin(), g_thIndex.end(), std::make_pair(key, (uint32_t)0));
    return (it != g_thIndex.end() && it->first == key) ? (int)it->second : -1;
}

const wchar_t* thumbKindDir(char kind) {
    switch (kind) { case 'V': return L"vehicles"; case 'P': return L"peds"; case 'W': return L"weapons"; case 'O': return L"objects"; }
    return nullptr;
}

bool thumbDecodeSheet(IWICImagingFactory* fac, const std::wstring& path, std::vector<uint8_t>& out, UINT& w, UINT& h) {
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* cv = nullptr;
    bool ok = false;
    if (SUCCEEDED(fac->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && dec &&
        SUCCEEDED(dec->GetFrame(0, &fr)) && fr && SUCCEEDED(fr->GetSize(&w, &h)) && w >= 64 && h >= 64 && w <= 4096 && h <= 4096 &&
        SUCCEEDED(fac->CreateFormatConverter(&cv)) && cv &&
        SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        out.resize((size_t)w * h * 4);
        ok = SUCCEEDED(cv->CopyPixels(nullptr, w * 4, (UINT)out.size(), out.data()));
    }
    rel(cv); rel(fr); rel(dec);
    return ok;
}

// Cuts picture `cell` (0..63) out of an 8 x 8 sheet into a 192 px image plus its half-size copy.
void thumbCutCell(const std::vector<uint8_t>& sheet, UINT w, UINT h, int cell, std::vector<uint8_t>& px0, std::vector<uint8_t>& px1) {
    const UINT cw = w / 8, ch = h / 8;
    const UINT ox = (UINT)(cell % 8) * cw, oy = (UINT)(cell / 8) * ch;
    px0.resize((size_t)kThumbPx * kThumbPx * 4);
    for (int y = 0; y < kThumbPx; ++y) {
        const UINT sy = oy + std::min<UINT>(ch - 1, (UINT)((uint64_t)y * ch / kThumbPx));
        if (cw == (UINT)kThumbPx) {
            std::memcpy(&px0[(size_t)y * kThumbPx * 4], &sheet[((size_t)sy * w + ox) * 4], (size_t)kThumbPx * 4);
        } else {
            for (int x = 0; x < kThumbPx; ++x) {
                const UINT sx = ox + std::min<UINT>(cw - 1, (UINT)((uint64_t)x * cw / kThumbPx));
                std::memcpy(&px0[((size_t)y * kThumbPx + x) * 4], &sheet[((size_t)sy * w + sx) * 4], 4);
            }
        }
    }
    const int hw = kThumbPx / 2;
    px1.resize((size_t)hw * hw * 4);
    for (int y = 0; y < hw; ++y)
        for (int x = 0; x < hw; ++x) {
            const uint8_t* a = &px0[((size_t)(y * 2) * kThumbPx + x * 2) * 4];
            const uint8_t* b = a + (size_t)kThumbPx * 4;
            uint8_t* o = &px1[((size_t)y * hw + x) * 4];
            for (int k = 0; k < 4; ++k) o[k] = (uint8_t)((a[k] + a[k + 4] + b[k] + b[k + 4] + 2) / 4);
        }
}

void thumbLoaderMain() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* fac = nullptr;
    try {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) || !fac) {
            GLOG("thumbnails: no image decoder (WIC) - pictures off");
        } else if (!thumbLoadIndex(g_thDir)) {
            GLOG("thumbnails: no index at %ls (run tools\\fetch_thumbnails.ps1) - pictures off", g_thDir.c_str());
        } else {
            GLOG("thumbnails: %zu pictures indexed", g_thIndex.size());
            g_thIndexReady.store(true, std::memory_order_release);
            struct Sheet { uint64_t id = ~0ull; std::vector<uint8_t> px; UINT w = 0, h = 0; uint64_t stamp = 0; };
            Sheet cache[6];
            uint64_t stamp = 0;
            bool loggedFail = false;
            while (g_thRun.load(std::memory_order_acquire)) {
                ThumbReq rq{};
                {
                    std::unique_lock<std::mutex> lk(g_thMx);
                    g_thCv.wait(lk, [] { return !g_thRun.load(std::memory_order_acquire) || !g_thReqs.empty(); });
                    if (!g_thRun.load(std::memory_order_acquire)) break;
                    rq = g_thReqs.back();                       // newest first: what is on screen now
                    g_thReqs.pop_back();
                    ThumbSlot& sl = g_thSlots[rq.slot];
                    if (sl.key != rq.key || sl.state != 1) continue;                    // slot was reused meanwhile
                    if (sl.lastUse + 30 < g_uiFrames.load(std::memory_order_relaxed)) { // scrolled away before its turn
                        g_thMap.erase(rq.key);
                        sl = ThumbSlot{};
                        continue;
                    }
                }
                const char kind = (char)(rq.key >> 32);
                const uint32_t sheetNo = rq.pic / 64;
                const uint64_t id = ((uint64_t)(uint8_t)kind << 32) | sheetNo;
                Sheet* sh = nullptr;
                for (auto& c : cache) if (c.id == id) sh = &c;
                if (!sh) {
                    Sheet* victim = &cache[0];
                    for (auto& c : cache) if (c.stamp < victim->stamp) victim = &c;
                    const wchar_t* kd = thumbKindDir(kind);
                    victim->id = ~0ull;
                    if (kd && thumbDecodeSheet(fac, g_thDir + kd + L"\\" + std::to_wstring(sheetNo) + L".webp", victim->px, victim->w, victim->h)) {
                        victim->id = id;
                        sh = victim;
                    } else if (!loggedFail) {
                        loggedFail = true;
                        GLOG("thumbnails: sheet %ls\\%u.webp missing or unreadable (logged once)", kd ? kd : L"?", sheetNo);
                    }
                }
                ThumbDone dn;
                dn.slot = rq.slot;
                dn.key = rq.key;
                if (sh) {
                    sh->stamp = ++stamp;
                    thumbCutCell(sh->px, sh->w, sh->h, (int)(rq.pic % 64), dn.px0, dn.px1);
                }
                std::lock_guard<std::mutex> lk(g_thMx);
                if (sh) {
                    g_thDone.push_back(std::move(dn));
                } else {
                    ThumbSlot& sl = g_thSlots[rq.slot];
                    if (sl.key == rq.key) { g_thMap.erase(rq.key); sl = ThumbSlot{}; }
                    g_thBad.insert(rq.key);
                }
            }
        }
    } catch (...) {
        GLOG("FAULT in the thumbnail loader thread - pictures off");
    }
    g_thIndexReady.store(false, std::memory_order_release);
    rel(fac);
    if (SUCCEEDED(co)) CoUninitialize();
}

void thumbStartLoader() {
    if (g_thThread.joinable()) return;
    g_thDir = thumbsDir();
    g_thRun.store(true, std::memory_order_release);
    g_thThread = std::thread(thumbLoaderMain);
}

void thumbStopLoader(bool join) {
    g_thRun.store(false, std::memory_order_release);
    g_thIndexReady.store(false, std::memory_order_release);
    g_thCv.notify_all();
    if (g_thThread.joinable()) { if (join) g_thThread.join(); else g_thThread.detach(); }
    if (!join) return;
    std::lock_guard<std::mutex> lk(g_thMx);
    for (auto& sl : g_thSlots) sl = ThumbSlot{};
    g_thMap.clear();
    g_thBad.clear();
    g_thReqs.clear();
    g_thDone.clear();
}

// UI thread. 0 = no picture for this asset, 1 = drawn (or outside the clip), 2 = still loading.
int thumbDraw(char kind, uint32_t hash, float x, float y, float size, float alpha) {
    if (!g_rec.open || !g_thAtlasReady.load(std::memory_order_acquire) || !std::isfinite(x) || !std::isfinite(y) || !(size > 1.0f)) return 0;
    const uint64_t key = thumbKey(kind, hash);
    const int pic = thumbPicture(key);
    if (pic < 0) return 0;
    const Clip c = curClip();
    if (x >= c.x1 || y >= c.y1 || x + size <= c.x0 || y + size <= c.y0) return 1;
    const uint64_t frame = g_uiFrames.load(std::memory_order_relaxed);
    int slot = -1;
    {
        std::lock_guard<std::mutex> lk(g_thMx);
        auto it = g_thMap.find(key);
        if (it != g_thMap.end()) {
            ThumbSlot& sl = g_thSlots[it->second];
            sl.lastUse = frame;
            if (sl.state != 2) return 2;
            slot = it->second;
        } else {
            if (g_thBad.count(key)) return 0;
            int pick = -1;
            uint64_t oldest = ~0ull;
            for (int i = 0; i < kThumbCount; ++i) {
                const ThumbSlot& sl = g_thSlots[i];
                if (sl.state == 0) { pick = i; break; }
                if (sl.state == 2 && sl.lastUse + 2 < frame && sl.lastUse < oldest) { oldest = sl.lastUse; pick = i; }
            }
            if (pick < 0) return 2;                              // every cell is on screen right now
            if (g_thSlots[pick].state == 2) g_thMap.erase(g_thSlots[pick].key);
            g_thSlots[pick] = ThumbSlot{ key, frame, 1 };
            g_thMap[key] = pick;
            g_thReqs.push_back(ThumbReq{ key, (uint32_t)pic, pick });
            g_thCv.notify_one();
            return 2;
        }
    }
    Vtx* v = quadSlot(1);
    if (!v) return 1;
    const float cx = (float)((slot % kThumbCols) * kThumbPx), cy = (float)((slot / kThumbCols) * kThumbPx);
    const float u0 = (cx + 0.5f) / kThumbAtlas, v0 = (cy + 0.5f) / kThumbAtlas;
    const float u1 = (cx + kThumbPx - 0.5f) / kThumbAtlas, v1 = (cy + kThumbPx - 0.5f) / kThumbAtlas;
    const uint32_t col = packColor(NodColor{ 1.0f, 1.0f, 1.0f, alpha });
    const float px = std::floor(x + 0.5f), py = std::floor(y + 0.5f), s = std::floor(size + 0.5f);
    const Vtx a{ px, py, u0, v0, col, { -2.0f, 0.0f, 0.0f, 0.0f } }, b{ px + s, py, u1, v0, col, { -2.0f, 0.0f, 0.0f, 0.0f } };
    const Vtx d{ px, py + s, u0, v1, col, { -2.0f, 0.0f, 0.0f, 0.0f } }, e{ px + s, py + s, u1, v1, col, { -2.0f, 0.0f, 0.0f, 0.0f } };
    v[0] = a; v[1] = b; v[2] = d; v[3] = d; v[4] = b; v[5] = e;
    return 1;
}

// ---------------------------------------------------------------------------------------------
// Renderer (present thread; the worker thread makes the font texture and the pipelines)
// ---------------------------------------------------------------------------------------------
const char* kShaderSrc = R"HLSL(
cbuffer C : register(b0) { float2 invHalf; float2 pad; };
struct VI { float2 p : POSITION; float2 uv : TEXCOORD0; float4 c : COLOR0; float4 ex : TEXCOORD1; };
struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; float4 c : COLOR0; float4 ex : TEXCOORD1; };
VO vs(VI i) {
    VO o;
    o.p  = float4(i.p.x * invHalf.x - 1.0, 1.0 - i.p.y * invHalf.y, 0.0, 1.0);
    o.uv = i.uv;
    o.c  = i.c;
    o.ex = i.ex;
    return o;
}
Texture2D tex : register(t0);
SamplerState smp : register(s0);
float4 ps(VO i) : SV_Target {
    float4 t = tex.Sample(smp, i.uv);
    float4 c = i.c;
    if (i.ex.x < -1.5) {                                   // picture, premultiplied alpha
        float4 o = t * i.c.a;
        o.rgb *= i.c.rgb;
        return o;
    }
    if (i.ex.x < 0.0) {
        c *= t;                                            // glyph
    } else {
        float2 q = abs(i.uv) - i.ex.xy + i.ex.z;           // rounded box distance
        float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - i.ex.z;
        float a = saturate(0.5 - d);
        if (i.ex.w > 0.0) a *= saturate(d + i.ex.w + 0.5);  // outline only
        c.a *= a;
    }
    c.rgb *= c.a;                                          // premultiplied output
    return c;
}
)HLSL";

struct Pso { DXGI_FORMAT fmt; ID3D12PipelineState* pso; };

struct R {
    ID3D12Device*              dev = nullptr;
    ID3D12CommandQueue*        queue = nullptr;     // the game's, AddRef'd while we use it
    ID3D12RootSignature*       rootSig = nullptr;
    ID3DBlob*                  vsBlob = nullptr;
    ID3DBlob*                  psBlob = nullptr;
    ID3D12DescriptorHeap*      rtvHeap = nullptr;
    ID3D12DescriptorHeap*      srvHeap = nullptr;
    ID3D12CommandAllocator*    alloc[kSlots]{};
    ID3D12Resource*            vb[kSlots]{};
    Vtx*                       vbPtr[kSlots]{};
    UINT64                     slotFence[kSlots]{};
    uint64_t                   slotGen[kSlots]{};
    std::vector<Cmd>           slotCmds[kSlots];
    uint32_t                   slotVerts[kSlots]{};
    float                      slotW[kSlots]{}, slotH[kSlots]{};
    ID3D12GraphicsCommandList* list = nullptr;
    ID3D12Fence*               fence = nullptr;
    UINT64                     fenceValue = 0;
    UINT64                     frame = 0;
    // font texture (made by the worker)
    ID3D12Resource*            tex = nullptr;
    ID3D12Resource*            texUpload = nullptr;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT texFoot[kAtlasMips]{};
    bool                       texUploaded = false;
    // thumbnail atlas (made by the worker) + per-slot staging for the pictures copied in this frame
    ID3D12Resource*            thTex = nullptr;
    ID3D12Resource*            thUp[kSlots]{};
    uint8_t*                   thUpPtr[kSlots]{};
    UINT                       srvInc = 0;
    // last seen, for the log
    UINT                       scW = 0, scH = 0, scBuffers = 0;
    DXGI_FORMAT                scFmt = DXGI_FORMAT_UNKNOWN;
    DWORD                      presentTid = 0;
    int                        tidChanges = 0;
    bool                       hookTried = false;
    // list age (UI publish -> drawn)
    double                     ageSum = 0.0;
    uint32_t                   ageCount = 0;
    bool                       ageLogged = false;
} g;

std::mutex        g_psoMx;
std::vector<Pso>  g_psos;                  // under g_psoMx
std::thread       g_worker;
std::atomic<bool> g_workerBusy{ false };
std::atomic<bool> g_texReady{ false };

bool compileShaders() {
    if (g.vsBlob && g.psBlob) return true;
    HMODULE dc = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!dc) { GLOG("d3dcompiler_47.dll not found"); return false; }
    using PFN_D3DCompile = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*,
                                            LPCSTR, LPCSTR, UINT, UINT, ID3DBlob**, ID3DBlob**);
    auto compile = reinterpret_cast<PFN_D3DCompile>(GetProcAddress(dc, "D3DCompile"));
    if (!compile) { GLOG("D3DCompile export missing"); return false; }
    const SIZE_T len = std::strlen(kShaderSrc);
    ID3DBlob* err = nullptr;
    if (FAILED(compile(kShaderSrc, len, "owngfx", nullptr, nullptr, "vs", "vs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &g.vsBlob, &err))) {
        GLOG("VS compile failed: %s", err ? (const char*)err->GetBufferPointer() : "?");
        rel(err);
        return false;
    }
    rel(err);
    if (FAILED(compile(kShaderSrc, len, "owngfx", nullptr, nullptr, "ps", "ps_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &g.psBlob, &err))) {
        GLOG("PS compile failed: %s", err ? (const char*)err->GetBufferPointer() : "?");
        rel(err);
        return false;
    }
    rel(err);
    return true;
}

D3D12_RESOURCE_DESC bufferDesc(UINT64 bytes) {
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = bytes;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return bd;
}

bool createObjects(ID3D12Device* dev, ID3D12CommandQueue* queue) {
    g.dev = dev;     dev->AddRef();
    g.queue = queue; queue->AddRef();
    if (!compileShaders()) return false;

    D3D12_DESCRIPTOR_RANGE range{};
    range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
    range.NumDescriptors = 1;
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[0].Constants.Num32BitValues = 4;
    params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[1].DescriptorTable.NumDescriptorRanges = 1;
    params[1].DescriptorTable.pDescriptorRanges = &range;
    params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC samp{};
    samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    samp.AddressU = samp.AddressV = samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samp.MipLODBias = -0.5f;                         // a little sharper text
    samp.MaxLOD = D3D12_FLOAT32_MAX;
    samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rsd{};
    rsd.NumParameters = 2;
    rsd.pParameters = params;
    rsd.NumStaticSamplers = 1;
    rsd.pStaticSamplers = &samp;
    rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ID3DBlob* sig = nullptr;
    ID3DBlob* err = nullptr;
    if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err)) || !sig) {
        GLOG("root signature serialize failed");
        rel(err);
        return false;
    }
    rel(err);
    const HRESULT hr = dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(&g.rootSig));
    rel(sig);
    if (FAILED(hr)) { GLOG("CreateRootSignature failed 0x%08X", (unsigned)hr); return false; }

    D3D12_DESCRIPTOR_HEAP_DESC hd{};
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    hd.NumDescriptors = 1;
    if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g.rtvHeap)))) { GLOG("RTV heap failed"); return false; }
    hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    hd.NumDescriptors = 2;                           // 0 = font atlas, 1 = thumbnail atlas
    hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g.srvHeap)))) { GLOG("SRV heap failed"); return false; }
    g.srvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    const D3D12_HEAP_PROPERTIES hpUpload{ D3D12_HEAP_TYPE_UPLOAD };
    const D3D12_RANGE noRead{ 0, 0 };
    for (UINT i = 0; i < kSlots; ++i) {
        if (FAILED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g.alloc[i])))) {
            GLOG("CreateCommandAllocator failed");
            return false;
        }
        const D3D12_RESOURCE_DESC bd = bufferDesc((UINT64)sizeof(Vtx) * kMaxVerts);
        if (FAILED(dev->CreateCommittedResource(&hpUpload, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                nullptr, IID_PPV_ARGS(&g.vb[i]))) ||
            FAILED(g.vb[i]->Map(0, &noRead, reinterpret_cast<void**>(&g.vbPtr[i]))) || !g.vbPtr[i]) {
            GLOG("vertex buffer %u failed", i);
            return false;
        }
    }
    if (FAILED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g.alloc[0], nullptr, IID_PPV_ARGS(&g.list)))) {
        GLOG("CreateCommandList failed");
        return false;
    }
    g.list->Close();
    if (FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence)))) { GLOG("CreateFence failed"); return false; }
    return true;
}

// Worker: font texture
bool createFontTexture() {
    if (!g_font.cpuReady && !buildFontCpu()) { GLOG("font atlas failed"); return false; }
    const D3D12_HEAP_PROPERTIES hpUpload{ D3D12_HEAP_TYPE_UPLOAD };
    const D3D12_HEAP_PROPERTIES hpDefault{ D3D12_HEAP_TYPE_DEFAULT };
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = kAtlasW;
    td.Height = kAtlasH;
    td.DepthOrArraySize = 1;
    td.MipLevels = kAtlasMips;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    if (FAILED(g.dev->CreateCommittedResource(&hpDefault, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_COPY_DEST,
                                              nullptr, IID_PPV_ARGS(&g.tex)))) {
        GLOG("font texture create failed");
        return false;
    }
    UINT64 total = 0;
    g.dev->GetCopyableFootprints(&td, 0, kAtlasMips, 0, g.texFoot, nullptr, nullptr, &total);
    const D3D12_RESOURCE_DESC ud = bufferDesc(total);
    const D3D12_RANGE noRead{ 0, 0 };
    uint8_t* up = nullptr;
    if (FAILED(g.dev->CreateCommittedResource(&hpUpload, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ,
                                              nullptr, IID_PPV_ARGS(&g.texUpload))) ||
        FAILED(g.texUpload->Map(0, &noRead, reinterpret_cast<void**>(&up))) || !up) {
        GLOG("font upload buffer failed");
        return false;
    }
    for (int l = 0; l < kAtlasMips; ++l) {
        const int w = kAtlasW >> l, h = kAtlasH >> l;
        for (int y = 0; y < h; ++y)
            std::memcpy(up + g.texFoot[l].Offset + (size_t)y * g.texFoot[l].Footprint.RowPitch, &g_font.mip[l][(size_t)y * w * 4], (size_t)w * 4);
    }
    g.texUpload->Unmap(0, nullptr);
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = td.Format;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = kAtlasMips;
    g.dev->CreateShaderResourceView(g.tex, &sd, g.srvHeap->GetCPUDescriptorHandleForHeapStart());
    g_texReady.store(true, std::memory_order_release);
    return true;
}

// One staged picture: 192 px level (768-byte rows) then 96 px level (rows padded to 512 bytes)
constexpr UINT kThStage0 = (UINT)kThumbPx * 4 * kThumbPx;                 // 147456
constexpr UINT kThPitch1 = 512;
constexpr UINT kThStage1 = kThPitch1 * (kThumbPx / 2);                     // 49152
constexpr UINT kThStage  = kThStage0 + kThStage1;                          // 196608 (multiple of 512)

// Worker: thumbnail atlas. Failing here only switches the pictures off.
bool createThumbAtlas() {
    const D3D12_HEAP_PROPERTIES hpUpload{ D3D12_HEAP_TYPE_UPLOAD };
    const D3D12_HEAP_PROPERTIES hpDefault{ D3D12_HEAP_TYPE_DEFAULT };
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = kThumbAtlas;
    td.Height = kThumbAtlas;
    td.DepthOrArraySize = 1;
    td.MipLevels = 2;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    if (FAILED(g.dev->CreateCommittedResource(&hpDefault, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                              nullptr, IID_PPV_ARGS(&g.thTex)))) {
        GLOG("thumbnails: atlas texture failed - pictures off");
        return false;
    }
    const D3D12_RANGE noRead{ 0, 0 };
    for (UINT i = 0; i < kSlots; ++i) {
        const D3D12_RESOURCE_DESC ud = bufferDesc((UINT64)kThStage * kThumbUploadsPerFrame);
        if (FAILED(g.dev->CreateCommittedResource(&hpUpload, D3D12_HEAP_FLAG_NONE, &ud, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                  nullptr, IID_PPV_ARGS(&g.thUp[i]))) ||
            FAILED(g.thUp[i]->Map(0, &noRead, reinterpret_cast<void**>(&g.thUpPtr[i]))) || !g.thUpPtr[i]) {
            GLOG("thumbnails: staging buffer failed - pictures off");
            return false;
        }
    }
    D3D12_SHADER_RESOURCE_VIEW_DESC sd{};
    sd.Format = td.Format;
    sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    sd.Texture2D.MipLevels = 2;
    D3D12_CPU_DESCRIPTOR_HANDLE h = g.srvHeap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += g.srvInc;
    g.dev->CreateShaderResourceView(g.thTex, &sd, h);
    g_thAtlasReady.store(true, std::memory_order_release);
    return true;
}

// Worker: pipeline for one back buffer format (this is the 3-4 s step that must not run on the present thread)
bool createPso(DXGI_FORMAT fmt) {
    static const D3D12_INPUT_ELEMENT_DESC layout[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,     0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
    };
    D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
    d.pRootSignature = g.rootSig;
    d.VS = { g.vsBlob->GetBufferPointer(), g.vsBlob->GetBufferSize() };
    d.PS = { g.psBlob->GetBufferPointer(), g.psBlob->GetBufferSize() };
    auto& bt = d.BlendState.RenderTarget[0];
    bt.BlendEnable = TRUE;
    bt.SrcBlend = D3D12_BLEND_ONE;               // premultiplied alpha
    bt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    bt.BlendOp = D3D12_BLEND_OP_ADD;
    bt.SrcBlendAlpha = D3D12_BLEND_ONE;
    bt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    bt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    bt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    d.SampleMask = UINT_MAX;
    d.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    d.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    d.RasterizerState.DepthClipEnable = TRUE;
    d.InputLayout = { layout, 4 };
    d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    d.NumRenderTargets = 1;
    d.RTVFormats[0] = fmt;
    d.SampleDesc.Count = 1;
    ID3D12PipelineState* pso = nullptr;
    const double t0 = nowMs();
    const HRESULT hr = g.dev->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pso));
    if (FAILED(hr) || !pso) { GLOG("pipeline for back buffer format %d failed 0x%08X", (int)fmt, (unsigned)hr); return false; }
    {
        std::lock_guard<std::mutex> lk(g_psoMx);
        g_psos.push_back({ fmt, pso });
    }
    GLOG("pipeline for back buffer format %d ready (%.0f ms, in the background)", (int)fmt, nowMs() - t0);
    return true;
}

void workerMain(DXGI_FORMAT fmt) {
    bool ok = false;
    try {
        ok = (g_texReady.load() || createFontTexture()) && createPso(fmt);
        if (ok && !g_thAtlasReady.load() && !g.thTex && createThumbAtlas()) thumbStartLoader();
    } catch (...) {
        ok = false;
        GLOG("FAULT in the renderer's worker thread");
    }
    if (!ok) {
        stopWith("could not prepare the font or the pipeline");
    } else if (!g_dead.load()) {
        g_stage.store((int)Stage::Ready, std::memory_order_release);
        g_ready.store(true, std::memory_order_release);
    }
    g_workerBusy.store(false, std::memory_order_release);
}

void launchWorker(DXGI_FORMAT fmt) {
    if (g_workerBusy.exchange(true, std::memory_order_acq_rel)) return;
    if (g_worker.joinable()) g_worker.join();          // the earlier run has finished (busy was false)
    g_worker = std::thread(workerMain, fmt);
}

ID3D12PipelineState* psoFor(DXGI_FORMAT fmt) {
    std::lock_guard<std::mutex> lk(g_psoMx);
    for (auto& p : g_psos) if (p.fmt == fmt) return p.pso;
    return nullptr;
}

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to, UINT sub = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = sub;
    b.Transition.StateBefore = from;
    b.Transition.StateAfter = to;
    return b;
}

void releaseObjects() {
    if (g.fence && g.fenceValue && g.fence->GetCompletedValue() < g.fenceValue) {
        HANDLE ev = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (ev) {
            if (SUCCEEDED(g.fence->SetEventOnCompletion(g.fenceValue, ev))) WaitForSingleObject(ev, 2000);
            CloseHandle(ev);
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_psoMx);
        for (auto& p : g_psos) rel(p.pso);
        g_psos.clear();
    }
    rel(g.list);
    for (UINT i = 0; i < kSlots; ++i) {
        if (g.vb[i] && g.vbPtr[i]) g.vb[i]->Unmap(0, nullptr);
        g.vbPtr[i] = nullptr;
        rel(g.vb[i]);
        rel(g.alloc[i]);
    }
    rel(g.tex);
    rel(g.texUpload);
    rel(g.thTex);
    for (UINT i = 0; i < kSlots; ++i) {
        if (g.thUp[i] && g.thUpPtr[i]) g.thUp[i]->Unmap(0, nullptr);
        g.thUpPtr[i] = nullptr;
        rel(g.thUp[i]);
    }
    rel(g.rtvHeap);
    rel(g.srvHeap);
    rel(g.rootSig);
    rel(g.fence);
    rel(g.vsBlob);
    rel(g.psBlob);
    rel(g.queue);
    rel(g.dev);
    g = R{};
    g_texReady.store(false, std::memory_order_release);
    g_thAtlasReady.store(false, std::memory_order_release);
}

void drawFrame(IDXGISwapChain3* sc) {
    if (g.dev->GetDeviceRemovedReason() != S_OK) { stopWith("the game's graphics device reported an error"); return; }

    ID3D12Resource* bb = nullptr;
    if (FAILED(sc->GetBuffer(sc->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&bb))) || !bb) return;
    struct BbGuard { ID3D12Resource*& p; ~BbGuard() { if (p) p->Release(); } } bbGuard{ bb };
    const D3D12_RESOURCE_DESC bd = bb->GetDesc();
    if (bd.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || bd.SampleDesc.Count != 1 || !bd.Width || !bd.Height) return;

    ID3D12PipelineState* pso = psoFor(bd.Format);
    if (!pso) { launchWorker(bd.Format); return; }             // another back buffer format (HDR switch): made in the background
    if (!g_texReady.load(std::memory_order_acquire)) return;

    const UINT slot = (UINT)(g.frame % kSlots);
    if (g.fence->GetCompletedValue() < g.slotFence[slot]) {      // GPU still busy with this slot: skip, never stall
        g_skippedBusy.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    // Latest UI frame -> this slot's vertex buffer (skipped when the slot already holds it)
    {
        std::lock_guard<std::mutex> lk(g_listMx);
        if (!g_readyValid) return;
        const double age = nowMs() - g_readyList.madeMs;
        if (age > kListMaxAgeMs) return;
        if (g.slotGen[slot] != g_readyGen) {
            const uint32_t n = (uint32_t)std::min<size_t>(g_readyList.verts.size(), kMaxVerts);
            if (n) std::memcpy(g.vbPtr[slot], g_readyList.verts.data(), (size_t)n * sizeof(Vtx));
            g.slotCmds[slot] = g_readyList.cmds;
            g.slotVerts[slot] = n;
            g.slotW[slot] = g_readyList.w;
            g.slotH[slot] = g_readyList.h;
            g.slotGen[slot] = g_readyGen;
        }
        g.ageSum += age;
        ++g.ageCount;
    }
    const uint32_t nVerts = g.slotVerts[slot];
    const float uiW = g.slotW[slot], uiH = g.slotH[slot];
    if (!nVerts || uiW < 16.0f || uiH < 16.0f) return;

    if (FAILED(g.alloc[slot]->Reset())) return;
    if (FAILED(g.list->Reset(g.alloc[slot], pso))) return;

    if (!g.texUploaded) {
        for (UINT l = 0; l < (UINT)kAtlasMips; ++l) {
            D3D12_TEXTURE_COPY_LOCATION dst{};
            dst.pResource = g.tex;
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = l;
            D3D12_TEXTURE_COPY_LOCATION src{};
            src.pResource = g.texUpload;
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = g.texFoot[l];
            g.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        }
        const auto b = transition(g.tex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        g.list->ResourceBarrier(1, &b);
        g.texUploaded = true;
    }

    // Pictures the loader finished: a few per frame into their atlas cells (usable from the next UI frame)
    if (g_thAtlasReady.load(std::memory_order_acquire)) {
        ThumbDone done[kThumbUploadsPerFrame];
        int nDone = 0;
        {
            std::lock_guard<std::mutex> lk(g_thMx);
            while (nDone < kThumbUploadsPerFrame && !g_thDone.empty()) {
                ThumbDone& f = g_thDone.front();
                const bool ok = f.slot >= 0 && f.slot < kThumbCount && g_thSlots[f.slot].key == f.key && g_thSlots[f.slot].state == 1 &&
                                f.px0.size() == (size_t)kThStage0 && f.px1.size() == (size_t)(kThumbPx / 2) * (kThumbPx / 2) * 4;
                if (ok) done[nDone++] = std::move(f);
                g_thDone.pop_front();
            }
        }
        if (nDone > 0) {
            const auto toCopy = transition(g.thTex, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
            g.list->ResourceBarrier(1, &toCopy);
            for (int i = 0; i < nDone; ++i) {
                uint8_t* base = g.thUpPtr[slot] + (size_t)i * kThStage;
                std::memcpy(base, done[i].px0.data(), kThStage0);
                const int hw = kThumbPx / 2;
                for (int y = 0; y < hw; ++y) std::memcpy(base + kThStage0 + (size_t)y * kThPitch1, &done[i].px1[(size_t)y * hw * 4], (size_t)hw * 4);
                const UINT cx = (UINT)(done[i].slot % kThumbCols) * kThumbPx, cy = (UINT)(done[i].slot / kThumbCols) * kThumbPx;
                for (UINT l = 0; l < 2; ++l) {
                    D3D12_TEXTURE_COPY_LOCATION dst{};
                    dst.pResource = g.thTex;
                    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
                    dst.SubresourceIndex = l;
                    D3D12_TEXTURE_COPY_LOCATION src{};
                    src.pResource = g.thUp[slot];
                    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    src.PlacedFootprint.Offset = (UINT64)i * kThStage + (l ? kThStage0 : 0);
                    src.PlacedFootprint.Footprint.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                    src.PlacedFootprint.Footprint.Width = (UINT)kThumbPx >> l;
                    src.PlacedFootprint.Footprint.Height = (UINT)kThumbPx >> l;
                    src.PlacedFootprint.Footprint.Depth = 1;
                    src.PlacedFootprint.Footprint.RowPitch = l ? kThPitch1 : (UINT)kThumbPx * 4;
                    g.list->CopyTextureRegion(&dst, cx >> l, cy >> l, 0, &src, nullptr);
                }
            }
            const auto toSrv = transition(g.thTex, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            g.list->ResourceBarrier(1, &toSrv);
            std::lock_guard<std::mutex> lk(g_thMx);
            for (int i = 0; i < nDone; ++i)
                if (g_thSlots[done[i].slot].key == done[i].key && g_thSlots[done[i].slot].state == 1) g_thSlots[done[i].slot].state = 2;
            g_thLoaded.fetch_add((uint32_t)nDone, std::memory_order_relaxed);
        }
    }

    const auto toRt = transition(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
    g.list->ResourceBarrier(1, &toRt);
    D3D12_RENDER_TARGET_VIEW_DESC rvd{};
    rvd.Format = bd.Format;
    rvd.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = g.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    g.dev->CreateRenderTargetView(bb, &rvd, rtv);

    const float W = (float)bd.Width, H = (float)bd.Height;
    const float sx = W / uiW, sy = H / uiH;
    const D3D12_VIEWPORT vp{ 0.0f, 0.0f, W, H, 0.0f, 1.0f };
    const float consts[4] = { 2.0f / uiW, 2.0f / uiH, 0.0f, 0.0f };
    D3D12_VERTEX_BUFFER_VIEW vbv{};
    vbv.BufferLocation = g.vb[slot]->GetGPUVirtualAddress();
    vbv.SizeInBytes = nVerts * (UINT)sizeof(Vtx);
    vbv.StrideInBytes = sizeof(Vtx);
    ID3D12DescriptorHeap* heaps[] = { g.srvHeap };
    g.list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    g.list->RSSetViewports(1, &vp);
    g.list->SetGraphicsRootSignature(g.rootSig);
    g.list->SetDescriptorHeaps(1, heaps);
    g.list->SetGraphicsRoot32BitConstants(0, 4, consts, 0);
    const D3D12_GPU_DESCRIPTOR_HANDLE srv0 = g.srvHeap->GetGPUDescriptorHandleForHeapStart();
    g.list->SetGraphicsRootDescriptorTable(1, srv0);
    g.list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g.list->IASetVertexBuffers(0, 1, &vbv);
    uint32_t boundTex = 0;
    for (const Cmd& c : g.slotCmds[slot]) {
        if (!c.count || c.first >= nVerts) continue;
        if (c.tex != boundTex) {
            if (c.tex == 1 && !g.thTex) continue;
            D3D12_GPU_DESCRIPTOR_HANDLE h = srv0;
            h.ptr += (UINT64)(c.tex == 1 ? 1 : 0) * g.srvInc;
            g.list->SetGraphicsRootDescriptorTable(1, h);
            boundTex = c.tex;
        }
        const uint32_t cnt = std::min(c.count, nVerts - c.first);
        D3D12_RECT sr;
        sr.left   = (LONG)std::clamp(std::floor(c.x0 * sx), 0.0f, W);
        sr.top    = (LONG)std::clamp(std::floor(c.y0 * sy), 0.0f, H);
        sr.right  = (LONG)std::clamp(std::ceil(c.x1 * sx), 0.0f, W);
        sr.bottom = (LONG)std::clamp(std::ceil(c.y1 * sy), 0.0f, H);
        if (sr.right <= sr.left || sr.bottom <= sr.top) continue;
        g.list->RSSetScissorRects(1, &sr);
        g.list->DrawInstanced(cnt, 1, c.first, 0);
    }
    const auto toPresent = transition(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
    g.list->ResourceBarrier(1, &toPresent);
    if (FAILED(g.list->Close())) { stopWith("command list failed to close"); return; }

    ID3D12CommandList* lists[] = { g.list };
    g.queue->ExecuteCommandLists(1, lists);
    const UINT64 v = ++g.fenceValue;
    g.queue->Signal(g.fence, v);
    g.slotFence[slot] = v;
    ++g.frame;
    const uint64_t drawn = g_drawn.fetch_add(1, std::memory_order_relaxed) + 1;
    if (drawn == 1)
        GLOG("first UI frame drawn (%llux%u format %d, UI %0.fx%.0f, %u vertices, present thread %lu)", (unsigned long long)bd.Width, bd.Height,
             (int)bd.Format, uiW, uiH, nVerts, GetCurrentThreadId());
    if (!g.ageLogged && g.ageCount >= 1200) {
        g.ageLogged = true;
        GLOG("timing: %llu UI frames for %llu presents drawn, a UI frame is %.2f ms old on average when it is drawn, %llu presents skipped (GPU busy)",
             (unsigned long long)g_uiFrames.load(), (unsigned long long)drawn, g.ageSum / g.ageCount, (unsigned long long)g_skippedBusy.load());
    }
}

void frame(void* ctx) {
    if (!ctx) return;
    const uint64_t n = g_presents.fetch_add(1, std::memory_order_relaxed) + 1;

    if (g.queue) {                                              // locked: draw when the UI has published a frame
        if (!g_ready.load(std::memory_order_acquire)) return;
        {
            std::lock_guard<std::mutex> lk(g_listMx);
            if (!g_readyValid) return;                          // Studio closed: nothing else happens here
        }
        IDXGISwapChain3* sc = nullptr;
        if (FAILED(static_cast<IUnknown*>(ctx)->QueryInterface(IID_PPV_ARGS(&sc))) || !sc) return;
        struct ScGuard { IDXGISwapChain3*& p; ~ScGuard() { if (p) p->Release(); } } scGuard{ sc };
        const DWORD tid = GetCurrentThreadId();
        if (tid != g.presentTid) {
            if (g.tidChanges++ < 6) GLOG("present callback now on thread %lu (was %lu)", tid, g.presentTid);
            g.presentTid = tid;
        }
        drawFrame(sc);
        return;
    }

    IDXGISwapChain3* sc = nullptr;
    if (FAILED(static_cast<IUnknown*>(ctx)->QueryInterface(IID_PPV_ARGS(&sc))) || !sc) {
        stopWith("present callback did not give a swap chain");
        return;
    }
    struct ScGuard { IDXGISwapChain3*& p; ~ScGuard() { if (p) p->Release(); } } scGuard{ sc };
    const DWORD tid = GetCurrentThreadId();
    g.presentTid = tid;

    DXGI_SWAP_CHAIN_DESC1 desc{};
    if (FAILED(sc->GetDesc1(&desc))) return;
    if (desc.Width != g.scW || desc.Height != g.scH || desc.Format != g.scFmt || desc.BufferCount != g.scBuffers) {
        GLOG("swap chain %p: %ux%u format %d buffers %u", ctx, desc.Width, desc.Height, (int)desc.Format, desc.BufferCount);
        g.scW = desc.Width; g.scH = desc.Height; g.scFmt = desc.Format; g.scBuffers = desc.BufferCount;
    }

    if (!g.hookTried) {
        g.hookTried = true;
        if (!installQueueHook()) { stopWith("could not watch the game's command queues"); return; }
        g_stage.store((int)Stage::FindQueue, std::memory_order_release);
    }

    ID3D12CommandQueue* q = g_shviQueue.load(std::memory_order_acquire);
    const uint32_t stable = g_shviStable.load(std::memory_order_acquire);
    if (!q || stable < 90) {
        if (n >= 3600) { removeQueueHook(true); stopWith("the present queue was not found"); }
        return;
    }
    if (g_shviChanges.load(std::memory_order_acquire) > 1) {
        removeQueueHook(true);
        stopWith("the present path uses more than one queue");
        return;
    }
    // Lock: the hook comes out first, so nothing of ours sits in the game's submit path while drawing.
    removeQueueHook(true);
    ID3D12Device* qDev = nullptr;
    if (FAILED(q->GetDevice(IID_PPV_ARGS(&qDev))) || !qDev) { stopWith("queue has no device"); return; }
    GLOG("present queue %p locked after %u submits (device %p, present thread %lu); watch hook removed", (void*)q, stable, (void*)qDev, tid);
    const bool ok = createObjects(qDev, q);
    qDev->Release();
    if (!ok) { stopWith("could not create the renderer's objects"); return; }
    g_stage.store((int)Stage::Preparing, std::memory_order_release);
    launchWorker(desc.Format);
}

int faultFilter(unsigned long code) {
    GLOG("FAULT 0x%08lX in the present callback", code);
    return EXCEPTION_EXECUTE_HANDLER;
}

void presentCallback(void* ctx) {
    g_cbInFlight.fetch_add(1, std::memory_order_acq_rel);
    if (g_mode.load(std::memory_order_acquire) != 0 && !g_dead.load(std::memory_order_acquire) &&
        !g_frameBusy.exchange(true, std::memory_order_acq_rel)) {
        __try {
            frame(ctx);
        } __except (faultFilter(GetExceptionCode())) {
            g_ready.store(false, std::memory_order_release);
            g_reason.store("fault in the renderer", std::memory_order_release);
            g_stage.store((int)Stage::Stopped, std::memory_order_release);
            g_dead.store(true, std::memory_order_release);
        }
        g_frameBusy.store(false, std::memory_order_release);
    }
    g_cbInFlight.fetch_sub(1, std::memory_order_acq_rel);
}

void start() {
    HMODULE shvi = GetModuleHandleW(L"ScriptHookVI.dll");
    if (!shvi) { stopWith("ScriptHookVI.dll not found"); return; }
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(shvi);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(reinterpret_cast<const uint8_t*>(shvi) + dos->e_lfanew);
    g_shviLo = (uintptr_t)shvi;
    g_shviHi = g_shviLo + nt->OptionalHeader.SizeOfImage;

    for (auto& r : g_queues) { r.q = nullptr; r.type = -1; r.hits = 0; r.shviHits = 0; }
    g_shviQueue = nullptr; g_shviStable = 0; g_shviChanges = 0; g_shviTid = 0; g_walks = 0;
    g_presents = 0; g_drawn = 0; g_skippedBusy = 0; g_uiFrames = 0; g_droppedQuads = 0;
    g_reason.store("", std::memory_order_release);
    g_stage.store((int)Stage::WaitPresent, std::memory_order_release);
    GLOG("==== start ====");
    g_mode.store(1, std::memory_order_release);
    presentCallbackRegister(&presentCallback);
    g_registered.store(true, std::memory_order_release);
}

void stop() {
    g_ready.store(false, std::memory_order_release);
    g_mode.store(0, std::memory_order_release);
    if (g_registered.exchange(false, std::memory_order_acq_rel)) presentCallbackUnregister(&presentCallback);
    for (int i = 0; i < 300 && g_cbInFlight.load(std::memory_order_acquire) > 0; ++i) Sleep(1);
    removeQueueHook(true);
    if (g_worker.joinable()) g_worker.join();
    thumbStopLoader(true);
    {
        std::lock_guard<std::mutex> lk(g_listMx);
        g_readyValid = false;
    }
    const uint64_t drawn = g_drawn.load(), presents = g_presents.load(), busy = g_skippedBusy.load();
    const double age = g.ageCount ? g.ageSum / g.ageCount : 0.0;
    releaseObjects();
    GLOG("stopped: %llu presents, %llu drawn, %llu skipped (GPU busy), %llu UI frames, UI frame age %.2f ms, %u quads dropped", (unsigned long long)presents,
         (unsigned long long)drawn, (unsigned long long)busy, (unsigned long long)g_uiFrames.load(), age, g_droppedQuads.load());
    if (!g_dead.load()) g_stage.store((int)Stage::Off, std::memory_order_release);
}

} // namespace

// ---------------------------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------------------------
void tick(int& mode) {
    if (mode < 0 || mode > 1) mode = 0;
    if (g_dead.load(std::memory_order_acquire) && g_tickMode == 0) { mode = 0; return; }
    const int want = g_dead.load(std::memory_order_acquire) ? 0 : mode;
    if (want == g_tickMode) { mode = want; return; }
    if (g_tickMode != 0) stop();
    g_tickMode = want;
    mode = want;
    if (want != 0) start();
}

void shutdown() {
    if (g_tickMode != 0 || g_registered.load()) stop();
    g_tickMode = 0;
}

void emergencyStop() {
    g_ready.store(false, std::memory_order_release);
    g_mode.store(0, std::memory_order_release);
    if (g_registered.exchange(false, std::memory_order_acq_rel)) presentCallbackUnregister(&presentCallback);
    removeQueueHook(false);
    if (g_worker.joinable()) g_worker.detach();     // no join under the loader lock
    thumbStopLoader(false);
}

void status(char* buf, int len) {
    if (!buf || len <= 0) return;
    switch ((Stage)g_stage.load(std::memory_order_acquire)) {
        case Stage::Off:         std::snprintf(buf, (size_t)len, "Off"); break;
        case Stage::WaitPresent: std::snprintf(buf, (size_t)len, "Waiting for the first frame"); break;
        case Stage::FindQueue:   std::snprintf(buf, (size_t)len, "Finding the present queue"); break;
        case Stage::Preparing:   std::snprintf(buf, (size_t)len, "Preparing font and pipeline (a few seconds)"); break;
        case Stage::Ready:       std::snprintf(buf, (size_t)len, "Ready: %llu frames drawn, last frame %u vertices%s", (unsigned long long)g_drawn.load(),
                                               g_lastVerts.load(), g_droppedQuads.load() ? " (some dropped)" : ""); break;
        case Stage::Stopped:     std::snprintf(buf, (size_t)len, "Stopped: %s (using the classic overlay)", g_reason.load()); break;
    }
}

bool uiReady() {
    return g_ready.load(std::memory_order_acquire) && !g_dead.load(std::memory_order_acquire);
}

const NodDrawApi* beginUi(const NodDrawApi* host, float screenW, float screenH) {
    if (!g_uiApi.fillRect) {
        g_uiApi.user = nullptr;
        g_uiApi.fillRect = uFill;       g_uiApi.strokeRect = uStroke;
        g_uiApi.drawText = uText;       g_uiApi.measureText = uMeasure;
        g_uiApi.pushClip = uPush;       g_uiApi.popClip = uPop;
        g_uiApi.drawIcon = uIcon;       g_uiApi.drawLine = uLine;
    }
    g_rec.host = host;
    g_rec.depth = 0;
    g_rec.dropped = 0;
    g_rec.list.verts.clear();
    g_rec.list.cmds.clear();
    g_rec.list.w = (std::isfinite(screenW) && screenW > 16.0f) ? screenW : 1920.0f;
    g_rec.list.h = (std::isfinite(screenH) && screenH > 16.0f) ? screenH : 1080.0f;
    g_rec.open = true;
    return &g_uiApi;
}

void endUi() {
    if (!g_rec.open) return;
    g_rec.open = false;
    g_rec.host = nullptr;
    g_rec.list.madeMs = nowMs();
    g_lastVerts.store((uint32_t)g_rec.list.verts.size(), std::memory_order_relaxed);
    if (g_rec.dropped) {
        if (g_droppedQuads.fetch_add(g_rec.dropped, std::memory_order_relaxed) == 0)
            GLOG("vertex buffer full: %u quads dropped in one frame (cap %u vertices)", g_rec.dropped, kMaxVerts);
    }
    g_uiFrames.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(g_listMx);
    std::swap(g_readyList, g_rec.list);       // the old ready list's storage is reused for the next frame
    ++g_readyGen;
    g_readyValid = true;
}

bool thumbsReady() {
    return g_rec.open && g_thAtlasReady.load(std::memory_order_acquire) && g_thIndexReady.load(std::memory_order_acquire);
}

bool hasThumb(char kind, uint32_t hash) {
    return thumbPicture(thumbKey(kind, hash)) >= 0;
}

int drawThumb(char kind, uint32_t hash, float x, float y, float size, float alpha) {
    return thumbDraw(kind, hash, x, y, size, alpha);
}

void clearUi() {
    g_rec.open = false;
    std::lock_guard<std::mutex> lk(g_listMx);
    g_readyValid = false;
}

} // namespace shades::engine::own_gfx
