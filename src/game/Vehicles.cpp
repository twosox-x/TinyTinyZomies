// GAME_DESIGN 14f vehicles (Humvee). See Vehicles.h.
#include "game/Vehicles.h"

#include "game/Config.h"
#include "game/CorpseGas.h"
#include "game/HordeInterface.h"
#include "game/NavGrid.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <queue>

namespace ttz::game {
namespace {
constexpr float kPi = 3.14159265f;
float wrapPi(float a) { while (a > kPi) a -= 2.f * kPi; while (a < -kPi) a += 2.f * kPi; return a; }
float dist2D(V3 a, V3 b) { return std::hypot(a.x - b.x, a.z - b.z); }
}

VehicleDef VehicleDef::humvee() {   // tools/vehicle_lab/humvee_model.js (damage 0): doors FL, FR, RL, RR
    VehicleDef d;
    const float zF = 0.345f, zR = -0.455f;
    d.doors = {
        {{1.10f, 0.5f, 0.80f}, {1.75f, 0.f, zF}, -1.3f, 1},
        {{-1.10f, 0.5f, 0.80f}, {-1.75f, 0.f, zF}, 1.3f, -1},
        {{1.10f, 0.5f, 0.00f}, {1.75f, 0.f, zR}, -1.3f, 1},
        {{-1.10f, 0.5f, 0.00f}, {-1.75f, 0.f, zR}, 1.3f, -1},
    };
    d.chuteRig = {{1.05f, 1.4f, 2.025f}, {-1.05f, 1.4f, 2.025f}, {1.05f, 1.4f, -2.175f}, {-1.05f, 1.4f, -2.175f}};
    return d;
}

V3 Vehicles::toWorld(const GameVehicle& v, V3 l) const {
    const float c = std::cos(v.yaw), s = std::sin(v.yaw);   // +Z = (sin yaw, cos yaw), +X (left) = (cos yaw, -sin yaw)
    return {v.pos.x + l.x * c + l.z * s, v.pos.y + l.y, v.pos.z - l.x * s + l.z * c};
}
V3 Vehicles::doorWorld(const GameVehicle& v, int door) const {
    return toWorld(v, def.doors[(size_t)std::clamp(door, 0, (int)def.doors.size() - 1)].entry);
}
GameVehicle* Vehicles::get(int id) { for (GameVehicle& v : list_) if (v.id == id) return &v; return nullptr; }

float Vehicles::groundAt(const GameContext& ctx, const GameVehicle& v, float x, float z) const {
    // street level under a wheel: the walk surface, but never a roof / wall top (a curb-sized step at most)
    if (!ctx.nav || !ctx.nav->ready()) return v.pos.y;
    const float s = ctx.nav->surface(x, z);
    return (std::fabs(s - v.pos.y) < 0.45f) ? s : v.pos.y;
}

int Vehicles::footprintHits(const GameContext& ctx, const GameVehicle& v, V3 p, float yaw, V3* blockedPt, bool firstOnly) const {
    if (!ctx.nav || !ctx.nav->ready()) return 0;
    int hits = 0;
    const float c = std::cos(yaw), s = std::sin(yaw), hw = 0.5f * def.width - 0.15f, hl = 0.5f * def.length - 0.1f;
    // our own parked stamp: ignored while it is (or may still be) in the grid; the NavGrid patch can lag the removal by
    // more than the ghost time, so also as long as the vehicle is still next to it (B's soak: stuck on its own old stamp)
    const bool own = v.obstacle != ~0u || v.stampGhost > 0.f || ((v.stampYaw != 0.f || v.stampPos.x != 0.f || v.stampPos.z != 0.f) && dist2D(p, v.stampPos) < 6.f);
    const float sc = std::cos(v.stampYaw), ss = std::sin(v.stampYaw);
    for (float fx : {-hw, 0.f, hw}) for (float fz : {hl, hl * 0.4f, -hl * 0.4f, -hl}) {
        const float x = p.x + fx * c + fz * s, z = p.z - fx * s + fz * c;
        if (own) {   // inside our own (possibly not yet removed) parked stamp: that is the vehicle itself
            const float dx = x - v.stampPos.x, dz = z - v.stampPos.z, lx = dx * sc - dz * ss, lz = dx * ss + dz * sc;
            if (std::fabs(lx) < 0.5f * def.width + 0.3f && std::fabs(lz) < 0.5f * def.length + 0.3f) continue;
        }
        if (v.sinceKnock < 0.8f && dist2D({x, 0.f, z}, v.knockAt) < 1.3f) continue;   // the prop just knocked down
        const bool walk = ctx.nav->walkable(x, z), obst = ctx.nav->onObstacle(x, z);
        const float sd = std::fabs(ctx.nav->surface(x, z) - p.y);
        if (!walk || sd > 0.6f) {
            // the car rammed a moment ago is being pushed away: plough on through it (Fast mode)
            // (an awake / burning car is no longer "parked" and its old cells stay in the grid until the next patch:
            // during the grace any car-like blocker counts as the rammed car)
            if (v.sinceRam < cfg.ramGrace && v.lastRamCar != ~0u) {
                const float d = ctx.nav->surface(x, z) - p.y;
                if (!ctx.nav->onRoof(x, z) && d > 0.6f && d < 2.6f) continue;   // (parked cars are in the obstacle mask too)
            }
            (void)obst;
            if (blockedPt && hits == 0) *blockedPt = {x, p.y, z};
            ++hits;
            if (firstOnly) return hits;
        }
    }
    return hits;
}

bool Vehicles::canDrop(const GameContext& ctx, V3 p, const char** why) const {
    auto no = [&](const char* w) { if (why) *why = w; return false; };
    if (!ctx.nav || !ctx.nav->ready()) return true;
    if (ctx.nav->onRoof(p.x, p.z)) return no("not on a roof");
    GameVehicle probe; probe.pos = p; probe.pos.y = ctx.nav->surface(p.x, p.z);
    for (int k = 0; k < 8; ++k) {   // some orientation must fit on open ground
        const float yaw = (float)k * kPi / 8.f;
        if (footprintFree(ctx, probe, probe.pos, yaw) && !(blockedAt && blockedAt(p.x, p.z, 1.2f))) return true;
    }
    return no("not enough open ground for a vehicle");
}

int Vehicles::airdrop(GameContext& ctx, V3 p, float yaw, uint8_t kind) {
    GameVehicle v;
    v.id = list_.empty() ? 1 : list_.back().id + 1;
    v.kind = kind;
    v.hp = cfg.hp; v.maxHp = cfg.hp;
    v.dropAt = p;
    if (ctx.nav && ctx.nav->ready()) {
        v.dropAt.y = ctx.nav->surface(p.x, p.z);
        for (int k = 0; k < 8; ++k) {   // the first orientation (from the requested one) that fits
            const float y = yaw + (float)k * kPi / 8.f;
            GameVehicle probe; probe.pos = v.dropAt;
            if (footprintFree(ctx, probe, v.dropAt, y)) { yaw = y; break; }
        }
    }
    v.yaw = yaw;
    v.pos = v.dropAt;
    v.sim.init({def.wheelBase, def.track, def.wheelRadius, 2400.f, 0.9f});
    v.drop = humveeAirdrop(0.f, 62.f, (uint32_t)v.id);
    if (kind == 1 && spawnGunCrew && ctx.soldiers) {   // R20: the gun Humvee comes with its crew aboard (engineer + MG gunner)
        std::vector<SoldierId> crew;
        const SquadId sq = spawnGunCrew(v.dropAt, crew);
        SoldierPool& P = *ctx.soldiers;
        for (const SoldierId& s : crew) {
            if (!P.valid(s)) continue;
            const uint32_t i = s.index;
            P.post[i] = POST_INSIDE; P.building[i] = kVehiclePost | (uint32_t)v.id;
            P.path[i] = PathFollow{}; P.setState(i, SoldierState::Idle); P.target[i].active = false;
            if (P.cls[i] == SoldierClass::MachineGunner) v.gunner = s; else v.driver = s;
        }
        if (v.driver.valid()) v.crew.push_back(v.driver);   // the driver first (crew.front() drives / steps out for jobs)
        if (v.gunner.valid()) v.crew.push_back(v.gunner);
        v.squad = sq;
    }
    list_.push_back(v);
    ++stats_.dropped;
    if (ctx.events) { ctx.events->cues.push_back({AudioCueKind::PlaneFlyover, p, 1.f}); ctx.events->cues.push_back({AudioCueKind::ChuteDeploy, p, 1.f}); }
    return v.id;
}

bool Vehicles::vnavAlloc(const GameContext& ctx) {
    const NavGrid& N = *ctx.nav;
    VNav& g = vnav_;
    const int w = (int)(N.width() * N.cell() / g.cell), h = (int)(N.height() * N.cell() / g.cell);
    if (g.w == w && g.h == h && g.navOx == N.originX() && g.navOz == N.originZ()) return false;
    g.cell = 1.f; g.ox = g.navOx = N.originX(); g.oz = g.navOz = N.originZ();
    g.w = w; g.h = h;
    g.free.assign((size_t)g.w * g.h, 0); g.near.assign((size_t)g.w * g.h, 0); g.car.assign((size_t)g.w * g.h, 0);
    g.complete = false; g.sweepJ = 0;
    return true;
}

void Vehicles::buildVNav(const GameContext& ctx) {
    vnavAlloc(ctx);
    vnavRows(ctx, 0, vnav_.h, 0, vnav_.w);
    vnav_.complete = true; vnav_.sweepJ = 0;
    vnav_.builtAt = ctx.time;
}

void Vehicles::vnavLocal(const GameContext& ctx, V3 c, float r) {
    if (!ctx.nav || !ctx.nav->ready() || vnavAlloc(ctx)) return;   // a fresh window: the sweep / next plan builds it all
    const VNav& g = vnav_;
    const int i0 = std::max(0, (int)std::floor((c.x - r - g.ox) / g.cell)), i1 = std::min(g.w, (int)std::ceil((c.x + r - g.ox) / g.cell));
    const int j0 = std::max(0, (int)std::floor((c.z - r - g.oz) / g.cell)), j1 = std::min(g.h, (int)std::ceil((c.z + r - g.oz) / g.cell));
    if (i0 < i1 && j0 < j1) vnavRows(ctx, j0, j1, i0, i1);
}

void Vehicles::vnavRows(const GameContext& ctx, int j0, int j1, int i0, int i1) {
    const NavGrid& N = *ctx.nav;
    VNav& g = vnav_;
    // car-like blocker (Fast mode may ram it): 0.6 .. 2.6 m above the street, not a gameplay obstacle (wall /
    // container / structure), not a roof
    auto carLike = [&](float sx, float sz, float y) { const float d = N.surface(sx, sz) - y; return !N.onRoof(sx, sz) && !N.onObstacle(sx, sz) && d > 0.6f && d < 2.6f; };
    const float R = 0.5f * def.width + 0.2f;   // clearance disc (half width + margin)
    static const float ring[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.707f, 0.707f}, {-0.707f, 0.707f}, {0.707f, -0.707f}, {-0.707f, -0.707f}};
    for (int j = j0; j < j1; ++j) for (int i = i0; i < i1; ++i) {
        const float x = g.ox + (i + 0.5f) * g.cell, z = g.oz + (j + 0.5f) * g.cell;
        const size_t ci = (size_t)j * g.w + i;
        g.free[ci] = 0; g.near[ci] = 0; g.car[ci] = 0;
        float y;
        if (N.walkable(x, z) && !N.onRoof(x, z)) y = N.surface(x, z);
        else {   // the centre itself may be a parked car: street level from the cars' base heights around it
            y = 1e9f;
            for (const auto& r : ring) { const float sx = x + r[0] * 2.5f, sz = z + r[1] * 2.5f; if (N.walkable(sx, sz) && !N.onRoof(sx, sz)) y = std::min(y, N.surface(sx, sz)); }
            if (y > 1e8f || !carLike(x, z, y)) continue;
        }
        bool ok = true, viaCar = !(N.walkable(x, z) && !N.onRoof(x, z));
        for (const auto& r : ring) for (float k : {0.55f, 1.f}) {
            const float sx = x + r[0] * R * k, sz = z + r[1] * R * k;
            if (N.walkable(sx, sz) && std::fabs(N.surface(sx, sz) - y) <= 0.35f) continue;
            if (carLike(sx, sz, y)) { viaCar = true; continue; }
            ok = false; break;
        }
        if (!ok) continue;
        if (viaCar) { g.car[ci] = 1; continue; }   // passable only when ramming (Fast)
        g.free[ci] = 1;
        int nearCnt = 0;   // obstacles within ~2.6 m: a cost (keep to the middle of the road)
        for (const auto& r : ring) { const float sx = x + r[0] * 2.6f, sz = z + r[1] * 2.6f; if (!N.walkable(sx, sz) || std::fabs(N.surface(sx, sz) - y) > 0.35f) ++nearCnt; }
        g.near[(size_t)j * g.w + i] = (uint8_t)nearCnt;
    }
}

