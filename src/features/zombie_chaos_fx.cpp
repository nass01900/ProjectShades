#include "features/zombie_chaos_fx.h"
#include "engine/feature_guard.h"
#include "features/spawner_fx.h"
#include "data/extra_natives.h"
#include "data/nod_presets_extra.h"
#include "engine/math_utils.h"
#include "engine/rage_engine.h"
#include "engine/script_ctx.h"
#include "engine/native_firewall.h"

#include <algorithm>
#include <mutex>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace shvi;
namespace N = shvi::natives;
using namespace shades::math;

namespace shades::features::zombie_chaos {

namespace {

static constexpr uint64_t kZombieArenaImap64 = 0xC2E80F6D4F63D7D0ULL; // Captured live via IMAP_START at (2069.8,-6574.5,152.5)!
static constexpr uint32_t kZombieHunterGun   = 0x5875B5DCu;           // [Pistol] Klose K17

static int   g_arenaStreamFreezeTicks = 0;
static Vec3  g_arenaStreamPos{ 2068.80f, -6589.80f, 151.60f, 0.0f };

struct TrackedZombie {
    Ped   ped{};
    bool  isBrute = false;
    bool  countedDead = false;
    float deadTimer = 0.0f;
    bool  setupDone = false;
    int   setupDelayTicks = 8;
    bool  isBoss = false;
    bool  roundZombie = false;   // spawned by Round Mode (pays out, counts toward the round)
};

// ---- Zombie Rounds (2026-12-11) ---------------------------------------------------------------------------------
// Round r sends 6..60 zombies (round 50 = 60), a few at a time. Every 6th round adds a miniboss: a big zombie with lots
// of health, an aura and one special ability (ground slam, charge, summon or enrage). Kills pay $50, a miniboss pays
// $1,000-5,000 by round and difficulty. Dying ends the run.
constexpr int kMaxRound = 50;
struct RoundRun {
    bool  active = false;
    int   round = 0;
    int   toSpawn = 0;          // still to spawn this round
    int   leftThisRound = 0;    // still to kill this round (spawned + to spawn)
    float breakTimer = 0.0f;    // > 0: pause before the next round
    bool  bossRound = false;
    bool  bossQueued = false;
    Ped   boss{};
    int   bossAbility = 0;      // 0 slam, 1 charge, 2 summon, 3 enrage
    float bossAbilityTimer = 0.0f;
    float bossAuraTimer = 0.0f;
    bool  bossEnraged = false;
    int   earned = 0;
    int   kills = 0;
    int   best = 0;
    int   pendingSpawns = 0;    // round spawns queued, not yet arrived
    bool  nextSpawnIsBoss = false;
};
static RoundRun g_run;
static bool     g_prevRoundsOn = false;
static char     g_roundStatus[96] = "Off";

static int roundZombieCount(int r) { return std::clamp((int)std::lround(6.0 + (r - 1) * (54.0 / 49.0)), 6, 60); }
static int roundMaxAlive(int r, int diff) { return std::clamp(6 + r / 3 + diff * 2, 6, 24); }
static void payCash(int amount) {
    if (amount <= 0) return;
    if (void* lp = shades::engine::rage::getLocalPlayerPed()) shades::engine::rage::invAddCash(lp, static_cast<uint32_t>(amount));
}

static std::vector<TrackedZombie> g_spawnedZombies;
static int   g_zombiesKilled = 0;
static int   g_zombiePending = 0;
static int   g_tvZombieModelFails = 0;
static bool  g_zombieUseFallbackPeds = false;
static float g_zombieHordeTimer = 0.0f;
static int   g_zombieManageTick = 0;
static int   g_zombieTick = 0;
static bool  g_prevZombieAtmo = false;
static bool  g_prevZombieHordeAuto = false;
static char  g_zombieStatusCache[64] = "0 alive | 0 killed";

static float g_chaosTimer = 0.0f;
static bool  g_chaosPrevActive = false;
static char  g_chaosEventCache[64] = "Idle";

static void applyZombieBehavior(Ped p, Ped player, const ShadesState& s, bool isBrute, bool initialSetup) {
    if (!p.valid() || !N::ENTITY::DOES_ENTITY_EXIST(p) || !N::ENTITY::IS_ENTITY_A_PED(p) || N::ENTITY::IS_ENTITY_DEAD(p)) return;
    static bool s_zombieRelConfigured = false;
    if (!s_zombieRelConfigured) {
        s_zombieRelConfigured = true;
        N::PED::SET_RELATIONSHIP_BETWEEN_GROUPS(5, shades::engine::rage::hashes::kRelGroupZombie, shades::engine::rage::hashes::kRelGroupPlayer);
        N::PED::SET_RELATIONSHIP_BETWEEN_GROUPS(5, shades::engine::rage::hashes::kRelGroupPlayer, shades::engine::rage::hashes::kRelGroupZombie);
    }
    N::PED::SET_PED_RELATIONSHIP_GROUP_HASH(p, shades::engine::rage::hashes::kRelGroupZombie);
    N::PED::SET_PED_COMBAT_ATTRIBUTES(p, 46, true); // Always fight
    N::PED::SET_PED_COMBAT_ATTRIBUTES(p, 5, true);  // Can fight unarmed
    N::PED::SET_PED_COMBAT_MOVEMENT(p, 3);          // Suicidal melee rush
    N::WEAPON::REMOVE_ALL_PED_AMMO(p);
    N::WEAPON::SET_CURRENT_PED_WEAPON(p, 0x5595784Fu, true, 0, false, true, 0); // Unarmed fists/claws
    N::PED::FAKE_SET_PED_LOCO_INJURED(p, s.zombieShamblers, 1.0f);
    float spd = isBrute ? std::max(0.75f, s.zombieSpeedMult * 0.88f) : s.zombieSpeedMult;
    N::PED::SET_PED_MOVE_RATE_OVERRIDE(p, std::clamp(spd, 0.55f, 1.80f));
    if (initialSetup) {
        int curMaxHp = N::ENTITY::GET_ENTITY_MAX_HEALTH(p);
        if (curMaxHp > 0 && !N::ENTITY::IS_ENTITY_DEAD(p)) {
            int hp = isBrute ? (int)(s.zombieHealth * 1.6f) : s.zombieHealth;
            hp = std::clamp(hp, 100, 1200);
            N::PED::SET_PED_MAX_HEALTH(p, hp);
            N::ENTITY::SET_ENTITY_HEALTH(p, hp);
        }
    }
    if (initialSetup || !N::PED::IS_PED_IN_COMBAT(p, player)) {
        FW::CLEAR_PED_TASKS(p, false);
        N::PED::TASK_COMBAT_PED(p, player);
    }
}

static void onRealZombieSpawned(int tag, Entity ent, bool ok, uint32_t, const std::string&) {
    if (g_zombiePending > 0) --g_zombiePending;
    const bool isFallbackTag = (tag >= 10);
    const bool isBrute = (tag == 2 || tag == 12 || tag == 3 || tag == 13);
    if (!ok || !ent.valid() || !N::ENTITY::DOES_ENTITY_EXIST(ent) || !N::ENTITY::IS_ENTITY_A_PED(ent)) {
        g_zombieHordeTimer = -3.5f;
        if (g_run.active) {   // give the failed spawn back to the round
            if (tag == 3 || tag == 13) g_run.bossQueued = false;
            else if (g_run.pendingSpawns > 0) { --g_run.pendingSpawns; ++g_run.toSpawn; }
        }
        if (!isFallbackTag) {
            ++g_tvZombieModelFails;
            if (g_tvZombieModelFails >= 2 && !g_zombieUseFallbackPeds) {
                g_zombieUseFallbackPeds = true;
                shviLog("[ShadesMenu] Zombies: TV zombie ped stream unavailable here -> switching to live open-world Infected Horde peds!");
                pushToast("TV zombie model locked by engine -> using Infected Horde peds!");
            }
        }
        return;
    }
    if (!isFallbackTag) g_tvZombieModelFails = 0;
    Ped p(ent);
    TrackedZombie z{ p, isBrute, false, 0.0f, false, 8 };
    z.isBoss = (tag == 3 || tag == 13);
    if (z.isBoss) { if (g_run.active) { g_run.boss = p; z.roundZombie = true; } }
    else if (g_run.active && g_run.pendingSpawns > 0) { --g_run.pendingSpawns; z.roundZombie = true; }
    g_spawnedZombies.push_back(z);
}

static bool queueRealZombieAt(bool isBrute, Vec3 pos, float headingDeg, bool isBoss = false) {
    if (isBoss) isBrute = true;
    float gz = pos.z + 0.15f;
    float testZ = pos.z;
    if (N::WORLD::GET_GROUND_Z_FOR_3D_COORD(Vec3{ pos.x, pos.y, pos.z + 4.0f, 0.0f }, 0, &testZ) != 0) {
        if (std::fabs(testZ - pos.z) <= 6.0f) {
            gz = testZ + 0.15f;
        }
    }
    Vec3 spawnPos{ pos.x, pos.y, gz, 0.0f };

    if (!g_zombieUseFallbackPeds) {
        static int s_tvZombieRot = 0;
        static constexpr uint64_t kTvWalkers[2] = {
            shades::engine::rage::hashes::kZombiePedMale1,
            shades::engine::rage::hashes::kZombiePedFemale1
        };
        uint64_t key64 = isBrute
            ? shades::engine::rage::hashes::kZombiePedMale2
            : kTvWalkers[(s_tvZombieRot++) & 1];
        const char* lbl = isBrute ? "Arcade Zombie #2 (ag_beuz_m_01)" : "Arcade Zombie (ag_beuz)";
        if (spawner::enqueuePedSpawnByKey64(key64, lbl, spawnPos, headingDeg, isBoss ? 3 : (isBrute ? 2 : 1), &onRealZombieSpawned)) {
            ++g_zombiePending;
            return true;
        }
        g_zombieUseFallbackPeds = true;
    }

    static int s_fbVariant = 0;
    static const char* const kWalkerKws[] = { "homeless", "tramp", "dirty", "junkie", "meth", "swamp", "redneck", "crack", "drunk" };
    static const char* const kBruteKws[]  = { "biker", "muscle", "bodybuild", "prison", "gang", "dirtycops", "bouncer", "heavy" };
    uint32_t h32 = 0;
    std::string lbl;
    bool got = isBrute
        ? spawner::findModelByKeywords(1, kBruteKws, 8, 1, s_fbVariant++, h32, lbl)
        : spawner::findModelByKeywords(1, kWalkerKws, 9, 1, s_fbVariant++, h32, lbl);
    if (got && spawner::enqueueSceneSpawn(1, h32, spawnPos, headingDeg, isBoss ? 13 : (isBrute ? 12 : 11), &onRealZombieSpawned)) {
        ++g_zombiePending;
        return true;
    }
    return false;
}

static void setupBoss(Ped b, Ped player, const ShadesState& s) {
    const int r = std::max(1, g_run.round);
    const int diff = std::clamp(s.zombieRoundDifficulty, 0, 3);
    const int hp = std::clamp(1500 + r * 120 + diff * 600, 1500, 12000);
    N::PED::SET_PED_MAX_HEALTH(b, hp);
    N::ENTITY::SET_ENTITY_HEALTH(b, hp);
    shades::engine::rage::setEntityScaleNative(b, 1.5f, 1.5f, true);   // even size: skeleton scale, stays on while it moves
    N::PED::SET_PED_CAN_RAGDOLL(b, false);
    N::PED::SET_PED_MOVE_RATE_OVERRIDE(b, 1.15f);
    g_run.bossAbility = (r / 6 - 1) % 4;
    g_run.bossAbilityTimer = 4.0f;
    g_run.bossAuraTimer = 0.0f;
    g_run.bossEnraged = false;
    N::WEATHER::FORCE_LIGHTNING_FLASH_AT_COORDS(N::ENTITY::GET_ENTITY_COORDS(b, true));
    static const char* kAbility[4] = { "Ground Slam", "Charge", "Summoner", "Enrage" };
    pushToast(std::string("MINIBOSS! ") + kAbility[g_run.bossAbility] + " zombie - " + std::to_string(hp) + " HP");
    (void)player;
}

static void tickBoss(Ped player, Vec3 pPos, const ShadesState& s, float ft, float simTime) {
    Ped b = g_run.boss;
    if (!b.valid() || !N::ENTITY::DOES_ENTITY_EXIST(b) || N::ENTITY::IS_ENTITY_DEAD(b)) return;
    Vec3 bp = N::ENTITY::GET_ENTITY_COORDS(b, true);
    const float d = vDist(bp, pPos);
    // aura: a cosmetic blast effect at its feet every 1.5 s (no damage)
    g_run.bossAuraTimer -= ft;
    if (g_run.bossAuraTimer <= 0.0f) {
        g_run.bossAuraTimer = 1.5f;
        shades::engine::ScriptCtxGuard ctx;
        if (ctx.active()) {
            if (!shades::xnat::hasNamedPtfxAssetLoaded(0x4F527C3Cu)) shades::xnat::requestNamedPtfxAsset(0x4F527C3Cu);
            else {
                shades::xnat::useParticleFxAsset(0x4F527C3Cu);
                shades::xnat::startParticleFxNonLoopedAtCoord(data::kCustomVfxBlasts[0].vfxHash, Vec3{ bp.x, bp.y, bp.z - 0.9f, 0 }, Vec3{ 0, 0, 0, 0 }, 0.45f);
            }
        }
    }
    const int diff = std::clamp(s.zombieRoundDifficulty, 0, 3);
    g_run.bossAbilityTimer -= ft;
    switch (g_run.bossAbility) {
        case 0:   // Ground Slam: knocks you down and hurts when close
            if (d < 6.0f && g_run.bossAbilityTimer <= 0.0f) {
                g_run.bossAbilityTimer = 6.0f - diff * 0.8f;
                N::WEATHER::FORCE_LIGHTNING_FLASH_AT_COORDS(bp);
                N::PED::SET_PED_TO_RAGDOLL(player, 1800, 2600);
                Vec3 away = vNorm(vSub(pPos, bp));
                N::ENTITY::SET_ENTITY_VELOCITY(player, vAdd(vScale(away, 9.0f), Vec3{ 0, 0, 4.5f, 0 }));
                const int hp = N::ENTITY::GET_ENTITY_HEALTH(player);
                N::ENTITY::SET_ENTITY_HEALTH(player, std::max(1, hp - (15 + diff * 8)));
            }
            break;
        case 1:   // Charge: sprints at you every few seconds
            if (d > 5.0f && d < 45.0f && g_run.bossAbilityTimer <= 0.0f) {
                g_run.bossAbilityTimer = 5.0f - diff * 0.6f;
                Vec3 to = vNorm(vSub(pPos, bp));
                N::ENTITY::SET_ENTITY_VELOCITY(b, vAdd(vScale(to, 14.0f + diff * 2.0f), Vec3{ 0, 0, 1.5f, 0 }));
            }
            break;
        case 2:   // Summoner: calls 3 extra zombies every 15 s
            if (g_run.bossAbilityTimer <= 0.0f) {
                g_run.bossAbilityTimer = 15.0f - diff * 2.0f;
                g_run.toSpawn += 3; g_run.leftThisRound += 3;
                N::WEATHER::FORCE_LIGHTNING_FLASH_AT_COORDS(bp);
                pushToast("The miniboss called more zombies!");
            }
            break;
        default: { // Enrage: under half health it gets much faster
            const int hp = N::ENTITY::GET_ENTITY_HEALTH(b), mx = std::max(1, N::ENTITY::GET_ENTITY_MAX_HEALTH(b));
            if (!g_run.bossEnraged && hp * 2 < mx) {
                g_run.bossEnraged = true;
                N::PED::SET_PED_MOVE_RATE_OVERRIDE(b, 1.7f + diff * 0.1f);
                N::WEATHER::FORCE_LIGHTNING_FLASH_AT_COORDS(bp);
                pushToast("The miniboss is ENRAGED!");
            }
            break;
        }
    }
    (void)simTime;
}

static void startRound(int r, const ShadesState& s) {
    g_run.round = r;
    g_run.toSpawn = roundZombieCount(r);
    g_run.bossRound = (r % 6) == 0;
    g_run.bossQueued = false;
    g_run.boss = Ped{};
    g_run.leftThisRound = g_run.toSpawn + (g_run.bossRound ? 1 : 0);
    g_run.breakTimer = 0.0f;
    (void)s;
    pushToast("ROUND " + std::to_string(r) + (g_run.bossRound ? "  -  MINIBOSS ROUND" : "") + "  (" + std::to_string(g_run.leftThisRound) + " zombies)");
}

static void endRun(const char* why) {
    g_run.best = std::max(g_run.best, g_run.round);
    pushToast(std::string(why) + " Round " + std::to_string(g_run.round) + ", " + std::to_string(g_run.kills) + " kills, $" + std::to_string(g_run.earned) + " earned.");
    g_run.active = false;
}

} // namespace

void startArenaStreamWarp(Entity moveEnt, Vec3 pos) {
    xnat::requestImap(kZombieArenaImap64);
    g_arenaStreamPos = pos;
    N::WORLD::REQUEST_COLLISION_AT_COORD(g_arenaStreamPos);
    N::ENTITY::FREEZE_ENTITY_POSITION(moveEnt, true);
    N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(moveEnt, g_arenaStreamPos, true, false, false, 0);
    g_arenaStreamFreezeTicks = 65;
}

void cancelArenaStreamGuard() {
    g_arenaStreamFreezeTicks = 0;
}

void clearAllSpawnedZombies() {
    spawner::cancelQueuedByCallback(&onRealZombieSpawned);
    for (auto& z : g_spawnedZombies) {
        if (z.ped.valid() && N::ENTITY::DOES_ENTITY_EXIST(z.ped)) {
            N::ENTITY::SET_ENTITY_VISIBLE(z.ped, false);
            N::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION(z.ped, false, false);
            N::ENTITY::FREEZE_ENTITY_POSITION(z.ped, true);
            N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(z.ped, Vec3{ 0.0f, 0.0f, -500.0f, 0.0f });
        }
    }
    g_spawnedZombies.clear();
    g_run.pendingSpawns = 0;
    g_run.boss = Ped{};
    g_zombiesKilled = 0;
    g_zombiePending = 0;
    g_tvZombieModelFails = 0;
    g_zombieUseFallbackPeds = false;
    std::snprintf(g_zombieStatusCache, sizeof(g_zombieStatusCache), "0 alive | 0 killed");
}

void tick(ShadesState& s, HudSnapshot& snap, Ped player, Vehicle veh, Entity moveEnt,
          Vec3 pPos, float ft, float simTime,
          const ShviGuid* pedBuf, int pedN, const ShviGuid* vehBuf, int vehN)
{
    // Hidden 3D Zombie Arena IMAP Stream-Settle Guard
    if (g_arenaStreamFreezeTicks > 0) {
        --g_arenaStreamFreezeTicks;
        if ((g_arenaStreamFreezeTicks % 10) == 0) xnat::requestImap(kZombieArenaImap64);
        N::WORLD::REQUEST_COLLISION_AT_COORD(g_arenaStreamPos);
        float gz = 0.0f;
        bool floorReady = (g_arenaStreamFreezeTicks <= 50) &&
                          (N::WORLD::GET_GROUND_Z_FOR_3D_COORD(Vec3{ g_arenaStreamPos.x, g_arenaStreamPos.y, g_arenaStreamPos.z + 3.0f, 0.0f }, 0, &gz) != 0) &&
                          (gz > 140.0f && gz < 160.0f);
        if (floorReady) {
            N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(moveEnt, Vec3{ g_arenaStreamPos.x, g_arenaStreamPos.y, gz + 1.0f, 0.0f }, true, false, false, 0.0f);
            N::ENTITY::FREEZE_ENTITY_POSITION(moveEnt, false);
            g_arenaStreamFreezeTicks = 0;
            pushToast("Hidden 3D Zombie Arena loaded! Floor collision active.");
        } else if (g_arenaStreamFreezeTicks == 0) {
            N::ENTITY::FREEZE_ENTITY_POSITION(moveEnt, false);
        }
    }

    // ---- Zombie Rounds ----
    if (FG_SCOPE(s.zombieRounds); s.zombieRounds && !g_prevRoundsOn) {
        clearAllSpawnedZombies();
        g_run = RoundRun{ };
        g_run.active = true;
        g_run.best = 0;
        s.zombieHordeAuto = false;
        { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_state.zombieHordeAuto = false; }
        g_run.breakTimer = 3.0f;
        g_run.round = 0;
        pushToast("Zombie Rounds: get ready...");
    } else if (!s.zombieRounds && g_prevRoundsOn) {
        if (g_run.active) endRun("Rounds stopped.");
        clearAllSpawnedZombies();
    }
    g_prevRoundsOn = s.zombieRounds;
    if (g_run.active && !s.zombieRounds) g_run.active = false;
    if (g_run.active) {
        if (N::ENTITY::IS_ENTITY_DEAD(player)) {
            endRun("You died.");
            s.zombieRounds = false; g_prevRoundsOn = false;
            { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_state.zombieRounds = false; }
        } else if (g_run.breakTimer > 0.0f) {
            g_run.breakTimer -= ft;
            if (g_run.breakTimer <= 0.0f) {
                if (g_run.round >= kMaxRound) {
                    payCash(10000); endRun("YOU SURVIVED ALL 50 ROUNDS! +$10,000.");
                    s.zombieRounds = false; g_prevRoundsOn = false;
                    { std::lock_guard<std::recursive_mutex> lk(g_mutex); g_state.zombieRounds = false; }
                }
                else startRound(g_run.round + 1, s);
            }
        } else {
            const int diff = std::clamp(s.zombieRoundDifficulty, 0, 3);
            int alive = 0;
            for (const auto& z : g_spawnedZombies) if (z.roundZombie && !z.countedDead) ++alive;
            const int cap = roundMaxAlive(g_run.round, diff);
            static float s_roundSpawnT = 0.0f;
            s_roundSpawnT += ft;
            const bool wantBoss = g_run.bossRound && !g_run.bossQueued && g_run.toSpawn <= roundZombieCount(g_run.round) / 2;
            if (s_roundSpawnT >= 0.9f && g_zombiePending < 3 && (alive + g_run.pendingSpawns) < cap && (g_run.toSpawn > 0 || wantBoss)) {
                s_roundSpawnT = 0.0f;
                static int s_k = 0;
                const int k = s_k++;
                const float ang = k * 2.39996f + simTime * 0.21f;
                const bool sky = (pPos.z > 120.0f);
                const float rad = sky ? (7.0f + (k % 3) * 2.0f) : (16.0f + (k % 4) * 3.0f);
                Vec3 dst{ pPos.x + std::cos(ang) * rad, pPos.y + std::sin(ang) * rad, pPos.z, 0.0f };
                const float faceDeg = std::fmod(std::atan2(pPos.x - dst.x, pPos.y - dst.y) * (180.0f / kPi) + 360.0f, 360.0f);
                if (wantBoss) {
                    if (queueRealZombieAt(true, dst, faceDeg, true)) g_run.bossQueued = true;
                } else {
                    const bool brute = (g_run.round >= 4) && ((k % std::max(2, 6 - g_run.round / 8)) == 0);
                    if (queueRealZombieAt(brute, dst, faceDeg)) { --g_run.toSpawn; ++g_run.pendingSpawns; }
                }
            }
            tickBoss(player, pPos, s, ft, simTime);
            if (g_run.toSpawn <= 0 && g_run.pendingSpawns <= 0 && alive == 0 && (!g_run.bossRound || g_run.bossQueued) && g_run.leftThisRound <= 0) {
                const int bonus = 100 * g_run.round;
                payCash(bonus);
                g_run.earned += bonus;
                pushToast("Round " + std::to_string(g_run.round) + " cleared! +$" + std::to_string(bonus) + "  - next round in 10 s");
                g_run.breakTimer = 10.0f;
            }
        }
        std::snprintf(g_roundStatus, sizeof(g_roundStatus), "Round %d/%d | %d left | %d kills | $%d%s",
            g_run.round, kMaxRound, std::max(0, g_run.leftThisRound), g_run.kills, g_run.earned,
            g_run.breakTimer > 0.0f ? " | break" : (g_run.bossRound ? " | BOSS" : ""));
    } else if (g_run.round > 0) {
        std::snprintf(g_roundStatus, sizeof(g_roundStatus), "Last run: round %d, %d kills, $%d", g_run.round, g_run.kills, g_run.earned);
    }
    std::snprintf(snap.zombieRoundStatus, sizeof(snap.zombieRoundStatus), "%s", g_roundStatus);

    // Real GTA VI Zombie Horde Manager
    if (FG_SCOPE(s.zombieHordeAuto); s.zombieHordeAuto && !g_prevZombieHordeAuto) {
        g_zombieHordeTimer = 1.05f;
    } else if (!s.zombieHordeAuto && g_prevZombieHordeAuto) {
        spawner::cancelQueuedByCallback(&onRealZombieSpawned);
    }
    g_prevZombieHordeAuto = s.zombieHordeAuto;

    if (!g_spawnedZombies.empty() || s.zombieHordeAuto || g_zombiePending > 0 || g_run.active) {
        int aliveCount = 0;
        const bool reassert = (++g_zombieManageTick >= 25);
        if (reassert) g_zombieManageTick = 0;

        for (int i = (int)g_spawnedZombies.size() - 1; i >= 0; --i) {
            auto& z = g_spawnedZombies[i];
            if (!z.ped.valid() || !N::ENTITY::DOES_ENTITY_EXIST(z.ped)) {
                if (!z.countedDead) {
                    if (z.roundZombie && g_run.active) { if (z.isBoss) g_run.bossQueued = false; else ++g_run.toSpawn; }   // vanished: respawn it
                    else ++g_zombiesKilled;
                }
                g_spawnedZombies.erase(g_spawnedZombies.begin() + i);
                continue;
            }
            if (N::ENTITY::IS_ENTITY_DEAD(z.ped)) {
                if (!z.countedDead) {
                    z.countedDead = true; ++g_zombiesKilled;
                    if (z.roundZombie && g_run.active) {
                        ++g_run.kills; --g_run.leftThisRound;
                        const int diff = std::clamp(s.zombieRoundDifficulty, 0, 3);
                        int pay = 50;
                        if (z.isBoss) {
                            pay = std::clamp(1000 + (g_run.round * 3000) / 48 + diff * 330, 1000, 5000);
                            pushToast("MINIBOSS DOWN! +$" + std::to_string(pay));
                            g_run.boss = Ped{};
                        }
                        payCash(pay);
                        g_run.earned += pay;
                    }
                }
                z.deadTimer += ft;
                if (z.deadTimer >= 9.0f) {
                    N::ENTITY::SET_ENTITY_VISIBLE(z.ped, false);
                    N::ENTITY::SET_ENTITY_COMPLETELY_DISABLE_COLLISION(z.ped, false, false);
                    N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(z.ped, Vec3{ 0.0f, 0.0f, -500.0f, 0.0f });
                    g_spawnedZombies.erase(g_spawnedZombies.begin() + i);
                }
                continue;
            }
            float dist = vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(z.ped, false));
            if (dist > 115.0f) {
                N::ENTITY::SET_ENTITY_VISIBLE(z.ped, false);
                N::ENTITY::SET_ENTITY_COORDS_NO_OFFSET(z.ped, Vec3{ 0.0f, 0.0f, -500.0f, 0.0f });
                if (z.roundZombie && g_run.active) { if (z.isBoss) g_run.bossQueued = false; else ++g_run.toSpawn; }   // left behind: respawn near you
                g_spawnedZombies.erase(g_spawnedZombies.begin() + i);
                continue;
            }
            ++aliveCount;
            if (!z.setupDone) {
                if (z.setupDelayTicks > 0) {
                    --z.setupDelayTicks;
                } else {
                    applyZombieBehavior(z.ped, player, s, z.isBrute, true);
                    if (z.roundZombie && !z.isBoss) {   // health grows with the round and difficulty
                        const int diff = std::clamp(s.zombieRoundDifficulty, 0, 3);
                        const int hp = std::clamp((int)((z.isBrute ? 1.6f : 1.0f) * (120 + g_run.round * 12) * (0.75f + diff * 0.25f)), 100, 2400);
                        N::PED::SET_PED_MAX_HEALTH(z.ped, hp);
                        N::ENTITY::SET_ENTITY_HEALTH(z.ped, hp);
                    }
                    if (z.isBoss) setupBoss(z.ped, player, s);
                    z.setupDone = true;
                }
            } else if (reassert) {
                applyZombieBehavior(z.ped, player, s, z.isBrute, false);
            }
        }

        if (FG_SCOPE(s.zombieHordeAuto); s.zombieHordeAuto) {
            g_zombieHordeTimer += ft;
            int cap = std::clamp(s.zombieWaveSize, 2, 16);
            if (g_zombieHordeTimer >= 1.15f && g_zombiePending < 2 && (aliveCount + g_zombiePending) < cap) {
                g_zombieHordeTimer = 0.0f;
                static int s_hordeAngleIdx = 0;
                int k = s_hordeAngleIdx++;
                float ang = (k * 2.39996f) + simTime * 0.25f;
                const bool onSkyArena = (pPos.z > 120.0f);
                float rad = onSkyArena ? (6.5f + (k % 3) * 2.0f) : (12.0f + (k % 4) * 2.5f);
                Vec3 dst{ pPos.x + std::cos(ang) * rad, pPos.y + std::sin(ang) * rad, pPos.z, 0.0f };
                bool isBrute = ((k % 4) == 3);
                float faceDeg = std::fmod(std::atan2(pPos.x - dst.x, pPos.y - dst.y) * (180.0f / kPi) + 360.0f, 360.0f);
                queueRealZombieAt(isBrute, dst, faceDeg);
            }
        }
        std::snprintf(g_zombieStatusCache, sizeof(g_zombieStatusCache), "%d alive | %d killed", aliveCount, g_zombiesKilled);
    }

