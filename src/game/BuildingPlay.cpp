// B3a building gameplay: capture, roles, garrison posts, hospital, barricades. See BuildingPlay.h.
#include "game/BuildingPlay.h"
#include "core/DevEnv.h"

#include "game/Config.h"
#include "game/Economy.h"
#include "game/HordeInterface.h"
#include "game/NavGrid.h"
#include "game/SoldierAnim.h"
#include "game/Soldiers.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>

namespace ttz::game {

namespace {
float d2D(V3 a, V3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }
float wrapA(float a) { while (a > 3.14159265f) a -= 6.2831853f; while (a < -3.14159265f) a += 6.2831853f; return a; }
bool deploying(SoldierState s) { return s == SoldierState::Descending || s == SoldierState::Landing || s == SoldierState::Recovering; }
// A fort piece's ground box (the stamped footprint): centre, half extents, cos / sin of the yaw. Local (lx, lz) is at
// world (cx + lx c + lz s, cz - lx s + lz c).
struct FBox { float cx, cz, hx, hz, c, s; };
FBox fortBox(const Building::FortPiece& p) {
    const float c = std::cos(p.yaw), s = std::sin(p.yaw), oz = p.kind == 1 ? 0.25f * p.scale : p.kind == 4 ? 0.05f * p.scale : p.kind == 6 ? 0.025f : p.kind >= 7 ? 0.31f : 0.f;   // 7 / 8 sandbag segment: back face at z = 0   // slit: back face at z = 0; reinforced wall: z -0.6..0.7; container
    const float ox = p.kind == 6 ? -0.425f : 0.f;   // container_supply: x -4..3.15
    return FBox{p.pos.x + s * oz + c * ox, p.pos.z + c * oz - s * ox, p.hx, p.hz, c, s};
}
bool inFBox(const FBox& b, float x, float z, float m) {
    const float dx = x - b.cx, dz = z - b.cz;
    return std::fabs(dx * b.c - dz * b.s) < b.hx + m && std::fabs(dx * b.s + dz * b.c) < b.hz + m;
}
constexpr uint32_t kToStamp = ~1u;   // FortPiece::obstacle of a planned piece, stamped once the placement is final
constexpr float kFortWait = 4.f;     // s a placement waits for soldiers to step out of its footprint
bool postedIn(uint8_t post) { return post == POST_FIRING || post == POST_INSIDE || post == POST_ENTERING; }
} // namespace

V3 BuildingPlay::doorExit(const Building& B, int k) {
    if (k < 0 || k >= (int)B.openings.size()) return B.centre();
    const Opening& o = B.openings[(size_t)k];
    return {o.pos.x + o.nx * 1.6f, o.pos.y, o.pos.z + o.nz * 1.6f};
}

bool BuildingPlay::posted(uint32_t i) const { (void)i; return false; }

int BuildingPlay::firingSlotOf(const Building& B, uint32_t i, const SoldierPool& P) const {
    const SoldierId id = P.idOf(i);
    for (size_t k = 0; k < B.firing.size(); ++k) if (B.firing[k].occupant == id) return (int)k;
    return -1;
}

void BuildingPlay::walkTo(GameContext& ctx, uint32_t i, V3 goal) {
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
    P.phase[i] |= PH_RETURNING;   // not a player order: threats interrupt it, the leash keeps him at the door after
}

// ---------------------------------------------------------------------------------------------------------------------
bool BuildingPlay::setRole(GameContext& ctx, BuildingId id, BuildingRole role, std::string& msg) {
    Building* B = reg_.get(id);
    if (!B) { msg = "Select a building first"; return false; }
    if (!B->supported) { msg = "This building can't be used"; return false; }
    if (B->capture != CaptureState::Captured) { msg = "Capture it first: move a squad next to it"; return false; }
    if (B->role == role) { msg = std::string("Already a ") + (role == BuildingRole::Garrison ? "garrison" : "hospital"); return false; }
    const BuildingConfig& bc = ctx.cfg->buildings;
    const int price = role == BuildingRole::Garrison ? bc.garrisonPrice : role == BuildingRole::Hospital ? bc.hospitalPrice : 0;
    if (price > 0 && (!ctx.economy || !ctx.economy->spend(price, role == BuildingRole::Garrison ? "garrison" : "hospital", ctx.time))) { msg = "Not enough funding"; return false; }
    // leaving the old role: garrison soldiers step out, patients are discharged where they stand (healed so far)
    SoldierPool& P = *ctx.soldiers;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
        if (P.used[i] && P.building[i] == id.v && P.post[i] != POST_NONE) release(ctx, i);
    B->role = role;
    if (ammo_.size() <= id.v) ammo_.resize(id.v + 1, 0);
    ammo_[id.v] = role == BuildingRole::Garrison ? bc.garrisonAmmo : 0;
    B->capacity = squadCapacity(bc, *B);   // R18 #14: squads, not soldiers
    char t[128];
    std::snprintf(t, sizeof(t), "%s ready · room for %d squads", roleName(role), B->capacity);
    msg = t;
    return true;
}

bool BuildingPlay::garrison(GameContext& ctx, SquadId sqId, BuildingId id, std::string& msg) {
    Building* B = reg_.get(id);
    Squad* sq = ctx.squads ? ctx.squads->get(sqId) : nullptr;
    if (!B || !sq) { msg = "Select a squad first"; return false; }
    if (B->role != BuildingRole::Garrison) { msg = "Not a garrison"; return false; }
    SoldierPool& P = *ctx.soldiers;
    // R18 #14: capacity per squad. The whole squad goes in (never split): soldiers beyond the free firing positions wait
    // inside and take a position when one frees up. A squad that does not fit is refused with the reason.
    bool already = false;
    for (const SoldierId& m : sq->members)
        if (P.valid(m) && P.alive(m.index) && P.post[m.index] != POST_NONE && P.building[m.index] == id.v) already = true;
    const int cap = squadCapacity(ctx.cfg->buildings, *B), have = squadsIn(ctx, id);
    if (!already && have >= cap) {
        char t[96];
        std::snprintf(t, sizeof(t), "Garrison full: %d/%d squads", have, cap);
        msg = t;
        return false;
    }
    int assigned = 0;
    for (const SoldierId& m : sq->members) {
        if (!P.valid(m) || !P.alive(m.index) || deploying(P.state[m.index])) continue;
        const uint32_t i = m.index;
        if (P.post[i] != POST_NONE) continue;
        const int slot = pickSlot(ctx, *B);   // windows facing the threats first, spread over the facades
        if (slot >= 0) B->firing[(size_t)slot].occupant = m;   // else: waits inside (reserve)
        B->garrison.push_back(m);
        if (orderSerial_.size() < P.capacity()) { orderSerial_.resize(P.capacity(), 0); enterT_.resize(P.capacity(), 0.f); enterFrom_.resize(P.capacity()); hospitalTrip_.resize(P.capacity(), 0); }
        orderSerial_[i] = sq->order.serial;
        hospitalTrip_[i] = 0;
        P.post[i] = POST_APPROACH;
        P.building[i] = id.v;
        const int door = reg_.nearestEntrance(id, P.pos[i].x, P.pos[i].z);
        V3 g = doorExit(*B, door);
        const float side = (float)((assigned % 3) - 1) * 0.9f;   // queue beside the door, not on top of each other
        g.x += B->e1x * side; g.z += B->e1z * side;
        walkTo(ctx, i, g);
        ++assigned;
    }
    if (!assigned) { msg = already ? "This squad is already inside" : "Nobody in this squad can go in"; return false; }
    char t[96];
    std::snprintf(t, sizeof(t), "Squad moving in · %d soldiers · %d/%d squads", assigned, have + (already ? 0 : 1), cap);
    msg = t;
    return true;
}

int BuildingPlay::squadCapacity(const BuildingConfig& bc, const Building& B) {
    const float area = B.w * B.d * (float)std::max(1, (int)B.floors);
    const size_t k = area < bc.squadCapacityArea[0] ? 0 : area < bc.squadCapacityArea[1] ? 1 : 2;
    return std::max(1, bc.squadCapacity[k]);
}

int BuildingPlay::squadsIn(const GameContext& ctx, BuildingId id) const {
    if (!ctx.soldiers) return 0;
    const SoldierPool& P = *ctx.soldiers;
    SquadId seen[16];
    int n = 0;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i) || P.post[i] == POST_NONE || P.building[i] != id.v) continue;
        bool dup = false;
        for (int k = 0; k < std::min(n, 16) && !dup; ++k) dup = seen[k] == P.squad[i];
        if (dup) continue;
        if (n < 16) seen[n] = P.squad[i];
        ++n;
    }
    return n;
}

// Free firing position for the next soldier (GAME_DESIGN 14e: more soldiers open more windows, spread across the facades
// facing threats): list priority (front windows, a few roof posts, upper floors, side windows), minus a bonus for facades
// with zombies in front of them (coarse field, 60 m), minus a bonus for being far from the posts already taken.
int BuildingPlay::pickSlot(const GameContext& ctx, const Building& B) const {
    float threat[4] = {0, 0, 0, 0}, tot = 0;
    const V3 c = B.centre();
    const float sx[4] = {-B.e2x, B.e1x, B.e2x, -B.e1x}, sz[4] = {-B.e2z, B.e1z, B.e2z, -B.e1z};
    if (ctx.horde) {
        const ZombieField& f = ctx.horde->field();
        for (size_t t = 0; t < f.tiles.size() && f.tileSize > 0.f; ++t) {
            const ZombieFieldTile& T = f.tiles[t];
            for (uint32_t k = 0; k < T.samples; ++k) {
                const float dx = T.pos[k].x - c.x, dz = T.pos[k].z - c.z, d = std::sqrt(dx * dx + dz * dz);
                if (d > 60.f || d < 1e-3f) continue;
                int best = 0;
                for (int s = 1; s < 4; ++s) if (dx * sx[s] + dz * sz[s] > dx * sx[best] + dz * sz[best]) best = s;
                threat[best] += 1.f; tot += 1.f;
            }
        }
    }
    int slot = -1;
    float bestScore = 1e30f;
    for (size_t k = 0; k < B.firing.size(); ++k) {
        const FiringPosition& f = B.firing[k];
        if (f.occupant.valid()) continue;
        int side = 0;
        const float ox = std::sin(f.yaw), oz = std::cos(f.yaw);
        for (int s = 1; s < 4; ++s) if (ox * sx[s] + oz * sz[s] > ox * sx[side] + oz * sz[side]) side = s;
        float near = 1e9f;
        for (const FiringPosition& o : B.firing)
            if (o.occupant.valid()) near = std::min(near, d2D(o.pos, f.pos) + std::fabs(o.pos.y - f.pos.y));
        float score = (float)k;
        if (tot > 0.f) score -= 8.f * threat[side] / tot;
        if (near < 1e8f) score -= std::min(near, 12.f) * 0.25f;
        if (score < bestScore) { bestScore = score; slot = (int)k; }
    }
    return slot;
}

bool BuildingPlay::barricade(GameContext& ctx, BuildingId id, int opening, BarricadeType t, std::string& msg) {
    Building* B = reg_.get(id);
    if (!B) { msg = "Select a building first"; return false; }
    if (B->capture != CaptureState::Captured) { msg = "Capture it first"; return false; }
    if (t == BarricadeType::None || t >= BarricadeType::Count) { msg = "Can't build that here"; return false; }
    const BuildingConfig& bc = ctx.cfg->buildings;
    std::vector<int> ops;
    for (size_t k = 0; k < B->openings.size(); ++k)
        if ((opening < 0 && B->openings[k].type == OpeningType::Door) || (int)k == opening) ops.push_back((int)k);
    if (ops.empty()) { msg = "No door to barricade"; return false; }
    const int price = bc.barricadePrice[(size_t)t - 1] * (int)ops.size();
    if (!ctx.economy || !ctx.economy->spend(price, "barricade", ctx.time)) { msg = "Not enough funding"; return false; }
    for (int k : ops) reg_.setBarricade(id, (uint16_t)k, t, bc.barricadeHealth[(size_t)t - 1]);
    stats_.barricades += (uint32_t)ops.size();
    char s[96];
    std::snprintf(s, sizeof(s), "Doors barricaded · %s", barricadeName(t));
    msg = s;
    return true;
}

bool BuildingPlay::barricadeWindows(GameContext& ctx, BuildingId id, BarricadeType t, std::string& msg) {
    Building* B = reg_.get(id);
    if (!B) { msg = "Select a building first"; return false; }
    if (B->capture != CaptureState::Captured) { msg = "Capture it first"; return false; }
    if (t == BarricadeType::None || t >= BarricadeType::Count) { msg = "Can't build that here"; return false; }
    // the closed windows of the ground and first floor (Building::covers), never the windows soldiers fire from
    if (B->covers.empty()) { msg = "No windows to cover"; return false; }
    if (B->coverType == t) { msg = "Windows already covered"; return false; }
    const BuildingConfig& bc = ctx.cfg->buildings;
    const int n = (int)B->covers.size();
    const int price = bc.windowCoverPrice[(size_t)t - 1];   // per building, not per panel (UNAPPROVED)
    if (!ctx.economy || !ctx.economy->spend(price, "barricade", ctx.time)) { msg = "Not enough funding"; return false; }
    B->coverType = t;
    stats_.barricades += (uint32_t)n;
    char s[96];
    std::snprintf(s, sizeof(s), "%d windows barricaded · %s", n, barricadeName(t));
    msg = s;
    return true;
}

namespace {
BarricadeType levelDoor(int L) { return L <= 1 ? BarricadeType::Planks : L == 2 ? BarricadeType::Plate : BarricadeType::Sandbags; }
BarricadeType levelCover(int L) { return L <= 1 ? BarricadeType::Planks : BarricadeType::Plate; }
} // namespace

