// GAME_DESIGN 14f vehicles, App side: obstacles, HUD card + selection actions, commands, drawing (approved Humvee
// props from assets/military/vehicles.*, parts posed by the VehicleSim body / wheels / doors), script verbs / metrics.
#include "app/App.h"
#include "audio/Audio.h"
#include "game/GameScript.h"
#include "game/GameUI.h"
#include "game/GameWorld.h"
#include "game/GunHumvee.h"   // [GUN HUMVEE ASSETS]
#include "game/Logistics.h"
#include "game/NavGrid.h"
#include "game/Vehicles.h"
#include "lab/MilitaryRenderer.h"
#include "render/TimeOfDay.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ttz::game {
namespace {
constexpr float kPi = 3.14159265f;
float fa(const std::vector<std::string>& a, size_t k, float def = 0.f) { return k < a.size() ? (float)std::atof(a[k].c_str()) : def; }
const Squad* squadNo(const GameContext& ctx, int n) {
    if (!ctx.squads || n < 1 || n > (int)ctx.squads->squads.size()) return nullptr;
    return &ctx.squads->squads[(size_t)n - 1];
}
V3 ground(GameWorld& w, float x, float z) {
    const NavGrid* nav = w.context().nav;
    return {x, nav && nav->ready() ? nav->surface(x, z) : 0.f, z};
}

// ---- quaternions (x, y, z, w)
struct Q { float x = 0, y = 0, z = 0, w = 1; };
Q qmul(Q a, Q b) { return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                           a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z}; }
Q qaxis(float ax, float ay, float az, float ang) { const float s = std::sin(0.5f * ang); return {ax * s, ay * s, az * s, std::cos(0.5f * ang)}; }
V3 qrot(Q q, V3 v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t{2.f * (u.y * v.z - u.z * v.y), 2.f * (u.z * v.x - u.x * v.z), 2.f * (u.x * v.y - u.y * v.x)};
    return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y), v.y + q.w * t.y + (u.z * t.x - u.x * t.z), v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
}
Q qeulerXYZ(float x, float y, float z) { return qmul(qmul(qaxis(1, 0, 0, x), qaxis(0, 1, 0, y)), qaxis(0, 0, 1, z)); }   // R = Rx Ry Rz
uint16_t toHalf(float f) {
    uint32_t b; std::memcpy(&b, &f, 4);
    const uint32_t s = (b >> 16) & 0x8000u; int e = (int)((b >> 23) & 0xFF) - 127 + 15; uint32_t m = b & 0x7FFFFFu;
    if (e <= 0) return (uint16_t)s;
    if (e >= 31) return (uint16_t)(s | 0x7C00u);
    return (uint16_t)(s | ((uint32_t)e << 10) | (m >> 13));
}

struct HumveeProps {
    bool init = false;
    int variant[3] = {-1, -1, -1}, chute[4] = {-1, -1, -1, -1};
    struct Part { int model = -1; V3 pivot; int role = 0; int index = 0; };   // role 0 body, 1 door, 2 wheel, 3 hatch, 4 arm
    std::vector<Part> parts[3];
};
HumveeProps g_hv;

std::string partName(const MilitaryLibrary& lib, int m) {
    if (m < 0 || m >= (int)lib.models.size()) return {};
    const std::string& n = lib.models[(size_t)m].name;
    const size_t s = n.rfind('/');
    return s == std::string::npos ? n : n.substr(s + 1);
}
void resolve(MilitaryRenderer& mil) {
    if (g_hv.init) return;
    g_hv.init = true;
    const char* names[3] = {"humvee_clean", "humvee_damaged", "humvee_wreck"};
    const MilitaryLibrary& lib = mil.library();
    for (int d = 0; d < 3; ++d) {
        g_hv.variant[d] = mil.findProp(names[d]);
        if (g_hv.variant[d] < 0) continue;
        for (const auto& [m, pv] : lib.props[(size_t)g_hv.variant[d]].parts) {
            HumveeProps::Part p; p.model = m; p.pivot = {pv[0], pv[1], pv[2]};
            const std::string n = partName(lib, m);
            static const char* doors[4] = {"doorFL", "doorFR", "doorRL", "doorRR"};
            static const char* wheels[4] = {"wheelFL", "wheelFR", "wheelRL", "wheelRR"};
            for (int k = 0; k < 4; ++k) { if (n == doors[k]) { p.role = 1; p.index = k; } if (n == wheels[k]) { p.role = 2; p.index = k; } }
            if (n == "hatch") p.role = 3;
            if (n.rfind("arm", 0) == 0) p.role = 4;
            g_hv.parts[d].push_back(p);
        }
    }
    for (int k = 0; k < 4; ++k) { char b[32]; std::snprintf(b, sizeof(b), "humvee_chute%d", k); g_hv.chute[k] = mil.findProp(b); }
    SDL_Log("vehicles: humvee props %d/%d/%d, chutes %d", g_hv.variant[0], g_hv.variant[1], g_hv.variant[2], g_hv.chute[0]);
}

// ---- [GUN HUMVEE ASSETS] R20 gun Humvee props (humvee_gun_*): same part roles as the plain Humvee (no hatch) plus
// role 5 turret (parent body), 6 gun (parent turret); turret geometry from vehicles.json "humvee_gun".turret.
GunHumveeGeom g_gunGeom;
HumveeProps g_ghv;
struct GunTestPose { float yaw = 0.f, pitch = 0.f, recoil = 0.f; };
uint64_t g_turretTracersDrawn = 0;   // R21: turret tracers handed to the renderer (metric turret_tracers_drawn)
GunTestPose g_gunTest;   // TEST HOOK (`gunpose`): pose drawn for kind == 1 vehicles until gameplay supplies its own
void resolveGun(MilitaryRenderer& mil) {
    if (g_ghv.init) return;
    g_ghv.init = true;
    const MilitaryLibrary& lib = mil.library();
    if (const MilVehicleDef* d = lib.findVehicle("humvee_gun"); d && d->hasTurret) {
        g_gunGeom.ringCentre = d->ringCentre; g_gunGeom.trunnion = d->trunnion; g_gunGeom.muzzle = d->muzzle; g_gunGeom.gunnerFeet = d->gunnerFeet;
        g_gunGeom.gunMinPitch = d->gunMinPitch; g_gunGeom.gunMaxPitch = d->gunMaxPitch; g_gunGeom.rpm = d->rpm; g_gunGeom.fromAssets = true;
    }
    const char* names[3] = {"humvee_gun_clean", "humvee_gun_damaged", "humvee_gun_wreck"};
    int turrets = 0, guns = 0;
    for (int d = 0; d < 3; ++d) {
        g_ghv.variant[d] = mil.findProp(names[d]);
        if (g_ghv.variant[d] < 0) continue;
        for (const auto& [m, pv] : lib.props[(size_t)g_ghv.variant[d]].parts) {
            HumveeProps::Part p; p.model = m; p.pivot = {pv[0], pv[1], pv[2]};
            const std::string n = partName(lib, m);
            static const char* doors[4] = {"doorFL", "doorFR", "doorRL", "doorRR"};
            static const char* wheels[4] = {"wheelFL", "wheelFR", "wheelRL", "wheelRR"};
            for (int k = 0; k < 4; ++k) { if (n == doors[k]) { p.role = 1; p.index = k; } if (n == wheels[k]) { p.role = 2; p.index = k; } }
            if (n.rfind("arm", 0) == 0) p.role = 4;
            if (n == "turret") { p.role = 5; ++turrets; }
            if (n == "gun") { p.role = 6; ++guns; }
            g_ghv.parts[d].push_back(p);
        }
    }
    for (int k = 0; k < 4; ++k) g_ghv.chute[k] = g_hv.chute[k];   // the same four canopies
    SDL_Log("vehicles: gun humvee props %d/%d/%d (turret parts %d, gun parts %d), geometry %s: ring (%.3f %.3f %.3f) trunnion (%.3f %.3f %.3f) muzzle (%.3f %.3f %.3f) pitch %.2f..%.2f",
            g_ghv.variant[0], g_ghv.variant[1], g_ghv.variant[2], turrets, guns, g_gunGeom.fromAssets ? "vehicles.json" : "built-in",
            g_gunGeom.ringCentre.x, g_gunGeom.ringCentre.y, g_gunGeom.ringCentre.z, g_gunGeom.trunnion.x, g_gunGeom.trunnion.y, g_gunGeom.trunnion.z,
            g_gunGeom.muzzle.x, g_gunGeom.muzzle.y, g_gunGeom.muzzle.z, g_gunGeom.gunMinPitch, g_gunGeom.gunMaxPitch);
}