bool Vehicles::planPath(const GameContext& ctx, V3 from, V3 to, std::vector<V3>& out, bool fast, const GameVehicle* self) {
    out.clear();
    if (!ctx.nav || !ctx.nav->ready()) { out = {to}; return true; }
    if (vnavStale(ctx)) buildVNav(ctx);   // otherwise the rolling sweep (tick) keeps it fresh
    VNav& g = vnav_;
    auto mine = [&](size_t c) {   // under the planning vehicle's own footprint (+ clearance): free for it
        if (!self) return false;
        const float x = g.ox + ((float)(c % (size_t)g.w) + 0.5f) * g.cell - self->pos.x, z = g.oz + ((float)(c / (size_t)g.w) + 0.5f) * g.cell - self->pos.z;
        const float cs = std::cos(self->yaw), sn = std::sin(self->yaw);
        const float lx = x * cs - z * sn, lz = x * sn + z * cs;   // vehicle local (X right, Z forward)
        return std::fabs(lx) <= 0.5f * def.width + 1.6f && std::fabs(lz) <= 0.5f * def.length + 1.6f;
    };
    auto open_ = [&](size_t c) { return g.free[c] || (fast && g.car[c]) || mine(c); };
    auto idx = [&](float x, float z, int& i, int& j) { i = (int)std::floor((x - g.ox) / g.cell); j = (int)std::floor((z - g.oz) / g.cell); return i >= 0 && j >= 0 && i < g.w && j < g.h; };
    auto snap = [&](V3 p, int& si, int& sj) {   // nearest free cell (spiral, 6 m)
        int i, j; if (!idx(p.x, p.z, i, j)) return false;
        for (int r = 0; r <= 10; ++r) for (int dj = -r; dj <= r; ++dj) for (int di = -r; di <= r; ++di) {
            if (std::max(std::abs(di), std::abs(dj)) != r) continue;
            const int a = i + di, b = j + dj;
            if (a >= 0 && b >= 0 && a < g.w && b < g.h && (g.free[(size_t)b * g.w + a] || mine((size_t)b * g.w + a))) { si = a; sj = b; return true; }   // ends on free street
        }
        return false;
    };
    int si, sj, gi, gj;
    if (!snap(from, si, sj) || !snap(to, gi, gj)) return false;
    const size_t n = (size_t)g.w * g.h;
    std::vector<float> cost(n, 1e30f);
    std::vector<int> prev(n, -1);
    using E = std::pair<float, int>;
    std::priority_queue<E, std::vector<E>, std::greater<E>> open;
    const int s0 = sj * g.w + si, goal = gj * g.w + gi;
    cost[(size_t)s0] = 0.f; open.push({0.f, s0});
    static const int D[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {-1, 1}, {1, -1}, {-1, -1}};
    int expanded = 0;
    while (!open.empty() && expanded < 400000) {
        const auto [f, c] = open.top(); open.pop();
        if (c == goal) break;
        const int ci = c % g.w, cj = c / g.w;
        const float hc = std::hypot((float)(ci - gi), (float)(cj - gj));
        if (f > cost[(size_t)c] + hc + 1e-3f) continue;
        ++expanded;
        for (const auto& d : D) {
            const int a = ci + d[0], b = cj + d[1];
            if (a < 0 || b < 0 || a >= g.w || b >= g.h) continue;
            const int nb = b * g.w + a;
            if (!open_((size_t)nb)) continue;
            if (d[0] && d[1] && (!open_((size_t)cj * g.w + a) || !open_((size_t)b * g.w + ci))) continue;   // no corner cutting
            const float step = (d[0] && d[1] ? 1.4142f : 1.f) * (1.f + 0.6f * (float)g.near[(size_t)nb]) + (g.car[(size_t)nb] ? 4.f : 0.f);
            const float nc = cost[(size_t)c] + step;
            if (nc < cost[(size_t)nb]) { cost[(size_t)nb] = nc; prev[(size_t)nb] = c; open.push({nc + std::hypot((float)(a - gi), (float)(b - gj)), nb}); }
        }
    }
    if (prev[(size_t)goal] < 0 && goal != s0) return false;
    std::vector<int> cells;
    for (int c = goal; c >= 0; c = (c == s0 ? -1 : prev[(size_t)c])) cells.push_back(c);
    std::reverse(cells.begin(), cells.end());
    auto ctr = [&](int c) { return V3{g.ox + (c % g.w + 0.5f) * g.cell, 0.f, g.oz + (c / g.w + 0.5f) * g.cell}; };
    auto lineFree = [&](int a, int b) {   // straight segment over free cells only
        const V3 A = ctr(a), Bp = ctr(b);
        const int steps = (int)(std::hypot(Bp.x - A.x, Bp.z - A.z) / (0.5f * g.cell)) + 1;
        for (int k = 0; k <= steps; ++k) { int i, j; const float t = (float)k / steps; if (!idx(A.x + (Bp.x - A.x) * t, A.z + (Bp.z - A.z) * t, i, j) || !open_((size_t)j * g.w + i)) return false; }
        return true;
    };
    size_t k = 0;   // string pulling
    out.push_back(ctr(cells[0]));
    while (k + 1 < cells.size()) {
        size_t far = k + 1;
        for (size_t m = cells.size() - 1; m > k + 1; --m) if (lineFree(cells[k], cells[m])) { far = m; break; }
        out.push_back(ctr(cells[far]));
        k = far;
    }
    for (V3& p : out) p.y = ctx.nav->surface(p.x, p.z);
    return true;
}

