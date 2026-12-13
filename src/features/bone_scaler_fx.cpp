// Bone Scaler - see bone_scaler_fx.h.
//
// 2026-12-12 playtest (Find Bone Writer): the game rebuilds every bone in GAME+0x4DA5740 (BuildBonePose) on an
// animation worker thread, about 26 times a second. For each stored bone it decodes the local pose (quat, position,
// scale) into the local array, then chains it onto the parent: object.q = parent.q * local.q,
// object.p = parent.p + rotate(parent.q, local.p * parent.s), object.s = parent.s * local.s. Whatever reads the
// bones (skinning) runs right after that, so writes from the script thread never showed. The override is an inline
// hook on BuildBonePose: the game's function runs, then the chosen bones (and, by the style, everything attached to
// them) get our scale before the function returns.
//
// Pose block (skel+0): local[N] at +0, one root entry, object[N] at +0x30 + N*0x30, u16 bone->slot at +0x30 + N*0x60.
// Entry = 0x30 bytes: quat (x y z w), position, scale.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "features/bone_scaler_fx.h"
#include "engine/hw_watch.h"
#include "engine/inline_hook.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "engine/sig_scan.h"
#include "natives.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace N  = shvi::natives;
namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;
namespace HW = shades::engine::hw_watch;
namespace E  = shades::engine;
namespace IH = shades::engine::inline_hook;
using shvi::Vec3;