void putModel(MilitaryRenderer& mil, int model, V3 p, Q q, float dissolve = 0.f, const float* paint = nullptr) {
    MilitaryRenderer::Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 2.f + 0.9f * std::clamp(dissolve, 0.f, 1.f);
    gi.quat[0] = q.x; gi.quat[1] = q.y; gi.quat[2] = q.z; gi.quat[3] = q.w;
    if (paint) std::memcpy(gi.paint, paint, sizeof(gi.paint));
    else { gi.paint[0] = 1.f; gi.paint[1] = 1.f; gi.paint[2] = 0.f; gi.paint[3] = -1e4f; }
    mil.addInstance(model, gi);
}
constexpr float kCgY = 0.85f;   // body rig pivot height (Vehicle Lab CG_Y)
// [GUN HUMVEE ASSETS] Body rig pose (vehicle origin, yaw, heave / pitch / roll) -> turret and gun frames in world space.
// ringC = turret pivot (model space), trun = gun pivot from ringC (turret frame); recoil slides the gun back along its bore.
struct GunFrames { V3 turretPos, gunPos; Q qt, qg; };
GunFrames gunFrames(V3 base, float yaw, float heave, float pitch, float roll, V3 ringC, V3 trun, float turretYaw, float gunPitch, float recoil) {
    const Q qy = qaxis(0, 1, 0, yaw), qb = qmul(qaxis(1, 0, 0, -pitch), qaxis(0, 0, 1, roll));
    const V3 rb = qrot(qb, {ringC.x, ringC.y - kCgY, ringC.z});
    const V3 tp = qrot(qy, {rb.x, rb.y + kCgY + heave, rb.z});
    GunFrames f;
    f.turretPos = {base.x + tp.x, base.y + tp.y, base.z + tp.z};
    f.qt = qmul(qmul(qy, qb), qaxis(0, 1, 0, turretYaw));
    f.qg = qmul(f.qt, qaxis(1, 0, 0, gunPitch));
    const V3 g0 = qrot(f.qt, trun), back = qrot(f.qg, {0.f, 0.f, -recoil});
    f.gunPos = {f.turretPos.x + g0.x + back.x, f.turretPos.y + g0.y + back.y, f.turretPos.z + g0.z + back.z};
    return f;
}

