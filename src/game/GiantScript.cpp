// Giants (G1): script verbs / metrics (tests/game/giants_*.txt). G2 / G3 verbs and metrics chain from here
// (giantsWorldVerb / giantsCombatVerb ..., GiantSystem.h).
// Verbs:
//   giant spawn TIER X Z [YAW_DEG]    TIER 1|2|3|hulk|behemoth|colossus (prints the id; ids count from 1)
//   giant goto ID X Z                 walk there (per-tier pathfinding)
//   giant target ID X Z | ID off      TEST HOOK: set / clear the target (G3 normally owns it)
//   giant state ID walk|attack|stunned|dying|dead   TEST HOOK
//   giant camera ID [YAW PITCH DIST]  camera on the giant
//   giant log                         print every giant and the nav stats
//   giant navbudget MB                TEST HOOK: nav tile cache budget
//   giant debugdraw on|off            placeholder boxes (GiantRender.cpp) until D's drawGiants
// Metrics:
//   giants count | alive | active (placed + alive) | hud (HUD rows) | poses (drawn) | maxpen | repaths | pathfails | unsticks | navms (max plan ms) | tickms (max GiantSystem::tick ms)
//     | spawnms (max spawn() ms) | navtickms (max G1 nav + steering ms per tick, hooks excluded) | cachemb / cachemaxmb (nav tile cache now / peak) | tiles (resident nav tiles)
//   giant ID x|z|y|yaw|hp|state (0 walk 1 attack 2 stunned 3 dying 4 dead, -1 none)|stuck (s, max)|pen|maxpen|maxyawrate
//     (deg/s)|moving (1/0)|hasgoal|dist X Z|pathlen (waypoints)|repaths|unsticks|clip (GiantClip)
#include "game/GameScript.h"

#include "app/App.h"
#include "game/GameWorld.h"
#include "game/GiantNav.h"
#include "game/GiantSystem.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ttz::game {

namespace {
float fa(const std::vector<std::string>& a, size_t i, float d = 0.f) { return i < a.size() ? (float)std::atof(a[i].c_str()) : d; }
bool tierOf(const std::string& s, GiantTier& t) {
    if (s == "1" || s == "hulk") t = GiantTier::Hulk;
    else if (s == "2" || s == "behemoth") t = GiantTier::Behemoth;
    else if (s == "3" || s == "colossus") t = GiantTier::Colossus;
    else return false;
    return true;
}
}

