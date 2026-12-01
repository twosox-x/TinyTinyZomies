#pragma once
// Soldier behaviour (WS-C): one lightweight state machine per soldier, ticked at 30 Hz (GAME_DESIGN 3 / 14b).
//
// Priorities (highest first), evaluated per soldier per tick:
//   Dying / Dead          (health <= 0: death clip, weapon drop, body stays)
//   Deploy phases         (Descending .. Forming: owned by Deploy, AI only watches for weapon_draw / formation)
//   Hit                   (short reaction when contact damage starts; not re-triggered within a cooldown)
//   Reloading             (mag empty and reserve > 0; finishes unless dying)
//   Move order            (squad order newer than the soldier's: follow the path to the formation slot; orders are
//                          never abandoned for a target. A zombie within moveThreatRadius stops the soldier to fire for
//                          at most moveStopMax s (then not again for moveStopCooldown), then the order resumes. A new
//                          order also cancels a resupply trip (player orders take priority over autonomy).)
//   Resupply              (Idle, total ammo below lowAmmoFraction and a supply point with stock within the search
//                          radius; reserve a slot (SupplyAccess -> Logistics), or queue on a ring and retry; path there,
//                          Collecting cycles until full or stock empty, then back to the formation slot)
//                          Multi-soldier squads send ONE ammo runner instead (ammoRunners): when the squad's rounds
//                          fall below logistics.runnerTrigger of its full load, the member with the fewest visible
//                          threats goes, collects his own need plus runnerCarryMagazines for the others (debited from
//                          the supply point), returns and hands rounds to each squad mate in need (collect_ammo clip,
//                          grab event = hand-over). The others keep holding and fighting; a member only goes himself
//                          when completely dry and no runner is alive. A dead runner is replaced (rotation).
//   Engage                (target lock in range with LOS: aim -> acquire -> fire; hold position)
//   Idle                  (scan; face the threat sector)
//
// Threat-driven behaviour (owner feedback after B1): every tick each soldier reads the EXACT positions / velocities
// of its 4 nearest live zombies (GPU nearest list, HordeBridge game_contacts, <= 24 m, any height). A visible one
// within threatRadius (12 m, any direction, LOS from a 2 m eye so cars do not hide it) interrupts move orders,
// formation and resupply: the soldier stops, turns and fires, then resumes the order (a threat within mustFight 8 m
// is never ignored; farther ones at most moveStopMax s per stop). Targets are scored (distance, closing speed, zombies
// on a squad mate) and the lock FOLLOWS that zombie (exact lock, aim led by its velocity); when it dies it leaves the
// list and the lock drops within 0.2 s (no firing into an empty area). A clearly closer threat (< 0.6 x) takes over.
// Beyond the exact radius the coarse 6 m field is used (snipers, long-range rifles).
// Pace: auto = run unless tired (stamina) or wounded, sprint (x sprintScale) when threatened / out of ammo; Shift
// forces a run, Ctrl / Alt a walk. Wounded soldiers walk (they fall behind; the squad does not wait, B3 medics).
//
// Anti-oscillation rules (GAME_DESIGN 14b):
//   * target hysteresis: keep the locked point while a field sample stays within 2.5 m of it (re-associated each
//     field refresh); switch only when it is lost for > 0.6 s, or a zombie is within 4 m and the lock is > 10 m away
//   * no chasing: soldiers never path toward zombies; targets beyond range are ignored (no "distant zombie chase")
//   * state minimum dwell times (e.g. Engaging >= 0.8 s) before a lower-priority transition
//   * stuck detection: no progress for 3 s along a path -> re-request once, then hold and flag the squad
#include "game/GameContext.h"
#include "game/SupplyAccess.h"

#include <functional>
#include <vector>

