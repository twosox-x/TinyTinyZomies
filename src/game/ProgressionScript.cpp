// Owner R16 #9 / #10 / #15: script verbs / metrics of the progression director, income breakdown and siren cars
// (GameScript.h). Kept out of the CPU game core (camera access).
#include "game/Progression.h"

#include "app/App.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace ttz::game {

// ---- script verbs / metrics (GameScript.h) -------------------------------------------------------------------------
namespace {
uint32_t nearestSiren(AppState& app, bool capableOnly) {
    const V3 c = app.camera.target();
    uint32_t best = UINT32_MAX;
    float bd = 1e30f;
    for (uint32_t i = 0; i < app.vehicles.count(); ++i) {
        if (capableOnly ? !app.vehicles.sirenCapable(i) : !app.vehicles.isSiren(i)) continue;
        const Vehicle& v = app.vehicles.vehicle(i);
        const float d = std::hypot(v.p[0] - c.x, v.p[2] - c.z);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}
}

bool progressionVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    auto f = [&](size_t i) { return i < a.size() ? (float)std::atof(a[i].c_str()) : 0.f; };
    AppState* app = w.app();
    Progression& P = w.progression();
    if (L.verb == "director") {
        if (a.empty()) { err = "director on|off|start|night|nights N|dist M|heat X Z AMOUNT"; return true; }
        const std::string& s = a[0];
        if (s == "on") P.setEnabled(true);
        else if (s == "off") P.setEnabled(false);
        else if (s == "start") P.forceStart(w.context().time);
        else if (s == "night") P.forceNight();
        else if (s == "nights" && a.size() > 1) P.setNights(std::atoi(a[1].c_str()));
        else if (s == "dist" && a.size() > 1) P.setSpawnDistance(f(1));
        else if (s == "heat" && a.size() > 3) P.addHeat(f(1), f(2), f(3), w.context().time);
        else err = "director: unknown sub-verb " + s;
        return true;
    }
    if (L.verb == "tod") {
        if (!app || a.empty()) { err = "tod HOURS [SPEED]"; return true; }
        app->renderSettings.tod.hours = std::fmod(std::max(f(0), 0.f), 24.f);
        if (a.size() > 1) app->renderSettings.tod.speed = f(1);
        return true;
    }
    if (L.verb == "siren") {
        if (!app || a.empty()) { err = "siren list|camera|destroy"; return true; }
        if (a[0] == "list") {
            std::vector<uint32_t> sc;
            app->vehicles.sirenCars(sc);
            uint32_t capable = 0;
            for (uint32_t i = 0; i < app->vehicles.count(); ++i) capable += app->vehicles.sirenCapable(i) ? 1u : 0u;
            std::printf("  [siren] %zu siren cars running (%u picked of %u vehicles)\n", sc.size(), capable, app->vehicles.count());
            for (size_t k = 0; k < sc.size() && k < 12; ++k) {
                const Vehicle& v = app->vehicles.vehicle(sc[k]);
                std::printf("    car %u %s at (%.1f %.1f)\n", sc[k], app->vehicles.model(v.variant).kind.c_str(), v.p[0], v.p[2]);
            }
            return true;
        }
        const uint32_t i = nearestSiren(*app, false);
        if (i == UINT32_MAX) { err = "siren: no siren car"; return true; }
        const Vehicle& v = app->vehicles.vehicle(i);
        if (a[0] == "camera") app->camera.setImmediate({v.p[0], 0.f, v.p[2]}, app->camera.yaw(), app->camera.pitch(), app->camera.distance());
        else if (a[0] == "destroy") { app->sim.requestExplosion(v.p[0], v.p[1] + 0.5f, v.p[2], 2.f); app->sim.requestExplosion(v.p[0], v.p[1] + 0.5f, v.p[2], 2.f); }
        else err = "siren list|camera|destroy";
        return true;
    }
    return false;
}