int BuildingPlay::fortifyPrice(const BuildingConfig& bc, const Building& B) {
    const int L = B.defence + 1;
    if (L > 3) return 0;
    int doors = 0, roof = 0;
    for (const Opening& o : B.openings) doors += o.type == OpeningType::Door ? 1 : 0;
    for (const FiringPosition& f : B.firing) roof += f.kind == FiringKind::RoofEdge && !f.nest ? 1 : 0;
    int p = doors * bc.barricadePrice[(size_t)levelDoor(L) - 1];
    if (B.coverType != levelCover(L) || L == 3) p += B.covers.empty() ? 0 : bc.windowCoverPrice[(size_t)levelCover(L) - 1];
    if (L == 2) p += doors * bc.barricadePrice[(size_t)BarricadeType::Sandbags - 1];   // sandbag walls at the entrances
    if (L == 3) p += roof * bc.nestPrice + doors * bc.barricadePrice[(size_t)BarricadeType::Sandbags - 1];
    return p;
}

// Fortification pieces for the building's defence level (owner round 17 doctrine, see the layout comment below). The
// whole position is re-planned at every level (the previous level comes down when the new one is stamped). Each
// piece is kept only where its footprint is clear: flat baked ground at its base height, outside every building, no
// parked vehicle / street furniture / other piece within 0.15-0.3 m, not in the kept entrance's corridor. Accepted
// pieces are stamped as obstacles.
void BuildingPlay::placeFortPieces(GameContext& ctx, Building& B) {
    if (B.fortLevel >= B.defence) return;
    const uint32_t bid = (uint32_t)(&B - reg_.all().data());
    auto fw = std::find_if(fortWait_.begin(), fortWait_.end(), [&](const FortWait& f) { return f.b == bid; });
    if (fw != fortWait_.end() && ctx.time < fw->next) return;   // retries throttled (perf): every 0.25 s
    auto defer = [&]() -> FortWait& {
        if (fw == fortWait_.end()) { fortWait_.push_back({}); fw = fortWait_.end() - 1; fw->b = bid; }
        fw->next = (float)ctx.time + 0.25f;
        return *fw;
    };
    if (resident) {   // the baked height grid must be streamed around the lot (+8 m), else defer (pending; tick retries)
        float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
        for (int k = 0; k < 4; ++k) {
            const V3 p = B.toWorld((k & 1) ? B.w + 16.f : -16.f, (k & 2) ? B.d + 16.f : -16.f, B.y0);   // outer line + passages
            x0 = std::min(x0, p.x); z0 = std::min(z0, p.z); x1 = std::max(x1, p.x); z1 = std::max(z1, p.z);
        }
        if (!resident(x0, z0, x1, z1)) { defer(); return; }
    }
    // re-planned as a whole: planned into an empty list, the previous level stays up until the new one is stamped
    std::vector<Building::FortPiece> old;
    old.swap(B.fortPieces);
    using Box = FBox;
    auto boxOf = [](const Building::FortPiece& p) { return fortBox(p); };
    auto ground = [&](float x, float z, float def) { return ctx.nav && ctx.nav->ready() ? ctx.nav->surface(x, z) : def; };
    std::vector<std::array<float, 5>> props;
    if (propBoxes) {
        float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
        for (int k = 0; k < 4; ++k) {
            const V3 p = B.toWorld((k & 1) ? B.w + 16.f : -16.f, (k & 2) ? B.d + 16.f : -16.f, B.y0);   // perimeter 7.5 m + 4 m pieces: street props incl. trees (crown boxes)
            x0 = std::min(x0, p.x); z0 = std::min(z0, p.z); x1 = std::max(x1, p.x); z1 = std::max(z1, p.z);
        }
        propBoxes(x0, z0, x1, z1, props);
    }
    std::vector<std::array<float, 5>> cars;   // parked cars around the lot (carBoxes), same test as CityVehicles::parkedAt
    const bool carCache = (bool)carBoxes && !TTZ_DEV_ENV("TTZ_FORT_REF");
    if (carCache) {
        float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
        for (int k = 0; k < 4; ++k) {
            const V3 p = B.toWorld((k & 1) ? B.w + 20.f : -20.f, (k & 2) ? B.d + 20.f : -20.f, B.y0);
            x0 = std::min(x0, p.x); z0 = std::min(z0, p.z); x1 = std::max(x1, p.x); z1 = std::max(z1, p.z);
        }
        carBoxes(x0, z0, x1, z1, cars);
    }
    auto carAt = [&](float x, float z, float r) {
        if (!carCache) return carNear && carNear(x, z, r);
        for (const auto& cb : cars) {
            const float c = std::cos(cb[4]), s = std::sin(cb[4]), dx = x - cb[0], dz = z - cb[1];
            const float u = std::fabs(dx * c - dz * s) - cb[2], w = std::fabs(dx * s + dz * c) - cb[3];
            const float d = std::hypot(std::max(0.f, u), std::max(0.f, w));
            if (d < r || (d == 0.f && r == 0.f)) return true;
        }
        return false;
    };
    std::vector<const Building*> nearB;
    const V3 bc0 = B.centre();
    for (uint32_t k = 0; k < (uint32_t)reg_.size(); ++k) {
        const Building* o = reg_.get(BuildingId{k});
        if (!o || o == &B) continue;
        const V3 oc = o->centre();
        const float r = 0.5f * (std::hypot(B.w, B.d) + std::hypot(o->w, o->d)) + 8.f;
        if ((oc.x - bc0.x) * (oc.x - bc0.x) + (oc.z - bc0.z) * (oc.z - bc0.z) < r * r) nearB.push_back(o);
    }
    bool wallMode = false, heavyMode = false, noDoorway = false;   // heavy: reinforced walls (kerbs allowed); noDoorway: the chicane   // sandbag wall runs (owner round 16): see clear()
    int why[7] = {0, 0, 0, 0, 0, 0, 0};   // rejections: nav, building, doorway, furniture, piece, car, baked top (TTZ_FORT_DEBUG)
    auto clear = [&](const Building::FortPiece& p) {
        const Box b = boxOf(p);
        for (int i = -1; i <= 1; ++i)
            for (int j = -1; j <= 1; ++j) {
                const float lx = (float)i * (b.hx + 0.15f), lz = (float)j * (b.hz + 0.15f);
                const float x = b.cx + lx * b.c + lz * b.s, z = b.cz - lx * b.s + lz * b.c;
                if (wallMode && bakedTop) {   // wall pieces: the NavGrid's soldier clearance band hugs facades and parked cars;
                    // plain ground at the base height instead (cars: carNear, buildings / furniture / kerbs: the tests below)
                    if (std::fabs(bakedTop(x, z) - p.pos.y) > 0.35f) { ++why[0]; return false; }
                } else if (ctx.nav && ctx.nav->ready() && (!ctx.nav->walkable(x, z) || std::fabs(ctx.nav->surface(x, z) - p.pos.y) > 0.35f)) { ++why[0]; return false; }
                if (B.contains(x, z)) { ++why[1]; return false; }
                for (const Building* o : nearB) if (o->contains(x, z)) { ++why[1]; return false; }
                for (size_t oi = 0; oi < B.openings.size(); ++oi) {   // the kept entrance's corridor: 1.8 m out, door width + 0.3 m
                    const Opening& o = B.openings[oi];
                    if (o.type != OpeningType::Door || noDoorway || (int)oi != keptDoor(B)) continue;
                    const float dx = x - o.pos.x, dz = z - o.pos.z, out = dx * o.nx + dz * o.nz;
                    if (out > -0.5f && out < 1.8f && std::fabs(dx * o.nz - dz * o.nx) < 0.5f * o.width + 0.3f) { ++why[2]; return false; }
                }
            }
        auto sepBox = [&](const Box& o) {   // separated by >= 0.15 m (separating axes)
            const float ax[4][2] = {{b.c, -b.s}, {b.s, b.c}, {o.c, -o.s}, {o.s, o.c}};
            for (const auto& a : ax) {
                auto rad = [&](const Box& k) { return k.hx * std::fabs(a[0] * k.c - a[1] * k.s) + k.hz * std::fabs(a[0] * k.s + a[1] * k.c); };
                if (std::fabs((o.cx - b.cx) * a[0] + (o.cz - b.cz) * a[1]) > rad(b) + rad(o) + 0.15f) return true;
            }
            return false;
        };
        for (const auto& pb : props)   // street furniture (lamps, signal poles, bins, boxes) from the baked prop list
            if (!sepBox(Box{pb[0], pb[1], pb[2], pb[3], std::cos(pb[4]), std::sin(pb[4])})) { ++why[3]; return false; }
        for (const Building::FortPiece& q : B.fortPieces) {   // >= 0.15 m from every placed piece (separating axes); sandbag
            const Box o = boxOf(q);                              // segments of one wall may touch (>= 5 mm, no overlap)
            const float gapMin = p.kind >= 7 && q.kind >= 7 ? 0.005f : 0.15f;
            const float ax[4][2] = {{b.c, -b.s}, {b.s, b.c}, {o.c, -o.s}, {o.s, o.c}};
            bool sep = false;
            for (const auto& a : ax) {
                auto rad = [&](const Box& k) { return k.hx * std::fabs(a[0] * k.c - a[1] * k.s) + k.hz * std::fabs(a[0] * k.s + a[1] * k.c); };
                if (std::fabs((o.cx - b.cx) * a[0] + (o.cz - b.cz) * a[1]) > rad(b) + rad(o) + gapMin) { sep = true; break; }
            }
            if (!sep) { ++why[4]; return false; }
        }
        if (carAt(b.cx, b.cz, std::max(b.hx, b.hz) + 0.3f)) { ++why[5]; return false; }
        // baked street props, garden walls, bins, curbs (HGT0 'top' = prop / wall tops): the footprint + 0.15 m must
        // stay within 0.12 m of the base height, sampled every 0.25 m (the grid is 0.5 m)
        if (bakedTop) {
            const float base = bakedTop(b.cx, b.cz);
            const int nu = (int)std::ceil((b.hx + 0.15f) / 0.25f), nv = (int)std::ceil((b.hz + 0.15f) / 0.25f);
            for (int i = -nu; i <= nu; ++i)
                for (int j = -nv; j <= nv; ++j) {
                    const float lx = std::clamp((float)i * 0.25f, -(b.hx + 0.15f), b.hx + 0.15f), lz = std::clamp((float)j * 0.25f, -(b.hz + 0.15f), b.hz + 0.15f);
                    if (std::fabs(bakedTop(b.cx + lx * b.c + lz * b.s, b.cz - lx * b.s + lz * b.c) - base) > (heavyMode ? 0.25f : 0.12f)) { ++why[6]; return false; }
                }
        }
        return true;
    };
    // ---- owner round 17: the position laid out the way a squad digs in, re-planned as a whole for each level.
    // Hand-laid sandbag walls (runtime voxel segments fort_bags_*, 0.3 m steps, 0.6 m deep at the base, battered enemy
    // face; kind 7 chest high 1.2 m, kind 8 1.5 m with a firing slit), never stretched: a run ends flush against a car,
    // pole, tree or neighbour (the remainder < 0.3 m is left open).
    //   L1  one kept entrance: a 1.5 m blast wall 2.5 m in front of the door, closed back to the facade on one end (the
    //       way in is round the open end, along the facade); every other door sandbagged with crates piled in its mouth;
    //       corner fighting positions (1.5 m, firing slits) wrapped round both corners of the entrance frontage, each
    //       seeing down two streets (overlapping arcs with the window posts above).
    //   L2  the inner line: a chest-high wall 0.8 m out along every street frontage, corner position to corner position,
    //       open only behind the blast wall (the entrance becomes a chicane), corner positions on every street corner,
    //       side passages to the neighbours walled up to the neighbour's wall, ammo crates in the corner positions.
    //   L3  the outer line at the kerb (on the road edge where the pavement is too narrow), parked cars in it left where
    //       they stand as part of the barrier, wrapped round street corners, one gate offset from the blast wall's open
    //       end (zig-zag approach); a work light on the blast wall. Fallback: outer line -> inner line -> sealed building.
    const float ax[4][2] = {{-B.e2x, -B.e2z}, {B.e1x, B.e1z}, {B.e2x, B.e2z}, {-B.e1x, -B.e1z}};   // outward normals
    const float tg[4][2] = {{B.e1x, B.e1z}, {B.e2x, B.e2z}, {-B.e1x, -B.e1z}, {-B.e2x, -B.e2z}};   // along each side (+s)
    auto sideOfN = [&](float nx, float nz) {
        int best = 0; float bd = -2.f;
        for (int k = 0; k < 4; ++k) { const float dd = nx * ax[k][0] + nz * ax[k][1]; if (dd > bd) { bd = dd; best = k; } }
        return best;
    };
    auto sideLen = [&](int k) { return (k & 1) ? B.d : B.w; };
    // world point of side k at s along it, `off` m out of the facade
    auto at = [&](int k, float s, float off) {
        float u, v;
        if (k == 0) { u = s; v = -off; } else if (k == 2) { u = B.w - s; v = B.d + off; }
        else if (k == 1) { u = B.w + off; v = s; } else { u = -off; v = B.d - s; }
        return B.toWorld(u, v, B.y0);
    };
    auto sAlongK = [&](int k, float x, float z) {
        float u, v;
        B.toLocal(x, z, u, v);
        return k == 0 ? u : k == 2 ? B.w - u : k == 1 ? v : B.d - v;
    };
    auto inNeighbour = [&](float x, float z) { for (const Building* o : nearB) if (o->contains(x, z)) return true; return false; };
    const int kd = keptDoor(B);
    int keptK = -1;
    float keptS = 0.f, keptHW = 0.6f;
    if (kd >= 0) {
        const Opening& o = B.openings[(size_t)kd];
        keptK = sideOfN(o.nx, o.nz);
        keptS = sAlongK(keptK, o.pos.x, o.pos.z);
        keptHW = 0.5f * std::max(o.width, 1.2f);
    }
    // survey: a side is open (a street frontage) when the ground 0.5-12 m in front of it is mostly free of neighbours
    // (a narrower gap is a side passage: walled up across its mouth instead of lined); its kerb is the
    // median first drop (>= 8 cm) of the baked ground going out from the facade (none on lawns / plazas)
    struct Side { bool open = false; float kerb = -1.f; };
    Side sd[4];
    for (int k = 0; k < 4; ++k) {
        int n = 0, nOpen = 0;
        std::vector<float> kerbs;
        for (float s = 0.5f; s < sideLen(k) - 0.25f; s += 1.f) {
            ++n;
            bool blocked = false;   // a neighbour within 12 m: a side passage / light well, not a frontage
            for (float o = 0.5f; o <= 12.01f && !blocked; o += 0.5f) { const V3 p = at(k, s, o); blocked = inNeighbour(p.x, p.z); }
            nOpen += blocked ? 0 : 1;
            if (!bakedTop || blocked) continue;
            const V3 p0 = at(k, s, 0.4f);
            const float base = bakedTop(p0.x, p0.z);
            for (float o = 0.6f; o <= 12.f; o += 0.2f) {
                const V3 p = at(k, s, o);
                const float h = bakedTop(p.x, p.z);
                if (inNeighbour(p.x, p.z) || h > base + 0.4f) break;
                if (h < base - 0.08f) { kerbs.push_back(o); break; }
            }
        }
        sd[k].open = n > 0 && 2 * nOpen >= n;
        if (!kerbs.empty() && 3 * (int)kerbs.size() >= n) {
            std::nth_element(kerbs.begin(), kerbs.begin() + kerbs.size() / 2, kerbs.end());
            sd[k].kerb = kerbs[kerbs.size() / 2];
        }
    }
    if (keptK >= 0) sd[keptK].open = true;
    if (TTZ_DEV_ENV("TTZ_FORT_DEBUG"))
        std::printf("fort survey: w %.1f d %.1f kept side %d s %.1f | open %d%d%d%d kerb %.1f %.1f %.1f %.1f\n", B.w, B.d, keptK, keptS,
                    sd[0].open, sd[1].open, sd[2].open, sd[3].open, sd[0].kerb, sd[1].kerb, sd[2].kerb, sd[3].kerb);
    // r18 #13: no piece may seal a walkable pocket off the way in. Local copy of the NavGrid around the lot: `base` = cells
    // of the kept door's island (+ cells under this building's previous level, which comes down), `blk` = cells the new
    // pieces touch (stamped like CityVehicles::stampObstacle: every cell a half-cell sample of the box falls in). A piece
    // is refused (the run moves on / tries shorter) when, with it, a 4-connected group of >= 4 base cells (the NavGrid
    // keeps such groups, the door's included) is no longer reachable from the edge of the local area.
    int pocketRejects = 0;
    struct Local { int i0 = 0, j0 = 0, W = 0, H = 0, si = -1, sj = -1; std::vector<uint8_t> base, blk, under; std::vector<float> h; } lc;
    // EXPERIMENTAL, off by default (TTZ_FORT_POCKET_PREVENT=1): on the B3a house it refuses most of the lawn / porch
    // pieces (L3 32 -> 20 pieces, the blast wall gone), see the R18 report; the walk-out in fortNav is the live net.
    static const bool kPreventPockets = TTZ_DEV_ENV("TTZ_FORT_POCKET_PREVENT") != nullptr;
    if (ctx.nav && ctx.nav->ready()) {
        const NavGrid& N = *ctx.nav;
        V3 st;
        if (laneStart(ctx, B, st)) {
            const uint32_t di = N.island(st.x, st.z);
            const V3 c = B.centre();
            const float R = 0.5f * std::hypot(B.w, B.d) + 16.f, cell = N.cell();
            lc.i0 = std::max(0, (int)std::floor((c.x - R - N.originX()) / cell)); lc.j0 = std::max(0, (int)std::floor((c.z - R - N.originZ()) / cell));
            const int i1 = std::min(N.width() - 1, (int)std::floor((c.x + R - N.originX()) / cell)), j1 = std::min(N.height() - 1, (int)std::floor((c.z + R - N.originZ()) / cell));
            lc.W = i1 - lc.i0 + 1; lc.H = j1 - lc.j0 + 1;
            if (lc.W > 2 && lc.H > 2) {
                lc.base.assign((size_t)lc.W * lc.H, 0); lc.blk.assign(lc.base.size(), 0);
                std::vector<uint8_t>& under = lc.under;
                under.assign(lc.base.size(), 0);
                lc.h.assign(lc.base.size(), 0.f);
                auto stampL = [&](const Box& b, std::vector<uint8_t>& g) {
                    const float step = 0.5f * cell;
                    const int nu = std::max(1, (int)std::ceil(2.f * b.hx / step)), nv = std::max(1, (int)std::ceil(2.f * b.hz / step));
                    for (int a = 0; a <= nu; ++a)
                        for (int q = 0; q <= nv; ++q) {
                            const float u = -b.hx + 2.f * b.hx * (float)a / (float)nu, v = -b.hz + 2.f * b.hz * (float)q / (float)nv;
                            const int ci = (int)std::floor((b.cx + u * b.c + v * b.s - N.originX()) / cell) - lc.i0, cj = (int)std::floor((b.cz - u * b.s + v * b.c - N.originZ()) / cell) - lc.j0;
                            if (ci >= 0 && cj >= 0 && ci < lc.W && cj < lc.H) g[(size_t)cj * lc.W + ci] = 1;
                        }
                };
                for (const Building::FortPiece& q : old) if (q.obstacle != ~0u && q.obstacle != kToStamp) stampL(boxOf(q), under);
                for (int j = 0; j < lc.H; ++j)
                    for (int i = 0; i < lc.W; ++i) {
                        const float x = N.originX() + (lc.i0 + i + 0.5f) * cell, z = N.originZ() + (lc.j0 + j + 0.5f) * cell;
                        // building footprints are not places (the NavGrid may see a floor there: soldiers enter by the door clip)
                        lc.base[(size_t)j * lc.W + i] = ((N.walkable(x, z) && N.island(x, z) == di) || under[(size_t)j * lc.W + i]) && !B.contains(x, z) && !inNeighbour(x, z) ? 1 : 0;
                        lc.h[(size_t)j * lc.W + i] = N.surface(x, z);
                    }
                lc.si = (int)std::floor((st.x - N.originX()) / cell) - lc.i0; lc.sj = (int)std::floor((st.z - N.originZ()) / cell) - lc.j0;
                if (lc.si < 0 || lc.sj < 0 || lc.si >= lc.W || lc.sj >= lc.H) lc.si = -1;
            }
        }
    }
    // the door cell reachable from the edge of the local area with `extra` also blocked (the way in, every level)
    // cells of soldiers near the lot (standing, home / formation slot, move goal; not those inside a building): a piece
    // must not seal any of them off either
    std::vector<uint32_t> unitCells;
    if (lc.si >= 0 && ctx.soldiers) {
        const SoldierPool& P = *ctx.soldiers;
        const float cell = ctx.nav->cell();
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i] || !P.alive(i) || postedIn(P.post[i])) continue;
            for (const V3& q : {P.pos[i], P.home[i], P.goal[i]}) {
                const int a = (int)std::floor((q.x - ctx.nav->originX()) / cell) - lc.i0, b = (int)std::floor((q.z - ctx.nav->originZ()) / cell) - lc.j0;
                if (a < 0 || b < 0 || a >= lc.W || b >= lc.H || std::fabs(q.y - B.y0) > 3.f) continue;
                if (lc.base[(size_t)b * lc.W + a]) unitCells.push_back((uint32_t)b * lc.W + a);
            }
        }
        std::sort(unitCells.begin(), unitCells.end());
        unitCells.erase(std::unique(unitCells.begin(), unitCells.end()), unitCells.end());
    }
    // the door cell (and unit cells) reachable from the edge of the local area with `extra` also blocked: bit 0 door,
    // bit 1 every unit cell that is reachable without `extra` (`want`) still is
    auto doorReached = [&](const std::vector<uint8_t>& extra) {
        const size_t n = lc.base.size();
        std::vector<uint8_t> seen(n, 0);
        std::vector<uint32_t> q;
        auto open = [&](size_t k) { return lc.base[k] && !lc.blk[k] && !extra[k]; };
        auto push = [&](int i, int j) { const size_t k = (size_t)j * lc.W + i; if (!seen[k] && open(k)) { seen[k] = 1; q.push_back((uint32_t)k); } };
        for (int i = 0; i < lc.W; ++i) { push(i, 0); push(i, lc.H - 1); }
        for (int j = 0; j < lc.H; ++j) { push(0, j); push(lc.W - 1, j); }
        const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        const size_t door = (size_t)lc.sj * lc.W + lc.si;
        for (size_t h = 0; h < q.size(); ++h) {
            const int i = (int)(q[h] % lc.W), j = (int)(q[h] / lc.W);
            for (auto& d : d4) {
                const int a = i + d[0], b = j + d[1];
                if (a < 0 || b < 0 || a >= lc.W || b >= lc.H) continue;
                const size_t k0 = (size_t)j * lc.W + i, k1 = (size_t)b * lc.W + a;
                if (lc.under[k0] || lc.under[k1] || std::fabs(lc.h[k0] - lc.h[k1]) <= 0.5f) push(a, b);
            }
        }
        (void)door;
        return seen;
    };
    int doorOk = -1;   // the door reachable before the next piece (-1: not computed yet)
    std::vector<uint8_t> unitReach;   // per unit cell: reachable before the next piece
    int laneRejects = 0;
    // pocket cells (in groups >= kPocketMin) with `extra` also blocked. Smaller nooks (a corner position against the
    // facade) are left to fortNav's walk-out: refusing every 4-cell nook strips most of a house's position.
    constexpr int kPocketMin = 10;
    auto pocketCells = [&](const std::vector<uint8_t>& extra) {
        const size_t n = lc.base.size();
        std::vector<uint8_t> seen(n, 0);
        std::vector<uint32_t> q;
        auto open = [&](size_t k) { return lc.base[k] && !lc.blk[k] && !extra[k]; };
        auto push = [&](int i, int j) { const size_t k = (size_t)j * lc.W + i; if (!seen[k] && open(k)) { seen[k] = 1; q.push_back((uint32_t)k); } };
        // a step between base cells only where the NavGrid has one (|dh| <= 0.5 m; cells under the old level: any)
        auto step = [&](int i, int j, int a, int b) {
            const size_t k0 = (size_t)j * lc.W + i, k1 = (size_t)b * lc.W + a;
            if (lc.under[k0] || lc.under[k1] || std::fabs(lc.h[k0] - lc.h[k1]) <= 0.5f) push(a, b);
        };
        for (int i = 0; i < lc.W; ++i) { push(i, 0); push(i, lc.H - 1); }   // from the edge: the door's own group too must stay connected
        for (int j = 0; j < lc.H; ++j) { push(0, j); push(lc.W - 1, j); }
        const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (size_t h = 0; h < q.size(); ++h) {
            const int i = (int)(q[h] % lc.W), j = (int)(q[h] / lc.W);
            for (auto& d : d4) { const int a = i + d[0], b = j + d[1]; if (a >= 0 && b >= 0 && a < lc.W && b < lc.H) step(i, j, a, b); }
        }
        int pockets = 0;   // the rest, grouped
        for (size_t k0 = 0; k0 < n; ++k0) {
            if (seen[k0] || !open(k0)) continue;
            q.assign(1, (uint32_t)k0); seen[k0] = 1;
            for (size_t h = 0; h < q.size(); ++h) {
                const int i = (int)(q[h] % lc.W), j = (int)(q[h] / lc.W);
                for (auto& d : d4) { const int a = i + d[0], b = j + d[1]; if (a >= 0 && b >= 0 && a < lc.W && b < lc.H) step(i, j, a, b); }
            }
            if (q.size() >= (size_t)kPocketMin) pockets += (int)q.size();
        }
        return pockets;
    };
    int pocketsNow = -1;
    // true: the piece may go (and its cells are marked); false: it would seal a pocket
    auto pocketOk = [&](const Building::FortPiece& p) {
        if (lc.si < 0) return true;
        const size_t door = (size_t)lc.sj * lc.W + lc.si;
        if (doorOk < 0) {
            const std::vector<uint8_t> r0 = doorReached(std::vector<uint8_t>(lc.base.size(), 0));
            doorOk = r0[door] ? 1 : 0;
            unitReach.resize(unitCells.size());
            for (size_t u = 0; u < unitCells.size(); ++u) unitReach[u] = r0[unitCells[u]];
        }
        if (kPreventPockets && pocketsNow < 0) pocketsNow = pocketCells(std::vector<uint8_t>(lc.base.size(), 0));
        std::vector<uint8_t> extra(lc.base.size(), 0);
        std::vector<uint32_t> cellsS;   // the open cells the piece newly blocks
        const Box b = boxOf(p);
        {
            const float cell = ctx.nav->cell(), step = 0.5f * cell;
            const int nu = std::max(1, (int)std::ceil(2.f * b.hx / step)), nv = std::max(1, (int)std::ceil(2.f * b.hz / step));
            for (int a = 0; a <= nu; ++a)
                for (int q = 0; q <= nv; ++q) {
                    const float u = -b.hx + 2.f * b.hx * (float)a / (float)nu, v = -b.hz + 2.f * b.hz * (float)q / (float)nv;
                    const int ci = (int)std::floor((b.cx + u * b.c + v * b.s - ctx.nav->originX()) / cell) - lc.i0, cj = (int)std::floor((b.cz - u * b.s + v * b.c - ctx.nav->originZ()) / cell) - lc.j0;
                    if (ci >= 0 && cj >= 0 && ci < lc.W && cj < lc.H) {
                        const size_t k = (size_t)cj * lc.W + ci;
                        if (!extra[k] && lc.base[k] && !lc.blk[k]) cellsS.push_back((uint32_t)k);
                        extra[k] = 1;
                    }
                }
        }
        // B polish (perf: L3 of a tower re-flooded the ~110 x 110 local grid once per piece, ~25 ms): when every open
        // cell next to the newly blocked cells still reaches the others around them (a small local search), any path
        // through them can go round, so reachability (the way in, every unit cell) is exactly what it was before this
        // piece: no full flood. Otherwise (or a cell on the door / the local edge) the exact full flood below.
        auto stepOk = [&](size_t k0, size_t k1) { return lc.under[k0] || lc.under[k1] || std::fabs(lc.h[k0] - lc.h[k1]) <= 0.5f; };
        auto locallyRerouted = [&]() {
            if (cellsS.empty()) return true;   // nothing open newly blocked: nothing changes
            int i0 = lc.W, j0 = lc.H, i1 = -1, j1 = -1;
            for (uint32_t k : cellsS) {
                const int i = (int)(k % lc.W), j = (int)(k / lc.W);
                if (i == 0 || j == 0 || i == lc.W - 1 || j == lc.H - 1 || k == door) return false;   // a seed / the door itself
                i0 = std::min(i0, i); j0 = std::min(j0, j); i1 = std::max(i1, i); j1 = std::max(j1, j);
            }
            const int m = 6;
            i0 = std::max(0, i0 - m); j0 = std::max(0, j0 - m); i1 = std::min(lc.W - 1, i1 + m); j1 = std::min(lc.H - 1, j1 + m);
            auto open = [&](size_t k) { return lc.base[k] && !lc.blk[k] && !extra[k]; };
            const int d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            std::vector<uint32_t> ring;
            for (uint32_t k : cellsS) {
                const int i = (int)(k % lc.W), j = (int)(k / lc.W);
                for (auto& d : d4) {
                    const int a = i + d[0], c = j + d[1];
                    if (a < 0 || c < 0 || a >= lc.W || c >= lc.H) continue;
                    const size_t k1 = (size_t)c * lc.W + a;
                    if (open(k1) && stepOk(k, k1)) ring.push_back((uint32_t)k1);
                }
            }
            if (ring.size() <= 1) return ring.empty() ? false : true;   // a dead end (one way in): nothing went through it
            const int ww = i1 - i0 + 1, hh = j1 - j0 + 1;
            std::vector<uint8_t> seen((size_t)ww * hh, 0);
            std::vector<uint32_t> q;
            auto mark = [&](uint32_t k) { const size_t l = (size_t)((int)(k / lc.W) - j0) * ww + ((int)(k % lc.W) - i0); if (seen[l]) return; seen[l] = 1; q.push_back(k); };
            mark(ring[0]);
            for (size_t h = 0; h < q.size(); ++h) {
                const int i = (int)(q[h] % lc.W), j = (int)(q[h] / lc.W);
                for (auto& d : d4) {
                    const int a = i + d[0], c = j + d[1];
                    if (a < i0 || c < j0 || a > i1 || c > j1) continue;
                    const size_t k1 = (size_t)c * lc.W + a;
                    if (open(k1) && stepOk(q[h], k1)) mark((uint32_t)k1);
                }
            }
            for (uint32_t k : ring) if (!seen[(size_t)((int)(k / lc.W) - j0) * ww + ((int)(k % lc.W) - i0)]) return false;
            return true;
        };
        // always: never seal the way in, nor a soldier / his slot (such a piece is dropped; the run moves on / tries a
        // shorter segment, which opens the chicane / gate there)
        static const bool refMode = TTZ_DEV_ENV("TTZ_FORT_REF") != nullptr;
        if (refMode || !locallyRerouted()) {
            ++fullFloods_;
            const std::vector<uint8_t> r1 = doorReached(extra);
            bool sealsUnit = false;   // a unit cell the piece itself covers is not sealed: he steps aside (deferral / walk-out)
            for (size_t u = 0; u < unitCells.size() && !sealsUnit; ++u) sealsUnit = unitReach[u] && !extra[unitCells[u]] && !r1[unitCells[u]];
            if ((doorOk == 1 && !r1[door]) || sealsUnit) { ++laneRejects; return false; }
        } else ++localChecks_;
        if (kPreventPockets) {
            const int pk = pocketCells(extra);
            if (pk > pocketsNow) { ++pocketRejects; return false; }
            pocketsNow = pk;
        }
        for (size_t k = 0; k < extra.size(); ++k) lc.blk[k] |= extra[k];
        return true;
    };
    // one sandbag segment: back (defender) face centred on `c`, enemy face towards f, n x 0.3 m long
    int lastWhy = -1;
    auto seg = [&](V3 c, float fx, float fz, int n, bool hi, bool dry) {
        Building::FortPiece p;
        p.kind = hi ? 8 : 7; p.n = (uint8_t)n; p.yaw = std::atan2(fx, fz);
        p.hx = 0.15f * (float)n; p.hz = 0.32f; p.top = hi ? 1.5f : 1.2f;
        const float tx = fz, tz = -fx;   // along the segment
        float y = 1e9f;
        for (int i = -1; i <= 1; ++i)
            for (int j = 0; j <= 2; ++j) {
                const float gx = c.x + tx * p.hx * (float)i + fx * 0.32f * (float)j, gz = c.z + tz * p.hx * (float)i + fz * 0.32f * (float)j;
                y = std::min(y, bakedTop ? bakedTop(gx, gz) : ground(gx, gz, B.y0));
            }
        p.pos = {c.x, y, c.z};
        // hand-laid look: one of three bag patterns by place (stable)
        p.var = (uint8_t)(((uint32_t)std::lround(c.x * 3.3f) * 73856093u ^ (uint32_t)std::lround(c.z * 3.3f) * 19349663u) % 3u);
        int before[7];
        std::copy(why, why + 7, before);
        wallMode = heavyMode = true;
        const bool ok = clear(p);
        wallMode = heavyMode = false;
        lastWhy = -1;
        for (int q = 0; q < 7; ++q) if (why[q] != before[q]) lastWhy = q;
        if (TTZ_DEV_ENV("TTZ_FORT_DEBUG2")) { float pu, pv; B.toLocal(c.x, c.z, pu, pv); std::printf("  seg u %.2f v %.2f n %d f %.2f %.2f -> %d\n", pu, pv, n, fx, fz, ok ? -1 : lastWhy); }
        if (!ok || dry) return ok;
        if (!pocketOk(p)) { lastWhy = 7; return false; }
        p.obstacle = kToStamp;
        B.fortPieces.push_back(p);
        return true;
    };
    // a run of segments: back-face line from S along unit a for len m, enemy side f. Laid from S (exact there), the
    // remainder at the far end. A blocked slot tries shorter segments, then moves on 0.3 m; stopAtBuilding: a slot
    // blocked by a building ends the run (side passages walled up to the neighbour). Returns the length laid.
    bool hitB = false;   // the last run was ended by a building (stopAtBuilding)
    auto run = [&](V3 S, float axx, float azz, float fx, float fz, float len, bool hi, bool stopAtBuilding = false, bool dry = false) {
        float s = 0.f, laid = 0.f;
        hitB = false;
        while (len - s >= 0.29f) {
            bool placed = false;
            int blockedBy = -1;
            for (int n = std::min(4, (int)((len - s) / 0.3f + 0.01f)); n >= 1 && !placed; --n) {
                const float L = 0.3f * (float)n, m = s + 0.5f * L;
                if (seg({S.x + axx * m, S.y, S.z + azz * m}, fx, fz, n, hi, dry)) { s += L + 0.02f; laid += L; placed = true; }
                else if (n == std::min(4, (int)((len - s) / 0.3f + 0.01f))) blockedBy = lastWhy;
            }
            if (!placed) {
                if (stopAtBuilding && blockedBy == 1) { hitB = true; break; }
                s += 0.3f;
            }
        }
        return laid;
    };
    // a run along side k at `off` (back face) from s0 towards s1
    auto sideRun = [&](int k, float off, float s0, float s1, bool hi, bool stopAtBuilding = false, bool dry = false) {
        const float dir = s1 >= s0 ? 1.f : -1.f;
        return run(at(k, s0, off), tg[k][0] * dir, tg[k][1] * dir, ax[k][0], ax[k][1], std::fabs(s1 - s0), hi, stopAtBuilding, dry);
    };
    // small free-standing props (kind 3 crate): clearance checked like the walls, stamped
    auto smallPiece = [&](uint8_t kind, float x, float z, float yaw, float sc) {
        Building::FortPiece p;
        p.kind = kind; p.scale = sc; p.sy = sc; p.yaw = yaw;
        if (kind == 0) { p.hx = 1.3f * sc; p.hz = 0.9f * sc; p.top = 0.9f * sc; }
        else { p.hx = 0.55f * sc; p.hz = 0.35f * sc; p.top = 0.65f * sc; }
        float y = 1e9f;   // the lowest ground under it (never floating)
        for (int q = 0; q < 5; ++q) {
            const float c = std::cos(yaw), sn = std::sin(yaw), lx = q == 4 ? 0.f : ((q & 1) ? p.hx : -p.hx), lz = q == 4 ? 0.f : ((q & 2) ? p.hz : -p.hz);
            const float gx = x + lx * c + lz * sn, gz = z - lx * sn + lz * c;
            y = std::min(y, bakedTop ? bakedTop(gx, gz) : ground(gx, gz, B.y0));
        }
        p.pos = {x, y, z};
        if (!clear(p) || !pocketOk(p)) return false;
        p.obstacle = kToStamp;
        B.fortPieces.push_back(p);
        return true;
    };
    const int L = B.defence;
    constexpr float kLine = 0.8f, kDepth = 0.62f, kLeg = 1.8f;   // inner line back face, wall depth (+ proud bags), corner leg
    // r18 #13: the way in must stay open on the soldier NavGrid (0.75 m cells; a piece raises every cell it touches, and
    // pockets under 4 cells are dropped): every lane of the chicane is >= 1.6 m clear (one untouched cell row + slack)
    constexpr float kLane = 1.6f;
    // corners: corner k joins the end of side k to the start of side k + 1. Wrap: both sides open (a street corner);
    // closure: one side open, the other faces a neighbour (a side passage to wall up)
    auto cornerOn = [&](int c) { return L >= 2 ? (sd[c].open || sd[(c + 1) & 3].open) : (c == keptK || ((c + 1) & 3) == keptK); };
    const float openDir = keptK >= 0 && keptS < 0.5f * sideLen(keptK) ? 1.f : -1.f;   // the blast wall opens towards the longer stretch
    // ---- L1: the entrance blast wall + its return
    float baffleOff = 2.5f, baffleS0 = 0.f, baffleS1 = 0.f;
    if (keptK >= 0) {
        const float span = keptHW + 1.0f;
        baffleS0 = keptS - openDir * span; baffleS1 = keptS + openDir * span;   // from the closed end to the open end
        for (float bo : {2.5f, 2.3f, 2.1f, 1.9f, 2.8f}) {
            if (sideRun(keptK, bo, baffleS0, baffleS1, true, false, true) >= 1.6f * span - 0.3f) { baffleOff = bo; break; }
        }
        sideRun(keptK, baffleOff, baffleS0, baffleS1, true);
        // the return: from the blast wall back towards the facade (L1) / the inner line (L2+), at the closed end
        const float oTo = L >= 2 ? kLine + kDepth + 0.02f : 0.2f;
        const V3 S = at(keptK, baffleS0 + openDir * 0.62f, baffleOff - 0.02f);
        run(S, -ax[keptK][0], -ax[keptK][1], -tg[keptK][0] * openDir, -tg[keptK][1] * openDir, baffleOff - 0.02f - oTo, true);
    }
    // ---- corner fighting positions (1.5 m walls, firing slits) and, L2+, side passages walled up to the neighbour
    bool wrapped[4] = {false, false, false, false}, closedEnd[4][2] = {{false, false}, {false, false}, {false, false}, {false, false}};
    for (int c = 0; c < 4; ++c) {
        if (!cornerOn(c)) continue;
        const int k = c, k1 = (c + 1) & 3;
        if (sd[k].open && sd[k1].open) {   // leg A along side k round the corner, leg B along side k1 against A's back
            wrapped[c] = true;
            sideRun(k, kLine, sideLen(k) + kLine + 0.6f, sideLen(k) - kLeg, true);
            sideRun(k1, kLine, -kLine + 0.02f, kLeg, true);
            if (L >= 2) {   // ammo in the position: two crates against the facade behind leg A
                const V3 p = at(k, sideLen(k) - 0.9f, 0.4f);
                smallPiece(3, p.x, p.z, std::atan2(ax[k][0], ax[k][1]) + 0.12f, 0.6f);
            }
        } else {
            const bool kOpen = sd[k].open;
            const int ko = kOpen ? k : k1;
            const float sC = kOpen ? sideLen(k) : 0.f, inward = kOpen ? -1.f : 1.f;   // corner position along ko, towards its middle
            sideRun(ko, kLine, sC, sC + inward * kLeg, true);
            if (L >= 2) {
                closedEnd[ko][kOpen ? 1 : 0] = true;
                sideRun(ko, kLine, sC - inward * 0.02f, sC - inward * 10.f, true, true, true);   // the passage, up to the neighbour
                if (hitB) sideRun(ko, kLine, sC - inward * 0.02f, sC - inward * 10.f, true, true);
                const V3 p = at(ko, sC + inward * 0.9f, 0.4f);
                smallPiece(3, p.x, p.z, std::atan2(ax[ko][0], ax[ko][1]) - 0.1f, 0.6f);
            }
        }
    }
    // ---- L2: the inner line along every open frontage, corner position to corner position, open behind the blast wall
    if (L >= 2)
        for (int k = 0; k < 4; ++k) {
            if (!sd[k].open) continue;
            const int cs = (k + 3) & 3, ce = k;   // corners at the start / end of side k
            const float s0 = cornerOn(cs) ? kLeg + 0.02f : 0.f, s1 = cornerOn(ce) ? sideLen(k) - kLeg - 0.02f : sideLen(k);
            if (k == keptK) {
                float g0 = keptS - keptHW - 0.5f, g1 = keptS + keptHW + 0.5f;
                // r18 #13: the open side starts a lane past the blast wall's open end (the way round it into the chicane)
                if (openDir > 0.f) g1 = std::max(g1, baffleS1 + kLane); else g0 = std::min(g0, baffleS1 - kLane);
                if (g0 > s0) sideRun(k, kLine, s0, g0, false);
                if (s1 > g1) sideRun(k, kLine, s1, g1, false);
            } else if (s1 > s0) sideRun(k, kLine, s0, s1, false);
        }
    // ---- L3: the outer line at the kerb, parked cars left in it, one gate past the blast wall's open end
    if (L >= 3) {
        float oo[4];
        for (int k = 0; k < 4; ++k) {
            const float minOff = k == keptK ? baffleOff + kDepth + kLane : kLine + kDepth + 1.1f;   // r18 #13: lane outside the blast wall
            if (sd[k].kerb < 0.f) oo[k] = minOff + 0.4f;
            else if (sd[k].kerb - 0.8f >= minOff) oo[k] = sd[k].kerb - 0.8f;   // on the pavement, its face at the kerb
            else oo[k] = std::max(minOff, sd[k].kerb + 0.35f);                  // narrow pavement: on the road edge
        }
        for (int k = 0; k < 4; ++k) {
            if (!sd[k].open) continue;
            const int cs = (k + 3) & 3;
            // ends: round a street corner (A runs past it, B starts against A's back), else on to the neighbour
            const bool wrapS = sd[cs].open, wrapE = sd[(k + 1) & 3].open;
            const float s0 = wrapS ? -oo[cs] + 0.02f : 0.f, s1 = wrapE ? sideLen(k) + oo[(k + 1) & 3] + 0.6f : sideLen(k);
            if (k == keptK) {
                const float gc = keptS + openDir * (keptHW + 2.8f), g0 = gc - 0.9f, g1 = gc + 0.9f;   // gate 1.8 m
                sideRun(k, oo[k], s0, std::max(s0, g0), false);
                sideRun(k, oo[k], s1, std::min(s1, g1), false);
            } else sideRun(k, oo[k], wrapE ? s1 : s0, wrapE ? s0 : s1, false);
            // a non-street end: on across the passage to the neighbour, else turned back to the facade line (a return
            // in front of a flush neighbour) so the line encloses the forecourt
            for (int e = 0; e < 2; ++e) {
                if (e == 0 ? wrapS : wrapE) continue;
                const float sE = e == 0 ? 0.f : sideLen(k), out = e == 0 ? -1.f : 1.f;
                sideRun(k, oo[k], sE + out * 0.02f, sE + out * 10.f, false, true, true);
                if (hitB) { sideRun(k, oo[k], sE + out * 0.02f, sE + out * 10.f, false, true); continue; }
                const float lc = sideRun(k, oo[k], sE + out * 0.02f, sE + out * 0.66f, false);   // the corner piece
                const float lr = run(at(k, sE + out * 0.02f, oo[k] - 0.02f), -ax[k][0], -ax[k][1], tg[k][0] * out, tg[k][1] * out, oo[k] - 0.3f, false, true);
                if (TTZ_DEV_ENV("TTZ_FORT_DEBUG")) std::printf("fort outer end k%d e%d off %.2f: corner %.1f return %.1f\n", k, e, oo[k], lc, lr);
            }
        }
        // work light on the blast wall, at its open end (lights the way in)
        const Building::FortPiece* best = nullptr;
        float bd = 1e9f;
        if (kd >= 0) {
            const V3 e = at(keptK, baffleS1, baffleOff);
            for (const Building::FortPiece& p : B.fortPieces) {
                if (p.kind != 8) continue;
                const float d = std::hypot(p.pos.x - e.x, p.pos.z - e.z);
                if (d < bd && d < 2.5f) { bd = d; best = &p; }
            }
        }
        if (best) {
            const float c = std::cos(best->yaw), sn = std::sin(best->yaw);
            Building::FortPiece Lp;
            Lp.kind = 2; Lp.scale = 0.42f; Lp.sy = 0.42f; Lp.yaw = best->yaw;
            const float lz = 0.15f;   // on the top course (0.4 m deep at the top), near the back
            Lp.pos = {best->pos.x + lz * sn, best->pos.y + best->top - 0.02f, best->pos.z + lz * c};
            B.fortPieces.push_back(Lp);
        }
    }
    (void)wrapped; (void)closedEnd;
    // sealed doors: crates piled in the sandbagged doorway's mouth (the inner line passes in front of them)
    for (size_t q = 0; q < B.openings.size(); ++q) {
        const Opening& o = B.openings[q];
        if (o.type != OpeningType::Door || (int)q == kd) continue;
        const float tx = o.nz, tz = -o.nx, yaw = std::atan2(o.nx, o.nz);
        for (int sdn = -1; sdn <= 1; sdn += 2) {
            const float a = 0.3f * (float)sdn, out = 0.38f;
            const bool ok = smallPiece(3, o.pos.x + o.nx * out + tx * a, o.pos.z + o.nz * out + tz * a, yaw + 0.06f * (float)sdn, 0.5f);
            if (ok && sdn < 0) {   // a third crate on the first, turned a little (on its top face: no obstacle)
                Building::FortPiece top = B.fortPieces.back();
                top.pos.y += top.top; top.yaw += 0.25f; top.scale = top.sy = 0.45f; top.obstacle = ~0u;
                top.hx = top.hz = 0.f;
                B.fortPieces.push_back(top);
            }
        }
    }
    if (TTZ_DEV_ENV("TTZ_FORT_DEBUG"))
        std::printf("fort L%d: %zu pieces; rejected nav %d building %d doorway %d furniture %d piece %d car %d top %d\n", (int)B.defence, B.fortPieces.size(),
                    why[0], why[1], why[2], why[3], why[4], why[5], why[6]);
    if (TTZ_DEV_ENV("TTZ_FORT_DEBUG")) std::printf("fort L%d: %d pieces refused (would seal the way in), %d (a pocket)\n", (int)B.defence, laneRejects, pocketRejects);
    if (TTZ_DEV_ENV("TTZ_FORT_POCKET") && lc.si >= 0) {   // debug: the local model (# piece cells, . base, o door cell)
        for (int j = lc.H - 1; j >= 0; --j) {
            for (int i = 0; i < lc.W; ++i) { const size_t k = (size_t)j * lc.W + i; std::putchar(i == lc.si && j == lc.sj ? 'o' : lc.blk[k] ? '#' : lc.base[k] ? '.' : ' '); }
            std::putchar('\n');
        }
    }
    // r18 #13: never stamped over a soldier. Soldiers standing in the new footprint (+0.25 m) step aside to the nearest
    // free walkable spot first (the old level stays up meanwhile); after kFortWait s it is stamped anyway (fortNav walks
    // anyone still inside out). Soldiers in the building / at a window / passing through to a goal outside wait.
    if (ctx.soldiers) {
        SoldierPool& P = *ctx.soldiers;
        std::vector<Box> nb;
        for (const Building::FortPiece& p : B.fortPieces) if (p.obstacle == kToStamp) nb.push_back(boxOf(p));
        std::vector<uint32_t> inWay;
        const V3 c = B.centre();
        const float R = 0.5f * std::hypot(B.w, B.d) + 20.f;
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
            if (!P.used[i] || !P.alive(i) || postedIn(P.post[i])) continue;
            const V3 q = P.pos[i];
            if (std::fabs(q.x - c.x) > R || std::fabs(q.z - c.z) > R || std::fabs(q.y - B.y0) > 3.f) continue;
            for (const Box& b : nb) if (inFBox(b, q.x, q.z, 0.25f)) { inWay.push_back(i); break; }
        }
        const bool waited = fw != fortWait_.end() && fw->since >= 0.f && ctx.time - fw->since >= kFortWait;
        if (!inWay.empty() && !waited) {
            FortWait& f = defer();
            if (f.since < 0.f) f.since = (float)ctx.time;
            f.plan = B.fortPieces;
            B.fortPieces.swap(old);
            for (uint32_t i : inWay) {
                if (TTZ_DEV_ENV("TTZ_FORT_DEBUG"))
                    std::printf("  in the way: soldier %u state %d post %u pos %.2f %.2f goal %.2f %.2f goal in piece %d\n", i, (int)P.state[i], (unsigned)P.post[i],
                                P.pos[i].x, P.pos[i].z, P.goal[i].x, P.goal[i].z, (int)inPiece(P.goal[i], 0.3f));
                if (P.state[i] == SoldierState::Moving && !inPiece(P.goal[i], 0.3f)) continue;   // passing through
                if (P.post[i] == POST_APPROACH) continue;                                         // on his way to the door
                V3 q;
                if (!freeSpot(ctx, P.pos[i], q)) continue;
                if (P.state[i] != SoldierState::Moving || d2D(P.goal[i], q) > 0.5f) { walkTo(ctx, i, q); ++fortPushed_; }
            }
            if (TTZ_DEV_ENV("TTZ_FORT_DEBUG")) std::printf("fort L%d deferred: %zu soldiers in the footprint\n", (int)B.defence, inWay.size());
            return;
        }
    }
    if (fw != fortWait_.end()) fortWait_.erase(fw);
    for (const Building::FortPiece& p : old)   // take the previous level down, stamp the new one
        if (removeObstacle && p.obstacle != ~0u && p.obstacle != kToStamp) removeObstacle(p.obstacle);
    for (Building::FortPiece& p : B.fortPieces) {
        if (p.obstacle != kToStamp) continue;
        const Box b = boxOf(p);
        p.obstacle = addObstacle ? addObstacle(b.cx, b.cz, b.hx, b.hz, p.yaw, p.pos.y + p.top) : ~0u;
    }
    if (std::find(fortB_.begin(), fortB_.end(), bid) == fortB_.end()) fortB_.push_back(bid);
    B.fortLevel = B.defence;
}