namespace ttz::game {

struct Squad;
struct SoldierContact;

struct AiTuning {                     // behaviour constants (not balance): kept here, not in balance.json
    float targetKeepRadius = 2.5f, targetLostTime = 0.6f, closeThreat = 4.f, closeSwitchMinDist = 10.f;
    float engageMinDwell = 0.8f, stuckTime = 3.f, arriveRadius = 0.6f, separation = 0.8f;
    bool fireOnMove = false;
    // --- added in B1 (WS-C)
    float leash = 3.f;               // m from home: a displaced soldier walks back (soldiers never advance on zombies)
    float moveThreatRadius = 5.f;    // a moving soldier stops to fire at a zombie this close, then resumes the order
    float moveStopMax = 3.f, moveStopCooldown = 4.f;   // ... at most this long, then not again for this long
    float turnRate = 7.f;            // rad/s
    float aimTolerance = 0.26f;      // rad: acquisition only counts while facing the lock within this
    float hitDuration = 0.6f, dyingTime = 1.4f, collectTime = 3.2f;
    float tacticalReloadFraction = 0.5f;   // idle with no target and magazine below this: reload
    float supplyRetry = 0.5f, supplySearchInterval = 2.f, queueRadius = 3.2f;
    float woundedSpeed = 0.6f;       // speed factor while wounded
    float waypointRadius = 0.4f;
    int pathBudget = 20000;          // NavGrid A* nodes per game tick (SoldierAI::tick drives NavGrid::tick)
    int perceptionStride = 3;        // full (coarse field) target search every N ticks; exact threats every tick
    // --- owner feedback after B1: threat-driven behaviour from the exact GPU nearest-zombie lists
    float scanRadius = 24.f;         // m: HordeBridge returns each soldier's 4 nearest live zombies within this (exact)
    float threatRadius = 12.f;       // m: a visible zombie this close is an immediate threat (any direction, 360 deg):
                                     //    it interrupts move orders, formation and resupply trips (fight, then resume)
    float mustFight = 8.f;           // m: a threat this close is never ignored to keep moving (no moveStopMax cap)
    float eyeHeight = 2.0f;          // m: line-of-sight eye (cars ~1.5 m do not hide a zombie behind them)
    float lockMatch = 1.8f;          // m: an exact lock follows the zombie nearest its predicted position within this
    float lockLostExact = 0.2f;      // s: an exact lock whose zombie left the list (killed) is dropped this fast
    float aimLead = 0.12f;           // s: aim ahead along the zombie velocity (readback latency + flight)
    float switchRatio = 0.6f;        // switch to a new threat this much closer than the lock (similar threats: keep)
    float buddyRadius = 2.5f;        // m: a zombie this close to a squad mate counts as threatening him (mutual support)
    float blockedDrop = 1.0f;        // s: a lock with no clear firing line for this long is dropped (pick another)
    // --- rooftop marksman (sniper on a roof): vantage cells precomputed per roof by sampled firing-line rays
    float vantageRadius = 50.f;      // m around the sniper searched for roof-edge vantage cells (same roof island)
    float vantageSpacing = 2.0f;     // m between candidate vantage cells
    int vantageRays = 24;            // azimuths per candidate
    float vantageScan = 3.f;         // s between re-picks while nothing shootable is in sight
    float sniperMargin = 0.4f;       // m: a marksman's line must also clear this far below the aim point (no grazing)
    // --- target utility (owner feedback round 3: "terrible target prioritisation and awareness"); see scoreTarget()
    float torsoAim = 1.1f, headAim = 1.55f;   // m above the feet: torso first, the head when a car roof hides the torso
    float fieldRadius = 60.f;        // m: coarse-field awareness beyond the exact list (rifle / MG; snipers: weapon range)
    int fieldCandidates = 8;         // nearest field samples (not already in the exact list) scored per perception tick
    float switchMargin = 2.0f;       // score units a new target must beat the current lock by (hysteresis)
    float overkillPenalty = 3.0f;    // per squad mate already locked on the same zombie (spread fire)
    float blockedFactor = 0.3f;      // score factor of a zombie that cannot reach any soldier (gate, wall, wedged by cars)
    float sidestepRadius = 2.6f;     // m: a soldier with only unshootable threats steps this far for a clear line
    float sidestepInterval = 2.5f;   // s between sidestep attempts
    // --- rooftops (GAME_DESIGN 14e): standing / idle spots inset from the roof edge (NavGrid::roofEdgeInset); a soldier
    //     steps up to the edge only to fire over it (firing posture) and steps back once nothing is shootable from there
    float roofObstacleMargin = 0.5f; // m: idle spots keep this far from roof objects
    float edgeStepRadius = 3.5f;     // m around the home spot searched for an edge spot with a clear firing line
    float edgeStepInterval = 1.5f;   // s between edge-spot searches of one soldier
    float edgeLinger = 1.5f;         // s at the edge with nothing shootable before stepping back to the inset spot
};

class SoldierAI {
public:
    AiTuning tuning;
    SupplyAccess* supply = nullptr;  // null: ctx.logistics (LogisticsSupply); tests: FakeSupply
    // B3 hospitals: called for wounded soldiers that are Idle; return true when the hook took the soldier over
    // (state / path set by the hook). B1: unset (wounded soldiers keep fighting, slower and less accurate).
    std::function<bool(GameContext&, uint32_t)> medicalSeek;
    // GAME_DESIGN 14d engineers: called for Idle soldiers with nothing to shoot; true = the soldier is working this tick
    // (EngineerAI sets his home to the work spot, so the leash walks him there; it requests the work clip after tick()).
    std::function<bool(GameContext&, uint32_t)> workHook;
    // owner #12 (EngineerAI::keepWorking): the engineer kept on the job under threat keeps working instead of fighting
    // (threat: nearest hittable zombie, dist 1e9 none; false -> he fights it)
    std::function<bool(const GameContext&, uint32_t, V3 threat, float dist)> workFirstHook;

