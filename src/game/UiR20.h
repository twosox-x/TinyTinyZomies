#pragma once
// R20 HUD hooks (docs/R20_APPROVED.md): the HUD (session E) reads gameplay state through these and sends Commands;
// gameplay fills them (C: abilities, D: gun Humvee, B: runner zombies). Each hook may stay empty: the HUD then shows
// nothing for that feature (abilities: a clearly marked preview stub only with GameUI::r20Stub, for captures before the
// gameplay lands). All functions are const views: no side effects, cheap enough to call every frame.
#include "game/GameTypes.h"

#include <functional>
#include <string>
#include <vector>

namespace ttz::game {

struct GameContext;

// ---- Abilities (C) ----------------------------------------------------------------------------------------------
struct UiAbility {
    std::string id;            // "bomb.he", "bomb.fire"
    std::string label;         // "Bombardment"
    std::string desc;          // tooltip body ("The bomber carpet-bombs the marked strip ...")
    int cost = 0;              // $
    float cooldown = 0.f;      // s, full cooldown
    float remaining = 0.f;     // s until ready (0 = ready)
    bool fire = false;         // flame bombardment (icon / colours)
    int bombs = 0;             // per run
    float stripLength = 0.f;   // m (aim line)
    float stripWidth = 0.f;    // m
    std::string why;           // non-empty: not available now (shown greyed with this reason), besides cost / cooldown
};
// a planned run for a target point + the player's heading (rad, 0 = +Z, wheel turns it)
struct UiRunPlan {
    bool ok = false;           // a clear run exists (possibly on another heading: autoTurned)
    bool autoTurned = false;   // A's rule: the nearest clear heading within +-90 deg was picked
    float heading = 0.f;       // rad, the run actually flown
    float altitude = 0.f;      // m
    V3 start{}, end{};         // the strip's aim line on the ground (y = surface)
    std::vector<V3> aims;      // aim points (one per bomb)
    std::string why;           // !ok: why ("No clear run on this heading")
};
// a run in progress (or the last one, for the banner)
struct UiRunStatus {
    bool active = false;       // the bomber is on its way / bombing
    std::string id;            // ability id
    float impactIn = 0.f;      // s until the first impact (<= 0: bombing / done)
    V3 target{};
};
struct UiAbilityHooks {
    std::function<void(const GameContext&, std::vector<UiAbility>&)> list;
    // returns out.ok; a refused plan still fills start / end / aims / why (the HUD draws it red), so false + empty
    // geometry = nothing to draw
    std::function<bool(const GameContext&, const std::string& id, V3 target, float heading, UiRunPlan& out)> plan;
    std::function<bool(const GameContext&, UiRunStatus& out)> status;   // false: no run to show
    // the order (LMB with a clear plan): C queues its own command / request (cost, cooldown, flight); returns false and a
    // reason when refused at the last moment
    std::function<bool(const GameContext&, const std::string& id, const UiRunPlan& plan, std::string& why)> call;
};

// ---- Gun Humvee (D) ---------------------------------------------------------------------------------------------
struct UiGunVehicle {
    bool gun = false;          // a gun Humvee (else: transport)
    float turretYaw = 0.f;     // rad, vehicle frame (0 = forward)
    bool firing = false;       // the turret MG fired in the last ~0.3 s
    bool hasTarget = false;    // tracking a zombie
    int ammo = -1, ammoMax = -1;   // turret belt (-1: unlimited / unknown)
    // R21 (D): the turret's real ammo pool. ammo / ammoMax = belt (magazine); reserve / reserveMax = rounds carried
    // (-1: unknown). ammoState as the squads' (HudBar SquadAmmo): 0 fine, 1 reloading, 2 low, 3 out (the turret stops).
    int reserve = -1, reserveMax = -1;
    bool reloading = false;    // belt change in progress (no fire)
    bool resupplying = false;  // parked at a container / crate, taking MG rounds
    int ammoState = 0;
    bool noSupplyInReach = false;   // low / out and no MG ammo source within the soldiers' resupply reach (red badge)
    bool driverIn = false, gunnerIn = false;   // crew aboard
    float driverHp = 1.f, gunnerHp = 1.f;      // 0..1 (0 = dead / missing)
    bool driverOut = false;    // the driver is outside doing a job (repair, clear car)
    std::string driverJob;     // "Repairing", "Clearing car" (empty: none)
    bool canRecrew = false;    // the selected hybrid squad can crew it now
    std::string recrewWhy;     // why not (empty when canRecrew)
};
struct UiGunHooks {
    std::function<bool(const GameContext&, int vehicleId, UiGunVehicle& out)> view;   // false: not a gun Humvee
    // re-crew: CommandType::BoardVehicle with the hybrid squad selected (D's existing boarding command; the HUD shows it
    // as "Crew the gun Humvee"); buy card: D registers "veh.gunhumvee" in the Vehicles tab (registerAction)
};

// ---- Runner zombies (B) -----------------------------------------------------------------------------------------
struct UiRunnerAlert { int count = 0; V3 nearest{}; float distance = 0.f; };
struct UiRunnerHooks {
    // runners closing on a squad (sprinting, within their hearing range): the HUD raises one alert per wave
    std::function<bool(const GameContext&, UiRunnerAlert& out)> closing;
};

} // namespace ttz::game