bool giantsCoreVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    if (L.verb != "giant") return giantsWorldVerb(w, L, err) || giantsCombatVerb(w, L, err);
    GiantSystem& gs = w.giants();
    const std::vector<std::string>& a = L.args;
    const std::string sub = a.empty() ? "" : a[0];
    if (sub == "spawn") {
        GiantTier t;
        if (a.size() < 4 || !tierOf(a[1], t)) { err = "giant spawn TIER X Z [YAW_DEG]"; return true; }
        const uint32_t id = gs.spawn(t, {fa(a, 2), 0.f, fa(a, 3)}, fa(a, 4) * 0.01745329f);
        const GiantEntity* g = gs.get(id);
        if (g) std::printf("  giant %u: %s at %.1f %.1f%s\n", id, g->spec().name, g->pos.x, g->pos.z, g->placed ? "" : " (placing: nav tiles decoding)");
        else std::printf("  giant spawn refused\n");
        return true;
    }
    if (sub == "goto") {
        if (a.size() < 4 || !gs.setGoal((uint32_t)std::atoi(a[1].c_str()), {fa(a, 2), 0.f, fa(a, 3)})) err = "giant goto ID X Z (unknown id?)";
        return true;
    }
    GiantEntity* g = a.size() >= 2 ? gs.get((uint32_t)std::atoi(a[1].c_str())) : nullptr;
    if (sub == "target") {
        if (!g || a.size() < 3) { err = "giant target ID X Z | ID off"; return true; }
        if (a[2] == "off") g->hasTarget = false;
        else { g->target = {fa(a, 2), 0.f, fa(a, 3)}; g->hasTarget = true; }
        return true;
    }
    if (sub == "state") {
        if (!g || a.size() < 3) { err = "giant state ID walk|attack|stunned|dying|dead"; return true; }
        using S = GiantEntity::State;
        const std::string s = a[2];
        g->setState(s == "attack" ? S::Attack : s == "stunned" ? S::Stunned : s == "dying" ? S::Dying : s == "dead" ? S::Dead : S::Walk);
        return true;
    }
    if (sub == "camera") {
        AppState* app = w.app();
        if (!g || !app) { err = "giant camera ID [YAW PITCH DIST]"; return true; }
        app->camera.setImmediate({g->pos.x, g->pos.y + g->height() * 0.4f, g->pos.z}, fa(a, 2, app->camera.yaw()), fa(a, 3, app->camera.pitch()), fa(a, 4, app->camera.distance()));
        return true;
    }
    if (sub == "map") {   // debug: ASCII map of clearance around X Z (R m, STEP m): '#' solid, digits = clearance / 2 m
        const float x0 = fa(a, 1), z0 = fa(a, 2), R = fa(a, 3, 60.f), st = fa(a, 4, 2.f);
        gs.nav().loadNow(x0 - R - 20.f, z0 - R - 20.f, x0 + R + 20.f, z0 + R + 20.f);
        for (float z = z0 - R; z <= z0 + R; z += st) {
            std::string row;
            for (float x = x0 - R; x <= x0 + R; x += st) {
                const float c = gs.nav().clearance(x, z, 18.f);
                row += c <= 0.f ? '#' : c >= 18.f ? '.' : (char)('0' + std::min(8, (int)(c / 2.f)));
            }
            std::printf("  %7.1f %s\n", z, row.c_str());
        }
        return true;
    }
    if (sub == "navhold") {   // TEST HOOK: decoded nav tiles are held back (giants spawned now stay unplaced) until off
        gs.nav().holdDelivery = a.size() < 2 || a[1] != "off";
        return true;
    }
    if (sub == "navsync") {   // TEST HOOK: blocking nav (the pre-async behaviour) for A/B runs
        gs.nav().syncDebug = a.size() < 2 || a[1] != "off";
        return true;
    }
    if (sub == "navbudget") {   // TEST HOOK: nav tile cache budget (MB)
        if (a.size() < 2) { err = "giant navbudget MB"; return true; }
        gs.nav().budgetBytes = (size_t)(fa(a, 1) * 1048576.f);
        return true;
    }
    if (sub == "debugdraw") {
        extern bool g_giantDebugDraw;
        g_giantDebugDraw = a.size() < 2 || a[1] != "off";
        return true;
    }
    if (sub == "log") {
        for (const GiantEntity& e : gs.giants())
            std::printf("  giant %u %s state %d pos %.1f %.1f yaw %.0f hp %.0f/%.0f path %u/%zu pen %.2f (max %.2f) stuck max %.1f s yawrate max %.1f deg/s repaths %u unsticks %u%s\n",
                        e.id, e.spec().name, (int)e.state, e.pos.x, e.pos.z, e.yaw * 57.2958f, e.hp, e.hpMax, e.pathNext, e.path.size(), e.pen, e.maxPen,
                        e.maxStuck, e.maxYawRate * 57.2958f, e.repaths, e.unsticks, e.pathFailed ? " (no route)" : "");
        const GiantNav::Stats& n = gs.nav().stats();
        const GiantSystem::Stats& q = gs.stats();
        std::printf("  giant tick phases max ms: cache %.2f place %.2f move %.2f pen %.2f separate %.2f\n", q.maxCacheMs, q.maxPlaceMs, q.maxMoveMs, q.maxPenMs, q.maxSepMs);
        std::printf("  giant nav: %llu queries (%llu failed, %llu waits for tiles), %llu expanded, %llu tiles decoded on the worker (%.0f ms, max %.1f), %llu resident %.1f MB (peak %.1f, budget %.0f), %llu evicted, plan last %.1f ms max %.1f ms, GiantSystem::tick max %.2f ms (G1 nav + steering share max %.2f ms, %llu of %llu ticks > 2 ms), spawn max %.2f ms\n",
                    (unsigned long long)n.queries, (unsigned long long)n.failed, (unsigned long long)n.pending, (unsigned long long)n.expanded, (unsigned long long)n.tilesLoaded, n.tileMs, n.tileMaxMs,
                    (unsigned long long)n.tilesResident, n.cacheBytes / 1048576.0, n.cacheMaxBytes / 1048576.0, gs.nav().budgetBytes / 1048576.0, (unsigned long long)n.tilesEvicted, n.lastMs, n.maxMs,
                    gs.stats().maxTickMs, gs.stats().maxNavTickMs, (unsigned long long)gs.stats().navSlowTicks, (unsigned long long)gs.stats().navTicks, gs.stats().maxSpawnMs);
        return true;
    }
    if (giantsWorldVerb(w, L, err) || giantsCombatVerb(w, L, err)) return true;
    err = "giant spawn|goto|target|state|camera|log ...";
    return true;
}

