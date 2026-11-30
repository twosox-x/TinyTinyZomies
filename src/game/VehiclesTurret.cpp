// R20 gun Humvee (owner-approved preview, docs/R20_APPROVED.md section 1): turret targeting and firing, the engineer
// driver's repair job, and the crew bailing out of a wreck. CPU only (headless testable); drawn by VehiclesGame.cpp.
//
//   Roles      : crew = engineer driver (crew.front(), hidden) + MG gunner (on the turret; his own weapon hidden while
//                aboard). The turret works while the gunner is aboard.
//   Targeting  : the exact nearest zombies the horde reports around the body capsules (SoldierContact::nearPos); beyond
//                that the coarse zombie field picks a direction and the middle capsule carries it as a lock point, so the
//                horde returns the exact zombie there (lockPos), as for soldiers' long-range locks.
//   Traverse   : rate-limited (turretRate rad/s) towards the target; the gun elevates within -0.35 .. +0.18 rad
//                (negative = up, approved part limits). Fires only on target (within turretOnTarget rad), also while
//                the Humvee drives.
//   Fire       : turretRpm in bursts of burstMin..burstMax, burstPause between bursts; every round is a real Combat
//                HitRequest (queued with the soldiers' rounds) credited to the gunner (kills / rewards), a TurretShot
//                cue (R20 turret_mg sound), a ShotEvent (turret = true) and noise; recoil 4 cm (drawn).
//   Ammo (R21) : a real pool (owner: no endless ammo): belt (turretMagazine) + reserve (turretReserve); every round takes
//                one from the belt; an empty belt is changed from the reserve in turretReload s (also topped up when no
//                target is in sight and the belt is below half); belt + reserve empty -> the turret stops (empty
//                click on target every 1.2 s, as soldiers). Low / out of ammo with the squads' rule (lowAmmoFraction of
//                the full load): the crew squad's SQ_LOW_AMMO / SQ_OUT_OF_AMMO show the turret's state while the gunner
//                is aboard (pins, "out of ammo" notice, roster), and the ammo callout fires once per low spell.
//                Resupply: parked (not driving) within turretResupplyReach m of a landed container / crate with MG
//                stock and the gunner aboard: every turretCollectTime s (the soldiers' collect_ammo clip) the crew takes
//                what the vehicle misses from the point's MG stock (Logistics::collect: finite, conserved), into the
//                reserve; the belt is changed from it as usual.
//   Tracers    : every round (MG tracer cadence: GameRender::tracerEvery[MG] = 1) is queued for the renderer
//                (TurretShotFx): an MG muzzle flash at the drawn muzzle and an MG tracer along the round (VehiclesGame).
//   Driver     : parked, damaged below driverRepairBelow, no zombie within driverRepairSafe for 2 s: the engineer
//                steps out by the front-left door, repairs at the front wheel (one engineer: VehicleConfig::repairTime
//                engineer-seconds for the whole bar) and climbs back in when done or when zombies come close. The
//                gunner stays on the turret. (Clearing a car in front: Vehicles::clearCar, the driver = crew.front().)
//   Wreck      : the crew bails out (bailDamage of their health) next to the burning wreck as their hybrid squad
//                (MG + engineer), which can board an empty gun Humvee again (normal Board order).
#include "game/Combat.h"
#include "game/Config.h"
#include "game/Logistics.h"
#include "game/NavGrid.h"
#include "game/SoldierAnim.h"
#include "game/Vehicles.h"

#include <SDL3/SDL_log.h>

#include <algorithm>
#include <cmath>