    // Apocalypse Fog & Blackout Atmosphere
    if (FG_SCOPE(s.zombieAtmosphere); s.zombieAtmosphere) {
        if (!g_prevZombieAtmo) {
            N::WORLD::SET_FAR_ARTIFICIAL_LIGHTS_DISABLED(true);
            N::GRAPHICS::SET_TIMECYCLE_MODIFIER(joaat("NG_filmic04"));
            N::GRAPHICS::SET_TIMECYCLE_MODIFIER_STRENGTH(0.75f);
            g_prevZombieAtmo = true;
        }
    } else if (g_prevZombieAtmo) {
        if (!s.cityBlackout) N::WORLD::SET_FAR_ARTIFICIAL_LIGHTS_DISABLED(false);
        if (s.fpsClarityPresetIdx == 0) N::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
        g_prevZombieAtmo = false;
    }

    // Zombie Apocalypse Mode (converts nearby ambient NPCs into unarmed shambling swarm)
    if (FG_SCOPE(s.zombieApocalypse); s.zombieApocalypse) {
        if (++g_zombieTick >= 20) {
            g_zombieTick = 0;
            int converted = 0;
            for (int i = 0; i < pedN && converted < 24; ++i) {
                Ped p(pedBuf[i]);
                if (p == player || !N::ENTITY::DOES_ENTITY_EXIST(p) || N::ENTITY::IS_ENTITY_DEAD(p)) continue;
                if (N::PED::IS_PED_IN_ANY_VEHICLE(p)) continue;
                float d = vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(p, true));
                if (d < 75.0f) {
                    applyZombieBehavior(p, player, s, false, false);
                    ++converted;
                }
            }
        }
    }

    // Chaos Mode — Random Timed Events
    if (FG_SCOPE(s.chaosModeEnabled); s.chaosModeEnabled) {
        g_chaosPrevActive = true;
        g_chaosTimer += ft;
        if (g_chaosTimer >= std::max(4.0f, s.chaosIntervalSec)) {
            g_chaosTimer = 0.0f;
            static int s_chaosRoll = 0;
            int ev = (s_chaosRoll++ + (int)(simTime * 13.0f)) % 8;
            switch (ev) {
                case 0:
                    for (int i = 0; i < pedN; ++i) {
                        Ped p(pedBuf[i]);
                        if (p != player && N::ENTITY::DOES_ENTITY_EXIST(p) && vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(p, true)) < 50.0f) {
                            N::PED::SET_PED_TO_RAGDOLL(p, 2500, 2500, 0x4349E22Bu);
                            N::ENTITY::SET_ENTITY_VELOCITY(p, { 0, 0, 28.0f, 0 });
                        }
                    }
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Yeet All Nearby Peds!");
                    break;
                case 1:
                    for (int i = 0; i < vehN; ++i) {
                        Vehicle v(vehBuf[i]);
                        if (N::ENTITY::DOES_ENTITY_EXIST(v) && vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) < 65.0f) {
                            N::VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 55.0f);
                        }
                    }
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Turbo Traffic Surge!");
                    break;
                case 2:
                    N::WEATHER::FORCE_LIGHTNING_FLASH_AT_COORDS(vAdd(pPos, Vec3{ 10.0f, 8.0f, 0.0f, 0 }));
                    N::WORLD::ADD_EXPLOSION(vAdd(pPos, Vec3{ 12.0f, 8.0f, 0.0f, 0 }), 33, 1.0f, true, false, 0.4f);
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Zeus Lightning Bolt!");
                    break;
                case 3:
                    for (int i = 0; i < vehN; ++i) {
                        Vehicle v(vehBuf[i]);
                        if (N::ENTITY::DOES_ENTITY_EXIST(v) && vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) < 60.0f) {
                            N::VEHICLE::_SET_ENTITY_MATERIAL_TINT_RGB(v, (i * 83) % 255, (i * 151) % 255, (i * 211) % 255);
                            N::VEHICLE::START_VEHICLE_ALARM(v);
                        }
                    }
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Disco Alarm Party!");
                    break;
                case 4:
                    N::WORLD::SET_GRAVITY_LEVEL(2);
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Moon Gravity!");
                    break;
                case 5:
                    N::WORLD::SET_GRAVITY_LEVEL(0);
                    N::ENTITY::SET_ENTITY_VELOCITY(moveEnt, { 0, 0, 18.0f, 0 });
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Surprise Super Hop!");
                    break;
                case 6:
                    for (int i = 0; i < vehN; ++i) {
                        Vehicle v(vehBuf[i]);
                        if (v != veh && N::ENTITY::DOES_ENTITY_EXIST(v) && vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) < 55.0f) {
                            for (int t = 0; t < 4; ++t) N::VEHICLE::SET_VEHICLE_TYRE_BURST(v, t, true, 1000.0f);
                        }
                    }
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Blown Traffic Tyres!");
                    break;
                default:
                    for (int i = 0; i < vehN; ++i) {
                        Vehicle v(vehBuf[i]);
                        if (v != veh && N::ENTITY::DOES_ENTITY_EXIST(v) && vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) < 55.0f) {
                            N::ENTITY::SET_ENTITY_VELOCITY(v, { 0, 0, 18.0f, 0 });
                        }
                    }
                    std::snprintf(g_chaosEventCache, sizeof(g_chaosEventCache), "CHAOS: Bouncing Traffic!");
                    break;
            }
            pushToast(g_chaosEventCache);
        }
    } else {
        if (g_chaosPrevActive) {
            N::WORLD::SET_GRAVITY_LEVEL(s.worldGravityIdx);
            g_chaosPrevActive = false;
        }
        g_chaosTimer = 0.0f;
    }

    std::snprintf(snap.chaosEventLabel, sizeof(snap.chaosEventLabel), "%s", g_chaosEventCache);
    std::snprintf(snap.zombieStatus, sizeof(snap.zombieStatus), "%s", g_zombieStatusCache);
}

