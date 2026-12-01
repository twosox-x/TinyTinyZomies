// Headless scenario scripts (WS-D): command verbs, metrics and `expect` checks (see GameScript.h).
#include "game/GameScript.h"
#include "game/HudStyle.h"
#include "game/BuildingGame.h"

#include "app/App.h"
#include "game/Giants.h"
#include "game/GameWorld.h"
#include "game/NavGrid.h"
#include "game/HordeInterface.h"

#include <SDL3/SDL.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <fstream>
#include <sstream>

namespace ttz::game {
// B3b (VerticalScript.cpp)
bool verticalVerb(GameWorld& w, const ScriptLine& L, std::string& err);
bool verticalMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
// 14e structures + fuel (StructuresGame.cpp)
bool structureVerb(GameWorld& w, const ScriptLine& L, std::string& err);
bool structureMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
bool giantFxVerb(GameWorld& w, const ScriptLine& L, std::string& err);   // [GIANT FX] (GiantFx.cpp)
bool giantFxMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
bool vehicleVerb(GameWorld& w, const ScriptLine& L, std::string& err);   // [VEHICLES HOOK] 14f (VehiclesGame.cpp)
bool abilityVerb(GameWorld& w, const ScriptLine& L, std::string& err);   // R20 abilities (Abilities.cpp)
bool abilityMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
bool vehicleMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
bool giantVerb(GameWorld& w, const ScriptLine& L, std::string& err);   // [GIANT ASSETS] giantshow (GiantsGame.cpp)
bool giantMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);   // [GIANT ASSETS]
// GAME_DESIGN 14e rooftops (RoofScript.cpp)
bool roofVerb(GameWorld& w, const ScriptLine& L, std::string& err);
bool roofMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);
void roofWatchTick(GameWorld& w);
bool giantsCoreVerb(GameWorld& w, const ScriptLine& L, std::string& err); bool giantsCoreMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);   // Giants (GiantScript.cpp)
void runnerTick(GameWorld& w); bool runnerVerb(GameWorld& w, const ScriptLine& L, std::string& err); bool runnerMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);   // R20 runners (RunnerScript.cpp)
void soldierZombieTick(GameWorld& w); bool soldierZombieVerb(GameWorld& w, const ScriptLine& L, std::string& err); bool soldierZombieMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);   // R19 #2 (SoldierZombieScript.cpp)
void soakTick(GameWorld& w); bool soakVerb(GameWorld& w, const ScriptLine& L, std::string& err); bool soakMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err);   // QA soak (SoakScript.cpp)
// R16 #13 infested buildings (BuildingHorde.cpp): declared in BuildingHorde.h


namespace {
bool num(const std::string& s, double& out) {
    char* e = nullptr;
    out = std::strtod(s.c_str(), &e);
    return e && *e == 0 && !s.empty();
}
float f(const std::vector<std::string>& a, size_t k, float def = 0.f) { return k < a.size() ? (float)std::atof(a[k].c_str()) : def; }

const Squad* squadN(GameWorld& w, int n) {
    const SquadList& sl = *w.context().squads;
    return n >= 1 && (size_t)n <= sl.squads.size() ? &sl.squads[(size_t)n - 1] : nullptr;
}
const SupplyPoint* supplyN(GameWorld& w, int n) {
    int k = 0;   // creation order among the points ever created (slots are reused only after a crate dissolved)
    for (const SupplyPoint& p : w.logistics().points()) if (++k == n) return &p;
    return nullptr;
}
} // namespace

bool GameScript::load(const std::string& path, std::string* error) {
    std::ifstream fs(path);
    if (!fs) { if (error) *error = "cannot open " + path; return false; }
    std::string text;
    int n = 0;
    while (std::getline(fs, text)) {
        ++n;
        if (size_t c = text.find('#'); c != std::string::npos) text.resize(c);
        std::istringstream ss(text);
        std::string at;
        ScriptLine L;
        if (!(ss >> at)) continue;
        if (at != "at" || !(ss >> L.at >> L.verb)) { if (error) *error = path + ":" + std::to_string(n) + ": expected 'at <seconds> <verb> ...'"; return false; }
        for (std::string a; ss >> a;) L.args.push_back(a);
        L.line = n;
        lines_.push_back(L);
    }
    if (lines_.empty()) { if (error) *error = path + ": no commands"; return false; }
    std::stable_sort(lines_.begin(), lines_.end(), [](const ScriptLine& a, const ScriptLine& b) { return a.at < b.at; });
    return true;
}