namespace shades::features::bone_scaler {

namespace {

// ---------------------------------------------------------------- game code
constexpr uintptr_t kRvaBuildPose  = 0x04DA5740;   // void BuildBonePose(crSkeleton*, frame, out, ?)
constexpr uintptr_t kRvaBoneParent = 0x04DA5A50;   // int BoneParent(crSkeleton*, int bone) -> parent bone or -1
// push r15 / r14 / r13 / r12 / rsi / rdi / rbp / rbx ; sub rsp, 0x128
const uint8_t kBuildPosePrologue[19] = { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57,
                                         0x55, 0x53, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00, 0x00 };
constexpr int kMaxSlots = 1024;

using BuildFn  = uintptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t);
using ParentFn = int (*)(uintptr_t, int);

// ---------------------------------------------------------------- parts
struct PartDef { const char* name; std::vector<std::vector<const char*>> bones; };   // each bone: names to try
const std::vector<PartDef>& parts() {
    static const std::vector<PartDef> k = {
        { "Head",          { { "SKEL_Head" } } },
        { "Neck",          { { "SKEL_Neck_1", "SKEL_Neck_0", "SKEL_Neck0", "SKEL_Neck1", "SKEL_Neck" } } },
        { "Chest",         { { "SKEL_Spine3" } } },
        { "Upper Back",    { { "SKEL_Spine2" } } },
        { "Belly",         { { "SKEL_Spine1" } } },
        { "Lower Back",    { { "SKEL_Spine0", "SKEL_Spine_Root" } } },
        { "Hips & Pelvis", { { "SKEL_Pelvis" } } },
        { "Shoulders",     { { "SKEL_L_Clavicle" }, { "SKEL_R_Clavicle" } } },
        { "Upper Arms",    { { "SKEL_L_UpperArm" }, { "SKEL_R_UpperArm" } } },
        { "Forearms",      { { "SKEL_L_Forearm" }, { "SKEL_R_Forearm" } } },
        { "Hands",         { { "SKEL_L_Hand" }, { "SKEL_R_Hand" } } },
        { "Thighs",        { { "SKEL_L_Thigh" }, { "SKEL_R_Thigh" } } },
        { "Calves",        { { "SKEL_L_Calf" }, { "SKEL_R_Calf" } } },
        { "Feet",          { { "SKEL_L_Foot" }, { "SKEL_R_Foot" } } },
        { "Toes",          { { "SKEL_L_Toe0", "SKEL_L_Toe" }, { "SKEL_R_Toe0", "SKEL_R_Toe" } } },
    };
    return k;
}

uint32_t joaatLower(const char* s) {
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        h += (uint8_t)c; h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}

// ---------------------------------------------------------------- shared with the hook (game threads)
// Written by the script thread under the exclusive lock, read by the hook under the shared lock.
struct Config {
    uintptr_t skel = 0;
    int       slots = 0;
    int       style = 0;                 // 0 natural, 1 push out, 2 this bone only
    uint32_t  gen = 0;                   // bumps when the skeleton tables change
    int16_t   parent[kMaxSlots];         // parent slot, -1 = none / not stored
    int8_t    part[kMaxSlots];           // part index, -1 = not scaled
    float     F[kParts][3];              // full factor on the part's own bones
    float     G[kParts][3];              // the share of F that carries on to attached bones
};
Config                 g_cfg;
SRWLOCK                g_cfgLock = SRWLOCK_INIT;
std::atomic<uintptr_t> g_activeSkel{ 0 };   // the hook only touches this skeleton; 0 = do nothing

IH::Hook               g_hook;
void* volatile         g_orig = nullptr;
volatile LONG          g_inflight = 0;
bool                   g_hookTried = false;
const char*            g_hookErr = nullptr;
// Body Shape Pro (body_rig_fx) shares this hook: its callback runs right after the game posed a skeleton and before
// our own rescale, for every skeleton (it filters by itself). It must catch its own faults.
std::atomic<void (*)(uintptr_t)> g_preCb{ nullptr };

// hook results, read by the script thread
std::atomic<uint32_t>  g_applied{ 0 };       // times we rescaled the skeleton
std::atomic<uint32_t>  g_faults{ 0 };
std::atomic<int>       g_conv{ 0 };          // rotation convention: 0 unknown, 1 q*v*q', 2 q'*v*q, -1 neither matched
std::atomic<int>       g_convA{ 0 }, g_convB{ 0 }, g_convN{ 0 };
std::atomic<uint32_t>  g_convGen{ 0xFFFFFFFF };

inline void rotateV(const float* q, const float* v, int conv, float* out) {
    const float sg = conv == 2 ? -1.0f : 1.0f;
    const float ux = q[0] * sg, uy = q[1] * sg, uz = q[2] * sg, w = q[3];
    const float tx = 2.0f * (uy * v[2] - uz * v[1]);
    const float ty = 2.0f * (uz * v[0] - ux * v[2]);
    const float tz = 2.0f * (ux * v[1] - uy * v[0]);
    out[0] = v[0] + w * tx + (uy * tz - uz * ty);
    out[1] = v[1] + w * ty + (uz * tx - ux * tz);
    out[2] = v[2] + w * tz + (ux * ty - uy * tx);
}

// Which rotation convention reproduces the game's own object positions from its local pose?
void checkConvention(const float* local, const float* obj, int n) {
    int a = 0, b = 0, cnt = 0;
    for (int s = 0; s < n && cnt < 200; ++s) {
        const int ps = g_cfg.parent[s];
        if (ps < 0) continue;
        const float* l = local + s * 12;
        const float* po = obj + ps * 12;
        const float* o = obj + s * 12;
        const float v[3] = { l[4] * po[8], l[5] * po[9], l[6] * po[10] };
        if (std::fabs(v[0]) + std::fabs(v[1]) + std::fabs(v[2]) < 0.01f) continue;
        ++cnt;
        float ra[3], rb[3];
        rotateV(po, v, 1, ra);
        rotateV(po, v, 2, rb);
        const float tol = 0.002f;
        if (std::fabs(po[4] + ra[0] - o[4]) < tol && std::fabs(po[5] + ra[1] - o[5]) < tol && std::fabs(po[6] + ra[2] - o[6]) < tol) ++a;
        if (std::fabs(po[4] + rb[0] - o[4]) < tol && std::fabs(po[5] + rb[1] - o[5]) < tol && std::fabs(po[6] + rb[2] - o[6]) < tol) ++b;
    }
    g_convA.store(a); g_convB.store(b); g_convN.store(cnt);
    int c = -1;
    if (cnt >= 10 && a * 10 >= cnt * 8 && a >= b) c = 1;
    else if (cnt >= 10 && b * 10 >= cnt * 8) c = 2;
    g_conv.store(c);
    g_convGen.store(g_cfg.gen);
}

// Runs on a game thread right after BuildBonePose wrote the skeleton. Called under the shared lock.
void applyScale(uintptr_t skel) {
    const uintptr_t block = *reinterpret_cast<const uintptr_t*>(skel);
    const int n = *reinterpret_cast<const int*>(skel + 0x1D8);
    if (!block || n <= 0 || n != g_cfg.slots || n > kMaxSlots) return;
    const float* local = reinterpret_cast<const float*>(block);
    float* obj = reinterpret_cast<float*>(block + 0x30 + (uintptr_t)n * 0x30);
    if (g_convGen.load(std::memory_order_relaxed) != g_cfg.gen) checkConvention(local, obj, n);
    const int conv = g_conv.load(std::memory_order_relaxed);
    const int style = conv > 0 ? g_cfg.style : 2;   // without a matching convention only the bone itself is safe
    uint8_t dirty[kMaxSlots];
    std::memset(dirty, 0, (size_t)n);
    for (int s = 0; s < n; ++s) {
        const int pi = g_cfg.part[s];
        const int ps = g_cfg.parent[s];
        const bool parentMoved = style != 2 && ps >= 0 && dirty[ps];
        if (pi < 0 && !parentMoved) continue;
        float* o = obj + s * 12;
        if (!parentMoved) {   // our bone, parent untouched: only its scale changes
            o[8] *= g_cfg.F[pi][0]; o[9] *= g_cfg.F[pi][1]; o[10] *= g_cfg.F[pi][2];
        } else {              // re-chain onto the rescaled parent, exactly like the game
            const float* po = obj + ps * 12;
            const float* l = local + s * 12;
            float pp[3] = { po[8], po[9], po[10] };   // the parent scale that carries on
            const int ppi = g_cfg.part[ps];
            if (ppi >= 0)
                for (int k = 0; k < 3; ++k) pp[k] = po[8 + k] / g_cfg.F[ppi][k] * g_cfg.G[ppi][k];
            const float v[3] = { l[4] * po[8], l[5] * po[9], l[6] * po[10] };
            float r[3];
            rotateV(po, v, conv, r);
            o[4] = po[4] + r[0]; o[5] = po[5] + r[1]; o[6] = po[6] + r[2];
            for (int k = 0; k < 3; ++k) o[8 + k] = pp[k] * l[8 + k] * (pi >= 0 ? g_cfg.F[pi][k] : 1.0f);
        }
        dirty[s] = 1;
    }
    g_applied.fetch_add(1, std::memory_order_relaxed);
}

void applyScaleSeh(uintptr_t skel) {
    __try {
        applyScale(skel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_faults.fetch_add(1, std::memory_order_relaxed);
    }
}

uintptr_t buildPoseDetour(uintptr_t skel, uintptr_t a2, uintptr_t a3, uintptr_t a4) {
    _InterlockedIncrement(&g_inflight);
    const uintptr_t r = reinterpret_cast<BuildFn>(g_orig)(skel, a2, a3, a4);
    if (skel) {
        if (void (*cb)(uintptr_t) = g_preCb.load(std::memory_order_acquire)) cb(skel);
    }
    if (skel && skel == g_activeSkel.load(std::memory_order_relaxed)) {
        AcquireSRWLockShared(&g_cfgLock);
        if (g_cfg.skel == skel) applyScaleSeh(skel);
        ReleaseSRWLockShared(&g_cfgLock);
    }
    _InterlockedDecrement(&g_inflight);
    return r;
}

int boneParentSeh(uintptr_t skel, int bone) {
    __try {
        return reinterpret_cast<ParentFn>(R::gameBase() + kRvaBoneParent)(skel, bone);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -2;
    }
}

bool ensureHook() {
    if (g_hook.installed) return true;
    if (g_hookTried) return false;
    g_hookTried = true;
    const uintptr_t base = R::gameBase();
    if (!base || R::gameSize() <= kRvaBuildPose + sizeof(kBuildPosePrologue)) { g_hookErr = "the game image was not found"; return false; }
    const char* err = nullptr;
    if (!IH::install(g_hook, "BuildBonePose", base + kRvaBuildPose, kBuildPosePrologue, sizeof(kBuildPosePrologue),
                     reinterpret_cast<void*>(&buildPoseDetour), &g_orig, &err)) {
        g_hookErr = err ? err : "the hook could not be installed";
        SL::event("BONES", "bone override hook NOT installed on GAME+0x%llX: %s", (unsigned long long)kRvaBuildPose, g_hookErr);
        return false;
    }
    SL::event("BONES", "bone override hook installed on BuildBonePose (GAME+0x%llX): the game builds the bones, then we rescale them",
              (unsigned long long)kRvaBuildPose);
    return true;
}

// ---------------------------------------------------------------- script-thread state
struct BoneRef { const char* name = nullptr; int bone = -1, slot = -1; };
struct PartState { std::vector<BoneRef> bones; };

void*            g_ped = nullptr;
R::PedSkeleton   g_sk;
PartState        g_parts[kParts];
int              g_found = 0, g_wanted = 0;
int              g_scalePct[2] = {};
bool             g_dumped = false;
bool             g_orderOk = true;
float            g_lastF[kParts][3] = {}, g_lastG[kParts][3] = {};
int              g_lastStyle = -1;
bool             g_lastActive = false;
// logging
uint32_t         g_lastApplied = 0;
DWORD            g_rateT0 = 0;
int              g_rate = 0;
int              g_loggedConvGen = -1;
DWORD            g_lastStatLog = 0;
int              g_checkSeen = 0, g_checkOk = 0;
bool             g_checkLogged = false;
// Find Bone Writer
DWORD            g_watchEnd = 0;
int              g_watchThreads = 0;

std::string rvaText(uintptr_t a) {
    char b[160];
    const uintptr_t base = R::gameBase();
    if (a >= base && a < base + R::gameSize()) { std::snprintf(b, sizeof(b), "GAME+0x%llX", (unsigned long long)(a - base)); return b; }
    HMODULE m = nullptr;
    char path[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(a), &m) && m) {
        GetModuleFileNameA(m, path, MAX_PATH);
        const char* f = std::strrchr(path, '\\');
        std::snprintf(b, sizeof(b), "%s+0x%llX", f ? f + 1 : path, (unsigned long long)(a - reinterpret_cast<uintptr_t>(m)));
        return b;
    }
    std::snprintf(b, sizeof(b), "0x%llX", (unsigned long long)a);
    return b;
}

bool readVec(uintptr_t at, float v[4]) { return at && E::safeReadBytes(at, v, 16); }

void dumpEntry(const char* what, uintptr_t e) {
    float f[12] = {};
    if (!e || !E::safeReadBytes(e, f, 48)) { SL::event("BONES", "  %s: unreadable", what); return; }
    SL::event("BONES", "  %s @%p: rot %.3f %.3f %.3f %.3f | pos %.3f %.3f %.3f %.3f | scale %.3f %.3f %.3f %.3f", what, (void*)e,
              f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11]);
}