bool selectionAboard(const UiCtx& u, bool wantAboard) {
    const GameWorld* w = u.app.game;
    if (!w || !u.ctx.soldiers) return false;
    for (const SquadId& id : u.ui.selectionConst().squads)
        if (const Squad* s = u.ctx.squads ? u.ctx.squads->get(id) : nullptr)
            for (const SoldierId& m : s->members)
                if (u.ctx.soldiers->valid(m) && u.ctx.soldiers->alive(m.index) && vehiclePost(u.ctx.soldiers->building[m.index]) == wantAboard) return true;
    return false;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
void installVehicles(GameWorld& w, AppState& app) {
    Vehicles& vs = w.vehicles();
    vs.addObstacle = [&app, &vs](const GameVehicle& v) {
        return app.vehicles.addObstacle(v.pos.x, v.pos.z, 0.5f * vs.def.width, 0.5f * vs.def.length, v.yaw, v.pos.y + vs.def.height);
    };
    vs.removeObstacle = [&app](uint32_t id) { app.vehicles.removeObstacle(id); };
    vs.blockedAt = [&app](float x, float z, float r) { return app.vehicles.parkedAt(x, z, r) != UINT32_MAX; };
    // blocked nav cells include the soldiers' 0.35 m clearance: look a bit beyond the car's box
    vs.carAt = [&app](float x, float z) { const uint32_t c = app.vehicles.parkedAt(x, z, 0.9f); return c == UINT32_MAX ? ~0u : c; };
    vs.ramCar = [&app](uint32_t car, float dx, float dz, float speed, float damage, V3 from) {
        // deflect it to the side its centre is on (a glancing shove clears the lane; straight ahead it would be bulldozed)
        float cx, cz, hx, hz, yaw;
        app.vehicles.groundBox(car, cx, cz, hx, hz, yaw);
        const float lx = dz, lz = -dx;   // vehicle left (heading (dx, dz))
        float side = (cx - from.x) * lx + (cz - from.z) * lz;
        side = side >= 0.f ? 1.f : -1.f;
        return app.vehicles.ram(car, 0.55f * dx + side * lx, 0.55f * dz + side * lz, speed, damage);
    };
    vs.carBox = [&app](uint32_t car, Obb& b) {   // 2c: a parked car still there (not removed / burning / wrecked)
        if (car >= app.vehicles.count()) return false;
        const Vehicle& c = app.vehicles.vehicle(car);
        if (c.removed) return false;
        app.vehicles.groundBox(car, b.cx, b.cz, b.hx, b.hz, b.yaw);
        return true;
    };
    vs.removeCar = [&w, &app](uint32_t car) {   // the engineers' removal path (fuel yield, persistent), else the city directly
        if (w.engineers().removeVehicle) w.engineers().removeVehicle(car); else app.vehicles.removeVehicle(car);
    };
    vs.propAt = [&app](float x, float z, float r) { const uint32_t p = app.cityProps.propAt(x, z, r); return p == UINT32_MAX ? ~0u : p; };   // R18 #1
    vs.knockProp = [&app](uint32_t p, float dx, float dz, float sp) { return app.cityProps.knock(p, dx, dz, sp); };
    vs.propMaterial = [&app](uint32_t p) { return (int)app.cityProps.material(p); };
    vs.fling = [&app](V3 at, float r, float str, float leth) { app.sim.requestPush(at.x, at.y, at.z, r, str, leth); };   // R18 #2 run-over, piles
    vs.exploded = [&app](const GameVehicle& v) {   // the existing blast path: zombies, nearby cars (chain), FX, sound
        app.sim.requestExplosion(v.pos.x, v.pos.y + 0.6f, v.pos.z, 1.5f);
        app.renderer.addBlast(v.pos.x, v.pos.y + 0.6f, v.pos.z, 1.5f);
        audio::emit(audio::Ev::Explosion, {v.pos.x, v.pos.y, v.pos.z}, 1.5f);
    };

    // R20: the gun Humvee's crew (an engineer driver + an MG gunner) as one squad, spawned aboard at the purchase
    vs.spawnGunCrew = [&w](V3 at, std::vector<SoldierId>& out) {
        GameContext& ctx = w.context();
        if (!ctx.squads || !ctx.soldiers || !ctx.cfg) return SquadId{};
        const SquadId sq = ctx.squads->create(SquadType::MachineGun);   // the hybrid crew squad (MG + engineer)
        Squad* squad = ctx.squads->get(sq);
        if (!squad) return SquadId{};
        squad->deploying = false;
        const DeployTiming& tm = w.deploy().timing;
        const auto pick = [](const std::vector<int>& v, uint32_t s) { return v.empty() ? 0 : v[(size_t)(s % v.size())]; };
        const uint32_t seed = (uint32_t)(at.x * 131.f) ^ (uint32_t)(at.z * 977.f) ^ (uint32_t)ctx.tick;
        const int infEng = !tm.engineerVariants.empty() ? pick(tm.engineerVariants, seed) : pick(tm.variants[(size_t)SoldierClass::Rifleman], seed);
        const int infMg = pick(tm.variants[(size_t)SoldierClass::MachineGunner], seed >> 3);
        const SoldierId eng = ctx.soldiers->spawn(SoldierClass::Rifleman, infEng, sq, 0, at, 0.f, seed | 1u);
        const SoldierId mg = ctx.soldiers->spawn(SoldierClass::MachineGunner, infMg, sq, 1, at, 0.f, (seed * 7u) | 1u);
        for (const SoldierId& s : {eng, mg}) {
            if (!ctx.soldiers->valid(s)) continue;
            ctx.soldiers->equip(s.index, *ctx.cfg);
            squad->members.push_back(s);
            out.push_back(s);
        }
        return sq;
    };
    // R20 HUD (E's UiGunHooks::view, src/game/UiR20.h): turret / crew / re-crew state of a gun Humvee for the vehicle panel
    w.ui().r20.gun.view = [&w](const GameContext& ctx, int vehicleId, UiGunVehicle& o) {
        const GameVehicle* v = nullptr;
        for (const GameVehicle& g : w.vehicles().all()) if (g.id == vehicleId) v = &g;
        if (!v || v->kind != 1) return false;
        o = UiGunVehicle{};
        o.gun = true;
        o.turretYaw = v->turretYaw;
        o.firing = ctx.time - v->lastShotT < 0.3;
        o.hasTarget = v->hasTarget;
        // R21 ammo pool: belt / reserve, reloading, state with the squads' rule (HudBar SquadAmmo states)
        const Vehicles& vs = w.vehicles();
        o.ammo = v->mag < 0 ? vs.cfg.turretMagazine : v->mag; o.ammoMax = vs.cfg.turretMagazine;
        o.reserve = v->mag < 0 ? vs.cfg.turretReserve : v->reserve; o.reserveMax = vs.cfg.turretReserve;
        o.reloading = v->reloadT > 0.f; o.resupplying = v->resupplying;
        const int st = vs.turretAmmoState(*v);
        o.ammoState = st == 2 ? 3 : st == 1 ? 2 : o.reloading ? 1 : 0;
        if (o.ammoState >= 2 && ctx.logistics && ctx.cfg)   // no MG ammo source within the soldiers' resupply reach (red badge)
            o.noSupplyInReach = !ctx.logistics->findNearest(ctx, v->pos, AmmoType::MachineGun, ctx.cfg->soldier[(size_t)SoldierClass::MachineGunner].resupplySearchRadius).valid();
        const SoldierPool* P = ctx.soldiers;
        auto hp = [&](SoldierId s) { return P && P->valid(s) && P->alive(s.index) ? std::clamp(P->health[s.index] / std::max(1.f, P->maxHealth[s.index]), 0.f, 1.f) : 0.f; };
        auto in = [&](SoldierId s) { return s.valid() && std::find(v->crew.begin(), v->crew.end(), s) != v->crew.end(); };
        o.gunnerIn = in(v->gunner); o.gunnerHp = hp(v->gunner);
        o.driverIn = in(v->driver); o.driverHp = hp(v->driver);
        if (!v->repairing.empty()) { o.driverOut = true; o.driverJob = "Repairing"; if (!v->driver.valid()) o.driverHp = hp(v->repairing.front().s); }
        else if (!v->clearing.empty()) { o.driverOut = true; o.driverJob = "Clearing car"; o.driverHp = hp(v->clearing.front().s); }
        // re-crew: the selected squad (an MG + an engineer / rifleman, alive, not aboard another vehicle) mans an empty one
        if (v->phase == VehiclePhase::Wreck) o.recrewWhy = "Wrecked";
        else if (v->phase == VehiclePhase::Airdrop) o.recrewWhy = "Still landing";
        else if (!v->crew.empty() || !v->boarding.empty()) o.recrewWhy = "It still has a crew";
        else {
            o.recrewWhy = "Select a gun crew (an MG + an engineer)";
            for (const SquadId& id : w.ui().selectionConst().squads) {
                const Squad* sq = ctx.squads ? ctx.squads->get(id) : nullptr;
                if (!sq || !P) continue;
                bool mg = false, other = false, aboardElsewhere = false;
                for (const SoldierId& m : sq->members) {
                    if (!P->valid(m) || !P->alive(m.index)) continue;
                    if (vehiclePost(P->building[m.index])) aboardElsewhere = true;
                    (P->cls[m.index] == SoldierClass::MachineGunner ? mg : other) = true;
                }
                if (aboardElsewhere) { o.recrewWhy = "That squad is aboard another vehicle"; continue; }
                if (mg && other) { o.canRecrew = true; o.recrewWhy.clear(); break; }
                o.recrewWhy = "Not a gun Humvee crew (needs an MG + an engineer)";
            }
        }
        return true;
    };
    GameUI& ui = w.ui();
    {   // R20 buy card (UNAPPROVED price; E styles it)
        UiAction g;
        g.id = "veh.gunhumvee"; g.category = UiCategory::Vehicles; g.label = "Gun Humvee"; g.icon = UiIcon::Vehicle; g.order = 11;
        g.cost = [&w](const UiCtx&) { return w.vehicles().cfg.gunPrice; };
        g.tooltip = [](const UiCtx&) { return std::string("Gun Humvee: a turret heavy MG that tracks and fires on its own, also while driving.\n"
                                                          "Crew: an engineer driver (repairs it, clears cars) + an MG gunner. No passengers.\n"
                                                          "If it is wrecked the crew bails out as a squad and can man another gun Humvee."); };
        g.onSelect = [](const UiCtx& u) {
            u.ui.beginTargeting("Gun Humvee", "LMB: drop zone  |  RMB / Esc: cancel", [](const UiCtx& v, V3 p) {
                Command c; c.type = CommandType::BuyVehicle; c.pos = p; c.count = 1; v.out.push(c);
            });
        };
        ui.registerAction(std::move(g));
    }
    UiAction a;
    a.id = "veh.humvee"; a.category = UiCategory::Vehicles; a.label = "Humvee"; a.icon = UiIcon::Vehicle; a.order = 10;
    a.cost = [&w](const UiCtx&) { return w.vehicles().cfg.price; };
    a.tooltip = [](const UiCtx&) { return std::string("Humvee (transport): airdropped under four canopies.\nCarries a driver and one squad (6 aboard, safe inside).\n"
                                                      "Fast: quick and loud. Quiet: slow, low noise.\nSelect the squad aboard and right-click to drive."); };
    a.onSelect = [](const UiCtx& u) {
        u.ui.beginTargeting("Humvee", "LMB: drop zone  |  RMB / Esc: cancel", [](const UiCtx& v, V3 p) {
            Command c; c.type = CommandType::BuyVehicle; c.pos = p; v.out.push(c);
        });
    };
    ui.registerAction(std::move(a));
    ui.unregisterAction("veh.coming");   // [UI] the Vehicles tab is live: drop the "coming later" placeholder

    // [UI] hover menu on a Humvee: Board (any selected squad not aboard), Repair (engineers; coming soon)
    ui.registerHoverProvider("veh.hover", [&w](const UiCtx& u, V3 g, float, float, UiHoverMenu& m) {
        if (m.key) return false;
        const Vehicles& vs = w.vehicles();
        const int v = vs.at(g.x, g.z, 2.5f);
        if (v < 0) return false;
        const GameVehicle* V = nullptr;
        for (const GameVehicle& x : vs.all()) if (x.id == v) V = &x;
        if (!V) return false;
        char t[96];
        const int pct = (int)std::lround(100.f * std::clamp(V->hp / std::max(1.f, vs.cfg.hp), 0.f, 1.f));
        if (V->phase == VehiclePhase::Wreck || V->hp <= 0.f) std::snprintf(t, sizeof(t), "Humvee \xC2\xB7 destroyed");   // [UI]
        else std::snprintf(t, sizeof(t), "Humvee \xC2\xB7 %d / %d aboard \xC2\xB7 %d%%", vs.aboard(v), vs.cfg.capacity, pct);
        m.title = t; m.anchor = {V->pos.x, V->pos.y + vs.def.height + 0.8f, V->pos.z}; m.key = 0x400000000ull | (uint64_t)v;
        const bool any = !u.ui.selectionConst().squads.empty();
        UiHoverEntry b;
        b.label = "Board"; b.icon = UiIcon::Vehicle;
        b.enabled = any && V->phase == VehiclePhase::Ready && selectionAboard(u, false) && vs.aboard(v) < vs.cfg.capacity;
        b.why = !any ? "Select a squad first" : V->phase == VehiclePhase::Airdrop ? "Still landing" : V->phase == VehiclePhase::Wreck ? "Destroyed"
              : vs.aboard(v) >= vs.cfg.capacity ? "No free seats" : "Already aboard";
        const V3 at = V->pos;
        b.onClick = [at](const UiCtx& x) { Command c; c.type = CommandType::BoardVehicle; c.squads = x.ui.selectionConst().squads; c.pos = at; x.out.push(c); };
        if (b.enabled && m.primary < 0) m.primary = (int)m.entries.size();
        m.entries.push_back(b);
        UiHoverEntry r;
        r.label = "Repair"; r.icon = UiIcon::Build; r.enabled = false; r.why = "Coming soon";
        m.entries.push_back(r);
        return true;
    });

    UiSelectionAction board;
    board.id = "sel.veh.board"; board.label = "Board vehicle"; board.icon = UiIcon::Vehicle; board.order = 50;
    board.visible = [&w](const UiCtx& u) { return !w.vehicles().all().empty() && selectionAboard(u, false); };
    board.tooltip = [](const UiCtx&) { return std::string("Click a Humvee: the squad walks to the doors and climbs in (6 seats)."); };
    board.onSelect = [](const UiCtx& u) {
        const std::vector<SquadId> sel = u.ui.selectionConst().squads;
        u.ui.beginTargeting("Board vehicle", "LMB: click the Humvee  |  RMB / Esc: cancel", [sel](const UiCtx& v, V3 p) {
            Command c; c.type = CommandType::BoardVehicle; c.squads = sel; c.pos = p; v.out.push(c);
        });
    };
    ui.registerSelectionAction(std::move(board));

    UiSelectionAction unload;
    unload.id = "sel.veh.unload"; unload.label = "Unload"; unload.icon = UiIcon::Vehicle; unload.order = 51;
    unload.visible = [](const UiCtx& u) { return selectionAboard(u, true); };
    unload.tooltip = [](const UiCtx&) { return std::string("Everyone out: soldiers step out at the doors."); };
    unload.onSelect = [](const UiCtx& u) { Command c; c.type = CommandType::UnloadVehicle; c.squads = u.ui.selectionConst().squads; u.out.push(c); };
    ui.registerSelectionAction(std::move(unload));

    UiSelectionAction mode;
    mode.id = "sel.veh.mode"; mode.label = "Fast / Quiet"; mode.icon = UiIcon::Run; mode.order = 52;
    mode.visible = [](const UiCtx& u) { return selectionAboard(u, true); };
    mode.active = [&w](const UiCtx& u) {
        for (const SquadId& id : u.ui.selectionConst().squads) { const int v = w.vehicles().vehicleOf(id); for (const GameVehicle& g : w.vehicles().all()) if (g.id == v) return g.mode == DriveMode::Fast; }
        return false;
    };
    mode.tooltip = [](const UiCtx&) { return std::string("Fast: quick, loud (the horde hears it). Quiet: slow, low noise."); };
    mode.onSelect = [&w](const UiCtx& u) {
        for (const SquadId& id : u.ui.selectionConst().squads) {
            const int v = w.vehicles().vehicleOf(id);
            for (const GameVehicle& g : w.vehicles().all()) if (g.id == v) { Command c; c.type = CommandType::VehicleMode; c.squads = {id}; c.count = g.mode == DriveMode::Fast ? 1 : 0; u.out.push(c); }
        }
    };
    ui.registerSelectionAction(std::move(mode));

    UiSelectionAction clear;   // 2c: GAME_DESIGN 14f "the driver can step out to disassemble cars in front"
    clear.id = "sel.veh.clearcar"; clear.label = "Clear car ahead"; clear.icon = UiIcon::Build; clear.order = 53;
    clear.visible = [](const UiCtx& u) { return selectionAboard(u, true); };
    clear.enabled = [&w](const UiCtx& u, std::string* why) {
        for (const SquadId& id : u.ui.selectionConst().squads) {
            const int v = w.vehicles().vehicleOf(id);
            for (const GameVehicle& g : w.vehicles().all())
                if (g.id == v) {
                    if (!g.clearing.empty()) { if (why) *why = "The driver is already at it"; return false; }
                    if (w.vehicles().carAhead(w.context(), g) == ~0u) { if (why) *why = "No car in front of the Humvee"; return false; }
                    return true;
                }
        }
        if (why) *why = "Not aboard a Humvee";
        return false;
    };
    clear.tooltip = [](const UiCtx&) { return std::string("The driver steps out, dismantles the parked car in front\n(about 14 s) and climbs back in."); };
    clear.onSelect = [](const UiCtx& u) { Command c; c.type = CommandType::VehicleClearCar; c.squads = u.ui.selectionConst().squads; u.out.push(c); };
    ui.registerSelectionAction(std::move(clear));
}

// R20: the gun Humvee's gunner stands in the turret (approved: gunnerFeet [0, -0.55, -0.2] m from the ring centre, in the
// turret frame), turning with it; interpolated like the vehicle body
bool vehicleInsidePose(GameWorld& w, uint32_t soldier, float al, V3& pos, float& yaw) {
    for (const GameVehicle& v : w.vehicles().all()) {
        if (v.kind != 1 || v.phase == VehiclePhase::Wreck || !v.gunner.valid() || v.gunner.index != soldier) continue;
        auto lerp = [al](float a, float b) { return a + (b - a) * al; };
        float dy = v.cur.yaw - v.prev.yaw; while (dy > kPi) dy -= 2 * kPi; while (dy < -kPi) dy += 2 * kPi;
        const float bodyYaw = v.prev.yaw + dy * al;
        const V3 base{lerp(v.prev.pos.x, v.cur.pos.x), lerp(v.prev.pos.y, v.cur.pos.y), lerp(v.prev.pos.z, v.cur.pos.z)};
        const float ty = bodyYaw + v.turretYaw;
        const V3 ring = gunHumveeGeom().ringCentre;              // vehicle model space (converted vehicles.json)
        const float c = std::cos(bodyYaw), s = std::sin(bodyYaw);
        const V3 rw{base.x + ring.x * c + ring.z * s, base.y + ring.y + lerp(v.prev.heave, v.cur.heave), base.z - ring.x * s + ring.z * c};
        const float c2 = std::cos(ty), s2 = std::sin(ty);
        const V3 feet = gunHumveeGeom().gunnerFeet;              // turret frame
        pos = {rw.x + feet.x * c2 + feet.z * s2, rw.y + feet.y, rw.z - feet.x * s2 + feet.z * c2};
        yaw = ty;
        return true;
    }
    return false;
}

bool vehicleCommand(GameWorld& w, AppState&, const Command& c) {
    Vehicles& vs = w.vehicles();
    GameContext& ctx = w.context();
    GameUI& ui = w.ui();
    switch (c.type) {
    case CommandType::BuyVehicle: {
        const char* why = "";
        if (!vs.canDrop(ctx, c.pos, &why)) { ui.notify(std::string("Humvee drop refused: ") + why, true, ctx.time); return false; }
        const bool gun = c.count == 1;   // R20: count 1 = the gun Humvee (with its crew)
        if (!w.economyMut().spend(gun ? vs.cfg.gunPrice : vs.cfg.price, gun ? "gun humvee" : "humvee", ctx.time)) { ui.notify("Not enough funding", true, ctx.time); return false; }
        vs.airdrop(ctx, c.pos, c.facing, gun ? 1 : 0);
        ui.notify(gun ? "Gun Humvee inbound (crew: engineer + MG gunner)" : "Humvee inbound", false, ctx.time);
        return true;
    }
    case CommandType::BoardVehicle: {
        const int v = vs.at(c.pos.x, c.pos.z, 2.5f);
        if (v < 0) { ui.notify("No Humvee there", true, ctx.time); return false; }
        bool ok = false;
        for (const SquadId& s : c.squads) { std::string msg; const bool b = vs.board(ctx, s, v, msg); ui.notify(msg, !b, ctx.time); ok = ok || b; }
        return ok;
    }
    case CommandType::UnloadVehicle: {
        bool ok = false;
        for (const SquadId& s : c.squads) { const int v = vs.vehicleOf(s); std::string msg; if (v >= 0) ok = vs.unload(ctx, v, c.soldiers, msg) || ok; }
        return ok;
    }
    case CommandType::VehicleClearCar: {
        bool ok = false;
        for (const SquadId& s : c.squads) {
            const int v = vs.vehicleOf(s);
            if (v < 0) continue;
            std::string msg; const bool b = vs.clearCar(ctx, v, msg); ui.notify(msg, !b, ctx.time); ok = ok || b;
        }
        return ok;
    }
    case CommandType::VehicleMode:
        for (const SquadId& s : c.squads) { const int v = vs.vehicleOf(s); if (v >= 0) vs.setMode(v, c.count ? DriveMode::Quiet : DriveMode::Fast); }
        return true;
    default: return false;
    }
}

void drawVehicles(MilitaryRenderer& mil, GameWorld& w, float) {
    resolve(mil);
    if (AppState* app = w.app())   // [VEHICLES HOOK] r18: street props knocked over since the last frame: bits + dust
        for (const CityPropFx& f : app->cityProps.takeFx()) mil.fxKnock({f.x, f.y, f.z}, {f.dirX, 0.f, f.dirZ}, f.length);
    {   // R21: turret rounds -> MG muzzle flash + MG tracer (the MG soldiers' look: fxShotRay with tracerEvery[MG] = 1), from
        // the drawn muzzle (latest pose) along the round's direction to its estimated stop (aimed point, else the range)
        std::vector<Vehicles::TurretShotFx> rounds;
        w.vehicles().takeTurretFx(rounds);
        for (const Vehicles::TurretShotFx& r : rounds) {
            V3 mp = r.origin, md;
            if (const GameVehicle* g = w.vehicles().get(r.vehicle)) { V3 p; if (gunMuzzleWorld(*g, g->turretYaw, g->gunPitch, p, md)) mp = p; }
            mil.fxMuzzleFlash(mp, r.dir, true);
            if (mil.fxTracer(mp, mp + r.dir * r.dist, 1)) ++g_turretTracersDrawn;
        }
    }
    const Vehicles& vs = w.vehicles();
    const float al = std::clamp(w.tickAlpha(), 0.f, 1.f);
    auto lerp = [al](float a, float b) { return a + (b - a) * al; };
    auto lerpAng = [al](float a, float b) { float d = b - a; while (d > kPi) d -= 2 * kPi; while (d < -kPi) d += 2 * kPi; return a + d * al; };
    for (const GameVehicle& v : vs.all()) {
        if (v.kind == 1) {   // [GUN HUMVEE ASSETS] gun Humvee: own props + turret / gun (pose: TEST HOOK `gunpose` until gameplay owns it)
            drawGunHumvee(mil, v, al, v.turretYaw, v.gunPitch, v.recoil);   // R20 gameplay turret pose
            continue;
        }
        const int dmg = std::clamp(v.damageState(), 0, 2);
        const int var = g_hv.variant[dmg] >= 0 ? dmg : 0;
        if (g_hv.variant[var] < 0) continue;
        const GameVehicle::Pose &A = v.prev, &Bp = v.cur;   // interpolated between the last two ticks
        const float yaw = lerpAng(A.yaw, Bp.yaw);
        const V3 base{lerp(A.pos.x, Bp.pos.x), lerp(A.pos.y, Bp.pos.y), lerp(A.pos.z, Bp.pos.z)};
        const Q qy = qaxis(0, 1, 0, yaw);
        const bool air = v.phase == VehiclePhase::Airdrop && v.drop.phase < 2;
        const float heave = v.phase == VehiclePhase::Wreck ? 0.f : lerp(A.heave, Bp.heave);
        const float pitch = v.phase == VehiclePhase::Wreck ? 0.f : lerp(A.pitch, Bp.pitch), roll = v.phase == VehiclePhase::Wreck ? 0.f : lerp(A.roll, Bp.roll);
        const Q qb = qmul(qaxis(1, 0, 0, -pitch), qaxis(0, 0, 1, roll));   // Lab: rig.rotation(-pitch, 0, roll, "YXZ")
        for (const HumveeProps::Part& p : g_hv.parts[var]) {
            if (p.role == 2) {   // wheel: follows the road (sim) or hangs (airdrop); spins about X, front wheels steer
                const int k = p.index;
                float wy = p.pivot.y;
                if (air) wy = p.pivot.y + std::min(0.f, v.drop.wheelTravel);
                else if (v.phase != VehiclePhase::Wreck && A.wheelY[k] > -1e8f && Bp.wheelY[k] > -1e8f) wy = lerp(A.wheelY[k], Bp.wheelY[k]);
                const V3 wp = qrot(qy, {p.pivot.x, wy, p.pivot.z});
                const Q q = qmul(qy, qmul(qaxis(0, 1, 0, lerp(A.steer[k], Bp.steer[k])), qaxis(1, 0, 0, lerp(A.spin[k], Bp.spin[k]))));
                putModel(mil, p.model, {base.x + wp.x, base.y + wp.y, base.z + wp.z}, q);
                continue;
            }
            // body rig: rotate about the centre of mass, heave on the springs
            const V3 rel{p.pivot.x, p.pivot.y - kCgY, p.pivot.z};
            const V3 rb = qrot(qb, rel);
            const V3 wp = qrot(qy, {rb.x, rb.y + kCgY + heave, rb.z});
            Q q = qmul(qy, qb);
            if (p.role == 1 && p.index < (int)vs.def.doors.size()) {
                const VehicleDoorDef& d = vs.def.doors[(size_t)p.index];
                const float a = d.jammed || d.missing || v.phase == VehiclePhase::Wreck ? 0.f : doorAngle(v.doorSince[(size_t)p.index], v.doorOpen[(size_t)p.index], std::fabs(d.openAngle));
                q = qmul(q, qaxis(0, 1, 0, (d.openAngle < 0 ? -1.f : 1.f) * a));
            }
            putModel(mil, p.model, {base.x + wp.x, base.y + wp.y, base.z + wp.z}, q);
        }
        // four airdrop canopies: canopy-track frames (deformed prop instances: radial / height scale, shear, ground
        // clamp, voxel dissolve), the same instance kind the approved crate / infantry canopies use
        if (v.phase == VehiclePhase::Airdrop) {
            const MilitaryLibrary& lib = mil.library();
            for (int k = 0; k < 4; ++k) {
                const int prop = g_hv.chute[k];
                const AirdropChute& c = v.drop.chutes[k];
                if (prop < 0 || c.canopy[9] < 0.5f || c.dissolve >= 1.f) continue;
                const V3 off = qrot(qy, {c.canopy[0], c.canopy[1], c.canopy[2]});
                const V3 pivot{v.dropAt.x + off.x, v.dropAt.y + off.y, v.dropAt.z + off.z};
                const Q q = qmul(qy, qeulerXYZ(c.canopy[3], c.canopy[4], c.canopy[5]));
                const uint32_t sh = (uint32_t)toHalf(c.canopy[10]) | ((uint32_t)toHalf(c.canopy[11]) << 16);
                float shf; std::memcpy(&shf, &sh, 4);
                const float paint[4] = {c.canopy[6], c.canopy[7], shf, c.canopy[8] > 0.5f ? v.dropAt.y : -1e4f};
                for (const auto& [m, pv] : lib.props[(size_t)prop].parts) { (void)pv; putModel(mil, m, pivot, q, c.dissolve, paint); }
            }
        }
    }
}

// ---- [GUN HUMVEE ASSETS] R20 gun Humvee drawing + CPU muzzle (GunHumvee.h). The body rig, wheels, doors and canopies
// are posed exactly like the plain Humvee above; the turret / gun parts get the extra traverse / elevation / recoil.
const GunHumveeGeom& gunHumveeGeom() { return g_gunGeom; }

void drawGunHumvee(MilitaryRenderer& mil, const GameVehicle& v, float alpha, float turretYaw, float gunPitch, float recoil) {
    resolve(mil);
    resolveGun(mil);
    static const VehicleDef kDef = VehicleDef::humvee();   // door hinges / open angles (the gun variant keeps the doors)
    const float al = std::clamp(alpha, 0.f, 1.f);
    auto lerp = [al](float a, float b) { return a + (b - a) * al; };
    auto lerpAng = [al](float a, float b) { float d = b - a; while (d > kPi) d -= 2 * kPi; while (d < -kPi) d += 2 * kPi; return a + d * al; };
    const int dmg = std::clamp(v.damageState(), 0, 2);
    const int var = g_ghv.variant[dmg] >= 0 ? dmg : 0;
    if (g_ghv.variant[var] < 0) return;
    const GameVehicle::Pose &A = v.prev, &Bp = v.cur;
    const float yaw = lerpAng(A.yaw, Bp.yaw);
    const V3 base{lerp(A.pos.x, Bp.pos.x), lerp(A.pos.y, Bp.pos.y), lerp(A.pos.z, Bp.pos.z)};
    const Q qy = qaxis(0, 1, 0, yaw);
    const bool air = v.phase == VehiclePhase::Airdrop && v.drop.phase < 2;
    const bool wreck = v.phase == VehiclePhase::Wreck;
    const float heave = wreck ? 0.f : lerp(A.heave, Bp.heave);
    const float pitch = wreck ? 0.f : lerp(A.pitch, Bp.pitch), roll = wreck ? 0.f : lerp(A.roll, Bp.roll);
    const Q qb = qmul(qaxis(1, 0, 0, -pitch), qaxis(0, 0, 1, roll));
    const HumveeProps::Part* turret = nullptr;
    for (const HumveeProps::Part& p : g_ghv.parts[var]) if (p.role == 5) turret = &p;
    const float gp = std::clamp(gunPitch, g_gunGeom.gunMinPitch, g_gunGeom.gunMaxPitch);
    for (const HumveeProps::Part& p : g_ghv.parts[var]) {
        if (p.role == 2) {
            const int k = p.index;
            float wy = p.pivot.y;
            if (air) wy = p.pivot.y + std::min(0.f, v.drop.wheelTravel);
            else if (!wreck && A.wheelY[k] > -1e8f && Bp.wheelY[k] > -1e8f) wy = lerp(A.wheelY[k], Bp.wheelY[k]);
            const V3 wp = qrot(qy, {p.pivot.x, wy, p.pivot.z});
            const Q q = qmul(qy, qmul(qaxis(0, 1, 0, lerp(A.steer[k], Bp.steer[k])), qaxis(1, 0, 0, lerp(A.spin[k], Bp.spin[k]))));
            putModel(mil, p.model, {base.x + wp.x, base.y + wp.y, base.z + wp.z}, q);
            continue;
        }
        if (p.role == 5 || p.role == 6) {   // turret about the ring centre, gun about the trunnion (from the part pivots)
            const V3 ringC = turret ? turret->pivot : g_gunGeom.ringCentre;
            const V3 trun = turret && p.role == 6 ? V3{p.pivot.x - ringC.x, p.pivot.y - ringC.y, p.pivot.z - ringC.z} : g_gunGeom.trunnion;
            const GunFrames f = gunFrames(base, yaw, heave, pitch, roll, ringC, trun, turretYaw, gp, std::max(0.f, recoil));
            if (p.role == 5) putModel(mil, p.model, f.turretPos, f.qt);
            else putModel(mil, p.model, f.gunPos, f.qg);
            continue;
        }
        const V3 rb = qrot(qb, {p.pivot.x, p.pivot.y - kCgY, p.pivot.z});
        const V3 wp = qrot(qy, {rb.x, rb.y + kCgY + heave, rb.z});
        Q q = qmul(qy, qb);
        if (p.role == 1 && p.index < (int)kDef.doors.size() && p.index < (int)v.doorOpen.size()) {
            const VehicleDoorDef& d = kDef.doors[(size_t)p.index];
            const float a = d.jammed || d.missing || wreck ? 0.f : doorAngle(v.doorSince[(size_t)p.index], v.doorOpen[(size_t)p.index], std::fabs(d.openAngle));
            q = qmul(q, qaxis(0, 1, 0, (d.openAngle < 0 ? -1.f : 1.f) * a));
        }
        putModel(mil, p.model, {base.x + wp.x, base.y + wp.y, base.z + wp.z}, q);
    }
    if (v.phase == VehiclePhase::Airdrop) {   // the same four canopies as the plain Humvee
        const MilitaryLibrary& lib = mil.library();
        for (int k = 0; k < 4; ++k) {
            const int prop = g_ghv.chute[k];
            const AirdropChute& c = v.drop.chutes[k];
            if (prop < 0 || c.canopy[9] < 0.5f || c.dissolve >= 1.f) continue;
            const V3 off = qrot(qy, {c.canopy[0], c.canopy[1], c.canopy[2]});
            const V3 pivot{v.dropAt.x + off.x, v.dropAt.y + off.y, v.dropAt.z + off.z};
            const Q q = qmul(qy, qeulerXYZ(c.canopy[3], c.canopy[4], c.canopy[5]));
            const uint32_t sh = (uint32_t)toHalf(c.canopy[10]) | ((uint32_t)toHalf(c.canopy[11]) << 16);
            float shf; std::memcpy(&shf, &sh, 4);
            const float paint[4] = {c.canopy[6], c.canopy[7], shf, c.canopy[8] > 0.5f ? v.dropAt.y : -1e4f};
            for (const auto& [m, pv] : lib.props[(size_t)prop].parts) { (void)pv; putModel(mil, m, pivot, q, c.dissolve, paint); }
        }
    }
}

bool gunMuzzleWorld(const GameVehicle& v, float turretYaw, float gunPitch, V3& pos, V3& dir) {
    const GunHumveeGeom& G = g_gunGeom;
    const bool wreck = v.phase == VehiclePhase::Wreck;
    const GameVehicle::Pose& P = v.cur;
    const float gp = std::clamp(gunPitch, G.gunMinPitch, G.gunMaxPitch);
    const GunFrames f = gunFrames(P.pos, P.yaw, wreck ? 0.f : P.heave, wreck ? 0.f : P.pitch, wreck ? 0.f : P.roll, G.ringCentre, G.trunnion, turretYaw, gp, 0.f);
    const V3 m = qrot(f.qg, G.muzzle);
    pos = {f.gunPos.x + m.x, f.gunPos.y + m.y, f.gunPos.z + m.z};
    dir = qrot(f.qg, {0.f, 0.f, 1.f});
    return !wreck && v.hp > 0.f && !(v.phase == VehiclePhase::Airdrop && v.drop.phase < 2);
}

// ---- owner r18 #3: head / tail lights. On while the crew is aboard (engine running) and the Humvee is not wrecked.
// They feed the renderer's dynamic point lights (the same path as the floodlights / burning cars, App.cpp). The light
// system has point lights only (no spot cones in the shaders), so each forward cone is approximated by three pools
// along the beam, each wider and dimmer than the last (~35 deg, ~22 m reach), low over the road ahead; the two lamps
// of a pair are 1.5 m apart and would be merged by the renderer anyway, so each pair is one light on the centre line.
// Pools are > 6 m apart so the renderer's fire-light clustering does not fold them together. Modest (owner #20):
// warm white, well under a floodlight; tail lights: one small dim red glow behind. Scaled by the night factor.
bool vehicleLightsOn(const GameVehicle& v) { return v.phase == VehiclePhase::Ready && !v.crew.empty() && v.hp > 0.f; }

void GameWorld::vehicleLights(const AppState& app, std::vector<PointLight>& out) const {
    const float night = evalTimeOfDay(app.renderSettings.tod).night;
    if (night < 0.05f) return;
    const float al = std::clamp(tickAlpha(), 0.f, 1.f);
    const V3 cam = app.camera.target();
    struct Lit { float d; const GameVehicle* v; };
    std::vector<Lit> lit;
    for (const GameVehicle& v : vehicles_.all())
        if (vehicleLightsOn(v)) lit.push_back({std::hypot(v.pos.x - cam.x, v.pos.z - cam.z), &v});
    std::sort(lit.begin(), lit.end(), [](const Lit& a, const Lit& b) { return a.d < b.d; });
    // the frame's light budget is shared (maxFireLights): the two Humvees nearest the view at most
    for (size_t n = 0; n < lit.size() && n < 2; ++n) {
        const GameVehicle& v = *lit[n].v;
        const GameVehicle::Pose &A = v.prev, &B = v.cur;
        float dy = B.yaw - A.yaw;
        while (dy > kPi) dy -= 2 * kPi;
        while (dy < -kPi) dy += 2 * kPi;
        const float yaw = A.yaw + dy * al, c = std::cos(yaw), s = std::sin(yaw);
        const V3 base{A.pos.x + (B.pos.x - A.pos.x) * al, A.pos.y + (B.pos.y - A.pos.y) * al, A.pos.z + (B.pos.z - A.pos.z) * al};
        auto at = [&](float y, float z) { return V3{base.x + z * s, base.y + y, base.z + z * c}; };   // vehicle-local, x = 0
        // headlights (x +/-0.75, y 0.95, z +2.25): pools ahead, sinking a little (the beams point slightly down)
        struct Pool { float ahead, y, radius, intensity; };
        constexpr Pool kBeam[3] = {{4.0f, 0.9f, 4.0f, 0.8f}, {10.5f, 0.8f, 5.5f, 1.0f}, {17.0f, 0.7f, 6.5f, 0.9f}};
        for (const Pool& p : kBeam) {
            const V3 q = at(p.y, 2.25f + p.ahead);
            out.push_back(PointLight{q.x, q.y, q.z, p.radius, 1.0f, 0.88f, 0.68f, p.intensity * night});
        }
        // tail lights (x +/-0.8, y 0.9, z -2.3): a small dim red glow just behind the bumper
        const V3 t = at(0.75f, -2.3f - 0.6f);
        out.push_back(PointLight{t.x, t.y, t.z, 3.5f, 1.0f, 0.06f, 0.04f, 0.9f * night});
    }
}

// ---- script verbs / metrics (GameScript.h)
//   humvee X Z [YAW_DEG]      buy + airdrop a Humvee (BuyVehicle command, charged)
//   board N X Z               squad N boards the Humvee at (X, Z)
//   unload N                  the vehicle of squad N unloads
//   drivemode N fast|quiet    driving mode of squad N's vehicle
// (driving: `move N X Z` for a squad that is aboard drives its vehicle)
bool vehicleVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    GameContext& ctx = w.context();
    if (L.verb == "gunhumvee") {   // R20: gunhumvee X Z [YAW] (buys a gun Humvee with its crew)
        if (a.size() < 2) { err = "gunhumvee X Z [YAW]"; return true; }
        Command c; c.type = CommandType::BuyVehicle; c.pos = ground(w, fa(a, 0), fa(a, 1)); c.facing = fa(a, 2) * kPi / 180.f; c.count = 1;
        w.commands().push(c);
        return true;
    }
    if (L.verb == "humvee") {
        if (a.size() < 2) { err = "humvee X Z [YAW]"; return true; }
        Command c; c.type = CommandType::BuyVehicle; c.pos = ground(w, fa(a, 0), fa(a, 1)); c.facing = fa(a, 2) * kPi / 180.f;
        w.commands().push(c);
        return true;
    }
    if (L.verb == "gunhumveebare") {   // [GUN HUMVEE ASSETS] TEST HOOK: gunhumveebare X Z [YAW_DEG]: free airdrop of a crewless gun Humvee
        if (a.size() < 2) { err = "gunhumveebare X Z [YAW]"; return true; }
        const char* why = "";
        if (!w.vehicles().canDrop(ctx, ground(w, fa(a, 0), fa(a, 1)), &why)) { err = std::string("gunhumvee: drop refused: ") + why; return true; }
        const int id = w.vehicles().airdrop(ctx, ground(w, fa(a, 0), fa(a, 1)), fa(a, 2) * kPi / 180.f);
        if (GameVehicle* g = w.vehicles().get(id)) g->kind = 1;
        return true;
    }
    if (L.verb == "setvehicleammo") {   // R21 TEST HOOK: setvehicleammo K MAG RESERVE (gun Humvee turret belt / reserve)
        GameVehicle* g = nullptr;
        const int k = (int)fa(a, 0);
        if (k >= 1 && k <= (int)w.vehicles().all().size()) g = w.vehicles().get(w.vehicles().all()[(size_t)k - 1].id);
        if (!g || g->kind != 1 || a.size() < 3) { err = "setvehicleammo K MAG RESERVE (a gun Humvee)"; return true; }
        g->mag = std::max(0, (int)fa(a, 1)); g->reserve = std::max(0, (int)fa(a, 2)); g->reloadT = 0.f; g->firedSinceSet = 0;
        return true;
    }
    if (L.verb == "gunpose") {   // [GUN HUMVEE ASSETS] TEST HOOK: gunpose TURRET_YAW_DEG GUN_PITCH_DEG [RECOIL_M] (drawn for kind 1)
        if (a.size() < 2) { err = "gunpose YAW_DEG PITCH_DEG [RECOIL_M]"; return true; }
        g_gunTest.yaw = fa(a, 0) * kPi / 180.f; g_gunTest.pitch = fa(a, 1) * kPi / 180.f; g_gunTest.recoil = fa(a, 2);
        for (const GameVehicle& g : w.vehicles().all())   // a crewless gun Humvee shows the pose (a manned turret aims itself)
            if (g.kind == 1 && !g.gunner.valid()) { GameVehicle& m = const_cast<GameVehicle&>(g); m.turretYaw = g_gunTest.yaw; m.gunPitch = g_gunTest.pitch; m.recoil = g_gunTest.recoil; }
        return true;
    }
    if (L.verb == "board") {
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        if (!s || a.size() < 3) { err = "board SQUAD X Z"; return true; }
        Command c; c.type = CommandType::BoardVehicle; c.squads = {s->id}; c.pos = ground(w, fa(a, 1), fa(a, 2));
        w.commands().push(c);
        return true;
    }
    if (L.verb == "drivestraight" || L.verb == "driveline") {   // TEST HOOK: drivestraight N X Z (straight line, stops when
        // blocked: ram tests) / driveline N X Z (straight at it, but blocked -> the normal unstick: reverse + re-plan)
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        const int v = s ? w.vehicles().vehicleOf(s->id) : -1;
        if (v < 0 || a.size() < 3) { err = L.verb + " SQUAD X Z (squad aboard a vehicle)"; return true; }
        if (!w.vehicles().driveStraight(ctx, v, ground(w, fa(a, 1), fa(a, 2)))) err = "vehicle cannot drive";
        else if (L.verb == "driveline") if (GameVehicle* g = w.vehicles().get(v)) g->straight = false;
        return true;
    }
    if (L.verb == "damagevehicle") {   // TEST HOOK: damagevehicle K HP
        const int k = (int)fa(a, 0);
        auto& all = const_cast<std::vector<GameVehicle>&>(w.vehicles().all());
        if (k < 1 || k > (int)all.size() || a.size() < 2) { err = "damagevehicle K HP"; return true; }
        w.vehicles().damage(ctx, all[(size_t)k - 1], fa(a, 1), "test");
        return true;
    }
    if (L.verb == "cars") {   // cars X Z R: print the parked city cars near (X, Z) (test authoring)
        AppState* app = w.app();
        if (!app || a.size() < 3) { err = "cars X Z R"; return true; }
        const float x = fa(a, 0), z = fa(a, 1), r = fa(a, 2);
        for (uint32_t i = 0; i < app->vehicles.count(); ++i) {
            const auto& c = app->vehicles.vehicle(i);
            if (c.removed || std::hypot(c.p[0] - x, c.p[2] - z) > r) continue;
            float cx, cz, hx, hz, yaw; app->vehicles.groundBox(i, cx, cz, hx, hz, yaw);
            std::printf("  car %u at %.1f %.1f half %.1f x %.1f yaw %.2f state %d\n", i, cx, cz, hx, hz, yaw, (int)c.state);
        }
        return true;
    }
    if (L.verb == "removecar") {   // TEST HOOK (r19 #9): removecar X Z: the parked city car there vanishes at once
        AppState* app = w.app();
        const uint32_t car = app && a.size() >= 2 ? app->vehicles.parkedAt(fa(a, 0), fa(a, 1), 1.f) : UINT32_MAX;
        if (car == UINT32_MAX || !app->vehicles.removeVehicle(car)) { err = "removecar X Z (no parked car within 1 m)"; return true; }
        std::printf("  removed car %u\n", car);
        return true;
    }
    // [VEHICLES HOOK] r18 street props: props X Z R (list, test authoring), knockprop X Z [DIRX DIRZ [SPEED]] (knock the
    // nearest knockable prop within 2 m over, default direction +z, 8 m/s)
    if (L.verb == "props") {
        AppState* app = w.app();
        if (!app || a.size() < 3) { err = "props X Z R"; return true; }
        const float x = fa(a, 0), z = fa(a, 1), r = fa(a, 2);
        const CityProps& P = app->cityProps;
        const NavGrid* nav = ctx.nav;
        std::printf("  props: %u known, %u down\n", P.count(), P.downCount());
        for (uint32_t i = 0; i < P.count(); ++i) {
            const CityProp& p = P.prop(i);
            if (std::hypot(p.x - x, p.z - z) > r) continue;
            std::printf("  prop %u %s at %.2f %.2f y %.2f knockable %d down %d cell %.2f %.2f top %.2f walkable %d\n", i, P.name(i).c_str(), p.x, p.z,
                        p.y, (int)P.knockable(i), (int)p.down, p.cellX, p.cellZ, p.top,
                        nav && nav->ready() && p.top > -1e8f ? (int)nav->walkable(p.cellX, p.cellZ) : -1);
        }
        return true;
    }
    if (L.verb == "knockprop") {
        AppState* app = w.app();
        if (!app || a.size() < 2) { err = "knockprop X Z [DIRX DIRZ [SPEED]]"; return true; }
        const uint32_t id = app->cityProps.propAt(fa(a, 0), fa(a, 1), 2.f);
        if (id == UINT32_MAX) { err = "no knockable prop within 2 m"; return true; }
        if (!app->cityProps.knock(id, fa(a, 2, 0.f), fa(a, 3, 1.f), fa(a, 4, 8.f))) err = "prop not knockable";
        else std::printf("  knocked prop %u %s\n", id, app->cityProps.name(id).c_str());
        return true;
    }
    if (L.verb == "soakdrive") {   // TEST HOOK (soak): soakdrive SQUAD R SEED -> a random reachable street goal within R m
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        const int v = s ? w.vehicles().vehicleOf(s->id) : -1;
        GameVehicle* g = v >= 0 ? w.vehicles().get(v) : nullptr;
        if (!g || a.size() < 3) { err = "soakdrive SQUAD R SEED (squad aboard a vehicle)"; return true; }
        uint32_t rng = (uint32_t)fa(a, 2) * 2654435761u + 12345u;
        V3 goal;
        if (!w.vehicles().randomGoal(ctx, g->pos, fa(a, 1), rng, goal)) { err = "no reachable goal"; return true; }
        SDL_Log("soak: leg to %.1f %.1f (from %.1f %.1f)", goal.x, goal.z, g->pos.x, g->pos.z);
        if (!w.vehicles().drive(ctx, v, goal)) SDL_Log("soak: drive refused (no route)");
        return true;
    }
    if (L.verb == "clearahead") {   // clearahead SQUAD: the driver of the squad's Humvee clears the car in front
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        if (!s) { err = "clearahead SQUAD"; return true; }
        Command c; c.type = CommandType::VehicleClearCar; c.squads = {s->id};
        w.commands().push(c);
        return true;
    }
    if (L.verb == "unload" || L.verb == "drivemode") {
        const Squad* s = squadNo(ctx, (int)fa(a, 0));
        if (!s) { err = L.verb + " SQUAD"; return true; }
        Command c; c.type = L.verb == "unload" ? CommandType::UnloadVehicle : CommandType::VehicleMode; c.squads = {s->id};
        c.count = (a.size() > 1 && a[1] == "quiet") ? 1 : 0;
        if (L.verb == "unload") for (size_t k = 1; k < a.size(); ++k) {   // unload N [MEMBER ...]: only these squad members (1-based)
            const int m = std::atoi(a[k].c_str());
            if (m >= 1 && m <= (int)s->members.size()) c.soldiers.push_back(s->members[(size_t)m - 1]);
        }
        w.commands().push(c);
        return true;
    }
    return false;
}