int Vehicles::vehicleOf(SquadId squad) const {
    for (const GameVehicle& v : list_) {
        if (v.phase == VehiclePhase::Wreck) continue;
        if (v.squad == squad) return v.id;
    }
    return -1;
}
int Vehicles::at(float x, float z, float r) const {
    int best = -1; float bd = 1e9f;
    for (const GameVehicle& v : list_) {
        const float d = std::hypot(v.pos.x - x, v.pos.z - z);
        if (d < 0.5f * def.length + r && d < bd) { bd = d; best = v.id; }
    }
    return best;
}
int Vehicles::aboard(int id) const { for (const GameVehicle& v : list_) if (v.id == id) return (int)v.crew.size(); return 0; }
bool Vehicles::inside(uint32_t soldier) const {
    for (const GameVehicle& v : list_) for (const SoldierId& s : v.crew) if (s.index == soldier) return true;
    return false;
}

void Vehicles::walkTo(GameContext& ctx, uint32_t i, V3 goal) {   // as Structures::walkTo
    SoldierPool& P = *ctx.soldiers;
    if (ctx.nav && ctx.nav->ready()) {
        V3 g;
        if (ctx.nav->nearestWalkable(goal, 2.5f, g, ctx.nav->island(P.pos[i].x, P.pos[i].z))) goal = g;
        goal.y = ctx.nav->surface(goal.x, goal.z);
    }
    PathFollow& pf = P.path[i];
    if (pf.request && ctx.nav) ctx.nav->cancel(pf.request);
    pf = PathFollow{};
    P.goal[i] = goal;
    P.home[i] = goal;
    P.stuckTime[i] = 0; P.progressPos[i] = P.pos[i]; P.repaths[i] = 0;
    if (ctx.nav && ctx.nav->ready()) pf.request = ctx.nav->requestPath(P.pos[i], goal);
    else pf.points = {goal};
    P.target[i].active = false;
    P.setState(i, SoldierState::Moving);
}

bool Vehicles::board(GameContext& ctx, SquadId squad, int id, std::string& msg) {
    GameVehicle* v = get(id);
    if (!v || v->phase != VehiclePhase::Ready) { msg = "No vehicle ready there"; return false; }
    if (!ctx.soldiers || !ctx.squads) return false;
    if (v->squad.valid() && v->squad != squad && !v->crew.empty()) { msg = "Another squad drives this vehicle"; return false; }
    Squad* sq = ctx.squads->get(squad);
    if (!sq) return false;
    SoldierPool& P = *ctx.soldiers;
    int room = capacityOf(*v) - (int)v->crew.size() - (int)v->boarding.size(), sent = 0;
    for (const SoldierId& m : sq->members) {
        if (room <= 0) break;
        if (!P.valid(m) || !P.alive(m.index) || P.state[m.index] == SoldierState::Descending || vehiclePost(P.building[m.index])) continue;
        bool already = false;
        for (const auto& b : v->boarding) if (b.s == m) already = true;
        if (already) continue;
        // nearest usable door (never a jammed / missing one)
        int door = -1; float bd = 1e9f;
        for (int d = 0; d < (int)def.doors.size(); ++d) {
            if (def.doors[(size_t)d].jammed || def.doors[(size_t)d].missing) continue;
            const float dd = dist2D(P.pos[m.index], doorWorld(*v, d)) + 0.8f * (float)std::count_if(v->boarding.begin(), v->boarding.end(), [d](const GameVehicle::Boarder& b) { return b.door == d; });
            if (dd < bd) { bd = dd; door = d; }
        }
        if (door < 0) break;
        v->boarding.push_back({m, door, -1.f});
        walkTo(ctx, m.index, doorWorld(*v, door));
        --room; ++sent;
    }
    if (!sent) { msg = room <= 0 ? "The vehicle is full" : "Nobody can board"; return false; }
    if (v->kind == 1 && v->crew.empty() && v->repairing.empty()) ++stats_.recrews;   // R20: a crew mans an empty gun Humvee
    v->squad = squad;
    char t[96];
    std::snprintf(t, sizeof(t), "%d soldier%s boarding the Humvee", sent, sent == 1 ? "" : "s");
    msg = t;
    return true;
}

void Vehicles::stepOut(GameContext& ctx, GameVehicle& v, uint32_t i, int door) {
    SoldierPool& P = *ctx.soldiers;
    V3 g = doorWorld(v, door);
    if (ctx.nav && ctx.nav->ready()) { V3 o; if (ctx.nav->nearestWalkable(g, 3.f, o)) g = o; g.y = ctx.nav->surface(g.x, g.z); }
    P.pos[i] = g; P.home[i] = g; P.goal[i] = g; P.vel[i] = {};
    P.post[i] = POST_NONE; P.building[i] = ~0u;
    P.path[i] = PathFollow{};
    P.yaw[i] = v.yaw + (def.doors[(size_t)door].side > 0 ? kPi * 0.5f : -kPi * 0.5f);
    P.setState(i, SoldierState::Idle);
    v.doorOpen[(size_t)door] = true; v.doorSince[(size_t)door] = 0.f;
    ++stats_.unloaded;
}

bool Vehicles::unload(GameContext& ctx, int id, std::string& msg) { return unload(ctx, id, {}, msg); }

bool Vehicles::unload(GameContext& ctx, int id, const std::vector<SoldierId>& who, std::string& msg) {
    GameVehicle* v = get(id);
    if (!v || v->crew.empty()) { msg = "Nobody aboard"; return false; }
    std::vector<SoldierId> out, stay;
    for (const SoldierId& s : v->crew) {
        const bool pick = who.empty() || std::find(who.begin(), who.end(), s) != who.end();
        (pick ? out : stay).push_back(s);
    }
    if (out.empty()) { msg = "None of them is aboard"; return false; }
    if (std::fabs(v->sim.speed) > 0.5f) { v->driving = false; v->path.clear(); }   // stop first, then everyone out
    // r18 (owner): unloading under attack, the squad climbs out on the side away from the nearest zombie (within 30 m,
    // horde field) and fights from there (Idle on the ground: SoldierAI engages at once)
    std::vector<int> doors;
    {
        int away = 0;
        if (ctx.horde) {
            const ZombieField& f = ctx.horde->field();
            float best = 30.f;
            V3 z{};
            bool found = false;
            if (f.tilesX && f.tileSize > 0.f)
                for (uint32_t t = 0; t < f.tiles.size(); ++t)
                    for (uint32_t q = 0; q < f.tiles[t].samples; ++q) {
                        const V3 p = f.tiles[t].pos[q];
                        const float d = std::hypot(p.x - v->pos.x, p.z - v->pos.z);
                        if (d < best) { best = d; z = p; found = true; }
                    }
            if (found) {
                const float rx = std::cos(v->yaw), rz = -std::sin(v->yaw);   // vehicle +X (door side +1)
                away = ((z.x - v->pos.x) * rx + (z.z - v->pos.z) * rz) > 0.f ? -1 : 1;
                ++stats_.awayUnloads;
            }
        }
        for (int d = 0; d < 4 && d < (int)def.doors.size(); ++d)
            if (!def.doors[(size_t)d].jammed && !def.doors[(size_t)d].missing && (away == 0 || def.doors[(size_t)d].side == away)) doors.push_back(d);
        if (doors.empty())
            for (int d = 0; d < 4 && d < (int)def.doors.size(); ++d) if (!def.doors[(size_t)d].jammed && !def.doors[(size_t)d].missing) doors.push_back(d);
    }
    int k = 0;
    for (const SoldierId& s : out) {
        int door = doors.empty() ? k % 4 : doors[(size_t)k % doors.size()];
        for (int t = 0; t < 4 && (def.doors[(size_t)door].jammed || def.doors[(size_t)door].missing); ++t) door = (door + 1) % 4;
        v->leaving.push_back({s, door, -0.35f * (float)(k / 4) - 0.12f * (float)(k % 4)});
        ++k;
    }
    v->crew = stay;
    msg = stay.empty() ? "Unloading" : "Unloading " + std::to_string(out.size());
    return true;
}

bool Vehicles::randomGoal(const GameContext& ctx, const GameVehicle& self, float radius, uint32_t& rng, V3& out) {   // TEST HOOK (soak)
    const V3 from = self.pos;
    if (!ctx.nav || !ctx.nav->ready()) return false;
    if (vnavStale(ctx)) buildVNav(ctx);   // otherwise the rolling sweep (tick) keeps it fresh
    const VNav& g = vnav_;
    for (int tries = 0; tries < 200; ++tries) {
        rng = rng * 1664525u + 1013904223u; const float a = (float)(rng >> 8) / 16777216.f * 6.2831853f;
        rng = rng * 1664525u + 1013904223u; const float r = 12.f + (float)(rng >> 8) / 16777216.f * (radius - 12.f);
        const float x = from.x + std::sin(a) * r, z = from.z + std::cos(a) * r;
        const int i = (int)std::floor((x - g.ox) / g.cell), j = (int)std::floor((z - g.oz) / g.cell);
        if (i < 2 || j < 2 || i >= g.w - 2 || j >= g.h - 2 || !g.free[(size_t)j * g.w + i]) continue;
        out = {x, ctx.nav->surface(x, z), z};
        std::vector<V3> pth;
        if (!planPath(ctx, from, out, pth, false, &self) || pth.empty()) continue;   // cut off: another one (its own parked stamp is free for it, as in drive())
        return true;
    }
    return false;
}