namespace ttz::game {

namespace {
constexpr float kPi = 3.14159265f;
float wrapA(float a) { while (a > kPi) a -= 2.f * kPi; while (a < -kPi) a += 2.f * kPi; return a; }
float d2(V3 a, V3 b) { return std::hypot(a.x - b.x, a.z - b.z); }
// approved model metadata (converted vehicles.json "humvee_gun".turret, GunHumvee.h): the ring centre on the roof
// (vehicle model space), the trunnion in the turret frame, the muzzle in the gun frame (bore +Z)
constexpr V3 kRing{0.f, 1.85f, -0.2f};
constexpr V3 kTrunnion{0.f, 0.45f, 0.35f};
constexpr V3 kMuzzle{0.f, -0.025f, 1.45f};
constexpr float kTrunnionUp = 0.45f;
}

bool Vehicles::turretMuzzle(const GameVehicle& v, V3& pos, V3& dir) const {
    const float yaw = v.yaw + v.turretYaw;
    const float cp = std::cos(v.gunPitch);
    dir = {std::sin(yaw) * cp, -std::sin(v.gunPitch), std::cos(yaw) * cp};   // gunPitch < 0: barrel up
    V3 ring = toWorld(v, kRing);
    ring.y = v.pos.y + kRing.y;
    const float cy = std::cos(yaw), sy = std::sin(yaw);   // turret frame -> world (yaw only; body pitch / roll ignored)
    const V3 trunnion{ring.x + kTrunnion.x * cy + kTrunnion.z * sy, ring.y + kTrunnion.y, ring.z - kTrunnion.x * sy + kTrunnion.z * cy};
    pos = trunnion + dir * (kMuzzle.z - v.recoil) + V3{0.f, kMuzzle.y, 0.f};
    return true;
}

void Vehicles::turretTick(GameContext& ctx, GameVehicle& v) {
    const float dt = ctx.dt;
    v.recoil = std::max(0.f, v.recoil - dt * 0.6f);   // the barrel runs back out
    if (v.mag < 0) { v.mag = cfg.turretMagazine; v.reserve = cfg.turretReserve; }   // R21: delivered loaded
    // roles still aboard?
    auto aboardS = [&](SoldierId s) { return s.valid() && std::find(v.crew.begin(), v.crew.end(), s) != v.crew.end(); };
    if (!aboardS(v.gunner)) v.gunner = SoldierId{};
    if (!aboardS(v.driver) && v.repairing.empty()) v.driver = SoldierId{};
    if (v.phase != VehiclePhase::Ready || !v.gunner.valid() || !ctx.soldiers || !ctx.soldiers->alive(v.gunner.index)) {
        v.hasTarget = v.onTarget = v.lockActive = false; v.burstLeft = 0;
        v.turretYaw += std::clamp(wrapA(-v.turretYaw), -cfg.turretRate * 0.3f * dt, cfg.turretRate * 0.3f * dt);   // parks forward
        return;
    }
    if (ctx.animator) ctx.animator->request(ctx.soldiers->anim[v.gunner.index], AnimAction::Aim, 0.f);   // mg/aim on the turret
    else { ctx.soldiers->anim[v.gunner.index].requested = AnimAction::Aim; ctx.soldiers->anim[v.gunner.index].requestedSpeed = 0.f; }
    // ---- target: exact zombies around the body (contacts of its capsules), else a coarse field sample as a lock point
    V3 ring = toWorld(v, kRing); ring.y = v.pos.y + kRing.y;
    float best = cfg.turretRange; bool exact = false; V3 tgt;
    if (ctx.horde) {
        for (const SoldierContact& c : ctx.horde->contacts()) {
            if ((c.packedId & 0xFFFFu) != kCapsuleIndex || (int)((c.packedId >> 16) / kCapsules) != v.id) continue;
            for (uint32_t q = 0; q < c.nNear; ++q) { const float d = d2(c.nearPos[q], ring); if (d < best) { best = d; tgt = c.nearPos[q]; exact = true; } }
            if (c.lockFound) { const float d = d2(c.lockPos, ring); if (d < best + 4.f && (!exact || d < best)) { best = d; tgt = c.lockPos; exact = true; } }
        }
        if (!exact) {   // coarse acquisition: the nearest field sample in range (the horde answers it exactly next frames)
            const ZombieField& f = ctx.horde->field();
            float fb = cfg.turretRange;
            for (const ZombieFieldTile& t : f.tiles)
                for (uint32_t q = 0; q < t.samples && q < kFieldSamples; ++q) { const float d = d2(t.pos[q], ring); if (d < fb && d > 2.f) { fb = d; tgt = t.pos[q]; } }
            if (fb < cfg.turretRange) { v.lockActive = true; v.lockPos = tgt; v.hasTarget = true; }
            else { v.lockActive = false; v.hasTarget = false; }
        } else { v.lockActive = true; v.lockPos = tgt; v.hasTarget = true; }
    }
    {   // [GIANTS HOOK] a giant in range comes first unless a zombie is right at the Humvee (8 m)
        V3 ga;
        if (giantAim && (!exact || best > 8.f) && giantAim(ring, cfg.turretRange, ga)) {
            tgt = ga - V3{0.f, 1.0f, 0.f};   // the bursts aim 1 m above the target point
            exact = true; v.lockActive = true; v.lockPos = tgt; v.hasTarget = true;
        }
    }
    v.exactTarget = exact;
    if (v.hasTarget) v.target = tgt;
    // ---- traverse + elevation (rate-limited)
    float err = 0.f;
    if (v.hasTarget) {
        const float want = wrapA(std::atan2(v.target.x - ring.x, v.target.z - ring.z) - v.yaw);
        err = wrapA(want - v.turretYaw);
        v.turretYaw = wrapA(v.turretYaw + std::clamp(err, -cfg.turretRate * dt, cfg.turretRate * dt));
        err = wrapA(want - v.turretYaw);
        const float dist = std::max(1.f, d2(v.target, ring));
        const float elev = std::atan2(v.target.y + 1.0f - (ring.y + kTrunnionUp), dist);
        const float wantP = std::clamp(-elev, -0.35f, 0.18f);
        v.gunPitch += std::clamp(wantP - v.gunPitch, -1.5f * dt, 1.5f * dt);
    } else {
        v.turretYaw += std::clamp(wrapA(-v.turretYaw), -cfg.turretRate * 0.3f * dt, cfg.turretRate * 0.3f * dt);
        v.gunPitch += std::clamp(-v.gunPitch, -0.5f * dt, 0.5f * dt);
    }
    v.onTarget = v.hasTarget && v.exactTarget && std::fabs(err) < cfg.turretOnTarget;
    turretAmmo(ctx, v);
    // ---- ammo: no firing while the belt is changed; dry (belt + reserve empty): an empty click on target, no rounds
    if (v.reloadT > 0.f || v.mag <= 0) {
        if (v.burstLeft > 0) { v.burstLeft = 0; v.burstCool = cfg.burstPause; }
        v.fireT = std::max(0.f, v.fireT);
        if (v.mag <= 0 && v.reserve <= 0 && v.onTarget) {
            v.clickT -= dt;
            if (v.clickT <= 0.f) { v.clickT = 1.2f; V3 mp, md; turretMuzzle(v, mp, md); if (ctx.events) ctx.events->cues.push_back({AudioCueKind::EmptyClick, mp, 0.8f}); }
        }
        return;
    }
    // ---- bursts
    v.fireT = std::max(-0.05f, v.fireT - dt);
    v.burstCool = std::max(0.f, v.burstCool - dt);
    if (!v.onTarget) { if (v.burstLeft > 0) { v.burstLeft = 0; v.burstCool = cfg.burstPause; } return; }
    if (v.burstLeft == 0 && v.burstCool <= 0.f) {
        const uint32_t h = ((v.rounds + 1u) * 2654435761u) ^ ((uint32_t)v.id * 40503u);
        v.burstLeft = cfg.burstMin + (int)(h % (uint32_t)std::max(1, cfg.burstMax - cfg.burstMin + 1));
        ++stats_.turretBursts;
    }
    const SoldierPool& P = *ctx.soldiers;
    while (v.burstLeft > 0 && v.fireT <= 0.f && v.mag > 0) {
        V3 mp, md;
        turretMuzzle(v, mp, md);
        const V3 aim = v.target + V3{0.f, 1.0f, 0.f};
        uint32_t rng = ((v.rounds + 7u) * 747796405u + 2891336453u) ^ (uint32_t)v.id;   // same value: explicit parentheses (-Wparentheses)
        const V3 dir = Combat::spreadDir(aim - mp, cfg.turretSpread, rng);
        HitRequest h;
        h.origin = mp; h.dir = dir;
        h.maxDist = cfg.turretRange + 5.f;
        h.damage = cfg.turretDamage;
        h.shooterPacked = v.gunner.packed();
        turretHits_.push_back(h);
        ++v.rounds; ++stats_.turretRounds; v.lastShotT = ctx.time;
        --v.mag; ++v.firedSinceSet;
        {   // R21 tracer (every round, the MG cadence): stop estimate = the aimed point along the ray, else the range
            const float along = dot(aim - mp, dir);
            TurretShotFx f; f.vehicle = v.id; f.origin = mp; f.dir = dir;
            f.dist = along > 1.f && along < h.maxDist + 30.f ? along + 0.3f : h.maxDist;
            if (turretFx_.size() >= 256) turretFx_.erase(turretFx_.begin(), turretFx_.begin() + 128);   // nobody draws (headless)
            turretFx_.push_back(f);
            ++stats_.turretTracers;
        }
        v.recoil = 0.04f;
        if (ctx.events) {
            ShotEvent s;
            s.shooter = v.gunner; s.cls = SoldierClass::MachineGunner; s.origin = mp; s.dir = dir; s.maxDist = h.maxDist; s.damage = h.damage; s.turret = true;
            ctx.events->shots.push_back(s);   // progression "first shot" (its sound: the TurretShot cue)
            ctx.events->cues.push_back({AudioCueKind::TurretShot, mp, 1.f});
            NoiseEvent n; n.pos = mp; n.intensity = cfg.turretNoise; n.radius = cfg.turretNoiseRadius; n.duration = 2.f;
            ctx.events->noise.push_back(n);
        }
        (void)P;
        v.fireT += 60.f / std::max(60.f, cfg.turretRpm);
        if (--v.burstLeft == 0) v.burstCool = cfg.burstPause;
        if (v.mag <= 0) { v.burstLeft = 0; v.burstCool = cfg.burstPause; }   // belt empty: change it (next tick)
    }
}

int Vehicles::turretAmmoState(const GameVehicle& v) const {
    if (v.mag < 0) return 0;   // not loaded yet (full at its first tick)
    const int total = v.mag + v.reserve;
    if (total <= 0) return 2;
    return total < (int)std::ceil(cfg.turretLowAmmo * (float)turretFull()) ? 1 : 0;
}

// R21: belt changes, resupply at a container / crate, ammo state (callout, the crew squad's ammo flags)
void Vehicles::turretAmmo(GameContext& ctx, GameVehicle& v) {
    const float dt = ctx.dt;
    const bool gunnerIn = v.gunner.valid();   // turretTick cleared it unless aboard
    // ---- belt change: empty, or topped up when nothing is in sight and the belt is below half
    if (v.reloadT > 0.f) {
        v.reloadT -= dt;
        if (v.reloadT <= 0.f) {
            v.reloadT = 0.f;
            const int n = std::min(std::max(0, cfg.turretMagazine - v.mag), v.reserve);
            v.mag += n; v.reserve -= n;
            ++stats_.turretReloads;
        }
    } else if (gunnerIn && v.reserve > 0 && v.mag < cfg.turretMagazine && (v.mag <= 0 || (!v.hasTarget && v.mag < cfg.turretMagazine / 2))) {
        v.reloadT = std::max(0.05f, cfg.turretReload);
        V3 mp, md; turretMuzzle(v, mp, md);
        if (ctx.events) ctx.events->cues.push_back({AudioCueKind::Reload, mp, 1.f});
    }
    // ---- resupply: parked beside a landed container / crate with MG stock, the gunner aboard to load
    const int missing = std::max(0, turretFull() - v.mag - v.reserve);
    const SupplyPoint* at = nullptr;
    if (gunnerIn && missing > 0 && ctx.logistics && !v.driving && std::fabs(v.sim.speed) < 0.3f) {
        float best = cfg.turretResupplyReach;
        for (const SupplyPoint& p : ctx.logistics->points()) {
            if (!p.alive || !p.landed || p.stock[(size_t)AmmoType::MachineGun] <= 0) continue;
            const float d = d2(p.pos, v.pos);
            if (d <= best) { best = d; at = &p; }
        }
    }
    v.resupplying = at != nullptr;
    if (at) {
        v.collectT += dt;
        if (v.collectT >= cfg.turretCollectTime) {
            v.collectT = 0.f;
            const int n = ctx.logistics->collect(at->id, AmmoType::MachineGun, missing);
            v.reserve += n;
            if (n > 0) { ++stats_.turretResupplies; stats_.turretResupplied += (uint32_t)n; }
            if (ctx.events && n > 0) ctx.events->cues.push_back({AudioCueKind::Reload, v.pos, 0.6f});
        }
    } else v.collectT = 0.f;
    // ---- state: the ammo callout once per low spell; the crew squad's flags follow the turret while the gunner is aboard
    const int st = turretAmmoState(v);
    if (st > 0 && v.ammoState == 0 && ctx.events) ctx.events->cues.push_back({AudioCueKind::CalloutAmmo, v.pos, 1.f});
    v.ammoState = st;
    if (gunnerIn && ctx.squads && ctx.soldiers && ctx.soldiers->valid(v.gunner))
        if (Squad* s = ctx.squads->get(ctx.soldiers->squad[v.gunner.index])) {
            s->flags &= ~(uint32_t)(SQ_LOW_AMMO | SQ_OUT_OF_AMMO);
            if (st == 1) s->flags |= SQ_LOW_AMMO;
            if (st == 2) s->flags |= SQ_LOW_AMMO | SQ_OUT_OF_AMMO;
        }
}

void Vehicles::driverJobs(GameContext& ctx, GameVehicle& v) {
    if (!ctx.soldiers) return;
    SoldierPool& P = *ctx.soldiers;
    const float dt = ctx.dt;
    // nearest zombie (exact contacts of the body capsules)
    float nearest = 1e9f;
    if (ctx.horde)
        for (const SoldierContact& c : ctx.horde->contacts())
            if ((c.packedId & 0xFFFFu) == kCapsuleIndex && (int)((c.packedId >> 16) / kCapsules) == v.id) nearest = std::min(nearest, c.nearestDist);
    // ---- the engineer out repairing: walk to the front wheel, hammer, back in
    for (size_t k = 0; k < v.repairing.size();) {
        GameVehicle::Repairer& r = v.repairing[k];
        const uint32_t i = r.s.index;
        if (!P.valid(r.s) || !P.alive(i) || v.phase != VehiclePhase::Ready) { v.repairing.erase(v.repairing.begin() + (long)k); continue; }
        const float d = d2(P.pos[i], r.spot);
        const bool threat = nearest < 0.6f * cfg.driverRepairSafe;
        bool back = threat || v.hp >= v.maxHp;
        if (!back && r.phase == 1) {
            if (d < 1.4f) r.phase = 2;
            else if (P.state[i] == SoldierState::Idle && P.stateTime[i] > 2.f) walkTo(ctx, i, r.spot);
        }
        if (!back && r.phase == 2) {
            if (P.state[i] == SoldierState::Idle && d < 2.2f) {
                const V3 w = toWorld(v, {-0.9f, 0.f, 1.65f});
                P.yaw[i] = std::atan2(w.x - P.pos[i].x, w.z - P.pos[i].z);
                if (ctx.animator) ctx.animator->request(P.anim[i], AnimAction::BuildHammer, 0.f);
                else { P.anim[i].requested = AnimAction::BuildHammer; P.anim[i].requestedSpeed = 0.f; }
                v.hp = std::min(v.maxHp, v.hp + v.maxHp / std::max(1.f, cfg.repairTime) * dt);
                r.t -= dt;
                if (r.t <= 0.f) { r.t = 0.8f; if (ctx.events) ctx.events->cues.push_back({AudioCueKind::ImpactMetal, w, 0.5f}); }   // hammer + sparks
            } else if (P.state[i] == SoldierState::Idle && P.stateTime[i] > 2.f && d > 3.f) walkTo(ctx, i, r.spot);
        }
        if (back) {
            if (v.hp >= v.maxHp) { ++stats_.driverRepairs; notice("Gun Humvee repaired by its driver", false, v.pos); }
            int door = 0;
            if (def.doors.empty() || def.doors[0].jammed || def.doors[0].missing) door = 1;
            if (door < (int)def.doors.size()) { v.boarding.push_back({r.s, door, -1.f}); walkTo(ctx, i, doorWorld(v, door)); if (commitMove) commitMove(r.s, doorWorld(v, door)); }
            v.repairing.erase(v.repairing.begin() + (long)k);
            continue;
        }
        ++k;
    }
    // ---- start a repair: parked, damaged, nobody near, the driver aboard
    const bool aboard = v.driver.valid() && !v.crew.empty() && v.crew.front() == v.driver;
    const bool want = v.phase == VehiclePhase::Ready && aboard && v.repairing.empty() && v.clearing.empty() && !v.driving
                      && std::fabs(v.sim.speed) < 0.3f && v.hp < cfg.driverRepairBelow * v.maxHp && nearest > cfg.driverRepairSafe;
    v.repairWait = want ? v.repairWait + dt : 0.f;
    if (v.repairWait < 2.f) return;
    v.repairWait = 0.f;
    const SoldierId drv = v.driver;
    v.crew.erase(v.crew.begin());
    int door = 0;
    if (def.doors.empty() || def.doors[0].jammed || def.doors[0].missing) door = 1;
    stepOut(ctx, v, drv.index, door);
    GameVehicle::Repairer r;
    r.s = drv; r.phase = 1;
    r.spot = toWorld(v, {-1.75f, 0.f, 1.65f});   // beside the front-left wheel
    if (ctx.nav && ctx.nav->ready()) { V3 o; if (ctx.nav->nearestWalkable(r.spot, 2.5f, o)) r.spot = o; r.spot.y = ctx.nav->surface(r.spot.x, r.spot.z); }
    walkTo(ctx, drv.index, r.spot);
    v.repairing.push_back(r);
    notice("The driver gets out to repair the gun Humvee", false, v.pos);
}

void Vehicles::bailOut(GameContext& ctx, GameVehicle& v) {
    if (!ctx.soldiers) return;
    SoldierPool& P = *ctx.soldiers;
    int k = 0;
    auto out = [&](const SoldierId& s) {
        if (!P.valid(s) || !P.alive(s.index)) return;
        const uint32_t i = s.index;
        const float a = v.yaw + kPi * 0.5f + 1.1f * (float)k++;   // ~5 m from the wreck, side by side
        V3 p = v.pos + V3{std::sin(a) * 5.f, 0.f, std::cos(a) * 5.f};
        if (ctx.nav && ctx.nav->ready()) { V3 o; if (ctx.nav->nearestWalkable(p, 4.f, o)) p = o; p.y = ctx.nav->surface(p.x, p.z); }
        P.post[i] = POST_NONE; P.building[i] = ~0u;
        P.pos[i] = p; P.home[i] = p; P.goal[i] = p; P.vel[i] = {};
        P.path[i] = PathFollow{};
        P.health[i] *= (1.f - cfg.bailDamage);
        P.setState(i, SoldierState::Idle);   // on the ground: SoldierAI engages at once (the gunner with his own MG)
        ++stats_.bailOuts;
    };
    for (const SoldierId& s : v.crew) out(s);
    for (const auto& b : v.boarding) if (b.atDoor >= 0.f) out(b.s);
    v.driver = v.gunner = SoldierId{};
    v.hasTarget = v.onTarget = v.lockActive = false;
    SDL_Log("vehicles: gun Humvee %d wrecked, %d crew bailed out", v.id, k);
}

} // namespace ttz::game