int BuildingPlay::keptDoor(const Building& B) {
    for (size_t k = 0; k < B.openings.size(); ++k) if (B.openings[k].type == OpeningType::Door) return (int)k;   // the first (street) door
    return -1;
}

bool BuildingPlay::fortify(GameContext& ctx, BuildingId id, std::string& msg, bool free) {
    Building* B = reg_.get(id);
    if (!B) { msg = "Select a building first"; return false; }
    if (B->capture != CaptureState::Captured) { msg = "Capture it first"; return false; }
    if (B->defence >= 3) { msg = "Fully fortified"; return false; }
    const BuildingConfig& bc = ctx.cfg->buildings;
    const int price = fortifyPrice(bc, *B);
    if (!free && (!ctx.economy || !ctx.economy->spend(price, "fortification", ctx.time))) { msg = "Not enough funding"; return false; }
    const int L = ++B->defence;
    const int kd = keptDoor(*B);
    int n = 0;
    for (size_t k = 0; k < B->openings.size(); ++k)
        if (B->openings[k].type == OpeningType::Door) {
            // doctrine: every door but the kept entrance is walled up with sandbags from L1 on
            const BarricadeType dt = (int)k == kd ? levelDoor(L) : BarricadeType::Sandbags;
            // L3: sandbags in the door backed by the plate (health of both; the perimeter in front is visual)
            const float hp = L == 3 || dt == BarricadeType::Sandbags ? bc.barricadeHealth[(size_t)BarricadeType::Plate - 1] + bc.barricadeHealth[(size_t)BarricadeType::Sandbags - 1]
                                    : bc.barricadeHealth[(size_t)dt - 1];
            reg_.setBarricade(id, (uint16_t)k, dt, hp);
            ++n;
        }
    B->coverType = levelCover(L);
    n += (int)B->covers.size();
    placeFortPieces(ctx, *B);
    if (L == 3)
        for (FiringPosition& f : B->firing)
            if (f.kind == FiringKind::RoofEdge && !f.nest) { f.nest = true; ++stats_.nests; }
    stats_.barricades += (uint32_t)n;
    char s[128];
    std::snprintf(s, sizeof(s), "Fortified · level %d", L); (void)n;
    msg = s;
    return true;
}