bool Vehicles::drive(GameContext& ctx, int id, V3 goal) {
    GameVehicle* v = get(id);
    if (!v || v->phase != VehiclePhase::Ready) return false;
    if (v->crew.empty()) { notice("The Humvee needs a driver", true, v->pos); return false; }
    std::vector<V3> path;
    if (!planPath(ctx, v->pos, goal, path, v->mode == DriveMode::Fast, v) || path.empty()) {
        vnav_.complete = false;   // a stale grid (window moved / cars moved): rebuild once and retry
        if (!planPath(ctx, v->pos, goal, path, v->mode == DriveMode::Fast, v) || path.empty()) {
            SDL_Log("vehicles: no route from %.1f %.1f to %.1f %.1f", v->pos.x, v->pos.z, goal.x, goal.z);
            notice("No route for the Humvee", true, goal); return false;
        }
    }
    v->path = path;
    v->goal = path.back(); v->pathI = 0; v->driving = true; v->blocked = false; v->blockedFor = 0.f; v->straight = false; v->reverses = 0; v->reverseT = 0.f; v->noProgress = 0; v->squeezeT = 0.f; v->turnT = 0.f; v->backT = 0.f;
    for (size_t d = 0; d < 4; ++d) if (v->doorOpen[d]) { v->doorOpen[d] = false; v->doorSince[d] = 0.f; }
    ++stats_.drives;
    return true;
}

void Vehicles::damage(GameContext& ctx, GameVehicle& v, float hp, const char* why) {
    if (v.phase == VehiclePhase::Wreck || hp <= 0.f) return;
    const std::string w = why ? why : "";
    const int cause = w.rfind("overrun", 0) == 0 ? 0 : (w.rfind("rammed", 0) == 0 || w.rfind("hit too many", 0) == 0) ? 1 : w.rfind("ran over", 0) == 0 ? 2 : 3;
    v.dmgBy[(size_t)cause] += hp;
    v.hp -= hp;
    if (v.hp > 0.f) return;
    {   // the notice names what did most of the damage (not just the last blow)
        static const char* kCause[4] = {"overrun by zombies", "too many collisions", "ran over too many zombies", nullptr};
        size_t top = 0;
        for (size_t c = 1; c < 4; ++c) if (v.dmgBy[c] > v.dmgBy[top]) top = c;
        if (kCause[top]) why = kCause[top];
        SDL_Log("vehicles: DESTROYED %d at %.1f %.1f: zombies %.0f, collisions %.0f, run-overs %.0f, other %.0f hp", v.id, v.pos.x, v.pos.z, v.dmgBy[0], v.dmgBy[1], v.dmgBy[2], v.dmgBy[3]);
    }
    // destroyed: explodes, everyone inside dies (owner 14f), the burnt wreck stays as an obstacle
    v.hp = 0.f; v.phase = VehiclePhase::Wreck; v.driving = false; v.path.clear(); v.sim.setSpeed(0.f);
    ++stats_.destroyed;
    if (v.kind == 1) bailOut(ctx, v);   // R20: the gun Humvee crew survives (hybrid squad next to the burning wreck)
    else if (ctx.soldiers) {
        SoldierPool& P = *ctx.soldiers;
        int k = 0;
        auto kill = [&](const SoldierId& s) {
            if (!P.valid(s) || !P.alive(s.index)) return;
            const uint32_t i = s.index;
            const float a = 1.3f * (float)k++;   // bodies thrown around the wreck
            P.post[i] = POST_NONE; P.building[i] = ~0u;
            P.pos[i] = toWorld(v, {1.6f * std::cos(a), 0.f, 1.8f * std::sin(a)});
            if (ctx.nav && ctx.nav->ready()) { V3 o; if (ctx.nav->nearestWalkable(P.pos[i], 3.f, o)) P.pos[i] = o; P.pos[i].y = ctx.nav->surface(P.pos[i].x, P.pos[i].z); }
            P.health[i] = 0.f;   // SoldierAI turns it into Dying (death clip, reanimation rules as for any soldier)
            ++stats_.crewKilled;
        };
        for (const SoldierId& s : v.crew) kill(s);
        for (const auto& b : v.boarding) if (b.atDoor >= 0.f) kill(b.s);
    }
    v.crew.clear(); v.boarding.clear(); v.leaving.clear(); v.squad = SquadId{};
    if (exploded) exploded(v);
    if (ctx.events) ctx.events->cues.push_back({AudioCueKind::AlertCasualty, v.pos, 1.f});
    NoiseEvent n; n.pos = v.pos; n.intensity = 2.f; n.radius = 120.f; n.duration = 6.f;
    noise_.push_back(n);
    notice(std::string(v.kind == 1 ? "Gun Humvee destroyed" : "Humvee destroyed") + (why ? std::string(" (") + why + ")" : std::string()) + (v.kind == 1 ? ": the crew bailed out" : ""), true, v.pos);
}

bool Vehicles::driveStraight(GameContext&, int id, V3 goal) {   // TEST HOOK
    GameVehicle* v = get(id);
    if (!v || v->phase != VehiclePhase::Ready || v->crew.empty()) return false;
    v->path = {goal}; v->pathI = 0; v->goal = goal; v->driving = true; v->blocked = false; v->blockedFor = 0.f; v->straight = true;
    ++stats_.drives;
    return true;
}

void Vehicles::setMode(int id, DriveMode m) { if (GameVehicle* v = get(id)) v->mode = m; }

bool Vehicles::handleMove(GameContext& ctx, const std::vector<SquadId>& squads, V3 goal) {
    bool used = false;
    for (const SquadId& s : squads) {
        const int id = vehicleOf(s);
        GameVehicle* v = id >= 0 ? get(id) : nullptr;
        if (!v || v->crew.empty()) continue;
        // the squad rides when its living members are aboard (boarders still walking get the order normally)
        bool allIn = true;
        if (ctx.squads && ctx.soldiers) if (const Squad* sq = ctx.squads->get(s))
            for (const SoldierId& m : sq->members) if (ctx.soldiers->valid(m) && ctx.soldiers->alive(m.index) && !vehiclePost(ctx.soldiers->building[m.index])) allIn = false;
        if (!allIn) continue;
        used = drive(ctx, id, goal) || used;
    }
    return used;
}

void Vehicles::park(GameVehicle& v, bool on) {
    if (on && v.obstacle == ~0u && addObstacle) { v.obstacle = addObstacle(v); v.stampPos = v.pos; v.stampYaw = v.yaw; }
    else if (!on && v.obstacle != ~0u) { if (removeObstacle) removeObstacle(v.obstacle); v.obstacle = ~0u; v.stampGhost = 2.5f; }
}

void Vehicles::preAi(GameContext& ctx) {
    if (!ctx.soldiers) return;
    SoldierPool& P = *ctx.soldiers;
    for (GameVehicle& v : list_) {
        for (const SoldierId& s : v.crew)   // passengers ride along (hidden; position for selection / squad centre)
            if (P.valid(s)) { P.pos[s.index] = toWorld(v, {0.f, 0.f, 0.f}); P.vel[s.index] = {}; P.yaw[s.index] = v.yaw; }
        // boarders: a new player order for their squad cancels the boarding (it walks where the player said)
        v.boarding.erase(std::remove_if(v.boarding.begin(), v.boarding.end(), [&](const GameVehicle::Boarder& b) {
            return !P.valid(b.s) || !P.alive(b.s.index) || (P.state[b.s.index] != SoldierState::Moving && P.state[b.s.index] != SoldierState::Idle && b.atDoor < 0.f);
        }), v.boarding.end());
    }
}

uint32_t Vehicles::carAhead(const GameContext& ctx, const GameVehicle& v) const {
    (void)ctx;
    Obb b;
    if (v.blockCar != ~0u && carBox && carBox(v.blockCar, b)) return v.blockCar;
    if (!carAt) return ~0u;
    const float hl = 0.5f * def.length;
    for (float z = hl + 0.3f; z <= hl + 5.f; z += 0.5f)   // the nearest car in front of the bumper (within ~5 m)
        for (float x : {0.f, -0.7f, 0.7f}) {
            const V3 p = toWorld(v, {x, 0.f, z});
            const uint32_t c = carAt(p.x, p.z);
            if (c != ~0u && (!carBox || carBox(c, b))) return c;
        }
    return ~0u;
}

