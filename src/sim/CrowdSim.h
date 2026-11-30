#pragma once
// GPU-resident hybrid crowd simulation: individual agents + uniform grid (counting sort)
// + density field + shared navigation field + position-based contacts with vertical support
// + persistent corpse height field. All state lives on the GPU; the CPU only records commands,
// pushes small uniform blocks (spawn requests, explosions, goals) and reads statistics back
// asynchronously a few frames late.
#include "gpu/GpuContext.h"
#include "sim/GpuTypes.h"
#include "sim/Sandbox.h"
#include "sim/SimParams.h"

#include <array>
#include <utility>
#include <vector>

namespace ttz {

struct SimStats {
    uint32_t live = 0, corpses = 0, deaths = 0, climbing = 0, airborne = 0, elevated = 0, reactivated = 0;
    uint32_t corpseOverflow = 0;
    uint32_t corpsesFree = 0;  // R18 #15: corpse slots on the free list (corpses - corpsesFree = stored bodies)
    uint32_t particlesAlive = 0, gibsSpawned = 0, limbsSevered = 0, tornApart = 0;
    uint32_t fallSplats = 0;   // zombies killed by a roof-edge fall (gore counter 6, sim_predict)
    uint32_t fallLandings = 0; // edge fallers that survived the landing and walk on (gore counter 7, sim_finalize)
    uint32_t parked = 0, parkDropped = 0;   // moving window: agents waiting outside it / despawned (parked list full)
    float maxStackHeight = 0.f;
    uint64_t frameOfData = 0;
};

class CrowdSim {
public:
    // Share of soldier zombie corpses drawn as the dead soldier (HordeBridge sets it from the tracked-corpse budget; the
    // rest are drawn by the zombie renderer with their zombie corpse look; common.glsl szCorpseKept). 1: all of them.
    float szCorpseKeep = 1.f;
    bool init(GpuContext& gpu, const SimParams& p, const Sandbox& sb);
    void shutdown();
    void reset(const Sandbox& sb);          // clears agents, corpses, nav; re-uploads static geometry

