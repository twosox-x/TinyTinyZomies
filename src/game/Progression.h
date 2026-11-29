#pragma once
// Owner R16 #10 / #15: the progression director and siren cars (values UNAPPROVED, config "progression").
//
// Director: starts at the player's first shot (day 1). Every night start (18:00, App time of day) a wave of roaming
// hordes forms spawnDistance m from the noise hot spot, each hordeBase x growthPerNight^nights zombies (+5 %/night,
// compounding), 1 + nights / nightsPerExtraHorde hordes. Hordes live off screen as aggregates (position + count) and
// creep toward the hot spot (driftSpeedDay / Night m/s); one that reaches the simulated window materializes there as
// real agents (within the live budget maxDirectorLive and the GPU capacity; the remainder waits at the edge) with a
// brief pull toward the hot spot. Hot spot = peak of a decaying heat map of every NoiseEvent the player's side made
// (shots, construction, drops; heatCell m cells, half-life heatHalfLife s). At night zombies run faster
// (SimParams::baseSpeed x nightSpeedMul), notice from farther (awareness x nightAwarenessMul) and hit harder
// (threat.damagePerSecond x nightDamageMul).
//
// Siren cars: CityVehicles::isSiren cars (sirenFraction of police / ambulances) within sirenRange of the play area
// get a crowd of sirenCrowd zombies (one crowd every sirenInterval s, at most sirenMaxCrowds alive) and keep a
// persistent attractor (sirenAwareness m) while the siren runs; blowing the car up stops both.
//
// Deployment pressure (GAME_DESIGN 2a): every group of deployed soldiers draws extra zombies, more the more soldiers
// stand together (pressureRateFor: linear for a few, smoothly capped), spawned on a ring off the group and pulled in.
//
// Active only for the density-populated game (--count not given) or after the script verb `director on`, so the
// exact-count test scenarios are unchanged.
#include "game/Config.h"
#include "game/GameEvents.h"
#include "game/HordeInterface.h"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ttz {
struct AppState;
}

namespace ttz::game {

class HordeBridge;
struct GameContext;

struct RoamingHorde { float x = 0, z = 0; int count = 0; bool arrived = false; };

struct ProgressionStats {
    bool started = false, night = false;
    int day = 0, nights = 0;
    int hordeSize = 0, hordesPerNight = 0;
    uint64_t wavePopulation = 0;      // hordeSize x hordesPerNight of the current night count
    uint64_t pending = 0;             // zombies in off-screen hordes (aggregate)
    uint64_t materialized = 0;        // director zombies spawned as agents (cumulative)
    uint32_t hordesSpawned = 0, hordesArrived = 0;
    float hotX = 0, hotZ = 0, heatMax = 0;
    float speedMul = 1, awarenessMul = 1, damageMul = 1;
    uint32_t sirenCars = 0, sirenCrowds = 0, sirenAttractors = 0;
    uint64_t sirenSpawned = 0;
    uint64_t pressureSpawned = 0;     // GAME_DESIGN 2a: zombies drawn by deployed soldiers (cumulative)
    float pressureRate = 0;           // zombies / min, all groups, now
    uint32_t pressureGroups = 0;      // squads drawing pressure now
};

class Progression {
public:
    void reset(const ProgressionConfig& c, bool enabled);
    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }
    // Once per game tick, after every system queued its events (shots / noise of this tick).
    void tick(AppState& app, GameContext& ctx, const TickEvents& ev, HordeBridge& horde, BalanceConfig& cfg);
    const ProgressionStats& stats() const { return st_; }
    const std::vector<RoamingHorde>& hordes() const { return hordes_; }
    // test hooks (scripts)
    void forceStart(double time) { if (!st_.started) { st_.started = true; startTime_ = time; } }
    void forceNight() { forceNight_ = true; }
    void setNights(int n) { st_.nights = n < 0 ? 0 : n; }
    void setSpawnDistance(float m) { spawnDist_ = m; }
    void addHeat(float x, float z, float amount, double time);
    float heatAt(float x, float z, double time) const;
    // pure: horde size / hordes per night after n nights (documented numbers, unit tests)
    static int hordeSizeFor(const ProgressionConfig& c, int nights);
    static int hordesFor(const ProgressionConfig& c, int nights);
    // GAME_DESIGN 2a: zombies / min drawn by a group of n soldiers (smooth, capped at pressureMaxPerMin)
    static float pressureRateFor(const ProgressionConfig& c, float soldiers);

private:
    void startNight(AppState& app, double time);
    void updateHotSpot(double time);
    void sirens(AppState& app, GameContext& ctx, HordeBridge& horde, std::vector<Attractor>& attr);
    void pressure(AppState& app, GameContext& ctx, HordeBridge& horde, std::vector<Attractor>& attr);
    std::vector<float> pressureAcc_;   // per squad slot: zombies owed (fractional)
    double lastPressure_ = -1e9;
    ProgressionConfig c_;
    ProgressionStats st_;
    bool enabled_ = false, prevNight_ = false, forceNight_ = false, baseCaptured_ = false;
    double startTime_ = 0, lastMaterialize_ = -1e9, hotUpdated_ = -1e9, lastSirenSpawn_ = -1e9, sirenCheck_ = -1e9;
    float spawnDist_ = 420.f, baseSpeed_ = 1.6f, baseAwareness_ = 60.f, baseDamage_ = 12.f;
    uint32_t rng_ = 0x2545F491u;
    struct Heat { float v; double t; };
    std::unordered_map<int64_t, Heat> heat_;
    std::vector<RoamingHorde> hordes_;
    struct Pull { V3 pos; float reach; double until; };
    std::vector<Pull> pulls_;
    std::unordered_set<uint32_t> crowded_;   // siren cars that got their crowd
    std::vector<uint32_t> sirenScratch_;
};

} // namespace ttz::game
