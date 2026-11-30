#pragma once
// Giants, G3 combat side (GiantsCombat.cpp, GiantsSpawn.cpp): tuning beyond GiantTierSpec, stats for tests / logs, and
// the hook GameWorld calls after Combat::tick (this tick's rounds and noise: shots on giants, noise targets).
// All values UNAPPROVED (config/balance.json "giants": "combat" / "spawn").
#include "game/GiantSystem.h"

#include <cstdint>
#include <string>

namespace ttz::game {

struct GiantCombatTuning {
    float aggro[3] = {45.f, 60.f, 80.f};        // m: a unit within this is a target (like the horde's awareness)
    float noiseMul = 1.0f;                       // x a noise event's radius: heard within it
    float rescan = 0.25f;                        // s between target searches
    float attackCooldown = 0.4f;                 // s after an attack before the next
    float sacBonusFrac = 0.08f;                  // a shot sac: bonus damage = this x hpMax
    float sacHitScale = 1.4f;                    // x sac radius: a round passing this close bursts it
    float sacZombieLethality = 1.6f;             // sac burst / core burst / slam: zombie push lethality
    float pulseMul = 1.3f, pulseUnitDmg = 25.f;  // Colossus stomp: radiation pulse ring (x splash), immediate unit damage
    float knockSpeed = 7.f, knockTime = 0.35f;   // knockback: m/s at the impact centre (half at the edge), duration
    float reward[3] = {600.f, 2000.f, 6000.f};   // $ per giant kill, paid once
    float deathTime[3] = {3.0f, 3.6f, 5.0f};     // s death clip (until D's giantClipInfo)
    float landFrac[3] = {0.7f, 0.7f, 0.85f};     // fall lands at this fraction of the death clip
    float coreFrac = 0.52f;                      // Colossus core burst at this fraction
    // Session C (soldiers vs giants): soldiers on foot keep standoff[t] m from a giant (beyond its reach + splash) and
    // back off to standoff + backoff m; in a wind-up they leave the splash (+ dodgeMargin m); engineers leave the aggro
    // radius (+ engineerMargin m). Blasts (car explosions, bombs, horde explosions): blastDmg x scale at the centre,
    // half at the edge of Combat's blast radius (6 m x scale), measured to the body surface. turretMul: x the gun
    // Humvee round's damage on a giant (heavy MG).
    float standoff[3] = {11.f, 16.f, 24.f};
    float backoff = 8.f, dodgeMargin = 2.5f, engineerMargin = 8.f;
    float blastDmg = 300.f;
    float turretMul = 1.0f;
    float flameDps = 12.f;                       // hp / s a flame cone (flamethrower, incendiary pool) does to a giant in it
    float vehicleMul = 0.5f;                     // x structDmg: a splash on a Humvee (the crew inside is spared while it stands)
    float flamerStandoff = 7.f;
    float carBlastCapFrac = 0.10f;               // a car / vehicle fuel explosion: at most this x hpMax per blast (A, UNAPPROVED)                  // m: flamethrowers close in (range 9) instead of the full standoff
};
struct GiantSpawnTuning {
    int minDay[3] = {3, 6, 10};                  // first day a tier may appear
    float nightChance[3] = {0.6f, 0.4f, 0.3f};   // per night (from minDay), + perDay x (day - minDay)
    float perDay[3] = {0.08f, 0.06f, 0.05f};
    int cap[3] = {2, 1, 1};                      // alive at once per tier
    int perNight[3] = {1, 1, 1};                 // at most this many of a tier per night (rolled each)
    int firstBy = 1;                             // a tier not seen yet comes for sure minDay + firstBy (rare, but it does come)
    float delayMax = 40.f;                       // s after the night starts (stagger), at most half the night left
    float minSoldierDist = 70.f;                 // m: spawned out of sight of every soldier
};
const GiantCombatTuning& giantCombatTuning();
const GiantSpawnTuning& giantSpawnTuning();

struct GiantCombatStats {
    uint64_t attacks = 0, impacts = 0, unitHits = 0, structHits = 0, knockbacks = 0, sacBursts = 0, sacShot = 0;
    uint64_t roundsHit = 0, roundsTested = 0, deaths = 0, rewards = 0, fallHits = 0, coreHits = 0, zombiePushes = 0;
    uint64_t targetsUnit = 0, targetsNoise = 0, roars = 0, carHits = 0;
    double unitDamage = 0, structDamage = 0, damageTaken = 0, rewardPaid = 0, knockMax = 0, fallUnitDamage = 0, fallStructDamage = 0;
    double sacUnitDamage = 0, sacZombieBlasts = 0;
    uint64_t blastHits = 0, turretHits = 0, flameHits = 0, vehicleHits = 0;
    double flameDamage = 0, vehicleDamage = 0;
    double maxStuck = 0, maxPen = 0;              // over every giant's life (kept after it died / was removed)
    double blastDamage = 0, roundDamage = 0;
    bool nan = false;
    uint64_t spawned[3] = {0, 0, 0};
    int firstDay[3] = {0, 0, 0};                // day of the first spawn of a tier (0 none)
    int lastNightRolled = -1;
};
GiantCombatStats& giantCombatStats();

// GameWorld, right after Combat::tick: rounds of this tick vs the giants (giantDamage), noise -> giant targets.
void giantsAfterCombat(GameContext& ctx, GiantSystem& gs);
void giantsForceSpawnRoll();
// Combat::onBlast: a blast at p (scale as Combat::addBlast) damages the giants in reach (falloff to the body surface).
void giantsBlast(GameContext& ctx, GiantSystem& gs, V3 p, float scale, bool car = false);
// CorpseGas::onFlame: a flame cone (flamethrower spray, incendiary pool) burns the giants it reaches (flameDps x seconds).
struct FlameCone;
void giantsFlame(GameContext& ctx, GiantSystem& gs, const FlameCone& c);   // GiantsSpawn.cpp: roll tonight's spawns at the next tick (script verb `giant spawnroll`)

} // namespace ttz::game
