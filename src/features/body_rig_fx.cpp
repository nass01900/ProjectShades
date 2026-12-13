// Body Shape Pro - see body_rig_fx.h. Written 2026-12-12, not yet checked in game: read the BODYRIG lines in
// ShadesScene.log (bound, store, self-test, held / left to the game) after a playtest.
//
// Ported from Kerosene 0.11.0-alpha src/bodyshape.cpp (MIT, ACDevkit and the Kerosene contributors), which is written
// from the Modmee Character Editor's method (Modmee) on the research of KLVS and Z-ROX; control names from SixNG by
// holdmysocks. Changes for ShadesMenu: ScriptHookVI handles, one shared BuildBonePose hook (the Bone Scaler's), the
// game's own ped scale for size, sliders up to 600% (Overdrive), masters, presets, Extra Controls and a Rig Self-Test.

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "features/body_rig_fx.h"
#include "features/bone_scaler_fx.h"
#include "engine/rage_engine.h"
#include "engine/scene_log.h"
#include "natives.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace R  = shades::engine::rage;
namespace SL = shades::engine::scene_log;

namespace shades::features::body_rig {

std::vector<std::string> g_extraLabels = { "(open Body Shape Pro as Jason or Lucia)" };

namespace {

// ============================================================================================
//  The sliders
// ============================================================================================
enum Group { G_CHEST, G_BELLY, G_HIPS, G_LEGS, G_ARMS, G_BACK };
const char* const kGroupName[kGroups] = { "Chest", "Belly & Waist", "Hips & Butt", "Legs", "Arms & Shoulders", "Back & Neck" };
const char* const kGroupDesc[kGroups] = {
    "Chest fat and muscle, breast size, height, spacing and roundness, cleavage, chest height",
    "Belly fat, muscle and roundness, love handles",
    "Hip fat, muscle, width and height; butt fat, muscle and size",
    "Thigh and calf fat and muscle",
    "Shoulder, upper arm and forearm fat and muscle, biceps, triceps",
    "Back fat and muscle, neck fat and muscle" };

// more / less: the game's control ids for values above and below the character's own (less 0: one input only).
const ControlInfo kCtl[kControls] = {
    { "chest_fat", "Chest Fat", G_CHEST, 0xFBC18785u, 0x47164EB7u, 1 },
    { "chest_muscle", "Chest Muscle", G_CHEST, 0xF8CA1901u, 0, 2 },
    { "breast_size", "Breast Size", G_CHEST, 0x377B0101u, 0x48F90678u, 0 },
    { "breast_height", "Breast Height", G_CHEST, 0xF9BC636Eu, 0x12B6DD5Fu, 0 },
    { "breast_spacing", "Breast Spacing", G_CHEST, 0xB3E7142Fu, 0x36C800C8u, 0 },
    { "breast_round", "Breast Roundness", G_CHEST, 0x8A7D0C78u, 0xB2EFCB7Fu, 0 },
    { "cleavage", "Cleavage", G_CHEST, 0xF9DC7B4Cu, 0xC7717EDFu, 0 },
    { "chest_height", "Chest Height", G_CHEST, 0xA064C82Bu, 0x9B89A2B0u, 0 },
    { "belly_fat", "Belly Fat", G_BELLY, 0xEFC858C0u, 0x74A5940Eu, 1 },
    { "belly_muscle", "Belly Muscle", G_BELLY, 0x860A629Au, 0, 2 },
    { "belly_round", "Belly Roundness", G_BELLY, 0xA1AEDE2Au, 0, 0 },
    { "love_handles", "Love Handles", G_BELLY, 0xB0C81E7Fu, 0x9FFEC641u, 1 },
    { "love_handles_muscle", "Love Handles Muscle", G_BELLY, 0x3F088CD7u, 0, 2 },
    { "hip_fat", "Hip Fat", G_HIPS, 0x0978BF99u, 0x596B89F1u, 1 },
    { "hip_muscle", "Hip Muscle", G_HIPS, 0xFC1AAED3u, 0, 2 },
    { "hip_width", "Hip Width", G_HIPS, 0x6C83D62Bu, 0, 0 },
    { "hip_height", "Hip Height", G_HIPS, 0xA64A2B22u, 0xEE16A69Cu, 0 },
    { "butt_fat", "Butt Fat", G_HIPS, 0xB65F7951u, 0x1D70BFC2u, 1 },
    { "butt_muscle", "Butt Muscle", G_HIPS, 0x2267FEEBu, 0, 2 },
    { "butt_size", "Butt Size", G_HIPS, 0x5A502AE2u, 0, 0 },
    { "thigh_fat", "Thigh Fat", G_LEGS, 0x525A6395u, 0x7636CA63u, 1 },
    { "thigh_muscle", "Thigh Muscle", G_LEGS, 0x9E37DC2Eu, 0, 2 },
    { "calf_fat", "Calf Fat", G_LEGS, 0x4C92B04Au, 0xB3925C52u, 1 },
    { "calf_muscle", "Calf Muscle", G_LEGS, 0x798AA11Fu, 0, 2 },
    { "shoulder_fat", "Shoulder Fat", G_ARMS, 0x6D8264CAu, 0xFB039566u, 1 },
    { "shoulder_muscle", "Shoulder Muscle", G_ARMS, 0xAB82DA7Bu, 0, 2 },
    { "upper_arm_fat", "Upper Arm Fat", G_ARMS, 0xC8A41369u, 0x5A7029E5u, 1 },
    { "upper_arm_muscle", "Upper Arm Muscle", G_ARMS, 0x37657A6Bu, 0, 2 },
    { "biceps", "Biceps", G_ARMS, 0xC0FD5915u, 0, 2 },
    { "triceps", "Triceps", G_ARMS, 0xA981E727u, 0, 2 },
    { "forearm_fat", "Forearm Fat", G_ARMS, 0x7E5F130Bu, 0x49C5AC98u, 1 },
    { "forearm_muscle", "Forearm Muscle", G_ARMS, 0x33C4E1EAu, 0, 2 },
    { "back_fat", "Back Fat", G_BACK, 0x722B3991u, 0xE79422CFu, 1 },
    { "back_muscle", "Back Muscle", G_BACK, 0x083E8443u, 0, 2 },
    { "neck_fat", "Neck Fat", G_BACK, 0x334633C1u, 0xEFC4DBFFu, 1 },
    { "neck_muscle", "Neck Muscle", G_BACK, 0x97D111CFu, 0, 2 },
};
constexpr float kCtlMin = -0.5f;
constexpr float kCtlMaxSafe = 1.5f;        // the game's own range (Kerosene's limit)
constexpr float kCtlMaxOver = 7.0f;        // Overdrive: 600% on top of the character's own

// Face: head bones moved or scaled. Kinds: scale along the head's side / up / forward / all axes, move sideways
// (mirrored on the right), up, forward, back. lo / hi in the bone's units (scale share or metres).
enum FaceKind { F_SIDE, F_UP, F_FWD, F_ALL, F_MSIDE, F_MUP, F_MFWD, F_MBACK };
enum FaceSection { S_HEAD, S_JAW, S_CHEEKS, S_EYES, S_EARS, S_NECK };
const char* const kFaceSection[kFaceSect] = { "Head", "Jaw & Chin", "Cheeks", "Eyes", "Ears", "Teeth & Neck" };
struct FaceCtl { FaceInfo info; const char* bone[2]; int kind; float lo, hi; bool random; bool capped; };
// capped: the head and the eyes keep the game-safe growth even in Overdrive (no child-like proportions).
const FaceCtl kFaceCtl[kFace] = {
    { { "head_w", "Head Width", S_HEAD }, { "bm_head", nullptr }, F_SIDE, -0.15f, 0.10f, true, true },
    { { "head_h", "Head Height", S_HEAD }, { "bm_head", nullptr }, F_UP, -0.15f, 0.10f, true, true },
    { { "head_d", "Head Depth", S_HEAD }, { "bm_head", nullptr }, F_FWD, -0.15f, 0.10f, true, true },
    { { "occ", "Back of the Head", S_HEAD }, { "bm_occipitalis", nullptr }, F_MBACK, -0.010f, 0.012f, true, false },
    { { "jaw_s", "Jaw Size", S_JAW }, { "fb_jaw", nullptr }, F_ALL, -0.12f, 0.12f, true, false },
    { { "jaw_w", "Jaw Width", S_JAW }, { "fb_jaw", nullptr }, F_SIDE, -0.25f, 0.25f, true, false },
    { { "jaw_f", "Jaw Forward", S_JAW }, { "fb_jaw", nullptr }, F_MFWD, -0.012f, 0.012f, true, false },
    { { "jaw_u", "Jaw Height", S_JAW }, { "fb_jaw", nullptr }, F_MUP, -0.012f, 0.012f, true, false },
    { { "chin_s", "Chin Size", S_JAW }, { "bm_chin", nullptr }, F_ALL, -0.30f, 0.30f, true, false },
    { { "chin_w", "Chin Width", S_JAW }, { "bm_chin", nullptr }, F_SIDE, -0.30f, 0.30f, true, false },
    { { "chin_f", "Chin Forward", S_JAW }, { "bm_chin", nullptr }, F_MFWD, -0.012f, 0.012f, true, false },
    { { "chin_u", "Chin Height", S_JAW }, { "bm_chin", nullptr }, F_MUP, -0.012f, 0.012f, true, false },
    { { "cheek_s", "Cheek Fullness", S_CHEEKS }, { "bm_l_cheek", "bm_r_cheek" }, F_ALL, -0.30f, 0.30f, true, false },
    { { "cheek_o", "Cheeks Out", S_CHEEKS }, { "bm_l_cheek", "bm_r_cheek" }, F_MSIDE, -0.010f, 0.010f, true, false },
    { { "cheek_u", "Cheek Height", S_CHEEKS }, { "bm_l_cheek", "bm_r_cheek" }, F_MUP, -0.010f, 0.010f, true, false },
    { { "eye_s", "Eye Size", S_EYES }, { "fb_l_eyeball", "fb_r_eyeball" }, F_ALL, -0.12f, 0.12f, true, true },
    { { "eye_o", "Eye Spacing", S_EYES }, { "fb_l_eyeball", "fb_r_eyeball" }, F_MSIDE, -0.004f, 0.004f, true, false },
    { { "eye_u", "Eye Height", S_EYES }, { "fb_l_eyeball", "fb_r_eyeball" }, F_MUP, -0.004f, 0.004f, true, false },
    { { "eye_f", "Eye Depth", S_EYES }, { "fb_l_eyeball", "fb_r_eyeball" }, F_MFWD, -0.004f, 0.004f, true, false },
    { { "iris_s", "Iris Size", S_EYES }, { "fb_l_iris", "fb_r_iris" }, F_ALL, -0.25f, 0.25f, false, true },
    { { "pupil_s", "Pupil Size", S_EYES }, { "fb_l_pupil", "fb_r_pupil" }, F_ALL, -0.50f, 0.80f, false, true },
    { { "ear_s", "Ear Size", S_EARS }, { "earrig_l_canal", "earrig_r_canal" }, F_ALL, -0.25f, 0.30f, true, false },
    { { "ear_o", "Ears Out", S_EARS }, { "earrig_l_canal", "earrig_r_canal" }, F_MSIDE, -0.008f, 0.008f, true, false },
    { { "ear_u", "Ear Height", S_EARS }, { "earrig_l_canal", "earrig_r_canal" }, F_MUP, -0.008f, 0.008f, true, false },
    { { "ear_lobe", "Earlobe Size", S_EARS }, { "earrig_l_lobe", "earrig_r_lobe" }, F_ALL, -0.40f, 0.60f, true, false },
    { { "ear_top_u", "Ear Tips Height", S_EARS }, { "earrig_l_top", "earrig_r_top" }, F_MUP, -0.006f, 0.008f, true, false },
    { { "ear_top_o", "Ear Tips Out", S_EARS }, { "earrig_l_top", "earrig_r_top" }, F_MSIDE, -0.006f, 0.008f, true, false },
    { { "teeth_s", "Teeth Size", S_NECK }, { "fb_teeth_root_top", "fb_teeth_root_bot" }, F_ALL, -0.12f, 0.15f, false, false },
    { { "throat", "Throat", S_NECK }, { "bm_throat2", nullptr }, F_MFWD, -0.008f, 0.010f, true, false },
    { { "neck_w", "Neck Sides", S_NECK }, { "bm_l_mastoid2", "bm_r_mastoid2" }, F_MSIDE, -0.008f, 0.010f, true, false },
};

// Clothes fit, in centimetres: a garment's own bones move outward (or inward) from the body. The last two move body
// bones along their own line (shoulder width, arm length), only longer.
const FitInfo kFitCtl[kFit] = {
    { "chest", "Clothes at the Chest", "Moves the clothes away from the body (or onto it) around the chest", -6.f },
    { "waist", "Clothes at the Waist", "Around the waist and belly", -6.f },
    { "hips", "Clothes at the Hips", "Around the hips and the butt", -6.f },
    { "legs", "Clothes at the Legs", "Around the thighs and knees", -6.f },
    { "shoulders", "Clothes at the Shoulders", "Around the shoulders and the neck", -6.f },
    { "bust", "Bust of the Clothes", "The cups of a bra or a top's bust", -6.f },
    { "shoulder_w", "Shoulder Width", "Each shoulder further out: the body and what's worn on it move together", 0.f },
    { "arm_len", "Arm Length", "Longer arms: the body and what's worn on it move together", 0.f },
};
constexpr int   kFitAxial = 6;
constexpr float kFitHi = 10.f;
struct FitBone { const char* name; int grp; };
const FitBone kFitBones[] = {
    {"gm_bra_c_spine4_c", 5}, {"gm_bra_l_breast01_c", 5}, {"gm_bra_l_breast02_c", 5}, {"gm_bra_l_breast02_i", 5},
    {"gm_bra_l_breast02_o", 5}, {"gm_bra_l_breast03_c", 5}, {"gm_bra_l_breast03_i", 5}, {"gm_bra_l_breast03_o", 5},
    {"gm_bra_l_breast04_c", 5}, {"gm_bra_l_breast04_i", 5}, {"gm_bra_l_strap01_c", 5}, {"gm_bra_r_breast01_c", 5},
    {"gm_bra_r_breast02_c", 5}, {"gm_bra_r_breast02_i", 5}, {"gm_bra_r_breast02_o", 5}, {"gm_bra_r_breast03_c", 5},
    {"gm_bra_r_breast03_i", 5}, {"gm_bra_r_breast03_o", 5}, {"gm_bra_r_breast04_c", 5}, {"gm_bra_r_breast04_i", 5},
    {"gm_bra_r_strap01_c", 5},
    {"gm_l01_c_pelvis_cb", 2}, {"gm_l01_c_pelvis_cf", 2}, {"gm_l01_c_pelvis_cm", 2}, {"gm_l01_c_pelvis_l", 2},
    {"gm_l01_c_pelvis_lb", 2}, {"gm_l01_c_pelvis_lf", 2}, {"gm_l01_c_pelvis_r", 2}, {"gm_l01_c_pelvis_rb", 2},
    {"gm_l01_c_pelvis_rf", 2},
    {"gm_l01_c_spine0_cb", 1}, {"gm_l01_c_spine0_cf", 1}, {"gm_l01_c_spine0_l", 1}, {"gm_l01_c_spine0_lb", 1},
    {"gm_l01_c_spine0_lf", 1}, {"gm_l01_c_spine0_r", 1}, {"gm_l01_c_spine0_rb", 1}, {"gm_l01_c_spine0_rf", 1},
    {"gm_l01_c_spine1_cb", 1}, {"gm_l01_c_spine1_cf", 1}, {"gm_l01_c_spine1_l", 1}, {"gm_l01_c_spine1_lb", 1},
    {"gm_l01_c_spine1_lf", 1}, {"gm_l01_c_spine1_r", 1}, {"gm_l01_c_spine1_rb", 1}, {"gm_l01_c_spine1_rf", 1},
    {"gm_l01_l_knee_cb", 3}, {"gm_l01_l_knee_cf", 3}, {"gm_l01_l_knee_i", 3}, {"gm_l01_l_knee_o", 3},
    {"gm_l01_l_thigh01_cb", 3}, {"gm_l01_l_thigh01_cf", 3}, {"gm_l01_l_thigh01_i", 3}, {"gm_l01_l_thigh01_o", 3},
    {"gm_l01_l_thigh02_cb", 3}, {"gm_l01_l_thigh02_cf", 3}, {"gm_l01_l_thigh02_i", 3}, {"gm_l01_l_thigh02_o", 3},
    {"gm_l01_l_thighbutt_cb", 2},
    {"gm_l01_r_knee_cb", 3}, {"gm_l01_r_knee_cf", 3}, {"gm_l01_r_knee_i", 3}, {"gm_l01_r_knee_o", 3},
    {"gm_l01_r_thigh01_cb", 3}, {"gm_l01_r_thigh01_cf", 3}, {"gm_l01_r_thigh01_i", 3}, {"gm_l01_r_thigh01_o", 3},
    {"gm_l01_r_thigh02_cb", 3}, {"gm_l01_r_thigh02_cf", 3}, {"gm_l01_r_thigh02_i", 3}, {"gm_l01_r_thigh02_o", 3},
    {"gm_l01_r_thighbutt_cb", 2},
    {"gm_u01_c_neck1_cb", 4}, {"gm_u01_c_neck1_cf", 4}, {"gm_u01_c_neck1_lb", 4}, {"gm_u01_c_neck1_lf", 4},
    {"gm_u01_c_neck1_rb", 4}, {"gm_u01_c_neck1_rf", 4},
    {"gm_u01_c_pelvis_cb", 2}, {"gm_u01_c_pelvis_cf", 2}, {"gm_u01_c_pelvis_l", 2}, {"gm_u01_c_pelvis_lb", 2},
    {"gm_u01_c_pelvis_lf", 2}, {"gm_u01_c_pelvis_r", 2}, {"gm_u01_c_pelvis_rb", 2}, {"gm_u01_c_pelvis_rf", 2},
    {"gm_u01_c_spine0_cb", 1}, {"gm_u01_c_spine0_cf", 1}, {"gm_u01_c_spine0_l", 1}, {"gm_u01_c_spine0_lb", 1},
    {"gm_u01_c_spine0_lf", 1}, {"gm_u01_c_spine0_r", 1}, {"gm_u01_c_spine0_rb", 1}, {"gm_u01_c_spine0_rf", 1},
    {"gm_u01_c_spine1_cb", 1}, {"gm_u01_c_spine1_cf", 1}, {"gm_u01_c_spine1_l", 1}, {"gm_u01_c_spine1_lb", 1},
    {"gm_u01_c_spine1_lf", 1}, {"gm_u01_c_spine1_r", 1}, {"gm_u01_c_spine1_rb", 1}, {"gm_u01_c_spine1_rf", 1},
    {"gm_u01_c_spine3_cb", 0}, {"gm_u01_c_spine3_cf", 0}, {"gm_u01_c_spine3_l", 0}, {"gm_u01_c_spine3_lb", 0},
    {"gm_u01_c_spine3_lf", 0}, {"gm_u01_c_spine3_r", 0}, {"gm_u01_c_spine3_rb", 0}, {"gm_u01_c_spine3_rf", 0},
    {"gm_u01_c_spine4_cb", 0}, {"gm_u01_c_spine4_cf", 0}, {"gm_u01_c_spine4_lb", 0}, {"gm_u01_c_spine4_lf", 0},
    {"gm_u01_c_spine4_rb", 0}, {"gm_u01_c_spine4_rf", 0},
    {"gm_u01_c_spine5_cb", 0}, {"gm_u01_c_spine5_cf", 0}, {"gm_u01_c_spine5_lb", 0}, {"gm_u01_c_spine5_lf", 0},
    {"gm_u01_c_spine5_rb", 0}, {"gm_u01_c_spine5_rf", 0},
    {"gm_u01_c_thigh01_cb", 3}, {"gm_u01_c_thigh01_cf", 3}, {"gm_u01_c_trap", 4},
    {"gm_u01_l_armpit", 0}, {"gm_u01_l_delt_b", 4}, {"gm_u01_l_delt_f", 4}, {"gm_u01_l_delt_o", 4},
    {"gm_u01_l_thigh01_cb", 3}, {"gm_u01_l_thigh01_cf", 3}, {"gm_u01_l_thigh01_o", 3}, {"gm_u01_l_trap", 4},
    {"gm_u01_r_armpit", 0}, {"gm_u01_r_delt_b", 4}, {"gm_u01_r_delt_f", 4}, {"gm_u01_r_delt_o", 4},
    {"gm_u01_r_thigh01_cb", 3}, {"gm_u01_r_thigh01_cf", 3}, {"gm_u01_r_thigh01_o", 3}, {"gm_u01_r_trap", 4},
    {"skel_l_upperarm", 6}, {"skel_r_upperarm", 6},
    {"skel_l_forearm", 7}, {"skel_r_forearm", 7}, {"skel_l_hand", 7}, {"skel_r_hand", 7},
};
constexpr int NFB = int(sizeof kFitBones / sizeof kFitBones[0]);

const BounceInfo kBounceCtl[kBounce] = {
    { "breast", "Breast Bounce", "Breasts swing on a spring that follows the body (0 = the game's own motion). The bra and top swing along", 200.f, 0.f },
    { "butt", "Butt Bounce", "The butt swings on a spring that follows the body (0 = the game's own motion). The clothes over it swing along", 200.f, 0.f },
    { "soft", "Bounce Softness", "How slowly it swings: higher is softer and slower", 100.f, 50.f },
    { "settle", "Bounce Settling", "How long it keeps swinging after a move: higher swings on for longer", 100.f, 50.f },
};
const char* const kBounceBone[2][2] = { { "sec_l_full_breast", "sec_r_full_breast" }, { "bm_l_butt", "bm_r_butt" } };

// ============================================================================================
//  Each character's shape (ShadesBodyRig.ini)
// ============================================================================================
enum Who { JASON = 0, LUCIA = 1 };
struct Shape {
    float body[kControls] = {};
    float size = 100.f;
    float face[kFace] = {};
    float fit[kFit] = {};
    float bounce[kBounce] = { 0.f, 0.f, 50.f, 50.f };
    std::map<uint32_t, float> base;    // the character's own control values, read before anything was written
    std::map<uint32_t, float> extra;   // Extra Controls: id -> percent
};
Shape g_sh[2];
int   g_who = -1;                       // the character the menu shows now
bool  g_loaded = false, g_dirtySave = false;
bool  g_overdrive = true;
DWORD g_saveAt = 0;

const char* whoKey(int w) { return w == JASON ? "jason" : "lucia"; }
const char* whoName(int w) { return w == JASON ? "Jason" : "Lucia"; }

std::string iniPath() {
    HMODULE hm = nullptr;
    char path[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(&iniPath), &hm) && GetModuleFileNameA(hm, path, MAX_PATH) > 0) {
        std::string d(path);
        const size_t slash = d.find_last_of("\\/");
        if (slash != std::string::npos) { d.resize(slash + 1); return d + "ShadesBodyRig.ini"; }
    }
    return "scripts\\ShadesBodyRig.ini";
}

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void loadIni() {
    std::ifstream in(iniPath());
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream iss(line);
        std::string k;
        float v = 0.f;
        if (!(iss >> k >> v) || !std::isfinite(v)) continue;
        if (k == "opt.overdrive") { g_overdrive = v != 0.f; continue; }
        const size_t dot = k.find('.');
        if (dot == std::string::npos) continue;
        const std::string who = k.substr(0, dot), rest = k.substr(dot + 1);
        const int w = who == "jason" ? JASON : who == "lucia" ? LUCIA : -1;
        if (w < 0) continue;
        Shape& s = g_sh[w];
        auto after = [&](const char* p) -> const char* { const size_t n = std::strlen(p); return rest.compare(0, n, p) == 0 ? rest.c_str() + n : nullptr; };
        if (const char* b = after("body.")) { for (int i = 0; i < kControls; ++i) if (!std::strcmp(b, kCtl[i].key)) s.body[i] = clampf(v, -100.f, 600.f); }
        else if (const char* f = after("face.")) { for (int i = 0; i < kFace; ++i) if (!std::strcmp(f, kFaceCtl[i].info.key)) s.face[i] = clampf(v, -100.f, 300.f); }
        else if (const char* t = after("fit.")) { for (int i = 0; i < kFit; ++i) if (!std::strcmp(t, kFitCtl[i].key)) s.fit[i] = clampf(v, kFitCtl[i].lo, kFitHi); }
        else if (const char* o = after("bounce.")) { for (int i = 0; i < kBounce; ++i) if (!std::strcmp(o, kBounceCtl[i].key)) s.bounce[i] = clampf(v, 0.f, kBounceCtl[i].hi); }
        else if (rest == "size") s.size = clampf(v, 50.f, 600.f);
        else if (const char* bb = after("base.")) { const uint32_t id = (uint32_t)std::strtoul(bb, nullptr, 16); if (id && s.base.size() < 4096) s.base[id] = clampf(v, -2.f, 8.f); }
        else if (const char* e = after("extra.")) { const uint32_t id = (uint32_t)std::strtoul(e, nullptr, 16); if (id && v != 0.f) s.extra[id] = clampf(v, -100.f, 600.f); }
    }
}