    void requestSpawn(const Rect& r, uint32_t count);
    size_t pendingSpawnCount() const { return pendingSpawns_.size(); }   // R16 #13 BuildingHorde: spawn queue backpressure
    static constexpr int kSpawnRequestsPerStep = 4;   // spawn requests consumed per sim step
    // spawn on one surface level (a roof at height levelY): cells of other heights in the rect are skipped
    void requestSpawnLevel(const Rect& r, uint32_t count, float levelY);
    // spawn AIRBORNE at height airY over street cells of the rect (R16 #13: zombies out of the windows): the agents start
    // in the roof-edge fall state (ST_FALL, FALL_EDGE_TIMER) with a small outward velocity along yawOut (rad, (sin, cos)),
    // so the existing edge-fall rules decide: a lethal landing splats (fallSplats), a survivable one walks on (fallLandings)
    void requestSpawnAir(const Rect& r, uint32_t count, float airY, float yawOut);
    // spawn with a fixed appearance (showcase / validation) or as settling corpses (benchmarks / tests)
    void requestSpawnLook(const Rect& r, uint32_t count, uint32_t lookX, uint32_t lookY, bool asCorpse = false);
    void requestSpawnCorpses(const Rect& r, uint32_t count);
    // One walker with a fixed appearance, random facing and a start health (1.0 = normal zombie) near (x, z) within
    // `radius` (never inside static geometry). Game: dead soldiers rising as tougher zombies (GAME_DESIGN 14c).
    void requestSpawnZombie(float x, float z, float radius, uint32_t lookX, uint32_t lookY, float health, float levelY = -1.f);
    // R19 #2 soldier zombies (agents with the common.glsl isSoldierZombie look): body-round damage x armour unless a crit,
    // helmet deflects headshots, speed x speedMul. Passed to sim_predict in forcedLook (unused outside spawn / relocate).
    void setSoldierZombie(float armour, float critChance, float helmetDeflect, float speedMul) {
        szParams_[0] = armour; szParams_[1] = critChance; szParams_[2] = helmetDeflect; szParams_[3] = speedMul;
    }
    // R20 runner zombies (common.glsl isRunner): share of generated spawn looks that become runners (0 = none; the
    // game sets balance.json "runner"), sprint speed m/s, hearing multiplier (x the walker's awareness reach), attack reach m
    void setRunner(float share, float sprint, float hearingMul, float reach) {
        runnerP_[0] = share; runnerP_[1] = sprint; runnerP_[2] = hearingMul; runnerP_[3] = reach;
    }
    // Giants (G2, src/game/GiantsWorld.cpp): up to kMaxGiantDiscs moving discs {x, z, radius, base y, height}; sim_solve
    // pushes every agent inside one (between base - 1 and base + height) out to its rim (radially, infinite mass).
    // n = 0 clears them (the default: the showcase never has any).
    void setGiantDiscs(const float (*discs)[5], int n) {
        for (int g = 0; g < kMaxGiantDiscs; ++g) for (int k = 0; k < 5; ++k) giantD_[g][k] = g < n ? discs[g][k] : 0.f;
    }
    // One agent per point {x, z, jitter radius, 0} (ambient population, CityAmbient): each point is tried, then up to 7
    // positions within the jitter radius, never inside static geometry. Uploaded now (synchronous: init / window moves).
    void requestSpawnPoints(const std::vector<Vec4>& pts);
    // scale: blast radius / strength / effect size multiplier (vehicles: 1-2.2). Every accepted explosion is also
    // appended to explosionLog() (consumers such as CityVehicles take it once per frame).
    void requestExplosion(float x, float y, float z, float scale = 1.f);
    // Flames + smoke only (a burning vehicle, footprint `size` m): uses explosion slots left free in the next step.
    void requestFire(float x, float y, float z, float size);
    // A silent push (Humvee run-over / corpse piles, R18): the blast physics only (bodies and resting parts thrown,
    // corpses inside 0.7 r woken and flung, light damage), no debris / sparks / scorch decal / fireball, not logged
    // (parked cars do not react). Uses free blast slots after the real explosions.
    void requestPush(float x, float y, float z, float radius, float strength, float lethality, float upBias = 0.8f);
    struct ExplosionEvent { float x, y, z, scale; };
    std::vector<ExplosionEvent> takeExplosionLog() { std::vector<ExplosionEvent> v; v.swap(explosionLog_); return v; }
    // Rows [z0, z0 + rows) of the static height grid (gridW floats per row), recorded into cmd (dynamic obstacles).
    void uploadStaticRows(SDL_GPUCommandBuffer* cmd, uint32_t z0, uint32_t rows, const float* data);
    // Several row runs (z0, rows) of a whole gridW x gridH height array in one copy pass through a persistent,
    // cycled transfer buffer (no per-frame allocations). Returns the bytes uploaded.
    uint32_t uploadStaticRowRuns(SDL_GPUCommandBuffer* cmd, const std::vector<std::pair<uint32_t, uint32_t>>& runs, const float* grid);
    void setGoals(const std::vector<float>& xz);
    const std::vector<float>& goals() const { return goals_; }

    // Records one fixed simulation step into cmd.
    void step(SDL_GPUCommandBuffer* cmd);
    // Records draw-argument generation (after the last step of a frame).
    void writeDrawArgs(SDL_GPUCommandBuffer* cmd, uint32_t zombieIndexCount);

    // Async statistics readback (never blocks).
    void recordStatsReadback(SDL_GPUCommandBuffer* cmd);
    void onFrameSubmitted(SDL_GPUFence* fence);   // takes ownership of the fence
    const SimStats& stats() const { return stats_; }
    // Another GPU buffer to download in the same async readback (e.g. character render counters).
    void setExtraReadback(SDL_GPUBuffer* buf, uint32_t bytes) { extraBuf_ = buf; extraBytes_ = bytes; extra_.assign(bytes / 4, 0); }
    const std::vector<uint32_t>& extraReadback() const { return extra_; }

    // ---- frame fences (CrowdSim owns the per-frame fence; other async consumers release slots by frame number) ----
    uint64_t submittedFrames() const { return submitted_; }       // frames handed to onFrameSubmitted so far
    uint64_t recordingFrame() const { return submitted_ + 1; }    // id of the frame being recorded now
    uint64_t lastCompletedFrame() const { return completed_; }    // every frame <= this one has finished on the GPU
    void pollFences();                                            // non-blocking; also done by recordStatsReadback