bool BuildingPlay::nest(GameContext& ctx, BuildingId id, int firing, std::string& msg) {
    Building* B = reg_.get(id);
    if (!B) { msg = "Select a building first"; return false; }
    if (B->capture != CaptureState::Captured) { msg = "Capture it first"; return false; }
    std::vector<int> fs;
    for (size_t k = 0; k < B->firing.size(); ++k) if (!B->firing[k].nest && (firing < 0 || (int)k == firing)) fs.push_back((int)k);
    if (fs.empty()) { msg = "All positions have nests"; return false; }
    const int price = ctx.cfg->buildings.nestPrice * (int)fs.size();
    if (!ctx.economy || !ctx.economy->spend(price, "fortification", ctx.time)) { msg = "Not enough funding"; return false; }
    for (int k : fs) B->firing[(size_t)k].nest = true;
    stats_.nests += (uint32_t)fs.size();
    char s[96];
    std::snprintf(s, sizeof(s), "%zu nests built", fs.size());
    msg = s;
    return true;
}

void BuildingPlay::release(GameContext& ctx, uint32_t i) {
    SoldierPool& P = *ctx.soldiers;
    if (i >= P.capacity()) return;
    BuildingId id; id.v = P.building[i];
    Building* B = reg_.get(id);
    const uint8_t post = P.post[i];
    if (B) {
        const SoldierId sid = P.idOf(i);
        for (FiringPosition& f : B->firing) if (f.occupant == sid) f.occupant = {};
        B->garrison.erase(std::remove(B->garrison.begin(), B->garrison.end(), sid), B->garrison.end());
        B->patients.erase(std::remove(B->patients.begin(), B->patients.end(), sid), B->patients.end());
        if (post == POST_FIRING || post == POST_INSIDE || post == POST_ENTERING) {
            // step out of the nearest door (walkable street point)
            const int door = reg_.nearestEntrance(id, P.pos[i].x, P.pos[i].z);
            V3 g = doorExit(*B, door);
            if (ctx.nav && ctx.nav->ready()) { V3 o; if (ctx.nav->nearestWalkable(g, 3.f, o)) g = o; g.y = ctx.nav->surface(g.x, g.z); }
            P.pos[i] = g;
            P.home[i] = g;
            P.vel[i] = {};
        }
    }
    P.post[i] = POST_NONE;
    P.building[i] = ~0u;
    P.postOut[i] = {};
    if (i < hospitalTrip_.size()) hospitalTrip_[i] = 0;
    ++stats_.released;
}