int mapSlot(int bone) { return R::pedBoneSlot(g_sk, bone); }

// New ped or new skeleton: find every bone, build the parent table for the hook, dump the head once.
void resolve(shvi::Ped player) {
    g_found = 0; g_wanted = 0;
    for (int p = 0; p < kParts; ++p) {
        PartState& ps = g_parts[p];
        ps.bones.clear();
        for (const auto& cands : parts()[(size_t)p].bones) {
            ++g_wanted;
            BoneRef br;
            for (const char* nm : cands) {
                const int i = N::ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(player, joaatLower(nm));
                if (i >= 0 && i < g_sk.bones) { br.name = nm; br.bone = i; br.slot = mapSlot(i); break; }
            }
            if (br.bone >= 0 && br.slot >= 0) ++g_found;
            ps.bones.push_back(br);
        }
    }
    // parent slot table, in the game's own bone order
    static int16_t parent[kMaxSlots];
    static int8_t partOf[kMaxSlots];
    const int n = std::min(g_sk.slots, kMaxSlots);
    for (int s = 0; s < kMaxSlots; ++s) { parent[s] = -1; partOf[s] = -1; }
    int bad = 0, roots = 0;
    for (int b = 0; b < g_sk.bones; ++b) {
        const int s = mapSlot(b);
        if (s < 0 || s >= n) continue;
        const int pb = boneParentSeh(g_sk.skel, b);
        const int ps = (pb >= 0 && pb < g_sk.bones) ? mapSlot(pb) : -1;
        if (ps < 0) { ++roots; continue; }
        if (ps >= s) { ++bad; continue; }   // never chain onto a bone that is built after us
        parent[s] = (int16_t)ps;
    }
    g_orderOk = bad == 0;
    for (int p = 0; p < kParts; ++p)
        for (const BoneRef& br : g_parts[p].bones)
            if (br.slot >= 0 && br.slot < n) partOf[br.slot] = (int8_t)p;
    {
        AcquireSRWLockExclusive(&g_cfgLock);
        g_cfg.skel = g_sk.skel;
        g_cfg.slots = g_sk.slots;
        std::memcpy(g_cfg.parent, parent, sizeof(parent));
        std::memcpy(g_cfg.part, partOf, sizeof(partOf));
        ++g_cfg.gen;
        ReleaseSRWLockExclusive(&g_cfgLock);
    }
    g_lastStyle = -1;   // push the factors again
    // is the third vector scale? count transforms whose third vector is about (1, 1, 1)
    for (int a = 0; a < 2; ++a) {
        int ones = 0, total = 0;
        for (int sl = 0; sl < g_sk.slots && total < 400; ++sl) {
            float v[4];
            if (!readVec(R::pedBoneEntry(g_sk, sl, a == 1) + 0x20, v)) continue;
            ++total;
            if (std::fabs(v[0] - 1.0f) < 0.25f && std::fabs(v[1] - 1.0f) < 0.25f && std::fabs(v[2] - 1.0f) < 0.25f) ++ones;
        }
        g_scalePct[a] = total ? (100 * ones) / total : 0;
    }
    std::string list;
    char b[96];
    for (int p = 0; p < kParts; ++p)
        for (const BoneRef& br : g_parts[p].bones) {
            if (br.bone < 0) std::snprintf(b, sizeof(b), " %s=missing", parts()[(size_t)p].name);
            else std::snprintf(b, sizeof(b), " %s=%d/s%d", br.name, br.bone, br.slot);
            list += b;
        }
    SL::event("BONES", "skeleton %p: %d bones, %d stored, block %p | %d of %d bones found | parent table: %d roots, %d out of order | scale (1,1,1) on %d%% local / %d%% object:%s",
              (void*)g_sk.skel, g_sk.bones, g_sk.slots, (void*)g_sk.block, g_found, g_wanted, roots, bad, g_scalePct[0], g_scalePct[1], list.c_str());
    if (!g_dumped && !g_parts[0].bones.empty() && g_parts[0].bones[0].slot >= 0) {
        g_dumped = true;
        const BoneRef& h = g_parts[0].bones[0];
        const Vec3 w = N::ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(player, h.bone);
        SL::event("BONES", "head bone %d slot %d, world (native) %.3f %.3f %.3f", h.bone, h.slot, w.x, w.y, w.z);
        dumpEntry("head, local", R::pedBoneEntry(g_sk, h.slot, false));
        dumpEntry("head, object", R::pedBoneEntry(g_sk, h.slot, true));
    }
    g_checkSeen = 0; g_checkOk = 0; g_checkLogged = false;
}