bool GameScript::metric(GameWorld& w, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) const {
    if (k >= a.size()) { err = "missing metric"; return false; }
    if (num(a[k], out)) { ++k; return true; }
    const std::string m = a[k++];
    const GameContext& ctx = w.context();
    const Economy& eco = w.economy();
    const SoldierPool& P = *ctx.soldiers;
    const BalanceConfig& cfg = w.config();
    if (AppState* ap = w.app()) {   // owner R21 day speed: the clock against real time
        const TimeOfDaySettings& tod = ap->renderSettings.tod;
        if (m == "tod_hours") { out = tod.hours; return true; }
        if (m == "real_time") { out = ap->realTime; return true; }
        if (m == "sim_speed") { out = ap->paused ? 0.0 : ap->simSpeed; return true; }
        if (m == "clock_speed") {   // clock hours gained per real second since 'clockmark', over the clock's own 1x rate
            double dh = tod.hours - clockMarkH_; if (dh < -12.0) dh += 24.0;
            const double dr = ap->realTime - clockMarkReal_, nominal = (double)tod.speed * tod.hoursPerSecond((float)clockMarkH_);
            out = dr > 1e-6 && nominal > 1e-9 ? dh / dr / nominal : 0.0; return true;
        }
    }
    if (m == "kills") { out = (double)eco.kills(); return true; }
    if (m == "kills_soldier") { out = (double)eco.killsByCause(KillCause::Soldier); return true; }
    if (m == "kills_explosion") { out = (double)eco.killsByCause(KillCause::Explosion); return true; }
    if (m == "kills_other") { out = (double)eco.killsByCause(KillCause::Other); return true; }
    if (m == "dupes") { out = (double)eco.duplicatesDropped(); return true; }
    if (m == "funding") { out = eco.funding(); return true; }
    if (m == "spent") { out = eco.spentTotal(); return true; }
    if (m == "passive_total") { out = eco.totalByKind(LedgerKind::PassiveIncome); return true; }
    if (m == "reward_total") { out = eco.totalByKind(LedgerKind::KillReward); return true; }
    if (m == "reward_expected") {
        out = 0;
        for (int c = 0; c < 3; ++c) out += (double)eco.killsByCause((KillCause)c) * cfg.economy.killReward[(size_t)c];
        return true;
    }
    if (m == "ledger_sum") { out = 0; for (const LedgerEntry& e : eco.ledger()) out += e.amount; return true; }
    if (m == "shots") { out = (double)w.combat().roundsFired(); return true; }
    if (m == "fire_pools" || m == "fire_lights") {   // 14e: ground-fire puddles drawn / fire lights (jets + puddles) now
        AppState* app = w.app();
        if (!app) { out = 0; return true; }
        std::vector<FlameVolume> vols;
        const V3 c = app->camera.target();
        w.flameVolumes(c.x, c.z, app->sim.simTime(), vols);
        if (m == "fire_pools") { out = 0; for (const FlameVolume& v : vols) out += v.kind == 3 ? 1 : 0; return true; }
        std::vector<PointLight> lights;
        w.flameLights(app->sim.simTime(), lights);
        out = (double)lights.size();
        return true;
    }
    if (m == "fire_pool_drift") {   // R21: how far (m) a ground-fire puddle moves when only the camera pivot moves (6 m / 4 m):
        // the puddles within 20 m of both pivots, each against the nearest puddle of the other pivot's list (must stay 0)
        AppState* app = w.app();
        out = 0;
        if (!app) return true;
        const V3 c = app->camera.target();
        std::vector<FlameVolume> va, vb;
        w.flameVolumes(c.x, c.z, app->sim.simTime(), va);
        w.flameVolumes(c.x + 6.f, c.z + 4.f, app->sim.simTime(), vb);
        auto near2 = [](const FlameVolume& v, float x, float z) { return (v.x - x) * (v.x - x) + (v.z - z) * (v.z - z) < 20.f * 20.f; };
        for (const FlameVolume& p : va) {
            if (p.kind != 3 || !near2(p, c.x, c.z) || !near2(p, c.x + 6.f, c.z + 4.f)) continue;
            float best = 1e9f;
            for (const FlameVolume& q : vb)
                if (q.kind == 3) best = std::min(best, std::sqrt((p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z)) + (p.seed == q.seed ? 0.f : 0.5f));
            out = std::max(out, (double)best);
        }
        va.clear();
        w.flameVolumes(c.x, c.z, app->sim.simTime(), va);   // the puddle-light cache back to the real pivot
        return true;
    }
    if (m == "fire_pools_on_cars") {   // 14e: puddles whose centre sits on a parked car / obstacle (must stay 0)
        AppState* app = w.app();
        if (!app) { out = 0; return true; }
        std::vector<FlameVolume> vols;
        const V3 c = app->camera.target();
        w.flameVolumes(c.x, c.z, app->sim.simTime(), vols);
        out = 0;
        for (const FlameVolume& v : vols)
            if (v.kind == 3 && (app->vehicles.solidAt(v.x, v.z) > v.y + 0.3f || v.y > app->vehicles.groundAt(v.x, v.z) + 0.3f)) out += 1;
        return true;
    }
    if (m == "blast_damage") { out = w.combat().blastDamage(); return true; }        // r18 #6
    if (m == "blasts_taken") { out = (double)w.combat().blastsTaken(); return true; }
    if (m == "fire_damage") { out = w.gas().fireDamage(); return true; }
    if (m == "danger_flees") { out = (double)w.ai().dangerFlees(); return true; }
    if (m == "dry_idle_max") { out = (double)w.ai().dryIdleMax(); return true; }     // owner r21: max s a soldier stood at 0|0 doing nothing about it
    if (m == "noreload_max") { out = (double)w.ai().noReloadMax(); return true; }     // owner r21: max s empty magazine + reserve, not reloading
    if (m == "ammo_fallbacks") { out = (double)w.ai().ammoFallbacks(); return true; } // owner r21: dry soldiers falling back (no supply in reach)
    if (m == "commit_shots") { out = (double)w.ai().commitShots(); return true; }   // SoldierAI::commitMove: ticks firing on the move
    if (m == "fire_stepouts") { out = (double)w.flameAI().fireStepOuts(); return true; }
    if (m == "vehicle_repairs") { out = (double)w.engineers().vehicleRepairs(); return true; }   // r17: Humvees repaired to full
    if (m == "cars_shot_down") { out = (double)w.ai().carsShotDown(); return true; }          // r16 #15
    if (m == "fuel_kept") { out = w.fuel().kept(); return true; }
    if (m == "fuel_delivered") { out = w.fuel().stats().delivered; return true; }
    if (m == "cars_rolled_shot") { out = (double)w.combat().carsRolled(); return true; }     // r16 #7: cars given their one roll
    if (m == "cars_ignited_shot") { out = (double)w.combat().carsIgnited(); return true; }
    if (m == "cars_rolled_fire") { out = (double)w.flameAI().carsRolled(); return true; }    // r16 #6
    if (m == "cars_ignited_fire") { out = (double)w.flameAI().carsIgnited(); return true; }
    if (m == "flame_stepouts") { out = (double)w.flameAI().fireStepOuts(); return true; }
    if (m == "rounds_at_dead") { out = (double)w.combat().roundsAtDead(); return true; }   // WS D 3a: rounds at a killed lock
    if (m == "lock_tracked") { out = (double)w.ai().lockTracked(); return true; }   // long-range locks on the exact zombie (owner 2026-11-28)
    if (m == "hits") { out = (double)w.horde().stats().hitsOnZombies; return true; }          // rounds that hit a zombie (GPU)
    if (m == "hit_pct") { const double sh = (double)w.combat().roundsFired(); out = sh > 0 ? 100.0 * (double)w.horde().stats().hitsOnZombies / sh : 0; return true; }
    if (m == "hits_static") { out = (double)w.horde().stats().hitsOnStatic; return true; }
    if (m == "static_pct") { const double sh = (double)w.combat().roundsFired(); out = sh > 0 ? 100.0 * (double)w.horde().stats().hitsOnStatic / sh : 0; return true; }
    if (m == "switches") { out = 0; for (uint32_t i = 0; i < P.capacity(); ++i) out += P.used[i] ? P.targetSwitches[i] : 0; return true; }   // all soldiers
    if (m == "sidesteps") { out = (double)w.ai().sidesteps(); return true; }
    if (m == "risen") { out = (double)w.reanimation().risen(); return true; }                 // dead soldiers risen as zombies
    if (m == "rising") { out = (double)w.reanimation().rising(); return true; }
    if (m == "stay_dead") { out = (double)w.reanimation().stayDead(); return true; }
    if (m == "dropped_weapons") { out = (double)w.reanimation().weapons().size(); return true; }
    if (m == "tower_runs") { out = (double)w.structures().stats().runnerTrips; return true; }       // r18 #10: tower ammo runner down the ladder
    if (m == "tower_returns") { out = (double)w.structures().stats().runnerReturns; return true; }  // ... and back up to his post
    if (m == "handed_over") { out = (double)w.combat().roundsHandedOver(); return true; }
    if (m == "collected") { out = (double)w.combat().roundsCollected(); return true; }
    if (m == "damage") { out = w.combat().damageTaken(); return true; }
    if (m == "bodies") { out = 0; for (uint32_t i = 0; i < P.capacity(); ++i) out += P.used[i] && !P.alive(i) ? 1 : 0; return true; }
    if (m == "soldiers") { out = 0; for (uint32_t i = 0; i < P.capacity(); ++i) out += P.used[i] ? 1 : 0; return true; }
    if (m == "soldiers_alive") { out = (double)P.liveCount(); return true; }
    if (m == "squads") { out = (double)ctx.squads->squads.size(); return true; }
    if (m == "dropped") { out = (double)w.deploy().soldiersDropped(); return true; }
    if (m == "landed") { out = (double)w.deploy().soldiersLanded(); return true; }
    if (m == "refused") { out = (double)w.purchasesRefused(); return true; }
    if (m == "time") { out = ctx.time; return true; }
    if (m == "car_menu") { out = w.ui().carMenuOpen() ? 1 : 0; return true; }   // R18 #17: a car menu is open
    if (m == "paused") { out = w.ui().pauseMenuOpen() ? 1 : 0; return true; }
    if (m == "selected") { out = (double)w.ui().selection().squads.size(); return true; }
    if (m == "following") { out = w.ui().following() ? 1 : 0; return true; }   // R19 #12
    if (m == "ability_targeting") { out = w.ui().abilityTargeting() ? 1 : 0; return true; }   // R20 HUD
    if (m == "game_over") { out = w.ui().gameOver() ? 1 : 0; return true; }   // [UI ENDGAME] loss rule fired
    if (m == "tool") { out = (double)w.ui().tool(); return true; }
    if (m == "ui_tab") { out = (double)w.ui().category(); return true; }        // HUD 2: 0 units 1 structures 2 supplies 3 engineering 4 vehicles
    if (m == "ui_actions") { w.ui().ensureBuiltinActions(); out = (double)w.ui().actions().size(); return true; }
    if (m == "ui_pace") { out = (double)w.ui().movePace; return true; }
    // GAME_DESIGN 14d corpse gas / flamethrowers
    if (m == "gas_max") { out = w.gas().stats().maxGas; return true; }
    if (m == "gas_cells") { out = w.gas().stats().gasCells; return true; }
    if (m == "gas_total") { out = w.gas().stats().totalGas; return true; }
    if (m == "corpses_window") { out = w.gas().stats().corpses; return true; }
    if (m == "rotting") { out = w.gas().stats().rotting; return true; }
    if (m == "burned") { out = w.gas().stats().burned; return true; }
    if (m == "burning") { out = w.gas().stats().burning; return true; }
    // R18 #15 decomposition (CorpseGas decay stats; corpse_slots / corpse_free: the sim's corpse list and its free list)
    if (m == "corpses_alive") { out = w.gas().stats().alive; return true; }
    if (m == "corpses_decaying") { out = w.gas().stats().decaying; return true; }
    if (m == "corpses_decayed") { out = w.gas().stats().decayed; return true; }
    if (m == "corpses_freed") { out = w.gas().stats().freed; return true; }
    if (m == "gibs_used") { out = w.gas().stats().gibs; return true; }
    if (m == "gibs_decaying") { out = w.gas().stats().gibsDecaying; return true; }
    if (m == "gibs_decayed") { out = w.gas().stats().gibsDecayed; return true; }
    if (m == "decay_maxjump") { out = w.gas().stats().maxJump; return true; }
    if (m == "decay_nan") { out = w.gas().stats().nan; return true; }
    if (m == "decay_dropped") { out = w.gas().stats().dropped; return true; }
    if (m == "game_days") { out = w.gas().gameDays(); return true; }
    if (m == "corpse_slots") { out = w.app() ? (double)w.app()->sim.stats().corpses : 0.0; return true; }
    if (m == "corpse_free") { out = w.app() ? (double)w.app()->sim.stats().corpsesFree : 0.0; return true; }
    if (m == "fire_cells") { out = w.gas().stats().fireCells; return true; }
    if (m == "gas_damage") { out = w.gas().gasDamage(); return true; }
    if (m == "ground_fire_rays") { out = (double)w.gas().groundFireRays(); return true; }
    if (m == "flame_sprays") { out = (double)w.flameAI().sprays(); return true; }
    if (m == "flame_trips") { out = (double)w.flameAI().trips(); return true; }
    if (m == "fuel_used") { out = (double)w.flameAI().fuelUsed(); return true; }
    if (m == "flame_blocked") { out = (double)w.flameAI().blocked(); return true; }
    if (m == "flame_repositions") { out = (double)w.flameAI().repositions(); return true; }
    if (m == "flame_exposed_picks") { out = (double)w.flameAI().exposedPicks(); return true; }   // WS D: piles gassing soldiers first
    if (m == "flame_wall_trips") { out = (double)w.flameAI().wallTrips(); return true; }
    if (m == "zombies_live") { out = w.app() ? (double)w.app()->sim.stats().live : 0.0; return true; }
    if (m == "delivered") { out = 0; for (size_t t = 0; t < kAmmoTypes; ++t) out += (double)w.logistics().roundsDelivered((AmmoType)t); return true; }
    if (m == "squad") {
        double nn;
        if (k + 1 >= a.size() || !num(a[k], nn)) { err = "squad N <field>"; return false; }
        ++k;
        const Squad* s = squadN(w, (int)nn);
        const std::string fld = a[k++];
        if (!s) { err = "no squad " + std::to_string((int)nn); return false; }
        out = 0;
        if (fld == "size") { out = (double)s->members.size(); return true; }
        if (fld == "deploying") { out = s->deploying ? 1 : 0; return true; }
        if (fld == "gas") { out = (s->flags & SQ_GAS) ? 1 : 0; return true; }
        if (fld == "noammo") { out = (s->flags & SQ_OUT_OF_AMMO) ? 1 : 0; return true; }   // r16 #16: the HUD "No ammo"
        if (fld == "lowammo") { out = (s->flags & SQ_LOW_AMMO) ? 1 : 0; return true; }   // 14d: a member stands in corpse gas
        if (fld == "nosupply") {   // r19 #4: the red "no ammo in reach" badge test (GameUI pin / HudBar noSupplyInReach)
            const GameContext& c = w.context();
            V3 m{};
            int n = 0;
            for (const SoldierId& q : s->members) if (P.valid(q) && P.alive(q.index)) { m = m + P.pos[q.index]; ++n; }
            const SoldierClass cls = c.cfg->squad[(size_t)s->type].cls;
            out = n && c.logistics && !c.logistics->findNearest(c, m * (1.f / (float)n), ammoOf(cls), c.cfg->soldier[(size_t)cls].resupplySearchRadius).valid() ? 1 : 0;
            return true;
        }
        if (fld == "has_runner") { out = s->runner.valid() && P.valid(s->runner) && P.alive(s->runner.index) ? 1 : 0; return true; }
        if (fld == "ammo_start") { out = s->id.index < w.squadStarts().size() ? w.squadStarts()[s->id.index].ammo : 0; return true; }
        if (fld == "dist" || fld == "maxdist") {
            if (k + 1 >= a.size()) { err = "dist X Z"; return false; }
            const float x = f(a, k), z = f(a, k + 1);
            k += 2;
            double sum = 0, mx = 0;
            int n = 0;
            for (const SoldierId& m2 : s->members)
                if (P.valid(m2) && P.alive(m2.index)) {
                    const double d = std::hypot(P.pos[m2.index].x - x, P.pos[m2.index].z - z);
                    sum += d; mx = std::max(mx, d); ++n;
                }
            out = fld == "dist" ? (n ? sum / n : 1e9) : (n ? mx : 1e9);
            return true;
        }
        for (const SoldierId& m2 : s->members) {
            if (!P.valid(m2)) continue;
            const uint32_t i = m2.index;
            const bool al = P.alive(i);
            if (fld == "alive") out += al ? 1 : 0;
            else if (fld == "ammo") out += al ? P.mag[i] + P.reserve[i] + P.carry[i] : 0;   // incl. an ammo runner's load
            else if (fld == "mag") out += al ? P.mag[i] : 0;
            else if (fld == "dry") out += al && P.mag[i] + P.reserve[i] + P.carry[i] == 0 ? 1 : 0;   // owner r21: living members at 0|0
            else if (fld == "reserve") out += al ? P.reserve[i] : 0;
            else if (fld == "health") out += al ? P.health[i] : 0;
            else if (fld == "parachuted") out += w.deploy().parachuted(m2) ? 1 : 0;
            else if (fld == "y") out += P.pos[i].y;
            else if (fld == "stamina") out += al ? P.stamina[i] : 0;
            else if (fld == "carry") out += al ? P.carry[i] : 0;
            else if (fld == "total") out += al ? P.mag[i] + P.reserve[i] + P.carry[i] : 0;   // rounds incl. the runner's load
            else if (fld == "resupplying") out += al && (P.state[i] == SoldierState::Resupplying || P.state[i] == SoldierState::Collecting) ? 1 : 0;
            else if (fld == "running") out += al && P.running[i] ? 1 : 0;
            else if (fld == "wounded") out += al && P.wounded[i] ? 1 : 0;
            else if (fld == "speed") out += al ? std::hypot(P.vel[i].x, P.vel[i].z) : 0;
            else if (fld == "engaging") out += al && P.state[i] == SoldierState::Engaging ? 1 : 0;   // sum of feet heights (one sniper: his height)
            else if (fld == "switches") out += P.targetSwitches[i];   // target switches (all members, dead included)
            else if (fld == "rounds") out += P.rounds[i];             // rounds fired by the squad
            else if (fld == "inside") {               // bodies inside geometry: below the surface, or a wall through the body
                const NavGrid* nav = w.context().nav;
                if (!nav || !nav->ready()) continue;
                const V3 q = P.pos[i];
                bool in = q.y < nav->surface(q.x, q.z) - 0.2f || std::fabs(q.y - nav->surface(q.x, q.z)) > 0.6f;
                for (int d = 0; d < 8 && !in; ++d)
                    in = nav->surface(q.x + std::cos(d * 0.785398f) * 0.3f, q.z + std::sin(d * 0.785398f) * 0.3f) > q.y + 1.0f;
                out += in ? 1 : 0;
            } else if (fld == "rooftop") {            // on a surface more than 2.5 m above the lowest ground within 15 m
                const NavGrid* nav = w.context().nav;
                if (!nav || !nav->ready()) continue;
                const V3 q = P.pos[i];
                float g = q.y;
                for (int d = 0; d < 16; ++d) for (float r : {6.f, 10.f, 15.f}) g = std::min(g, nav->surface(q.x + std::cos(d * 0.3927f) * r, q.z + std::sin(d * 0.3927f) * r));
                out += q.y - g > 2.5f && nav->walkable(q.x, q.z) ? 1 : 0;
            }
            else { err = "unknown squad field " + fld; return false; }
        }
        return true;
    }
    if (m == "supply") {
        double nn;
        if (k + 1 >= a.size() || !num(a[k], nn)) { err = "supply N <field>"; return false; }
        ++k;
        const SupplyPoint* p = supplyN(w, (int)nn);
        const std::string fld = a[k++];
        if (!p) { err = "no supply point " + std::to_string((int)nn); return false; }
        if (fld == "stock") out = p->total();
        else if (fld == "initial") out = p->initialTotal;
        else if (fld == "delivered") out = p->initialTotal - p->total();
        else if (fld == "landed") out = p->landed ? 1 : 0;
        else if (fld == "usable") { out = 0; for (size_t q = 0; q < p->slotOk.size(); ++q) out += p->slotOk[q] ? 1 : 0; }   // r19 #5: free sides
        else if (fld == "slots") out = (double)p->slots.size();
        else if (fld == "users") { out = 0; for (const SoldierId& u : p->slotUser) out += u.valid() ? 1 : 0; }
        else { err = "unknown supply field " + fld; return false; }
        return true;
    }
    if (fortMetric(w, m, a, k, out, err)) return err.empty();   // B2 metrics (FortScript.cpp)
    if (progressionMetric(w, m, a, k, out, err)) return err.empty();   // R16 progression / economy / sirens (Progression.cpp)
    if (buildingMetric(w, m, a, k, out, err)) return err.empty();   // B3a metrics (BuildingGame.cpp)
    if (verticalMetric(w, m, a, k, out, err)) return err.empty();   // B3b metrics (VerticalScript.cpp)
    if (structureMetric(w, m, a, k, out, err)) return err.empty();   // 14e metrics (StructuresGame.cpp)
    if (soakMetric(w, m, a, k, out, err)) return err.empty();        // QA soak (SoakScript.cpp)
    if (soldierZombieMetric(w, m, a, k, out, err)) return err.empty();
    if (giantsCoreMetric(w, m, a, k, out, err)) return err.empty();   // Giants (GiantScript.cpp; G2 / G3 metrics chain from it)
    if (runnerMetric(w, m, a, k, out, err)) return err.empty();   // R20 runner zombies (RunnerScript.cpp)   // R19 #2 soldier zombies (SoldierZombieScript.cpp)
    if (giantFxMetric(w, m, a, k, out, err)) return err.empty();     // [GIANT FX] giant_pools / giant_pool_damage / giant_fx KIND
    if (vehicleMetric(w, m, a, k, out, err)) return err.empty();     // [VEHICLES HOOK] 14f metrics (VehiclesGame.cpp)
    if (giantMetric(w, m, a, k, out, err)) return err.empty();       // [GIANT ASSETS] giant_* metrics (GiantsGame.cpp)
    if (abilityMetric(w, m, a, k, out, err)) return err.empty();     // R20 abilities (Abilities.cpp)
    if (roofMetric(w, m, a, k, out, err)) return err.empty();       // 14e rooftop metrics (RoofScript.cpp)
    if (buildingHordeMetric(w, m, a, k, out, err)) return err.empty();   // R16 #13 (BuildingHorde.cpp)
    err = "unknown metric " + m;
    return false;
}

