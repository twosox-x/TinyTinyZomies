// B3a building gameplay: capture, roles, garrison posts, hospital, barricades. See BuildingPlay.h.
#include "game/BuildingPlay.h"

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
    if (B->capture != CaptureState::Captured) { msg = "Capture it first: send a squad to an entrance"; return false; }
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
    B->capacity = role == BuildingRole::Hospital ? bc.hospitalBeds : (int)B->firing.size();
    char t[128];
    std::snprintf(t, sizeof(t), "%s ready · %d %s", roleName(role), B->capacity, role == BuildingRole::Hospital ? "beds" : "positions");
    msg = t;
    return true;
}

bool BuildingPlay::garrison(GameContext& ctx, SquadId sqId, BuildingId id, std::string& msg) {
    Building* B = reg_.get(id);
    Squad* sq = ctx.squads ? ctx.squads->get(sqId) : nullptr;
    if (!B || !sq) { msg = "Select a squad first"; return false; }
    if (B->role != BuildingRole::Garrison) { msg = "Not a garrison"; return false; }
    SoldierPool& P = *ctx.soldiers;
    int assigned = 0;
    for (const SoldierId& m : sq->members) {
        if (!P.valid(m) || !P.alive(m.index) || deploying(P.state[m.index])) continue;
        const uint32_t i = m.index;
        if (P.post[i] != POST_NONE) continue;
        const int slot = pickSlot(ctx, *B);   // windows facing the threats first, spread over the facades

        if (slot < 0) break;
        B->firing[(size_t)slot].occupant = m;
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
    if (!assigned) { msg = "No free positions"; return false; }
    char t[96];
    std::snprintf(t, sizeof(t), "%d soldiers moving in", assigned);
    msg = t;
    return true;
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

// Entrance sandbag Us (L2+: beside each door, the doorway clear) and the L3 slit-wall perimeter (3 m out along every
// facade with an entrance, a gap on each door axis). Each piece is kept at the first candidate whose footprint is
// clear: walkable NavGrid cells at its base height, outside other buildings, no parked vehicle within 0.3 m, not over
// an accepted piece or a doorway. Candidates: as designed, closer to the facade (lot side), further out, shifted
// along the facade, rotated 90 deg, then a 0.6-scale (shorter) piece. Accepted pieces are stamped as obstacles.
void BuildingPlay::placeFortPieces(GameContext& ctx, Building& B) {
    if (B.fortLevel >= B.defence) return;
    if (resident) {   // the baked height grid must be streamed around the lot (+8 m), else defer (pending; tick retries)
        float x0 = 1e9f, z0 = 1e9f, x1 = -1e9f, z1 = -1e9f;
        for (int k = 0; k < 4; ++k) {
            const V3 p = B.toWorld((k & 1) ? B.w + 8.f : -8.f, (k & 2) ? B.d + 8.f : -8.f, B.y0);
            x0 = std::min(x0, p.x); z0 = std::min(z0, p.z); x1 = std::max(x1, p.x); z1 = std::max(z1, p.z);
        }
        if (!resident(x0, z0, x1, z1)) return;
    }
    struct Box { float cx, cz, hx, hz, c, s; };
    auto boxOf = [](const Building::FortPiece& p) {
        const float c = std::cos(p.yaw), s = std::sin(p.yaw), oz = p.kind == 1 ? 0.25f * p.scale : p.kind == 4 ? 0.05f * p.scale : p.kind == 6 ? 0.025f : 0.f;   // slit: back face at z = 0; reinforced wall: z -0.6..0.7; container
        const float ox = p.kind == 6 ? -0.425f : 0.f;   // container_supply: x -4..3.15
        return Box{p.pos.x + s * oz + c * ox, p.pos.z + c * oz - s * ox, p.hx, p.hz, c, s};
    };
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
                for (const Opening& o : B.openings) {   // doorway corridor: 1.5 m out, door width + 0.3 m
                    if (o.type != OpeningType::Door || noDoorway) continue;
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
        for (const Building::FortPiece& q : B.fortPieces) {   // >= 0.15 m from every placed piece (separating axes)
            const Box o = boxOf(q);
            const float ax[4][2] = {{b.c, -b.s}, {b.s, b.c}, {o.c, -o.s}, {o.s, o.c}};
            bool sep = false;
            for (const auto& a : ax) {
                auto rad = [&](const Box& k) { return k.hx * std::fabs(a[0] * k.c - a[1] * k.s) + k.hz * std::fabs(a[0] * k.s + a[1] * k.c); };
                if (std::fabs((o.cx - b.cx) * a[0] + (o.cz - b.cz) * a[1]) > rad(b) + rad(o) + 0.15f) { sep = true; break; }
            }
            if (!sep) { ++why[4]; return false; }
        }
        if (carNear && carNear(b.cx, b.cz, std::max(b.hx, b.hz) + 0.3f)) { ++why[5]; return false; }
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
    // ---- owner round 16: continuous sandbag walls (approved fort_slit_wall, 2 m x 0.5 m x 1.2 m) tiled end to end
    // along the facades, kWallOff m out from the footprint edge, a gap at every door (door width + 2 x 0.7 m). Pieces
    // 2.02 m apart (2 cm joints: no coplanar overlap); the remainder of a run is one shortened piece (xz scale >= 0.4,
    // height kept). A blocked piece (car, street furniture, building, unwalkable) is trimmed: two half pieces in its
    // slot, each kept only where clear. L1: one piece each side of every door gap; L2: the whole run on every facade
    // with an entrance; L3: every facade (blocked stretches drop out) + a blast baffle in front of each door gap + a
    // small warm work light (kind 2) on the wall beside the main door.
    const float ax[4][2] = {{-B.e2x, -B.e2z}, {B.e1x, B.e1z}, {B.e2x, B.e2z}, {-B.e1x, -B.e1z}};
    auto sideOfN = [&](float nx, float nz) {
        int best = 0; float bd = -2.f;
        for (int k = 0; k < 4; ++k) { const float dd = nx * ax[k][0] + nz * ax[k][1]; if (dd > bd) { bd = dd; best = k; } }
        return best;
    };
    float kWallOff = 1.0f;   // the current line's offset from the footprint edge (localAt)
    // local (u, v) for side k at position s along it, kWallOff out
    auto localAt = [&](int k, float s, float& u, float& v) {
        if (k == 0) { u = s; v = -kWallOff; } else if (k == 2) { u = B.w - s; v = B.d + kWallOff; }
        else if (k == 1) { u = B.w + kWallOff; v = s; } else { u = -kWallOff; v = B.d - s; }
    };
    auto sAlongK = [&](int k, float x, float z) {
        float u, v;
        B.toLocal(x, z, u, v);
        return k == 0 ? u : k == 2 ? B.w - u : k == 1 ? v : B.d - v;
    };
    struct Gap { float s0, s1; };
    std::vector<Gap> gaps[4];
    unsigned doorSides = 0;
    // doctrine (owner round 16): ONE kept entrance (keptDoor: the first door), every other door sealed (sandbags in the
    // doorway, BuildingPlay::fortify) with crates piled in front; the perimeter has a single gate aligned with the kept door
    const int kd = keptDoor(B);
    int keptK = -1;
    float keptS = 0.f, keptHW = 0.6f;
    if (kd >= 0) {
        const Opening& o = B.openings[(size_t)kd];
        keptK = sideOfN(o.nx, o.nz);
        keptS = sAlongK(keptK, o.pos.x, o.pos.z);
        keptHW = 0.5f * std::max(o.width, 1.2f);
        gaps[keptK].push_back({keptS - keptHW - 1.2f, keptS + keptHW + 1.2f});   // gate: door width + 2 x 1.2 m
        doorSides |= 1u << keptK;
    }
    for (int k = 0; k < 4; ++k) std::sort(gaps[k].begin(), gaps[k].end(), [](const Gap& a, const Gap& b) { return a.s0 < b.s0; });
    // small free-standing props (kind 0 sandbag U nest, kind 3 crate): clearance checked like the walls, stamped
    auto smallPiece = [&](uint8_t kind, float x, float z, float yaw, float sc) {
        Building::FortPiece p;
        p.kind = kind; p.scale = sc; p.sy = sc; p.yaw = yaw;
        if (kind == 0) { p.hx = 1.3f * sc; p.hz = 0.9f * sc; p.top = 0.9f * sc; }
        else { p.hx = 0.55f * sc; p.hz = 0.35f * sc; p.top = 0.65f * sc; }
        p.pos = {x, ground(x, z, B.y0), z};
        if (!clear(p)) return false;
        if (addObstacle) p.obstacle = addObstacle(p.pos.x, p.pos.z, p.hx, p.hz, p.yaw, p.pos.y + p.top);
        B.fortPieces.push_back(p);
        return true;
    };
    // heavy pieces (owner round 16 iteration 3): the approved B2 wall_reinforced_straight (4 m x 1.3 m x 2.3 m, kind 4)
    // and wall_reinforced_corner posts (1.2 m, kind 5), placed in the building frame: (u, v) = centre of the piece,
    // yaw out of side k. Length l <= 4 m (xz scale l / 4, height kept). Base = the lowest ground under its ends.
    auto heavy = [&](int k, float u, float v, float l, uint8_t kind, bool dry) {
        Building::FortPiece p;
        p.kind = kind; p.yaw = std::atan2(ax[k][0], ax[k][1]);
        if (kind == 4) { p.scale = l / 4.f; p.sy = 1.f; p.hx = 2.f * p.scale; p.hz = 0.65f * p.scale; p.top = 2.3f; }
        else if (kind == 1) { p.scale = std::min(1.f, l / 2.f); p.sy = 1.f; p.hx = 0.5f * l; p.hz = 0.25f * p.scale; p.top = 1.2f; }   // sandbag (back face on the line)
        else { p.scale = 1.f; p.sy = 1.f; p.hx = 0.6f; p.hz = 0.6f; p.top = 2.5f; }
        const V3 c = B.toWorld(u, v, B.y0);
        const float oz = kind == 4 ? 0.05f * p.scale : 0.f;
        const float x = c.x - ax[k][0] * oz, z = c.z - ax[k][1] * oz;
        const float tx = ax[k][1], tz = -ax[k][0];
        // the baked ground (never a fort piece / car stamped into the live grids, whose NavGrid patch can lag a removal)
        auto gnd = [&](float gx, float gz, float def) { return bakedTop ? bakedTop(gx, gz) : ground(gx, gz, def); };
        float y = gnd(x, z, B.y0);
        for (int e = -1; e <= 1; e += 2) y = std::min(y, gnd(x + tx * p.hx * (float)e, z + tz * p.hx * (float)e, y));
        p.pos = {x, y, z};
        wallMode = heavyMode = true;
        int before[7];
        std::copy(why, why + 7, before);
        const bool ok = clear(p);
        wallMode = heavyMode = false;
        if (std::getenv("TTZ_FORT_DEBUG2") && kind == 1 && !dry) {
            int r = -1;
            for (int q = 0; q < 7; ++q) if (why[q] != before[q]) r = q;
            float pu, pv;
            B.toLocal(p.pos.x, p.pos.z, pu, pv);
            std::printf("  sandbag k%d u %.1f v %.1f l %.2f y %.2f -> %s\n", k, pu, pv, l, p.pos.y, ok ? "ok" : r == 0 ? "ground" : r == 1 ? "building" : r == 2 ? "doorway" : r == 3 ? "furniture" : r == 4 ? "piece" : r == 5 ? "car" : "top");
        }
        if (!ok || dry) return ok;
        const Box b = boxOf(p);
        if (addObstacle) p.obstacle = addObstacle(b.cx, b.cz, b.hx, b.hz, p.yaw, p.pos.y + p.top);
        B.fortPieces.push_back(p);
        return true;
    };
    // a straight heavy run on side k, centre line D m out, from s0 to s1 along the side: 4 m pieces end to end (2 cm
    // joints); where a piece would hit a car / building / pole it is shortened (0.25 m steps, >= 1 m) to end flush
    // against it, and the run resumes right after the obstacle
    // kind 4: reinforced pieces (4 m max, centre line D out); kind 1: sandbag pieces (2 m max, back face D out).
    // Returns the length laid (dry: what would be laid; pieces of a dry run do not block each other).
    auto heavyRun = [&](int k, float D, float s0, float s1, uint8_t kind = 4, bool dry = false) {
        kWallOff = D;
        const float lmax = kind == 4 ? 4.f : 2.f;
        float s = s0, laid = 0.f;
        while (s < s1 - 0.99f) {
            bool placed = false;
            for (float l = std::min(lmax, s1 - s); l >= 0.99f && !placed; l -= 0.25f) {
                float u, v;
                kWallOff = D;
                localAt(k, s + 0.5f * l, u, v);
                if (heavy(k, u, v, l, kind, dry)) { s += l + 0.02f; laid += l; placed = true; }
            }
            if (!placed) s += 0.25f;
        }
        return laid;
    };
    auto sideLen = [&](int k) { return (k & 1) ? B.d : B.w; };
    if (B.defence >= 1 && B.fortLevel < 1) {
        // L1 kill zone at the kept entrance: a double-L chicane of reinforced walls (2.3 m). Wall A 1.52-2.82 m out from
        // the low side of the door to just past its high side, closed to the facade on the low side by a corner post;
        // wall B 4.06-5.36 m out from just before the door to well past it, its high end closed back to A's line by a
        // post. The way in: along the 1.2 m lane between A and B from the low side, round A's high end, back along the
        // facade to the door - a serpentine under the window posts above the door.
        if (keptK >= 0) {
            noDoorway = true;
            const float hw = keptHW, sA0 = keptS - hw - 2.6f, sA1 = keptS + hw + 0.6f, sB0 = keptS - hw - 0.6f, sB1 = keptS + hw + 2.6f;
            float u, v;
            heavyRun(keptK, 2.17f, sA0, sA1);
            kWallOff = 0.9f; localAt(keptK, sA0 + 0.6f, u, v); heavy(keptK, u, v, 0.f, 5, false);
            heavyRun(keptK, 4.71f, sB0, sB1);
            kWallOff = 3.44f; localAt(keptK, sB1 - 0.6f, u, v); heavy(keptK, u, v, 0.f, 5, false);
            noDoorway = false;
        }
        // sealed doors: crates piled in front of the sandbagged doorway (two, side by side, 0.6 m out)
        for (size_t q = 0; q < B.openings.size(); ++q) {
            const Opening& o = B.openings[q];
            if (o.type != OpeningType::Door || (int)q == kd) continue;
            const float tx = o.nz, tz = -o.nx, yaw = std::atan2(o.nx, o.nz);
            for (int sd = -1; sd <= 1; sd += 2) {
                const float a = 0.33f * (float)sd, out = 0.3f + 0.6f;
                const bool ok = smallPiece(3, o.pos.x + o.nx * out + tx * a, o.pos.z + o.nz * out + tz * a, yaw, 0.55f);
                if (ok && sd < 0) {   // a third crate piled on the first, turned a little (sits on its top face: no obstacle)
                    Building::FortPiece top = B.fortPieces.back();
                    top.pos.y += top.top; top.yaw += 0.25f; top.scale = top.sy = 0.5f; top.obstacle = ~0u;
                    top.hx = top.hz = 0.f;   // not a footprint (the crate below holds the ground)
                    B.fortPieces.push_back(top);
                }
            }
        }
    }
    if (B.defence >= 2 && B.fortLevel < 2 && keptK >= 0) {
        // L2: a sandbag nest by the facade on the high side of the door, covering the serpentine's last turn
        float u, v;
        kWallOff = 0.95f;
        localAt(keptK, keptS + keptHW + 1.9f, u, v);
        const V3 w = B.toWorld(u, v, B.y0);
        smallPiece(0, w.x, w.z, std::atan2(ax[keptK][0], ax[keptK][1]), 0.6f);
    }
    if (B.defence >= 3 && B.fortLevel < 3) {
        // L3 perimeter: ONE closed rectangle of reinforced walls 7.5 m out (it may take the parking lane / road), corner
        // posts at the four corners, a single 3 m gate aligned with the chicane's mouth. Parked cars, poles and
        // neighbouring buildings in the line become part of it (pieces end flush against them, never through them).
        constexpr float D = 7.5f, kYardMin = 0.5f;   // yard laid on < 50 % of its length: facade-line defence
        // narrow blocks: when the yard would be mostly gaps (< 60 % of its length laid in a dry run), the defence moves
        // onto the facade line instead: a continuous chest-high sandbag wall 0.5 m out along every frontage with ONE gap
        // (the chicane's span at the kept door), the sealed doors behind it; each run is carried up to 6 m past the
        // building's corners with reinforced pieces, closing the alley / side passage to the neighbour (they stop flush
        // against the neighbour, a car or a pole).
        float want = 0.f, got = 0.f;
        for (int k = 0; k < 4; ++k) { const float r1 = sideLen(k) + 2.f * D - 1.24f; want += r1; got += heavyRun(k, D, -D + 0.62f, sideLen(k) + D - 0.62f, 4, true); }
        const bool narrow = got < kYardMin * want;
        if (std::getenv("TTZ_FORT_DEBUG")) std::printf("fort yard: %.0f of %.0f m (%s)\n", got, want, narrow ? "facade line" : "yard");
        if (narrow) {
            // no room for the serpentine either: the L1 chicane (reinforced pieces) and the L2 nest are taken down and the
            // entrance becomes a compact sandbag baffle 1.6 m in front of the door gap (door + 1.6 m wide; one goes in
            // round either end, 0.6 m between the line and the baffle)
            std::vector<Building::FortPiece> keep;
            for (const Building::FortPiece& p : B.fortPieces)
                if (p.kind == 4 || p.kind == 5 || p.kind == 0) { if (removeObstacle && p.obstacle != ~0u) removeObstacle(p.obstacle); }
                else keep.push_back(p);
            B.fortPieces.swap(keep);
            noDoorway = true;
            float laidK[4] = {0, 0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                // the line's offset: 0.5 / 0.8 m, the one laying the most (dry run; ties: the closest)
                auto lay = [&](float off, bool dry) {
                    if (k != keptK) return heavyRun(k, off, 0.f, sideLen(k), 1, dry);
                    return heavyRun(k, off, 0.f, keptS - keptHW - 0.3f, 1, dry) + heavyRun(k, off, keptS + keptHW + 0.3f, sideLen(k), 1, dry);   // gap: the door
                };
                float best = 0.5f, bl = -1.f;
                for (float off : {0.5f, 0.8f, 1.1f}) { const float l = lay(off, true); if (l > bl + 0.5f) { bl = l; best = off; } }
                laidK[k] = lay(best, false);
                if (k == keptK) heavyRun(k, best + 1.1f, keptS - keptHW - 0.8f, keptS + keptHW + 0.8f, 1);   // the baffle
                if (laidK[k] > 0.5f * sideLen(k)) {   // a real frontage: close the passages past both corners
                    heavyRun(k, best + 0.65f, -6.f, -0.1f);
                    heavyRun(k, best + 0.65f, sideLen(k) + 0.1f, sideLen(k) + 6.f);
                }
            }
            noDoorway = false;
        }
        else for (int k = 0; k < 4; ++k) {
            const float r0 = -D + 0.62f, r1 = sideLen(k) + D - 0.62f;
            if (k == keptK) {
                const float g0 = keptS - keptHW - 3.2f, g1 = keptS - keptHW - 0.2f;
                heavyRun(k, D, r0, g0);
                heavyRun(k, D, g1, r1);
            } else heavyRun(k, D, r0, r1);
        }
        for (int k = 0; k < 4 && !narrow; ++k) {   // corner posts (the corner at the start of side k's run)
            float u, v;
            kWallOff = D;
            localAt(k, -D, u, v);
            heavy(k, u, v, 0.f, 5, false);
        }
        // corner strongpoints inside the yard: a supply container (approved, 7.2 x 4.5 x 2.6 m) laid along the wall from
        // each corner when it fits, else a sandbag nest facing out diagonally; a crate stack beside it (yard clutter)
        for (int k = 0; k < 4 && !narrow; ++k) {
            float u, v;
            const float yaw = std::atan2(ax[k][0], ax[k][1]);
            kWallOff = D - 0.65f - 0.2f - 2.225f;
            localAt(k, -D + 0.62f + 0.3f + 3.575f, u, v);
            const V3 cw = B.toWorld(u, v, B.y0);
            Building::FortPiece ct;
            ct.kind = 6; ct.scale = 1.f; ct.sy = 1.f; ct.yaw = yaw; ct.hx = 3.575f; ct.hz = 2.225f; ct.top = 2.6f;
            const float cc = std::cos(yaw), sn = std::sin(yaw);
            ct.pos = {cw.x - (sn * 0.025f + cc * -0.425f), 0.f, cw.z - (cc * 0.025f - sn * -0.425f)};
            ct.pos.y = ground(cw.x, cw.z, B.y0);
            wallMode = heavyMode = true;
            const bool ok = clear(ct);
            wallMode = heavyMode = false;
            if (ok) {
                const Box b = boxOf(ct);
                if (addObstacle) ct.obstacle = addObstacle(b.cx, b.cz, b.hx, b.hz, ct.yaw, ct.pos.y + ct.top);
                B.fortPieces.push_back(ct);
            } else {
                kWallOff = D - 2.3f;
                localAt(k, -D + 2.3f, u, v);
                const V3 w = B.toWorld(u, v, B.y0);
                const int k2 = (k + 3) & 3;   // the previous side: the corner's other wall
                smallPiece(0, w.x, w.z, std::atan2(ax[k][0] + ax[k2][0], ax[k][1] + ax[k2][1]), 1.f);
            }
            kWallOff = D - 1.6f;
            localAt(k, -D + 9.0f, u, v);
            const V3 w2 = B.toWorld(u, v, B.y0);
            smallPiece(3, w2.x, w2.z, yaw + 0.3f, 0.8f);
        }
        // work light: a small warm lamp on the wall piece nearest the kept entrance (not an obstacle, never a collider)
        for (size_t q = 0; q < B.openings.size(); ++q) {
            const Opening& o = B.openings[q];
            if (o.type != OpeningType::Door || (int)q != kd) continue;   // the kept entrance (gate + kill zone)
            const Building::FortPiece* best = nullptr;
            float bd = 8.0f;
            for (const Building::FortPiece& p : B.fortPieces) {
                if ((p.kind != 1 && p.kind != 4) || p.scale < 0.3f) continue;
                const float d = std::hypot(p.pos.x - o.pos.x, p.pos.z - o.pos.z);
                if (d < bd) { bd = d; best = &p; }
            }
            if (!best) {   // no wall piece near the door: a slightly larger lamp on the ground beside the doorway
                const float tx = o.nz, tz = -o.nx;
                for (int sd = 1; sd >= -1; sd -= 2) {
                    const float off = (0.5f * o.width + 0.45f) * (float)sd;
                    const float x = o.pos.x + o.nx * 0.6f + tx * off, z = o.pos.z + o.nz * 0.6f + tz * off;
                    const float y = ground(x, z, o.pos.y);
                    bool flat = !bakedTop || std::fabs(bakedTop(x, z) - y) < 0.1f;
                    for (int q = 0; q < 4 && flat && bakedTop; ++q)
                        flat = std::fabs(bakedTop(x + ((q & 1) ? 0.3f : -0.3f), z + ((q & 2) ? 0.3f : -0.3f)) - y) < 0.1f;
                    if (B.contains(x, z) || !flat) continue;
                    Building::FortPiece L;
                    L.kind = 2; L.scale = 0.55f; L.sy = 0.55f; L.yaw = std::atan2(o.nx, o.nz);
                    L.pos = {x, y, z};
                    B.fortPieces.push_back(L);
                    break;
                }
                continue;
            }
            const float c = std::cos(best->yaw), sn = std::sin(best->yaw);
            // the end of the piece nearest the door, 0.3 m in from the end, centred on its depth
            const float ex = c, ez = -sn;   // piece's local +x in world
            const float side = (o.pos.x - best->pos.x) * ex + (o.pos.z - best->pos.z) * ez > 0.f ? 1.f : -1.f;
            const float lx = side * (best->hx - 0.3f), lz = (best->kind == 4 ? 0.05f : 0.25f) * best->scale;
            Building::FortPiece L;
            L.kind = 2; L.scale = 0.45f; L.sy = 0.45f; L.yaw = best->yaw;
            L.pos = {best->pos.x + lx * c + lz * sn, best->pos.y + best->top, best->pos.z - lx * sn + lz * c};
            B.fortPieces.push_back(L);
        }
    }
    if (std::getenv("TTZ_FORT_DEBUG"))
        std::printf("fort L%d: %zu pieces; rejected nav %d building %d doorway %d furniture %d piece %d car %d top %d\n", (int)B.defence, B.fortPieces.size(),
                    why[0], why[1], why[2], why[3], why[4], why[5], why[6]);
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
    for (BuildingId id : c) {
        const Building& B = *reg_.get(id);
        if (B.role != BuildingRole::Hospital || B.capture != CaptureState::Captured) continue;
        int load = (int)B.patients.size();
        for (uint32_t k = 0; k < (uint32_t)P.capacity(); ++k) load += (P.used[k] && P.building[k] == id.v && P.post[k] == POST_APPROACH) ? 1 : 0;
        if (load >= bc.hospitalBeds) continue;
        const float d = d2D(p, B.centre());
        if (d < bd) { bd = d; best = id; }
    }
    if (!best.valid()) return false;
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
    for (uint32_t b = 0; b < (uint32_t)reg_.size(); ++b)   // deferred fort pieces (lot not streamed when fortified)
        if (Building* B = reg_.get(BuildingId{b}); B && B->fortLevel < B->defence) placeFortPieces(ctx, *B);
    capture(ctx, dt);
    approach(ctx);
    hospital(ctx, dt);
    breachFallback(ctx, dt);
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
            bool at = P.building[i] == id.v || B.contains(p.x, p.z, 0.5f);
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
    for (uint32_t b = 0; b < (uint32_t)reg_.size(); ++b) {
        Building& B = *reg_.get(BuildingId{b});
        if (B.capture == CaptureState::Captured) continue;
        const int forced = b < forced_.size() ? forced_[b] : -1;
        const bool inside = forced >= 0 ? forced > 0 : B.zombiesInside > 0;   // B3b counts (-1 unknown: not simulated -> not blocking)
        if (present[b]) {
            if (contested[b] || inside) B.capture = CaptureState::Contested;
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
                    const int k = firingSlotOf(*B, i, P);
                    if (k < 0) { release(ctx, i); continue; }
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
        for (size_t k = 0; k < B.openings.size(); ++k) {
            const Opening& o = B.openings[k];
            if (o.type != OpeningType::Door || o.open()) continue;
            const int ti = (int)std::floor((o.pos.x - f.originX) / f.tileSize), tj = (int)std::floor((o.pos.z - f.originZ) / f.tileSize);
            if (ti < 0 || tj < 0 || ti >= (int)f.tilesX || tj >= (int)f.tilesZ) continue;
            const ZombieFieldTile& t = f.tiles[(size_t)tj * f.tilesX + (size_t)ti];
            int n = 0;
            for (uint32_t s = 0; s < t.samples; ++s) n += d2D(t.pos[s], o.pos) < 1.6f ? 1 : 0;
            if (!n) continue;
            if (reg_.damageBarricade(BuildingId{b}, (uint16_t)k, (float)n * bc.breachDps * dt)) {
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
