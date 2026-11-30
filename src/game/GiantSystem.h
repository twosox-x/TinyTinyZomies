#pragma once
// Giant irradiated zombies, Session B core (docs/GIANTS_APPROVED.md on sessionE/giants). SHARED API of the three B agents:
//   G1 core   GiantSystem.cpp (registry, tick order, movement / steering, pose + footfall output for D), GiantNav.{h,cpp}
//             (per-tier coarse-grid pathfinding on the baked city), GiantScript.cpp (verbs / metrics "giant ..." "giants ...")
//   G2 world  GiantsWorld.cpp   giantsWorldTick (horde plough, car shove + 15 % car explosions), giantsWorldVerb / Metric
//   G3 combat GiantsCombat.cpp  giantsCombatTick (targeting, attacks, splash + knockback, sacs, death / fall / core burst),
//                               giantDamage, giantsCombatVerb / Metric;  GiantsSpawn.cpp giantsSpawnTick (director)
// D's contract (src/game/Giants.h, from sessionD/giants): GiantSystem fills fx().poses every tick from the entities
// (G1 does this after all hooks ran) and the hooks push GiantFxEvents into fx().events (G1 pushes Footfall; G3 pushes
// Stomp / Drip / SacBurst / Roar / Hit / DeathFall / CoreBurst). D's GiantFx::tick consumes them.
//
// Tick order (GiantSystem::tick, once per 30 Hz game tick, after vehicles, before Combat::tick):
//   1 giantsSpawnTick     (G3) may call spawn()
//   2 giantsCombatTick    (G3) picks target / hasTarget, switches state Walk <-> Attack, Dying, Dead; sets clip / clipT for
//                              Attack / Death (G1 sets them for Walk / Idle)
//   0 nav cache           (G1) GiantNav::beginTick (decoded tiles in, LRU eviction), the sim window + every giant's
//                              surroundings / path kept resident, giants spawned on decoding tiles placed when resident
//   3 movement            (G1) state Walk: path to `target` (hasTarget) else `goal` (hasGoal); smooth yaw, stuck repath;
//                              searches run on the GiantNav worker (a giant waits, or keeps its current path, until its
//                              search is done; goals beyond kPlanHorizon are planned in legs);
//                              never into a building footprint; stops `stopDist` m short of the target
//   4 giantsWorldTick     (G2) shove zombies / cars with the final positions of this tick
//   5 poses               (G1) fx().poses refilled; Dead giants are removed kDeadLinger s after they died
// All numbers are UNAPPROVED proposals (config/balance.json "giants").
#include "game/Giants.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ttz { struct AppState; }

