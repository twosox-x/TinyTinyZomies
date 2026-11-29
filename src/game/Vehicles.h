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
#include "game/Soldiers.h"
#include "game/VehicleSim.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ttz::game {

constexpr uint32_t kVehiclePost = kStructurePost | 0x40000000u;   // SoldierPool::building tag of a passenger (| vehicle)
inline bool vehiclePost(uint32_t b) { return b != ~0u && (b & kVehiclePost) == kVehiclePost; }

struct VehicleConfig {                 // UNAPPROVED (owner sets values later; balance.json "vehicles" once agreed)
    int price = 1500;
    float hp = 600.f;
    float repairTime = 20.f;           // UNAPPROVED: engineer-seconds to repair a Humvee from 0 to full hp (EngineerAI)
    int capacity = 6;                  // owner: driver + one squad of up to 5
    float boardReach = 1.2f;           // m from the door entry point
    float doorTime = 0.5f;             // s a door takes to swing
    float boardStep = 0.6f;            // s between two soldiers climbing in through the same door
    float ramMinSpeed = 2.f;           // m/s: Fast mode rams parked cars above this (Quiet never rams, it stops)
    float ramDamageBase = 6.f, ramDamagePerV2 = 1.2f;  // Humvee hp lost per ram: base + k v^2 (impact energy)
    float carDamageBase = 10.f, carDamagePerV2 = 0.6f; // parked car health (100) lost per ram: dented at speed, burns on a 2nd hit
    float ramKeepSpeed = 0.7f;         // fraction of speed kept through a ram
    float ramGrace = 1.5f;             // s: plough on through the car just rammed while it is pushed away
    float noiseFast = 1.4f, noiseFastRadius = 110.f;   // engine noise pulse (every noiseInterval s while moving)
    float noiseQuiet = 0.15f, noiseQuietRadius = 18.f;
    float noiseInterval = 0.6f;
    float arriveRadius = 3.0f;         // m: path end reached
    float lookAhead = 5.5f;            // m: pure-pursuit look-ahead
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
    float hp = 600.f;
    DriveMode mode = DriveMode::Fast;
    VehicleSim sim;
    // airdrop
    V3 dropAt;
    float dropT = 0.f;
    AirdropState drop;
    // crew
    std::vector<SoldierId> crew;       // aboard (hidden)
    struct Boarder { SoldierId s; int door = 0; float atDoor = -1.f; };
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
    float maxHp = 600.f;
    int damageState() const { return hp <= 0.f ? 2 : hp < 0.5f * maxHp ? 1 : 0; }
    // render interpolation (30 Hz ticks, drawn every frame): pose at the previous and the current tick
    struct Pose { V3 pos; float yaw = 0, heave = 0, pitch = 0, roll = 0; float wheelY[4] = {}, spin[4] = {}, steer[4] = {}; };
    Pose prev, cur;
    uint32_t lastRamCar = ~0u;
    float sinceRam = 99.f;
    uint32_t rams = 0;
};

class Vehicles {
public:
    // ---- App hooks (VehiclesGame.cpp; null in CPU tests)
    std::function<uint32_t(const GameVehicle&)> addObstacle;   // stamp the parked footprint (returns an obstacle id)
    std::function<void(uint32_t)> removeObstacle;
    std::function<bool(float x, float z, float r)> blockedAt;   // parked car / prop / building under a point (drop spot)
    std::function<uint32_t(float x, float z)> carAt;             // parked city car whose box covers (x, z) (~0u none)
    std::function<bool(uint32_t car, float dx, float dz, float speed, float damage, V3 from)> ramCar;   // push + damage it
    std::function<void(const GameVehicle&)> exploded;            // FX: blast, car chain, sound (App)
    void damage(GameContext& ctx, GameVehicle& v, float hp, const char* why);   // collisions, zombies; 0 -> explodes

    VehicleConfig cfg;
    VehicleDef def = VehicleDef::humvee();

    bool canDrop(const GameContext& ctx, V3 p, const char** why) const;
    int airdrop(GameContext& ctx, V3 p, float yaw);            // the caller charged it; returns the vehicle id
    bool board(GameContext& ctx, SquadId squad, int vehicle, std::string& msg);
    bool unload(GameContext& ctx, int vehicle, std::string& msg);                                   // everyone out
    bool unload(GameContext& ctx, int vehicle, const std::vector<SoldierId>& who, std::string& msg); // only these (empty: all)
    bool drive(GameContext& ctx, int vehicle, V3 goal);
    void setMode(int vehicle, DriveMode m);
    // GameWorld: a Move for squads that are aboard drives their vehicle instead (true: consumed)
    bool handleMove(GameContext& ctx, const std::vector<SquadId>& squads, V3 goal);
    int vehicleOf(SquadId squad) const;                         // vehicle the squad rides / boards (-1 none)
    int at(float x, float z, float r) const;                    // vehicle whose footprint is within r of (x, z)
    int aboard(int vehicle) const;                              // soldiers inside
    bool inside(uint32_t soldier) const;

    void preAi(GameContext& ctx);                               // before SoldierAI: passengers pinned, boarders walking
    void tick(GameContext& ctx);                                // airdrop, boarding, driving, unloading, noise

    GameVehicle* get(int id);
    const std::vector<GameVehicle>& all() const { return list_; }
    std::vector<NoiseEvent>& noise() { return noise_; }
    struct Notice { std::string text; bool bad = false; V3 pos; };
    void takeNotices(std::vector<Notice>& out) { out.insert(out.end(), notices_.begin(), notices_.end()); notices_.clear(); }
    struct Stats { uint32_t dropped = 0, landed = 0, boarded = 0, unloaded = 0, drives = 0, arrived = 0, blocked = 0, rams = 0, destroyed = 0, crewKilled = 0, awayUnloads = 0; double driven = 0, ramDamage = 0; };
    const Stats& stats() const { return stats_; }
    V3 doorWorld(const GameVehicle& v, int door) const;        // entry point of a door in the world
    V3 toWorld(const GameVehicle& v, V3 local) const;

    // Vehicle navigation (owner: road-preferring paths): a 1 m grid over the NavGrid window; a cell is free when a disc of
    // the vehicle's half width is open street level (no buildings, walls, parked cars, roofs, steps). A* cost grows near
    // obstacles, so routes keep to the middle of roads. Built on demand when the NavGrid changed (lazy, ~ms).
    bool planPath(const GameContext& ctx, V3 from, V3 to, std::vector<V3>& out, bool fast = false);   // fast: through parked cars
    bool driveStraight(GameContext& ctx, int vehicle, V3 goal);   // TEST HOOK: straight line, no planner (ram tests)
private:
    struct VNav { int w = 0, h = 0; float ox = 0, oz = 0, cell = 1.f; double builtAt = -1e9; std::vector<uint8_t> free, near, car; };
    VNav vnav_;
    void buildVNav(const GameContext& ctx);
    float groundAt(const GameContext& ctx, const GameVehicle& v, float x, float z) const;
    bool footprintFree(const GameContext& ctx, const GameVehicle& v, V3 p, float yaw, V3* blockedAt = nullptr) const;
    void walkTo(GameContext& ctx, uint32_t i, V3 goal);
    void stepOut(GameContext& ctx, GameVehicle& v, uint32_t i, int door);
    void park(GameVehicle& v, bool on);
    void notice(const std::string& t, bool bad, V3 p) { notices_.push_back({t, bad, p}); }
    std::vector<GameVehicle> list_;
    std::vector<NoiseEvent> noise_;
    std::vector<Notice> notices_;
    Stats stats_;
};

} // namespace ttz::game