bool Vehicles::clearCar(GameContext& ctx, int id, std::string& msg) {
    GameVehicle* v = get(id);
    if (!v || v->phase != VehiclePhase::Ready) { msg = "No vehicle ready"; return false; }
    if (!ctx.soldiers || v->crew.empty()) { msg = "Nobody in the Humvee"; return false; }
    if (!v->clearing.empty()) { msg = "The driver is already clearing a car"; return false; }
    if (std::fabs(v->sim.speed) > 0.5f) { msg = "Stop the Humvee first"; return false; }
    const uint32_t car = carAhead(ctx, *v);
    Obb box;
    if (car == ~0u || !carBox || !carBox(car, box)) { msg = "No car in front of the Humvee"; return false; }
    v->driving = false; v->path.clear();
    const SoldierId drv = v->crew.front();   // the driver (first aboard)
    v->crew.erase(v->crew.begin());
    int door = 0;
    if (def.doors.empty() || def.doors[0].jammed || def.doors[0].missing) door = 1;
    stepOut(ctx, *v, drv.index, door);
    // his work spot: beside the car, on the Humvee's side
    float dx = v->pos.x - box.cx, dz = v->pos.z - box.cz;
    const float l = std::max(0.01f, std::hypot(dx, dz));
    dx /= l; dz /= l;
    GameVehicle::Clearer c;
    c.s = drv; c.car = car; c.phase = 1;
    c.spot = {box.cx + dx * (std::max(box.hx, box.hz) + 0.6f), v->pos.y, box.cz + dz * (std::max(box.hx, box.hz) + 0.6f)};
    if (ctx.nav && ctx.nav->ready()) { V3 o; if (ctx.nav->nearestWalkable(c.spot, 3.f, o)) c.spot = o; c.spot.y = ctx.nav->surface(c.spot.x, c.spot.z); }
    walkTo(ctx, drv.index, c.spot);
    v->clearing.push_back(c);
    ++stats_.clearOrders;
    msg = "The driver steps out to clear the car";
    return true;
}

void Vehicles::preCombat(const GameContext& ctx, std::vector<HordeSoldier>& caps, std::vector<HitRequest>& hits) const {
    hits.clear();
    hits.insert(hits.end(), turretHits_.begin(), turretHits_.end());   // R20 turret rounds of this tick
    for (const GameVehicle& v : list_) {
        if (v.phase != VehiclePhase::Ready) continue;
        const float hl = 0.5f * def.length, hw = 0.5f * def.width;
        for (int k = 0; k < kCapsules; ++k) {   // front, middle, rear: the body (zombies press on it, the horde counts them)
            HordeSoldier h;
            h.pos = toWorld(v, {0.f, 0.f, (float)(k - 1) * (hl - hw)});
            h.pos.y = v.pos.y;
            h.radius = hw - 0.05f; h.height = def.height;
            // a crewed Humvee is prey (the people inside); empty it is only an obstacle (engine noise draws them too)
            h.attraction = v.crew.empty() || !ctx.cfg ? 0.f : 0.7f * ctx.cfg->threat.soldierAttraction;
            h.packedId = kCapsuleIndex | ((uint32_t)(v.id * kCapsules + k) << 16);
            if (k == 1 && v.kind == 1 && v.lockActive) { h.hasLock = true; h.lockPos = v.lockPos; }   // R20 turret: exact zombie at the lock
            caps.push_back(h);
        }
        // owner 14f run-over: Fast mode at speed kills zombies in front of the bumper (rays at knee height)
        if (v.mode != DriveMode::Fast || v.sim.speed < cfg.runOverSpeed || v.crew.empty()) continue;
        const float c = std::cos(v.yaw), sn = std::sin(v.yaw);
        const V3 fwd{sn, 0.f, c};
        const float reach = cfg.runOverReach + 0.1f + 2.f * v.sim.speed * (float)kTickDt;
        for (int r = 0; r < 4; ++r) {
            const float x = (-0.85f + 0.5667f * (float)r) * (hw / 1.1f);
            for (float y : {0.45f, 1.0f}) {
                HitRequest h;
                h.origin = toWorld(v, {x, 0.f, hl - 0.1f});
                h.origin.y = v.pos.y + y;
                h.dir = fwd;
                h.maxDist = reach;
                h.damage = cfg.runOverDamage;
                h.shooterPacked = kRunOverIndex | ((uint32_t)v.id << 16);
                h.flags = (r == 1 || r == 2) && y > 0.9f ? 1u : 0u;   // full blood; the centre rays at chest height take heads off
                hits.push_back(h);
            }
        }
    }
}

