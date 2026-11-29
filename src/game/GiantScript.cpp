// Giants (G1): script verbs / metrics (tests/game/giants_*.txt). G2 / G3 verbs and metrics chain from here
// (giantsWorldVerb / giantsCombatVerb ..., GiantSystem.h).
// Verbs:
//   giant spawn TIER X Z [YAW_DEG]    TIER 1|2|3|hulk|behemoth|colossus (prints the id; ids count from 1)
//   giant goto ID X Z                 walk there (per-tier pathfinding)
//   giant target ID X Z | ID off      TEST HOOK: set / clear the target (G3 normally owns it)
//   giant state ID walk|attack|stunned|dying|dead   TEST HOOK
//   giant camera ID [YAW PITCH DIST]  camera on the giant
//   giant log                         print every giant and the nav stats
//   giant debugdraw on|off            placeholder boxes (GiantRender.cpp) until D's drawGiants
// Metrics:
//   giants count | alive | maxpen | repaths | pathfails | unsticks | navms (max plan ms)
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
        if (g) std::printf("  giant %u: %s at %.1f %.1f\n", id, g->spec().name, g->pos.x, g->pos.z);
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
        std::printf("  giant nav: %llu queries (%llu failed), %llu expanded, %llu tiles (%.0f ms), plan last %.1f ms max %.1f ms\n",
                    (unsigned long long)n.queries, (unsigned long long)n.failed, (unsigned long long)n.expanded, (unsigned long long)n.tilesLoaded, n.tileMs, n.lastMs, n.maxMs);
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
        else if (f == "maxpen") out = gs.stats().maxPen;
        else if (f == "repaths") out = (double)gs.stats().repaths;
        else if (f == "pathfails") out = (double)gs.stats().pathFails;
        else if (f == "unsticks") out = (double)gs.stats().unsticks;
        else if (f == "navms") out = gs.nav().stats().maxMs;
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