bool BuildingPlay::medicalSeek(GameContext& ctx, uint32_t i) {
    SoldierPool& P = *ctx.soldiers;
    if (P.post[i] != POST_NONE || !P.alive(i)) return false;
    const BuildingConfig& bc = ctx.cfg->buildings;
    // nearest hospital with a free bed (patients + soldiers already on the way)
    std::vector<BuildingId> c;
    const V3 p = P.pos[i];
    reg_.inRect(p.x - bc.hospitalSearch, p.z - bc.hospitalSearch, p.x + bc.hospitalSearch, p.z + bc.hospitalSearch, c);
    BuildingId best;
    float bd = bc.hospitalSearch;
    int fullHave = 0, fullCap = 0;
    for (BuildingId id : c) {
        const Building& B = *reg_.get(id);
        if (B.role != BuildingRole::Hospital || B.capture != CaptureState::Captured) continue;
        // R18 #14: capacity per squad; a squad already treated here always gets in (its wounded are never split over
        // hospitals), a new squad needs a free squad place
        bool same = false;
        for (uint32_t k = 0; k < (uint32_t)P.capacity() && !same; ++k)
            same = P.used[k] && k != i && P.alive(k) && P.post[k] != POST_NONE && P.building[k] == id.v && P.squad[k] == P.squad[i];
        const int have = squadsIn(ctx, id), cap = squadCapacity(bc, B);
        if (!same && have >= cap) { fullHave = have; fullCap = cap; continue; }
        const float d = d2D(p, B.centre());
        if (d < bd) { bd = d; best = id; }
    }
    if (!best.valid()) {
        if (fullCap > 0 && ctx.time - fullNoticeT_ > 15.0) {
            fullNoticeT_ = (float)ctx.time;
            char t[96];
            std::snprintf(t, sizeof(t), "Hospital full: %d/%d squads · the wounded wait outside", fullHave, fullCap);
            notice(t, true);
        }
        return false;
    }
    if (orderSerial_.size() < P.capacity()) { orderSerial_.resize(P.capacity(), 0); enterT_.resize(P.capacity(), 0.f); enterFrom_.resize(P.capacity()); hospitalTrip_.resize(P.capacity(), 0); }
    const Squad* sq = ctx.squads ? ctx.squads->get(P.squad[i]) : nullptr;
    orderSerial_[i] = sq ? sq->order.serial : 0;
    hospitalTrip_[i] = 1;
    P.post[i] = POST_APPROACH;
    P.building[i] = best.v;
    const Building& B = *reg_.get(best);
    walkTo(ctx, i, doorExit(B, reg_.nearestEntrance(best, p.x, p.z)));
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
void BuildingPlay::preAi(GameContext& ctx) {
    SoldierPool& P = *ctx.soldiers;
    if (orderSerial_.size() < P.capacity()) { orderSerial_.resize(P.capacity(), 0); enterT_.resize(P.capacity(), 0.f); enterFrom_.resize(P.capacity()); hospitalTrip_.resize(P.capacity(), 0); }
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || P.post[i] == POST_NONE || structurePost(P.building[i])) continue;   // 14e towers: Structures
        const Squad* sq = ctx.squads ? ctx.squads->get(P.squad[i]) : nullptr;
        if (!P.alive(i)) {   // dead at a window: the body stays where it fell; the position is free again
            if (P.post[i] != POST_FIRING) release(ctx, i);
            else if (Building* B = reg_.get(BuildingId{P.building[i]})) {
                const SoldierId sid = P.idOf(i);
                for (FiringPosition& f : B->firing) if (f.occupant == sid) f.occupant = {};
                B->garrison.erase(std::remove(B->garrison.begin(), B->garrison.end(), sid), B->garrison.end());
            }
            continue;
        }
        if (sq && sq->order.serial != orderSerial_[i] && !(hospitalTrip_[i] && P.post[i] == POST_INSIDE)) release(ctx, i);   // a new player order
    }
}