void GameScript::expect(GameWorld& w, const ScriptLine& L) {
    const Economy& eco = w.economy();
    const BalanceConfig& cfg = w.config();
    auto report = [&](bool ok, const std::string& what) {
        if (ok) ++passes_; else ++failures_;
        std::printf("  [%s] t=%6.1f line %d: expect %s\n", ok ? "PASS" : "FAIL", w.context().time, L.line, what.c_str());
        std::fflush(stdout);
    };
    std::string text;
    for (const std::string& s : L.args) text += s + " ";
    if (!L.args.empty() && L.args[0] == "funding_reward_matches_kills") {
        // GAME_DESIGN 2a: a kill pays killReward x a factor in (0, 1] (diminishing returns, supply zone), so the rewards
        // lie between kills x reward x the lowest possible factor and kills x reward, and are paid whenever kills are
        double exp = 0, low = 0;
        const double n = (double)eco.kills();
        for (int c = 0; c < 3; ++c) exp += (double)eco.killsByCause((KillCause)c) * cfg.economy.killReward[(size_t)c];
        low = exp * Economy::bountyFactor(cfg.economy, n, false);
        const double got = eco.totalByKind(LedgerKind::KillReward);
        char b[200];
        std::snprintf(b, sizeof(b), "%s(rewards %.1f within kills %llu x reward x factor: %.1f .. %.1f)", text.c_str(), got, (unsigned long long)eco.kills(), low, exp);
        report(got <= exp + 1e-6 && got >= low - 1e-6 && (exp <= 0 || got > 0), b);
        return;
    }
    if (!L.args.empty() && L.args[0] == "ledger_balanced") {
        double sum = eco.pendingPassive();
        for (const LedgerEntry& e : eco.ledger()) sum += e.amount;
        char b[160];
        std::snprintf(b, sizeof(b), "%s(funding %.3f == ledger %.3f)", text.c_str(), eco.funding(), sum);
        report(std::fabs(sum - eco.funding()) < 1e-6 * std::max(1.0, std::fabs(sum)) + 1e-6, b);
        return;
    }
    if (!L.args.empty() && L.args[0] == "no_duplicate_rewards") {
        size_t rewards = 0;
        for (const LedgerEntry& e : eco.ledger()) rewards += e.kind == LedgerKind::KillReward && e.what.rfind("kill", 0) == 0 && e.what.find("overflow") == std::string::npos ? 1 : 0;
        uint64_t paidKills = 0;
        for (int c = 0; c < 3; ++c) paidKills += cfg.economy.killReward[(size_t)c] != 0 ? eco.killsByCause((KillCause)c) : 0;
        char b[160];
        std::snprintf(b, sizeof(b), "%s(reward entries %zu, paid kills %llu, duplicates dropped %llu)", text.c_str(), rewards,
                      (unsigned long long)paidKills, (unsigned long long)eco.duplicatesDropped());
        report(rewards <= paidKills, b);
        return;
    }
    size_t k = 0;
    double lhs = 0, rhs = 0;
    std::string err;
    auto sum = [&](double& out) {   // metric (+|- metric)*
        if (!metric(w, L.args, k, out, err)) return false;
        while (k < L.args.size() && (L.args[k] == "+" || L.args[k] == "-")) {
            const bool plus = L.args[k++] == "+";
            double v = 0;
            if (!metric(w, L.args, k, v, err)) return false;
            out += plus ? v : -v;
        }
        return true;
    };
    if (!sum(lhs)) { report(false, text + "(" + err + ")"); return; }
    if (k >= L.args.size()) { report(false, text + "(missing operator)"); return; }
    const std::string op = L.args[k++];
    if (!sum(rhs)) { report(false, text + "(" + err + ")"); return; }
    bool ok;
    if (op == "==") ok = std::fabs(lhs - rhs) < 1e-6;
    else if (op == "!=") ok = std::fabs(lhs - rhs) >= 1e-6;
    else if (op == ">=") ok = lhs >= rhs - 1e-9;
    else if (op == "<=") ok = lhs <= rhs + 1e-9;
    else if (op == ">") ok = lhs > rhs;
    else if (op == "<") ok = lhs < rhs;
    else { report(false, text + "(bad operator " + op + ")"); return; }
    char b[96];
    std::snprintf(b, sizeof(b), "(%g %s %g)", lhs, op.c_str(), rhs);
    report(ok, text + b);
}