void saveIni() {
    std::ofstream out(iniPath(), std::ios::trunc);
    if (!out.is_open()) { SL::event("BODYRIG", "could not write %s", iniPath().c_str()); return; }
    out << "# ShadesMenu Body Shape Pro: Jason's and Lucia's body, face, clothes fit and bounce.\n"
           "# base.* are the character's own body values, read before anything was changed: delete this file to start over.\n";
    out << "opt.overdrive " << (g_overdrive ? 1 : 0) << "\n";
    char b[96];
    for (int w = 0; w < 2; ++w) {
        const Shape& s = g_sh[w];
        const char* p = whoKey(w);
        for (int i = 0; i < kControls; ++i) if (s.body[i] != 0) { std::snprintf(b, sizeof b, "%s.body.%s %g\n", p, kCtl[i].key, s.body[i]); out << b; }
        if (s.size != 100.f) { std::snprintf(b, sizeof b, "%s.size %g\n", p, s.size); out << b; }
        for (int i = 0; i < kFace; ++i) if (s.face[i] != 0) { std::snprintf(b, sizeof b, "%s.face.%s %g\n", p, kFaceCtl[i].info.key, s.face[i]); out << b; }
        for (int i = 0; i < kFit; ++i) if (s.fit[i] != 0) { std::snprintf(b, sizeof b, "%s.fit.%s %g\n", p, kFitCtl[i].key, s.fit[i]); out << b; }
        for (int i = 0; i < kBounce; ++i) if (s.bounce[i] != kBounceCtl[i].def) { std::snprintf(b, sizeof b, "%s.bounce.%s %g\n", p, kBounceCtl[i].key, s.bounce[i]); out << b; }
        for (const auto& kv : s.extra) { std::snprintf(b, sizeof b, "%s.extra.%08X %g\n", p, kv.first, kv.second); out << b; }
        for (const auto& kv : s.base) { std::snprintf(b, sizeof b, "%s.base.%08X %.6g\n", p, kv.first, kv.second); out << b; }
    }
}
void touch() { g_dirtySave = true; g_saveAt = GetTickCount() + 1000; }

