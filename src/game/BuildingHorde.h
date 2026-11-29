#pragma once
// Infested buildings (owner R16 #13, values UNAPPROVED in config/balance.json "buildingHorde").
//
// About half of the buildings (seeded hash of the bake id) hold a horde. The population is a CPU NUMBER per building
// (no agents exist while it is inside): cap = residentialMax x min(1, footprint m2 x floors / refVolume) for houses /
// rows / mid-rises, commercialMax x ... for shops / towers / other. It refills slowly while dormant (regenPerMinute).
// A noise (gunfire, explosions, structures, flamethrowers, the script `noise` verb) within wakeRadius wakes it; it then
// runs 4 waves, each a share of the population at wake time emitted over waveTime s:
//   1 entrance : a trickle at the street side of the doors
//   2 roof     : many come out on the flat roof (CrowdSim level spawn at roofY); the noise below pulls them over the
//                edge -> the existing roof-edge fall / gore path (sim_predict / sim_finalize, fallSplats)
//   3 windows  : many from the windows of every facade: airborne spawns in each Window opening at sill height that
//                climb out and drop (CrowdSim::requestSpawnAir, roof-edge fall rules: high floors splat, low ones land)
//   4 all      : the rest, all around the footprint
// Spawning goes through the existing GPU spawn path (CrowdSim spawn requests: one rect + count each, consumed one per
// sim step). No per-zombie CPU work: the CPU cost is per emitting building per tick.
// Perf: at most maxEmitters buildings emit at once (others stay alerted and wait), a global spawnBudgetPerSecond,
// at most maxRequestsPerTick requests and backpressure on the CrowdSim spawn queue; LOD by distance to the camera
// target: < lodNear every tick, < lodFar batched every lodInterval s, beyond paused (the wave keeps its count and
// resumes when the camera comes near).
#include "game/Buildings.h"
#include "game/Config.h"
#include "game/GameEvents.h"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ttz { class CrowdSim; }

namespace ttz::game {

class GameWorld;
struct ScriptLine;

class BuildingHorde {
public:
    BuildingHordeConfig cfg;
    std::function<float(float, float)> surface;   // walkable height at (x, z) (NavGrid::surface): roof spawn level
    bool enabled = true;             // normal play: on. Headless game scripts: off unless the script says `hordes on`
    float regenMult = 1.f;           // TEST HOOK (script `hregen`): speeds up the refill
    enum State : uint8_t { Dormant = 0, Wave1 = 1, Wave2 = 2, Wave3 = 3, Wave4 = 4, Alerted = 5, Cooldown = 6 };
    struct Entry {
        bool init = false, infested = false, residential = false;
        uint8_t state = Dormant;
        int cap = 0;
        float pop = 0.f;             // zombies inside (float: regeneration)
        int eventPop = 0;            // population at wake time
        int quota[4] = {}, emitted[4] = {};
        float want = 0.f;            // spawn debt of the current wave
        float waveT = 0.f, cooldownT = 0.f, batchT = 0.f;
        uint32_t rr = 0;             // round robin over spawn points
        int events = 0;
        int order[4] = {};           // wave order seen (1..4 when each wave started; test check)
        int nOrder = 0;
        bool small = false;          // cap <= smallCap: door / ground-floor window trickle only
        // spawn audit (tests): max offset of a spawn rect centre from its opening, max rect half size, max per request,
        // max spawn height above ground (airborne / roof), zombies per opening kind (door, ground window, upper window, roof)
        float spawnMaxOffset = 0.f, spawnMaxHalf = 0.f, spawnMaxY = 0.f;
        int spawnMaxCount = 0;
        int spawnByKind[4] = {};
    };
    struct Stats {
        int buildings = 0, infested = 0, emitting = 0, alerted = 0;
        double population = 0;
        uint64_t emitted = 0, requests = 0, wakes = 0, perWave[4] = {};
        float spawnRate = 0.f;       // zombies requested per second (last second)
        int paused = 0, batched = 0; // LOD: emitting buildings beyond lodFar / between lodNear and lodFar
    };

    void noise(const NoiseEvent& n) { if (noise_.size() < 256) noise_.push_back(n); }
    // Per game tick (after combat): wakes from the collected noise, waves, spawns, regeneration.
    void tick(BuildingRegistry& reg, CrowdSim& sim, V3 camTarget, float dt, double time);
    void reset() { e_.clear(); noise_.clear(); st_ = Stats{}; }
    const Stats& stats() const { return st_; }
    uint64_t windowRequests() const { return windowRequests_; }
    const Entry* entry(BuildingId id) const { return id.v < e_.size() && e_[id.v].init ? &e_[id.v] : nullptr; }
    Entry* entryMut(BuildingId id) { return id.v < e_.size() && e_[id.v].init ? &e_[id.v] : nullptr; }
    void wake(BuildingId id);        // starts an event now (or alerted when the emitter cap is reached)
    bool isInfested(const Building& b) const;
    int capOf(const Building& b) const;
    static bool residentialKind(BuildingKind k) { return k == BuildingKind::House || k == BuildingKind::Row || k == BuildingKind::Mid; }

private:
    void initEntry(Entry& e, const Building& b);
    int spawnFor(const Building& b, Entry& e, int wave, int nMax, CrowdSim& sim);
    static void note(Entry& e, float off, float half, int n, float yAboveGround, int kind);
    std::vector<Entry> e_;
    std::vector<NoiseEvent> noise_;
    std::vector<BuildingId> scratch_;
    Stats st_;
    uint64_t windowRequests_ = 0;
    float rateAcc_ = 0.f, rateT_ = 0.f, budget_ = 0.f;
    double logT_ = 0;
};

// Script verbs / metrics (BuildingHorde.cpp), called from GameScript.
//   hpick X Z R [residential|commercial]   select (bp.selected) the nearest infested building of that class with a flat
//                                          roof, doors and windows within R m; prints it
//   hordes on|off                          infested-building waves (default ON in play, OFF under --game-script)
//   hwake | hregen MULT | hinfo | hclear   TEST HOOKS: wake the selected building now, refill speed multiplier,
//                                          print, empty the selected building (cleared)
// metrics: hstat windowreq|splats|landings|buildings|infested|population|emitting|alerted|emitted|requests|wakes|rate|paused|batched|wave N
//          hnear count|maxy|maxspeed|bad|dump R  (live walkers within R m of the selected footprint; maxy above the roof, maxspeed horizontal)
//          hbuilding spawnoffset|spawnhalf|spawnbatch|spawny|spawnkind K|small|roofy|infested|pop|cap|state|residential|floors|area|events|emitted|wave N|order K  (selected building)
bool buildingHordeVerb(GameWorld& w, const ScriptLine& L, std::string& err);
bool buildingHordeMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);

} // namespace ttz::game