bool GameScript::tick(GameWorld& world, double time) {
    soakTick(world);        // QA soak: per-day CPU columns (SoakScript.cpp)
    roofWatchTick(world);   // 14e: idle rooftop soldiers vs the roof edge (after `roofwatch`)
    soldierZombieTick(world);   // R19 #2: firetest / szprobe
    runnerTick(world);          // R20: rprobe / rclips / rkill
    while (!ended_ && next_ < lines_.size() && lines_[next_].at <= time + 1e-9) {
        const ScriptLine& L = lines_[next_++];
        const std::vector<std::string>& a = L.args;
        CommandQueue& q = world.commands();
        AppState* app = world.app();
        auto bad = [&](const char* what) { std::printf("  [FAIL] line %d: %s\n", L.line, what); ++failures_; };
        if (L.verb == "end") {
            ended_ = true;
            std::printf("game script: %d passed, %d failed (t=%.1f s, %llu ticks)\n", passes_, failures_, time, (unsigned long long)world.ticks());
        } else if (L.verb == "spawn") {
            if (a.size() < 3) { bad("spawn COUNT X Z [RADIUS]"); continue; }
            Command c; c.type = CommandType::Spawn; c.count = std::atoi(a[0].c_str()); c.pos = {f(a, 1), 0, f(a, 2)}; c.facing = f(a, 3, 10.f);
            q.push(c);
        } else if (L.verb == "buy") {
            if (a.size() < 3) { bad("buy rifle|mg|sniper X Z"); continue; }
            Command c; c.type = CommandType::BuySquad;
            c.squadType = a[0] == "mg" ? SquadType::MachineGun : a[0] == "sniper" ? SquadType::Sniper : a[0] == "engineer" ? SquadType::Engineer
                          : a[0] == "flamethrower" || a[0] == "flame" ? SquadType::Flamethrower : SquadType::Rifle;
            c.pos = {f(a, 1), 0, f(a, 2)};
            q.push(c);
        } else if (L.verb == "move" || L.verb == "stop") {
            const Squad* s = a.empty() ? nullptr : squadN(world, std::atoi(a[0].c_str()));
            if (!s || (L.verb == "move" && a.size() < 3)) { bad("move N X Z [run] / stop N (no such squad)"); continue; }
            Command c; c.type = L.verb == "move" ? CommandType::Move : CommandType::Stop; c.squads = {s->id};
            if (L.verb == "move") {
                c.pos = {f(a, 1), 0, f(a, 2)};
                if (world.context().nav && world.context().nav->ready()) c.pos.y = world.context().nav->surface(c.pos.x, c.pos.z);
                c.run = a.size() > 3 && a[3] == "run";
                c.walk = a.size() > 3 && a[3] == "walk";
                const SoldierPool& P = *world.context().soldiers;
                V3 cen{}; int n = 0;
                for (const SoldierId& m : s->members) if (P.valid(m) && P.alive(m.index)) { cen = cen + P.pos[m.index]; ++n; }
                if (n) { cen = cen * (1.f / n); c.facing = std::atan2(c.pos.x - cen.x, c.pos.z - cen.z); }
            }
            q.push(c);
        } else if (L.verb == "repairvehicle") {   // r17: repairvehicle K: engineers ordered to repair vehicle K (1-based)
            const int k = a.empty() ? 0 : std::atoi(a[0].c_str());
            if (k < 1 || k > (int)world.vehicles().all().size()) { bad("repairvehicle K"); continue; }
            Command c; c.type = CommandType::RepairVehicle; c.pos = world.vehicles().all()[(size_t)k - 1].pos; q.push(c);
        } else if (L.verb == "flamecone") {   // TEST HOOK (r18 #6): flamecone X Z: a 1 s flame cone onto X Z (ground fire)
            if (a.size() < 2) { bad("flamecone X Z | flamecone squad N"); continue; }
            float x = f(a, 0), z = f(a, 1);
            if (a[0] == "squad") {   // onto the first alive member of squad N, wherever he stands
                const Squad* sq = squadN(world, std::atoi(a[1].c_str()));
                const SoldierPool& SP = *world.context().soldiers;
                if (sq) for (const SoldierId& m : sq->members) if (SP.valid(m) && SP.alive(m.index)) { x = SP.pos[m.index].x; z = SP.pos[m.index].z; break; }
            }
            const float y = world.context().nav && world.context().nav->ready() ? world.context().nav->surface(x, z) : 0.f;
            FlameCone c;
            c.origin = {x - 3.f, y + 1.4f, z};
            V3 d{3.f, -1.2f, 0.f};
            const float l = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            c.dir = d * (1.f / l); c.range = 6.f; c.coneDeg = 18.f; c.seconds = 1.f; c.shooterPacked = 0;
            world.gas().queueFlame(c);
        } else if (L.verb == "blast") {   // TEST HOOK (r18 #6): blast X Z [SCALE]: an explosion there (horde + soldiers)
            if (a.size() < 2) { bad("blast X Z [SCALE]"); continue; }
            const V3 p{f(a, 0), world.context().nav && world.context().nav->ready() ? world.context().nav->surface(f(a, 0), f(a, 1)) : 0.f, f(a, 1)};
            if (world.context().horde) world.context().horde->requestExplosion(p, f(a, 2, 1.f));
            world.combat().addBlast(p, f(a, 2, 1.f));
        } else if (L.verb == "cue") {   // [SOUND HOOK] TEST HOOK (R20 sounds): cue KIND X Z [INTENSITY] [VX VZ] [SECONDS]
            static const std::pair<const char*, AudioCueKind> kR20Cues[] = {   // pushes one AudioCue (BomberFlyover: 22 m up)
                {"TurretShot", AudioCueKind::TurretShot}, {"RunnerShriek", AudioCueKind::RunnerShriek},
                {"RunnerFootfall", AudioCueKind::RunnerFootfall}, {"BomberFlyover", AudioCueKind::BomberFlyover},
                {"BombWhistle", AudioCueKind::BombWhistle}, {"BombBlast", AudioCueKind::BombBlast},
                {"IncendiaryBlast", AudioCueKind::IncendiaryBlast}, {"FirePool", AudioCueKind::FirePool},
                {"RunnerBite", AudioCueKind::RunnerBite},
                // giants (docs/AUDIO.md "Giants")
                {"GiantStepHulk", AudioCueKind::GiantStepHulk}, {"GiantStepBehemoth", AudioCueKind::GiantStepBehemoth},
                {"GiantStepColossus", AudioCueKind::GiantStepColossus}, {"GiantRoarHulk", AudioCueKind::GiantRoarHulk},
                {"GiantRoarBehemoth", AudioCueKind::GiantRoarBehemoth}, {"GiantRoarColossus", AudioCueKind::GiantRoarColossus},
                {"GiantSlamHulk", AudioCueKind::GiantSlamHulk}, {"GiantSlamBehemoth", AudioCueKind::GiantSlamBehemoth},
                {"GiantSlamColossus", AudioCueKind::GiantSlamColossus}, {"GiantFallHulk", AudioCueKind::GiantFallHulk},
                {"GiantFallBehemoth", AudioCueKind::GiantFallBehemoth}, {"GiantFallColossus", AudioCueKind::GiantFallColossus},
                {"GiantSacBurst", AudioCueKind::GiantSacBurst}, {"GiantDrip", AudioCueKind::GiantDrip},
                {"GiantHit", AudioCueKind::GiantHit}, {"GiantCoreBurst", AudioCueKind::GiantCoreBurst},
                {"GiantPool", AudioCueKind::GiantPool}};
            const AudioCueKind* kind = nullptr;
            for (const auto& [n, k] : kR20Cues) if (!a.empty() && a[0] == n) kind = &k;
            if (!kind || a.size() < 3 || !world.context().events) { bad("cue KIND X Z [INTENSITY] [VX VZ] [SECONDS] (R20 / giant cue kinds)"); continue; }
            const float x = f(a, 1), z = f(a, 2);
            float y = world.context().nav && world.context().nav->ready() ? world.context().nav->surface(x, z) : 0.f;
            if (*kind == AudioCueKind::BomberFlyover) y += 22.f;
            AudioCue c{*kind, {x, y, z}, f(a, 3, 1.f)};
            c.vel = {f(a, 4), 0.f, f(a, 5)}; c.seconds = f(a, 6);
            world.context().events->cues.push_back(c);
        } else if (L.verb == "shootcar" || L.verb == "takefuel") {   // r16 #15: shootcar|takefuel N X Z (the right-click car menu)
            const Squad* s = a.size() < 3 ? nullptr : squadN(world, std::atoi(a[0].c_str()));
            if (!s) { bad("shootcar|takefuel N X Z"); continue; }
            Command c; c.type = L.verb == "shootcar" ? CommandType::ShootCar : CommandType::TakeFuel; c.squads = {s->id}; c.pos = {f(a, 1), 0, f(a, 2)};
            q.push(c);
        } else if (L.verb == "airdrop") {
            if (a.size() < 2) { bad("airdrop X Z"); continue; }
            Command c; c.type = CommandType::BuyAirdrop; c.pos = {f(a, 0), 0, f(a, 1)}; q.push(c);
        } else if (L.verb == "container") {
            if (a.size() < 2) { bad("container X Z [YAW]"); continue; }
            Command c; c.type = CommandType::BuyContainer; c.pos = {f(a, 0), 0, f(a, 1)}; c.facing = f(a, 2); q.push(c);
        } else if (L.verb == "select") {
            Command c; c.type = CommandType::Select;
            for (const std::string& s : a) if (const Squad* sq = squadN(world, std::atoi(s.c_str()))) c.squads.push_back(sq->id);
            q.push(c);
            world.ui().selection().squads = c.squads;
        } else if (L.verb == "preview") {
            if (!a.empty() && a[0] == "off") { world.ui().clearForcedPreview(); continue; }
            if (a.size() < 3) { bad("preview rifle|mg|sniper|container|airdrop X Z | preview off"); continue; }
            const Tool t = a[0] == "mg" ? Tool::BuyMG : a[0] == "sniper" ? Tool::BuySniper : a[0] == "container" ? Tool::PlaceContainer
                         : a[0] == "airdrop" ? Tool::Airdrop : Tool::BuyRifle;
            V3 p{f(a, 1), 0, f(a, 2)};
            if (world.context().nav && world.context().nav->ready()) p.y = world.context().nav->surface(p.x, p.z);
            world.ui().forcePreview(t, p);
        } else if (L.verb == "ui") {   // HUD 2 verbs (no UI pixel coordinates in scripts)
            //   ui action ID | ui tab units|structures|supplies|engineering|vehicles | ui tip ID|off | ui hover X Z|off
            if (!app || a.empty()) { bad("ui action ID | ui tab NAME | ui tip ID|off | ui hover X Z|off"); continue; }
            GameUI& ui = world.ui();
            if (a[0] == "hud" && a.size() >= 2) {   // ui hud off|on: hide / show the whole HUD (as F1)
                app->hideHud = a[1] == "off";
            } else if (a[0] == "action" && a.size() >= 2) {
                if (!ui.invokeAction(*app, world.context(), q, a[1])) bad("ui action: unknown id");
            } else if (a[0] == "tab" && a.size() >= 2) {
                int c = -1;
                for (int k = 0; k < (int)UiCategory::Count; ++k) {
                    std::string n = uiCategoryName((UiCategory)k);
                    for (char& ch : n) ch = (char)std::tolower((unsigned char)ch);
                    if (n == a[1]) c = k;
                }
                if (c < 0) { bad("ui tab: unknown category"); continue; }
                ui.setCategory((UiCategory)c);
            } else if (a[0] == "tip" && a.size() >= 2) ui.forceTip = a[1] == "off" ? std::string() : a[1];
            else if (a[0] == "seat" && a.size() >= 2) ui.pickSeat(std::atoi(a[1].c_str()));   // Humvee unload picker (captures)
            else if (a[0] == "loading" && a.size() >= 2) ui.loadingForce = (float)std::atof(a[1].c_str());   // loading screen capture
            else if (a[0] == "follow" && a.size() >= 2) {   // ui follow N: as a double-click on squad N (R19 #12)
                if (const Squad* q = squadN(world, std::atoi(a[1].c_str()))) ui.followSquad(*q);
            } else if (a[0] == "r20stub" && a.size() >= 2) { ui.r20Stub = a[1] == "on";   // R20 HUD preview stub data (captures)
            } else if (a[0] == "giant" && a.size() >= 2 && a[1] == "off") { ui.giantStub.clear();   // giants HUD preview stubs
            } else if (a[0] == "giant" && a.size() >= 7) {   // ui giant ID TIER X Z HPFRAC SACS: add / update a preview giant (HUD captures)
                UiGiant g; g.id = std::atoi(a[1].c_str()); g.tier = std::clamp(std::atoi(a[2].c_str()), 1, 3);
                static const char* kN[] = {"Hulk", "Behemoth", "Colossus"}; static const float kH[] = {5.25f, 10.5f, 21.f}, kHp[] = {400.f, 1500.f, 6000.f}; static const int kS[] = {7, 12, 19};
                g.name = kN[g.tier - 1]; g.height = kH[g.tier - 1]; g.hpMax = kHp[g.tier - 1];
                g.pos = {(float)std::atof(a[3].c_str()), 0.f, (float)std::atof(a[4].c_str())};
                if (const NavGrid* nv = world.context().nav; nv && nv->ready()) g.pos.y = nv->surface(g.pos.x, g.pos.z);
                g.hp = g.hpMax * std::clamp((float)std::atof(a[5].c_str()), 0.f, 1.f); g.sacsMax = kS[g.tier - 1]; g.sacs = std::clamp(std::atoi(a[6].c_str()), 0, g.sacsMax);
                g.dying = a.size() >= 8 && a[7] == "dying";
                bool found = false; for (UiGiant& x : ui.giantStub) if (x.id == g.id) { x = g; found = true; }
                if (!found) ui.giantStub.push_back(g);
            } else if (a[0] == "gameover") ui.forceGameOver();   // the game-over screen now (captures)
            else if (a[0] == "endgame" && a.size() >= 2) ui.enableEndgame(a[1] == "on");   // the loss rule shows its screen headless
            else if (a[0] == "gfx" && a.size() >= 2) ui.forceGfx(std::atoi(a[1].c_str()));   // Settings graphics preset 0..3
            else if (a[0] == "colourblind" && a.size() >= 2) hs::setColourBlind(a[1] == "on");
            else if (a[0] == "speed" && a.size() >= 2) {   // ui speed 0|1|2|4: as the top-right buttons (0 pauses; 4 = fast clicked twice)
                const int v = std::atoi(a[1].c_str());
                if (v <= 0) app->paused = true; else { app->paused = false; app->simSpeed = (float)v; }
            }   // the colour-blind status palette (captures)
            else if (a[0] == "tips" && a.size() >= 2) ui.forceTips(a[1] == "on");   // first-play tips in headless captures
            else if (a[0] == "menu" && a.size() >= 2) {   // ui menu pause|settings|keys|off (captures; sim keeps running)
                if (a[1] == "main") ui.openMainMenu();   // ui menu main: the main menu (headless captures)
                else if (a[1] == "howto") ui.openMenu(3);   // the How to play page
                else if (a[1] == "newgame") { ui.openMainMenu(); ui.openMenuConfirm(2); }   // the main menu with the New game confirm open
                else ui.openMenu(a[1] == "pause" ? 0 : a[1] == "settings" ? 1 : a[1] == "keys" ? 2 : -1);
            } else if (a[0] == "hover" && a.size() >= 2) {
                if (a[1] == "off") { ui.forceHover = false; ui.clearForcedPreview(); continue; }
                V3 p{f(a, 1), 0, f(a, 2)};
                const bool exact = a.size() >= 4 && a[3] == "exact";   // ui hover X Z exact: no snap onto a parked vehicle
                const uint32_t v = exact ? UINT32_MAX : app->vehicles.parkedAt(p.x, p.z, 8.f);   // snap onto the nearest parked vehicle (8 m)
                if (v != UINT32_MAX) { float hx, hz, yaw; app->vehicles.groundBox(v, p.x, p.z, hx, hz, yaw); }
                if (world.context().nav && world.context().nav->ready()) p.y = world.context().nav->surface(p.x, p.z);
                ui.forcePreview(Tool::Select, p);
                ui.forceHover = true;
            } else if (a[0] == "wheel" && a.size() >= 2) {   // ui wheel N [shift]: a real mouse-wheel event (R18: rotation)
                if (a.size() >= 3 && a[2] == "shift") SDL_SetModState(SDL_KMOD_LSHIFT);
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_WHEEL;
                e.wheel.y = f(a, 1);
                world.handleEvent(*app, e);
                SDL_SetModState(SDL_KMOD_NONE);
            } else if (a[0] == "carclick" && a.size() >= 3) {   // ui carclick X Z [right]: a real click on the parked car
                V3 p{f(a, 1), 0, f(a, 2)};                        // nearest X Z (8 m) -> its car menu (R18 #17)
                const uint32_t v = app->vehicles.parkedAt(p.x, p.z, 8.f);
                if (v == UINT32_MAX) { bad("ui carclick: no parked vehicle there"); continue; }
                float hx, hz, yaw; app->vehicles.groundBox(v, p.x, p.z, hx, hz, yaw);
                if (world.context().nav && world.context().nav->ready()) p.y = world.context().nav->surface(p.x, p.z);
                float sx, sy;
                if (!GameUI::worldToScreen(*app, p, sx, sy)) { bad("ui carclick: car not on screen"); continue; }
                const bool right = a.size() >= 4 && a[3] == "right";
                SDL_Event e{};
                e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                e.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
                e.button.x = sx; e.button.y = sy;
                world.handleEvent(*app, e);
                e.type = SDL_EVENT_MOUSE_BUTTON_UP;
                world.handleEvent(*app, e);
            } else if (a[0] == "hoverclick" && a.size() >= 4) {   // ui hoverclick X Z N: click entry N of the hover menu there
                V3 p{f(a, 1), 0, f(a, 2)};
                if (world.context().nav && world.context().nav->ready()) p.y = world.context().nav->surface(p.x, p.z);
                std::string why;
                const std::string lab = ui.clickHoverEntry(*app, world.context(), q, p, (size_t)std::max(0, std::atoi(a[3].c_str())), &why);
                std::printf("[script] hoverclick '%s'%s%s\n", lab.c_str(), why.empty() ? "" : " refused: ", why.c_str());
                if (lab.empty()) bad("ui hoverclick: no hover menu entry there");
            } else if (a[0] == "rotate" && a.size() >= 2) {   // ui rotate DEG: Q / E / wheel on a rotatable targeting (R18 #19)
                if (!ui.rotateTarget(*app, world.context(), q, f(a, 1) * 3.14159265f / 180.f)) bad("ui rotate: no rotatable placement active");
            } else if ((a[0] == "target" || a[0] == "place") && a.size() >= 3) {   // ui target X Z: the cursor there (preview);
                V3 p{f(a, 1), 0, f(a, 2)};                                            // ui place X Z: a placement click there
                if (world.context().nav && world.context().nav->ready()) p.y = world.context().nav->surface(p.x, p.z);
                if (a[0] == "target") ui.forcePreview(ui.tool(), p);
                else { ui.clearForcedFlag(); ui.placeAt(*app, world.context(), p, q); }
            } else bad("ui: unknown sub-verb");
        } else if (L.verb == "camera") {
            if (!app || a.size() < 2) { bad("camera X Z [YAW PITCH DIST]"); continue; }
            app->camera.setImmediate({f(a, 0), 0.f, f(a, 1)}, f(a, 2, app->camera.yaw()), f(a, 3, app->camera.pitch()), f(a, 4, app->camera.distance()));
        } else if (L.verb == "fly") {   // R21: fly X Z SECONDS [YAW PITCH DIST]: the camera glides there (per frame, eased)
            if (!app || a.size() < 3) { bad("fly X Z SECONDS [YAW PITCH DIST]"); continue; }
            AppState::FlyCam& fc = app->fly;
            fc.active = true;
            fc.t = 0;
            fc.dur = std::max(0.01f, f(a, 2));
            fc.a = app->camera.target();
            fc.b = {f(a, 0), fc.a.y, f(a, 1)};
            fc.yaw0 = app->camera.yaw(); fc.pitch0 = app->camera.pitch(); fc.dist0 = app->camera.distance();
            fc.yaw1 = f(a, 3, fc.yaw0); fc.pitch1 = f(a, 4, fc.pitch0); fc.dist1 = f(a, 5, fc.dist0);
        } else if (L.verb == "perf") {   // R21: perf begin TAG [render] | perf end (per-frame section timers, App::frame)
            if (!app || a.empty()) { bad("perf begin TAG [render] | perf end"); continue; }
            if (a[0] == "begin") {
                app->flyPerf.on = true;
                app->flyPerf.tag = a.size() > 1 ? a[1] : "fly";
                app->flyPerf.render = a.size() > 2 && a[2] == "render";
                app->flyPerf.rows.clear();
            } else {
                app->flyPerf.report();
                app->flyPerf.on = app->flyPerf.render = false;
            }
        } else if (L.verb == "corpses") {   // 14d: N corpses (settling bodies) in a square of half size R around X Z
            if (!app || a.size() < 3) { bad("corpses N X Z [R]"); continue; }
            const float r = f(a, 3, 1.5f);
            app->sim.requestSpawnCorpses({f(a, 1) - r, f(a, 2) - r, f(a, 1) + r, f(a, 2) + r}, (uint32_t)std::atoi(a[0].c_str()));
        } else if (L.verb == "corpsespot") {   // 14e test: N corpses at the street spot nearest X Z that is right against a
            // building wall ("wall") or between two parked cars / obstacles ("cars"); prints the spot
            const GameContext& ctx = world.context();
            if (!app || !ctx.nav || !ctx.nav->ready() || a.size() < 4) { bad("corpsespot wall|cars N X Z"); continue; }
            const NavGrid& nav = *ctx.nav;
            const bool wall = a[0] == "wall";
            const float cx = f(a, 2), cz = f(a, 3), cs = nav.cell();
            float best = 1e9f;
            V3 spot;
            for (float dz = -40.f; dz <= 40.f; dz += cs)
                for (float dx = -40.f; dx <= 40.f; dx += cs) {
                    const float x = cx + dx, z = cz + dz, d2 = dx * dx + dz * dz;
                    if (d2 >= best || !nav.walkable(x, z)) continue;
                    const float g = nav.surface(x, z);
                    if (std::fabs(g - app->vehicles.groundAt(x, z)) > 0.3f) continue;   // street level
                    bool ok = false;
                    if (wall) {
                        for (int k = 0; k < 4 && !ok; ++k) {
                            const float ox = k == 0 ? 1.f : k == 1 ? -1.f : 0.f, oz = k == 2 ? 1.f : k == 3 ? -1.f : 0.f;
                            ok = nav.surface(x + ox * 1.1f, z + oz * 1.1f) > g + 3.f;
                        }
                    } else {
                        auto car = [&](float px, float pz) { const float h = app->vehicles.solidAt(px, pz) - g; return h > 0.8f && h < 2.6f; };
                        for (int k = 0; k < 2 && !ok; ++k) {
                            const float ox = k == 0 ? 1.f : 0.f, oz = k == 0 ? 0.f : 1.f;
                            for (float r1 = 0.8f; r1 <= 1.6f && !ok; r1 += 0.4f)
                                ok = car(x + ox * r1, z + oz * r1) && car(x - ox * r1, z - oz * r1);
                        }
                    }
                    if (ok) { best = d2; spot = {x, g, z}; }
                }
            if (best > 1e8f) { bad("corpsespot: no such spot within 40 m"); continue; }
            std::printf("  corpsespot %s at (%.2f %.2f)\n", a[0].c_str(), spot.x, spot.z);
            app->sim.requestSpawnCorpses({spot.x - 0.4f, spot.z - 0.4f, spot.x + 0.4f, spot.z + 0.4f}, (uint32_t)std::atoi(a[1].c_str()));
        } else if (L.verb == "rot") {       // TEST HOOK (scripts only): rot DELAY [RAMP] shortens corpse rot for scenarios
            static RotConfig rc;
            rc = world.config().rot;
            rc.delay = f(a, 0, rc.delay); rc.ramp = f(a, 1, rc.ramp);
            world.gas().configure(rc, world.config().flame);
        } else if (L.verb == "decay") {     // TEST HOOK (scripts only): decay START DAYS [JITTER] overrides R18 #15 decomposition
            static RotConfig rc;
            rc = world.config().rot;
            rc.decayStartDays = f(a, 0, rc.decayStartDays); rc.decayDays = f(a, 1, rc.decayDays); rc.decayJitter = f(a, 2, rc.decayJitter);
            world.gas().configure(rc, world.config().flame);
        } else if (L.verb == "decaylog") {  // R18 #15: one line of decomposition counts (corpse list / free list / body parts)
            const CorpseGas::Stats& g = world.gas().stats();
            const SimStats& ss = app ? app->sim.stats() : SimStats{};
            std::printf("  decay t=%6.1f day %5.2f | corpses stored %u (slots %u, free %u) decaying %u decayed %u burned %u freed %u | "
                        "parts in use %u decaying %u decayed %u | max step %u nan %u settled %u | gas total %.2f\n",
                        world.context().time, world.gas().gameDays(), g.alive, ss.corpses, ss.corpsesFree, g.decaying, g.decayed, g.burned,
                        g.freed, g.gibs, g.gibsDecaying, g.gibsDecayed, g.maxJump, g.nan, g.dropped, g.totalGas);
        } else if (L.verb == "explode") {   // TEST HOOK (scripts only): explode X Z [SCALE] (the existing CrowdSim blast: gore, body parts)
            if (!app || a.size() < 2) { bad("explode X Z [SCALE]"); continue; }
            const float x = f(a, 0), z = f(a, 1);
            const float y = world.context().nav && world.context().nav->ready() ? world.context().nav->surface(x, z) : 0.f;
            app->sim.requestExplosion(x, y + 0.5f, z, f(a, 2, 1.f));
        } else if (L.verb == "noise") {   // a noise source (gunfire-like) at X Z: reach RADIUS m for DURATION s
            if (a.size() < 2) { bad("noise X Z [RADIUS DURATION INTENSITY]"); continue; }
            NoiseEvent n;
            n.pos = {f(a, 0), 0.f, f(a, 1)}; n.radius = f(a, 2, 60.f); n.duration = f(a, 3, 10.f); n.intensity = f(a, 4, 1.f);
            world.combat().addNoise(n);
            world.buildingHorde().noise(n);   // R16 #13
        } else if (L.verb == "shot") {
            if (a.empty()) { bad("shot FILE.png"); continue; }
            shot_ = a[0];
        } else if (L.verb == "clockmark") {   // remember the clock and real time (metric clock_speed)
            if (AppState* ap = world.app()) { clockMarkH_ = ap->renderSettings.tod.hours; clockMarkReal_ = ap->realTime; }
        } else if (L.verb == "log" || L.verb == "squadinfo") {
            const GameContext& ctx = world.context();
            const SoldierPool& P = *ctx.soldiers;
            std::printf("  t=%6.1f funding %.0f (+%.0f/min) kills %llu shots %llu soldiers %zu/%zu squads %zu zombies %u delivered %.0f\n", ctx.time,
                        world.economy().funding(), world.economy().incomePerMinute(), (unsigned long long)world.economy().kills(),
                        (unsigned long long)world.combat().roundsFired(), P.liveCount(), P.capacity(), ctx.squads->squads.size(),
                        app ? app->sim.stats().live : 0u, [&] { double d = 0; for (size_t t = 0; t < kAmmoTypes; ++t) d += (double)world.logistics().roundsDelivered((AmmoType)t); return d; }());
            for (size_t si = 0; si < ctx.squads->squads.size(); ++si) {
                const Squad& s = ctx.squads->squads[si];
                if (L.verb == "squadinfo" && !a.empty() && (int)si + 1 != std::atoi(a[0].c_str())) continue;
                std::printf("    squad %zu (%s %u) alive %d/%zu flags 0x%02x order %s (%.1f %.1f)\n", si + 1, s.type == SquadType::Rifle ? "rifle" : s.type == SquadType::MachineGun ? "mg"
                            : s.type == SquadType::Flamethrower ? "flamethrower" : s.type == SquadType::Engineer ? "engineer" : "sniper",
                            s.number, ctx.squads->aliveMembers(s, P), s.members.size(), s.flags, s.order.active ? "move" : "hold", s.order.dest.x, s.order.dest.z);
                for (const SoldierId& m : s.members) {
                    if (!P.valid(m)) continue;
                    const uint32_t i = m.index;
                    std::printf("      #%u %-9s %-11s pos (%.1f %.1f %.1f) hp %.0f ammo %d|%d runner %d carry %d resume %s\n", i, className(P.cls[i]), stateName(P.state[i]), P.pos[i].x, P.pos[i].y,
                                P.pos[i].z, P.health[i], P.mag[i], P.reserve[i], (int)P.runner[i], P.carry[i], stateName(P.resume[i]));
                }
            }
            for (const SupplyPoint& p : world.logistics().points())
                if (p.alive) std::printf("    supply %s at (%.1f %.1f %.1f) %s stock %d/%d/%d\n", p.kind == SupplyKind::Container ? "container" : "crate", p.pos.x, p.pos.y, p.pos.z,
                                         p.landed ? "landed" : "descending", p.stock[0], p.stock[1], p.stock[2]);
            for (const SupplyPoint& p : world.logistics().points())   // r19 #4/#5: access slots (island, user)
                for (size_t k = 0; p.alive && k < p.slots.size(); ++k) {
                    const NavGrid* nav = world.context().nav;
                    std::printf("      slot (%.1f %.1f) island %u%s%s\n", p.slots[k].x, p.slots[k].z, nav && nav->ready() ? nav->island(p.slots[k].x, p.slots[k].z) : 0u,
                                k < p.slotOk.size() && !p.slotOk[k] ? " blocked" : "", p.slotUser[k].valid() ? " taken" : "");
                }
            std::fflush(stdout);
        } else if (L.verb == "killrunner") {   // TEST HOOK: killrunner N (the squad's current ammo runner dies)
            const Squad* s = a.empty() ? nullptr : squadN(world, std::atoi(a[0].c_str()));
            SoldierPool& P = *world.context().soldiers;
            if (!s || !s->runner.valid() || !P.valid(s->runner)) { bad("killrunner N: no runner"); continue; }
            P.health[s->runner.index] = 0.f;
        } else if (L.verb == "sethealth") {   // TEST HOOK (scripts only): sethealth N HP [MEMBER] (0 kills: death, reanimation)
            const Squad* s = a.size() < 2 ? nullptr : squadN(world, std::atoi(a[0].c_str()));
            if (!s) { bad("sethealth N HP [MEMBER]"); continue; }
            SoldierPool& P = *world.context().soldiers;
            const int only = a.size() > 2 ? std::atoi(a[2].c_str()) : -1;
            int k = 0;
            for (const SoldierId& m : s->members) {
                if (P.valid(m) && P.alive(m.index) && (only < 0 || k == only)) P.health[m.index] = (float)std::atof(a[1].c_str());
                ++k;
            }
        } else if (L.verb == "setammo") {   // TEST HOOK (scripts only): put a squad's soldiers at MAG | RESERVE rounds
            const Squad* s = a.size() < 3 ? nullptr : squadN(world, std::atoi(a[0].c_str()));
            if (!s) { bad("setammo N MAG RESERVE"); continue; }
            SoldierPool& P = *world.context().soldiers;
            const int only = a.size() > 3 ? std::atoi(a[3].c_str()) : -1;   // optional MEMBER (0-based): only that soldier
            int k = 0;
            for (const SoldierId& m : s->members)
                if (P.valid(m) && P.alive(m.index) && (only < 0 || k++ == only)) { P.mag[m.index] = std::atoi(a[1].c_str()); P.reserve[m.index] = std::atoi(a[2].c_str()); }
        } else if (L.verb == "click" || L.verb == "drag" || L.verb == "key") {
            // synthetic input through the real UI path (GameWorld::handleEvent -> GameUI -> Commands):
            //   click left|right X Z      drag left X0 Z0 X1 Z1      key z|x|c|v|b|h|t|tab|esc|1..9
            if (!app) { bad("input needs the app"); continue; }
            auto send = [&](SDL_Event& e) { world.handleEvent(*app, e); };
            auto screen = [&](float x, float z, float& sx, float& sy) {
                V3 p{x, 0, z};
                if (world.context().nav && world.context().nav->ready()) p.y = world.context().nav->surface(x, z);
                return GameUI::worldToScreen(*app, p, sx, sy);
            };
            if (L.verb == "key") {
                if (a.empty()) { bad("key NAME"); continue; }
                SDL_Event e{};
                e.type = SDL_EVENT_KEY_DOWN;
                const std::string& k = a[0];
                e.key.key = k == "tab" ? SDLK_TAB : k == "esc" ? SDLK_ESCAPE : k == "f6" ? SDLK_F6 : k == "enter" ? SDLK_RETURN : k == "backspace" ? SDLK_BACKSPACE : (SDL_Keycode)(unsigned char)k[0];
                send(e);
                continue;
            }
            const bool right = !a.empty() && a[0] == "right";
            float x0, y0, x1, y1;
            if (a.size() < 3 || !screen(f(a, 1), f(a, 2), x0, y0)) { bad("click/drag: point not on screen"); continue; }
            x1 = x0; y1 = y0;
            if (L.verb == "drag" && (a.size() < 5 || !screen(f(a, 3), f(a, 4), x1, y1))) { bad("drag: end point not on screen"); continue; }
            V3 picked;
            if (GameUI::pickGround(*app, world.context(), x0, y0, picked))
                std::printf("  %s %s at screen (%.0f %.0f) picks (%.1f %.1f %.1f)\n", L.verb.c_str(), right ? "right" : "left", x0, y0, picked.x, picked.y, picked.z);
            SDL_Event e{};
            e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            e.button.button = right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            e.button.x = x0; e.button.y = y0;
            send(e);
            if (L.verb == "drag") {
                SDL_Event m{};
                m.type = SDL_EVENT_MOUSE_MOTION;
                m.motion.x = x1; m.motion.y = y1; m.motion.xrel = x1 - x0; m.motion.yrel = y1 - y0;
                send(m);
            }
            SDL_Event u{};
            u.type = SDL_EVENT_MOUSE_BUTTON_UP;
            u.button.button = e.button.button;
            u.button.x = x1; u.button.y = y1;
            send(u);
        } else if (L.verb == "where") {   // camera pivot, simulated window, a few valid drop points near the pivot
            const GameContext& ctx = world.context();
            if (!app || !ctx.nav || !ctx.nav->ready()) { bad("where: no app / navigation"); continue; }
            const V3 c = app->camera.target();
            std::printf("  where: pivot (%.1f %.1f) window (%.1f %.1f) .. (%.1f %.1f)\n", c.x, c.z, ctx.nav->originX(), ctx.nav->originZ(),
                        ctx.nav->originX() + ctx.nav->width() * ctx.nav->cell(), ctx.nav->originZ() + ctx.nav->height() * ctx.nav->cell());
            const bool roof = !a.empty() && a[0] == "roof";
            int shown = 0;
            for (int r = 0; r <= 90 && shown < 12; r += 6)
                for (int k = 0; k < 8 && shown < 12; ++k) {
                    const float ang = k * 0.785398f;
                    V3 p{c.x + std::cos(ang) * r, 0, c.z + std::sin(ang) * r};
                    if (!a.empty() && a[0] == "container") {
                        for (float yaw : {0.f, 1.5708f})
                            if (world.logistics().canPlaceContainer(ctx, p, yaw)) { std::printf("    container ok at %.1f %.1f yaw %.2f\n", p.x, p.z, yaw); ++shown; break; }
                        continue;
                    }
                    DropPlan pl = world.deploy().plan(ctx, roof ? SquadType::Sniper : SquadType::Rifle, p);
                    if (pl.valid && pl.rooftop == roof) { std::printf("    drop ok at %.1f %.1f (surface %.2f%s)\n", p.x, p.z, pl.landing[0].y, pl.rooftop ? ", rooftop" : ""); ++shown; }
                }
        } else if (L.verb == "probe") {
            const GameContext& ctx = world.context();
            V3 p{f(a, 0), 0, f(a, 1)};
            for (int t = 0; t < 3; ++t) {
                DropPlan pl = world.deploy().plan(ctx, (SquadType)t, p);
                std::printf("  probe %.1f %.1f %s: %s %s (surface %.2f, walkable %d, island %u)\n", p.x, p.z, t == 0 ? "rifle" : t == 1 ? "mg" : "sniper",
                            pl.valid ? "valid" : "refused", pl.valid ? (pl.rooftop ? "rooftop" : "street") : pl.reason, ctx.nav->surface(p.x, p.z),
                            (int)ctx.nav->walkable(p.x, p.z), ctx.nav->island(p.x, p.z));
            }
            const char* why = "";
            const bool cOk = world.logistics().canPlaceContainer(ctx, p, f(a, 2), &why);
            std::printf("  probe container: %s %s\n", cOk ? "valid" : "refused", why);
            const bool aOk = world.logistics().canAirdrop(ctx, p, &why);
            std::printf("  probe airdrop: %s %s\n", aOk ? "valid" : "refused", why);
        } else if (L.verb == "heights") {   // debug: 11 x 11 surface heights (and walkability) around X Z
            const GameContext& ctx = world.context();
            if (!ctx.nav || !ctx.nav->ready() || a.size() < 2) { bad("heights X Z"); continue; }
            const NavGrid& nav = *ctx.nav;
            for (int dz = -5; dz <= 5; ++dz) {
                std::printf("   ");
                for (int dx = -5; dx <= 5; ++dx) {
                    const float x = f(a, 0) + dx * nav.cell(), z = f(a, 1) + dz * nav.cell();
                    std::printf(" %6.2f%c", nav.surface(x, z), nav.walkable(x, z) ? '*' : ' ');
                }
                std::printf("\n");
            }
        } else if (L.verb == "fieldsamples") {   // debug: zombie field samples within R of X Z (+ static height there)
            const GameContext& ctx = world.context();
            if (!ctx.horde || a.size() < 3) { bad("fieldsamples X Z R"); continue; }
            const ZombieField& fz = ctx.horde->field();
            const float x = f(a, 0), z = f(a, 1), r = f(a, 2);
            for (const ZombieFieldTile& t : fz.tiles)
                for (uint32_t k = 0; k < t.samples; ++k)
                    if (std::hypot(t.pos[k].x - x, t.pos[k].z - z) <= r)
                        std::printf("    zombie sample (%.2f %.2f %.2f) surface %.2f walkable %d\n", t.pos[k].x, t.pos[k].y, t.pos[k].z,
                                    ctx.nav ? ctx.nav->surface(t.pos[k].x, t.pos[k].z) : 0.f, ctx.nav ? (int)ctx.nav->walkable(t.pos[k].x, t.pos[k].z) : 0);
        } else if (L.verb == "expect") {
            expect(world, L);
        } else if (std::string perr; progressionVerb(world, L, perr)) {   // R16 verbs (Progression.cpp)
            if (!perr.empty()) bad(perr.c_str());
        } else if (std::string ferr; fortVerb(world, L, ferr)) {   // B2 verbs (FortScript.cpp)
            if (!ferr.empty()) bad(ferr.c_str());
        } else if (std::string berr; buildingVerb(world, L, berr)) {   // B3a verbs (BuildingGame.cpp)
            if (!berr.empty()) bad(berr.c_str());
        } else if (std::string verr; verticalVerb(world, L, verr)) {   // B3b verbs (VerticalScript.cpp)
            if (!verr.empty()) bad(verr.c_str());
        } else if (std::string serr; structureVerb(world, L, serr)) {   // 14e verbs (StructuresGame.cpp)
            if (!serr.empty()) bad(serr.c_str());
        } else if (std::string verr2; vehicleVerb(world, L, verr2)) {   // [VEHICLES HOOK] 14f verbs (VehiclesGame.cpp)
            if (!verr2.empty()) bad(verr2.c_str());
        } else if (std::string gerr; giantVerb(world, L, gerr)) {   // [GIANT ASSETS] giantshow (GiantsGame.cpp)
            if (!gerr.empty()) bad(gerr.c_str());
        } else if (std::string aerr; abilityVerb(world, L, aerr)) {   // R20 abilities (Abilities.cpp)
            if (!aerr.empty()) bad(aerr.c_str());
        } else if (std::string gferr; giantFxVerb(world, L, gferr)) {   // [GIANT FX] giantfx KIND TIER X Z [DIRX DIRZ] [INDEX|DAMAGE] (GiantFx.cpp)
            if (!gferr.empty()) bad(gferr.c_str());
        } else if (std::string qerr; soakVerb(world, L, qerr)) {      // QA soak (SoakScript.cpp)
            if (!qerr.empty()) bad(qerr.c_str());
        } else if (std::string zerr; soldierZombieVerb(world, L, zerr)) {   // R19 #2 soldier zombies (SoldierZombieScript.cpp)
            if (!zerr.empty()) bad(zerr.c_str());
        } else if (std::string gerr; giantsCoreVerb(world, L, gerr)) {   // Giants (GiantScript.cpp; G2 / G3 verbs chain from it)
            if (!gerr.empty()) bad(gerr.c_str());
        } else if (std::string nerr; runnerVerb(world, L, nerr)) {   // R20 runner zombies (RunnerScript.cpp)
            if (!nerr.empty()) bad(nerr.c_str());
        } else if (std::string rerr; roofVerb(world, L, rerr)) {      // 14e rooftop verbs (RoofScript.cpp)
            if (!rerr.empty()) bad(rerr.c_str());
        } else if (std::string herr; buildingHordeVerb(world, L, herr)) {   // R16 #13 infested buildings (BuildingHorde.cpp)
            if (!herr.empty()) bad(herr.c_str());
        } else bad(("unknown verb " + L.verb).c_str());
    }
    return !ended_;
}

} // namespace ttz::game
