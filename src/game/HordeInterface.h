#pragma once
// What the gameplay layer needs from the GPU horde, as plain data with explicit latency.
//
// Two implementations:
//   HordeBridge (HordeBridge.h, WS-A): the real one. Uploads soldiers / hits / attractors once per game tick, records
//     compute passes around CrowdSim::step, and harvests results through an async readback ring (2-3 frames late,
//     never a synchronous wait during gameplay; GAME_DESIGN 12).
//   FakeHorde (tests, WS-C/WS-D): CPU zombies as points; same interface, zero latency or a configurable one.
// Gameplay code (SoldierAI, Combat, Economy) only ever sees this interface, so WS-C/WS-D can be built and tested
// before WS-A lands.
//
// Identity: GPU agents are re-sorted by cell every step, so there is no stable zombie index on the CPU. The CPU never
// names a zombie. It aims at a *point* (from the coarse zombie field) and the GPU resolves which zombie a round
// actually hits (first capsule along the ray). Kill credit comes back as KillEvents (see GameEvents.h for dedupe).
#include "game/GameEvents.h"

#include <cstdint>
#include <vector>

namespace ttz::game {

// Soldier as the horde sees it (uploaded each game tick, <= kMaxGpuSoldiers).
struct HordeSoldier {
    V3 pos;                  // feet
    float radius = 0.35f;    // capsule (zombies collide with it: sim_solve treats it as infinite mass)
    float height = 1.75f;
    uint32_t packedId = 0;   // Handle::packed()
    float attraction = 1.f;  // attractor strength (0: invisible to the horde, e.g. while under canopy)
    // Long-range lock tracking (owner feedback 2026-11-28): the point the soldier's target lock aims at (a coarse field
    // sample beyond the exact list); the horde returns the exact live zombie nearest to it (SoldierContact::lock*).
    bool hasLock = false;
    V3 lockPos;
};
constexpr uint32_t kMaxGpuSoldiers = 2048;   // stress target is 1000 (GAME_DESIGN 14b); not a gameplay limit
constexpr uint32_t kMaxHitsPerTick = 4096;
constexpr uint32_t kMaxKillsPerFrame = 1024;  // overflow is counted (killsOverflowed), never lost for rewards

// Ray-cast round. Resolved on the GPU against the agents in the cells along the ray (cell lists of the last step),
// stopped by static geometry (sim static height grid, includes vehicles). Damage goes through sim_predict's existing
// health / blood / dismember / death path (GAME_DESIGN 14b).
struct HitRequest {
    V3 origin, dir;
    float maxDist = 50.f;
    float damage = 0.6f;
    uint32_t shooterPacked = 0;
    uint32_t flags = 0;      // bit 0: headshot (kill + sever head if this ray hits), bit 1: suppressed (less blood spray)
};

// Coarse zombie occupancy for target acquisition: the sim window split into tiles of kFieldTileCells x kFieldTileCells
// sim cells (6 m at 0.75 m). Per tile: live walker count and up to kFieldSamples sample positions.
constexpr uint32_t kFieldTileCells = 8, kFieldSamples = 4;
struct ZombieFieldTile {
    uint32_t count = 0;
    uint32_t samples = 0;    // valid entries in pos (<= kFieldSamples)
    V3 pos[kFieldSamples];
};
struct ZombieField {
    uint64_t frame = 0;      // frame the GPU produced it (latency = current frame - frame)
    float originX = 0, originZ = 0, tileSize = 6.f;
    uint32_t tilesX = 0, tilesZ = 0;
    std::vector<ZombieFieldTile> tiles;   // tilesX * tilesZ, row = z
    const ZombieFieldTile* at(float x, float z) const {
        int i = (int)((x - originX) / tileSize), j = (int)((z - originZ) / tileSize);
        if (i < 0 || j < 0 || i >= (int)tilesX || j >= (int)tilesZ) return nullptr;
        return &tiles[(size_t)j * tilesX + (size_t)i];
    }
};

// Zombies pressing on a soldier (per uploaded soldier, same order as the last uploadSoldiers()).
struct SoldierContact {
    uint32_t packedId = 0;
    uint16_t attackers = 0;   // live walkers / climbers within ThreatConfig.attackReach of the capsule
    uint16_t nearby = 0;      // within 8 m (threat response)
    uint16_t bites = 0;       // R20: runner bites (attack clock past RUNNER_BITE_T within reach) since the last contacts pass
    float nearestDist = 1e9f;
    // Exact nearest live zombies within the threat radius (HordeBridge::setThreatRadius), any height, nearest first,
    // positions / velocities of the frame the contact was produced (targeting: aim at real zombies, lead by velocity).
    static constexpr uint32_t kNear = 4;
    uint8_t nNear = 0;
    V3 nearPos[kNear];
    V3 nearVel[kNear];
    float nearProne[kNear] = {0, 0, 0, 0};   // 0 upright .. 1 crawling / flat (aim low)
    // the exact live zombie nearest to the uploaded HordeSoldier::lockPos (within kLockReach m), same frame as nearPos
    static constexpr float kLockReach = 2.0f;
    bool lockFound = false;
    V3 lockQuery;             // the lock point it answers
    V3 lockPos, lockVel;
    float lockProne = 0.f;
};

// R19 #2: a living soldier zombie (a risen soldier) as the GPU last reported it (HordeBridge readback, 2-3 frames
// late). The CPU draws it with the dead soldier's model (GameRender); its gameplay stays on the GPU like any zombie.
struct TrackedZombie {
    V3 pos, vel;
    float heading = 0.f, phase = 0.f, prone = 0.f, blocked = 0.f, timer = 0.f, health = 0.f;
    uint32_t state = 0, severed = 0, lookX = 0, lookY = 0;
    int infantry = 0;        // MilitaryLibrary::infantry index of the soldier he was
};
constexpr uint32_t kMaxTrackedZombies = 128;
// R19 #2 follow-up: a soldier zombie's corpse (drawn as the dead soldier, the zombie renderer skips it)
struct TrackedCorpse {
    V3 pos;
    float yaw = 0.f, decay = 0.f;   // decay 0 .. 1 (R18 #15 decomposition)
    uint32_t lookY = 0, severed = 0;
    int infantry = 0;
};
constexpr uint32_t kMaxTrackedCorpses = 512;   // beyond it a soldier zombie corpse is not drawn
// look bits of a soldier zombie (common.glsl isSoldierZombie): tie = 3, infantry index in skin | shoe bit 0 << 3
inline bool lookIsSoldierZombie(uint32_t lookY) { return ((lookY >> 25) & 3u) == 3u; }
inline int lookInfantry(uint32_t lookY) { return (int)(((lookY >> 10) & 7u) | (((lookY >> 30) & 1u) << 3)); }

// R20 runner zombie as the GPU last reported it (HordeBridge readback of game_field, 2-3 frames late; capped list).
// Gameplay stays on the GPU; the CPU uses the list for the shriek trigger (RunnerSystem), the HUD alert and tests.
struct TrackedRunner {
    V3 pos, vel;
    float heading = 0.f, timer = 0.f, prone = 0.f, phase = 0.f, health = 0.f;
    uint32_t state = 0, lookX = 0, lookY = 0, alert = 0, variant = 0;
    bool aware() const { return alert >= 15u; }              // pursuing an attractor this step (sim_predict)
    bool attacking() const { return state == 0u && timer > 0.f; }   // attack clock running (common.glsl)
    uint64_t key() const { return ((uint64_t)lookX << 32) | lookY; }   // stable identity (look bits)
};
constexpr uint32_t kMaxTrackedRunners = 512;
// look bits of a runner (common.glsl isRunner / runnerLook): hat == 7, skin variant 0..3 in bits 10..11
inline bool lookIsRunner(uint32_t lookY) { return ((lookY >> 27) & 7u) == 7u; }
inline uint32_t runnerLookY(uint32_t lookY, uint32_t variant) {
    return (lookY & ~(0x3FFu | (7u << 10) | (3u << 25) | (7u << 27))) | ((variant & 3u) << 10) | (7u << 27);
}

// Horde attractor (zombies' flow field source): soldiers, noise. Bounded list (kMaxAttractors; HordeBridge keeps the
// strongest). Zombies whose path distance to it is within awareness x strength steer towards it; zombies beyond the
// reach of every attractor get no flow and wander. radius: footprint seeded around pos (0.75..8 m).
// awareness 0: the bridge default (ZombieThreatConfig.awarenessRadius via HordeBridge::setAwarenessRadius).
struct Attractor { V3 pos; float strength = 1.f, radius = 2.f, awareness = 0.f; };
constexpr uint32_t kMaxAttractors = 256;

class HordeInterface {
public:
    virtual ~HordeInterface() = default;
    // ---- inputs, once per game tick (applied by the next simulation step) ---------------------------------------
    virtual void uploadSoldiers(const std::vector<HordeSoldier>& soldiers) = 0;
    virtual void queueHits(const std::vector<HitRequest>& hits) = 0;
    virtual void setAttractors(const std::vector<Attractor>& attractors) = 0;
    virtual void requestExplosion(V3 pos, float scale) = 0;   // existing CrowdSim path (grenades later; vehicles today)
    // One zombie walker near pos (existing spawn path, one request per sim step): appearance from the look bits,
    // start health `health` (1.0 = a normal zombie). Dead soldiers rising (GAME_DESIGN 14c). False: not supported.
    virtual bool spawnZombie(V3 pos, float yaw, float health, uint32_t lookX, uint32_t lookY) { (void)pos; (void)yaw; (void)health; (void)lookX; (void)lookY; return false; }
    // ---- outputs, newest harvested data (never blocks) ------------------------------------------------------------
    virtual const std::vector<TrackedZombie>* soldierZombies() const { return nullptr; }   // R19 #2 (null: not supported)
    virtual uint32_t soldierZombiesLag() const { return 0; }
    virtual const std::vector<TrackedCorpse>* soldierZombieCorpses() const { return nullptr; }
    virtual const std::vector<TrackedRunner>* runners() const { return nullptr; }   // R20 (null: not supported)
    virtual uint32_t runnersLive() const { return 0; }   // living runners in the window (uncapped count of the same frame)   // frames since the GPU produced soldierZombies()
    virtual const ZombieField& field() const = 0;
    virtual const std::vector<SoldierContact>& contacts() const = 0;
    virtual uint64_t contactsFrame() const { return 0; }   // GPU frame of contacts() (R20: runner bites applied once per frame)
    // Kill events harvested since the last call, already deduplicated by seq.
    virtual void takeKills(std::vector<KillEvent>& out) = 0;
    virtual uint64_t killsOverflowed() const = 0;   // total kills the ring could not hold (rewarded anonymously)
    // Is this point inside the simulated region? (B1: the moving window; outside it zombies are parked.)
    virtual bool simulated(float x, float z) const = 0;
};

} // namespace ttz::game
