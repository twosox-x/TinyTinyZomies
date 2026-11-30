#pragma once
// Combat logic (WS-C) on the CPU side of the horde interface.
//
//   fire     : for soldiers whose AI state is Engaging with an acquired lock, keep the fire clip requested; every
//              `muzzle_flash` / `suppressed` clip event of that soldier = one round: magazine - 1, accuracy roll ->
//              spread direction (deterministic per-soldier stream), ShotEvent + NoiseEvent + FxEvent; the round
//              becomes a HitRequest (HordeInterface::queueHits). Empty magazine -> AI reloads.
//   reload   : `mag_in` event moves min(magazine - mag, reserve) rounds.
//   damage   : SoldierContact from the horde (attackers * damagePerSecond * dt) -> health; the first contact of an
//              engagement requests the Hit reaction (once per cooldown); health <= 0 -> Dying.
//   kills    : KillEvents from the horde -> Economy::creditKill (Economy dedupes by seq again: defence in depth).
//   attract  : each tick, horde attractors = alive soldiers on the ground (+ recent noise events, aged).
#include "game/GameContext.h"

#include <functional>
#include <unordered_set>
#include "game/HordeInterface.h"
#include "game/SupplyAccess.h"

namespace ttz::game {

// Event sync and its fallback: rounds, magazine refills and supply grabs happen on the animator's clip events
// (`muzzle_flash`, `mag_in`, `grab`). Without an animator (ctx.animator == nullptr: headless tests) or when the clip
// never reports the event (missing clip, stub animator), a watchdog produces the same effect from the weapon stats
// so gameplay never stalls: rounds every fireInterval, mag_in at 62 % of reloadTime, grab at 39 % of collectTime.
// The watchdog waits 2.5 x fireInterval (+0.25 s) / 1.5 x reloadTime when an animator is present, so real events
// always win and nothing is counted twice (PH_RELOADED / PH_GRABBED make each transfer once per clip).
class Combat {
public:
    SupplyAccess* supply = nullptr;            // null: ctx.logistics (LogisticsSupply); tests: FakeSupply
    bool forceSyntheticEvents = false;         // ignore the animator's events (debug)
    float hitCooldown = 3.f;                   // s between hit reactions of one soldier (no constant interruptions)
    float collectTime = 3.2f;                  // s, collect_ammo clip (grab at 1.25 s)
    float muzzleHeight = 1.4f, aimHeight = 1.1f;
    float aimLead = 0.12f;
    float coverReach = 1.5f, coverMaxHeight = 2.8f;   // m: walls / containers right in front are fired over
    uint64_t roundsOverCover() const { return overCover_; }           // s: lead along an exact lock's velocity (SoldierAI exact locks)
    float noiseMergeRadius = 8.f;
    uint32_t maxAttractors = kMaxAttractors;
    // GAME_DESIGN 14e: extra capsules uploaded after the soldiers (Structures: tower base proxies; ids with index 0xFFFF,
    // never a soldier): zombies collide with them and the horde reports their attackers (tower pressure damage).
    std::vector<HordeSoldier> extraCapsules;
    std::vector<HitRequest> extraHits;         // [VEHICLES HOOK] 14f: Humvee run-over rays (queued with the rounds)