void targetOf(const ShadesState& s, int p, float out[3]) {
    const float sz = std::clamp(s.boneSize[p], 0.1f, 5.0f);
    const float ln = std::clamp(s.boneLength[p], 0.1f, 5.0f);
    const float th = std::clamp(s.boneThick[p], 0.1f, 5.0f);
    out[0] = sz * ln; out[1] = sz * th; out[2] = sz * th;
}

const char* styleName(int st) {
    switch (st) { case 0: return "natural"; case 1: return "push out"; default: return "this bone only"; }
}

void finishWatch() {
    HW::disarm();
    HW::Hit h[32];
    const int n = HW::hits(h, 32);
    static const char* kWhat[4] = { "object scale", "object position", "local scale", "local position" };
    SL::event("BONES", "Find Bone Writer: %d write sites in %d threads' worth of watching (addresses are the instruction AFTER the write)", n, g_watchThreads);
    for (int i = 0; i < n; ++i) {
        std::string st;
        for (int k = 0; k < h[i].nstack; ++k) st += " " + rvaText(h[i].stack[k]);
        SL::event("BONES", "  writer %d: %s writes the head's %s (%d times, thread %u) | stack:%s", i + 1, rvaText(h[i].rip).c_str(),
                  kWhat[h[i].slot & 3], h[i].count, h[i].tid, st.c_str());
    }
    pushToast(n ? "Find Bone Writer: " + std::to_string(n) + " write sites logged" : std::string("Find Bone Writer: no writes seen"));
}

} // namespace

