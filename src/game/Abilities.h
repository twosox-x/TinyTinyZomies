#pragma once
// R20 abilities (docs/R20_APPROVED.md 3, session C): Bombardment and Flame bombardment. A B-2-style bomber glides in
// from ~150 m out, flies a level run over the marked strip at 32 m/s, drops a stick of 10 bombs (alternating bays) on a
// 36 m aim line and climbs out. Release points come from the drop ballistics (gravity + horizontal drag, as in
// tools/r20_lab/bomber_scene.js) so the stick lands evenly; the bombs are real falling objects integrated every game tick.
// Impacts use the engine's own systems: HE = CrowdSim explosion (gibs, knockdowns, gore) + renderer blast volume + Combat
// blast (soldiers: friendly fire) + parked cars within carRadius set burning (-> wrecks); incendiary = small blast volume,
// knockdown push and a ground-fire pool (CorpseGas flame cones: burns zombies and corpses, contained, no spread).
//
// Flight planning (A's rule): the corridor (span + 2 m = 42 m wide) over the strip +- 30 m along the run is sampled on
// the city height grid; belly altitude = tallest structure + 3.5 m; refused above the ceiling (OWNER 2026-11-29: 160 m). The glide-in and
// climb-out climb / descend (max slope 1.0, 45 deg) over taller structures in the corridor outside that window. A blocked heading auto-turns to the nearest
// clear one within +-90 deg (5 deg steps, alternating sides); none: ok = false, "No clear run on this heading" + blocker.
//
// Headings: rad, direction of flight, 0 = +Z, d = (sin h, 0, cos h) (the codebase's yaw convention; UiR20.h).
// Player command: CommandType::CallAbility (pos = target, facing = heading, count = AbilityKind). Values: balance.json
// "abilities" (UNAPPROVED). HUD: UiR20.h hooks (installAbilityHooks), the HUD itself is session E's.
#include "game/GameTypes.h"

#include <string>
#include <vector>

namespace ttz {
struct AppState;
}

namespace ttz::game {

class GameWorld;
struct KillEvent;
struct AbilityConfig;

enum class AbilityKind { Bombard = 0, FlameBombard = 1 };

struct RunPlan {
    bool ok = false;
    bool autoTurned = false;
    float heading = 0.f;       // rad, the heading actually flown
    float altitude = 0.f;      // belly altitude over the strip, m (world y)
    V3 aimStart, aimEnd;       // the aim line on the ground
    V3 aimPoints[10];          // one per bomb (alternating +-2.4 m beside the line), y = surface
    V3 corridorA, corridorB;   // corridor centre line (start / end of the level run), y = altitude
    float corridorHalfW = 21.f;
    bool hasBlocker = false;   // !ok: the tallest structure that blocks the corridor
    V3 blockerMin, blockerMax;
    std::string reason;
    float maxTop = 0.f;        // tallest structure in the corridor (world y)
    float groundY = 0.f;       // surface at the target
};

class Abilities {
public:
    void init(GameWorld& w);
    int price(AbilityKind k) const;
    float cooldown(AbilityKind k) const;
    float cooldownLeft(AbilityKind k) const;
    bool canAfford(AbilityKind k) const;
    RunPlan plan(AbilityKind k, V3 target, float headingRad) const;
    // Charges (Economy ledger) and launches the run; false + why when refused (nothing charged).
    bool order(AbilityKind k, V3 target, float headingRad, std::string* why);
    struct RunView { AbilityKind kind; int phase /*0 in, 1 strip, 2 out*/; float impactIn; V3 bomberPos; float bomberYaw; };
    std::vector<RunView> activeRuns() const;

    void tick();                                     // game tick (GameWorld, before Combat::tick)
    void noteKills(const std::vector<KillEvent>& kills);

    // ---- render (AbilitiesRender: bomber, doors, bombs) and tests
    struct BombView { V3 pos, vel; bool fire; };
    struct BomberPose { AbilityKind kind; V3 pos; float yaw, pitch, doors /*0 closed .. 1 open*/; };
    void bombers(std::vector<BomberPose>& out) const;
    struct Display { bool on = false; BomberPose pose{}; } display;   // captures: a static bomber (abilitydisplay)
    void bombsFalling(std::vector<BombView>& out) const;
    struct Stats { uint64_t runs = 0, refused = 0, released = 0, landed = 0, kills = 0, carsIgnited = 0, pools = 0; uint32_t airPeak = 0; float minClearance = 0, aimError = 0, etaError = -1; };
    const Stats& stats() const { return stats_; }
    int activePools() const;
    uint32_t gibsSinceFirst() const;                // zombies torn apart since the first order (engine counter)
    static const char* id(AbilityKind k) { return k == AbilityKind::Bombard ? "bomb.he" : "bomb.fire"; }
    static bool parse(const std::string& s, AbilityKind& k);   // "bomb" / "he" / "bomb.he" / "flame" / "fire" / "bomb.fire"
    float heightAt(float x, float z) const;         // tallest static structure (city height grid), world y
    const std::vector<V3>& lastImpacts() const { return impacts_; }
    float lastAltitude() const { return lastAlt_; }
    float doorsOpen() const;                        // the first active run's bay doors (0..1), tests
    void resetCooldown(AbilityKind k) { readyAt_[(size_t)k] = 0; }   // TEST HOOK (abilityready)
    V3 runTarget(size_t i) const { return i < runs_.size() ? runs_[i].target : V3{}; }

private:
    struct Bomb { V3 pos, vel, aim; float tr = 0, zr = 0, tf = 1; bool released = false, landed = false, whistled = false; };
    struct Pool { V3 pos; double t0 = 0, lastCone = -1e9; };
    struct Run {
        AbilityKind kind = AbilityKind::Bombard;
        RunPlan plan;
        V3 target, dir, lat;
        float wing = 0;              // wing-centre altitude on the level run
        double t0 = 0;
        float T = 0, tOpen = 0, tClose = 0, tEnd = 0;
        Bomb bombs[10];
        int n = 10;
        double lastImpact = -1;
        bool done = false, flyover = false;
        float minClear = 0;
        std::vector<float> prof;     // minimum wing height every 2 m from -approach (towers outside the window)
    };
    float along(const Run& r, float T) const;
    float yOf(const Run& r, float s) const;
    void envelope(V3 target, V3 d, V3 l, std::vector<float>& prof) const;
    void levelOver(RunPlan& p, V3 target) const;
    void checkClearance(Run& r) const;
    void impact(Run& r, Bomb& b);
    RunPlan planHeading(V3 target, float h) const;
    GameWorld* w_ = nullptr;
    AppState* app_ = nullptr;
    const AbilityConfig* cfg_ = nullptr;
    double readyAt_[2] = {0, 0};
    std::vector<Run> runs_;
    std::vector<Pool> pools_;
    float lastAlt_ = 0;
    double etaPredicted_ = -1;       // first impact predicted from impactIn one tick after the order (tests)
    std::vector<V3> impacts_;        // the last run's impact points (tests)
    Stats stats_;
    uint32_t gib0_ = 0;
    bool gibSet_ = false;
    double killUntil_ = -1;
    struct Area { V3 c, dir; double until; };
    std::vector<Area> killAreas_;
};

// UiR20.h adapter: fills GameUI::r20.abilities (list / plan / status / call) from the Abilities API.
void installAbilityHooks(GameWorld& w);
}  // namespace ttz::game
namespace ttz { class MilitaryRenderer; }
namespace ttz::game {
void drawAbilities(MilitaryRenderer& mil, GameWorld& w, float frameDt);   // bomber, doors, falling bombs (GameRender extraDraw)

} // namespace ttz::game