bool giantsCoreMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    GiantSystem& gs = w.giants();
    if (m == "giants") {
        if (k >= a.size()) { err = "giants count|alive|maxpen|repaths|pathfails|unsticks|navms"; return true; }
        const std::string f = a[k++];
        if (f == "count") out = (double)gs.giants().size();
        else if (f == "alive") { out = 0; for (const GiantEntity& g : gs.giants()) out += g.alive() ? 1 : 0; }
        else if (f == "active") { out = 0; for (const GiantEntity& g : gs.giants()) out += giantActive(g) ? 1 : 0; }   // placed and alive
        else if (f == "hud") { std::vector<GiantHudRow> rows; giantsHudList(gs, rows); out = (double)rows.size(); }   // E's HUD rows
        else if (f == "poses") { out = 0; for (const GiantPose& p : gs.fx().poses) out += p.id < 0x7000u || p.id >= 0x8000u ? 1 : 0; }   // drawn (D)
        else if (f == "maxpen") out = gs.stats().maxPen;
        else if (f == "repaths") out = (double)gs.stats().repaths;
        else if (f == "pathfails") out = (double)gs.stats().pathFails;
        else if (f == "unsticks") out = (double)gs.stats().unsticks;
        else if (f == "navms") out = gs.nav().stats().maxMs;
        else if (f == "tickms") out = gs.stats().maxTickMs;          // max CPU ms of one GiantSystem::tick (hooks included)
        else if (f == "spawnms") out = gs.stats().maxSpawnMs;        // max CPU ms of one spawn()
        else if (f == "navtickms") out = gs.stats().maxNavTickMs;    // max CPU ms of G1's nav / steering per tick (hooks excluded)
        else if (f == "cachemb") out = gs.nav().stats().cacheBytes / 1048576.0;      // nav tile cache now (MB)
        else if (f == "cachemaxmb") out = gs.nav().stats().cacheMaxBytes / 1048576.0;   // ... its peak
        else if (f == "tiles") out = (double)gs.nav().stats().tilesResident;
        else err = "unknown giants field " + f;
        return true;
    }
    if (m == "giant") {
        if (k + 1 >= a.size()) { err = "giant ID FIELD"; return true; }
        const GiantEntity* g = gs.get((uint32_t)std::atoi(a[k].c_str()));
        const std::string f = a[k + 1];
        k += 2;
        if (f == "state" && !g) { out = -1; return true; }
        if (!g) { err = "no giant " + a[k - 2]; return true; }
        if (f == "x") out = g->pos.x;
        else if (f == "z") out = g->pos.z;
        else if (f == "y") out = g->pos.y;
        else if (f == "yaw") out = g->yaw * 57.2958f;
        else if (f == "hp") out = g->hp;
        else if (f == "state") out = (double)(int)g->state;
        else if (f == "stuck") out = g->maxStuck;
        else if (f == "pen") out = g->pen;
        else if (f == "maxpen") out = g->maxPen;
        else if (f == "maxyawrate") out = g->maxYawRate * 57.2958f;
        else if (f == "moving") out = std::hypot(g->vel.x, g->vel.z) > 0.05f ? 1 : 0;
        else if (f == "hasgoal") out = g->hasGoal ? 1 : 0;
        else if (f == "pathlen") out = (double)g->path.size();
        else if (f == "repaths") out = g->repaths;
        else if (f == "unsticks") out = g->unsticks;
        else if (f == "clip") out = (double)(int)g->clip;
        else if (f == "placed") out = g->placed ? 1 : 0;
        else if (f == "dist") {
            if (k + 1 >= a.size()) { err = "giant ID dist X Z"; return true; }
            out = std::hypot(g->pos.x - fa(a, k), g->pos.z - fa(a, k + 1));
            k += 2;
        } else err = "unknown giant field " + f;
        return true;
    }
    return giantsWorldMetric(w, m, a, k, out, err) || giantsCombatMetric(w, m, a, k, out, err);
}

} // namespace ttz::game
