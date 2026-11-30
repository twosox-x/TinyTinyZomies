#pragma once
// Headless scripted scenarios for acceptance tests (WS-D): `ttz --map city --game --headless --game-script FILE`.
// One command per line, '#' comments; times in game seconds:
//
//   at 0.0  spawn 600 230 410 25           # zombies: count x z radius (requestSpawn rect)
//   at 0.5  buy rifle 240 400              # squad purchase + drop at (x, z)  (rifle | mg | sniper)
//   at 0.5  buy mg 246 404
//   at 20   move 1 260 380                 # squad number (purchase order, 1-based) to (x, z); "run" suffix forces a run, "walk" a walk
//   at 25   stop 1
//   at 30   airdrop 250 390
//   at 30   container 236 396 0            # x z yaw
//   at 40   expect squad 1 size == 5       # acceptance checks: failures are printed and set the exit code
//   at 60   expect squad 1 ammo < squad 1 ammo_start
//   at 90   expect kills >= 10
//   at 90   expect funding_reward_matches_kills
//   at 120  end
//
// expect <sum> <op> <sum>, sum = metric-or-number [(+|-) metric-or-number ...], op in == != >= <= > <. Metrics:
//   kills kills_soldier kills_explosion kills_other dupes funding spent passive_total reward_total reward_expected
//   ledger_sum shots soldiers soldiers_alive squads dropped landed refused zombies_live time selected tool
//   squad N size | alive | ammo (incl. a runner's load) | ammo_start | mag | reserve | health | parachuted | deploying | dist X Z | maxdist X Z
//     | y (sum of feet heights) | inside (bodies inside geometry) | rooftop (members on a roof) | stamina | running
//     | wounded | speed (sums over alive members) | engaging | carry | total (mag + reserve + carry) | resupplying
//     | has_runner        handed_over collected (rounds: runner -> mates, supply -> soldiers)
//   hits hits_static hit_pct (GPU-resolved rounds; hit_pct = 100 hits / shots) damage (contact damage taken) risen rising stay_dead dropped_weapons bodies
//   supply N stock | initial | delivered | landed | users            (supply points in creation order, 1-based)
//   delivered (all rounds handed out by supply points)
// Special checks: expect funding_reward_matches_kills | expect ledger_balanced | expect no_duplicate_rewards
// Input (through the real GameUI path): click left|right X Z, drag left X0 Z0 X1 Z1, key z|x|c|v|b|h|t|tab|esc|1..9.
// Other verbs: log (prints a status line), camera X Z YAW PITCH DIST, select N.., preview TOOL X Z, preview off,
// shot FILE.png (screenshot incl. HUD), squadinfo N (prints every member), where [roof|container] (valid spots near the
// camera pivot), probe X Z [YAW], heights X Z, setammo N MAG RESERVE (TEST HOOK: drain a squad to exercise resupply),
// sethealth N HP [MEMBER] (TEST HOOK: wound / kill soldiers), killrunner N (TEST HOOK), key f6 (AI debug overlay),
// fieldsamples X Z R (debug: zombie field samples near a point).
// Rooftops (GAME_DESIGN 14e, RoofScript.cpp): roofinfo X Z, roofmap X Z R, roofclicks X0 Z0 X1 Z1 STEP [sniper|rifle|mg|crate]
// [MINY], roofpath X0 Z0 X1 Z1, roofwatch; metrics roofclick n|valid|refused|minedge|maxsnap, roofpath ok|minobs|minedge|len|direct,
// roofwatch ticks|violations|minedge, roofedge N, roofobs N, supplyedge N, supplyy N, roofsteps, roofreturns.
// HUD 2 (docs/GAMEPLAY_ARCHITECTURE.md 13): ui action ID (a registered card / selection action, as if clicked),
// ui tab units|structures|supplies|engineering|vehicles, ui tip ID|off (show a card tooltip in captures),
// ui hover X Z|off (the world hover menu at a point, captures); metrics ui_tab ui_actions ui_pace.
//
// The runner pushes Commands at their tick (deterministic with --game-sync, which waits for each readback in
// headless runs so GPU latency cannot change outcomes), evaluates expectations, prints a summary and sets the
// process exit code (0 = all expectations met).
#include "game/Commands.h"

#include <string>
#include <vector>

namespace ttz::game {

class GameWorld;
struct ScriptLine;
// B2 verbs / metrics (FortScript.cpp): true = handled (err set on a usage error / unknown field).
//   wall cheap|reinforced|gate|rgate X Z X Z [...]   build a wall polyline (BuildWall command; refused plans cost nothing)
//   wallrect TYPE X0 Z0 X1 Z1                        closed rectangle (5 points)
//   wallpreview TYPE X Z X Z [...] | wallpreview off show the tool preview (captures)
//   damagewall X Z HP | destroywall X Z              TEST HOOKS: damage / destroy the piece nearest (X, Z)
//   territory                                        print the regions
// metrics: walls gates walls_destroyed regions territory_area enclosed_area territory_income territory_total obstacles
//   nav_patches region X Z state|zombies|area (state 0 unsecured / none, 1 uncleared, 2 controlled, 3 threatened)
//   wall X Z hp|alive|pressure   walkable X Z   same_island X0 Z0 X1 Z1   zombies_rect X0 Z0 X1 Z1 (sync GPU read, tests)
bool fortVerb(GameWorld& w, const ScriptLine& L, std::string& err);
bool fortMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);

// Owner R16 #9 / #10 / #15 verbs / metrics (Progression.cpp):
//   director on|off|start|night|nights N|dist M|heat X Z AMOUNT   TEST HOOKS for the progression director
//   tod HOURS [SPEED]                                             set the clock (and its speed multiplier)
//   siren list | siren camera | siren destroy                     list siren cars / camera to the nearest / blow it up
// metrics: prog_started prog_day prog_nights prog_night prog_horde_size prog_hordes prog_wave prog_pending
//   prog_materialized prog_hordes_spawned prog_hordes_arrived prog_hot_x prog_hot_z prog_heat prog_speed_mul
//   prog_awareness_mul prog_damage_mul prog_size_at N prog_hordes_at N tod_hours
//   siren_cars siren_crowds siren_attractors siren_spawned siren_lights siren_capable
//   eco_base eco_territory eco_kills eco_total eco_kills_min
bool progressionVerb(GameWorld& w, const ScriptLine& L, std::string& err);
bool progressionMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);

struct ScriptLine {
    double at = 0;
    std::string verb;
    std::vector<std::string> args;
    int line = 0;
};

class GameScript {
public:
    bool load(const std::string& path, std::string* error = nullptr);
    // Called once per game tick: runs due lines (commands / expectations). Returns false once `end` ran.
    bool tick(GameWorld& world, double time);
    int failures() const { return failures_; }
    int passes() const { return passes_; }
    bool loaded() const { return !lines_.empty(); }
    // A screenshot requested by `shot` (App takes it after the frame's UI is drawn), consumed by the App.
    std::string takeShot() { std::string s; s.swap(shot_); return s; }
    bool shotPending() const { return !shot_.empty(); }
private:
    mutable double clockMarkH_ = 0.0, clockMarkReal_ = 0.0;   // 'clockmark': the clock and real time (metric clock_speed)
    bool metric(GameWorld& w, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) const;
    void expect(GameWorld& w, const ScriptLine& L);
    std::vector<ScriptLine> lines_;
    size_t next_ = 0;
    int failures_ = 0, passes_ = 0;
    bool ended_ = false;
    std::string shot_;
};

} // namespace ttz::game