const std::vector<const char*>& partNames() {
    static std::vector<const char*> v;
    if (v.empty()) for (const auto& p : parts()) v.push_back(p.name);
    return v;
}

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped player) {
    const DWORD now = GetTickCount();
    if (g_watchEnd && (int)(now - g_watchEnd) >= 0) { g_watchEnd = 0; finishWatch(); }

    void* ped = R::getLocalPlayerPed();
    R::PedSkeleton sk;
    if (!ped || !R::getPedSkeleton(ped, sk)) {
        g_activeSkel.store(0);
        std::snprintf(snap.boneStatus, sizeof(snap.boneStatus), "No skeleton on the player right now");
        g_ped = nullptr;
        return;
    }
    // the pose block pointer flips between buffers: only a new ped, skeleton or bone count needs the tables again
    if (ped != g_ped || sk.skel != g_sk.skel || sk.slots != g_sk.slots || sk.bones != g_sk.bones) {
        g_activeSkel.store(0);
        g_ped = ped; g_sk = sk;
        resolve(player);
    }
    g_sk.block = sk.block;

    // factors for the hook
    float F[kParts][3], G[kParts][3];
    bool any = false;
    const int style = std::clamp(s.boneScaleMethod, 0, 2);
    for (int p = 0; p < kParts; ++p) {
        targetOf(s, p, F[p]);
        const float sz = std::clamp(s.boneSize[p], 0.1f, 5.0f);
        for (int k = 0; k < 3; ++k) G[p][k] = style == 0 ? sz : 1.0f;
        if (std::fabs(F[p][0] - 1.0f) > 0.001f || std::fabs(F[p][1] - 1.0f) > 0.001f) any = true;
    }
    const bool active = s.boneScaleOn && any && g_found > 0;
    if (active && !ensureHook()) {
        std::snprintf(snap.boneStatus, sizeof(snap.boneStatus), "Bone override hook failed: %s", g_hookErr ? g_hookErr : "?");
        g_activeSkel.store(0);
        return;
    }
    if (active && (style != g_lastStyle || std::memcmp(F, g_lastF, sizeof(F)) != 0 || std::memcmp(G, g_lastG, sizeof(G)) != 0)) {
        AcquireSRWLockExclusive(&g_cfgLock);
        std::memcpy(g_cfg.F, F, sizeof(F));
        std::memcpy(g_cfg.G, G, sizeof(G));
        g_cfg.style = g_orderOk ? style : 2;
        ReleaseSRWLockExclusive(&g_cfgLock);
        std::memcpy(g_lastF, F, sizeof(F));
        std::memcpy(g_lastG, G, sizeof(G));
        g_lastStyle = style;
        g_checkSeen = 0; g_checkOk = 0; g_checkLogged = false;
    }
    g_activeSkel.store(active ? g_sk.skel : 0);
    if (active != g_lastActive) {
        SL::event("BONES", "bone override %s (style %s)", active ? "ON" : "off", styleName(style));
        g_lastActive = active;
    }

    // rebuild rate, convention and override check
    const uint32_t applied = g_applied.load();
    if (!g_rateT0) g_rateT0 = now;
    if (now - g_rateT0 >= 1000) {
        g_rate = (int)((applied - g_lastApplied) * 1000 / (now - g_rateT0));
        g_lastApplied = applied; g_rateT0 = now;
    }
    const uint32_t cg = g_convGen.load();
    if (active && cg == g_cfg.gen && (int)cg != g_loggedConvGen) {
        g_loggedConvGen = (int)cg;
        const int c = g_conv.load();
        SL::event("BONES", "rotation check: %d of %d bones match q*v*q', %d match q'*v*q -> %s", g_convA.load(), g_convN.load(), g_convB.load(),
                  c == 1 ? "using q*v*q'" : c == 2 ? "using q'*v*q" : "NEITHER matches: only 'this bone only' style is applied");
    }
    if (active && !g_checkLogged) {
        // sample our first scaled bone between game rebuilds: does it carry our scale?
        for (int p = 0; p < kParts && !g_checkLogged; ++p) {
            if (std::fabs(F[p][0] - 1.0f) < 0.05f) continue;
            const BoneRef* br = nullptr;
            for (const BoneRef& b : g_parts[p].bones) if (b.slot >= 0) { br = &b; break; }
            if (!br) continue;
            float v[4];
            if (!readVec(R::pedBoneEntry(g_sk, br->slot, true) + 0x20, v)) break;
            ++g_checkSeen;
            if (std::fabs(v[0] / F[p][0] - 1.0f) < 0.15f) ++g_checkOk;
            if (g_checkSeen >= 60) {
                g_checkLogged = true;
                SL::event("BONES", "override check (%s): %d%% of samples carry your scale (x %.2f, want %.2f) | hook rebuilds %d/s, %u faults",
                          parts()[(size_t)p].name, (100 * g_checkOk) / g_checkSeen, v[0], F[p][0], g_rate, g_faults.load());
            }
            break;
        }
    }
    if (active && now - g_lastStatLog > 15000) {
        g_lastStatLog = now;
        SL::event("BONES", "override running: %d rebuilds/s on your skeleton, %u applied in total, %u faults", g_rate, applied, g_faults.load());
    }

    const int c = g_conv.load();
    std::snprintf(snap.boneStatus, sizeof(snap.boneStatus), "%d/%d bones | %s | %s", g_found, g_wanted,
                  g_watchEnd ? "watching for the bone writer..." :
                  !s.boneScaleOn ? "off" :
                  !active ? "all bones normal" :
                  g_rate <= 0 ? "override on, waiting for the game to rebuild the bones" : "override on",
                  !active ? (g_hook.installed ? "hook ready" : "hook not needed yet") :
                  c == -1 ? "rotation check failed: bone-only style" : c == 0 ? "checking rotation..." : styleName(g_cfg.style));
}

