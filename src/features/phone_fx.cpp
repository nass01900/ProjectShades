#include "features/phone_fx.h"
#include "engine/feature_guard.h"
#include "engine/inline_hook.h"
#include "engine/sig_scan.h"
#include "engine/world_pools.h"
#include "native_caller.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace shades::features::phone {
namespace {

// ComputeAttachedWorldMatrix(Matrix34* out, CEntity* child, bool flag) -> bool. Runs every frame for every
// attached object (the phone in the hand included) right before the object's matrix is set, without touching
// the hand's IK. Address, prologue and the landscape transform come from Pocket-iOS (FaZeBuns, MIT); the
// prologue was checked byte for byte against game_scarlett_master 1.0.2.1 (image b99f876b), and the hook
// refuses to go in if the bytes in memory differ.
constexpr uintptr_t kRvaAttachMtx = 0x04FAA1E0;
constexpr uint8_t kAttachPrologue[19] = {
    0x56, 0x57, 0x53,                                     // push rsi / push rdi / push rbx
    0x48, 0x81, 0xEC, 0x10, 0x01, 0x00, 0x00,             // sub rsp, 0x110
    0xC5, 0x78, 0x29, 0xA4, 0x24, 0x00, 0x01, 0x00, 0x00  // vmovaps [rsp+0x100], xmm12
};
constexpr uint64_t kHashPhoneTask  = 0x7D0DA88AD501AD08ull;   // PED::IS_PED_RUNNING_MOBILE_PHONE_TASK(ped, false)
constexpr uint64_t kHashPhoneModel = 0xC9C4698B309482AEull;   // MOBILE::_GET_MOBILE_PHONE_MODEL_FOR_PED(ped)
constexpr uint32_t kPhonePropModel = shvi::joaat("p0058_smartphone_ifruit");   // the phone prop in the hand
constexpr float    kFindRadius     = 3.0f;
constexpr float    kTurnSeconds    = 0.25f;

using AttachFn = uint8_t (*)(float*, uintptr_t, uint8_t);

engine::inline_hook::Hook g_hook;
void* volatile            g_orig = nullptr;     // trampoline: the game's own function
std::atomic<uintptr_t>    g_phonePtr{ 0 };      // only compared, never dereferenced, by the hook
std::atomic<uint32_t>     g_tBits{ 0 };         // landscape blend 0..1 (float bits)
volatile LONG             g_inflight = 0;       // game threads inside attachDetour right now
const char*               g_hookErr = nullptr;
bool                      g_hookTried = false;

float     g_t = 0.0f;
ULONGLONG g_lastTick = 0;
ULONGLONG g_lastScan = 0;

void setBlend(float v) {
    uint32_t b = 0;
    std::memcpy(&b, &v, sizeof(b));
    g_tBits.store(b, std::memory_order_relaxed);
}

// Turns the phone's matrix 90 degrees (eased by t) around its screen normal and pulls it slightly toward the
// camera so the hand stays behind the glass. Transform from Pocket-iOS. Matrix34 = rows r0, r1, r2, pos (4
// floats each); the w lanes are left alone ([15] carries packed sector coordinates).
void rotateSeh(float* m, float t) {
    __try {
        float s = t * t * (3.0f - 2.0f * t);
        if (!(s > 0.0f)) return;
        if (s > 1.0f) s = 1.0f;
        const float th = 1.57079633f * s;
        const float sn = std::sin(th), cs = std::cos(th);
        const float r0[3] = { m[0], m[1], m[2] };
        const float r1[3] = { m[4], m[5], m[6] };
        const float r2[3] = { m[8], m[9], m[10] };
        const float p[3]  = { m[12], m[13], m[14] };
        if (!std::isfinite(r0[0]) || !std::isfinite(r1[0]) || !std::isfinite(r2[0]) || !std::isfinite(p[0])) return;
        const float offRight = -0.028f * s, offDepth = -0.068f * s, offUp = 0.014f * s;
        for (int i = 0; i < 3; ++i) {
            m[0 + i]  = cs * r0[i] + sn * r2[i];
            m[8 + i]  = -sn * r0[i] + cs * r2[i];
            m[12 + i] = p[i] + r0[i] * offRight + r1[i] * offDepth + r2[i] * offUp;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

uint8_t attachDetour(float* m, uintptr_t ent, uint8_t flag) {
    _InterlockedIncrement(&g_inflight);
    const AttachFn orig = reinterpret_cast<AttachFn>(g_orig);   // set before the jump went live
    const uint8_t ok = orig(m, ent, flag);
    if (ok && m && ent && ent == g_phonePtr.load(std::memory_order_relaxed)) {
        const uint32_t b = g_tBits.load(std::memory_order_relaxed);
        float t = 0.0f;
        std::memcpy(&t, &b, sizeof(t));
        if (t > 0.0005f) rotateSeh(m, t);
    }
    _InterlockedDecrement(&g_inflight);
    return ok;
}

void logLine(const char* fmt, const char* a = "") {
    char buf[256];
    std::snprintf(buf, sizeof(buf), fmt, a);
    shviLog(buf);
}

bool tryInstall() {
    g_hookTried = true;
    const auto& mod = engine::mainModule();
    if (!mod.base || mod.size <= kRvaAttachMtx + sizeof(kAttachPrologue)) {
        g_hookErr = "the game image was not found";
        return false;
    }
    const char* err = nullptr;
    if (!engine::inline_hook::install(g_hook, "ComputeAttachedWorldMatrix", mod.base + kRvaAttachMtx,
                                      kAttachPrologue, sizeof(kAttachPrologue),
                                      reinterpret_cast<void*>(&attachDetour), &g_orig, &err)) {
        g_hookErr = err ? err : "the hook could not be installed";
        logLine("[ShadesMenu][Phone] landscape hook not installed: %s", g_hookErr);
        return false;
    }
    logLine("[ShadesMenu][Phone] landscape hook installed on ComputeAttachedWorldMatrix (+0x04FAA1E0)%s");
    return true;
}

void turnOff(const char* why) {
    {
        std::lock_guard<std::recursive_mutex> lk(g_mutex);
        g_state.phoneLandscape = false;
    }
    pushToast(std::string("Phone Landscape is off: ") + why);
}

bool isPhoneUp(shvi::Ped player) {
    if (!player.valid() || !shviIsNativeAvailable(kHashPhoneTask)) return false;
    return shvi::invoke<bool>(kHashPhoneTask, player, false);
}

uintptr_t scanPhone(shvi::Ped player, shvi::Vec3 pos) {
    uint32_t models[2] = { 0u, kPhonePropModel };
    if (shviIsNativeAvailable(kHashPhoneModel)) models[0] = shvi::invoke<uint32_t>(kHashPhoneModel, player);
    engine::pools::RawEntityInfo hits[8];
    for (uint32_t model : models) {
        if (!model) continue;
        const int n = engine::pools::scanRawObjectsByModel(0ull, model, pos.x, pos.y, pos.z, kFindRadius, hits, 8);
        uintptr_t best = 0;
        float bestDist = 1e9f;
        for (int i = 0; i < n; ++i) {
            if (hits[i].ptr && hits[i].dist < bestDist) { bestDist = hits[i].dist; best = hits[i].ptr; }
        }
        if (best) return best;
    }
    return 0;
}

void setStatus(HudSnapshot& snap, const char* text) {
    std::snprintf(snap.phoneStatus, sizeof(snap.phoneStatus), "%s", text);
}

} // namespace

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player, shvi::Vec3 pPos) {
    const ULONGLONG now = GetTickCount64();
    float dt = g_lastTick ? static_cast<float>(now - g_lastTick) / 1000.0f : 0.0f;
    if (dt > 0.1f) dt = 0.1f;
    g_lastTick = now;

    bool want = false;
    if (FG_SCOPE(s.phoneLandscape); s.phoneLandscape) {
        want = true;
        if (!g_hook.installed && (g_hookTried || !tryInstall())) {
            want = false;
            turnOff(g_hookErr ? g_hookErr : "the hook could not be installed");
        }
    }

    if (!want && g_t <= 0.0f) {
        g_phonePtr.store(0, std::memory_order_relaxed);
        setBlend(0.0f);
        setStatus(snap, g_hookErr ? "Off (hook unavailable on this game build)" : "Off");
        return;
    }

    const bool up = isPhoneUp(player);
    uintptr_t ptr = g_phonePtr.load(std::memory_order_relaxed);
    if (up) {
        if (now - g_lastScan >= (ptr ? 600ull : 120ull)) {
            g_lastScan = now;
            const uintptr_t found = scanPhone(player, pPos);
            if (found) { ptr = found; g_phonePtr.store(found, std::memory_order_relaxed); }
        }
    } else {
        ptr = 0;
        g_phonePtr.store(0, std::memory_order_relaxed);
        g_lastScan = 0;
        g_t = 0.0f;   // pocketed: next time it comes out in portrait and turns again
    }

    const float target = (want && up) ? 1.0f : 0.0f;
    const float step = dt / kTurnSeconds;
    if (g_t < target) g_t = (g_t + step > target) ? target : g_t + step;
    else if (g_t > target) g_t = (g_t - step < target) ? target : g_t - step;
    setBlend(g_t);

    if (!want) setStatus(snap, "Turning back to portrait");
    else if (!up) setStatus(snap, "On - take your phone out");
    else if (!ptr) setStatus(snap, "On - looking for the phone in your hand");
    else setStatus(snap, "On - phone turned sideways");
}

bool findPhoneProp(shvi::Ped player, shvi::Vec3 pos, shvi::Guid& out) {
    out = shvi::Guid{};
    if (!player.valid()) return false;
    const uintptr_t p = scanPhone(player, pos);
    if (!p) return false;
    ShviGuid g{};
    if (!engine::pools::buildEntityGuid(p, g)) return false;
    out = shvi::Guid(g);
    return out.valid();
}

void shutdown() {
    g_phonePtr.store(0, std::memory_order_relaxed);
    setBlend(0.0f);
    if (!g_hook.installed) return;
    bool removed = false;
    for (int i = 0; i < 5 && !removed; ++i) {
        removed = engine::inline_hook::remove(g_hook);
        if (!removed) Sleep(2);
    }
    if (!removed) {
        engine::inline_hook::pinModule();   // the jump still points here: keep this module mapped
        logLine("[ShadesMenu][Phone] could not take the landscape hook out%s");
        return;
    }
    // Game threads that entered before the jump was removed are finishing inside attachDetour.
    for (int i = 0; i < 1000 && g_inflight != 0; ++i) Sleep(1);
    if (g_inflight != 0) engine::inline_hook::pinModule();
    Sleep(5);   // the few instructions after the counter drops
    logLine("[ShadesMenu][Phone] landscape hook removed%s");
}

void emergencyUnhook() {
    g_phonePtr.store(0, std::memory_order_relaxed);
    setBlend(0.0f);
    if (g_hook.installed && !engine::inline_hook::remove(g_hook)) engine::inline_hook::pinModule();
}

} // namespace shades::features::phone