void BuildingPlay::applyPending(GameContext& ctx) {
    std::vector<Action> todo;
    todo.swap(pending_);
    for (const Action& a : todo) {
        std::string msg;
        bool ok = false;
        switch (a.act) {
        case Act::Role: ok = setRole(ctx, a.b, (BuildingRole)a.arg, msg); break;
        case Act::Garrison: ok = garrison(ctx, a.squad, a.b, msg); break;
        case Act::BarricadeDoors: ok = barricade(ctx, a.b, -1, (BarricadeType)a.arg, msg); break;
        case Act::BarricadeWindows: ok = barricadeWindows(ctx, a.b, (BarricadeType)a.arg, msg); break;
        case Act::Nest: ok = nest(ctx, a.b, -1, msg); break;
        case Act::Fortify: ok = fortify(ctx, a.b, msg, a.arg == 1); break;
        case Act::Release: {
            SoldierPool& P = *ctx.soldiers;
            int n = 0;
            for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
                if (P.used[i] && P.building[i] == a.b.v && P.post[i] != POST_NONE && !(i < hospitalTrip_.size() && hospitalTrip_[i])) { release(ctx, i); ++n; }
            ok = n > 0; msg = ok ? "Garrison left the building" : "Nobody inside";
            break;
        }
        }
        notice(msg, !ok);
    }
}

void BuildingPlay::tick(GameContext& ctx) {
    if (!ctx.soldiers || !ctx.cfg) return;
    const float dt = ctx.dt;
    if (ammo_.size() < reg_.size()) ammo_.resize(reg_.size(), 0);
    applyPending(ctx);
    // deferred fort pieces (lot not streamed when fortified / soldiers in the footprint): only the waiting buildings,
    // each retried at most every 0.25 s (placeFortPieces)
    for (size_t k = 0; k < fortWait_.size(); ++k) {
        const uint32_t b = fortWait_[k].b;
        Building* B = reg_.get(BuildingId{b});
        if (!B || B->fortLevel >= B->defence) { fortWait_.erase(fortWait_.begin() + (std::ptrdiff_t)k); --k; continue; }
        if (ctx.time >= fortWait_[k].next) placeFortPieces(ctx, *B);
    }
    fortNav(ctx);
    capture(ctx, dt);
    approach(ctx);
    hospital(ctx, dt);
    breachFallback(ctx, dt);
}

// ---------------------------------------------------------------------------------------------------------------------
// Fort pieces vs soldiers (owner round 18 item 13)
bool BuildingPlay::inPiece(V3 p, float m, const Building** of, bool planned) const {
    auto near = [&](const Building& B) {
        const V3 c = B.centre();
        const float R = 0.5f * std::hypot(B.w, B.d) + 20.f;
        return std::fabs(p.x - c.x) < R && std::fabs(p.z - c.z) < R && std::fabs(p.y - B.y0) < 3.f;
    };
    for (uint32_t b : fortB_) {
        const Building* B = reg_.get(BuildingId{b});
        if (!B || !near(*B)) continue;
        for (const Building::FortPiece& q : B->fortPieces)
            if (q.obstacle != ~0u && q.obstacle != kToStamp && inFBox(fortBox(q), p.x, p.z, m)) { if (of) *of = B; return true; }
    }
    for (const FortWait& f : fortWait_) {   // planned pieces of a placement waiting for soldiers to step aside
        if (!planned) break;
        const Building* B = reg_.get(BuildingId{f.b});
        if (!B || f.plan.empty() || !near(*B)) continue;
        for (const Building::FortPiece& q : f.plan)
            if (q.obstacle == kToStamp && inFBox(fortBox(q), p.x, p.z, m)) { if (of) *of = B; return true; }
    }
    return false;
}

// Nearest walkable spot on the same level and island (|surface - y| < 0.35 m) at least 1 m clear of every stamped / planned piece
// (0.6 m when there is none: narrow lanes), reached in a straight line that does not cut through another piece (rings
// of 0.25 m up to 6 m, 24 directions). 1 m: a soldier stops up to ~0.5 m short of his goal, and the cells next to a
// piece are not walkable once it is stamped.
bool BuildingPlay::freeSpot(const GameContext& ctx, V3 p, V3& out) const {
    if (!ctx.nav || !ctx.nav->ready()) return false;
    const NavGrid& N = *ctx.nav;
    // r18 #13: on his own island (a low garden wall / kerb top 0.6 m up is walkable too but a separate island: a soldier
    // sent there could never path back to the street)
    uint32_t isl = N.walkable(p.x, p.z) ? N.island(p.x, p.z) : 0u;
    if (!isl) { V3 w; if (N.nearestWalkableLevel(p, 1.5f, p.y, 0.35f, w)) isl = N.island(w.x, w.z); }
    for (float clr : {1.0f, 0.6f})
        for (float r = 0.25f; r <= 6.01f; r += 0.25f)
            for (int k = 0; k < 24; ++k) {
                const float a = (float)k * 0.2617994f, x = p.x + std::cos(a) * r, z = p.z + std::sin(a) * r;
                if (!N.walkable(x, z) || std::fabs(N.surface(x, z) - p.y) > 0.35f || (isl && N.island(x, z) != isl) || inPiece({x, p.y, z}, clr)) continue;
                bool cut = false;   // samples past the first 0.8 m (stepping out of the piece he stands in) must be clear
                for (float t = 0.8f; t < r && !cut; t += 0.15f) cut = inPiece({p.x + std::cos(a) * t, p.y, p.z + std::sin(a) * t}, 0.f);
                if (cut) continue;
                out = {x, N.surface(x, z), z};
                return true;
            }
    return false;
}