bool anyBody(const Shape& s) { for (float v : s.body) if (v != 0) return true; return !s.extra.empty(); }
bool anyFace(const Shape& s) { for (float v : s.face) if (v != 0) return true; return false; }
bool anyFit(const Shape& s) { for (float v : s.fit) if (v != 0) return true; return false; }
bool anyBounce(const Shape& s) { return s.bounce[0] > 0 || s.bounce[1] > 0; }

float faceValue(int i, float pct) {
    const FaceCtl& c = kFaceCtl[i];
    const float mul = g_overdrive && !c.capped ? 3.f : 1.f;
    const float v = pct >= 0 ? pct / 100.f * c.hi : -pct / 100.f * c.lo;
    return clampf(v, c.lo, c.hi * mul);
}

// ============================================================================================
//  The game (build 1.0.2.1 only)
// ============================================================================================
constexpr uint32_t kPeStamp = 0x6AF783D4u;
constexpr uint32_t kImageSize = 0x0B06D000u;
constexpr uint32_t kEntityFromId = 0x04D9FA40, kSetParam = 0x04F95310;
constexpr uint32_t kBoneIndex = 0x000746E0, kSkelUpdate = 0x04DA4DB0, kBoneParent = 0x04DA5A50;
constexpr uint32_t kWorldPos = 0x04FB4F10, kWorldRot = 0x05129280;
constexpr uint32_t kType3 = 0x0ABC3B18, kType1 = 0x099A9FE8, kType2 = 0x0A95DF30;
constexpr uint32_t kBodyDof = 0x2DEEFADDu;
struct Sig { uint32_t rva; uint8_t n; uint8_t b[16]; };
const Sig kCoreSigs[] = {
    { kEntityFromId, 16, { 0x48, 0x83, 0xEC, 0x28, 0xE8, 0x17, 0x00, 0x00, 0x00, 0x48, 0x85, 0xC0, 0x74, 0x09, 0x48, 0x8B } },
    { kSetParam, 16, { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x58 } },
};
const Sig kPoseSigs[] = {
    { kBoneIndex, 16, { 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x38 } },
    { kSkelUpdate, 16, { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x81, 0xD4, 0x01, 0x00, 0x00, 0x85, 0xC0, 0x7E, 0x4A } },
    { kWorldPos, 16, { 0x56, 0x57, 0x48, 0x83, 0xEC, 0x68, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x50, 0x41, 0x83, 0xF8, 0xFF } },
    { kWorldRot, 16, { 0x56, 0x57, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0xC5, 0x78, 0x29, 0x8C, 0x24, 0x80, 0x00 } },
};

uintptr_t g_base = 0;
int g_state = 0;                       // 0 not checked, 1 usable, -1 not usable
const char* g_why = "";
std::string g_poseWhy;                 // why face / fit / bounce can't run ("" when they can)
std::atomic<bool> g_coreFault{ false };
std::atomic<int>  g_poseFault{ 0 };

