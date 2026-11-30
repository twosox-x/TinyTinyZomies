#pragma once
// GAME_DESIGN 14f vehicles: the Humvee (owner-approved model 2026-11-28; transport only, desert tan, 6 aboard hidden).
//   Airdrop    : bought like a supply drop, parachutes down under 4 canopies (VehicleSim humveeAirdrop timeline), lands
//                with a suspension kick; the canopies collapse and dissolve (drawn by VehiclesGame.cpp).
//   Boarding   : a squad ordered to board walks to the doors; at its door a soldier opens it and climbs in (post
//                POST_INSIDE with building = kVehiclePost | vehicle: hidden, not a zombie target, ignored by SoldierAI /
//                BuildingPlay / Structures). Up to capacity (6: driver + one squad of 5). Unload: out at the doors.
//   Driving    : a move order for a squad that is aboard drives the vehicle (path on the soldier NavGrid, pure-pursuit
//                steering, VehicleSim suspension: squat / dive / roll / bounce). Fast: quick and loud; Quiet: slow, low
//                noise. A blocked footprint stops it (ramming in Fast mode: next increment).
//   Parked     : a stopped vehicle is a gameplay obstacle (zombies press against it, soldiers walk around).
// Values are UNAPPROVED defaults (VehicleConfig); CPU only (testable), App side in VehiclesGame.cpp.
#include "game/GameContext.h"
#include "game/GameEvents.h"
#include "game/HordeInterface.h"
#include "game/Soldiers.h"
#include "game/Walls.h"
#include "game/VehicleSim.h"

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ttz::game {

constexpr uint32_t kVehiclePost = kStructurePost | 0x40000000u;   // SoldierPool::building tag of a passenger (| vehicle)
inline bool vehiclePost(uint32_t b) { return b != ~0u && (b & kVehiclePost) == kVehiclePost; }

struct VehicleConfig {                 // UNAPPROVED (owner sets values later; balance.json "vehicles" once agreed)
    int price = 1500;
    float hp = 800.f;                  // R19 balance (A, UNAPPROVED): was 600
    float repairTime = 20.f;           // UNAPPROVED: engineer-seconds to repair a Humvee from 0 to full hp (EngineerAI)
    int capacity = 6;                  // owner: driver + one squad of up to 5
    float boardReach = 1.2f;           // m from the door entry point
    float doorTime = 0.5f;             // s a door takes to swing
    float boardStep = 0.6f;            // s between two soldiers climbing in through the same door
    float ramMinSpeed = 2.f;           // m/s: Fast mode rams parked cars above this (Quiet never rams, it stops)
    float ramDamageBase = 6.f, ramDamagePerV2 = 0.35f; // Humvee hp lost per ram: base + k v^2 (R19 soak: 10 m/s ~41 hp, was 126)
    float carDamageBase = 10.f, carDamagePerV2 = 0.6f; // parked car health (100) lost per ram: dented at speed, burns on a 2nd hit
    float ramKeepSpeed = 0.7f;         // fraction of speed kept through a ram
    float ramGrace = 1.5f;             // s: plough on through the car just rammed while it is pushed away
    float noiseFast = 1.4f, noiseFastRadius = 110.f;   // engine noise pulse (every noiseInterval s while moving)
    float noiseQuiet = 0.15f, noiseQuietRadius = 18.f;
    float noiseInterval = 0.6f;
    float arriveRadius = 3.0f;         // m: path end reached
    float lookAhead = 5.5f;            // m: pure-pursuit look-ahead
    // 2b: zombies on the Humvee, run-over
    float zombieDps = 0.5f;            // R19 balance (A, UNAPPROVED): hp/s per zombie pressing on it (800 hp: 20 zombies ~80 s)
    float shakeOffSpeed = 4.f;         // R19: above this (m/s) zombies on the hull do no damage and are knocked off
    float shakeOffInterval = 0.4f;
    // R20 gun Humvee (owner-approved preview; numbers are the preview's proposals, UNAPPROVED / tunable)
    int gunPrice = 2400;               // UNAPPROVED: buy card (E styles it)
    int gunCapacity = 2;               // crew: engineer driver + MG gunner, no passengers
    float turretRate = 2.2f;           // rad/s traverse (~125 deg/s)
    float turretOnTarget = 0.08f;      // rad: fires only within this of the target bearing
    float turretRange = 45.f;          // m
    float turretRpm = 500.f;           // rounds / min
    int burstMin = 6, burstMax = 8;    // rounds per burst
    float burstPause = 0.45f;          // s between bursts
    float turretSpread = 1.2f;         // deg cone
    float turretDamage = 1.2f;         // per round (MG round; a zombie has 1.0)
    float turretNoise = 1.3f, turretNoiseRadius = 90.f;
    // R21 (owner: "ENDLESS AMMO" -> a real ammo pool; UNAPPROVED proposals, config/balance.json "gunHumvee"): the turret
    // belt (magazine) + reserve, reloaded from the reserve like the MG soldiers; low ammo below lowAmmoFraction of the
    // full load (= the MG squads' 0.3); refilled parked within resupplyReach m of a container / crate (MG stock), one
    // collect every collectTime s (the soldiers' collect_ammo clip), up to the full load per collect, stock permitting.
    int turretMagazine = 200;          // UNAPPROVED: rounds per belt
    int turretReserve = 600;           // UNAPPROVED: rounds carried in the vehicle
    float turretReload = 4.f;          // UNAPPROVED: s per belt change (the MG's reloadTime)
    float turretLowAmmo = 0.3f;        // UNAPPROVED: = soldiers.mg.lowAmmoFraction
    float turretResupplyReach = 7.f;   // UNAPPROVED: m from the supply point's centre (the Humvee parked beside it)
    float turretCollectTime = 3.2f;    // UNAPPROVED: s per collect (= SoldierAI collectTime, the collect_ammo clip)
    float driverRepairBelow = 0.7f;    // hp fraction: the engineer driver gets out to repair a parked gun Humvee
    float driverRepairSafe = 12.f;     // m: only with no zombie this close
    float bailDamage = 0.3f;           // health fraction the crew loses bailing out of a wreck
    float runOverSpeed = 3.0f;         // m/s: Fast mode kills zombies in front of the bumper above this
    float runOverDamage = 10.f;        // per ray (a normal zombie has 1.0: always a kill)
    float runOverReach = 1.1f;         // m ahead of the bumper (+ the distance driven in two ticks)
    float runOverSlow = 0.97f;         // speed kept per zombie run over
    float propDamage = 2.f;            // R18: Humvee hp per street prop knocked down (lamp, bin, hydrant, bench, sign)
    float propKeepSpeed = 0.85f;
    float runOverHp = 1.0f;            // R18: Humvee hp lost per zombie run over (a little)
    float runOverFling = 1.f;          // R18: silent push behind each run-over body (flung forward / up); 0 = off
    float pileRadius = 2.2f, pileStrength = 5.f;   // R18 #2: corpse piles ahead of the bumper are pushed out of the path
    float pileInterval = 0.12f;
    // 2c: the driver steps out to dismantle a car in front (engineer repair: session C, EngineerAI r17)
    float driverClearTime = 14.f;      // s for the driver alone (an engineer squad: EngineerConfig.carTime engineer-s)
    float clearReach = 1.6f;           // m from his work spot
};

struct VehicleSeatDef { V3 pos; int door = 0; };
struct VehicleDoorDef { V3 hinge, entry; float openAngle = 1.3f; int side = 1; bool jammed = false, missing = false; };
struct VehicleDef {                    // from MilitaryLibrary vehicles.json (App side) or the built-in Humvee defaults
    float length = 4.6f, width = 2.2f, height = 1.85f, wheelBase = 3.3f, track = 1.8f, wheelRadius = 0.45f;
    std::vector<VehicleDoorDef> doors;  // FL, FR, RL, RR
    std::vector<V3> chuteRig;           // 4 canopy confluence / rig points (vehicle space)
    static VehicleDef humvee();         // built-in metadata matching tools/vehicle_lab/humvee_model.js
};

enum class VehiclePhase : uint8_t { Airdrop = 0, Ready = 1, Wreck = 2 };

struct GameVehicle {
    int id = 0;
    VehiclePhase phase = VehiclePhase::Airdrop;
    V3 pos;                            // sim origin (midway between the axles, ground)
    float yaw = 0.f;                   // heading (sin yaw, cos yaw) = vehicle +Z
    float hp = 800.f;
    DriveMode mode = DriveMode::Fast;
    VehicleSim sim;
    // airdrop
    V3 dropAt;
    float dropT = 0.f;
    AirdropState drop;
    // crew
    std::vector<SoldierId> crew;       // aboard (hidden)
    struct Boarder { SoldierId s; int door = 0; float atDoor = -1.f; uint32_t serial = 0; float idleT = 0.f; };   // idleT unused since commitMove   // serial: squad order serial at the board order
    std::vector<Boarder> boarding;     // walking to a door / climbing in
    struct Leaver { SoldierId s; int door = 0; float t = 0.f; };
    std::vector<Leaver> leaving;       // stepping out (staggered)
    SquadId squad;                     // the squad that drives it (first to board)
    // doors (FL, FR, RL, RR): 0 closed .. open; animation clock since the last toggle
    std::array<bool, 4> doorOpen{};
    std::array<float, 4> doorSince{{9.f, 9.f, 9.f, 9.f}};
    // driving
    std::vector<V3> path;
    size_t pathI = 0;
    uint32_t pathReq = 0;
    V3 goal;
    bool driving = false, blocked = false;
    float blockedFor = 0.f, noiseT = 0.f, parkedFor = 0.f;
    uint32_t obstacle = ~0u;           // gameplay obstacle while parked (App hook)
    V3 stampPos; float stampYaw = 0.f; // the stamped (parked) box: its nav cells are the vehicle itself, never "blocked"
    float stampGhost = 0.f;            // s the removed stamp may still be in the nav grid (patched within ~1 s)
    float maxHp = 800.f;
    int damageState() const { return hp <= 0.f ? 2 : hp < 0.5f * maxHp ? 1 : 0; }
    // render interpolation (30 Hz ticks, drawn every frame): pose at the previous and the current tick
    struct Pose { V3 pos; float yaw = 0, heave = 0, pitch = 0, roll = 0; float wheelY[4] = {}, spin[4] = {}, steer[4] = {}; };
    Pose prev, cur;
    uint32_t lastRamCar = ~0u;
    float sinceRam = 99.f;
    uint32_t rams = 0;
    // 2b: zombies pressing on it (latest contacts of its capsules), audio state (cues on changes)
    int attackers = 0;
    float attackCue = 0.f;
    std::array<bool, 4> doorWas{};
    size_t crewWas = 0;
    uint32_t runOvers = 0;
    float sinceKnock = 99.f; V3 knockAt;   // R18: the prop just knocked (its cells are patched on the next city update)
    float shakeT = 0.f;                // s since the last shake-off push
    float flingT = 0.f;                // s since the last run-over fling (rate limit)
    float pileT = 0.f;                 // s since the last corpse-pile push
    // 2c: the parked car that stopped it (~0u none) and the driver out clearing it
    uint32_t blockCar = ~0u;
    bool straight = false;             // TEST HOOK driveStraight: no re-plan when blocked (it just stops)
    float reverseT = 0.f;              // s left of a reverse manoeuvre (blocked nose-in: back out, nose swings to the route)
    int reverses = 0;                  // reverse manoeuvres of the current drive order (max 8)
    V3 revFrom;                        // where the last reverse started (progress check)
    int noProgress = 0;                // reverses that did not move it (wedged front and back)
    float turnT = 0.f;                 // R19 #10: s left of the reverse leg of a 3-point turn (target far behind the nose)
    float backT = 0.f;                 // R19 #10: s left of reversing straight to a goal close behind
    uint8_t kind = 0;                  // 0 humvee, 1 gun humvee [GUN HUMVEE ASSETS]
    // R20 gun Humvee: turret (relative to the body), gun elevation (negative = up), recoil, firing state, roles
    float turretYaw = 0.f, gunPitch = 0.f, recoil = 0.f;
    float fireT = 0.f, burstCool = 0.f;   // s to the next round / s of pause before the next burst
    int burstLeft = 0;
    uint32_t rounds = 0, turretKills = 0;
    double lastShotT = -1e9;           // game time of the last turret round (HUD: firing)
    // R21 turret ammo (VehicleConfig turretMagazine / turretReserve; mag < 0: not loaded yet -> full at the first tick)
    int mag = -1, reserve = 0;
    float reloadT = 0.f;               // s left of a belt change (0: not reloading)
    float collectT = 0.f;              // s parked at a supply point towards the next collect
    bool resupplying = false;          // drawing rounds from a supply point now (HUD)
    int ammoState = 0;                 // 0 fine, 1 low, 2 out (both empty: the turret stops)
    float clickT = 0.f;                // s to the next empty click (on target, dry)
    uint32_t firedSinceSet = 0;        // TEST HOOK: rounds since the last `setvehicleammo`
    bool hasTarget = false, exactTarget = false, onTarget = false;
    V3 target, lockPos; bool lockActive = false;
    SoldierId driver, gunner;          // gun Humvee roles (also in crew)
    struct Repairer { SoldierId s; V3 spot; int phase = 0; float t = 0.f; };   // the engineer driver out repairing
    std::vector<Repairer> repairing;
    float repairWait = 0.f;
    std::array<float, 4> dmgBy{};      // hp lost by cause: zombies, collisions (cars / props), run-overs, other
    float stuckT = 0.f; V3 stuckFrom;  // soak: s driving without 0.5 m of progress (8 s = a stuck event)
    float squeezeT = 0.f;              // s of the last-resort escape: partial footprint overlap allowed (never into a building)
    struct Clearer { SoldierId s; uint32_t car = ~0u; V3 spot; float work = 0.f, cue = 0.f; int phase = 0; /* 0 out, 1 walk, 2 work, 3 back */ };
    std::vector<Clearer> clearing;
};

class Vehicles {
public:
    // ---- App hooks (VehiclesGame.cpp; null in CPU tests)
    // move-to-while-firing (SoldierAI::commitMove / clearMove, wired by GameWorld): the walk is kept through fights
    std::function<void(SoldierId, V3)> commitMove;
    std::function<void(SoldierId)> clearMove;
    std::function<uint32_t(const GameVehicle&)> addObstacle;   // stamp the parked footprint (returns an obstacle id)
    // [GIANTS HOOK] the turret's giant target: the nearest live giant within range of `from` (true: aim = its body point)
    std::function<bool(V3 from, float range, V3& aim)> giantAim;
    std::function<void(uint32_t)> removeObstacle;
    std::function<bool(float x, float z, float r)> blockedAt;   // parked car / prop / building under a point (drop spot)
    std::function<uint32_t(float x, float z)> carAt;             // parked city car whose box covers (x, z) (~0u none)
    std::function<bool(uint32_t car, float dx, float dz, float speed, float damage, V3 from)> ramCar;   // push + damage it
    std::function<void(const GameVehicle&)> exploded;            // FX: blast, car chain, sound (App)
    std::function<uint32_t(float x, float z, float r)> propAt;   // R18 #1: knockable street prop there (~0u none)
    std::function<bool(uint32_t prop, float dx, float dz, float speed)> knockProp;   // falls over, cells cleared (next update)
    std::function<int(uint32_t prop)> propMaterial;             // CityProps::PropMaterial (0 metal, 1 plastic, 2 wood, ...)
    std::function<void(V3 at, float radius, float strength, float lethality)> fling;   // R18: silent horde push (bodies / corpses / parts flung; no FX, no sound, cars unaffected)
    std::function<bool(uint32_t car, Obb& box)> carBox;          // 2c: ground box of a parked car (false: gone)
    std::function<void(uint32_t car)> removeCar;                 // 2c: dismantled (the engineers' removal: fuel yield too)
    void damage(GameContext& ctx, GameVehicle& v, float hp, const char* why);   // collisions, zombies; 0 -> explodes

    VehicleConfig cfg;
    VehicleDef def = VehicleDef::humvee();

    bool canDrop(const GameContext& ctx, V3 p, const char** why) const;
    int airdrop(GameContext& ctx, V3 p, float yaw, uint8_t kind = 0);   // the caller charged it; returns the vehicle id
    // R20: crew for a gun Humvee bought from the card (App hook: spawns an MG gunner + an engineer as one hybrid squad)
    std::function<SquadId(V3 at, std::vector<SoldierId>& out)> spawnGunCrew;
    int capacityOf(const GameVehicle& v) const { return v.kind == 1 ? cfg.gunCapacity : cfg.capacity; }
    bool turretMuzzle(const GameVehicle& v, V3& pos, V3& dir) const;   // world muzzle point / barrel direction (CPU)
    bool board(GameContext& ctx, SquadId squad, int vehicle, std::string& msg);
    bool unload(GameContext& ctx, int vehicle, std::string& msg);                                   // everyone out
    bool unload(GameContext& ctx, int vehicle, const std::vector<SoldierId>& who, std::string& msg); // only these (empty: all)
    bool drive(GameContext& ctx, int vehicle, V3 goal);
    void setMode(int vehicle, DriveMode m);
    // 2c (GAME_DESIGN 14f "the driver can step out to disassemble cars in front"): the driver gets out at his door,
    // dismantles the parked car that blocks the Humvee (or the nearest one ahead within 6 m) and climbs back in.
    bool clearCar(GameContext& ctx, int vehicle, std::string& msg);
    uint32_t carAhead(const GameContext& ctx, const GameVehicle& v) const;   // the car to clear (~0u none)
    // GameWorld: a Move for squads that are aboard drives their vehicle instead (true: consumed)
    bool handleMove(GameContext& ctx, const std::vector<SquadId>& squads, V3 goal);
    int vehicleOf(SquadId squad) const;                         // vehicle the squad rides / boards (-1 none)
    int at(float x, float z, float r) const;                    // vehicle whose footprint is within r of (x, z)
    int aboard(int vehicle) const;                              // soldiers inside
    bool inside(uint32_t soldier) const;

    void preAi(GameContext& ctx);                               // before SoldierAI: passengers pinned, boarders walking
    // before Combat::tick (after Structures::preCombat filled the capsules): body capsules (zombies collide with the
    // Humvee and the horde reports attackers on it) and, in Fast mode at speed, run-over rays ahead of the bumper
    void preCombat(const GameContext& ctx, std::vector<HordeSoldier>& capsules, std::vector<HitRequest>& hits) const;
    static constexpr uint32_t kCapsuleIndex = 0xFFFEu;   // HordeSoldier::packedId low half (| capsule << 16); never a soldier
    static constexpr uint32_t kRunOverIndex = 0xFFFDu;   // HitRequest::shooterPacked low half (| vehicle << 16)
    static constexpr int kCapsules = 3;
    void tick(GameContext& ctx);                                // airdrop, boarding, driving, unloading, noise

    GameVehicle* get(int id);
    const std::vector<GameVehicle>& all() const { return list_; }
    std::vector<NoiseEvent>& noise() { return noise_; }
    struct Notice { std::string text; bool bad = false; V3 pos; };
    void takeNotices(std::vector<Notice>& out) { out.insert(out.end(), notices_.begin(), notices_.end()); notices_.clear(); }
    struct Stats { uint32_t dropped = 0, landed = 0, boarded = 0, unloaded = 0, drives = 0, arrived = 0, blocked = 0, rams = 0, destroyed = 0, crewKilled = 0, awayUnloads = 0, runOvers = 0, runOverRays = 0, zombieHits = 0, clearOrders = 0, carsCleared = 0, reboarded = 0, reverses = 0, squeezes = 0, propsKnocked = 0, pilePushes = 0, threePoint = 0, backups = 0, shakeOffs = 0, stuckEvents = 0, gaveUp = 0, turretRounds = 0, turretBursts = 0, turretKills = 0, turretTracers = 0, turretReloads = 0, turretResupplies = 0, turretResupplied = 0, driverRepairs = 0, bailOuts = 0, recrews = 0, boardRewalks = 0; double driven = 0, ramDamage = 0, zombieDamage = 0; };
    const Stats& stats() const { return stats_; }
    // R21: turret rounds for the renderer (tracer + muzzle flash, like the MG soldiers' FxKind::Shot): muzzle, direction
    // after spread, estimated stop distance (the target along the ray, else the range). Drained by drawVehicles; capped.
    struct TurretShotFx { int vehicle = 0; V3 origin, dir; float dist = 0.f; };
    void takeTurretFx(std::vector<TurretShotFx>& out) { out.insert(out.end(), turretFx_.begin(), turretFx_.end()); turretFx_.clear(); }
    int turretFull() const { return std::max(1, cfg.turretMagazine + cfg.turretReserve); }
    // 0 fine, 1 low (belt + reserve below turretLowAmmo of the full load, as squads), 2 out (belt + reserve empty)
    int turretAmmoState(const GameVehicle& v) const;
    V3 doorWorld(const GameVehicle& v, int door) const;        // entry point of a door in the world
    V3 toWorld(const GameVehicle& v, V3 local) const;

    // Vehicle navigation (owner: road-preferring paths): a 1 m grid over the NavGrid window; a cell is free when a disc of
    // the vehicle's half width is open street level (no buildings, walls, parked cars, roofs, steps). A* cost grows near
    // obstacles, so routes keep to the middle of roads. Built on demand when the NavGrid changed (lazy, ~ms).
    // self: the vehicle that plans (its own parked stamp, inflated by the clearance, counts as free street: B's soak found
    // "No route" on a 2nd drive from a tight parking spot)
    bool planPath(const GameContext& ctx, V3 from, V3 to, std::vector<V3>& out, bool fast = false, const GameVehicle* self = nullptr);   // fast: through parked cars
    bool driveStraight(GameContext& ctx, int vehicle, V3 goal);   // TEST HOOK: straight line, no planner (ram tests)
    bool randomGoal(const GameContext& ctx, const GameVehicle& self, float radius, uint32_t& rng, V3& out);   // TEST HOOK (soak): a reachable street point
private:
    struct VNav { int w = 0, h = 0; float ox = 0, oz = 0, cell = 1.f; double builtAt = -1e9; std::vector<uint8_t> free, near, car; };
    VNav vnav_;
    void buildVNav(const GameContext& ctx);
    float groundAt(const GameContext& ctx, const GameVehicle& v, float x, float z) const;
    bool footprintFree(const GameContext& ctx, const GameVehicle& v, V3 p, float yaw, V3* blockedAt = nullptr) const { return footprintHits(ctx, v, p, yaw, blockedAt, true) == 0; }
    int footprintHits(const GameContext& ctx, const GameVehicle& v, V3 p, float yaw, V3* blockedAt = nullptr, bool firstOnly = false) const;   // blocked samples (of 12)
    void walkTo(GameContext& ctx, uint32_t i, V3 goal);
    void stepOut(GameContext& ctx, GameVehicle& v, uint32_t i, int door);
    void park(GameVehicle& v, bool on);
    void turretTick(GameContext& ctx, GameVehicle& v);          // R20: target, traverse, bursts (VehiclesTurret.cpp)
    void driverJobs(GameContext& ctx, GameVehicle& v);          // R20: the engineer driver gets out to repair
    void bailOut(GameContext& ctx, GameVehicle& v);             // R20: the gun Humvee crew survives its wreck
    std::vector<HitRequest> turretHits_;                        // rounds of this tick (preCombat appends them)
    std::vector<TurretShotFx> turretFx_;                        // R21: rounds waiting for the renderer (tracers)
    void turretAmmo(GameContext& ctx, GameVehicle& v);          // R21: reload, resupply, ammo state / squad flags
    void notice(const std::string& t, bool bad, V3 p) { notices_.push_back({t, bad, p}); }
    std::vector<GameVehicle> list_;
    std::vector<NoiseEvent> noise_;
    std::vector<Notice> notices_;
    Stats stats_;
};

} // namespace ttz::game
