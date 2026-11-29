// B2 script verbs and metrics (walls, gates, territory). See GameScript.h.
#include "app/App.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/NavGrid.h"
#include "game/Config.h"
#include "game/EngineerAI.h"
#include "game/Fortify.h"
#include "game/Soldiers.h"
#include "sim/GpuTypes.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ttz::game {

namespace {
float fa(const std::vector<std::string>& a, size_t k, float def = 0.f) { return k < a.size() ? (float)std::atof(a[k].c_str()) : def; }
bool wallType(const std::string& s, uint8_t& type, bool& gate) {
    if (s == "cheap") { type = 0; gate = false; return true; }
    if (s == "reinforced") { type = 1; gate = false; return true; }
    if (s == "gate") { type = 0; gate = true; return true; }
    if (s == "rgate") { type = 1; gate = true; return true; }
    return false;
}
V3 ground(GameWorld& w, float x, float z) {
    const NavGrid* nav = w.context().nav;
    return {x, nav && nav->ready() ? nav->surface(x, z) : 0.f, z};
}
} // namespace

bool fortVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    Walls& W = w.fort().walls();
    if (L.verb == "wall" || L.verb == "wallrect") {
        Command c;
        c.type = CommandType::BuildWall;
        if (a.empty() || !wallType(a[0], c.wallType, c.gate)) { err = "wall cheap|reinforced|gate|rgate X Z X Z ..."; return true; }
        if (L.verb == "wallrect") {
            if (a.size() < 5) { err = "wallrect TYPE X0 Z0 X1 Z1"; return true; }
            const float x0 = fa(a, 1), z0 = fa(a, 2), x1 = fa(a, 3), z1 = fa(a, 4);
            for (auto [x, z] : {std::pair{x0, z0}, {x1, z0}, {x1, z1}, {x0, z1}, {x0, z0}}) c.path.push_back(ground(w, x, z));
        } else {
            for (size_t k = 1; k + 1 < a.size(); k += 2) c.path.push_back(ground(w, fa(a, k), fa(a, k + 1)));
            if (c.path.size() < 2) { err = "wall TYPE X Z X Z ..."; return true; }
        }
        w.commands().push(c);
        return true;
    }
    if (L.verb == "wallpreview") {
        if (!a.empty() && a[0] == "off") { w.ui().clearForcedPreview(); return true; }
        uint8_t t; bool g;
        if (a.size() < 5 || !wallType(a[0], t, g)) { err = "wallpreview TYPE X Z X Z ..."; return true; }
        std::vector<V3> pts;
        for (size_t k = 1; k + 1 < a.size(); k += 2) pts.push_back(ground(w, fa(a, k), fa(a, k + 1)));
        w.ui().forceWallPreview(pts, t, g);
        return true;
    }
    if (L.verb == "damagewall" || L.verb == "destroywall") {   // TEST HOOKS
        const int p = W.nearestPiece(fa(a, 0), fa(a, 1), 3.f);
        if (p < 0) { err = "no wall piece within 3 m"; return true; }
        if (L.verb == "destroywall") W.destroy((uint32_t)p);
        else W.damage((uint32_t)p, fa(a, 2, 1e9f));
        return true;
    }
    if (L.verb == "groundmap") {   // debug: ASCII map of a rectangle ('#' building / water, 'v' vehicle, 'W' wall, '.' street)
        AppState* app = w.app();
        if (!app || a.size() < 4) { err = "groundmap X0 Z0 X1 Z1 [STEP]"; return true; }
        const float x0 = fa(a, 0), z0 = fa(a, 1), x1 = fa(a, 2), z1 = fa(a, 3), st = fa(a, 4, 2.f);
        const std::vector<float>& sim = app->vehicles.simHeights();
        const Sandbox& sb = app->sandbox;
        std::printf("  groundmap x %.0f..%.0f (columns, step %.1f), z %.0f..%.0f (rows)\n", x0, x1, st, z0, z1);
        for (float z = z0; z <= z1; z += st) {
            std::string row;
            for (float x = x0; x <= x1; x += st) {
                const float g = app->vehicles.groundAt(x, z), so = app->vehicles.solidAt(x, z);
                const int cx = (int)std::floor((x - sb.originX) / sb.cellSize), cz = (int)std::floor((z - sb.originZ) / sb.cellSize);
                const float sh = (cx >= 0 && cz >= 0 && cx < sb.gridW && cz < sb.gridH) ? sim[(size_t)cz * sb.gridW + cx] : 0.f;
                row += g > 0.9f ? '#' : so - g > 0.4f ? 'v' : sh - g > 0.9f ? 'W' : g > 0.1f ? ',' : '.';
            }
            std::printf("  %7.1f %s\n", z, row.c_str());
        }
        std::fflush(stdout);
        return true;
    }
    if (L.verb == "navmap") {   // debug: soldier walk grid of a rectangle per 0.75 m cell: 'v' obstacle (mask bit 0),
        // '.' walkable, ',' walkable but > 0.3 m above the lowest cell within 1.5 m, 'x' vault take-off, else the height
        // above that: 'o' <= 1.1 m, 'H' <= 3 m, '#' higher. With BLOCK: vault take-off counts per block (overview).
        const NavGrid* nav = w.context().nav;
        if (!nav || !nav->ready() || a.size() < 4) { err = "navmap X0 Z0 X1 Z1 [BLOCK [MINRISE]]"; return true; }
        const float x0 = fa(a, 0), z0 = fa(a, 1), x1 = fa(a, 2), z1 = fa(a, 3), st = nav->cell(), blk = fa(a, 4, 0.f);
        const float c = nav->cell(), minRise = fa(a, 5, 0.f);
        auto takeOff = [&](float x, float z) {   // a vault link (strip >= MINRISE above) starts at this cell (NavGrid::vaultLeg)
            float top;
            const float h = nav->surface(x, z) + minRise;
            for (int s = 2; s <= NavGrid::kVaultSpan + 1; ++s)
                if ((nav->vaultLeg({x, 0, z}, {x + s * c, 0, z}, top) && top >= h) || (nav->vaultLeg({x, 0, z}, {x - s * c, 0, z}, top) && top >= h) ||
                    (nav->vaultLeg({x, 0, z}, {x, 0, z + s * c}, top) && top >= h) || (nav->vaultLeg({x, 0, z}, {x, 0, z - s * c}, top) && top >= h)) return true;
            return false;
        };
        if (blk > st) {   // overview: vault take-off cells per BLOCK x BLOCK m ('.' none, digits, '*' 10+)
            std::printf("  navmap vault take-offs x %.0f..%.0f z %.0f..%.0f per %.0f m block\n", x0, x1, z0, z1, blk);
            for (float z = z0; z < z1; z += blk) {
                std::string row;
                for (float x = x0; x < x1; x += blk) {
                    int n = 0;
                    for (float zz = z; zz < z + blk; zz += c) for (float xx = x; xx < x + blk; xx += c) n += takeOff(xx, zz) ? 1 : 0;
                    row += n == 0 ? '.' : n < 10 ? (char)('0' + n) : '*';
                }
                std::printf("  %7.1f %s\n", z, row.c_str());
            }
            std::fflush(stdout);
            return true;
        }
        std::printf("  navmap x %.1f..%.1f (columns, step %.2f), z %.1f..%.1f (rows)\n", x0, x1, st, z0, z1);
        for (float z = z0; z <= z1; z += st) {
            std::string row;
            for (float x = x0; x <= x1; x += st) {
                float lo = 1e9f;
                for (int dz = -2; dz <= 2; ++dz) for (int dx = -2; dx <= 2; ++dx) lo = std::min(lo, nav->surface(x + dx * st, z + dz * st));
                const float h = nav->surface(x, z) - lo;
                row += nav->onObstacle(x, z) ? 'v' : nav->walkable(x, z) ? (takeOff(x, z) ? 'x' : h > 0.3f ? ',' : '.') : h <= 1.1f ? 'o' : h <= 3.f ? 'H' : '#';
            }
            std::printf("  %7.1f %s\n", z, row.c_str());
        }
        std::fflush(stdout);
        return true;
    }
    // ---- 14d engineers
    if (L.verb == "cheat") {   // DEBUG: cheat build 0|1 (instant construction anywhere, no engineers)
        if (a.size() < 2 || a[0] != "build") { err = "cheat build 0|1"; return true; }
        w.engineers().instantBuild = std::atoi(a[1].c_str()) != 0;
        return true;
    }
    // gate X Z [YAW_DEG] [cheap|reinforced]: the single-gate tool (into a wall / at a wall end / alone)
    // vgate X Z [YAW_DEG] [cheap|reinforced]: [GATE HOOK] R19 #11 the 7 m vehicle gate tool (same placement rules)
    if (L.verb == "gate" || L.verb == "vgate") {
        if (a.size() < 2) { err = L.verb + " X Z [YAW_DEG] [cheap|reinforced]"; return true; }
        Command c;
        c.type = CommandType::BuildGate;
        c.wide = L.verb == "vgate";
        c.pos = ground(w, fa(a, 0), fa(a, 1));
        c.facing = fa(a, 2) * 3.14159265f / 180.f;
        c.wallType = a.size() > 3 && a[3] == "reinforced" ? 1 : 0;
        w.commands().push(c);
        return true;
    }
    if (L.verb == "clearcar") {   // clearcar X Z: engineers clear the parked vehicle there
        if (a.size() < 2) { err = "clearcar X Z"; return true; }
        Command c;
        c.type = CommandType::ClearCar;
        c.pos = ground(w, fa(a, 0), fa(a, 1));
        w.commands().push(c);
        return true;
    }
    if (L.verb == "placesoldier") {   // TEST HOOK (14e recovery): placesoldier N X Z [MEMBER]: puts a squad member there (on a car roof)
        const GameContext& ctx = w.context();
        const int n = a.empty() ? 0 : std::atoi(a[0].c_str());
        if (a.size() < 3 || !ctx.squads || n < 1 || (size_t)n > ctx.squads->squads.size()) { err = "placesoldier N X Z [MEMBER]"; return true; }
        const Squad& sq = ctx.squads->squads[(size_t)n - 1];
        const size_t mi = a.size() > 3 ? (size_t)std::atoi(a[3].c_str()) : 0;
        if (mi >= sq.members.size() || !ctx.soldiers->valid(sq.members[mi])) { err = "no such member"; return true; }
        const uint32_t i = sq.members[mi].index;
        V3 p = ground(w, fa(a, 1), fa(a, 2));
        ctx.soldiers->pos[i] = p;
        std::printf("  placesoldier: #%u at (%.1f %.2f %.1f), on obstacle %d\n", i, p.x, p.y, p.z, ctx.nav && ctx.nav->onObstacle(p.x, p.z) ? 1 : 0);
        std::fflush(stdout);
        return true;
    }
    if (L.verb == "undo") { Command c; c.type = CommandType::UndoBuild; w.commands().push(c); return true; }
    if (L.verb == "jobs") {   // log the construction queue
        const EngineerAI& E = w.engineers();
        std::printf("  jobs: %zu (cars %zu), working %d, built %llu, gates %llu, cars cleared %llu, walls %u solid / %u alive\n", E.jobs().size(), E.cars().size(),
                    E.workingNow(), (unsigned long long)E.piecesBuilt(), (unsigned long long)E.gatesConverted(), (unsigned long long)E.carsCleared(), W.solidPieces(), W.alivePieces());
        for (const EngineerAI::Job& j : E.jobs())
            std::printf("    %s %u at (%.1f %.1f) %.0f%% workers %d%s%s\n", j.kind == EngineerAI::JobKind::Car ? "car" : j.kind == EngineerAI::JobKind::GateConvert ? "gate-in-wall"
                        : j.kind == EngineerAI::JobKind::Repair ? "repair" : j.kind == EngineerAI::JobKind::External ? "external" : "piece",
                        j.index, j.box.cx, j.box.cz, 100.f * j.progress, j.workers, j.inRange ? "" : " (no engineers in range)", j.blocked ? " (waits for a car)" : "");
        for (const Squad& sq : w.context().squads->squads)   // WS D: autonomy / cover status
            if (sq.type == SquadType::Engineer) {
                std::printf("    engineer squad %u: %s;", sq.number, E.status(sq.id)[0] ? E.status(sq.id) : "idle");
                const SoldierPool& P = *w.context().soldiers;
                for (const SoldierId& id : sq.members)
                    if (P.valid(id) && P.alive(id.index))
                        std::printf(" [%s%s%s home %.1f m]", stateName(P.state[id.index]), E.workFirst(id.index) ? " worker" : E.covering(id.index) ? " cover" : "",
                                    E.working(id.index) ? " working" : "", std::hypot(P.pos[id.index].x - P.home[id.index].x, P.pos[id.index].z - P.home[id.index].z));
                std::printf("\n");
            }
        std::printf("    repairs %llu (%.0f hp), reseals %llu, cover ticks %llu\n", (unsigned long long)E.repairs(), E.repairedHp(), (unsigned long long)E.reseals(), (unsigned long long)E.coverTicks());
        std::fflush(stdout);
        return true;
    }
    if (L.verb == "territory") {
        const Territory& T = w.fort().territory();
        std::printf("  territory: %zu region(s), controlled %.0f m2, enclosed %.0f m2, income +%.0f/min; walls %u pieces (%u gates), obstacles %u, "
                    "nav patches %llu (%llu rows), gpu passes %llu\n",
                    T.regions().size(), T.controlledArea(), T.enclosedArea(), T.incomePerMin(), W.alivePieces(), W.aliveGates(), w.fort().obstacles(),
                    (unsigned long long)w.fort().navPatches(), (unsigned long long)w.fort().navPatchedRows(), (unsigned long long)w.fort().gpuPasses());
        for (const Region& r : T.regions())
            std::printf("    region %u: %s, %.0f m2 at (%.1f %.1f), zombies %d, perimeter %zu pieces%s\n", r.id, regionStateName(r.state), r.area, r.cx, r.cz,
                        r.zombies, r.perimeter.size(), r.underAttack ? ", under attack" : "");
        std::fflush(stdout);
        return true;
    }
    return false;
}