    // ---- gameplay coupling (src/game/HordeBridge; docs/GAMEPLAY_ARCHITECTURE.md 3.3). Inactive (flags 0) by default.
    void setGameInputs(uint32_t flags, float awarenessGate) { gameFlags_ = flags; gameGate_ = awarenessGate; }
    uint32_t gameFlags() const { return gameFlags_; }
    // cellStart / cellCount / agents() describe the same sorted order from the end of a step until the next
    // step's scatter, unless the window moved or the sim was reset since (then cellGridValid() is false).
    bool cellGridValid() const { return gridValid_; }
    SDL_GPUBuffer* cellStart() const { return cellStart_; }
    SDL_GPUBuffer* cellCount() const { return cellCount_; }
    // gameIO: kill ring (uint header[kGameKillHeader] + GpuKillRecord[kGameKillCap]) at word 0, then from word
    // kGameKillWords uint[4 * cap] of queued bullet damage per agent (damage 1/65536, flags | count << 4, shooter, dir)
    SDL_GPUBuffer* gameIO() const { return gameIO_; }
    // gameSolid: GpuSoldier[kGameMaxSoldiers] at word 0, then from word kGameSoldierWords uint[2 * cells] of
    // soldier index + 1 per cell (two layers)
    SDL_GPUBuffer* gameSolid() const { return gameSolid_; }
    SDL_GPUBuffer* navSeed() const { return navSeed_; }             // uint[cells]: float bits of the source distance
    SimUniforms uniforms() const { return baseUniforms(); }         // world / grid / params of the next step
    // Fill `count` uints of buf at word offset `offset` with value (recorded into cmd).
    void fillBuffer(SDL_GPUCommandBuffer* cmd, SDL_GPUBuffer* buf, uint32_t offset, uint32_t count, uint32_t value);

    SimParams& params() { return p_; }
    double simTime() const { return simTime_; }
    uint64_t stepIndex() const { return stepIndex_; }

    // Buffers for rendering / tests
    SDL_GPUBuffer* agents() const { return agentsA_; }
    SDL_GPUBuffer* corpses() const { return corpses_; }
    SDL_GPUBuffer* indirect() const { return indirect_; }
    SDL_GPUBuffer* counters() const { return counters_; }
    SDL_GPUBuffer* density() const { return density_; }
    SDL_GPUBuffer* navDist() const { return navDist_[0]; }
    SDL_GPUBuffer* navDir() const { return navDir_; }
    SDL_GPUBuffer* corpseHeight() const { return corpseH_; }
    SDL_GPUBuffer* staticHeight() const { return staticH_; }
    uint32_t numCells() const { return (uint32_t)(p_.gridW * p_.gridH); }
    // gore (see shaders/include/gore.glsl)
    SDL_GPUBuffer* particles() const { return particles_; }
    SDL_GPUBuffer* particleList() const { return particleList_; }
    SDL_GPUBuffer* gibs() const { return gibs_; }
    SDL_GPUBuffer* goreCounters() const { return gore_; }
    SDL_GPUBuffer* decals() const { return decals_; }
    uint32_t gibCapacity() const { return (uint32_t)p_.gibCapacity; }
    uint32_t decalW() const { return (uint32_t)p_.gridW * kDecalScale; }
    uint32_t decalH() const { return (uint32_t)p_.gridH * kDecalScale; }
    void clearGore();                       // remove all blood, parts, particles and scorch marks

    // Moving simulation window (city): moves the grid by (dx, dz) cells, recorded into cmd before the next step().
    // Persistent grid fields (corpse heights, navigation distance, density, flow, blood / wall blood / scorch decals)
    // are shifted on the GPU, newly exposed strips cleared; `staticHeights` (gridW x gridH, the new window) is
    // uploaded; corpses re-splat their height into the exposed strips. Live agents leaving the window are parked
    // (frozen, not drawn) in a GPU list and rejoin unchanged when the window covers them again.
    void relocate(SDL_GPUCommandBuffer* cmd, int dx, int dz, const std::vector<float>& staticHeights);
    float originX() const { return sandbox_.originX; }
    float originZ() const { return sandbox_.originZ; }
    SDL_GPUBuffer* parkedAgents() const { return park_[parkIn_]; }
    SDL_GPUBuffer* parkCounts() const { return parkCnt_; }   // uint[0], [1]: list counts (parkedList() selects), [2]: dropped
    uint32_t parkedList() const { return (uint32_t)parkIn_; }

    struct Timing { double cpuRecordMs = 0; };

private:
    SimUniforms baseUniforms() const;
    float szParams_[4] = {1.f, 0.f, 0.f, 1.f};   // setSoldierZombie
    float runnerP_[4] = {0.f, 4.8f, 1.8f, 0.9f};
    float giantD_[kMaxGiantDiscs][5] = {};       // setGiantDiscs  // setRunner (share 0: no runners outside the game)
    bool createPipelines();