bool handleAction(ActionId act, ShadesState& s, shvi::Ped player) {
    (void)player;
    switch (act) {
        case ActionId::BoneScaleReset: {
            {
                std::lock_guard<std::recursive_mutex> lk(g_mutex);
                for (int p = 0; p < kParts; ++p) { g_state.boneSize[p] = 1.0f; g_state.boneLength[p] = 1.0f; g_state.boneThick[p] = 1.0f; }
            }
            for (int p = 0; p < kParts; ++p) { s.boneSize[p] = 1.0f; s.boneLength[p] = 1.0f; s.boneThick[p] = 1.0f; }
            pushToast("Every bone back to normal size");
            return true;
        }
        case ActionId::BoneDumpSkeleton: {
            g_dumped = false;
            g_ped = nullptr;   // re-resolve next tick, with the dump
            pushToast("Skeleton written to ShadesScene.log (BONES)");
            return true;
        }
        case ActionId::BoneFindWriter: {
            if (g_watchEnd) { pushToast("Already watching"); return true; }
            if (!g_ped || g_parts[0].bones.empty() || g_parts[0].bones[0].slot < 0) { pushToast("No head bone found to watch"); return true; }
            const int sl = g_parts[0].bones[0].slot;
            const uintptr_t a[4] = { R::pedBoneEntry(g_sk, sl, true) + 0x20, R::pedBoneEntry(g_sk, sl, true) + 0x10,
                                     R::pedBoneEntry(g_sk, sl, false) + 0x20, R::pedBoneEntry(g_sk, sl, false) + 0x10 };
            SL::event("BONES", "Find Bone Writer: watching the head's transforms for 3 s (if the game closes now, it does not allow CPU watchpoints)");
            g_watchThreads = HW::arm(a, 4, R::gameBase(), R::gameBase() + R::gameSize());
            if (!g_watchThreads) { pushToast("Find Bone Writer: could not set the watch (see log)"); SL::event("BONES", "Find Bone Writer: arm failed"); return true; }
            g_watchEnd = GetTickCount() + 3000;
            pushToast("Watching the bones for 3 seconds - stand still");
            return true;
        }
        default: return false;
    }
}