bool progressionMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    if (m.rfind("prog_", 0) != 0 && m.rfind("siren_", 0) != 0 && m.rfind("eco_", 0) != 0 && m != "tod_hours") return false;
    const ProgressionStats& S = w.progression().stats();
    const ProgressionConfig& C = w.config().progression;
    if (m == "prog_size_at" || m == "prog_hordes_at") {
        if (k >= a.size()) { err = m + " N"; return true; }
        const int n = std::atoi(a[k++].c_str());
        out = m == "prog_size_at" ? Progression::hordeSizeFor(C, n) : Progression::hordesFor(C, n);
        return true;
    }
    const IncomeBreakdown ib = w.economy().incomeBreakdown();
    AppState* app = w.app();
    if (m == "prog_started") out = S.started;
    else if (m == "prog_day") out = S.day;
    else if (m == "prog_nights") out = S.nights;
    else if (m == "prog_night") out = S.night;
    else if (m == "prog_horde_size") out = S.hordeSize;
    else if (m == "prog_hordes") out = S.hordesPerNight;
    else if (m == "prog_wave") out = (double)S.wavePopulation;
    else if (m == "prog_pending") out = (double)S.pending;
    else if (m == "prog_materialized") out = (double)S.materialized;
    else if (m == "prog_hordes_spawned") out = S.hordesSpawned;
    else if (m == "prog_hordes_arrived") out = S.hordesArrived;
    else if (m == "prog_hot_x") out = S.hotX;
    else if (m == "prog_hot_z") out = S.hotZ;
    else if (m == "prog_heat") out = S.heatMax;
    else if (m == "prog_speed_mul") out = S.speedMul;
    else if (m == "prog_awareness_mul") out = S.awarenessMul;
    else if (m == "prog_damage_mul") out = S.damageMul;
    else if (m == "tod_hours") out = app ? app->renderSettings.tod.hours : 0.0;
    else if (m == "siren_cars") out = S.sirenCars;
    else if (m == "siren_crowds") out = S.sirenCrowds;
    else if (m == "siren_attractors") out = S.sirenAttractors;
    else if (m == "siren_spawned") out = (double)S.sirenSpawned;
    else if (m == "prog_pressure_spawned") out = (double)S.pressureSpawned;   // GAME_DESIGN 2a deployment pressure
    else if (m == "prog_pressure_rate") out = S.pressureRate;                 // zombies / min drawn by all groups now
    else if (m == "prog_pressure_groups") out = S.pressureGroups;
    else if (m == "prog_pressure_at") {                                       // prog_pressure_at N: rate for n soldiers
        if (k >= a.size()) { err = "prog_pressure_at N"; return true; }
        out = Progression::pressureRateFor(C, (float)std::atof(a[k++].c_str()));
    }
    else if (m == "siren_capable") { out = 0; if (app) for (uint32_t i = 0; i < app->vehicles.count(); ++i) out += app->vehicles.sirenCapable(i) ? 1 : 0; }
    else if (m == "siren_lights") {
        out = 0;
        if (app) { std::vector<PointLight> l; const V3 c = app->camera.target(); app->vehicles.sirenLights(c.x, c.z, 0.0, 64, l); out = (double)l.size(); }
    }
    else if (m == "eco_base") out = ib.basePerMin;
    else if (m == "eco_territory") out = ib.territoryPerMin;
    else if (m == "eco_kills") out = ib.killsPerMin;
    else if (m == "eco_total") out = ib.totalPerMin;
    else if (m == "eco_kills_min") out = (double)ib.killsLastMinute;
    else if (m == "eco_upkeep") out = ib.upkeepPerMin;                 // GAME_DESIGN 2a: squad upkeep $ / min (a cost)
    else if (m == "eco_bounty") out = ib.bountyFactor;                 // share of the bounty the next in-zone kill pays
    else if (m == "eco_anchors") out = (double)w.economy().supplyAnchors();
    else if (m == "eco_upkeep_total") out = -w.economy().totalByKind(LedgerKind::Upkeep);
    else if (m == "eco_in_zone") {                                     // eco_in_zone X Z: 1 inside the supply zone
        if (k + 1 >= a.size()) { err = "eco_in_zone X Z"; return true; }
        const float x = (float)std::atof(a[k].c_str()), z = (float)std::atof(a[k + 1].c_str());
        k += 2;
        out = w.economy().inSupplyZone(x, z) ? 1 : 0;
    }
    else { err = "unknown metric " + m; return true; }
    return true;
}

} // namespace ttz::game