// metrics: vehicles vehicle_lights vehicles_landed vehicles_boarded vehicles_unloaded vehicles_arrived vehicles_blocked
//          vehicle K aboard|phase|x|z|speed|hp|mode|obstacle|pitch|roll|dist X Z   (K = 1-based)
//          R21 gun Humvee: vehicle K ammo|mag|reserve|reloading|ammostate|resupplying|fired|hastarget; turret_tracers
//          turret_tracers_drawn turret_reloads turret_resupplies turret_resupplied
//          squad_aboard N   (members of squad N inside a vehicle)
bool vehicleMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const Vehicles& vs = w.vehicles();
    const Vehicles::Stats& st = vs.stats();
    if (m == "vehicles") { out = (double)vs.all().size(); return true; }
    if (m == "vehicle_lights") {   // r18 #3: Humvees with their head / tail lights on (crew aboard, not wrecked)
        out = 0;
        for (const GameVehicle& v : vs.all()) out += vehicleLightsOn(v) ? 1 : 0;
        return true;
    }
    if (m == "vehicles_landed") { out = st.landed; return true; }
    if (m == "vehicles_boarded") { out = st.boarded; return true; }
    if (m == "vehicles_unloaded") { out = st.unloaded; return true; }
    if (m == "vehicles_away_unloads") { out = st.awayUnloads; return true; }   // r18: unloads sided away from zombies
    if (m == "vehicles_arrived") { out = st.arrived; return true; }
    if (m == "vehicles_blocked") { out = st.blocked; return true; }
    if (m == "vehicles_driven") { out = st.driven; return true; }
    if (m == "vehicles_rams") { out = st.rams; return true; }
    if (m == "vehicles_destroyed") { out = st.destroyed; return true; }
    if (m == "vehicles_crew_killed") { out = st.crewKilled; return true; }
    if (m == "vehicles_runovers") { out = st.runOvers; return true; }
    if (m == "vehicles_clear_orders") { out = st.clearOrders; return true; }  // 2c: driver out to clear a car
    if (m == "vehicles_cars_cleared") { out = st.carsCleared; return true; }
    if (m == "vehicles_reboarded") { out = st.reboarded; return true; }
    if (m == "vehicles_board_rewalks") { out = st.boardRewalks; return true; }   // boarders sent on to the door again after a fight
    if (m == "vehicles_reverses") { out = st.reverses; return true; }          // backing out of a tight spot
    if (m == "vehicles_squeezes") { out = st.squeezes; return true; }          // last-resort escapes (wedged)
    if (m == "vehicles_props") { out = st.propsKnocked; return true; }
    if (m == "vehicles_three_point") { out = st.threePoint; return true; }    // R19 #10: 3-point turns started
    if (m == "vehicles_stuck") { out = st.stuckEvents; return true; }          // soak: 8 s without progress while driving
    if (m == "vehicles_gave_up") { out = st.gaveUp; return true; }
    if (m == "vehicles_shake_offs") { out = st.shakeOffs; return true; }       // R19: zombies knocked off a moving Humvee
    if (m == "turret_rounds") { out = st.turretRounds; return true; }          // R20 gun Humvee
    if (m == "turret_bursts") { out = st.turretBursts; return true; }
    if (m == "turret_kills") { out = st.turretKills; return true; }
    if (m == "turret_tracers") { out = st.turretTracers; return true; }        // R21: rounds queued for tracers (every round)
    if (m == "turret_tracers_drawn") { out = (double)g_turretTracersDrawn; return true; }   // R21: tracers spawned by the renderer
    if (m == "turret_reloads") { out = st.turretReloads; return true; }        // R21: belt changes
    if (m == "turret_resupplies") { out = st.turretResupplies; return true; }  // R21: collects at a container / crate
    if (m == "turret_resupplied") { out = st.turretResupplied; return true; }  // R21: rounds taken from supply points
    if (m == "driver_repairs") { out = st.driverRepairs; return true; }
    if (m == "crew_bailouts") { out = st.bailOuts; return true; }
    if (m == "gun_recrews") { out = st.recrews; return true; }
    if (m == "vehicles_backups") { out = st.backups; return true; }           // R19 #10: reversed straight to a goal behind
    if (m == "vehicles_pile_pushes") { out = st.pilePushes; return true; }    // R18: corpse piles pushed out of the path         // R18: street props knocked down
    if (m == "vehicles_zombie_damage") { out = st.zombieDamage; return true; } // 2b: hp lost to zombies pressing on it
    if (m == "vehicles_zombie_hits") { out = st.zombieHits; return true; }
    // [VEHICLES HOOK] r18 street props: props_down | prop_down X Z (a knocked prop within 2 m) | walkable X Z (soldier NavGrid)
    if (m == "props_down") { const AppState* app = w.app(); out = app ? app->cityProps.downCount() : 0; return true; }
    if (m == "prop_down" || m == "walkable") {
        if (k + 2 > a.size()) { err = m + " X Z"; return true; }
        const float x = (float)std::atof(a[k].c_str()), z = (float)std::atof(a[k + 1].c_str());
        k += 2;
        if (m == "walkable") { const NavGrid* nav = w.context().nav; out = nav && nav->ready() && nav->walkable(x, z) ? 1 : 0; return true; }
        out = 0;
        if (const AppState* app = w.app())
            for (uint32_t i = 0; i < app->cityProps.count(); ++i) {
                const CityProp& p = app->cityProps.prop(i);
                if (p.down && std::hypot(p.x - x, p.z - z) < 2.f) { out = 1; break; }
            }
        return true;
    }
    if (m == "nav_stale" || m == "nav_diff") {   // r19 #9: nav_stale|nav_diff X0 Z0 X1 Z1 (NavGrid patch vs full rebuild)
        if (k + 4 > a.size()) { err = m + " X0 Z0 X1 Z1"; return true; }
        const float x0 = (float)std::atof(a[k].c_str()), z0 = (float)std::atof(a[k + 1].c_str());
        const float x1 = (float)std::atof(a[k + 2].c_str()), z1 = (float)std::atof(a[k + 3].c_str());
        k += 4;
        const NavGrid* nav = w.context().nav;
        AppState* app = w.app();
        int stale = 0;
        const int diff = nav && app ? w.fort().navAudit(*app, *nav, x0, z0, x1, z1, &stale) : 0;
        out = m == "nav_stale" ? stale : diff;
        return true;
    }
    if (m == "squad_aboard") {
        const Squad* s = k < a.size() ? squadNo(w.context(), std::atoi(a[k].c_str())) : nullptr;
        if (!s) { err = "squad_aboard N"; return true; }
        ++k; out = 0;
        for (const SoldierId& id : s->members) if (w.context().soldiers->valid(id) && vehiclePost(w.context().soldiers->building[id.index])) out += 1;
        return true;
    }
    if (m == "gunmuzzle") {   // [GUN HUMVEE ASSETS] gunmuzzle K x|y|z|dx|dy|dz|ok|kind: gunMuzzleWorld at the `gunpose` pose
        const int n = k < a.size() ? std::atoi(a[k].c_str()) : 0;
        if (n < 1 || n > (int)vs.all().size() || k + 1 >= a.size()) { err = "gunmuzzle K x|y|z|dx|dy|dz|ok|kind"; return true; }
        const GameVehicle& v = vs.all()[(size_t)n - 1];
        const std::string f = a[k + 1];
        k += 2;
        V3 p, d;
        const bool ok = gunMuzzleWorld(v, g_gunTest.yaw, g_gunTest.pitch, p, d);
        if (f == "x") out = p.x; else if (f == "y") out = p.y; else if (f == "z") out = p.z;
        else if (f == "dx") out = d.x; else if (f == "dy") out = d.y; else if (f == "dz") out = d.z;
        else if (f == "ok") out = ok ? 1 : 0; else if (f == "kind") out = v.kind;
        else err = "field x|y|z|dx|dy|dz|ok|kind";
        return true;
    }
    if (m == "vehicle") {
        const int n = k < a.size() ? std::atoi(a[k].c_str()) : 0;
        if (n < 1 || n > (int)vs.all().size() || k + 1 >= a.size()) { err = "vehicle K aboard|phase|x|z|speed|hp|mode|obstacle|pitch|roll|dist X Z"; return true; }
        const GameVehicle& v = vs.all()[(size_t)n - 1];
        const std::string f = a[k + 1];
        k += 2;
        if (f == "aboard") out = (double)v.crew.size();
        else if (f == "phase") out = (double)v.phase;
        else if (f == "x") out = v.pos.x;
        else if (f == "z") out = v.pos.z;
        else if (f == "speed") out = v.sim.speed;
        else if (f == "hp") out = v.hp;
        else if (f == "attackers") out = v.attackers;
        else if (f == "kind") out = v.kind;
        else if (f == "turret") out = v.turretYaw;
        else if (f == "ontarget") out = v.onTarget ? 1 : 0;
        else if (f == "hastarget") out = v.hasTarget ? 1 : 0;
        else if (f == "gunner") out = v.gunner.valid() ? 1 : 0;
        else if (f == "driver") out = v.driver.valid() ? 1 : 0;
        else if (f == "repairing") out = (double)v.repairing.size();
        else if (f == "ammo") out = v.mag < 0 ? vs.cfg.turretMagazine + vs.cfg.turretReserve : v.mag + v.reserve;   // R21 turret
        else if (f == "mag") out = v.mag < 0 ? vs.cfg.turretMagazine : v.mag;
        else if (f == "reserve") out = v.mag < 0 ? vs.cfg.turretReserve : v.reserve;
        else if (f == "reloading") out = v.reloadT > 0.f ? 1 : 0;
        else if (f == "ammostate") out = vs.turretAmmoState(v);   // 0 fine, 1 low, 2 out
        else if (f == "resupplying") out = v.resupplying ? 1 : 0;
        else if (f == "fired") out = v.firedSinceSet;             // rounds since the last setvehicleammo
        else if (f == "clearing") out = (double)v.clearing.size();
        else if (f == "mode") out = v.mode == DriveMode::Fast ? 0 : 1;
        else if (f == "obstacle") out = v.obstacle != ~0u ? 1 : 0;
        else if (f == "pitch") out = v.sim.pitch * 180.0 / kPi;
        else if (f == "roll") out = v.sim.roll * 180.0 / kPi;
        else if (f == "dist") {
            if (k + 1 >= a.size() + 1 || k + 1 > a.size()) { err = "vehicle K dist X Z"; return true; }
            const float x = (float)std::atof(a[k].c_str()), z = (float)std::atof(a[k + 1].c_str());
            k += 2; out = std::hypot(v.pos.x - x, v.pos.z - z);
        } else err = "field aboard|phase|x|z|speed|hp|mode|obstacle|pitch|roll|dist";
        return true;
    }
    return false;
}

} // namespace ttz::game