bool handleAction(ActionId act, ShadesState& s, Ped player, Vehicle veh, Entity moveEnt,
                  Vec3 pPos, Vec3 fwd, float simTime,
                  const ShviGuid* vehBuf, int vehN)
{
    switch (act) {
        case ActionId::ZombieTeleportArena: {
            startArenaStreamWarp(moveEnt, Vec3{ 2068.80f, -6589.80f, 151.60f, 0.0f });
            pushToast("Streaming Hidden 3D Zombie Arena (IMAP 0xC2E80F6D4F63D7D0)...");
            return true;
        }
        case ActionId::ZombieSpawnWalker: {
            float dAhead = (pPos.z > 120.0f) ? 5.5f : 8.0f;
            Vec3 dst = vAdd(pPos, vScale(fwd, dAhead));
            float hdgDeg = N::ENTITY::GET_ENTITY_HEADING(player) * (180.0f / kPi);
            if (queueRealZombieAt(false, dst, std::fmod(hdgDeg + 180.0f, 360.0f))) {
                pushToast("Spawning Zombie (Walker)...");
            } else {
                pushToast("Zombie Walker stream unavailable right now");
            }
            return true;
        }
        case ActionId::ZombieSpawnBrute: {
            float dAhead = (pPos.z > 120.0f) ? 6.0f : 9.0f;
            Vec3 dst = vAdd(pPos, vScale(fwd, dAhead));
            float hdgDeg = N::ENTITY::GET_ENTITY_HEADING(player) * (180.0f / kPi);
            if (queueRealZombieAt(true, dst, std::fmod(hdgDeg + 180.0f, 360.0f))) {
                pushToast("Spawning Zombie (Brute)...");
            } else {
                pushToast("Zombie Brute stream unavailable right now");
            }
            return true;
        }
        case ActionId::ZombieSpawnWave: {
            int want = std::clamp(s.zombieWaveSize, 2, 16);
            int queued = 0;
            const bool onSkyArena = (pPos.z > 120.0f);
            for (int k = 0; k < want; ++k) {
                float ang = (k / (float)want) * 6.2831853f + simTime * 0.37f;
                float rad = onSkyArena ? (6.0f + (k % 3) * 2.0f) : (12.0f + (k % 3) * 3.0f);
                Vec3 dst{ pPos.x + std::cos(ang) * rad, pPos.y + std::sin(ang) * rad, pPos.z, 0.0f };
                bool isBrute = ((k % 4) == 3);
                float faceDeg = std::fmod(std::atan2(pPos.x - dst.x, pPos.y - dst.y) * (180.0f / kPi) + 360.0f, 360.0f);
                if (queueRealZombieAt(isBrute, dst, faceDeg)) ++queued;
            }
            pushToast("Queued Zombie Wave (" + std::to_string(queued) + " undead)!");
            return true;
        }
        case ActionId::ZombieClearAll: {
            int prevCnt = (int)g_spawnedZombies.size();
            clearAllSpawnedZombies();
            pushToast("Cleared " + std::to_string(prevCnt) + " spawned zombies");
            return true;
        }
        case ActionId::ZombieEquipHunterKit: {
            {
                shades::engine::ScriptCtxGuard ctx;
                N::WEAPON::GIVE_WEAPON_COLLECTION_TO_PED(player, data::kLoadoutKits[7].hash);
                N::WEAPON::GIVE_WEAPON_COLLECTION_TO_PED(player, data::kLoadoutKits[2].hash);
                N::WEAPON::SET_PED_AMMO_BY_TYPE(player, 0x63573CFAu, 500, 0x694CF143u);
                N::WEAPON::SET_CURRENT_PED_WEAPON(player, kZombieHunterGun, true, 0, false, true, 0);
                N::WEAPON::REFILL_AMMO_IN_CURRENT_PED_WEAPON(player);
            }
            pushToast("Equipped Zombie Hunter Kit (Klose K17 + Shotgun)!");
            return true;
        }
        case ActionId::TrafficKillNearbyEngines: {
            int cnt = 0;
            for (int i = 0; i < vehN; ++i) {
                Vehicle v(vehBuf[i]);
                if (v == veh || !N::ENTITY::DOES_ENTITY_EXIST(v)) continue;
                if (vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) <= 65.0f) {
                    N::VEHICLE::SET_VEHICLE_ENGINE_ON(v, false, true, true);
                    N::VEHICLE::SET_VEHICLE_ENGINE_HEALTH(v, 0.0f);
                    N::VEHICLE::SET_VEHICLE_FORWARD_SPEED(v, 0.0f);
                    ++cnt;
                }
            }
            pushToast("Killed engines on " + std::to_string(cnt) + " nearby vehicles!");
            return true;
        }
        case ActionId::TrafficBurstNearbyTyres: {
            int cnt = 0;
            for (int i = 0; i < vehN; ++i) {
                Vehicle v(vehBuf[i]);
                if (v == veh || !N::ENTITY::DOES_ENTITY_EXIST(v)) continue;
                if (vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) <= 65.0f) {
                    for (int t = 0; t < 6; ++t) N::VEHICLE::SET_VEHICLE_TYRE_BURST(v, t, true, 1000.0f);
                    ++cnt;
                }
            }
            pushToast("Burst tyres on " + std::to_string(cnt) + " nearby vehicles!");
            return true;
        }
        case ActionId::TrafficDiscoLightsBurst: {
            int cnt = 0;
            for (int i = 0; i < vehN; ++i) {
                Vehicle v(vehBuf[i]);
                if (!N::ENTITY::DOES_ENTITY_EXIST(v)) continue;
                if (vDist(pPos, N::ENTITY::GET_ENTITY_COORDS(v, true)) <= 65.0f) {
                    int r = (i * 97 + (int)(simTime * 180.0f)) % 255;
                    int g = (i * 53 + (int)(simTime * 230.0f) + 85) % 255;
                    int b = (i * 131 + (int)(simTime * 140.0f) + 170) % 255;
                    N::VEHICLE::SET_VEHICLE_LIGHTS(v, 2);
                    N::VEHICLE::SET_VEHICLE_FULLBEAM(v, true);
                    N::ENTITY::_SET_LIGHTS_COLOR_FOR_ENTITY(v, r, g, b);
                    N::VEHICLE::_SET_ENTITY_MATERIAL_TINT_RGB(v, r, g, b);
                    ++cnt;
                }
            }
            pushToast("Disco lights & paint on " + std::to_string(cnt) + " vehicles!");
            return true;
        }
        default:
            return false;
    }
}

void shutdown() {
    clearAllSpawnedZombies();
    if (g_prevZombieAtmo) {
        N::WORLD::SET_FAR_ARTIFICIAL_LIGHTS_DISABLED(false);
        N::GRAPHICS::CLEAR_TIMECYCLE_MODIFIER();
        g_prevZombieAtmo = false;
    }
}

} // namespace shades::features::zombie_chaos