namespace ttz::game {

struct GameContext;
class GameWorld;
class GiantNav;
struct ScriptLine;

// Per tier (index = (int)tier - 1). Defaults = docs/GIANTS_APPROVED.md; overridden by balance.json "giants"
// {"hulk": {...}, "behemoth": {...}, "colossus": {...}} with the same field names.
struct GiantTierSpec {
    const char* name;
    float h;            // m, standing height
    float hp;           // zombie units (walker 1, rifle round 0.6)
    float speed;        // m/s walking
    float cycle;        // s, walk cycle (Footfall timing)
    float attackTime;   // s, attack clip length
    float impactFrac;   // attack impact at this fraction of attackTime
    float splash;       // m, attack splash radius (full damage at the centre, half at the edge)
    float unitDmg, structDmg;
    float footprint;    // m, radius of the ground footprint (nav clearance, penetration test, shove radius)
    float reach;        // m, attack reach from the centre (G3 starts the attack within it; G1 stops this short)
    int sacs;
    float sacBurstR, sacUnitDmg, sacStructDmg;
    float fallR;        // m, fall crush radius (0: no fall damage, Hulk)
    float fallUnitDmg, fallStructDmg;
    float coreR, coreUnitDmg, coreStructDmg;   // Colossus core burst (0 for the others)
};
const GiantTierSpec& giantSpec(GiantTier t);
void loadGiantSpecs(const std::string& balancePath);   // GiantSystem::init calls it

struct GiantSac {
    V3 local;           // body-local (x right, y up, z forward), metres
    float r = 0.3f;
    bool burst = false;
};

struct GiantEntity {
    uint32_t id = 0;
    GiantTier tier = GiantTier::Hulk;
    V3 pos;                          // root on the ground (world)
    float yaw = 0.f;                 // facing (sin yaw, cos yaw)
    V3 vel;                          // m/s (horizontal), this tick's movement
    float hp = 0.f, hpMax = 0.f;
    enum class State : uint8_t { Walk, Attack, Stunned, Dying, Dead } state = State::Walk;
    float stateTime = 0.f;           // s in the current state (G1 advances it; whoever changes state resets it: setState)
    // destinations: G1 walks to `target` while hasTarget (G3 sets it: noise / unit), else to `goal` while hasGoal
    // (`giant goto`, director entry points); arrival clears hasGoal (target stays: G3 owns it)
    V3 goal; bool hasGoal = false;
    V3 target; bool hasTarget = false;
    float stopDist = -1.f;           // m short of the target G1 stops (< 0: spec().reach * 0.8)
    std::vector<GiantSac> sacs;
    // pose for D: G1 drives Walk / Idle (clipT = walk phase in s, clipSpeed matched to ground speed); G3 sets
    // clip / clipT for Attack and Death (G1 then just advances clipT by dt)
    GiantClip clip = GiantClip::Idle;
    float clipT = 0.f, clipSpeed = 1.f;
    uint32_t combatFlags = 0;        // free for G3 (e.g. impact done this attack, core burst done)
    float combatTimer = 0.f;         // free for G3
    // ---- G1 navigation state (read-only for others)
    std::vector<V3> path;            // smoothed waypoints to the current destination
    uint32_t pathNext = 0;
    V3 pathDest; bool pathValid = false, pathFailed = false, pathPartial = false;   // partial: a kPlanHorizon leg of a farther goal
    V3 planTo; bool planPending = false, planPartial = false;   // the search queued on the nav worker (GiantNav::plan)
    float repathIn = 0.f, stuckFor = 0.f, maxStuck = 0.f, progressBest = 1e9f, progressT = 0.f;
    float yawRate = 0.f, maxYawRate = 0.f;   // rad/s (actual), max seen
    float pen = 0.f, maxPen = 0.f;   // m, current / max footprint penetration into building cells
    uint32_t repaths = 0, unsticks = 0;
    bool placed = true;              // false: spawned while its nav tiles were decoding (not drawn / moving until placed)
    float walkPhase = 0.f;           // 0..1 within the walk cycle (footfalls)

