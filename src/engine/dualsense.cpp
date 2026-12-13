// Native DualSense / DualShock 4 reader over raw HID. See dualsense.h.
// Report layouts follow the public Linux hid-playstation driver / SDL descriptions:
//   DualSense full  : sticks 0-3, L2 4, R2 5, seq 6, buttons 7-9, touch points at 32 (USB data = buf+1, BT 0x31 = buf+2)
//   DS4 / short     : sticks 0-3, buttons 4-6, L2 7, R2 8 (DS4 USB 0x01 = buf+1, DS4 BT 0x11 = buf+3, short BT 0x01 = buf+1)
//   DS4 touch       : count at 32, first touch report: stamp 33, points at 34 and 38
//   buttons[0]: hat low nibble, 0x10 square, 0x20 cross, 0x40 circle, 0x80 triangle
//   buttons[1]: 0x01 L1, 0x02 R1, 0x04 L2, 0x08 R2, 0x10 create/share, 0x20 options, 0x40 L3, 0x80 R3
//   buttons[2]: 0x01 PS, 0x02 touchpad click, 0x04 mute (DualSense)
//   touch point: [0] bit7 = NOT touching, bits0-6 id; x = [1] | ([2] & 0x0F) << 8; y = [2] >> 4 | [3] << 4

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>