// Every tick, soldiers near stamped pieces (not inside the building / at a window; a deferred plan only moves homes / goals):
//   - inside a piece (+0.15 m), or on a cell the NavGrid does not let him leave (its clearance band, within 0.8 m of a
//     piece): walked out to freeSpot at walking pace (no teleport), his idle home moved there if it lay on a piece
//   - home / move goal on a piece: moved to freeSpot (the leash never pulls him back into the wall)
//   - the path's current or next leg cuts through a piece (planned before the piece was stamped): re-planned (at most
//     every 1.5 s per soldier; the NavGrid is patched the frame after the obstacle stamp)
void BuildingPlay::fortNav(GameContext& ctx) {
    if (fortB_.empty() && fortWait_.empty()) return;
    SoldierPool& P = *ctx.soldiers;
    if (pushTo_.size() < P.capacity()) { pushTo_.resize(P.capacity(), V3{NAN, 0, 0}); repathT_.resize(P.capacity(), 0.f); }
    NavGrid* N = ctx.nav && ctx.nav->ready() ? ctx.nav : nullptr;
    int inside = 0;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i) || postedIn(P.post[i]) || deploying(P.state[i])) { pushTo_[i].x = NAN; continue; }
        const V3 p = P.pos[i];
        const Building* of = nullptr;
        if (!inPiece(p, 0.8f, &of)) { pushTo_[i].x = NAN; continue; }   // nowhere near a piece
        const bool in = inPiece(p, 0.15f, nullptr, false);   // stamped pieces (a deferred plan is not there yet)
        inside += in ? 1 : 0;
        if (in && TTZ_DEV_ENV("TTZ_FORT_DEBUG"))
            std::printf("fort: t %.2f soldier %u inside a piece: state %d post %u pos %.2f %.2f goal %.2f %.2f walk %d path %zu/%u\n", ctx.time, i, (int)P.state[i],
                        (unsigned)P.post[i], p.x, p.z, P.goal[i].x, P.goal[i].z, N ? (int)N->walkable(p.x, p.z) : -1, P.path[i].points.size(), P.path[i].next);
        // trapped: on a walkable pocket next to the pieces that is not the island of the way in (a strip / low wall top
        // the new pieces cut off: paths from there fail and he would stand there for good)
        bool trapped = false;
        if (!in && N && of && N->walkable(p.x, p.z)) {
            V3 ls;
            trapped = laneStart(ctx, *of, ls) && N->island(p.x, p.z) != N->island(ls.x, ls.z);
            if (trapped && std::isnan(pushTo_[i].x)) {
                const uint32_t li = N->island(ls.x, ls.z);
                bool found = false;
                for (float r = 0.375f; r <= 4.01f && !found; r += 0.375f)
                    for (int k = 0; k < 24 && !found; ++k) {
                        const float a = (float)k * 0.2617994f, x = p.x + std::cos(a) * r, z = p.z + std::sin(a) * r;
                        if (!N->walkable(x, z) || N->island(x, z) != li || std::fabs(N->surface(x, z) - p.y) > 1.0f || inPiece({x, p.y, z}, 0.6f)) continue;
                        bool cut = false;
                        for (float t = 0.15f; t < r && !cut; t += 0.15f) cut = inPiece({p.x + std::cos(a) * t, p.y, p.z + std::sin(a) * t}, 0.05f, nullptr, false);
                        if (cut) continue;
                        pushTo_[i] = {x, N->surface(x, z), z};
                        found = true;
                    }
                if (!found) trapped = false;
                else {
                    ++fortPushed_;
                    if (N->island(P.home[i].x, P.home[i].z) != li) P.home[i] = pushTo_[i];
                    if (TTZ_DEV_ENV("TTZ_FORT_DEBUG")) std::printf("fort: t %.2f soldier %u trapped on island %u at %.2f %.2f -> %.2f %.2f\n", ctx.time, i, N->island(p.x, p.z), p.x, p.z, pushTo_[i].x, pushTo_[i].z);
                }
            }
        }
        if (in || trapped || (N && !N->walkable(p.x, p.z) && inPiece(p, 0.8f, nullptr, false))) {
            V3 t = pushTo_[i];
            if (std::isnan(t.x) || inPiece(t, 0.4f)) {
                if (!freeSpot(ctx, p, t)) continue;
                pushTo_[i] = t;
                ++fortPushed_;
                if (inPiece(P.home[i], 0.3f)) P.home[i] = t;
            }
            const float d = d2D(p, t), v = std::min(1.6f * ctx.dt, d);
            if (d < 0.05f) {   // out: an interrupted approach / move goes on from here
                pushTo_[i].x = NAN;
                if (P.post[i] == POST_APPROACH) walkTo(ctx, i, P.goal[i]);
                else if (P.state[i] == SoldierState::Moving && N) { PathFollow& pf = P.path[i]; if (pf.request) N->cancel(pf.request); pf = PathFollow{}; pf.request = N->requestPath(P.pos[i], P.goal[i]); }
                continue;
            }
            V3 n{p.x + (t.x - p.x) * v / d, p.y, p.z + (t.z - p.z) * v / d};
            if (N) n.y = N->surface(n.x, n.z);
            P.vel[i] = V3{(n.x - p.x) / ctx.dt, 0, (n.z - p.z) / ctx.dt};
            P.pos[i] = n;
            continue;
        }
        pushTo_[i].x = NAN;
        V3 q;
        if (inPiece(P.home[i], 0.3f) && freeSpot(ctx, P.home[i], q)) P.home[i] = q;
        if (!N || P.state[i] != SoldierState::Moving || ctx.time < repathT_[i]) continue;
        PathFollow& pf = P.path[i];
        bool cuts = inPiece(P.goal[i], 0.3f);
        if (cuts && freeSpot(ctx, P.goal[i], q)) P.goal[i] = q;
        for (uint32_t k = pf.next; !cuts && k < pf.points.size() && k < pf.next + 2; ++k) {
            const V3 a = k == pf.next ? p : pf.points[k - 1], b = pf.points[k];
            const float L = d2D(a, b);
            for (float t = 0.3f; t < L && !cuts; t += 0.25f) cuts = inPiece({a.x + (b.x - a.x) * t / L, a.y, a.z + (b.z - a.z) * t / L}, 0.05f, nullptr, false);
        }
        if (!cuts) continue;
        if (pf.request) N->cancel(pf.request);
        pf = PathFollow{};
        pf.request = N->requestPath(p, P.goal[i]);
        P.stuckTime[i] = 0; P.progressPos[i] = p;
        repathT_[i] = (float)ctx.time + 1.5f;
        ++fortRepaths_;
    }
    fortInsideMax_ = std::max(fortInsideMax_, inside);
}

int BuildingPlay::fortInside(const GameContext& ctx) const {
    const SoldierPool& P = *ctx.soldiers;
    int n = 0;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
        if (P.used[i] && P.alive(i) && !postedIn(P.post[i]) && inPiece(P.pos[i], 0.15f, nullptr, false)) ++n;
    return n;
}

int BuildingPlay::fortStuck(const GameContext& ctx) const {
    if (!ctx.nav || !ctx.nav->ready()) return 0;
    const SoldierPool& P = *ctx.soldiers;
    if (TTZ_DEV_ENV("TTZ_FORT_DEBUG"))
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
            if (P.used[i])
                std::printf("  soldier %u sq %u state %d post %u pos %.2f %.2f goal %.2f %.2f home %.2f %.2f walk %d in %d path %zu/%u req %u failed %d\n", i, P.squad[i].index, (int)P.state[i],
                            (unsigned)P.post[i], P.pos[i].x, P.pos[i].z, P.goal[i].x, P.goal[i].z, P.home[i].x, P.home[i].z, (int)ctx.nav->walkable(P.pos[i].x, P.pos[i].z),
                            (int)inPiece(P.pos[i], 0.15f), P.path[i].points.size(), P.path[i].next, P.path[i].request, (int)P.path[i].failed);
    int n = 0;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
        if (P.used[i] && P.alive(i) && !postedIn(P.post[i]) && !ctx.nav->walkable(P.pos[i].x, P.pos[i].z) && inPiece(P.pos[i], 0.8f, nullptr, false)) ++n;
    return n;
}

// Walkable NavGrid cells right beside a stamped piece (centre within 0.8 m of its box) at the piece's ground level
// (+-0.4 m) that are not on the kept door's island: pockets the position cut off (0 expected; tests).
int BuildingPlay::fortPockets(const GameContext& ctx, const Building& B) const {
    if (!ctx.nav || !ctx.nav->ready()) return 0;
    const NavGrid& N = *ctx.nav;
    V3 s;
    if (!laneStart(ctx, B, s)) return 0;
    const uint32_t di = N.island(s.x, s.z);
    const float cell = N.cell();
    std::vector<uint32_t> cells;
    for (const Building::FortPiece& p : B.fortPieces) {
        if (p.obstacle == ~0u || p.obstacle == kToStamp) continue;
        const FBox b = fortBox(p);
        const float r = std::max(b.hx, b.hz) + 1.f;
        for (float z = b.cz - r; z <= b.cz + r; z += cell)
            for (float x = b.cx - r; x <= b.cx + r; x += cell) {
                const int i = (int)std::floor((x - N.originX()) / cell), j = (int)std::floor((z - N.originZ()) / cell);
                if (i < 0 || j < 0 || i >= N.width() || j >= N.height()) continue;
                const float cx = N.originX() + (i + 0.5f) * cell, cz = N.originZ() + (j + 0.5f) * cell;
                if (!inFBox(b, cx, cz, 0.8f) || inFBox(b, cx, cz, 0.f) || !N.walkable(cx, cz) || N.island(cx, cz) == di || B.contains(cx, cz)) continue;
                bool inB = false;   // building footprints are not places (soldiers enter by the door clip)
                for (const Building& o : reg_.all()) if (std::fabs(o.centre().x - cx) < 40.f && std::fabs(o.centre().z - cz) < 40.f && o.contains(cx, cz)) { inB = true; break; }
                if (inB) continue;
                if (std::fabs(N.surface(cx, cz) - p.pos.y) > 0.4f) continue;
                cells.push_back((uint32_t)j * (uint32_t)N.width() + (uint32_t)i);
            }
    }
    std::sort(cells.begin(), cells.end());
    const int n = (int)(std::unique(cells.begin(), cells.end()) - cells.begin());
    if (n && TTZ_DEV_ENV("TTZ_FORT_DEBUG"))
        for (int k = 0; k < n; ++k) std::printf("fort pocket cell %.2f %.2f island %u\n", N.originX() + (cells[k] % N.width() + 0.5f) * cell, N.originZ() + (cells[k] / N.width() + 0.5f) * cell,
                                                N.island(N.originX() + (cells[k] % N.width() + 0.5f) * cell, N.originZ() + (cells[k] / N.width() + 0.5f) * cell));
    return n;
}

// The kept door's street point 0.6 m out of the footprint rect, snapped to the NavGrid at street level (recessed porch
// doors: the exit point lies under the eave, where the grid has the roof). Its island is the way in.
bool BuildingPlay::laneStart(const GameContext& ctx, const Building& B, V3& s) const {
    const int kd = keptDoor(B);
    if (kd < 0 || !ctx.nav || !ctx.nav->ready()) return false;
    const Opening& o = B.openings[(size_t)kd];
    float u, v;
    B.toLocal(o.pos.x, o.pos.z, u, v);
    const float on1 = o.nx * B.e1x + o.nz * B.e1z, on2 = o.nx * B.e2x + o.nz * B.e2z;
    if (std::fabs(on2) >= std::fabs(on1)) v = on2 < 0.f ? -0.6f : B.d + 0.6f; else u = on1 > 0.f ? B.w + 0.6f : -0.6f;
    return ctx.nav->nearestWalkableLevel(B.toWorld(u, v, B.y0), 2.5f, B.y0, 0.8f, s);
}

bool BuildingPlay::fortLane(const GameContext& ctx, const Building& B) const {
    if (!ctx.nav || !ctx.nav->ready()) return false;
    const NavGrid& N = *ctx.nav;
    V3 s;
    if (!laneStart(ctx, B, s)) { if (TTZ_DEV_ENV("TTZ_FORT_LANE")) std::printf("lane: no start\n"); return false; }
    const V3 c = B.centre();
    float R = 0.5f * std::hypot(B.w, B.d);
    for (const Building::FortPiece& p : B.fortPieces) R = std::max(R, std::hypot(p.pos.x - c.x, p.pos.z - c.z) + std::max(p.hx, p.hz));
    R += 1.f;
    const float cell = N.cell();
    const int i0 = std::max(0, (int)std::floor((c.x - R - 3.f - N.originX()) / cell)), i1 = std::min(N.width() - 1, (int)std::floor((c.x + R + 3.f - N.originX()) / cell));
    const int j0 = std::max(0, (int)std::floor((c.z - R - 3.f - N.originZ()) / cell)), j1 = std::min(N.height() - 1, (int)std::floor((c.z + R + 3.f - N.originZ()) / cell));
    if (i1 < i0 || j1 < j0) return false;
    const int W = i1 - i0 + 1;
    std::vector<uint8_t> seen((size_t)W * (j1 - j0 + 1), 0);
    auto ctr = [&](int i, int j) { const float x = N.originX() + (i + 0.5f) * cell, z = N.originZ() + (j + 0.5f) * cell; return V3{x, N.surface(x, z), z}; };
    std::vector<std::pair<int, int>> q;
    const int si = (int)std::floor((s.x - N.originX()) / cell), sj = (int)std::floor((s.z - N.originZ()) / cell);
    if (si < i0 || si > i1 || sj < j0 || sj > j1) return false;
    q.push_back({si, sj});
    seen[(size_t)(sj - j0) * W + (si - i0)] = 1;
    for (size_t h = 0; h < q.size(); ++h) {
        const auto [i, j] = q[h];
        const V3 a = ctr(i, j);
        if (std::hypot(a.x - c.x, a.z - c.z) >= R) return true;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                const int ni = i + di, nj = j + dj;
                if ((!di && !dj) || ni < i0 || ni > i1 || nj < j0 || nj > j1) continue;
                uint8_t& m = seen[(size_t)(nj - j0) * W + (ni - i0)];
                if (m) continue;
                const V3 b = ctr(ni, nj);
                if (!N.walkable(b.x, b.z) || !N.walkLine(a, b)) continue;
                m = 1;
                q.push_back({ni, nj});
            }
    }
    if (TTZ_DEV_ENV("TTZ_FORT_LANE")) {   // debug: the flood (a-j reached, 0-9 walkable, K-T not, by height; # obstacle; P piece; h / H in the footprint; S start)
        for (int j = j1; j >= j0; --j) {
            for (int i = i0; i <= i1; ++i) {
                const V3 a = ctr(i, j);
                const int hh = std::clamp((int)std::lround((a.y - B.y0) * 4.f) + 4, 0, 9);
                char ch = seen[(size_t)(j - j0) * W + (i - i0)] ? (char)('a' + hh) : N.walkable(a.x, a.z) ? (char)('0' + hh) : (N.onObstacle(a.x, a.z) ? '#' : (char)('K' + hh));
                if (B.contains(a.x, a.z) && !(ch >= 'a' && ch <= 'j')) ch = N.walkable(a.x, a.z) ? 'h' : 'H';
                for (const Building::FortPiece& p : B.fortPieces) if (p.obstacle != ~0u && inFBox(fortBox(p), a.x, a.z, 0.f)) ch = 'P';
                if (i == si && j == sj) ch = 'S';
                std::putchar(ch);
            }
            std::putchar('\n');
        }
    }
    return false;
}