    // Per tick: NavGrid budget, squad orders -> formation slots, perception (field), decisions, movement, anim requests.
    void tick(GameContext& ctx);
    // Formation slot of a member (world) for a squad order: line / wedge by squad type, snapped walkable.
    V3 formationSlot(const GameContext& ctx, SquadId squad, int slot, V3 dest, float facing) const;
    // Tests / scripts / debug: a whole squad (cfg.squad[type].size members) standing at dest, equipped, state Forming.
    static SquadId spawnLanded(GameContext& ctx, SquadType type, V3 dest, float facing, uint32_t seed);

    struct SquadStatus {
        int size = 0, alive = 0, rounds = 0, fullRounds = 0;
        uint32_t targetSwitches = 0, stateChanges = 0, roundsFired = 0;
        float minHealth = 0.f;
        bool stuck = false;
    };
    SquadStatus status(const GameContext& ctx, SquadId id) const;
    uint64_t hunts() const { return hunts_; }
    uint64_t deadLockDrops() const { return deadLockDrops_; }
    uint64_t topUps() const { return topUps_; }
    // owner r21: max s any soldier stood dry (0|0) without resupplying / falling back; max s with an empty magazine and
    // reserve left without reloading; dry fall-backs started (no supply in reach)
    float dryIdleMax() const { return dryIdleMax_; }
    float noReloadMax() const { return noReloadMax_; }
    uint64_t ammoFallbacks() const { return ammoFallbacks_; }
    // owner r18 #6: soldiers fear fire / blasts: within kDangerRadius of a burning car (about to explode) an idle or
    // fighting soldier on the street moves kDangerFlee m away from it (GameWorld fills the zones each tick)
    std::function<void(std::vector<V3>&)> dangerZones;
    static constexpr float kDangerRadius = 8.f, kDangerFlee = 10.f;   // m (UNAPPROVED)
    static constexpr float kStairMaxS = 20.f;   // owner r18 #9: s at most for the storeys of a roof <-> street stair trip (UNAPPROVED)
    uint64_t dangerFlees() const { return dangerFlees_; }
    // owner r16 #15 "Shoot to destroy": the squad walks within range of the parked car and fires at it (real rounds,
    // shot events: sound / tracers); after kCarRounds rounds hit it the car is set burning (igniteCar). Zombies within
    // threat range are fought first. A new player order cancels it.
    bool orderShootCar(const GameContext& ctx, SquadId squad, uint32_t vehicle, V3 carPos);
    std::function<bool(uint32_t)> igniteCar;
    static constexpr int kCarRounds = 8;
    uint64_t carsShotDown() const { return carsShot_; }
    int carRoundsFired(SquadId s) const;   // rounds at the ordered car so far (-1: no such order)   // r16 #14: top-up trips started by an order onto a supply point   // locks dropped because their zombie was reported killed   // trips toward zombies left inside an enclosed uncleared region
    uint64_t lockTracked() const { return lockTracked_; }   // ticks a long-range lock followed the exact zombie (GPU lock query)
    uint8_t threats(uint32_t i) const { return i < threats_.size() ? threats_[i] : 0; }   // visible zombies within threatRadius (debug overlay)

private:
    LogisticsSupply logisticsSupply_;
    uint64_t deadLockDrops_ = 0, topUps_ = 0, carsShot_ = 0, dangerFlees_ = 0;
    std::vector<V3> danger_;
    void fleeDanger(GameContext& ctx);
    void fleeGiants(GameContext& ctx);   // [GIANTS HOOK] giantFlee
    struct Commit { bool active = false; uint32_t gen = 0, serial = 0; int rewalks = 0; V3 to; };
    std::vector<Commit> commit_;          // per soldier slot (commitMove)
    uint64_t commitShots_ = 0;
    uint64_t giantDodges_ = 0, giantBackoffs_ = 0;
    std::vector<float> giantFleeT_;      // per soldier slot: s since the last giant flee (no thrash)
    struct ShootCar { bool active = false; uint32_t vehicle = 0, serial = 0; V3 pos; int rounds = 0; };
    std::vector<ShootCar> shootCar_;     // per squad slot
    std::vector<double> carShotT_;       // per soldier slot: last round at the car
    void shootCars(GameContext& ctx);
    std::vector<uint8_t> topUp_;
    std::vector<float> dryIdleT_, noReloadT_;
    float dryIdleMax_ = 0.f, noReloadMax_ = 0.f;
    uint64_t ammoFallbacks_ = 0;
    std::vector<float> dryT_;            // per soldier slot: s idle with no rounds at all (r16 #3: then he fetches himself)         // per squad slot: the last order was onto a supply point (r16 #14: top up to full)
    std::vector<uint8_t> deadDropped_;   // per soldier slot: lock ended by a kill report (next lock is no switch)
    struct Cell { uint32_t key, idx; };
    std::vector<Cell> hash_;          // separation: soldiers sorted by 2 m cell
    void squadOrders(GameContext& ctx, SupplyAccess& sup);
    void assignSlots(GameContext& ctx, Squad& s, V3 dest, float facing);
    void soldier(GameContext& ctx, SupplyAccess& sup, uint32_t i);
    bool findTarget(const GameContext& ctx, uint32_t i, float range, V3& out) const;
    // Clear firing line from a soldier standing at `feet` to the aim point `to` (muzzle 1.4 m, 0.5 m forward; a low
    // obstacle right in front is fired over: the same rule as Combat::fire).
    static bool shotClear(const NavGrid& nav, V3 feet, V3 to, float margin = 0.f);
    // Rooftop vantage cells: roof-edge cells of one roof island, scored by how much street they can shoot into
    // (sampled rays, 0..range). Cached per roof (island id + height + nav window origin).
    // pos = the inset standing spot (home), fire = the roof-edge cell he steps up to for a shot (firing posture)
    struct Vantage { V3 pos, fire; float score = 0.f; float sector[24] = {}; };
    struct RoofVantages { uint32_t island = 0; float y = 0.f, ox = 0.f, oz = 0.f; std::vector<Vantage> v; };
    std::vector<RoofVantages> roofs_;
    const RoofVantages* roofVantages(const GameContext& ctx, V3 p, float range);
    bool sniperReposition(GameContext& ctx, uint32_t i, float range);   // true: moving to a better vantage
public:
    uint64_t vantageMoves() const { return vantageMoves_; }
private:
    uint64_t vantageMoves_ = 0;
public:
    // One target candidate of a soldier (exact nearest-list zombie or coarse field sample), scored by scoreTarget().
    struct Cand {
        V3 pos, vel;
        float prone = 0.f, dist = 0.f, score = -1e9f, aimY = -1.f;
        int density = 0;             // other known zombies within 3 m (MG: dense groups first)
        bool exact = false, visible = false, hittable = false, blocked = false, onSoldier = false;
        uint32_t giant = 0;          // [GIANTS HOOK] a giant (id): scored above zombies unless one is within giantZombieOverride m
        int sac = -1;                // its sac aimed at (-1 the body)
        float giantTop = 0.f;        // m the aim may rise above pos (the body above the aim point): over cars / walls
    };
    // [GIANTS HOOK] (G3, GiantsCombat.cpp): extra CPU targets (giants) appended to a soldier's candidates (not exact:
    // field-like locks, Cand::giant = id); pos = the AIM POINT (sac for snipers / MGs, else the body), SoldierAI lowers
    // it by torsoAim. extraFollow re-associates such a lock each tick (true: pos = the aim point now, vel, sac; false:
    // the giant is gone / dead -> the lock drops).
    std::function<int(const GameContext&, uint32_t, float range, Cand* out, int maxOut)> extraTargets;
    std::function<bool(const GameContext&, uint32_t i, uint32_t giant, int& sac, float& top, V3& pos, V3& vel)> extraFollow;
    // [GIANTS HOOK] (C, GiantsCombat.cpp): a soldier on foot that must get away from a giant (attack wind-up splash,
    // standoff distance, engineers out of the aggro radius): true + a walkable point to run to. urgent = the wind-up.
    std::function<bool(const GameContext&, uint32_t i, V3& fleeTo, bool& urgent)> giantFlee;
    static constexpr float giantZombieOverride = 3.f;   // m: a zombie this close is fought before a giant
    // Move-to-while-firing (tower ladder walk, Humvee boarding): the soldier keeps walking to `target` and shoots on the
    // move; he stops only for a zombie within kCommitMelee m (self-defence), then walks on. Cleared by clearMove, a new
    // player order for his squad (order serial), arrival, or death. Call right after the walk was issued (Moving).
    void commitMove(const GameContext& ctx, SoldierId s, V3 target);
    void clearMove(SoldierId s);
    bool moveCommitted(uint32_t i) const { return i < commit_.size() && commit_[i].active; }
    static constexpr float kCommitMelee = 2.f;
    // owner r21 (UNAPPROVED): a dry squad member waits this long for the ammo runner, then fetches himself (was 6 s;
    // still 6 s while the runner is loaded and on his way back)
    static constexpr float kDryWait = 2.f;
    // owner r21 (UNAPPROVED): dry with no supply in reach: fall back toward the nearest friendly squad / supply point
    // within kFallbackRadius m, stopping kFallbackShort m short of it; with none, kFallbackStep m away from the threat
    static constexpr float kFallbackRadius = 160.f, kFallbackShort = 4.f, kFallbackStep = 15.f;
    uint64_t commitShots() const { return commitShots_; }   // ticks a committed walker was cleared to fire on the move
    uint64_t giantDodges() const { return giantDodges_; }
    uint64_t giantBackoffs() const { return giantBackoffs_; }
    // Clear firing line from a soldier standing at `feet` to a zombie standing at z: the aim height (torso, else the
    // head over a car roof; crawlers low), or < 0 when no line is clear (rounds would stop at static geometry).
    // giantTop > 0 (a giant): higher aim points up its body are tried too (over parked cars / walls), up to torso + giantTop.
    float aimFor(const NavGrid& nav, V3 feet, V3 z, float prone, float margin, float giantTop = 0.f) const;
    uint64_t sidesteps() const { return sidesteps_; }
    uint64_t recoveries() const { return recoveries_; }   // ticks a soldier spent stepping off an obstacle (14e)
    uint64_t edgeSteps() const { return edgeSteps_; }      // rooftop soldiers stepping up to the edge to fire
    uint64_t edgeReturns() const { return edgeReturns_; }  // ... and back to their inset spot
    // Roof island a soldier stands on (his cell, or the walkable cell of his level beside a rim cell); 0 = not a roof.
    static uint32_t roofOf(const GameContext& ctx, V3 p);
    // WS D (engineers on roofs): can a soldier on street island `fromIsland` reach the roof point p through the stair core
    // (hatch on p's roof level + a door onto fromIsland)?
    static bool roofAccess(const GameContext& ctx, V3 p, uint32_t fromIsland);
    // Owner round 15 (#4): moves between a roof and the street. Roof with an access (B3a building: roof hatch + door):
    // through the stair core (walk to the hatch, transit, out of the door; street -> roof the reverse); roof without
    // one: walk to the rim cell nearest the way and parachute down (Deploy::jumpFromRoof).
    uint64_t roofJumps() const { return roofJumps_; }
    uint64_t stairTrips() const { return stairTrips_; }
private:
    struct LevelMove { uint8_t mode = 0; V3 next, goal; float t = 0.f; };   // 1 to hatch / door, 2 in the stairs, 3 to the edge
    std::vector<LevelMove> level_;
    uint64_t roofJumps_ = 0, stairTrips_ = 0;
    bool levelTransit(GameContext& ctx, uint32_t i);        // in the stairs: true while it holds the soldier
    bool levelMove(GameContext& ctx, uint32_t i, int r);    // after followPath: plan / advance a move between levels
    uint64_t sidesteps_ = 0, edgeSteps_ = 0, edgeReturns_ = 0;
    uint64_t recoveries_ = 0;                // 14e getDown steps
    std::vector<float> edgeT_, edgeStepT_;   // per soldier: s away from home with nothing shootable / until the next search
    bool roofEdgeStep(GameContext& ctx, uint32_t i, const Cand* cands, int n, float range);
    // nearFirst: nearest radius first (formation slots / idle re-home: a squad holds the narrow strip it was ordered onto,
    // b5_roof_paths); else the best inset tier first (sniper vantage spots, landing: b1_sniper)
    V3 roofInset(const GameContext& ctx, V3 p, uint32_t isl, float maxR, bool nearFirst = false) const;   // nearest inset idle spot on that roof
    uint64_t lockTracked_ = 0;
    // Candidates of soldier i: its exact nearest list (every tick) + (withField) the nearest coarse-field samples out to
    // fieldRadius (snipers: their own isolated-target search); scored, best first in [0]. Returns the count.
    int gatherTargets(const GameContext& ctx, uint32_t i, float range, bool withField, Cand* out, int maxOut) const;
    void scoreTarget(const GameContext& ctx, uint32_t i, Cand& c, float range) const;
    bool blockedPath(const GameContext& ctx, V3 z, V3 soldier) const;   // a zombie that cannot walk at us (pressing on an obstacle)
    bool sidestep(GameContext& ctx, uint32_t i, const Cand* cands, int n);   // step to a clear firing line (true: moving)
    const SoldierContact* contactOf(const GameContext& ctx, uint32_t i) const;
    std::vector<int> contactIndex_;
    std::vector<uint8_t> threats_;
    std::vector<float> sidestepT_;   // s until soldier i may sidestep again
    uint64_t hunts_ = 0;  // soldier slot -> index into horde contacts (rebuilt per tick)
    // Pace of a move: run speed x (sprint when threatened and fresh), walk when tired / wounded / ordered to walk.
    float paceFor(GameContext& ctx, uint32_t i, bool forceRun, bool forceWalk, bool highStakes, bool& running) const;
    bool nearestSample(const GameContext& ctx, V3 p, float r, V3& out) const;
    void getDown(GameContext& ctx, uint32_t i);   // 14e: off a car roof / wall top in small steps (see SoldierAI.cpp)
    // Owner round 18 #8: a short hop over a low wall / fence (NavGrid vault link) on the path. Per soldier slot.
    struct Vault { SoldierId id; V3 from, to; float top = 0.f, t = 0.f, dur = 0.f; bool active = false, ticked = false; };
    std::vector<Vault> vault_;
    uint64_t vaults_ = 0, vaultPoseTicks_ = 0;
    bool vaultStep(GameContext& ctx, uint32_t i);   // advances an active vault: true while it holds the soldier
public:
    uint64_t vaults() const { return vaults_; }     // vaults started (tests)
    uint64_t vaultPoseTicks() const { return vaultPoseTicks_; }   // soldier ticks shown in the hop (crouch) pose
private:
    void startPath(GameContext& ctx, uint32_t i, V3 goal);
    int followPath(GameContext& ctx, uint32_t i, float speed);   // 0 moving, 1 arrived, 2 failed / gave up
    void steer(GameContext& ctx, uint32_t i, V3 desiredVel);
    void face(GameContext& ctx, uint32_t i, V3 at);
    void leave(GameContext& ctx, SupplyAccess& sup, uint32_t i);  // end of an interruption: resume or Idle
    void dropSupply(GameContext& ctx, SupplyAccess& sup, uint32_t i);
    void tryResupply(GameContext& ctx, SupplyAccess& sup, uint32_t i);
    // owner r21: a dry soldier in the fight with no supply in reach falls back (true: moving)
    bool dryFallback(GameContext& ctx, SupplyAccess& sup, uint32_t i, const V3* threat);
    // Ammo runner (multi-soldier squads): one member fetches ammo for the squad and hands it out; the rest hold.
    void ammoRunners(GameContext& ctx, SupplyAccess& sup);
};

} // namespace ttz::game