bool peek(uintptr_t a, void* out, size_t n) {
    if (a < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(a), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
template <class T> bool rd(uintptr_t a, T& v) { return peek(a, &v, sizeof(T)); }
bool sigOk(const Sig& s) {
    uint8_t now[16] = {};
    return g_base && peek(g_base + s.rva, now, s.n) && std::memcmp(now, s.b, s.n) == 0;
}

bool check() {
    if (g_state) return g_state > 0;
    g_state = -1;
    g_base = R::gameBase();
    uint32_t pe = 0, stamp = 0;
    if (!g_base || !rd(g_base + 0x3C, pe) || pe < 0x40 || pe > 0x1000 || !rd(g_base + pe + 8, stamp)) { g_why = "the game image can't be read"; return false; }
    if (stamp != kPeStamp || (R::gameSize() && R::gameSize() != kImageSize)) {
        g_why = "needs game build 1.0.2.1";
        SL::event("BODYRIG", "locked: game stamp %08X size %llX (needs %08X / %08X)", stamp, (unsigned long long)R::gameSize(), kPeStamp, kImageSize);
        return false;
    }
    for (const Sig& s : kCoreSigs)
        if (!sigOk(s)) {
            g_why = "the game's body-control routines aren't where 1.0.2.1 has them";
            SL::event("BODYRIG", "locked: the bytes at GAME+%08X don't match", s.rva);
            return false;
        }
    for (const Sig& s : kPoseSigs)
        if (!sigOk(s)) {
            g_poseWhy = "the game's skeleton routines aren't where 1.0.2.1 has them";
            SL::event("BODYRIG", "face, fit and bounce locked: the bytes at GAME+%08X don't match", s.rva);
            break;
        }
    g_state = 1;
    SL::event("BODYRIG", "bound to the game (image %llX)%s", (unsigned long long)g_base, g_poseWhy.empty() ? "" : "; face / fit / bounce off");
    return true;
}

// ---- body controls ------------------------------------------------------------------------
uintptr_t guardedEntity(uint32_t id) {
    __try {
        return reinterpret_cast<uintptr_t (*)(uint32_t)>(g_base + kEntityFromId)(id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_coreFault = true;
        return 0;
    }
}
bool guardedSet(uintptr_t store, uint32_t id, float v) {
    if (!store || g_coreFault.load()) return false;
    __try {
        reinterpret_cast<void (*)(uintptr_t, uint32_t, float)>(g_base + kSetParam)(store, id, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_coreFault = true;
        return false;
    }
}
// A component of an object by its type: six candidate slots at +0x18 + type * 6, 0x1E meaning none; the slot's
// pointer is at +0xA0 + slot * 8.
uintptr_t component(uintptr_t obj, size_t type) {
    for (int k = 0; k < 6; ++k) {
        uint8_t s = 0;
        if (!rd(obj + 0x18 + type * 6 + k, s)) return 0;
        if (s != 0x1E) {
            uintptr_t v = 0;
            return rd(obj + 0xA0 + size_t(s) * 8, v) ? v : 0;
        }
    }
    return 0;
}
uintptr_t storeOf(void* pedPtr) {
    const uintptr_t ped = reinterpret_cast<uintptr_t>(pedPtr);
    uint32_t ecs = 0;
    if (!ped || !rd(ped + 0x9C, ecs) || !ecs) return 0;
    const uintptr_t ent = guardedEntity(ecs);
    uint8_t t3 = 0, t1 = 0, t2 = 0;
    if (!ent || !rd(g_base + kType3, t3) || !rd(g_base + kType1, t1) || !rd(g_base + kType2, t2)) return 0;
    const uintptr_t x = component(ent, t3);
    uintptr_t obj = 0, c = 0, s = 0;
    if (!x || !rd(x + 8, obj) || !obj) return 0;
    const uintptr_t a = component(obj, t1);
    uint8_t i = 0xFF;
    if (!a || !rd(a + 0x18, c) || !c || !rd(c + 0xC0 + t2, i) || i == 0xFF || !rd(c + 0x10 + size_t(i) * 8, s)) return 0;
    return s;
}
struct Dof { uint32_t id = 0, type = 0; float value = 0.f; bool has = false; };
// type 0: every entry; else only that type.
void dofsOf(uintptr_t s, std::vector<Dof>& out, uint32_t onlyType = kBodyDof) {
    out.clear();
    uintptr_t list = 0, frame = 0;
    uint32_t n = 0;
    if (!s || !rd(s + 0x20, list) || !rd(s + 0x50, n) || n == 0 || n > 50000) return;
    rd(s + 0x68, frame);
    for (uint32_t k = 0; k < n; ++k) {
        uint32_t id = 0, ty = 0;
        uint16_t slot = 0;
        if (!rd(list + k * 12, id) || !rd(list + k * 12 + 4, ty) || !rd(list + k * 12 + 0xA, slot)) break;
        if (onlyType && ty != onlyType) continue;
        Dof d;
        d.id = id; d.type = ty;
        if (frame) d.has = rd(frame + size_t(slot) * 4, d.value) && std::isfinite(d.value);
        out.push_back(d);
    }
}
const Dof* findDof(const std::vector<Dof>& v, uint32_t id) {
    for (const Dof& d : v) if (d.id == id) return &d;
    return nullptr;
}
int ctlOf(uint32_t id) {
    for (int i = 0; i < kControls; ++i) if (kCtl[i].more == id || (kCtl[i].less && kCtl[i].less == id)) return i;
    return -1;
}

// ============================================================================================
//  The pose features (called from the Bone Scaler's BuildBonePose hook, on game threads)
// ============================================================================================
struct Skel {
    uintptr_t obj = 0, buf = 0;
    int n = 0;
    uint32_t count = 0;
    uintptr_t slotTab() const { return buf + size_t(2 * n + 1) * 48; }
};
bool openSkel(void* ped, Skel& s) {
    s = {};
    R::PedSkeleton sk;
    if (!R::getPedSkeleton(ped, sk) || sk.slots > 2048) return false;
    s.obj = sk.skel; s.buf = sk.block; s.n = sk.slots; s.count = (uint32_t)sk.bones;
    return true;
}
uint32_t joaatLower(const char* str) {
    uint32_t h = 0;
    for (; *str; ++str) {
        char c = *str;
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
        h += (uint8_t)c; h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}
int boneIndexSeh(uintptr_t skel, uint32_t id) {
    int ix = -1;
    __try {
        if (!reinterpret_cast<bool (*)(uintptr_t, uint32_t, int*)>(g_base + kBoneIndex)(skel, id, &ix)) ix = -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ix = -1;
    }
    return ix;
}
int boneIndex(uintptr_t skel, const char* name) { return boneIndexSeh(skel, joaatLower(name)); }
int slotOf(const Skel& s, int bone) {
    int16_t slot = -1;
    if (bone < 0 || bone >= int(s.count) || !rd(s.slotTab() + size_t(bone) * 2, slot) || slot < 0 || slot >= s.n) return -1;
    return slot;
}
int parentOf(const Skel& s, int bone) {
    if (bone < 0) return -1;
    __try {
        return reinterpret_cast<int (*)(uintptr_t, int)>(g_base + kBoneParent)(s.obj, bone);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}
struct alignas(16) V4 { float x = 0, y = 0, z = 0, w = 0; };
bool worldPosSeh(uintptr_t skel, int bone, V4* v) {
    __try {
        reinterpret_cast<void (*)(uintptr_t, V4*, int)>(g_base + kWorldPos)(skel, v, bone);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool worldRotSeh(uintptr_t skel, int bone, V4* v) {
    __try {
        reinterpret_cast<void (*)(uintptr_t, V4*, int)>(g_base + kWorldRot)(skel, v, bone);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool worldPos(uintptr_t skel, int bone, float* o) {
    V4 v;
    if (bone < 0 || !worldPosSeh(skel, bone, &v) || !std::isfinite(v.x + v.y + v.z)) return false;
    o[0] = v.x, o[1] = v.y, o[2] = v.z;
    return true;
}
bool worldRot(uintptr_t skel, int bone, float* q) {
    V4 v;
    if (bone < 0 || !worldRotSeh(skel, bone, &v) || !std::isfinite(v.x + v.y + v.z + v.w)) return false;
    q[0] = v.x, q[1] = v.y, q[2] = v.z, q[3] = v.w;
    return true;
}
inline void qrot(const float* q, const float* v, float* o) {
    const float tx = 2 * (q[1] * v[2] - q[2] * v[1]), ty = 2 * (q[2] * v[0] - q[0] * v[2]), tz = 2 * (q[0] * v[1] - q[1] * v[0]);
    const float x = v[0] + q[3] * tx + (q[1] * tz - q[2] * ty);
    const float y = v[1] + q[3] * ty + (q[2] * tx - q[0] * tz);
    const float z = v[2] + q[3] * tz + (q[0] * ty - q[1] * tx);
    o[0] = x, o[1] = y, o[2] = z;
}
inline float vlen(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
using UpdateFn = void (*)(uintptr_t);

// Sets are bound on the script thread and read by whichever game thread poses the skeleton. Three of each rotate and
// a set is rebound at most every 100 ms, so a set a pose thread still reads is never the one being filled.
template <class T> struct Ring {
    T sets[3];
    std::atomic<T*> live{ nullptr };
    int next = 0;
    T* fresh() { T* s = &sets[next]; next = (next + 1) % 3; *s = T{}; return s; }
};

// ---- face -----------------------------------------------------------------------------------
struct FaceEnt { int slot = -1, bone = -1; float t[3] = { 0, 0, 0 }, s[3] = { 1, 1, 1 }, lt[3] = {}, bt[3] = {}, ls[3] = {}, bs[3] = { 1, 1, 1 }; bool seen = false; };
struct FaceSet { uintptr_t skel = 0; int n = 0, slots = 0; FaceEnt e[40]; };
Ring<FaceSet> g_face;
void facePose(uintptr_t skel) {
    FaceSet* S = g_face.live.load(std::memory_order_acquire);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    for (int i = 0; i < S->n; ++i) {
        FaceEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n) continue;
        float* d = reinterpret_cast<float*>(buf + size_t(e.slot) * 48);
        if (!e.seen || d[4] != e.lt[0] || d[5] != e.lt[1] || d[6] != e.lt[2]) e.bt[0] = d[4], e.bt[1] = d[5], e.bt[2] = d[6];
        if (!e.seen || d[8] != e.ls[0] || d[9] != e.ls[1] || d[10] != e.ls[2]) e.bs[0] = d[8], e.bs[1] = d[9], e.bs[2] = d[10];
        const float nt[3] = { e.bt[0] + e.t[0], e.bt[1] + e.t[1], e.bt[2] + e.t[2] };
        const float ns[3] = { e.bs[0] * e.s[0], e.bs[1] * e.s[1], e.bs[2] * e.s[2] };
        if (!std::isfinite(nt[0] + nt[1] + nt[2] + ns[0] + ns[1] + ns[2])) continue;
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        d[8] = ns[0], d[9] = ns[1], d[10] = ns[2];
        std::memcpy(e.lt, nt, 12), std::memcpy(e.ls, ns, 12);
        e.seen = true;
    }
    reinterpret_cast<UpdateFn>(g_base + kSkelUpdate)(skel);
}
bool faceBind(void* ped, const Shape& sh) {
    if (!anyFace(sh)) { g_face.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    auto idx = [&](const char* nm) { return boneIndex(s.obj, nm); };
    float el[3], er[3], hd[3], nk[3];
    if (!worldPos(s.obj, idx("fb_l_eyeball"), el) || !worldPos(s.obj, idx("fb_r_eyeball"), er) || !worldPos(s.obj, idx("skel_head"), hd) ||
        !worldPos(s.obj, idx("skel_neck1"), nk))
        return false;
    auto norm = [](float* v) {
        const float l = vlen(v);
        if (!(l > 1e-6f)) return false;
        v[0] /= l, v[1] /= l, v[2] /= l;
        return true;
    };
    float side[3] = { el[0] - er[0], el[1] - er[1], el[2] - er[2] }, up[3] = { hd[0] - nk[0], hd[1] - nk[1], hd[2] - nk[2] };
    if (!norm(side)) return false;
    const float du = up[0] * side[0] + up[1] * side[1] + up[2] * side[2];
    for (int i = 0; i < 3; ++i) up[i] -= side[i] * du;
    if (!norm(up)) return false;
    float fwd[3] = { side[1] * up[2] - side[2] * up[1], side[2] * up[0] - side[0] * up[2], side[0] * up[1] - side[1] * up[0] };
    const float em[3] = { (el[0] + er[0]) / 2 - hd[0], (el[1] + er[1]) / 2 - hd[1], (el[2] + er[2]) / 2 - hd[2] };
    if (fwd[0] * em[0] + fwd[1] * em[1] + fwd[2] * em[2] < 0) fwd[0] = -fwd[0], fwd[1] = -fwd[1], fwd[2] = -fwd[2];
    const float* dir[3] = { side, up, fwd };
    FaceSet* live = g_face.live.load();
    FaceSet* S = g_face.fresh();
    S->skel = s.obj, S->slots = s.n;
    auto entry = [&](const char* bone) -> FaceEnt* {
        const int b = idx(bone), slot = slotOf(s, b);
        if (slot < 0) return nullptr;
        for (int i = 0; i < S->n; ++i)
            if (S->e[i].slot == slot) return &S->e[i];
        if (S->n >= 40) return nullptr;
        FaceEnt& e = S->e[S->n++];
        e.slot = slot, e.bone = b;
        if (live && live->skel == S->skel)
            for (int i = 0; i < live->n; ++i)
                if (live->e[i].slot == slot && live->e[i].seen) {
                    std::memcpy(e.lt, live->e[i].lt, 12), std::memcpy(e.bt, live->e[i].bt, 12), std::memcpy(e.ls, live->e[i].ls, 12), std::memcpy(e.bs, live->e[i].bs, 12);
                    e.seen = true;
                }
        return &e;
    };
    for (int c = 0; c < kFace; ++c) {
        const float v = faceValue(c, sh.face[c]);
        for (int k = 0; k < 2; ++k) {
            if (!kFaceCtl[c].bone[k]) continue;
            FaceEnt* e = entry(kFaceCtl[c].bone[k]);
            if (!e || v == 0) continue;
            const int kind = kFaceCtl[c].kind;
            if (kind == F_ALL) {
                for (float& x : e->s) x *= 1.f + v;
            } else if (kind <= F_FWD) {
                float q[4];
                if (!worldRot(s.obj, e->bone, q)) continue;
                int best = 0;
                float bd = -1;
                for (int a = 0; a < 3; ++a) {
                    const float ax[3] = { a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f };
                    float w[3];
                    qrot(q, ax, w);
                    const float d = std::fabs(w[0] * dir[kind][0] + w[1] * dir[kind][1] + w[2] * dir[kind][2]);
                    if (d > bd) bd = d, best = a;
                }
                e->s[best] *= 1.f + v;
            } else {
                float q[4];
                if (!worldRot(s.obj, parentOf(s, e->bone), q)) continue;
                const float* want = dir[kind == F_MBACK ? 2 : kind - F_MSIDE];
                const float sg = (kind == F_MSIDE && k == 1) || kind == F_MBACK ? -1.f : 1.f;
                const float wv[3] = { want[0] * v * sg, want[1] * v * sg, want[2] * v * sg };
                const float qc[4] = { -q[0], -q[1], -q[2], q[3] };
                float lv[3];
                qrot(qc, wv, lv);
                if (!std::isfinite(lv[0] + lv[1] + lv[2])) continue;
                for (int i = 0; i < 3; ++i) e->t[i] += lv[i];
            }
        }
    }
    g_face.live.store(S, std::memory_order_release);
    return true;
}

// ---- bounce ---------------------------------------------------------------------------------
struct BounceEnt { int slot = -1, pslot = -1, grp = 0, side = 0; float bt[3] = {}, lt[3] = {}, x[3] = {}, v[3] = {}; bool seen = false, init = false; };
struct BounceSet { uintptr_t skel = 0; int n = 0, slots = 0; float amt[2] = {}, k = 0, c = 0; int64_t last = 0; BounceEnt e[4]; };
Ring<BounceSet> g_bounce;
constexpr float kBounceMax = 0.05f;
float g_swing[4][3];
std::atomic<uintptr_t> g_swingSkel{ 0 };
void bouncePose(uintptr_t skel) {
    BounceSet* S = g_bounce.live.load(std::memory_order_acquire);
    if (g_swingSkel.load(std::memory_order_relaxed) == skel) g_swingSkel.store(0, std::memory_order_relaxed);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    static double qpf = 0;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (qpf == 0) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); qpf = double(f.QuadPart); }
    double dt = S->last ? double(now.QuadPart - S->last) / qpf : 0;
    const bool fresh = dt <= 0 || dt > 0.25;
    const bool again = !fresh && dt < 0.002;
    if (!again) S->last = now.QuadPart;
    dt = again ? 0 : (std::min)(dt, 1.0 / 30);
    const auto upd = reinterpret_cast<UpdateFn>(g_base + kSkelUpdate);
    upd(skel);
    bool wrote = false;
    std::memset(g_swing, 0, sizeof g_swing);
    for (int i = 0; i < S->n; ++i) {
        BounceEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n || e.pslot < 0 || e.pslot >= n) continue;
        float* d = reinterpret_cast<float*>(buf + size_t(e.slot) * 48);
        const float* P = reinterpret_cast<const float*>(buf + size_t(n + 1 + e.pslot) * 48);
        if (!e.seen || d[4] != e.lt[0] || d[5] != e.lt[1] || d[6] != e.lt[2]) e.bt[0] = d[4], e.bt[1] = d[5], e.bt[2] = d[6];
        const float sv[3] = { e.bt[0] * P[8], e.bt[1] * P[9], e.bt[2] * P[10] };
        float r[3];
        qrot(P, sv, r);
        const float pt[3] = { P[4] + r[0], P[5] + r[1], P[6] + r[2] };
        if (!std::isfinite(pt[0] + pt[1] + pt[2])) continue;
        const float dx = e.x[0] - pt[0], dy = e.x[1] - pt[1], dz = e.x[2] - pt[2];
        if (fresh || !e.init || dx * dx + dy * dy + dz * dz > 0.09f) {
            std::memcpy(e.x, pt, 12);
            e.v[0] = e.v[1] = e.v[2] = 0;
            e.init = true;
        }
        const int steps = again ? 0 : (std::max)(1, int(std::ceil(dt * 240.0)));
        const float h = steps ? float(dt / steps) : 0.f;
        for (int st = 0; st < steps; ++st)
            for (int a = 0; a < 3; ++a) {
                e.v[a] += (-S->k * (e.x[a] - pt[a]) - S->c * e.v[a]) * h;
                e.x[a] += e.v[a] * h;
            }
        float off[3] = { (e.x[0] - pt[0]) * S->amt[e.grp], (e.x[1] - pt[1]) * S->amt[e.grp], (e.x[2] - pt[2]) * S->amt[e.grp] };
        const float len = vlen(off);
        if (!std::isfinite(len)) { e.init = false; continue; }
        if (len > kBounceMax) for (float& o : off) o *= kBounceMax / len;
        std::memcpy(g_swing[(e.grp * 2 + e.side) & 3], off, 12);
        const float qc[4] = { -P[0], -P[1], -P[2], P[3] };
        float lo[3];
        qrot(qc, off, lo);
        for (int a = 0; a < 3; ++a) lo[a] = std::fabs(P[8 + a]) > 1e-3f ? lo[a] / P[8 + a] : 0.f;
        const float nt[3] = { e.bt[0] + lo[0], e.bt[1] + lo[1], e.bt[2] + lo[2] };
        if (!std::isfinite(nt[0] + nt[1] + nt[2])) continue;
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        std::memcpy(e.lt, nt, 12);
        e.seen = true;
        wrote = true;
    }
    g_swingSkel.store(skel, std::memory_order_relaxed);
    if (wrote) upd(skel);
}
bool bounceBind(void* ped, const Shape& sh) {
    if (!anyBounce(sh)) { g_bounce.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    BounceSet* live = g_bounce.live.load();
    BounceSet* S = g_bounce.fresh();
    S->skel = s.obj, S->slots = s.n;
    S->amt[0] = clampf(sh.bounce[0] / 100.f, 0.f, 2.f), S->amt[1] = clampf(sh.bounce[1] / 100.f, 0.f, 2.f);
    const float hz = 6.0f - 3.5f * clampf(sh.bounce[2] / 100.f, 0.f, 1.f);
    const float zeta = 0.45f - 0.37f * clampf(sh.bounce[3] / 100.f, 0.f, 1.f);
    const float w = 6.2831853f * hz;
    S->k = w * w, S->c = 2.f * zeta * w;
    for (int g = 0; g < 2; ++g)
        for (int k = 0; k < 2 && S->amt[g] > 0; ++k) {
            const int b = boneIndex(s.obj, kBounceBone[g][k]);
            const int sl = slotOf(s, b), ps = b >= 0 ? slotOf(s, parentOf(s, b)) : -1;
            if (sl < 0 || ps < 0) continue;
            BounceEnt& e = S->e[S->n++];
            e.slot = sl, e.pslot = ps, e.grp = g, e.side = k;
            if (live && live->skel == S->skel)
                for (int i = 0; i < live->n; ++i)
                    if (live->e[i].slot == sl) e = live->e[i], e.grp = g, e.side = k, e.pslot = ps;
        }
    g_bounce.live.store(S, std::memory_order_release);
    return true;
}

// ---- clothes fit ----------------------------------------------------------------------------
struct FitEnt { int slot = -1, grp = 0, pslot = -1, follow = -1; float fw = 0, bt[3] = {}, lt[3] = {}; bool seen = false; };
struct FitSet { uintptr_t skel = 0; int n = 0, slots = 0; float off[kFit] = {}; FitEnt e[NFB]; };
Ring<FitSet> g_fit;
int followOf(const char* name, float& w) {
    auto has = [&](const char* k) { return std::strstr(name, k) != nullptr; };
    w = 1.f;
    if (has("gm_bra_l_")) return 0;
    if (has("gm_bra_r_")) return 1;
    if (has("thighbutt")) return has("_l_thighbutt") ? 2 : 3;
    w = 0.6f;
    if (has("spine4_lf") || has("spine5_lf")) return 0;
    if (has("spine4_rf") || has("spine5_rf")) return 1;
    if (has("pelvis_lb") || has("gm_u01_l_thigh01_cb") || has("gm_l01_l_thigh01_cb")) return 2;
    if (has("pelvis_rb") || has("gm_u01_r_thigh01_cb") || has("gm_l01_r_thigh01_cb")) return 3;
    return -1;
}
void fitPose(uintptr_t skel) {
    FitSet* S = g_fit.live.load(std::memory_order_acquire);
    if (!S || S->skel != skel) return;
    const uintptr_t buf = *reinterpret_cast<uintptr_t*>(skel);
    const int n = *reinterpret_cast<int32_t*>(skel + 0x1D8);
    if (!buf || n != S->slots) return;
    const bool swing = g_swingSkel.load(std::memory_order_relaxed) == skel;
    bool wrote = false;
    for (int i = 0; i < S->n; ++i) {
        FitEnt& e = S->e[i];
        if (e.slot < 0 || e.slot >= n) continue;
        float jl[3] = { 0, 0, 0 };
        if (swing && e.follow >= 0 && e.pslot >= 0 && e.pslot < n) {
            const float* P = reinterpret_cast<const float*>(buf + size_t(n + 1 + e.pslot) * 48);
            const float qc[4] = { -P[0], -P[1], -P[2], P[3] };
            const float wo[3] = { g_swing[e.follow][0] * e.fw, g_swing[e.follow][1] * e.fw, g_swing[e.follow][2] * e.fw };
            qrot(qc, wo, jl);
            for (int a = 0; a < 3; ++a) jl[a] = std::fabs(P[8 + a]) > 1e-3f ? jl[a] / P[8 + a] : 0.f;
            if (!std::isfinite(jl[0] + jl[1] + jl[2])) jl[0] = jl[1] = jl[2] = 0;
        }
        float* d = reinterpret_cast<float*>(buf + size_t(e.slot) * 48);
        if (!e.seen || d[4] != e.lt[0] || d[5] != e.lt[1] || d[6] != e.lt[2]) e.bt[0] = d[4], e.bt[1] = d[5], e.bt[2] = d[6];
        if (e.grp >= kFitAxial) {
            const float al = vlen(e.bt);
            const float ao = (std::max)(0.f, S->off[e.grp]) * (e.grp == 7 ? 0.5f : 1.f);
            if (!std::isfinite(al) || al < 0.01f) continue;
            const float k = 1.f + ao / al;
            const float at[3] = { e.bt[0] * k, e.bt[1] * k, e.bt[2] * k };
            d[4] = at[0], d[5] = at[1], d[6] = at[2];
            std::memcpy(e.lt, at, 12);
            e.seen = wrote = true;
            continue;
        }
        const float len = std::sqrt(e.bt[1] * e.bt[1] + e.bt[2] * e.bt[2]);
        if (!std::isfinite(len)) continue;
        float o = len < 0.01f ? 0.f : S->off[e.grp];
        if (o < -len * 0.8f) o = -len * 0.8f;
        const float ul = len < 0.01f ? 1.f : len;
        const float nt[3] = { e.bt[0] + jl[0], e.bt[1] + e.bt[1] / ul * o + jl[1], e.bt[2] + e.bt[2] / ul * o + jl[2] };
        d[4] = nt[0], d[5] = nt[1], d[6] = nt[2];
        std::memcpy(e.lt, nt, 12);
        e.seen = wrote = true;
    }
    if (wrote) reinterpret_cast<UpdateFn>(g_base + kSkelUpdate)(skel);
}
bool fitBind(void* ped, const Shape& sh) {
    if (!anyFit(sh) && !anyBounce(sh)) { g_fit.live.store(nullptr, std::memory_order_release); return true; }
    Skel s;
    if (!openSkel(ped, s)) return false;
    FitSet* live = g_fit.live.load();
    FitSet* S = g_fit.fresh();
    S->skel = s.obj, S->slots = s.n;
    for (int c = 0; c < kFit; ++c) S->off[c] = clampf(sh.fit[c], kFitCtl[c].lo, kFitHi) * 0.01f;
    for (const FitBone& b : kFitBones) {
        float fw = 0;
        int follow = followOf(b.name, fw);
        if (follow >= 0 && sh.bounce[follow / 2] <= 0) follow = -1;
        if (S->off[b.grp] == 0 && follow < 0) continue;
        const int bi = boneIndex(s.obj, b.name), slot = slotOf(s, bi);
        if (slot < 0) continue;
        int pslot = -1;
        if (follow >= 0 && (pslot = slotOf(s, parentOf(s, bi))) < 0) follow = -1;
        if (S->off[b.grp] == 0 && follow < 0) continue;
        if (S->n >= NFB) break;
        FitEnt& e = S->e[S->n++];
        if (live && live->skel == S->skel)
            for (int i = 0; i < live->n; ++i)
                if (live->e[i].slot == slot) e = live->e[i];
        e.slot = slot, e.grp = b.grp, e.pslot = pslot, e.follow = follow, e.fw = fw;
    }
    g_fit.live.store(S, std::memory_order_release);
    return true;
}

// ---- the callback the shared hook calls ----------------------------------------------------
volatile LONG g_busy = 0;
std::atomic<bool> g_attached{ false };
void poseCallbackSeh(uintptr_t skel) {
    __try {
        facePose(skel);
        bouncePose(skel);
        fitPose(skel);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_face.live.store(nullptr);
        g_bounce.live.store(nullptr);
        g_fit.live.store(nullptr);
        g_poseFault.store(1);
    }
}
void poseCallback(uintptr_t skel) {
    if (!g_face.live.load(std::memory_order_relaxed) && !g_bounce.live.load(std::memory_order_relaxed) && !g_fit.live.load(std::memory_order_relaxed)) return;
    _InterlockedIncrement(&g_busy);
    poseCallbackSeh(skel);
    _InterlockedDecrement(&g_busy);
}
void detachPose(bool wait) {
    g_face.live.store(nullptr);
    g_bounce.live.store(nullptr);
    g_fit.live.store(nullptr);
    if (g_attached.exchange(false)) shades::features::bone_scaler::setPosePreCallback(nullptr);
    if (wait) for (int i = 0; i < 2000 && g_busy > 0; ++i) Sleep(1);
}

// ============================================================================================
//  Applying (script thread, every frame)
// ============================================================================================
void*  g_ped = nullptr;
int    g_pedWho = -1;
std::map<uint32_t, float> g_written;                       // body controls we wrote, and what
std::map<uint32_t, std::pair<int, DWORD>> g_fights;
std::set<uint32_t> g_letGo;
bool   g_baseRead = false;
bool   g_sizeWritten = false;
float  g_sizeApplied = 100.f;
DWORD  g_sizeAt = 0;
bool   g_poseOk = false;
DWORD  g_nextBind = 0, g_lastBind = 0;
uintptr_t g_boundSkel = 0;
int    g_boundSlots = 0;
bool   g_poseDirty = true, g_bodyDirty = true;
bool   g_saidNoSkel = false;
std::vector<Dof> g_dofs;
std::vector<uint32_t> g_extraIds;   // rig controls on this body that have no name here
DWORD  g_extraScanAt = 0;
uint32_t g_pulseId = 0;
DWORD  g_pulseUntil = 0;
float  g_lastFat = 0.f, g_lastMuscle = 0.f;
int    g_lastExtraIdx = -1;
float  g_lastExtraVal = 0.f;
Shape  g_ui;                       // what the menu showed last frame (change detection)
int    g_held = 0;

int whoOf(void* ped) {
    const uint64_t mh = R::getEntityModelHash64(ped);
    if (mh == R::hashes::kProtagModelJason) return JASON;
    if (mh == R::hashes::kProtagModelLucia) return LUCIA;
    return -1;
}

void shapeToUi(const Shape& sh, ShadesState& s) {
    std::memcpy(s.rigBody, sh.body, sizeof s.rigBody);
    s.rigSize = sh.size;
    std::memcpy(s.rigFace, sh.face, sizeof s.rigFace);
    std::memcpy(s.rigFit, sh.fit, sizeof s.rigFit);
    std::memcpy(s.rigBounce, sh.bounce, sizeof s.rigBounce);
}
float avgOf(const float* body, int kind) {
    float sum = 0; int n = 0;
    for (int i = 0; i < kControls; ++i) if (kCtl[i].kind == kind) sum += body[i], ++n;
    return n ? sum / n : 0.f;
}
void syncMasters(ShadesState& s) {
    s.rigFat = g_lastFat = std::round(avgOf(s.rigBody, 1));
    s.rigMuscle = g_lastMuscle = std::round(avgOf(s.rigBody, 2));
}
// `s` is this frame's copy of the menu state and is thrown away at the end of the frame. Whatever the script itself
// changes in the rig sliders (a loaded shape, a preset, a reset, the masters) has to be written to the menu's own state,
// or the menu's old values come back next frame and overwrite the shape. Only the parts the script changed are
// written, so a slider the user is dragging right now is never set back to the value it had a frame ago.
enum : unsigned { kUiBody = 1, kUiMasters = 2, kUiExtra = 4, kUiPose = 8, kUiAll = 15 };
void pushUi(const ShadesState& s, unsigned what) {
    if (!what) return;
    std::lock_guard<std::recursive_mutex> lk(shades::g_mutex);
    ShadesState& g = shades::g_state;
    if (what & kUiBody) { std::memcpy(g.rigBody, s.rigBody, sizeof g.rigBody); g.rigSize = s.rigSize; }
    if (what & kUiPose) {
        std::memcpy(g.rigFace, s.rigFace, sizeof g.rigFace);
        std::memcpy(g.rigFit, s.rigFit, sizeof g.rigFit);
        std::memcpy(g.rigBounce, s.rigBounce, sizeof g.rigBounce);
    }
    if (what & kUiMasters) { g.rigFat = s.rigFat; g.rigMuscle = s.rigMuscle; }
    if (what & kUiExtra) g.rigExtraValue = s.rigExtraValue;
}

// The values each control should have: base + the slider (more / less), clamped.
void wanted(const Shape& sh, std::map<uint32_t, float>& out, DWORD now) {
    out.clear();
    auto baseOf = [&](uint32_t id) { auto it = sh.base.find(id); return it != sh.base.end() ? it->second : 0.f; };
    const float hi = g_overdrive ? kCtlMaxOver : kCtlMaxSafe;
    for (int i = 0; i < kControls; ++i) {
        const ControlInfo& c = kCtl[i];
        if (sh.body[i] == 0 || !findDof(g_dofs, c.more)) continue;
        const float pct = g_overdrive ? sh.body[i] : clampf(sh.body[i], -100.f, 100.f);
        const float v = pct / 100.f;
        const bool pair = c.less && findDof(g_dofs, c.less);
        out[c.more] = clampf(baseOf(c.more) + (pair ? (std::max)(v, 0.f) : v), kCtlMin, hi);
        if (pair) out[c.less] = clampf(baseOf(c.less) + (std::max)(-v, 0.f), kCtlMin, hi);
    }
    for (const auto& kv : sh.extra) {
        if (!findDof(g_dofs, kv.first)) continue;
        const float pct = g_overdrive ? kv.second : clampf(kv.second, -100.f, 100.f);
        out[kv.first] = clampf(baseOf(kv.first) + pct / 100.f, -2.f, g_overdrive ? kCtlMaxOver : kCtlMaxSafe);
    }
    if (g_pulseId && (int)(g_pulseUntil - now) > 0 && findDof(g_dofs, g_pulseId)) {
        const float t = float(g_pulseUntil - now) / 1000.f;
        out[g_pulseId] = baseOf(g_pulseId) + std::sin(t * 6.2831853f * 0.8f);
    }
}

void readBase(uintptr_t store, Shape& sh, int who) {
    dofsOf(store, g_dofs);
    int added = 0;
    for (const Dof& d : g_dofs)
        if (d.has && !sh.base.count(d.id) && !g_written.count(d.id)) { sh.base[d.id] = d.value; ++added; }
    if (added) { SL::event("BODYRIG", "%s's own body read: %d control values kept as the base", whoName(who), added); touch(); }
}

void applyBody(void* ped, Shape& sh, DWORD now) {
    const uintptr_t store = storeOf(ped);
    if (!store) return;
    dofsOf(store, g_dofs);
    std::map<uint32_t, float> want;
    wanted(sh, want, now);
    for (auto it = g_written.begin(); it != g_written.end();) {   // back at its start: the character's own value once
        if (want.count(it->first)) { ++it; continue; }
        auto b = sh.base.find(it->first);
        if (b != sh.base.end()) guardedSet(store, it->first, b->second);
        it = g_written.erase(it);
    }
    g_held = 0;
    for (const auto& w : want) {
        if (g_letGo.count(w.first)) continue;
        const Dof* d = findDof(g_dofs, w.first);
        if (!d) continue;
        ++g_held;
        if (d->has && std::fabs(d->value - w.second) <= 1e-4f) continue;
        auto& f = g_fights[w.first];
        if (g_written.count(w.first) && w.first != g_pulseId) {   // the game put its own back
            if (now - f.second > 3000) f = { 0, now };
            if (++f.first > 45) {
                g_letGo.insert(w.first);
                SL::event("BODYRIG", "the game keeps setting control %08X back (%d times in %.1f s): left to the game until the slider moves",
                          w.first, f.first, (now - f.second) / 1000.0);
                continue;
            }
        }
        if (guardedSet(store, w.first, w.second)) g_written[w.first] = w.second;
    }
}

void refreshExtras(const Shape& sh) {
    std::vector<uint32_t> ids;
    for (const Dof& d : g_dofs) if (ctlOf(d.id) < 0) ids.push_back(d.id);
    std::sort(ids.begin(), ids.end());
    if (ids == g_extraIds && g_extraLabels.size() == ids.size()) return;
    g_extraIds = ids;
    std::vector<std::string> labels;   // the menu reads g_extraLabels on the render thread under g_mutex
    char b[64];
    for (uint32_t id : ids) {
        auto e = sh.extra.find(id);
        if (e != sh.extra.end()) std::snprintf(b, sizeof b, "Control %08X (%+.0f%%)", id, e->second);
        else std::snprintf(b, sizeof b, "Control %08X", id);
        labels.emplace_back(b);
    }
    if (labels.empty()) labels.emplace_back("(every control on this body has a name)");
    { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); g_extraLabels.swap(labels); }
}

void applyPose(void* ped, const Shape& sh, DWORD now, char* poseStatus, size_t poseLen) {
    const bool need = anyFace(sh) || anyBounce(sh) || anyFit(sh);
    if (!need) {
        if (g_face.live.load() || g_bounce.live.load() || g_fit.live.load()) { g_face.live.store(nullptr); g_bounce.live.store(nullptr); g_fit.live.store(nullptr); }
        std::snprintf(poseStatus, poseLen, "Face, fit and bounce: nothing set");
        return;
    }
    if (!g_poseWhy.empty()) { std::snprintf(poseStatus, poseLen, "Face, fit and bounce off: %s", g_poseWhy.c_str()); return; }
    if (g_poseFault.load()) { std::snprintf(poseStatus, poseLen, "Face, fit and bounce off after a fault (restart the game)"); return; }
    if (!g_poseOk) {
        const char* err = nullptr;
        if (!shades::features::bone_scaler::ensurePoseHook(&err)) {
            g_poseWhy = err ? err : "the skeleton hook could not be installed";
            SL::event("BODYRIG", "face, fit and bounce can't run: %s", g_poseWhy.c_str());
            pushToast("Body Shape Pro: face, fit and bounce aren't available (" + g_poseWhy + ")");
            return;
        }
        shades::features::bone_scaler::setPosePreCallback(&poseCallback);
        g_attached = true;
        g_poseOk = true;
        SL::event("BODYRIG", "face, fit and bounce attached to the shared skeleton hook");
    }
    bool again = g_poseDirty;
    if ((int)(now - g_nextBind) >= 0) {
        g_nextBind = now + 1000;
        Skel s;
        if (openSkel(ped, s) && (s.obj != g_boundSkel || s.n != g_boundSlots)) { g_boundSkel = s.obj, g_boundSlots = s.n; again = true; }
    }
    if (again) {
        if (now - g_lastBind < 100) return;   // a drag: the set a pose thread still reads stays safe
        g_lastBind = now;
        g_poseDirty = false;
        const bool face = faceBind(ped, sh), bnc = bounceBind(ped, sh), ft = fitBind(ped, sh);
        if (!(face && bnc && ft) && !g_saidNoSkel) { g_saidNoSkel = true; SL::event("BODYRIG", "this body has no skeleton to shape yet (loading?): tried again in a second"); }
        if (!(face && bnc && ft)) g_poseDirty = true;
    }
    const FaceSet* F = g_face.live.load();
    const BounceSet* B = g_bounce.live.load();
    const FitSet* T = g_fit.live.load();
    std::snprintf(poseStatus, poseLen, "Face %d bones | bounce %d | clothes fit %d bones (shared hook)", F ? F->n : 0, B ? B->n : 0, T ? T->n : 0);
}

void restoreAll(bool log) {
    if (g_state > 0 && g_ped && g_pedWho >= 0) {
        if (const uintptr_t store = storeOf(g_ped))
            for (const auto& w : g_written) {
                auto b = g_sh[g_pedWho].base.find(w.first);
                if (b != g_sh[g_pedWho].base.end()) guardedSet(store, w.first, b->second);
            }
        if (g_sizeWritten) R::setPedMetabolismScale(g_ped, 1.0f);
        if (log) SL::event("BODYRIG", "the character's own body put back");
    }
    g_written.clear();
    g_sizeWritten = false;
    g_sizeApplied = 100.f;
}

// ---- presets ------------------------------------------------------------------------------
float rnd(float lo, float hi) { return lo + (hi - lo) * float(std::rand() % 10001) / 10000.f; }
float snap5(float v) { return std::round(v / 5.f) * 5.f; }
void setKind(Shape& s, int kind, float v) { for (int i = 0; i < kControls; ++i) if (kCtl[i].kind == kind) s.body[i] = v; }
void setKey(Shape& s, const char* key, float v) { for (int i = 0; i < kControls; ++i) if (!std::strcmp(kCtl[i].key, key)) s.body[i] = v; }
void randomBody(Shape& s) {
    const float fat = rnd(-45.f, 70.f), mus = rnd(-10.f, 60.f);
    for (int i = 0; i < kControls; ++i) {
        const ControlInfo& c = kCtl[i];
        if (c.kind == 1) s.body[i] = snap5(fat + rnd(-15.f, 15.f));
        else if (c.kind == 2) s.body[i] = snap5(mus + rnd(-12.f, 12.f));
        else s.body[i] = snap5(c.less ? rnd(-40.f, 45.f) : rnd(-15.f, 50.f));
    }
}
void randomFace(Shape& s) { for (int i = 0; i < kFace; ++i) s.face[i] = kFaceCtl[i].random ? snap5(rnd(-60.f, 60.f)) : 0.f; }
void applyPreset(Shape& s, int p) {
    for (float& v : s.body) v = 0;
    switch (p) {
        case 0: setKind(s, 2, 60); setKind(s, 1, -20); break;                                         // Athletic
        case 1: setKind(s, 2, 250); setKind(s, 1, -40);                                               // Bodybuilder
                for (const char* k : { "biceps", "triceps", "chest_muscle", "shoulder_muscle", "back_muscle" }) setKey(s, k, 300);
                break;
        case 2: setKind(s, 1, 200); setKind(s, 2, 40); setKey(s, "belly_round", 150); break;          // Heavyweight
        case 3: setKind(s, 1, -100); setKind(s, 2, -60); break;                                        // Skinny
        case 4: setKind(s, 1, -10);                                                                    // Curvy
                for (const char* k : { "hip_width", "butt_size", "breast_size" }) setKey(s, k, 120);
                setKey(s, "hip_fat", 80); setKey(s, "butt_fat", 100); setKey(s, "thigh_fat", 60); setKey(s, "belly_fat", -40);
                break;
        case 5: setKind(s, 2, 600); setKind(s, 1, 100); s.size = 130.f; break;                         // Titan (600%)
        case 6: setKind(s, 1, 600); setKind(s, 2, 100); s.size = 120.f; break;                         // Sumo (600%)
        case 7: s.size = 300.f; break;                                                                 // Giant (300% size)
        case 8: s.size = 60.f; break;                                                                  // Tiny (60% size)
        default: break;
    }
}

void dump(void* ped) {
    const uintptr_t store = storeOf(ped);
    std::vector<Dof> all;
    dofsOf(store, all, 0);
    std::map<uint32_t, int> types;
    for (const Dof& d : all) ++types[d.type];
    std::string ty;
    char b[64];
    for (const auto& kv : types) { std::snprintf(b, sizeof b, " %08X x%d", kv.first, kv.second); ty += b; }
    SL::event("BODYRIG", "DUMP store %llX: %d entries by type:%s", (unsigned long long)store, (int)all.size(), ty.c_str());
    for (const Dof& d : all) {
        if (d.type != kBodyDof) continue;
        const int c = ctlOf(d.id);
        SL::event("BODYRIG", "DUMP %08X = %s%.4f  %s%s", d.id, d.has ? "" : "(no value) ", d.value, c >= 0 ? kCtl[c].label : "(no name)",
                  c >= 0 && kCtl[c].less == d.id ? " [less]" : "");
    }
}

// Reads, writes base + 0.5, reads back, then base + 3.0 (Overdrive), reads back, then the base again.
void selfTest(void* ped, int who) {
    if (!check()) { pushToast(std::string("Rig Self-Test: ") + g_why); return; }
    const uintptr_t store = storeOf(ped);
    if (!store) { SL::event("BODYRIG", "SELFTEST: no body-control store on this ped (loading?)"); pushToast("Rig Self-Test: no body-control store found on your ped"); return; }
    std::vector<Dof> v;
    dofsOf(store, v);
    int named = 0;
    std::string missing;
    for (int i = 0; i < kControls; ++i) {
        if (findDof(v, kCtl[i].more)) ++named;
        else { if (!missing.empty()) missing += ", "; missing += kCtl[i].label; }
    }
    SL::event("BODYRIG", "SELFTEST %s: store %llX, %d body controls (type 2DEEFADD), %d of %d named ones present; missing: %s",
              who >= 0 ? whoName(who) : "?", (unsigned long long)store, (int)v.size(), named, kControls, missing.empty() ? "none" : missing.c_str());
    uint32_t id = 0;
    for (uint32_t cand : { 0xEFC858C0u, 0x860A629Au, 0x9E37DC2Eu, 0xFBC18785u })   // belly fat, belly muscle, thigh muscle, chest fat
        if (findDof(v, cand)) { id = cand; break; }
    if (!id && !v.empty()) id = v.front().id;
    if (!id) { pushToast("Rig Self-Test: the store has no body controls"); return; }
    auto readNow = [&](float& out) { std::vector<Dof> r; dofsOf(store, r); const Dof* d = findDof(r, id); out = d && d->has ? d->value : NAN; return d && d->has; };
    float v0 = 0, v1 = 0, v2 = 0, v3 = 0;
    if (!readNow(v0) || !std::isfinite(v0)) { pushToast("Rig Self-Test: that control has no value yet (try again in a moment)"); return; }
    guardedSet(store, id, v0 + 0.5f); readNow(v1);
    guardedSet(store, id, v0 + 3.0f); readNow(v2);
    guardedSet(store, id, v0); readNow(v3);
    const bool took = std::fabs(v1 - (v0 + 0.5f)) < 1e-3f, over = std::fabs(v2 - (v0 + 3.0f)) < 1e-3f, back = std::fabs(v3 - v0) < 1e-3f;
    const int c = ctlOf(id);
    SL::event("BODYRIG", "SELFTEST write %08X (%s): own %.4f -> +0.5 read %.4f (%s) -> +3.0 read %.4f (%s) -> back %.4f (%s)%s",
              id, c >= 0 ? kCtl[c].label : "?", v0, v1, took ? "took" : "NOT taken", v2, over ? "Overdrive holds" : "clamped/not taken",
              v3, back ? "ok" : "differs", g_coreFault.load() ? " | A GAME CALL FAULTED" : "");
    char b[200];
    std::snprintf(b, sizeof b, "Rig Self-Test: %d/%d controls found | write %s | 600%% %s (ShadesScene.log BODYRIG)", named, kControls,
                  took ? "WORKS" : "did not take", over ? "holds" : "is clamped");
    pushToast(b);
}

} // namespace

// ============================================================================================
//  Public
// ============================================================================================
const ControlInfo& control(int i) { return kCtl[(std::max)(0, (std::min)(i, kControls - 1))]; }
const FaceInfo& face(int i) { return kFaceCtl[(std::max)(0, (std::min)(i, kFace - 1))].info; }
const FitInfo& fit(int i) { return kFitCtl[(std::max)(0, (std::min)(i, kFit - 1))]; }
const BounceInfo& bounce(int i) { return kBounceCtl[(std::max)(0, (std::min)(i, kBounce - 1))]; }
const char* groupName(int g) { return kGroupName[(std::max)(0, (std::min)(g, kGroups - 1))]; }
const char* groupDesc(int g) { return kGroupDesc[(std::max)(0, (std::min)(g, kGroups - 1))]; }
const char* faceSectionName(int f) { return kFaceSection[(std::max)(0, (std::min)(f, kFaceSect - 1))]; }
const std::vector<const char*>& presetNames() {
    static const std::vector<const char*> k = { "Athletic", "Bodybuilder", "Heavyweight", "Skinny", "Curvy", "Titan (600% muscle)",
                                                "Sumo (600% fat)", "Giant (300% size)", "Tiny (60% size)" };
    return k;
}

void tick(ShadesState& s, HudSnapshot& snap, shvi::Ped /*player*/) {
    const DWORD now = GetTickCount();
    if (!g_loaded) {
        g_loaded = true;
        loadIni();
        s.rigOverdrive = g_overdrive;
        { std::lock_guard<std::recursive_mutex> lk(shades::g_mutex); shades::g_state.rigOverdrive = g_overdrive; }
    }
    if (g_dirtySave && (int)(now - g_saveAt) >= 0) { g_dirtySave = false; saveIni(); }
    if (s.rigOverdrive != g_overdrive) { g_overdrive = s.rigOverdrive; g_bodyDirty = g_poseDirty = true; g_letGo.clear(); touch(); }

    void* ped = R::getLocalPlayerPed();
    const int who = ped ? whoOf(ped) : -1;

    // The menu shows the character played now.
    if (who != g_who) {
        if (g_who >= 0) {   // the other character keeps their shape in the file
            touch();
        }
        g_who = who;
        if (who >= 0) {
            shapeToUi(g_sh[who], s);
            syncMasters(s);
            pushUi(s, kUiAll);
            g_ui = g_sh[who];
            g_lastExtraIdx = -1;
        }
    }
    if (who < 0) {
        if (g_face.live.load() || g_bounce.live.load() || g_fit.live.load()) { g_face.live.store(nullptr); g_bounce.live.store(nullptr); g_fit.live.store(nullptr); }
        std::snprintf(snap.rigStatus, sizeof snap.rigStatus, ped ? "Play as Jason or Lucia (Body Shape Pro shapes the story characters; Wear Their Look keeps you one)" : "No body found");
        snap.rigPoseStatus[0] = 0;
        return;
    }
    Shape& sh = g_sh[who];

    // Masters move every fat / muscle control; a single slider moved updates the masters.
    unsigned uiChanged = 0;   // what the script changed in the sliders this frame: written to the menu's own state
    if (s.rigFat != g_lastFat) { for (int i = 0; i < kControls; ++i) if (kCtl[i].kind == 1) s.rigBody[i] = s.rigFat; g_lastFat = s.rigFat; uiChanged |= kUiBody; }
    if (s.rigMuscle != g_lastMuscle) { for (int i = 0; i < kControls; ++i) if (kCtl[i].kind == 2) s.rigBody[i] = s.rigMuscle; g_lastMuscle = s.rigMuscle; uiChanged |= kUiBody; }

    // Extra Controls: the selected one's amount.
    if (s.rigExtraIdx != g_lastExtraIdx) {
        g_lastExtraIdx = s.rigExtraIdx;
        const uint32_t id = s.rigExtraIdx >= 0 && s.rigExtraIdx < (int)g_extraIds.size() ? g_extraIds[(size_t)s.rigExtraIdx] : 0;
        auto e = id ? sh.extra.find(id) : sh.extra.end();
        s.rigExtraValue = g_lastExtraVal = e != sh.extra.end() ? e->second : 0.f;
        uiChanged |= kUiExtra;
    } else if (s.rigExtraValue != g_lastExtraVal) {
        g_lastExtraVal = s.rigExtraValue;
        if (s.rigExtraIdx >= 0 && s.rigExtraIdx < (int)g_extraIds.size()) {
            const uint32_t id = g_extraIds[(size_t)s.rigExtraIdx];
            if (s.rigExtraValue == 0.f) sh.extra.erase(id); else sh.extra[id] = s.rigExtraValue;
            g_bodyDirty = true; g_letGo.erase(id); g_extraIds.clear();   // relabel
            touch();
        }
    }

    // Menu -> this character's shape.
    {
        Shape ui = sh;
        std::memcpy(ui.body, s.rigBody, sizeof ui.body);
        ui.size = clampf(s.rigSize, 50.f, 600.f);
        std::memcpy(ui.face, s.rigFace, sizeof ui.face);
        std::memcpy(ui.fit, s.rigFit, sizeof ui.fit);
        std::memcpy(ui.bounce, s.rigBounce, sizeof ui.bounce);
        const bool bodyCh = std::memcmp(ui.body, g_ui.body, sizeof ui.body) != 0;
        const bool poseCh = std::memcmp(ui.face, g_ui.face, sizeof ui.face) != 0 || std::memcmp(ui.fit, g_ui.fit, sizeof ui.fit) != 0 ||
                            std::memcmp(ui.bounce, g_ui.bounce, sizeof ui.bounce) != 0;
        if (bodyCh || poseCh || ui.size != g_ui.size) {
            std::memcpy(sh.body, ui.body, sizeof sh.body);
            sh.size = ui.size;
            std::memcpy(sh.face, ui.face, sizeof sh.face);
            std::memcpy(sh.fit, ui.fit, sizeof sh.fit);
            std::memcpy(sh.bounce, ui.bounce, sizeof sh.bounce);
            if (bodyCh) { g_bodyDirty = true; g_letGo.clear(); g_fights.clear(); if (s.rigFat == g_lastFat && s.rigMuscle == g_lastMuscle) { syncMasters(s); uiChanged |= kUiMasters; } }
            if (poseCh) g_poseDirty = true;
            touch();
        }
        g_ui = sh;
    }
    pushUi(s, uiChanged);

    if (!check()) { std::snprintf(snap.rigStatus, sizeof snap.rigStatus, "Body Shape Pro is off: %s", g_why); return; }
    if (g_coreFault.load()) {
        static bool told = false;
        if (!told) { told = true; SL::event("BODYRIG", "a game call faulted: body controls are off until you restart"); pushToast("Body Shape Pro: a game call failed; body controls are off until you restart"); }
        std::snprintf(snap.rigStatus, sizeof snap.rigStatus, "Body controls off after a fault (restart the game)");
    }
    if (g_poseFault.load() == 1) {
        g_poseFault.store(2);
        SL::event("BODYRIG", "a fault inside the game's pose: face, fit and bounce are off until you restart");
        pushToast("Body Shape Pro: face, fit and bounce switched off after a fault");
    }

    if (ped != g_ped || who != g_pedWho) {   // another body (a load, the character swap): start over on it
        g_written.clear(); g_fights.clear(); g_letGo.clear();
        g_sizeWritten = false; g_sizeApplied = 100.f;
        g_ped = ped; g_pedWho = who;
        g_boundSkel = 0; g_poseDirty = g_bodyDirty = true; g_baseRead = false; g_saidNoSkel = false;
        g_extraIds.clear();
    }

    if (!g_coreFault.load()) {
        const uintptr_t store = storeOf(ped);
        if (store && !g_baseRead) { readBase(store, sh, who); g_baseRead = !sh.base.empty(); }
        if (store && ((int)(now - g_extraScanAt) >= 0 || g_extraIds.empty())) {
            g_extraScanAt = now + 3000;
            dofsOf(store, g_dofs);
            refreshExtras(sh);
        }
        if (store && (anyBody(sh) || !g_written.empty() || (g_pulseId && (int)(g_pulseUntil - now) > 0))) applyBody(ped, sh, now);
        else g_held = 0;
        if (g_pulseId && (int)(g_pulseUntil - now) <= 0) { g_written.erase(g_pulseId); if (store) { auto b = sh.base.find(g_pulseId); if (b != sh.base.end()) guardedSet(store, g_pulseId, b->second); } g_pulseId = 0; }
        int named = 0;
        for (int i = 0; i < kControls; ++i) if (findDof(g_dofs, kCtl[i].more)) ++named;
        if (!store) std::snprintf(snap.rigStatus, sizeof snap.rigStatus, "%s | no body-control store yet (loading?)", whoName(who));
        else std::snprintf(snap.rigStatus, sizeof snap.rigStatus, "%s | %d of %d named controls on this body, %d extra | %d held, %d left to the game%s",
                           whoName(who), named, kControls, (int)g_extraIds.size(), g_held, (int)g_letGo.size(), g_overdrive ? " | Overdrive" : "");
    }
    g_bodyDirty = false;

    // Size: the game's own ped scale, written when it changes and again every 3 s while it isn't 100%.
    if (sh.size != g_sizeApplied || (sh.size != 100.f && (int)(now - g_sizeAt) >= 0)) {
        g_sizeAt = now + 3000;
        if (sh.size != 100.f || g_sizeWritten) {
            if (R::setPedMetabolismScale(ped, sh.size / 100.f)) {
                if (sh.size != g_sizeApplied) SL::event("BODYRIG", "%s's size %.0f%%", whoName(who), sh.size);
                g_sizeWritten = sh.size != 100.f;
            }
        }
        g_sizeApplied = sh.size;
    }

    applyPose(ped, sh, now, snap.rigPoseStatus, sizeof snap.rigPoseStatus);

    // Extra Controls info line.
    if (s.rigExtraIdx >= 0 && s.rigExtraIdx < (int)g_extraIds.size()) {
        const uint32_t id = g_extraIds[(size_t)s.rigExtraIdx];
        const Dof* d = findDof(g_dofs, id);
        auto b = sh.base.find(id);
        std::snprintf(snap.rigExtraInfo, sizeof snap.rigExtraInfo, "id %08X | own %.3f, now %.3f", id, b != sh.base.end() ? b->second : 0.f,
                      d && d->has ? d->value : 0.f);
    } else std::snprintf(snap.rigExtraInfo, sizeof snap.rigExtraInfo, "-");
}

bool handleAction(ActionId act, ShadesState& s, shvi::Ped /*player*/) {
    switch (act) {
        case ActionId::RigSelfTest: case ActionId::RigDumpControls: case ActionId::RigApplyPreset: case ActionId::RigRandomBody:
        case ActionId::RigResetBody: case ActionId::RigRandomFace: case ActionId::RigResetFace: case ActionId::RigResetFit:
        case ActionId::RigBounceOff: case ActionId::RigResetExtras: case ActionId::RigPulseExtra: case ActionId::RigResetEverything:
            break;
        default:
            return false;
    }
    void* ped = R::getLocalPlayerPed();
    const int who = ped ? whoOf(ped) : -1;
    if (act == ActionId::RigSelfTest) { selfTest(ped, who); return true; }
    if (act == ActionId::RigDumpControls) {
        if (!check() || !ped) { pushToast("Body Shape Pro: nothing to dump"); return true; }
        dump(ped);
        pushToast("Every rig control of your body written to ShadesScene.log (BODYRIG DUMP)");
        return true;
    }
    if (who < 0) { pushToast("Play as Jason or Lucia first"); return true; }
    Shape& sh = g_sh[who];
    // the menu's current values first, so an action works on what you see
    std::memcpy(sh.body, s.rigBody, sizeof sh.body);
    sh.size = clampf(s.rigSize, 50.f, 600.f);
    std::memcpy(sh.face, s.rigFace, sizeof sh.face);
    std::memcpy(sh.fit, s.rigFit, sizeof sh.fit);
    std::memcpy(sh.bounce, s.rigBounce, sizeof sh.bounce);
    switch (act) {
        case ActionId::RigApplyPreset: {
            const int p = (std::max)(0, (std::min)(s.rigPresetIdx, (int)presetNames().size() - 1));
            if (p != 7 && p != 8) sh.size = 100.f;
            applyPreset(sh, p);
            pushToast(std::string("Body Shape Pro: ") + presetNames()[(size_t)p]);
            break;
        }
        case ActionId::RigRandomBody: randomBody(sh); break;
        case ActionId::RigResetBody: for (float& v : sh.body) v = 0; sh.size = 100.f; break;
        case ActionId::RigRandomFace: randomFace(sh); break;
        case ActionId::RigResetFace: for (float& v : sh.face) v = 0; break;
        case ActionId::RigResetFit: for (float& v : sh.fit) v = 0; break;
        case ActionId::RigBounceOff: for (int i = 0; i < kBounce; ++i) sh.bounce[i] = kBounceCtl[i].def; break;
        case ActionId::RigResetExtras: sh.extra.clear(); s.rigExtraValue = g_lastExtraVal = 0.f; g_extraIds.clear(); break;
        case ActionId::RigPulseExtra:
            if (s.rigExtraIdx >= 0 && s.rigExtraIdx < (int)g_extraIds.size()) {
                g_pulseId = g_extraIds[(size_t)s.rigExtraIdx];
                g_pulseUntil = GetTickCount() + 3000;
                g_letGo.erase(g_pulseId);
            } else pushToast("Pick an extra control first");
            break;
        case ActionId::RigResetEverything: {
            const auto base = sh.base;
            sh = Shape{};
            sh.base = base;
            pushToast(std::string("Body Shape Pro: ") + whoName(who) + "'s own body is back");
            break;
        }
        default: break;
    }
    shapeToUi(sh, s);
    syncMasters(s);
    pushUi(s, kUiAll);
    g_ui = sh;
    g_bodyDirty = g_poseDirty = true;
    g_letGo.clear(); g_fights.clear();
    touch();
    return true;
}

void shutdown() {
    detachPose(true);
    restoreAll(true);
    if (g_dirtySave) { g_dirtySave = false; saveIni(); }
}

} // namespace shades::features::body_rig