#include "engine/dualsense.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace shades::engine::dualsense {
namespace {

// ---- hid.dll / setupapi.dll, loaded on demand (no extra link libraries) ----
using HidD_GetHidGuid_t         = void(__stdcall*)(LPGUID);
using HidD_GetAttributes_t      = BOOLEAN(__stdcall*)(HANDLE, PHIDD_ATTRIBUTES);
using HidD_GetPreparsedData_t   = BOOLEAN(__stdcall*)(HANDLE, PHIDP_PREPARSED_DATA*);
using HidD_FreePreparsedData_t  = BOOLEAN(__stdcall*)(PHIDP_PREPARSED_DATA);
using HidP_GetCaps_t            = NTSTATUS(__stdcall*)(PHIDP_PREPARSED_DATA, PHIDP_CAPS);
using HidD_GetFeature_t         = BOOLEAN(__stdcall*)(HANDLE, PVOID, ULONG);
using SetupDiGetClassDevsW_t    = HDEVINFO(WINAPI*)(const GUID*, PCWSTR, HWND, DWORD);
using SetupDiEnumDeviceInterfaces_t = BOOL(WINAPI*)(HDEVINFO, PSP_DEVINFO_DATA, const GUID*, DWORD, PSP_DEVICE_INTERFACE_DATA);
using SetupDiGetDeviceInterfaceDetailW_t = BOOL(WINAPI*)(HDEVINFO, PSP_DEVICE_INTERFACE_DATA, PSP_DEVICE_INTERFACE_DETAIL_DATA_W, DWORD, PDWORD, PSP_DEVINFO_DATA);
using SetupDiDestroyDeviceInfoList_t = BOOL(WINAPI*)(HDEVINFO);

struct Api {
    bool ok = false;
    HidD_GetHidGuid_t getHidGuid = nullptr;
    HidD_GetAttributes_t getAttributes = nullptr;
    HidD_GetPreparsedData_t getPreparsed = nullptr;
    HidD_FreePreparsedData_t freePreparsed = nullptr;
    HidP_GetCaps_t getCaps = nullptr;
    HidD_GetFeature_t getFeature = nullptr;
    SetupDiGetClassDevsW_t classDevs = nullptr;
    SetupDiEnumDeviceInterfaces_t enumIfaces = nullptr;
    SetupDiGetDeviceInterfaceDetailW_t ifaceDetail = nullptr;
    SetupDiDestroyDeviceInfoList_t destroyList = nullptr;
};

Api loadApi() {
    Api a;
    HMODULE hid = LoadLibraryW(L"hid.dll");
    HMODULE sa = LoadLibraryW(L"setupapi.dll");
    if (!hid || !sa) return a;
    a.getHidGuid    = reinterpret_cast<HidD_GetHidGuid_t>(GetProcAddress(hid, "HidD_GetHidGuid"));
    a.getAttributes = reinterpret_cast<HidD_GetAttributes_t>(GetProcAddress(hid, "HidD_GetAttributes"));
    a.getPreparsed  = reinterpret_cast<HidD_GetPreparsedData_t>(GetProcAddress(hid, "HidD_GetPreparsedData"));
    a.freePreparsed = reinterpret_cast<HidD_FreePreparsedData_t>(GetProcAddress(hid, "HidD_FreePreparsedData"));
    a.getCaps       = reinterpret_cast<HidP_GetCaps_t>(GetProcAddress(hid, "HidP_GetCaps"));
    a.getFeature    = reinterpret_cast<HidD_GetFeature_t>(GetProcAddress(hid, "HidD_GetFeature"));
    a.classDevs     = reinterpret_cast<SetupDiGetClassDevsW_t>(GetProcAddress(sa, "SetupDiGetClassDevsW"));
    a.enumIfaces    = reinterpret_cast<SetupDiEnumDeviceInterfaces_t>(GetProcAddress(sa, "SetupDiEnumDeviceInterfaces"));
    a.ifaceDetail   = reinterpret_cast<SetupDiGetDeviceInterfaceDetailW_t>(GetProcAddress(sa, "SetupDiGetDeviceInterfaceDetailW"));
    a.destroyList   = reinterpret_cast<SetupDiDestroyDeviceInfoList_t>(GetProcAddress(sa, "SetupDiDestroyDeviceInfoList"));
    a.ok = a.getHidGuid && a.getAttributes && a.getPreparsed && a.freePreparsed && a.getCaps && a.classDevs && a.enumIfaces &&
           a.ifaceDetail && a.destroyList;
    return a;
}

constexpr uint16_t kSonyVid = 0x054C;
int modelFor(uint16_t vid, uint16_t pid) {
    if (vid != kSonyVid) return None;
    switch (pid) {
        case 0x0CE6: return DualSense;
        case 0x0DF2: return DualSenseEdge;
        case 0x05C4: case 0x09CC: case 0x0BA0: return DualShock4;
        default: return None;
    }
}

// ---- shared state ----
SRWLOCK          g_lock = SRWLOCK_INIT;
State            g_cur;                       // guarded by g_lock
std::atomic<bool> g_finished{ false };        // shut down for good (no restart on a late poll)
const State* volatile g_test = nullptr;       // off-game harness source
std::atomic<bool> g_started{ false };
std::atomic<bool> g_stopping{ false };
HANDLE           g_thread = nullptr;
HANDLE           g_stopEvent = nullptr;
std::atomic<HANDLE> g_dev{ nullptr };         // open device (for CancelIoEx from emergencyStop)
char             g_desc[64] = "none";

void publish(const State& s) {
    AcquireSRWLockExclusive(&g_lock);
    g_cur = s;
    const char* m = s.model == DualSenseEdge ? "DualSense Edge" : (s.model == DualShock4 ? "DualShock 4" : "DualSense");
    if (s.connected) std::snprintf(g_desc, sizeof(g_desc), "%s (%s)", m, s.bluetooth ? "Bluetooth" : "USB");
    else std::snprintf(g_desc, sizeof(g_desc), "none");
    ReleaseSRWLockExclusive(&g_lock);
}

void parseTouch(State& s, const uint8_t* p, int idx) {
    s.touch[idx] = (p[0] & 0x80) == 0;
    s.touchId[idx] = p[0] & 0x7F;
    s.tx[idx] = static_cast<uint16_t>(p[1] | ((p[2] & 0x0F) << 8));
    s.ty[idx] = static_cast<uint16_t>(((p[2] >> 4) & 0x0F) | (p[3] << 4));
}

void parseButtons(State& s, uint8_t b0, uint8_t b1, uint8_t b2) {
    s.hat = b0 & 0x0F;
    s.square = (b0 & 0x10) != 0; s.cross = (b0 & 0x20) != 0; s.circle = (b0 & 0x40) != 0; s.triangle = (b0 & 0x80) != 0;
    s.l1 = (b1 & 0x01) != 0; s.r1 = (b1 & 0x02) != 0;
    s.create = (b1 & 0x10) != 0; s.options = (b1 & 0x20) != 0; s.l3 = (b1 & 0x40) != 0; s.r3 = (b1 & 0x80) != 0;
    s.ps = (b2 & 0x01) != 0; s.touchClick = (b2 & 0x02) != 0;
    s.mute = s.model != DualShock4 && (b2 & 0x04) != 0;
}

// Returns true when the report was understood.
bool parse(State& s, const uint8_t* buf, DWORD len) {
    if (len < 10) return false;
    const uint8_t id = buf[0];
    const bool ds5 = s.model == DualSense || s.model == DualSenseEdge;
    if (ds5 && ((id == 0x01 && !s.bluetooth && len >= 64) || (id == 0x31 && len >= 66))) {
        const uint8_t* d = buf + (id == 0x31 ? 2 : 1);
        s.lx = d[0]; s.ly = d[1]; s.rx = d[2]; s.ry = d[3]; s.l2 = d[4]; s.r2 = d[5];
        parseButtons(s, d[7], d[8], d[9]);
        parseTouch(s, d + 32, 0);
        parseTouch(s, d + 36, 1);
        s.touchW = 1920; s.touchH = 1080;
        s.fullReport = true;
        return true;
    }
    if (!ds5 && id == 0x11 && len >= 45) {   // DS4 Bluetooth full
        const uint8_t* d = buf + 3;
        s.lx = d[0]; s.ly = d[1]; s.rx = d[2]; s.ry = d[3];
        parseButtons(s, d[4], d[5], d[6]);
        s.l2 = d[7]; s.r2 = d[8];
        if (d[32] > 0) { parseTouch(s, d + 34, 0); parseTouch(s, d + 38, 1); } else { s.touch[0] = s.touch[1] = false; }
        s.touchW = 1920; s.touchH = 942;
        s.fullReport = true;
        return true;
    }
    if (id == 0x01) {   // DS4 USB (full) or any short Bluetooth report
        const uint8_t* d = buf + 1;
        s.lx = d[0]; s.ly = d[1]; s.rx = d[2]; s.ry = d[3];
        parseButtons(s, d[4], d[5], d[6]);
        s.l2 = d[7]; s.r2 = d[8];
        const bool ds4Full = !ds5 && !s.bluetooth && len >= 42;
        if (ds4Full && d[32] > 0) { parseTouch(s, d + 34, 0); parseTouch(s, d + 38, 1); } else { s.touch[0] = s.touch[1] = false; }
        s.touchW = 1920; s.touchH = 942;
        s.fullReport = ds4Full;
        return true;
    }
    return false;
}

struct Device {
    HANDLE h = INVALID_HANDLE_VALUE;
    int    model = None;
    bool   bt = false;
    DWORD  inLen = 64;
    DWORD  featLen = 0;
};

Device openFirst(const Api& api) {
    Device dev;
    GUID hidGuid{};
    api.getHidGuid(&hidGuid);
    HDEVINFO set = api.classDevs(&hidGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return dev;
    SP_DEVICE_INTERFACE_DATA ifd{};
    ifd.cbSize = sizeof(ifd);
    for (DWORD i = 0; i < 256 && dev.h == INVALID_HANDLE_VALUE; ++i) {
        if (!api.enumIfaces(set, nullptr, &hidGuid, i, &ifd)) break;
        DWORD need = 0;
        api.ifaceDetail(set, &ifd, nullptr, 0, &need, nullptr);
        if (need == 0 || need > 4096) continue;
        alignas(8) uint8_t detailBuf[4096];
        auto* detail = reinterpret_cast<PSP_DEVICE_INTERFACE_DETAIL_DATA_W>(detailBuf);
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!api.ifaceDetail(set, &ifd, detail, need, nullptr, nullptr)) continue;
        // Only Sony devices are ever opened (the path names the vendor): keyboards, mice and headsets are never touched
        {
            wchar_t low[512];
            size_t n = 0;
            for (const wchar_t* c = detail->DevicePath; *c && n + 1 < 512; ++c) low[n++] = (*c >= L'A' && *c <= L'Z') ? static_cast<wchar_t>(*c + 32) : *c;
            low[n] = 0;
            if (!wcsstr(low, L"054c")) continue;   // USB "vid_054c&pid_..", Bluetooth "_vid&0002054c_pid&.."
        }
        // Shared open: the game, Steam and DS4Windows-style tools keep working.
        HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            h = CreateFileW(detail->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;
        HIDD_ATTRIBUTES at{};
        at.Size = sizeof(at);
        int model = None;
        if (api.getAttributes(h, &at)) model = modelFor(at.VendorID, at.ProductID);
        HIDP_CAPS caps{};
        bool gamepadCollection = false;
        if (model != None) {
            PHIDP_PREPARSED_DATA pp = nullptr;
            if (api.getPreparsed(h, &pp) && pp) {
                if (api.getCaps(pp, &caps) == HIDP_STATUS_SUCCESS) gamepadCollection = caps.UsagePage == 0x01 && caps.Usage == 0x05;
                api.freePreparsed(pp);
            }
        }
        if (model == None || !gamepadCollection || caps.InputReportByteLength < 10) { CloseHandle(h); continue; }
        dev.h = h;
        dev.model = model;
        dev.inLen = caps.InputReportByteLength;
        dev.featLen = caps.FeatureReportByteLength;
        dev.bt = caps.InputReportByteLength != 64;   // USB reports are 64 bytes; Bluetooth ones are 78 (DS5) / 547 (DS4)
    }
    api.destroyList(set);
    return dev;
}

DWORD WINAPI readerMain(LPVOID) {
    const Api api = loadApi();
    if (!api.ok) return 0;
    HANDLE readEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!readEv) return 0;
    alignas(8) static uint8_t s_buf[1024];
    while (!g_stopping.load()) {
        Device dev = openFirst(api);
        if (dev.h == INVALID_HANDLE_VALUE) {
            if (WaitForSingleObject(g_stopEvent, 3000) == WAIT_OBJECT_0) break;   // look again in 3 s
            continue;
        }
        g_dev.store(dev.h);
        State s;
        s.model = dev.model;
        s.bluetooth = dev.bt;
        int shortReports = 0;
        bool askedFull = false;
        DWORD quietMs = 0;
        const DWORD readLen = dev.inLen <= sizeof(s_buf) ? dev.inLen : static_cast<DWORD>(sizeof(s_buf));
        for (;;) {
            if (g_stopping.load()) break;
            OVERLAPPED ov{};
            ov.hEvent = readEv;
            ResetEvent(readEv);
            DWORD got = 0;
            if (!ReadFile(dev.h, s_buf, readLen, nullptr, &ov) && GetLastError() != ERROR_IO_PENDING) break;   // unplugged
            HANDLE waits[2] = { g_stopEvent, readEv };
            const DWORD w = WaitForMultipleObjects(2, waits, FALSE, 500);
            if (w != WAIT_OBJECT_0 + 1) {
                CancelIoEx(dev.h, &ov);
                GetOverlappedResult(dev.h, &ov, &got, TRUE);   // the buffer must be idle before it is reused / freed
                if (w == WAIT_OBJECT_0) break;
                quietMs += 500;
                if (quietMs >= 1500 && s.connected) { s.connected = false; publish(s); }   // stopped talking (powered off)
                if (quietMs >= 6000) break;                                                 // reopen / rescan
                continue;
            }
            if (!GetOverlappedResult(dev.h, &ov, &got, FALSE)) break;
            quietMs = 0;
            if (parse(s, s_buf, got)) {
                s.connected = true;
                ++s.reports;
                publish(s);
                // Bluetooth short report only: ask once for the calibration feature report, which is what makes the
                // controller switch to its full report (the same thing Steam and SDL do). Read-only for the user.
                if (dev.bt && !s.fullReport && ++shortReports > 30 && !askedFull && api.getFeature && dev.featLen > 0) {
                    askedFull = true;
                    static uint8_t s_feat[1024];
                    std::memset(s_feat, 0, sizeof(s_feat));
                    s_feat[0] = (s.model == DualShock4) ? 0x02 : 0x05;
                    api.getFeature(dev.h, s_feat, dev.featLen <= sizeof(s_feat) ? dev.featLen : static_cast<DWORD>(sizeof(s_feat)));
                }
            }
        }
        g_dev.store(nullptr);
        CloseHandle(dev.h);
        s = State{};
        publish(s);
        if (!g_stopping.load()) WaitForSingleObject(g_stopEvent, 500);
    }
    CloseHandle(readEv);
    return 0;
}

void startOnce() {
    bool expected = false;
    if (!g_started.compare_exchange_strong(expected, true)) return;
    g_stopping.store(false);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!g_stopEvent) return;
    g_thread = CreateThread(nullptr, 64u * 1024u, &readerMain, nullptr, 0, nullptr);
}

} // namespace

void setTestState(const State* s) { g_test = s; }

bool latest(State& out) {
    if (const State* t = g_test) { out = *t; return out.connected; }
    if (!g_started.load() && !g_finished.load()) startOnce();
    AcquireSRWLockShared(&g_lock);
    out = g_cur;
    ReleaseSRWLockShared(&g_lock);
    return out.connected;
}

const char* describe() {
    static char s_copy[64];
    AcquireSRWLockShared(&g_lock);
    std::snprintf(s_copy, sizeof(s_copy), "%s", g_desc);
    ReleaseSRWLockShared(&g_lock);
    return s_copy;
}

void shutdown() {
    if (!g_started.load()) return;
    g_stopping.store(true);
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (HANDLE h = g_dev.load()) CancelIoEx(h, nullptr);
    if (g_thread) {
        // Enumeration can be slow on a machine with many HID devices; the thread must be gone before unload
        WaitForSingleObject(g_thread, 6000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    if (g_stopEvent) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
    State off;
    publish(off);
    g_finished.store(true);
}

void emergencyStop() {
    g_finished.store(true);
    g_stopping.store(true);
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (HANDLE h = g_dev.load()) CancelIoEx(h, nullptr);
}

} // namespace shades::engine::dualsense