void Vehicles::tick(GameContext& ctx) {
    const float dt = ctx.dt;
    SoldierPool* P = ctx.soldiers;
    // rolling vehicle-grid sweep (no 40 ms full build at a move order): a few rows a tick while any vehicle exists
    if (!list_.empty() && ctx.nav && ctx.nav->ready()) {
        vnavAlloc(ctx);
        VNav& g = vnav_;
        const int j1 = std::min(g.h, g.sweepJ + kVNavRowsPerTick);
        vnavRows(ctx, g.sweepJ, j1, 0, g.w);
        g.sweepJ = j1;
        if (g.sweepJ >= g.h) { g.sweepJ = 0; g.complete = true; g.builtAt = ctx.time; }
    } else if (list_.empty()) vnav_.complete = false;   // not swept while there is no vehicle: full build when one needs it
    // ---- 2b: zombies on the Humvee (latest contacts of the body capsules) and run-over kills (this tick's kills)
    turretHits_.clear();
    for (GameVehicle& v : list_) v.attackers = 0;
    if (ctx.horde)
        for (const SoldierContact& c : ctx.horde->contacts()) {
            if ((c.packedId & 0xFFFFu) != kCapsuleIndex) continue;
            if (GameVehicle* v = get((int)((c.packedId >> 16) / kCapsules))) v->attackers += c.attackers;
        }
    if (ctx.events)
        for (const KillEvent& k : ctx.events->kills) {
            for (GameVehicle& g : list_)   // R20: kills by a gun Humvee turret (rounds carry the gunner's id)
                if (g.kind == 1 && g.gunner.valid() && k.shooterPacked == g.gunner.packed()) { ++g.turretKills; ++stats_.turretKills; }
            if ((k.shooterPacked & 0xFFFFu) != kRunOverIndex) continue;
            GameVehicle* v = get((int)(k.shooterPacked >> 16));
            if (!v || v->phase != VehiclePhase::Ready) continue;
            ++v->runOvers; ++stats_.runOvers;
            v->sim.setSpeed(v->sim.speed * cfg.runOverSlow);
            v->sim.impulse(-0.35f, 0.f, (v->runOvers & 1u) ? 0.03f : -0.03f);   // a bump under a wheel
            ctx.events->cues.push_back({AudioCueKind::VehicleRunOver, k.pos, 1.2f});
            ctx.events->cues.push_back({AudioCueKind::ImpactMetal, k.pos, 0.5f});   // thump on the bull bar
            // owner R18 #2: satisfying: the body is flung forward / up with gore (a tiny blast just behind it)
            if (fling && cfg.runOverFling > 0.f && v->flingT > 0.12f) {
                v->flingT = 0.f;
                fling({k.pos.x - std::sin(v->yaw) * 0.9f, v->pos.y + 0.2f, k.pos.z - std::cos(v->yaw) * 0.9f}, 1.8f, 7.f * cfg.runOverFling, 0.3f);
            }
            damage(ctx, *v, cfg.runOverHp, "ran over too many zombies");
        }
    for (GameVehicle& v : list_) {
        if (v.phase != VehiclePhase::Ready || v.attackers <= 0) { v.attackCue = 0.f; continue; }
        v.shakeT += dt;
        if (std::fabs(v.sim.speed) > cfg.shakeOffSpeed) {   // R19 (A): driving shakes them off: no damage, knocked down
            if (fling && v.shakeT >= cfg.shakeOffInterval) {
                v.shakeT = 0.f; ++stats_.shakeOffs;
                for (int k = -1; k <= 1; ++k) {   // a light push at each body capsule: they fall (not killed)
                    const V3 c = toWorld(v, {0.f, 0.f, (float)k * (0.5f * def.length - 0.5f * def.width)});
                    fling({c.x, v.pos.y + 0.3f, c.z}, 0.5f * def.width + 1.0f, 4.f, 0.05f);
                }
            }
            v.attackCue = 0.f;
            continue;
        }
        const float dmg = (float)v.attackers * cfg.zombieDps * dt;
        stats_.zombieDamage += dmg;
        v.attackCue -= dt;
        if (v.attackCue <= 0.f) {
            v.attackCue = 0.45f;
            ++stats_.zombieHits;
            if (ctx.events) ctx.events->cues.push_back({AudioCueKind::ZombieAttackMetal, v.pos, std::min(1.5f, 0.6f + 0.05f * (float)v.attackers)});
        }
        damage(ctx, v, dmg, "overrun by zombies");
    }
    for (GameVehicle& v : list_) {
        for (float& d : v.doorSince) d += dt;
        v.stampGhost = std::max(0.f, v.stampGhost - dt);
        v.sinceRam += dt;
        v.flingT += dt;
        v.sinceKnock += dt;
        v.squeezeT = std::max(0.f, v.squeezeT - dt);
        v.prev = v.cur;
        GroundFn ground = [&](float x, float z) { return groundAt(ctx, v, x, z); };
        // ---- airdrop: VehicleSim timeline (descent under 4 canopies, touchdown kick, canopies collapse / dissolve)
        if (v.phase == VehiclePhase::Airdrop) {
            v.dropT += dt;
            v.drop = humveeAirdrop(v.dropT, 62.f, (uint32_t)v.id);
            v.pos = {v.dropAt.x + v.drop.bodyPos.x, v.dropAt.y + v.drop.bodyPos.y, v.dropAt.z + v.drop.bodyPos.z};
            if (v.drop.kickNow) {
                ++stats_.landed;
                NoiseEvent n; n.pos = v.dropAt; n.intensity = 0.8f; n.radius = 45.f; n.duration = 3.f;
                noise_.push_back(n);
                if (ctx.events) { ctx.events->fx.push_back({FxKind::Landing, SoldierId{}, v.dropAt, {0, 1, 0}}); ctx.events->cues.push_back({AudioCueKind::ContainerLand, v.dropAt, 1.f}); }
                notice("Humvee down", false, v.dropAt);
            }
            if (v.drop.phase >= 2 && v.sim.time == 0.f) { v.sim.reset(v.dropAt, v.yaw, ground); v.sim.impulse(v.drop.kickVy, v.drop.kickPitchRate, v.drop.kickRollRate); }
            if (v.drop.phase >= 2) { v.sim.step(dt, {}, v.mode, ground); v.pos = v.sim.pos; }
            if (v.drop.phase >= 4) { v.phase = VehiclePhase::Ready; v.pos = v.sim.pos; }
            v.cur.pos = v.pos; v.cur.yaw = v.yaw;
            v.cur.heave = v.drop.phase >= 2 ? v.sim.heave : 0.f; v.cur.pitch = v.drop.phase >= 2 ? v.sim.pitch : v.drop.bodyPitch; v.cur.roll = v.drop.phase >= 2 ? v.sim.roll : v.drop.bodyRoll;
            for (int w = 0; w < 4; ++w) { v.cur.wheelY[w] = v.drop.phase >= 2 ? v.sim.wheels[w].centerY - v.pos.y : -1e9f; v.cur.spin[w] = 0.f; v.cur.steer[w] = 0.f; }
            if (v.dropT <= dt + 1e-4f) v.prev = v.cur;
            continue;
        }
        if (v.phase == VehiclePhase::Wreck) { v.prev = v.cur; continue; }
        if (v.kind == 1) { turretTick(ctx, v); driverJobs(ctx, v); }   // R20 gun Humvee (VehiclesTurret.cpp)
        // ---- 2c: the driver out dismantling the car in front, then back in
        if (P) {
            for (size_t k = 0; k < v.clearing.size();) {
                GameVehicle::Clearer& c = v.clearing[k];
                const uint32_t i = c.s.index;
                if (!P->valid(c.s) || !P->alive(i)) { v.clearing.erase(v.clearing.begin() + (long)k); continue; }
                Obb box;
                const bool carThere = carBox && carBox(c.car, box);
                const float d = dist2D(P->pos[i], c.spot);
                bool back = !carThere;
                if (!back && c.phase <= 1) {
                    if (d < cfg.clearReach) c.phase = 2;
                    else if (P->state[i] == SoldierState::Idle && P->stateTime[i] > 2.f) walkTo(ctx, i, c.spot);
                }
                if (!back && c.phase == 2) {
                    if (P->state[i] == SoldierState::Idle && d < cfg.clearReach + 0.8f) {   // works (fights first: SoldierAI)
                        c.work += dt;
                        P->yaw[i] = std::atan2(box.cx - P->pos[i].x, box.cz - P->pos[i].z);
                        c.cue -= dt;
                        if (c.cue <= 0.f) { c.cue = 1.4f; if (ctx.events) ctx.events->cues.push_back({AudioCueKind::ImpactMetal, {box.cx, P->pos[i].y + 0.6f, box.cz}, 0.6f}); }
                    } else if (P->state[i] == SoldierState::Idle && P->stateTime[i] > 2.f && d > 3.f) walkTo(ctx, i, c.spot);
                    if (c.work >= cfg.driverClearTime) {
                        if (removeCar) removeCar(c.car);
                        ++stats_.carsCleared;
                        vnavLocal(ctx, {box.cx, v.pos.y, box.cz}, 8.f);   // the street is open: fresh cells there
                        if (v.blockCar == c.car) v.blockCar = ~0u;
                        notice("Car cleared: the driver climbs back in", false, {box.cx, v.pos.y, box.cz});
                        back = true;
                    }
                }
                if (back) {   // back to the driver's door and in (the boarding path)
                    int door = 0;
                    if (def.doors.empty() || def.doors[0].jammed || def.doors[0].missing) door = 1;
                    if (door < (int)def.doors.size()) { v.boarding.push_back({c.s, door, -1.f}); walkTo(ctx, i, doorWorld(v, door)); ++stats_.reboarded; }
                    v.clearing.erase(v.clearing.begin() + (long)k);
                    continue;
                }
                ++k;
            }
        }
        // ---- boarding: at the door -> open it -> climb in (staggered per door)
        if (P) {
            for (size_t k = 0; k < v.boarding.size();) {
                GameVehicle::Boarder& b = v.boarding[k];
                const uint32_t i = b.s.index;
                const V3 door = doorWorld(v, b.door);
                if (b.atDoor < 0.f && dist2D(P->pos[i], door) < cfg.boardReach) {
                    b.atDoor = 0.f; P->vel[i] = {}; P->setState(i, SoldierState::Idle);
                    if (!v.doorOpen[(size_t)b.door]) { v.doorOpen[(size_t)b.door] = true; v.doorSince[(size_t)b.door] = 0.f; }
                }
                if (b.atDoor >= 0.f) {
                    b.atDoor += dt;
                    P->pos[i] = door; P->vel[i] = {};
                    // one at a time through a door
                    bool first = true;
                    for (size_t j = 0; j < k; ++j) if (v.boarding[j].door == b.door && v.boarding[j].atDoor >= 0.f) first = false;
                    if (first && b.atDoor >= cfg.doorTime + cfg.boardStep && v.sim.speed < 0.3f) {
                        P->post[i] = POST_INSIDE; P->building[i] = kVehiclePost | (uint32_t)v.id;
                        P->path[i] = PathFollow{}; P->setState(i, SoldierState::Idle);
                        P->target[i].active = false;
                        v.crew.push_back(b.s);
                        if (v.kind == 1) {   // R20 roles: the MG soldier mans the turret, the other one drives (driver first)
                            if (P->cls[i] == SoldierClass::MachineGunner && !v.gunner.valid()) v.gunner = b.s;
                            else if (!v.driver.valid()) v.driver = b.s;
                            if (v.driver.valid() && v.crew.front() != v.driver) { auto it = std::find(v.crew.begin(), v.crew.end(), v.driver); if (it != v.crew.end()) std::iter_swap(v.crew.begin(), it); }
                        }
                        ++stats_.boarded;
                        v.boarding.erase(v.boarding.begin() + (long)k);
                        bool more = false;
                        for (const auto& o : v.boarding) if (o.door == b.door) more = true;
                        if (!more) { v.doorOpen[(size_t)b.door] = false; v.doorSince[(size_t)b.door] = 0.f; }
                        continue;
                    }
                }
                ++k;
            }
            for (size_t k = 0; k < v.leaving.size();) {   // unloading, staggered
                GameVehicle::Leaver& l = v.leaving[k];
                l.t += dt;
                if (l.t >= 0.f && P->valid(l.s)) {
                    if (!v.doorOpen[(size_t)l.door]) { v.doorOpen[(size_t)l.door] = true; v.doorSince[(size_t)l.door] = 0.f; }
                    if (l.t >= cfg.doorTime * 0.6f) { stepOut(ctx, v, l.s.index, l.door); v.leaving.erase(v.leaving.begin() + (long)k); continue; }
                } else if (!P->valid(l.s)) { v.leaving.erase(v.leaving.begin() + (long)k); continue; }
                ++k;
            }
            if (v.leaving.empty() && v.boarding.empty() && !v.driving)
                for (size_t d = 0; d < 4; ++d) if (v.doorOpen[d] && v.doorSince[d] > 1.2f) { v.doorOpen[d] = false; v.doorSince[d] = 0.f; }
            if (v.crew.empty() && v.boarding.empty()) v.squad = SquadId{};
        }
        // ---- driving: path -> pure pursuit -> VehicleSim (suspension) -> footprint check
        if (v.pathReq && ctx.nav) {
            std::vector<V3> pts; bool failed = false;
            if (ctx.nav->poll(v.pathReq, pts, failed)) {
                v.pathReq = 0;
                if (failed || pts.empty()) { v.driving = false; notice("No route for the Humvee", true, v.goal); }
                else { v.path = pts; v.pathI = 0; }
            }
        }
        DriveInput in;
        if (v.driving && !v.path.empty() && v.crew.size() > 0) {
            if (v.obstacle != ~0u) park(v, false);
            while (v.pathI + 1 < v.path.size() && dist2D(v.pos, v.path[v.pathI]) < cfg.lookAhead) ++v.pathI;
            const V3 tgt = v.path[v.pathI];
            const float toGoal = dist2D(v.pos, v.path.back());
            const float want = std::atan2(tgt.x - v.pos.x, tgt.z - v.pos.z);
            const float err = wrapPi(want - v.yaw);
            in.steer = std::clamp(err / VehicleSim::kMaxSteer, -1.f, 1.f);
            const float top = v.sim.topSpeed(v.mode);
            const float corner = std::max(0.35f, 1.f - std::fabs(err) * 0.9f);
            const float stopDist = v.sim.speed * v.sim.speed / (2.f * (float)VehicleSim::modeParams(v.mode).brake) + 1.f;
            const float target = toGoal < stopDist ? 0.f : top * corner;
            in.throttle = v.sim.speed < target - 0.3f ? 1.f : 0.f;
            in.brake = v.sim.speed > target + 0.5f ? std::clamp((v.sim.speed - target) / 3.f, 0.2f, 1.f) : 0.f;
            if (toGoal < cfg.arriveRadius && v.pathI + 1 >= v.path.size()) { v.driving = false; v.path.clear(); ++stats_.arrived; in = {}; in.brake = 1.f; }
            // owner R19 #10: turning round in tight spots. Target far behind the nose at low speed: a 3-point turn (reverse on
            // opposite lock until the nose points within ~60 deg of the route, then forward on full lock); a goal close
            // and nearly straight behind: just reverse to it.
            if (v.driving && v.turnT <= 0.f && v.backT <= 0.f && toGoal < 6.f && v.pathI + 1 >= v.path.size() && std::fabs(err) > 1.9f) {
                v.driving = false; v.path.clear(); ++stats_.arrived; in = {}; in.brake = 1.f;   // overshot by a few metres: park here
            }
            if (v.turnT < 0.f) v.turnT = std::min(0.f, v.turnT + dt);   // cooldown after a blocked reverse leg (forward leg first)
            if (v.driving && v.reverseT <= 0.f && v.turnT == 0.f && v.backT <= 0.f && std::fabs(v.sim.speed) < 1.5f && std::fabs(err) > 1.9f) {
                if (toGoal < 12.f && std::fabs(err) > 2.6f) { v.backT = 5.f; ++stats_.backups; }
                else { v.turnT = 2.4f; ++stats_.threePoint; }
            }
            if (v.driving && v.backT > 0.f) {
                v.backT = std::max(0.f, v.backT - dt);
                const float tailErr = wrapPi(want - (v.yaw + kPi));
                in = {}; in.reverse = toGoal < 2.f ? 0.4f : 1.f;
                in.steer = -std::clamp(tailErr / VehicleSim::kMaxSteer, -1.f, 1.f);   // reversing: the tail steers the other way
                if (std::fabs(tailErr) > 1.3f) v.backT = 0.f;                      // no longer behind: drive normally
            } else if (v.driving && v.turnT > 0.f) {
                v.turnT -= dt;
                in = {}; in.reverse = 1.f;
                in.steer = err >= 0.f ? -1.f : 1.f;   // reversing on opposite lock swings the nose towards the target
                if (v.turnT <= 0.f || std::fabs(err) < 1.05f) v.turnT = -1.5f;   // then the forward leg on full lock (1.5 s at least)
            }
            if (v.reverseT > 0.f) {   // backing out: opposite lock swings the nose towards the route
                v.reverseT -= dt;
                in = {}; in.reverse = 1.f;
                const float lock = err >= 0.f ? 1.f : -1.f;   // opposite lock swings the nose to the route; every 3rd try the other way
                in.steer = (v.reverses % 3 == 0) ? lock : -lock;
                if (v.reverseT <= 0.f) {
                    std::vector<V3> pth;
                    if (planPath(ctx, v.sim.pos, v.goal, pth, v.mode == DriveMode::Fast, &v) && !pth.empty()) { v.path = pth; v.pathI = 0; }
                }
            }
        } else if (!v.driving) in.brake = 1.f;
        const V3 before = v.sim.pos;
        const float yawBefore = v.sim.yaw;
        v.sim.step(dt, in, v.mode, ground);
        V3 hit;
        bool free = footprintFree(ctx, v, v.sim.pos, v.sim.yaw, &hit);
        if (!free && (v.driving || v.reverseT > 0.f || v.turnT > 0.f || v.backT > 0.f)) {   // a step that strictly reduces an existing overlap is allowed (turning / backing away)
            const int now = footprintHits(ctx, v, v.sim.pos, v.sim.yaw), was = footprintHits(ctx, v, before, yawBefore);
            if (was > 0 && now <= was) free = true;   // already overlapping (nav grid changed under it): may move out, never deeper
            if (v.squeezeT > 0.f && now <= 4) free = true;   // last resort (wedged front and back): graze past, never into a building
        }
        if (!free && propAt && knockProp && (std::fabs(v.sim.speed) > 0.8f || (v.blocked && (v.driving || v.reverseT > 0.f)))) {   // owner R18 #1: lamps, bins, hydrants, benches go down (also pushed over from a standstill)
            const uint32_t pr = propAt(hit.x, hit.z, 1.0f);
            const float sp = std::max(1.5f, std::fabs(v.sim.speed)), dir = (v.reverseT > 0.f || v.sim.speed < 0.f) ? -1.f : 1.f;
            if (pr != ~0u && knockProp(pr, dir * std::sin(v.sim.yaw), dir * std::cos(v.sim.yaw), sp)) {
                v.sinceKnock = 0.f; v.knockAt = hit; ++stats_.propsKnocked;
                v.sim.setSpeed(v.sim.speed * cfg.propKeepSpeed);
                v.sim.impulse(-0.2f, 0.f, 0.f);
                const int mat = propMaterial ? propMaterial(pr) : 0;
                if (ctx.events) ctx.events->cues.push_back({mat == 2 ? AudioCueKind::ImpactWood : mat == 0 ? AudioCueKind::ImpactMetal : AudioCueKind::ImpactConcrete, hit, std::min(1.5f, 0.5f + sp / 8.f)});
                NoiseEvent n; n.pos = hit; n.intensity = 0.6f; n.radius = 40.f; n.duration = 2.f;
                noise_.push_back(n);
                damage(ctx, v, cfg.propDamage, "hit too many lamp posts");
                free = footprintFree(ctx, v, v.sim.pos, v.sim.yaw);
            }
        }
        if (!free && v.mode == DriveMode::Fast && carAt && ramCar && v.blocked && (v.driving || v.reverseT > 0.f) && v.blockedFor > 0.25f
            && std::fabs(v.sim.speed) <= cfg.ramMinSpeed) {   // owner R18 #1: pressed against a parked car in Fast mode: shove it aside
            const uint32_t car = carAt(hit.x, hit.z);
            const float dir = (v.reverseT > 0.f || v.sim.speed < 0.f) ? -1.f : 1.f;
            if (car != ~0u && ramCar(car, dir * std::sin(v.sim.yaw), dir * std::cos(v.sim.yaw), 2.5f, 4.f, v.sim.pos)) {
                const bool again = car == v.lastRamCar && v.sinceRam < 2.f;   // pushing the same car: one scrape per 2 s
                v.lastRamCar = car; v.sinceRam = 0.f; ++stats_.rams; v.blockedFor = 0.f;
                if (ctx.events && !again) ctx.events->cues.push_back({AudioCueKind::VehicleRam, hit, 0.6f});
                if (!again) damage(ctx, v, 1.f, "rammed too many cars");
                free = footprintFree(ctx, v, v.sim.pos, v.sim.yaw);
            }
        }
        if (!free && v.mode == DriveMode::Fast && v.sim.speed > cfg.ramMinSpeed && carAt && ramCar) {
            // owner 14f: Fast mode rams through parked cars (pushed, damaged, maybe set burning); every ram costs the
            // Humvee hp by impact energy and some speed
            const uint32_t car = carAt(hit.x, hit.z);
            if (car != ~0u) {
                const float sp = v.sim.speed, dx = std::sin(v.sim.yaw), dz = std::cos(v.sim.yaw);
                if (ramCar(car, dx, dz, 0.8f * sp, cfg.carDamageBase + cfg.carDamagePerV2 * sp * sp, v.sim.pos)) {
                    const float dmg = cfg.ramDamageBase + cfg.ramDamagePerV2 * sp * sp;
                    v.lastRamCar = car; v.sinceRam = 0.f; ++v.rams; ++stats_.rams; stats_.ramDamage += dmg;
                    v.sim.setSpeed(sp * cfg.ramKeepSpeed);
                    v.sim.impulse(-0.6f, -0.08f * sp / 10.f, 0.f);   // the nose kicks down, then the body rocks back
                    if (ctx.events) { ctx.events->cues.push_back({AudioCueKind::VehicleRam, hit, std::min(1.2f, sp / 8.f)}); ctx.events->cues.push_back({AudioCueKind::ImpactMetal, hit, std::min(1.2f, sp / 8.f)}); ctx.events->fx.push_back({FxKind::Impact, SoldierId{}, hit, {dx, 0.3f, dz}}); }
                    NoiseEvent n; n.pos = hit; n.intensity = 1.2f; n.radius = 70.f; n.duration = 3.f;
                    noise_.push_back(n);
                    damage(ctx, v, dmg, "rammed too many cars");
                    free = footprintFree(ctx, v, v.sim.pos, v.sim.yaw);   // the rammed car no longer blocks (grace)
                }
            }
        }
        if (v.phase == VehiclePhase::Wreck) { v.cur.pos = v.pos; continue; }
        if (!free) {   // building, wall (or a parked car in Quiet mode / too slow to ram): stop
            if (carAt) { const uint32_t c = carAt(hit.x, hit.z); if (c != ~0u) v.blockCar = c; }   // 2c: the driver can clear it
            v.sim.pos.x = before.x; v.sim.pos.z = before.z; v.sim.yaw = yawBefore; v.sim.setSpeed(0.f);
            v.blockedFor += dt;
            if (!v.blocked) { v.blocked = true; ++stats_.blocked; }
            if (v.turnT > 0.f || v.backT > 0.f) { v.turnT = -2.f; v.backT = 0.f; v.blockedFor = 0.f; }   // R19 #10: tail blocked: the forward leg (2 s)
            else if (v.reverseT > 0.f) { v.reverseT = 0.f; v.blockedFor = 0.f; }   // blocked behind too: stop backing, re-plan below
            else if (v.driving && !v.path.empty() && dist2D(v.sim.pos, v.path.back()) < 8.f) {   // close enough: park here
                v.driving = false; v.path.clear(); ++stats_.arrived; v.blocked = false; v.blockedFor = 0.f;
                // B's soak: never park nose-against the obstacle (no forward step would be free): back off 0.4 m
                const V3 back{v.sim.pos.x - std::sin(v.sim.yaw) * 0.4f, v.sim.pos.y, v.sim.pos.z - std::cos(v.sim.yaw) * 0.4f};
                if (footprintFree(ctx, v, back, v.sim.yaw)) { v.sim.pos.x = back.x; v.sim.pos.z = back.z; }
            } else if (v.driving && !v.straight && v.reverses < 8 && v.blockedFor > 0.4f) {   // owner R18: never stuck: back out, re-plan
                if (v.reverses > 0 && dist2D(v.sim.pos, v.revFrom) < 0.3f) ++v.noProgress; else v.noProgress = 0;
                v.revFrom = v.sim.pos;
                if (v.noProgress >= 2) { v.squeezeT = 2.f; v.noProgress = 0; ++stats_.squeezes; }   // wedged: squeeze out
                v.reverseT = 1.2f + 0.25f * (float)v.reverses; ++v.reverses; v.blockedFor = 0.f; ++stats_.reverses;
                if (getenv("TTZ_VDBG")) SDL_Log("vehicles: reverse #%d at %.1f %.1f yaw %.2f (blocked at %.1f %.1f)", v.reverses, v.sim.pos.x, v.sim.pos.z, v.sim.yaw, hit.x, hit.z);
            }
            if (v.blockedFor > 2.5f && v.driving && v.straight) { v.driving = false; v.path.clear(); }   // TEST HOOK: just stops
            if (v.blockedFor > 2.5f && v.driving) {   // re-plan once, then give up
                v.blockedFor = 0.f;
                vnavLocal(ctx, v.sim.pos, 14.f);   // the street changed (a car / wall moved in): fresh cells around it, new route
                std::vector<V3> pth;
                if (planPath(ctx, v.sim.pos, v.goal, pth, v.mode == DriveMode::Fast, &v) && !pth.empty()) { v.path = pth; v.pathI = 0; }
                else if (v.reverses >= 8) { v.driving = false; ++stats_.gaveUp; SDL_Log("vehicles: GAVE UP %d at %.1f %.1f goal %.1f %.1f", v.id, v.sim.pos.x, v.sim.pos.z, v.goal.x, v.goal.z); notice("Humvee blocked", true, v.sim.pos); }
                if (getenv("TTZ_VDBG")) SDL_Log("vehicles: re-plan at %.1f %.1f -> %s (reverses %d)", v.sim.pos.x, v.sim.pos.z, v.driving ? "driving" : "gave up", v.reverses);
            }
        } else { v.blocked = false; v.blockedFor = 0.f; if (v.sim.speed > 1.f) v.blockCar = ~0u; }
        stats_.driven += dist2D(before, v.sim.pos);
        // soak: a stuck event = driving for 8 s without 0.5 m of progress (logged once per event)
        if (v.driving) {
            if (dist2D(v.sim.pos, v.stuckFrom) > 0.5f) { v.stuckFrom = v.sim.pos; v.stuckT = 0.f; }
            else if ((v.stuckT += dt) >= 8.f && v.stuckT - dt < 8.f) {
                ++stats_.stuckEvents;
                SDL_Log("vehicles: STUCK %d at %.1f %.1f yaw %.2f goal %.1f %.1f (reverses %d, squeeze %.1f)", v.id, v.sim.pos.x, v.sim.pos.z, v.sim.yaw, v.goal.x, v.goal.z, v.reverses, v.squeezeT);
            }
        } else { v.stuckT = 0.f; v.stuckFrom = v.sim.pos; }
        v.pos = v.sim.pos; v.yaw = v.sim.yaw;
        v.cur.pos = v.pos; v.cur.yaw = v.yaw; v.cur.heave = v.sim.heave; v.cur.pitch = v.sim.pitch; v.cur.roll = v.sim.roll;
        for (int w = 0; w < 4; ++w) { v.cur.wheelY[w] = v.sim.wheels[w].centerY - v.pos.y; v.cur.spin[w] = v.sim.wheels[w].spin; v.cur.steer[w] = v.sim.wheels[w].steer; }
        // engine noise for the horde (owner: Fast is loud, Quiet low)
        const bool moving = std::fabs(v.sim.speed) > 0.5f;
        v.noiseT -= dt;
        if (moving && v.noiseT <= 0.f) {
            v.noiseT = cfg.noiseInterval;
            NoiseEvent n; n.pos = v.pos; n.duration = cfg.noiseInterval * 2.f;
            n.intensity = v.mode == DriveMode::Fast ? cfg.noiseFast : cfg.noiseQuiet;
            n.radius = v.mode == DriveMode::Fast ? cfg.noiseFastRadius : cfg.noiseQuietRadius;
            noise_.push_back(n);
        }
        // owner R18 #2: Fast through a corpse pile: bodies and parts are pushed / tumbled out of the path (silent push
        // just ahead of the bumper where the gas readback sees corpses) with a squelch
        v.pileT += dt;
        if (fling && ctx.gas && v.mode == DriveMode::Fast && v.sim.speed > 3.f && v.pileT >= cfg.pileInterval) {
            // look ahead with the speed: at 12 m/s the pile is crossed in ~0.3 s and the gas readback is async (lags
            // under load): see it earlier and over more probes (release sweep: 1 of 2 runs saw no pile)
            const V3 front = toWorld(v, {0.f, 0.f, 0.5f * def.length + 0.6f + 0.2f * v.sim.speed});
            const int n = ctx.gas->corpsesNear(front, cfg.pileRadius + 0.15f * v.sim.speed);
            if (getenv("TTZ_VDBG")) SDL_Log("vehicles: pile probe t=%.2f at %.1f %.1f corpses %d (window %u, ready %d)", ctx.time, front.x, front.z, n, ctx.gas->stats().corpses, (int)ctx.gas->ready());
            if (n > 0) {
                v.pileT = 0.f; ++stats_.pilePushes;
                fling({front.x, v.pos.y + 0.1f, front.z}, cfg.pileRadius, cfg.pileStrength + 0.4f * v.sim.speed, 0.2f);
                v.sim.impulse(-0.15f, 0.f, (stats_.pilePushes & 1u) ? 0.015f : -0.015f);   // bodies under the wheels
                if (ctx.events) ctx.events->cues.push_back({AudioCueKind::VehicleRunOver, front, std::min(1.4f, 0.6f + 0.05f * (float)n)});
            }
        }
        // parked: a gameplay obstacle once it has stood still for a moment
        v.parkedFor = (moving || v.driving) ? 0.f : v.parkedFor + dt;   // never stamp itself while it still drives
        if (v.parkedFor > 0.6f && v.obstacle == ~0u && v.leaving.empty()) park(v, true);
        // [SOUND HOOK] doors and engine start / stop (cues on changes; the running engine loop: VehiclesGame.cpp)
        if (ctx.events) {
            for (size_t d = 0; d < 4; ++d)
                if (v.doorOpen[d] != v.doorWas[d]) ctx.events->cues.push_back({v.doorOpen[d] ? AudioCueKind::VehicleDoorOpen : AudioCueKind::VehicleDoorClose, doorWorld(v, (int)d), 1.f});
            if (v.crewWas == 0 && !v.crew.empty()) ctx.events->cues.push_back({AudioCueKind::VehicleStart, v.pos, 1.f});
            if (v.crewWas > 0 && v.crew.empty()) ctx.events->cues.push_back({AudioCueKind::VehicleStop, v.pos, 1.f});
        }
        v.doorWas = v.doorOpen; v.crewWas = v.crew.size();
    }
}

} // namespace ttz::game