void shutdown() {
    HW::shutdown();
    g_preCb.store(nullptr);
    g_activeSkel.store(0);
    if (!g_hook.installed) return;
    bool removed = false;
    for (int i = 0; i < 5 && !removed; ++i) {
        removed = IH::remove(g_hook);
        if (!removed) Sleep(2);
    }
    if (!removed) { IH::pinModule(); SL::event("BONES", "could not take the bone override hook out (it stays idle, the menu stays loaded)"); return; }
    for (int i = 0; i < 1000 && g_inflight != 0; ++i) Sleep(1);
    if (g_inflight != 0) IH::pinModule();   // a game thread is still inside the detour: keep its code mapped
    Sleep(5);
    SL::event("BONES", "bone override hook removed");
}

bool ensurePoseHook(const char** err) {
    const bool ok = ensureHook();
    if (!ok && err) *err = g_hookErr ? g_hookErr : "the skeleton hook could not be installed";
    return ok;
}

void setPosePreCallback(void (*fn)(uintptr_t skel)) { g_preCb.store(fn, std::memory_order_release); }

void emergencyUnhook() {
    g_preCb.store(nullptr);
    g_activeSkel.store(0);
    HW::shutdown();   // the vectored handler points into this module
    if (g_hook.installed && !IH::remove(g_hook)) IH::pinModule();
}

} // namespace shades::features::bone_scaler