    const GiantTierSpec& spec() const { return giantSpec(tier); }
    float footprintRadius() const { return spec().footprint; }
    float height() const { return spec().h; }
    bool alive() const { return state != State::Dying && state != State::Dead; }
    void setState(State s) { if (state != s) { state = s; stateTime = 0.f; } }
};

// THE gate for every consumer (targeting, damage, rounds, splash, car kicks, horde repulsors, poses, HUD, counts): a giant
// spawned while its nav tiles were decoding is not placed yet and must not interact with anything until it is.
inline bool giantActive(const GiantEntity& g) { return g.placed && g.alive(); }

class GiantSystem {
public:
    GiantSystem();
    ~GiantSystem();
    void init(GameWorld& world, AppState& app, const std::string& balancePath);
    uint32_t spawn(GiantTier tier, V3 pos, float yaw);   // pos.y ignored (ground); returns the id (0: refused)
    void tick(GameContext& ctx, float dt);
    std::vector<GiantEntity>& giants() { return giants_; }
    const std::vector<GiantEntity>& giants() const { return giants_; }
    GiantEntity* get(uint32_t id);
    const GiantEntity* get(uint32_t id) const;
    bool setGoal(uint32_t id, V3 goal);   // walk there (clears nothing else); false: unknown id
    GiantFx& fx() { return fx_; }
    const GiantFx& fx() const { return fx_; }
    GiantNav& nav() { return *nav_; }
    // set by init (hooks reach the rest of the game through these: world->vehicles(), app->vehicles, app->sim ...)
    GameWorld* world = nullptr;
    AppState* app = nullptr;
    static constexpr float kPlanHorizon = 300.f;   // m: farther goals are planned in legs (bounded plan cost)
    static constexpr float kDeadLinger = 30.f;   // s a Dead giant stays (corpse) before it is removed
    struct Stats { uint64_t spawned = 0, removed = 0, repaths = 0, pathFails = 0, unsticks = 0; float maxPen = 0.f;
                   double tickMs = 0, maxTickMs = 0, maxSpawnMs = 0, maxNavTickMs = 0; uint64_t navTicks = 0, navSlowTicks = 0, fortStops = 0;
                   double maxCacheMs = 0, maxPlaceMs = 0, maxMoveMs = 0, maxPenMs = 0, maxSepMs = 0; };   // per-phase maxima (one giant for move / pen)   // CPU ms of GiantSystem::tick (hooks included) / spawn() / G1's nav + steering share of a tick
    const Stats& stats() const { return stats_; }

private:
    void move(GiantEntity& g, float dt);
    void tickBody(GameContext& ctx, float dt);
    uint32_t spawnBody(GiantTier tier, V3 pos, float yaw);
    void fillPoses();
    void separate(float dt);
    void placePending();
    float fortGap(V3 p) const;
    GameContext* ctx_ = nullptr;   // this tick's (tick only)
    int planBudget_ = 1;   // plans computed this tick
    std::vector<GiantEntity> giants_;
    GiantFx fx_;
    std::unique_ptr<GiantNav> nav_;
    uint32_t nextId_ = 1;
    Stats stats_;
};

// ---- hooks (G1 ships empty stubs in the owner's file; the owner replaces the body) ----------------------------------
void giantsWorldTick(GameContext& ctx, GiantSystem& gs, float dt);    // G2 GiantsWorld.cpp
void giantsCombatTick(GameContext& ctx, GiantSystem& gs, float dt);   // G3 GiantsCombat.cpp
void giantsSpawnTick(GameContext& ctx, GiantSystem& gs, float dt);    // G3 GiantsSpawn.cpp
// Damage a giant (rounds, blasts): returns true when the damage was applied; *sacHit = a sac was hit / burst. G3.
bool giantDamage(GameContext& ctx, GiantSystem& gs, uint32_t id, float dmg, V3 hitPos, bool* sacHit);
// Script verbs / metrics of G2 / G3 (GiantScript.cpp calls them after its own; true = handled, err = usage error).
// Same signatures as the other *Verb / *Metric functions of GameScript.cpp.
// [G3 -> G2] a giant's attack / fall / core burst hits car `car` (CityVehicles index): kicked along dir (m/s, capped like a
// walking kick), kick damage, and the same 15 % explosion roll once per car per contact (Hulk never). GiantsWorld.cpp.
void giantHitCar(GameContext& ctx, GiantSystem& gs, const GiantEntity& g, uint32_t car, V3 dir, float speed);
bool giantsWorldVerb(GameWorld& w, const ScriptLine& L, std::string& err);    // G2
bool giantsWorldMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
bool giantsCombatVerb(GameWorld& w, const ScriptLine& L, std::string& err);   // G3 (GiantsCombat.cpp; spawn verbs too)
bool giantsCombatMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);

// ---- HUD data (Session E, UiGiants.h giants.list): one row per giant ----------------------------------------------
struct GiantHudRow {
    uint32_t id = 0;
    int tier = 1;
    const char* name = "";
    V3 head;                          // world, top of the head (bar anchor)
    float hp = 0.f, hpMax = 0.f;
    int sacs = 0, sacsMax = 0;        // intact / total
    bool alive = false, dying = false;
};
void giantsHudList(const GiantSystem& gs, std::vector<GiantHudRow>& out);

} // namespace ttz::game