    GpuContext* gpu_ = nullptr;
    SimParams p_;
    Sandbox sandbox_;

    SDL_GPUComputePipeline *pSpawn_ = nullptr, *pCorpseBlast_ = nullptr, *pCommitAppend_ = nullptr, *pClear_ = nullptr,
                           *pPredict_ = nullptr, *pScanLocal_ = nullptr, *pScanBlocks_ = nullptr, *pScanAdd_ = nullptr,
                           *pScatter_ = nullptr, *pCommitSort_ = nullptr, *pSolve_ = nullptr, *pFinalize_ = nullptr,
                           *pDensity_ = nullptr, *pNavRelax_ = nullptr, *pNavDir_ = nullptr, *pDrawArgs_ = nullptr,
                           *pGore_ = nullptr, *pShift_ = nullptr, *pRelocate_ = nullptr, *pFill_ = nullptr;

    SDL_GPUBuffer *agentsA_ = nullptr, *agentsB_ = nullptr, *posP_ = nullptr, *posQ_ = nullptr, *prevS_ = nullptr,
                  *contactAux_ = nullptr, *cellLocal_ = nullptr, *cellCount_ = nullptr, *cellStart_ = nullptr,
                  *blockSums_ = nullptr, *density_ = nullptr, *staticH_ = nullptr, *corpseH_ = nullptr,
                  *navDist_[2] = {nullptr, nullptr}, *navDir_ = nullptr, *corpses_ = nullptr, *counters_ = nullptr,
                  *indirect_ = nullptr, *particles_ = nullptr, *particleList_ = nullptr, *gibs_ = nullptr, *gore_ = nullptr,
                  *decals_ = nullptr, *park_[2] = {nullptr, nullptr}, *parkCnt_ = nullptr, *shiftScratch_ = nullptr,
                  *gameIO_ = nullptr, *gameSolid_ = nullptr, *navSeed_ = nullptr;
    uint32_t gameFlags_ = 0;
    float gameGate_ = 0.f;
    bool gridValid_ = false;
    SDL_GPUTransferBuffer* staticTB_ = nullptr;   // dynamic obstacle rows (uploadStaticRowRuns)
    int parkIn_ = 0;
    uint32_t parkCapacity_ = 0;
    void shiftField(SDL_GPUCommandBuffer* cmd, SDL_GPUBuffer* buf, uint32_t w, uint32_t h, uint32_t words, uint32_t layers, int sx,
                    int sz, uint32_t fill);

    std::vector<float> goals_;
    struct SpawnRequest { Rect rect; uint32_t count; uint32_t lookX = 0, lookY = 0; bool forced = false, corpse = false;
                          bool points = false; uint32_t ptOffset = 0;
                          float health = 0.f;      // > 0: start health of a single forced-look walker (keeps its facing)
                          float levelY = -1.f;     // >= 0: spawn only on cells of this surface height (roofs)
                          float airY = -1.f, airYaw = 0.f; };   // >= 0: start airborne at this height (window spawns)
    SDL_GPUBuffer* spawnPts_ = nullptr;
    uint32_t spawnPtsHead_ = 0;
    std::vector<SpawnRequest> pendingSpawns_;   // one request is consumed per step
    std::vector<std::array<float, 4>> pendingExplosions_;
    std::vector<std::array<float, 4>> pendingFires_;
    std::vector<std::array<float, 7>> pendingPushes_;
    std::vector<ExplosionEvent> explosionLog_;
    double simTime_ = 0.0;
    uint64_t stepIndex_ = 0;
    uint32_t spawnSeed_ = 1;

    struct Readback { SDL_GPUTransferBuffer* tb = nullptr; uint64_t submitId = 0; bool recorded = false; uint64_t frame = 0; };
    std::array<Readback, 3> rb_{};
    struct FrameFence { SDL_GPUFence* fence = nullptr; uint64_t id = 0; };
    std::array<FrameFence, 8> fences_{};   // oldest first
    uint32_t nFences_ = 0;
    uint64_t submitted_ = 0, completed_ = 0;
    int rbRecordSlot_ = -1;
    uint64_t frameCounter_ = 0;
    SimStats stats_;
    SDL_GPUBuffer* extraBuf_ = nullptr;
    uint32_t extraBytes_ = 0;
    std::vector<uint32_t> extra_;
};

} // namespace ttz