    void tick(GameContext& ctx);               // after SoldierAI and SoldierAnimator::tick (events of this tick)
    // An external noise source (scripts / tests; later: explosions, vehicles): joins the aged noise list -> attractors.
    void addNoise(const NoiseEvent& e) { if (noise_.size() < 128) { Noise n; n.e = e; noise_.push_back(n); } }
    // Helpers exposed for tests.
    static V3 spreadDir(V3 dir, float spreadDeg, uint32_t& rng);
    uint64_t roundsFired() const { return roundsFired_; }
    // carry-over 3a (WS D): rounds fired at a lock within 1.5 m of a zombie killed in the last 1.5 s (a dead lock)
    uint64_t roundsAtDead() const { return roundsAtDead_; }
    // owner r18 #6: explosions hurt soldiers like zombies (falloff). GameWorld queues every blast (car explosions,
    // HordeBridge::requestExplosion); applied at the next tick. Soldiers inside buildings / vehicles are spared.
    static constexpr float kBlastRadius = 6.f;     // m x scale (UNAPPROVED)
    static constexpr float kBlastDamage = 120.f;   // hp at the centre x scale, quadratic falloff (UNAPPROVED)
    // car = a parked car / vehicle fuel explosion (giants take at most carBlastCapFrac of their hpMax from it)
    void addBlast(V3 p, float scale, bool car = false) { if (blasts_.size() < 64) blasts_.push_back({p, scale, car}); }
    std::function<bool(uint32_t)> sheltered;       // in a building / vehicle (no blast damage)
    std::function<void(GameContext&, V3, float, bool car)> onBlast;   // [GIANTS HOOK] each blast applied (giants take it with falloff)
    double blastDamage() const { return blastDamage_; }
    uint64_t blastsTaken() const { return blastsTaken_; }
    // owner r16 #7: a parked car on a shot's line gets ONE explosion roll (carShotChance) the first time it takes fire
    std::function<uint32_t(V3, V3)> carOnLine;     // first parked car between two points (UINT32_MAX none)
    std::function<bool(uint32_t)> igniteCar;       // sets it burning (fuse -> blast); false: cannot burn
    static constexpr float carShotChance = 0.10f;
    uint64_t carsRolled() const { return carRolled_.size(); }
    uint64_t carsIgnited() const { return carsIgnited_; }
    uint64_t syntheticRounds() const { return syntheticRounds_; }
    uint64_t reloads() const { return reloads_; }
    uint64_t roundsCollected() const { return collected_; }
    uint64_t roundsHandedOver() const { return handedOver_; }   // ammo runner -> squad mates
    uint64_t soldierKills() const { return kills_; }
    double damageTaken() const { return damageTaken_; }
    const std::vector<Attractor>& attractors() const { return attractors_; }
private:
    LogisticsSupply logisticsSupply_;
    void fire(GameContext& ctx, uint32_t i, bool synthetic);
    void reload(GameContext& ctx, uint32_t i);
    void grab(GameContext& ctx, SupplyAccess& sup, uint32_t i);
    uint64_t overCover_ = 0;
    uint64_t syntheticRounds_ = 0, reloads_ = 0, collected_ = 0, kills_ = 0, handedOver_ = 0;
    double damageTaken_ = 0;
    // R20 runner bites (contacts frame already applied; totals / first bite time for tests and the HUD)
    uint64_t contactsFrame_ = 0;
    uint64_t runnerBites_ = 0;
    double runnerBiteDamage_ = 0, runnerFirstBite_ = -1.0;
public:
    uint64_t runnerBites() const { return runnerBites_; }
    double runnerBiteDamage() const { return runnerBiteDamage_; }
    double runnerFirstBite() const { return runnerFirstBite_; }   // game time of the first bite (-1: none)
private:
    std::vector<HitRequest> hits_;
    std::vector<HordeSoldier> upload_;
    std::vector<Attractor> attractors_;
    struct Noise { NoiseEvent e; float age = 0.f; };
    std::vector<Noise> noise_;
    uint64_t roundsFired_ = 0, roundsAtDead_ = 0, carsIgnited_ = 0, blastsTaken_ = 0;
    double blastDamage_ = 0;
    struct Blast { V3 p; float scale; bool car = false; };
    std::vector<Blast> blasts_;
    std::unordered_set<uint32_t> carRolled_;
    struct RecentKill { V3 pos; double t; };
    // [SOUND HOOK] AudioCue producers (sessionD/sound): per soldier slot / squad slot rate limits, low-ammo latch
    std::vector<double> cueT_, calloutT_, panicT_;
    std::vector<uint8_t> lowAmmo_, wasEngaging_;
    void cues(GameContext& ctx);
    std::vector<RecentKill> recentKills_;
};

} // namespace ttz::game
