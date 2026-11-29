// GAME_DESIGN 14f vehicles (Humvee). See Vehicles.h.
#include "game/Vehicles.h"

#include "game/NavGrid.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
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

bool Vehicles::footprintFree(const GameContext& ctx, const GameVehicle& v, V3 p, float yaw) const {
    if (!ctx.nav || !ctx.nav->ready()) return true;
    const float c = std::cos(yaw), s = std::sin(yaw), hw = 0.5f * def.width - 0.15f, hl = 0.5f * def.length - 0.1f;
    const bool own = v.obstacle != ~0u || v.stampGhost > 0.f;
    const float sc = std::cos(v.stampYaw), ss = std::sin(v.stampYaw);
    for (float fx : {-hw, 0.f, hw}) for (float fz : {hl, hl * 0.4f, -hl * 0.4f, -hl}) {
        const float x = p.x + fx * c + fz * s, z = p.z - fx * s + fz * c;
        if (own) {   // inside our own (possibly not yet removed) parked stamp: that is the vehicle itself
            const float dx = x - v.stampPos.x, dz = z - v.stampPos.z, lx = dx * sc - dz * ss, lz = dx * ss + dz * sc;
            if (std::fabs(lx) < 0.5f * def.width + 0.3f && std::fabs(lz) < 0.5f * def.length + 0.3f) continue;
        }
        const bool walk = ctx.nav->walkable(x, z), obst = ctx.nav->onObstacle(x, z);
        const float sd = std::fabs(ctx.nav->surface(x, z) - p.y);
        if (!walk || sd > 0.6f) {
            static int logged = 0;
            if (logged++ < 6) SDL_Log("vehicles: footprint blocked at %.2f %.2f (local %.2f %.2f) walkable %d obstacle %d dy %.2f own %d", x, z, fx, fz, (int)walk, (int)obst, sd, (int)(v.obstacle != ~0u));
            return false;
        }
    }
    return true;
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

int Vehicles::airdrop(GameContext& ctx, V3 p, float yaw) {
    GameVehicle v;
    v.id = list_.empty() ? 1 : list_.back().id + 1;
    v.hp = cfg.hp;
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
    list_.push_back(v);
    ++stats_.dropped;
    if (ctx.events) { ctx.events->cues.push_back({AudioCueKind::PlaneFlyover, p, 1.f}); ctx.events->cues.push_back({AudioCueKind::ChuteDeploy, p, 1.f}); }
    return v.id;
}

void Vehicles::buildVNav(const GameContext& ctx) {
    const NavGrid& N = *ctx.nav;
    VNav& g = vnav_;
    g.cell = 1.f; g.ox = N.originX(); g.oz = N.originZ();
    g.w = (int)(N.width() * N.cell() / g.cell); g.h = (int)(N.height() * N.cell() / g.cell);
    g.free.assign((size_t)g.w * g.h, 0); g.near.assign((size_t)g.w * g.h, 0);
    const float R = 0.5f * def.width + 0.2f;   // clearance disc (half width + margin)
    static const float ring[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {0.707f, 0.707f}, {-0.707f, 0.707f}, {0.707f, -0.707f}, {-0.707f, -0.707f}};
    for (int j = 0; j < g.h; ++j) for (int i = 0; i < g.w; ++i) {
        const float x = g.ox + (i + 0.5f) * g.cell, z = g.oz + (j + 0.5f) * g.cell;
        if (!N.walkable(x, z) || N.onRoof(x, z)) continue;
        const float y = N.surface(x, z);
        bool ok = true;
        for (const auto& r : ring) for (float k : {0.55f, 1.f}) {
            const float sx = x + r[0] * R * k, sz = z + r[1] * R * k;
            if (!N.walkable(sx, sz) || std::fabs(N.surface(sx, sz) - y) > 0.35f) { ok = false; break; }
        }
        if (!ok) continue;
        g.free[(size_t)j * g.w + i] = 1;
        int nearCnt = 0;   // obstacles within ~2.6 m: a cost (keep to the middle of the road)
        for (const auto& r : ring) { const float sx = x + r[0] * 2.6f, sz = z + r[1] * 2.6f; if (!N.walkable(sx, sz) || std::fabs(N.surface(sx, sz) - y) > 0.35f) ++nearCnt; }
        g.near[(size_t)j * g.w + i] = (uint8_t)nearCnt;
    }
    g.builtAt = ctx.time;
}

bool Vehicles::planPath(const GameContext& ctx, V3 from, V3 to, std::vector<V3>& out) {
    out.clear();
    if (!ctx.nav || !ctx.nav->ready()) { out = {to}; return true; }
    if (vnav_.builtAt < ctx.time - 3.0 || vnav_.w == 0) buildVNav(ctx);
    VNav& g = vnav_;
    auto idx = [&](float x, float z, int& i, int& j) { i = (int)std::floor((x - g.ox) / g.cell); j = (int)std::floor((z - g.oz) / g.cell); return i >= 0 && j >= 0 && i < g.w && j < g.h; };
    auto snap = [&](V3 p, int& si, int& sj) {   // nearest free cell (spiral, 6 m)
        int i, j; if (!idx(p.x, p.z, i, j)) return false;
        for (int r = 0; r <= 6; ++r) for (int dj = -r; dj <= r; ++dj) for (int di = -r; di <= r; ++di) {
            if (std::max(std::abs(di), std::abs(dj)) != r) continue;
            const int a = i + di, b = j + dj;
            if (a >= 0 && b >= 0 && a < g.w && b < g.h && g.free[(size_t)b * g.w + a]) { si = a; sj = b; return true; }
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
            if (!g.free[(size_t)nb]) continue;
            if (d[0] && d[1] && (!g.free[(size_t)cj * g.w + a] || !g.free[(size_t)b * g.w + ci])) continue;   // no corner cutting
            const float step = (d[0] && d[1] ? 1.4142f : 1.f) * (1.f + 0.6f * (float)g.near[(size_t)nb]);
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
        for (int k = 0; k <= steps; ++k) { int i, j; const float t = (float)k / steps; if (!idx(A.x + (Bp.x - A.x) * t, A.z + (Bp.z - A.z) * t, i, j) || !g.free[(size_t)j * g.w + i]) return false; }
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
    int room = cfg.capacity - (int)v->crew.size() - (int)v->boarding.size(), sent = 0;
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
    int k = 0;
    for (const SoldierId& s : out) {
        int door = k % 4;
        for (int t = 0; t < 4 && (def.doors[(size_t)door].jammed || def.doors[(size_t)door].missing); ++t) door = (door + 1) % 4;
        v->leaving.push_back({s, door, -0.35f * (float)(k / 4) - 0.12f * (float)(k % 4)});
        ++k;
    }
    v->crew = stay;
    msg = stay.empty() ? "Unloading" : "Unloading " + std::to_string(out.size());
    return true;
}

bool Vehicles::drive(GameContext& ctx, int id, V3 goal) {
    GameVehicle* v = get(id);
    if (!v || v->phase != VehiclePhase::Ready) return false;
    if (v->crew.empty()) { notice("The Humvee needs a driver", true, v->pos); return false; }
    std::vector<V3> path;
    if (!planPath(ctx, v->pos, goal, path) || path.empty()) { notice("No route for the Humvee", true, goal); return false; }
    v->path = path;
    v->goal = path.back(); v->pathI = 0; v->driving = true; v->blocked = false; v->blockedFor = 0.f;
    for (size_t d = 0; d < 4; ++d) if (v->doorOpen[d]) { v->doorOpen[d] = false; v->doorSince[d] = 0.f; }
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

void Vehicles::tick(GameContext& ctx) {
    const float dt = ctx.dt;
    SoldierPool* P = ctx.soldiers;
    for (GameVehicle& v : list_) {
        for (float& d : v.doorSince) d += dt;
        v.stampGhost = std::max(0.f, v.stampGhost - dt);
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
            continue;
        }
        if (v.phase == VehiclePhase::Wreck) continue;
        // ---- boarding: at the door -> open it -> climb in (staggered per door)
        if (P) {
            for (size_t k = 0; k < v.boarding.size();) {
                GameVehicle::Boarder& b = v.boarding[k];
                const uint32_t i = b.s.index;
                const V3 door = doorWorld(v, b.door);
                if (b.atDoor < 0.f && dist2D(P->pos[i], door) < cfg.boardReach) {
                    b.atDoor = 0.f; P->vel[i] = {}; P->setState(i, SoldierState::Idle);
                    if (!v.doorOpen[(size_t)b.door]) { v.doorOpen[(size_t)b.door] = true; v.doorSince[(size_t)b.door] = 0.f; if (ctx.events) ctx.events->cues.push_back({AudioCueKind::Radio, door, 0.f}); }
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
        } else if (!v.driving) in.brake = 1.f;
        const V3 before = v.sim.pos;
        const float yawBefore = v.sim.yaw;
        v.sim.step(dt, in, v.mode, ground);
        if (!footprintFree(ctx, v, v.sim.pos, v.sim.yaw)) {   // building, wall or a parked car in the way: stop
            v.sim.pos.x = before.x; v.sim.pos.z = before.z; v.sim.yaw = yawBefore; v.sim.setSpeed(0.f);
            v.blockedFor += dt;
            if (!v.blocked) { v.blocked = true; ++stats_.blocked; }
            if (v.driving && !v.path.empty() && dist2D(v.sim.pos, v.path.back()) < 8.f) {   // close enough: park here
                v.driving = false; v.path.clear(); ++stats_.arrived; v.blocked = false; v.blockedFor = 0.f;
            }
            if (v.blockedFor > 2.5f && v.driving) {   // re-plan once, then give up
                v.blockedFor = 0.f;
                vnav_.builtAt = -1e9;   // the street changed (a car / wall moved in): fresh grid, new route
                std::vector<V3> pth;
                if (planPath(ctx, v.sim.pos, v.goal, pth) && !pth.empty()) { v.path = pth; v.pathI = 0; } else v.driving = false;
                notice("Humvee blocked", true, v.sim.pos);
            }
        } else { v.blocked = false; v.blockedFor = 0.f; }
        stats_.driven += dist2D(before, v.sim.pos);
        v.pos = v.sim.pos; v.yaw = v.sim.yaw;
        // engine noise for the horde (owner: Fast is loud, Quiet low)
        const bool moving = v.sim.speed > 0.5f;
        v.noiseT -= dt;
        if (moving && v.noiseT <= 0.f) {
            v.noiseT = cfg.noiseInterval;
            NoiseEvent n; n.pos = v.pos; n.duration = cfg.noiseInterval * 2.f;
            n.intensity = v.mode == DriveMode::Fast ? cfg.noiseFast : cfg.noiseQuiet;
            n.radius = v.mode == DriveMode::Fast ? cfg.noiseFastRadius : cfg.noiseQuietRadius;
            noise_.push_back(n);
        }
        // parked: a gameplay obstacle once it has stood still for a moment
        v.parkedFor = moving ? 0.f : v.parkedFor + dt;
        if (v.parkedFor > 0.6f && v.obstacle == ~0u && v.leaving.empty()) park(v, true);
    }
}

} // namespace ttz::game