bool fortMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const Walls& W = w.fort().walls();
    const Territory& T = w.fort().territory();
    const NavGrid* nav = w.context().nav;
    if (m == "walls") { out = W.alivePieces(); return true; }
    if (m == "walls_built") { out = W.solidPieces(); return true; }
    if (m == "wall_nodes") { out = 0; for (const WallNode& n : W.nodes()) out += n.alive ? 1 : 0; return true; }
    if (m == "jobs") { out = (double)w.engineers().jobs().size(); return true; }
    if (m == "engineers_working") { out = w.engineers().workingNow(); return true; }
    if (m == "pieces_built") { out = (double)w.engineers().piecesBuilt(); return true; }
    if (m == "cars_cleared") { out = (double)w.engineers().carsCleared(); return true; }
    // WS D (owner #8 / #12): engineer autonomy and cover
    if (m == "eng_role_flips") { out = (double)w.engineers().roleFlips(); return true; }       // owner r19 #3
    if (m == "eng_job_switches") { out = (double)w.engineers().jobSwitches(); return true; }
    if (m == "eng_home_moves") { out = (double)w.engineers().homeMoves(); return true; }
    if (m == "eng_repairs") { out = (double)w.engineers().repairs(); return true; }
    if (m == "eng_repaired_hp") { out = w.engineers().repairedHp(); return true; }
    if (m == "eng_reseals") { out = (double)w.engineers().reseals(); return true; }
    if (m == "eng_cover_ticks") { out = (double)w.engineers().coverTicks(); return true; }
    if (m == "eng_covering" || m == "eng_workfirst") {
        out = 0;
        const SoldierPool& P = *w.context().soldiers;
        for (uint32_t i = 0; i < P.capacity(); ++i)
            if (P.used[i] && P.alive(i)) out += m == "eng_covering" ? (w.engineers().covering(i) ? 1 : 0) : (w.engineers().workFirst(i) ? 1 : 0);
        return true;
    }
    if (m == "onobstacle_all") {   // WS D 3c: alive soldiers (any squad, garrison posts included) on a car roof / wall top / container cell
        out = 0;
        const SoldierPool& P = *w.context().soldiers;
        for (uint32_t i = 0; i < P.capacity(); ++i)
            if (P.used[i] && P.alive(i) && P.state[i] != SoldierState::Descending && P.post[i] != POST_INSIDE && nav && nav->onObstacle(P.pos[i].x, P.pos[i].z)) out += 1;
        return true;
    }
    if (m == "eng_auto") {   // engineer squads whose status is autonomous work ("auto: ...")
        out = 0;
        for (const Squad& sq : w.context().squads->squads)
            if (sq.type == SquadType::Engineer && std::string(w.engineers().status(sq.id)).rfind("auto", 0) == 0) out += 1;
        return true;
    }
    if (m == "in_engineer_range") {
        if (k + 1 >= a.size()) { err = "in_engineer_range X Z"; return true; }
        out = w.engineers().inRange(w.context(), fa(a, k), fa(a, k + 1)) ? 1.0 : 0.0;
        k += 2;
        return true;
    }
    if (m == "vehicle_at") {   // 1 if a parked vehicle's box is within 0.5 m of X Z
        if (k + 1 >= a.size()) { err = "vehicle_at X Z"; return true; }
        out = w.app() && w.app()->vehicles.parkedAt(fa(a, k), fa(a, k + 1), 0.5f) != UINT32_MAX ? 1.0 : 0.0;
        k += 2;
        return true;
    }
    if (m == "solid_at") {   // zombie obstacle height above the ground at X Z (vehicles, walls)
        if (k + 1 >= a.size()) { err = "solid_at X Z"; return true; }
        AppState* app = w.app();
        out = 0;
        if (app) {
            const Sandbox& sb = app->sandbox;
            const int cx = (int)std::floor((fa(a, k) - sb.originX) / sb.cellSize), cz = (int)std::floor((fa(a, k + 1) - sb.originZ) / sb.cellSize);
            if (cx >= 0 && cz >= 0 && cx < sb.gridW && cz < sb.gridH) out = app->vehicles.simHeights()[(size_t)cz * sb.gridW + cx] - app->vehicles.groundAt(fa(a, k), fa(a, k + 1));
        }
        k += 2;
        return true;
    }
    if (m == "gates") { out = W.aliveGates(); return true; }
    if (m == "vehicle_gates") { out = W.aliveWideGates(); return true; }                 // [GATE HOOK] R19 #11
    if (m == "gate_vehicle_opens") { out = W.vehicleOpens(); return true; }
    if (m == "gate_vehicle_passes") { out = w.fort().gateVehiclePasses(); return true; }
    if (m == "walls_destroyed") { out = (double)w.fort().wallsDestroyed(); return true; }
    if (m == "regions") { out = (double)T.regions().size(); return true; }
    if (m == "territory_area") { out = T.controlledArea(); return true; }
    if (m == "enclosed_area") { out = T.enclosedArea(); return true; }
    if (m == "territory_income") { out = T.incomePerMin(); return true; }
    if (m == "territory_total") { out = w.economy().totalByKind(LedgerKind::TerritoryIncome); return true; }
    if (m == "obstacles") { out = w.fort().obstacles(); return true; }
    if (m == "nav_patches") { out = (double)w.fort().navPatches(); return true; }
    if (m == "region" || m == "wall") {
        if (k + 2 >= a.size()) { err = m + " X Z FIELD"; return true; }
        const float x = fa(a, k), z = fa(a, k + 1);
        const std::string fld = a[k + 2];
        k += 3;
        if (m == "region") {
            const Region* r = T.regionAt(x, z);
            if (fld == "state") out = r ? (double)(int)r->state : 0.0;
            else if (fld == "zombies") out = r ? r->zombies : -1.0;
            else if (fld == "area") out = r ? r->area : 0.0;
            else err = "region field state|zombies|area";
            return true;
        }
        const int p = W.nearestPiece(x, z, 3.f);
        if (fld == "alive") out = p >= 0 ? 1.0 : 0.0;
        else if (fld == "hp") out = p >= 0 ? W.pieces()[(size_t)p].hp : 0.0;
        else if (fld == "pressure") out = p >= 0 ? w.fort().piecePressure((uint32_t)p) : 0.0;
        else if (fld == "built") out = p >= 0 ? W.pieces()[(size_t)p].build : 0.0;
        else if (fld == "gate") out = p >= 0 && W.pieces()[(size_t)p].gate ? 1.0 : 0.0;
        else if (fld == "length") out = p >= 0 ? 2.0 * W.pieceBox((uint32_t)p).hx : 0.0;
        else if (fld == "wide") out = p >= 0 && W.pieces()[(size_t)p].wide ? 1.0 : 0.0;    // [GATE HOOK] R19 #11
        else if (fld == "open") out = p >= 0 ? W.pieces()[(size_t)p].gateOpen : 0.0;      // gate leaves 0 .. 1
        else if (fld == "joint") {   // joint shape at the nearest node: 0 none, 1 end, 2 corner, 3 T, 4 X
            const int n = W.nearestNode(x, z, 1.f);
            float yaw; WallType t;
            out = n >= 0 ? (double)(int)W.joint((uint32_t)n, yaw, t) : -1.0;
        }
        else err = "wall field hp|alive|pressure|built|gate|length|joint|wide|open";
        return true;
    }
    // ---- 14e: squads vs walls / cars, gap cells
    if (m == "squad_outside" || m == "squad_island" || m == "squad_onobstacle" || m == "path_len" || m == "squad_near") {
        const GameContext& ctx = w.context();
        const int n = k < a.size() ? std::atoi(a[k].c_str()) : 0;
        ++k;
        if (!ctx.squads || n < 1 || (size_t)n > ctx.squads->squads.size()) { err = m + " N ...: no such squad"; return true; }
        const Squad& sq = ctx.squads->squads[(size_t)n - 1];
        const SoldierPool& P = *ctx.soldiers;
        out = 0;
        if (m == "squad_outside") {   // members outside the rectangle X0 Z0 X1 Z1
            if (k + 3 >= a.size()) { err = "squad_outside N X0 Z0 X1 Z1"; return true; }
            const float x0 = std::min(fa(a, k), fa(a, k + 2)), x1 = std::max(fa(a, k), fa(a, k + 2)), z0 = std::min(fa(a, k + 1), fa(a, k + 3)), z1 = std::max(fa(a, k + 1), fa(a, k + 3));
            k += 4;
            for (const SoldierId& id : sq.members)
                if (P.valid(id) && P.alive(id.index) && (P.pos[id.index].x < x0 || P.pos[id.index].x > x1 || P.pos[id.index].z < z0 || P.pos[id.index].z > z1)) out += 1;
        } else if (m == "squad_island") {   // members standing on a walkable cell of the island at X Z (reachable)
            if (k + 1 >= a.size()) { err = "squad_island N X Z"; return true; }
            const uint32_t isl = nav ? nav->island(fa(a, k), fa(a, k + 1)) : 0;
            k += 2;
            for (const SoldierId& id : sq.members)
                if (P.valid(id) && P.alive(id.index) && isl && nav->island(P.pos[id.index].x, P.pos[id.index].z) == isl) out += 1;
        } else if (m == "squad_near") {   // members within R of X Z
            if (k + 2 >= a.size()) { err = "squad_near N X Z R"; return true; }
            const float x = fa(a, k), z = fa(a, k + 1), r = fa(a, k + 2);
            k += 3;
            for (const SoldierId& id : sq.members)
                if (P.valid(id) && P.alive(id.index) && std::hypot(P.pos[id.index].x - x, P.pos[id.index].z - z) <= r) out += 1;
        } else if (m == "squad_onobstacle") {   // members standing on a car roof / wall top / container
            for (const SoldierId& id : sq.members)
                if (P.valid(id) && P.alive(id.index) && nav && nav->onObstacle(P.pos[id.index].x, P.pos[id.index].z)) out += 1;
        } else {   // path_len: longest planned path of the members (current position through the remaining waypoints)
            for (const SoldierId& id : sq.members) {
                if (!P.valid(id) || !P.alive(id.index)) continue;
                const PathFollow& pf = P.path[id.index];
                double l = 0;
                V3 q = P.pos[id.index];
                for (size_t j = pf.next; j < pf.points.size(); ++j) { l += std::hypot(pf.points[j].x - q.x, pf.points[j].z - q.z); q = pf.points[j]; }
                out = std::max(out, l);
            }
        }
        return true;
    }
    if (m == "open_cells") {   // zombie-grid cells along X0 Z0 -> X1 Z1 (0.1 m samples) a zombie can stand in (< 0.9 m above ground)
        if (k + 3 >= a.size()) { err = "open_cells X0 Z0 X1 Z1"; return true; }
        const float x0 = fa(a, k), z0 = fa(a, k + 1), x1 = fa(a, k + 2), z1 = fa(a, k + 3);
        k += 4;
        out = 0;
        AppState* app = w.app();
        if (!app) return true;
        const Sandbox& sb = app->sandbox;
        int last = -1;
        const float L = std::hypot(x1 - x0, z1 - z0);
        for (float t = 0.f; t <= L; t += 0.1f) {
            const float x = x0 + (x1 - x0) * t / std::max(L, 1e-3f), z = z0 + (z1 - z0) * t / std::max(L, 1e-3f);
            const int cx = (int)std::floor((x - sb.originX) / sb.cellSize), cz = (int)std::floor((z - sb.originZ) / sb.cellSize);
            if (cx < 0 || cz < 0 || cx >= sb.gridW || cz >= sb.gridH || cz * sb.gridW + cx == last) continue;
            last = cz * sb.gridW + cx;
            if (app->vehicles.simHeights()[(size_t)last] - windowStreetLevel(*app) < 0.9f) out += 1;
        }
        return true;
    }
    if (m == "walkable") {
        if (k + 1 >= a.size()) { err = "walkable X Z"; return true; }
        out = nav && nav->walkable(fa(a, k), fa(a, k + 1)) ? 1.0 : 0.0;
        k += 2;
        return true;
    }
    if (m == "nav_surface") {   // soldier walk-grid surface height at X Z
        if (k + 1 >= a.size()) { err = "nav_surface X Z"; return true; }
        out = nav ? nav->surface(fa(a, k), fa(a, k + 1)) : 0.0;
        k += 2;
        return true;
    }
    if (m == "vaults") { out = (double)w.ai().vaults(); return true; }   // owner r18 #8: hops over low walls so far
    if (m == "vault_pose") { out = (double)w.ai().vaultPoseTicks(); return true; }   // soldier ticks in the hop pose
    if (m == "same_island") {
        if (k + 3 >= a.size()) { err = "same_island X0 Z0 X1 Z1"; return true; }
        const uint32_t i0 = nav ? nav->island(fa(a, k), fa(a, k + 1)) : 0, i1 = nav ? nav->island(fa(a, k + 2), fa(a, k + 3)) : 0;
        out = i0 && i0 == i1 ? 1.0 : 0.0;
        k += 4;
        return true;
    }
    if (m == "zombies_rect") {   // tests only: synchronous GPU read of the live agents
        if (k + 3 >= a.size()) { err = "zombies_rect X0 Z0 X1 Z1"; return true; }
        const float x0 = fa(a, k), z0 = fa(a, k + 1), x1 = fa(a, k + 2), z1 = fa(a, k + 3);
        k += 4;
        out = 0;
        AppState* app = w.app();
        if (!app) return true;
        const uint32_t live = app->sim.stats().live;
        if (!live) return true;
        std::vector<GpuAgent> ag(live);
        SDL_WaitForGPUIdle(app->gpu.device());
        if (!app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent))) return true;
        for (const GpuAgent& g : ag) {
            if ((g.info.x & 0xFFu) >= 3u) continue;   // dying / dead
            if (g.pos.x >= std::min(x0, x1) && g.pos.x <= std::max(x0, x1) && g.pos.z >= std::min(z0, z1) && g.pos.z <= std::max(z0, z1)) out += 1;
        }
        return true;
    }
    return false;
}

} // namespace ttz::game