void BuildingPlay::capture(GameContext& ctx, float dt) {
    SoldierPool& P = *ctx.soldiers;
    const BuildingConfig& bc = ctx.cfg->buildings;
    const std::vector<SoldierContact>* cs = ctx.horde ? &ctx.horde->contacts() : nullptr;
    std::vector<int> contactOf(P.capacity(), -1);
    if (cs)
        for (size_t k = 0; k < cs->size(); ++k) {
            const uint32_t i = (*cs)[k].packedId & 0xFFFFu;
            if (i < P.capacity() && P.used[i] && (P.gen[i] & 0xFFFFu) == ((*cs)[k].packedId >> 16)) contactOf[i] = (int)k;
        }
    // presence: soldiers at an entrance or inside the footprint (garrisoned / entering included)
    std::vector<uint8_t> present(reg_.size(), 0), contested(reg_.size(), 0);
    std::vector<BuildingId> near;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i) || deploying(P.state[i])) continue;
        const V3 p = P.pos[i];
        const float r = bc.captureRadius;
        reg_.inRect(p.x - r, p.z - r, p.x + r, p.z + r, near);
        for (BuildingId id : near) {
            const Building& B = *reg_.get(id);
            if (!B.prepared || !B.supported) continue;
            // R18 #12: any squad standing next to the building (within captureAdjacent of the footprint, ground level) counts,
            // not only at an entrance: the owner's engineers beside a house (door on another side) never captured it
            bool at = P.building[i] == id.v || (B.contains(p.x, p.z, bc.captureAdjacent) && std::fabs(p.y - B.y0) < 2.5f);
            int door = -1;
            for (size_t k = 0; k < B.openings.size() && !at; ++k)
                if (B.openings[k].type == OpeningType::Door && d2D(p, B.openings[k].pos) < r && std::fabs(p.y - B.openings[k].pos.y) < 2.f) { at = true; door = (int)k; }
            if (!at) continue;
            present[id.v] = 1;
            // zombies at the door (exact nearest lists of the soldiers there)
            if (cs && contactOf[i] >= 0) {
                const SoldierContact& c = (*cs)[(size_t)contactOf[i]];
                for (uint32_t k = 0; k < c.nNear; ++k)
                    for (const Opening& o : B.openings)
                        if (o.type == OpeningType::Door && d2D(c.nearPos[k], o.pos) < bc.doorClearRadius && std::fabs(c.nearPos[k].y - o.pos.y) < 2.f) contested[id.v] = 1;
            }
            (void)door;
        }
    }
    block_.assign(reg_.size(), 0);
    for (uint32_t b = 0; b < (uint32_t)reg_.size(); ++b) {
        Building& B = *reg_.get(BuildingId{b});
        if (B.capture == CaptureState::Captured) continue;
        const int forced = b < forced_.size() ? forced_[b] : -1;
        const bool inside = forced >= 0 ? forced > 0 : B.zombiesInside > 0;   // B3b counts (-1 unknown: not simulated -> not blocking)
        if (present[b]) {
            if (contested[b] || inside) { B.capture = CaptureState::Contested; block_[b] = inside ? 1 : 2; }
            else {
                B.capture = CaptureState::Capturing;
                B.captureProgress += dt / std::max(0.1f, bc.captureTime);
                if (B.captureProgress >= 1.f) {
                    B.captureProgress = 1.f;
                    B.capture = CaptureState::Captured;
                    ++stats_.captured;
                    char t[96];
                    std::snprintf(t, sizeof(t), "Building captured · %d floors", (int)B.floors);
                    notice(t, false);
                }
            }
        } else if (B.captureProgress > 0.f) {
            B.captureProgress = std::max(0.f, B.captureProgress - 0.5f * dt / std::max(0.1f, bc.captureTime));
            B.capture = B.captureProgress > 0.f ? CaptureState::Capturing : CaptureState::Unclaimed;
        }
    }
}

void BuildingPlay::approach(GameContext& ctx) {
    SoldierPool& P = *ctx.soldiers;
    const float dt = ctx.dt;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i) || P.post[i] == POST_NONE || structurePost(P.building[i])) continue;   // 14e towers: Structures
        Building* B = reg_.get(BuildingId{P.building[i]});
        if (!B) { P.post[i] = POST_NONE; continue; }
        const BuildingId id{P.building[i]};
        if (P.post[i] == POST_APPROACH) {
            const int door = reg_.nearestEntrance(id, P.pos[i].x, P.pos[i].z);
            if (door < 0) { release(ctx, i); continue; }
            const V3 ex = doorExit(*B, door);
            const SoldierState s = P.state[i];
            const float d = d2D(P.pos[i], ex);
            if ((s == SoldierState::Idle && d < 3.0f) || (s == SoldierState::Moving && d < 1.2f)) {
                if (P.path[i].request && ctx.nav) ctx.nav->cancel(P.path[i].request);
                P.path[i] = PathFollow{};
                P.vel[i] = {};
                P.target[i].active = false;
                P.setState(i, SoldierState::Idle);
                P.post[i] = POST_ENTERING;
                enterT_[i] = 0.f;
                enterFrom_[i] = P.pos[i];
                const Opening& o = B->openings[(size_t)door];
                P.yaw[i] = std::atan2(-o.nx, -o.nz);
                if (ctx.animator) ctx.animator->request(P.anim[i], AnimAction::EnterBuilding);
                else { P.anim[i].requested = AnimAction::EnterBuilding; }
                ++stats_.entered;
            } else if (s == SoldierState::Idle && P.stateTime[i] > 3.f && d >= 3.0f) {
                walkTo(ctx, i, ex);   // interrupted (threat stop) or arrived short: walk on
            }
            continue;
        }
        if (P.post[i] == POST_ENTERING) {
            enterT_[i] += dt;
            const int door = reg_.nearestEntrance(id, enterFrom_[i].x, enterFrom_[i].z);
            const Opening& o = B->openings[(size_t)std::max(0, door)];
            const float t = std::clamp(enterT_[i] / 1.8f, 0.f, 1.f);
            P.pos[i] = enterFrom_[i] + (o.pos - enterFrom_[i]) * t;   // walks into the door; then hidden inside
            P.vel[i] = {};
            if (enterT_[i] >= 2.2f) {
                if (hospitalTrip_[i]) {
                    P.post[i] = POST_INSIDE;
                    P.pos[i] = B->toWorld(B->stairU, B->stairV, B->y0);
                    B->patients.push_back(P.idOf(i));
                    ++stats_.admitted;
                } else {
                    int k = firingSlotOf(*B, i, P);
                    if (k < 0 && (k = pickSlot(ctx, *B)) >= 0) B->firing[(size_t)k].occupant = P.idOf(i);
                    if (k < 0) {   // R18 #14: the whole squad is in; no free position: he waits inside (reserve)
                        P.post[i] = POST_INSIDE;
                        P.pos[i] = B->toWorld(B->stairU, B->stairV, B->y0);
                        P.setState(i, SoldierState::Idle);
                        if (ctx.animator) ctx.animator->request(P.anim[i], AnimAction::Idle);
                        continue;
                    }
                    const FiringPosition& f = B->firing[(size_t)k];
                    P.post[i] = POST_FIRING;
                    P.pos[i] = f.pos;
                    P.yaw[i] = f.yaw;
                    P.home[i] = f.pos;
                    P.homeYaw[i] = f.yaw;
                    // firing point (SoldierPool::firePos = pos + postOut * 0.9): outside the facade / past the roof edge,
                    // so his own building never blocks his sight lines (window posts stand inside the room)
                    P.postOut[i] = V3{std::sin(f.yaw), 0, std::cos(f.yaw)} * (f.outReach / 0.9f);
                    ++stats_.posted;
                }
                P.setState(i, SoldierState::Idle);
                if (ctx.animator) ctx.animator->request(P.anim[i], AnimAction::Idle);
            }
            continue;
        }
        if (P.post[i] == POST_INSIDE && !hospitalTrip_[i]) {   // R18 #14: garrison reserve takes a freed position
            if ((ctx.tick + i) % 15 != 0) continue;
            bool freePos = false;
            for (const FiringPosition& f : B->firing) freePos |= !f.occupant.valid();
            const int k = freePos ? pickSlot(ctx, *B) : -1;
            if (k < 0) continue;
            const FiringPosition& f = B->firing[(size_t)k];
            B->firing[(size_t)k].occupant = P.idOf(i);
            P.post[i] = POST_FIRING;
            P.pos[i] = f.pos; P.yaw[i] = f.yaw; P.home[i] = f.pos; P.homeYaw[i] = f.yaw;
            P.postOut[i] = V3{std::sin(f.yaw), 0, std::cos(f.yaw)} * (f.outReach / 0.9f);
            ++stats_.posted;
            continue;
        }
        if (P.post[i] == POST_FIRING) {   // pinned at the window / roof edge, facing out within the arc
            const int k = firingSlotOf(*B, i, P);
            if (k < 0) { release(ctx, i); continue; }
            const FiringPosition& f = B->firing[(size_t)k];
            P.pos[i] = f.pos;
            P.vel[i] = {};
            const float off = wrapA(P.yaw[i] - f.yaw);
            if (std::fabs(off) > f.arcHalf) P.yaw[i] = wrapA(f.yaw + std::clamp(off, -f.arcHalf, f.arcHalf));
            // garrison ammo stack: an idle soldier refills his reserve (one magazine per second)
            const WeaponStats& w = ctx.cfg->weapon[(int)P.cls[i]];
            int& stock = ammo_[id.v];
            if (stock > 0 && P.state[i] == SoldierState::Idle && P.reserve[i] < w.reserve && (ctx.tick + i) % 30 == 0) {
                const int n = std::min({stock, w.reserve - P.reserve[i], w.magazine});
                P.reserve[i] += n; stock -= n; stats_.ammoIssued += n;
            }
        }
    }
}

void BuildingPlay::hospital(GameContext& ctx, float dt) {
    SoldierPool& P = *ctx.soldiers;
    const BuildingConfig& bc = ctx.cfg->buildings;
    for (uint32_t b = 0; b < (uint32_t)reg_.size(); ++b) {
        Building& B = *reg_.get(BuildingId{b});
        if (B.role != BuildingRole::Hospital || B.patients.empty()) continue;
        for (size_t k = 0; k < B.patients.size();) {
            const SoldierId s = B.patients[k];
            if (!P.valid(s) || !P.alive(s.index)) { B.patients.erase(B.patients.begin() + (long)k); continue; }
            const uint32_t i = s.index;
            const float before = P.health[i];
            P.health[i] = std::min(P.maxHealth[i], P.health[i] + bc.healRate * dt);
            stats_.healed += P.health[i] - before;
            if (P.health[i] >= bc.dischargeFraction * P.maxHealth[i]) {
                release(ctx, i);   // erases him from B.patients
                ++stats_.discharged;
                P.wounded[i] = 0;
                // back to the squad: its anchor (last order / landing point)
                const Squad* sq = ctx.squads ? ctx.squads->get(P.squad[i]) : nullptr;
                if (sq && sq->hasAnchor) walkTo(ctx, i, sq->anchor);
                notice("A soldier left the hospital and rejoins his squad", false);
                continue;
            }
            ++k;
        }
    }
}

void BuildingPlay::breachFallback(GameContext& ctx, float dt) {
    // CPU fallback until B3b drives breaching on the GPU: zombies from the coarse field at a barricaded door damage it
    if (!ctx.horde) return;
    const ZombieField& f = ctx.horde->field();
    if (!f.tilesX || f.tileSize <= 0.f) return;
    const BuildingConfig& bc = ctx.cfg->buildings;
    for (uint32_t b = 0; b < (uint32_t)reg_.size(); ++b) {
        Building& B = *reg_.get(BuildingId{b});
        if (B.zombiesInside >= 0) continue;   // B3b simulates this building
        // door indices (ascending) cached per building: openings only change when the registry prepares the building
        // (doors replaced, windows / hatch appended), which changes its size or the prepared flag
        if (doorCache_.size() < reg_.size()) doorCache_.resize(reg_.size());
        DoorCache& dc = doorCache_[b];
        if (!dc.valid || dc.size != B.openings.size() || dc.prepared != B.prepared) {
            dc.doors.clear();
            for (size_t k = 0; k < B.openings.size(); ++k)
                if (B.openings[k].type == OpeningType::Door) dc.doors.push_back((uint16_t)k);
            dc.size = B.openings.size(); dc.prepared = B.prepared; dc.valid = true;
        }
        for (const uint16_t k : dc.doors) {
            const Opening& o = B.openings[k];
            if (o.open()) continue;
            const int ti = (int)std::floor((o.pos.x - f.originX) / f.tileSize), tj = (int)std::floor((o.pos.z - f.originZ) / f.tileSize);
            if (ti < 0 || tj < 0 || ti >= (int)f.tilesX || tj >= (int)f.tilesZ) continue;
            const ZombieFieldTile& t = f.tiles[(size_t)tj * f.tilesX + (size_t)ti];
            int n = 0;
            for (uint32_t s = 0; s < t.samples; ++s) n += d2D(t.pos[s], o.pos) < 1.6f ? 1 : 0;
            if (!n) continue;
            if (reg_.damageBarricade(BuildingId{b}, k, (float)n * bc.breachDps * dt)) {
                ++stats_.breached;
                notice("A barricade was breached", true);
            }
        }
    }
}

void BuildingPlay::preCombat(const GameContext& ctx) {
    const SoldierPool& P = *ctx.soldiers;
    hpBefore_.resize(P.capacity());
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) hpBefore_[i] = P.used[i] ? P.health[i] : 0.f;
}

void BuildingPlay::postCombat(GameContext& ctx) {
    SoldierPool& P = *ctx.soldiers;
    const float scale = ctx.cfg->buildings.nestDamageScale;
    for (uint32_t i = 0; i < (uint32_t)P.capacity() && i < hpBefore_.size(); ++i) {
        if (!P.used[i] || P.post[i] != POST_FIRING || P.health[i] >= hpBefore_[i]) continue;
        const Building* B = reg_.get(BuildingId{P.building[i]});
        const int k = B ? firingSlotOf(*B, i, P) : -1;
        if (k >= 0 && B->firing[(size_t)k].nest) P.health[i] = hpBefore_[i] - (hpBefore_[i] - P.health[i]) * scale;
    }
}

} // namespace ttz::game
