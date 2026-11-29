// R20 abilities (session C): flight planning, the run, falling bombs, impacts through the engine's systems. See Abilities.h.
#include "game/Abilities.h"

#include "app/App.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/UiR20.h"
#include "lab/MilitaryRenderer.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ttz::game {

namespace {
constexpr float kG = 9.8f;
constexpr float kBayDropY = -1.1f;   // bomb release below the wing centre (bomber_model.js BAY_DROP)
constexpr float kBayX = 1.6f;        // bay offset beside the centreline
constexpr float kBelly = 0.8f;       // wing centre above the flat belly
constexpr float kLevel0 = -60.f, kLevel1 = 45.f;   // level run (m along the heading, relative to the target)
constexpr float kWindow = 30.f;      // A (R20): the altitude rule measures the strip +- 30 m along the run
constexpr float kProfStep = 2.f;     // m: sampled flight profile (glide / climb over towers outside the window)
constexpr float kMaxSlope = 2.75f;   // climb / descent over towers outside the window (up to ~70 deg: gamey pull-up / dive)
constexpr float kEmbers = 10.f;      // s after a pool's main burn while embers may re-flare over unburnt bodies in it
constexpr float kLead = 45.f;        // m before the strip kept level: the bombs' lead (< speed / drag = 40 m)
constexpr float kDespawn = 360.f;    // m past the target: gone
inline float softp(float u, float w) { return u / w > 30.f ? u : w * std::log1p(std::exp(u / w)); }
inline float hash01(int i, int j) { float s = std::sin(i * 12.9898f + j * 78.233f) * 43758.5453f; return s - std::floor(s); }
inline float sm(float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); }
V3 dirOf(float h) { return {std::sin(h), 0.f, std::cos(h)}; }
V3 latOf(float h) { return {std::cos(h), 0.f, -std::sin(h)}; }   // model +X (left of the flight direction)
} // namespace

void Abilities::init(GameWorld& w) {
    w_ = &w;
    app_ = w.app();
    cfg_ = &w.config().abilities;
}

bool Abilities::parse(const std::string& s, AbilityKind& k) {
    if (s == "bomb" || s == "he" || s == "bomb.he" || s == "0") { k = AbilityKind::Bombard; return true; }
    if (s == "flame" || s == "fire" || s == "bomb.fire" || s == "1") { k = AbilityKind::FlameBombard; return true; }
    return false;
}

int Abilities::price(AbilityKind k) const { return cfg_ ? cfg_->price[(size_t)k] : 0; }
float Abilities::cooldown(AbilityKind k) const { return cfg_ ? cfg_->cooldown[(size_t)k] : 0.f; }
float Abilities::cooldownLeft(AbilityKind k) const { return w_ ? (float)std::max(0.0, readyAt_[(size_t)k] - w_->context().time) : 0.f; }
bool Abilities::canAfford(AbilityKind k) const { return w_ && w_->economy().canAfford(price(k)); }

float Abilities::heightAt(float x, float z) const {
    if (!app_) return 0.f;
    const Sandbox& sb = app_->sandbox;
    const int cx = (int)std::floor((x - sb.originX) / sb.cellSize), cz = (int)std::floor((z - sb.originZ) / sb.cellSize);
    if (cx >= 0 && cz >= 0 && cx < sb.gridW && cz < sb.gridH && sb.heightOverride.size() == (size_t)sb.gridW * sb.gridH)
        return sb.heightOverride[(size_t)cz * sb.gridW + cx];
    return app_->cityRenderer.heightAt(x, z);   // outside the simulation window: the renderer's coarse 4 m grid
}

RunPlan Abilities::planHeading(V3 target, float h) const {
    RunPlan p;
    const AbilityConfig& C = *cfg_;
    const V3 d = dirOf(h), l = latOf(h);
    p.heading = h;
    p.corridorHalfW = C.corridorHalf;
    p.groundY = heightAt(target.x, target.z);
    const float half = 0.5f * C.stripLength;
    p.aimStart = target - d * half; p.aimEnd = target + d * half;
    p.aimStart.y = heightAt(p.aimStart.x, p.aimStart.z); p.aimEnd.y = heightAt(p.aimEnd.x, p.aimEnd.z);
    const int n = std::clamp(C.bombs, 1, 10);
    for (int i = 0; i < 10; ++i) {
        const int k = std::min(i, n - 1);
        const float side = (k % 2) ? 1.f : -1.f, s = -half + C.stripLength * (n > 1 ? (float)k / (n - 1) : 0.5f);
        const float lx = side * 2.4f + (hash01(k, 3) - 0.5f) * 0.8f;
        V3 a = target + d * s + l * lx;
        a.y = heightAt(a.x, a.z);
        p.aimPoints[i] = a;
    }
    // corridor along the level run, sampled every 0.75 m (the sim grid's cell)
    float top = -1e9f, ts = 0, tl = 0;
    const float st = 0.75f;
    const float w0 = -half - kWindow, w1 = half + kWindow;   // the strip +- 30 m along the run (A's rule)
    for (float s = w0; s <= w1; s += st)
        for (float q = -C.corridorHalf; q <= C.corridorHalf; q += st) {
            const V3 c = target + d * s + l * q;
            const float y = heightAt(c.x, c.z);
            if (y > top) { top = y; ts = s; tl = q; }
        }
    p.maxTop = std::max(top, p.groundY);
    p.altitude = p.maxTop + C.clearance;
    p.corridorA = target + d * w0; p.corridorB = target + d * w1;
    p.corridorA.y = p.corridorB.y = p.altitude;
    p.ok = p.altitude - p.groundY <= C.ceiling;
    if (!p.ok) {
        // the blocker: corridor cells above the limit within 20 m of the tallest one
        const float lim = p.groundY + C.ceiling - C.clearance;
        V3 mn{1e9f, p.groundY, 1e9f}, mx{-1e9f, top, -1e9f};
        for (float s = ts - 20.f; s <= ts + 20.f; s += st)
            for (float q = std::max(-C.corridorHalf, tl - 20.f); q <= std::min(C.corridorHalf, tl + 20.f); q += st) {
                const V3 c = target + d * s + l * q;
                if (heightAt(c.x, c.z) <= lim) continue;
                mn.x = std::min(mn.x, c.x); mn.z = std::min(mn.z, c.z); mx.x = std::max(mx.x, c.x); mx.z = std::max(mx.z, c.z);
            }
        p.hasBlocker = mx.x >= mn.x;
        p.blockerMin = mn; p.blockerMax = mx;
        p.reason = "No clear run on this heading";
    }
    return p;
}

RunPlan Abilities::plan(AbilityKind, V3 target, float headingRad) const {
    RunPlan base;
    if (!cfg_ || !app_) { base.reason = "Unavailable"; return base; }
    const Sandbox& sb = app_->sandbox;
    if (target.x < sb.originX || target.z < sb.originZ || target.x > sb.originX + sb.gridW * sb.cellSize || target.z > sb.originZ + sb.gridH * sb.cellSize) {
        base.reason = "Target outside the simulated area";
        return base;
    }
    base = planHeading(target, headingRad);
    if (base.ok) { levelOver(base, target); if (base.ok) return base; }
    const float step = std::max(1.f, cfg_->autoTurnStepDeg) * 3.14159265f / 180.f, mx = cfg_->autoTurnMaxDeg * 3.14159265f / 180.f + 1e-4f;
    for (float a = step; a <= mx; a += step)
        for (float sg : {1.f, -1.f}) {
            RunPlan p = planHeading(target, headingRad + sg * a);
            if (p.ok) levelOver(p, target);
            if (p.ok) { p.autoTurned = true; return p; }
        }
    return base;
}

float Abilities::along(const Run& r, float T) const { return -cfg_->approach + cfg_->speed * std::max(0.f, T); }
float Abilities::yOf(const Run& r, float s) const {
    const float base = r.wing + 0.25f * softp(kLevel0 - s, 6.f) + 0.35f * softp(s - kLevel1, 6.f);
    if (r.prof.empty()) return base;
    const float u = std::clamp((s + cfg_->approach) / kProfStep, 0.f, (float)(r.prof.size() - 1));
    const size_t i = std::min((size_t)u, r.prof.size() - 2);
    const float f = u - (float)i;
    return std::max(base, r.prof[i] + (r.prof[i + 1] - r.prof[i]) * f);
}

// The glide-in and climb-out clear every structure in the corridor outside the measured window: required wing heights
// (tallest + clearance + belly) there, spread with a maximum slope so the bomber climbs / descends over them in time.
// prof[i]: minimum wing height at s = -approach + i * kProfStep.
void Abilities::envelope(V3 target, V3 d, V3 l, std::vector<float>& prof) const {
    const AbilityConfig& C = *cfg_;
    const float half = 0.5f * C.stripLength, w0 = -half - kWindow, w1 = half + kWindow, st = 0.75f;
    const int n = (int)((C.approach + kDespawn) / kProfStep) + 2;
    std::vector<float> req((size_t)n, -1e9f);
    for (int i = 0; i < n; ++i) {
        const float s = -C.approach + i * kProfStep;
        if (s >= w0 && s <= w1) continue;
        float top = -1e9f;
        for (float a = s - 0.5f * kProfStep; a < s + 0.5f * kProfStep; a += st)
            for (float q = -C.corridorHalf; q <= C.corridorHalf; q += st) {
                const V3 c = target + d * a + l * q;
                top = std::max(top, heightAt(c.x, c.z));
            }
        req[(size_t)i] = top + C.clearance + kBelly;
    }
    prof.assign((size_t)n, -1e9f);
    for (int i = 0; i < n; ++i)
        for (int j = 0; j < n; ++j)
            if (req[(size_t)j] > -1e8f) prof[(size_t)i] = std::max(prof[(size_t)i], req[(size_t)j] - kMaxSlope * kProfStep * (float)std::abs(i - j));
}

// The run over the strip stays level at the window rule's altitude; the glide-in / climb-out steepen (up to ~70 deg) to clear
// towers beyond the window. Only when even that reaches into the release zone (first .. last release from the drop
// physics, +-5 m) does the level run fly higher.
void Abilities::levelOver(RunPlan& p, V3 target) const {
    std::vector<float> prof;
    envelope(target, dirOf(p.heading), latOf(p.heading), prof);
    const float half = 0.5f * cfg_->stripLength, V = cfg_->speed, K = std::max(cfg_->drag, 1e-3f);
    for (int it = 0; it < 4; ++it) {
        // the release zone at this altitude: the bombs' lead from the drop physics, +-5 m
        const float tf = std::sqrt(2.f * std::max(0.5f, p.altitude + kBelly + kBayDropY - p.groundY) / kG);
        const float lead = V * (1.f - std::exp(-K * tf)) / K;
        float need = -1e9f;
        for (float s = -half - lead - 5.f; s <= half - lead + 5.f; s += kProfStep) {
            const size_t i = (size_t)std::clamp((int)std::lround((s + cfg_->approach) / kProfStep), 0, (int)prof.size() - 1);
            need = std::max(need, prof[i]);
        }
        if (need - kBelly <= p.altitude + 1e-3f) break;
        p.altitude = need - kBelly;
    }
    p.corridorA.y = p.corridorB.y = p.altitude;
    if (p.altitude - p.groundY > cfg_->ceiling) { p.ok = false; p.reason = "No clear run on this heading"; }
}

void Abilities::checkClearance(Run& r) const {   // the belly's lowest clearance over the corridor along the whole path
    const AbilityConfig& C = *cfg_;
    const int n = (int)r.prof.size();
    const float st = 0.75f;
    float minClear = 1e9f;
    for (int i = 0; i < n; ++i) {
        const float s = -C.approach + i * kProfStep;
        float top = -1e9f;
        for (float a = s - 0.5f * kProfStep; a < s + 0.5f * kProfStep; a += st)
            for (float q = -C.corridorHalf; q <= C.corridorHalf; q += st) {
                const V3 c = r.target + r.dir * a + r.lat * q;
                top = std::max(top, heightAt(c.x, c.z));
            }
        minClear = std::min(minClear, yOf(r, s) - kBelly - top);
    }
    r.minClear = minClear;
}

bool Abilities::order(AbilityKind k, V3 target, float headingRad, std::string* why) {
    auto refuse = [&](const std::string& t) { ++stats_.refused; if (why) *why = t; return false; };
    if (!w_ || !cfg_) return refuse("Unavailable");
    const float left = cooldownLeft(k);
    if (left > 0.f) { char b[64]; std::snprintf(b, sizeof(b), "Not ready (%.0f s)", std::ceil(left)); return refuse(b); }
    RunPlan p = plan(k, target, headingRad);
    if (!p.ok) return refuse(p.reason.empty() ? "No clear run on this heading" : p.reason);
    GameContext& ctx = w_->context();
    if (!w_->economyMut().spend(price(k), k == AbilityKind::Bombard ? "bombardment" : "flame bombardment", ctx.time)) return refuse("Not enough funding");
    readyAt_[(size_t)k] = ctx.time + cooldown(k);
    if (!gibSet_ && app_) { gib0_ = app_->sim.stats().tornApart; gibSet_ = true; }
    Run r;
    r.kind = k; r.plan = p; r.target = target; r.target.y = p.groundY;
    r.dir = dirOf(p.heading); r.lat = latOf(p.heading);
    r.wing = p.altitude + kBelly;
    r.t0 = ctx.time;
    r.n = std::clamp(cfg_->bombs, 1, 10);
    envelope(r.target, r.dir, r.lat, r.prof);
    checkClearance(r);
    stats_.minClearance = r.minClear;
    const float V = cfg_->speed, K = std::max(cfg_->drag, 1e-3f), half = 0.5f * cfg_->stripLength;
    for (int i = 0; i < r.n; ++i) {   // release points from the drop ballistics (bomber_scene.js planRun)
        Bomb& b = r.bombs[i];
        b.aim = p.aimPoints[i];
        const float lz = -half + cfg_->stripLength * (r.n > 1 ? (float)i / (r.n - 1) : 0.5f);
        float zr = lz - 30.f, tf = 2.f;
        for (int it = 0; it < 6; ++it) {
            const float y0 = yOf(r, zr) + kBayDropY - b.aim.y;
            tf = std::sqrt(2.f * std::max(y0, 0.5f) / kG);
            zr = lz - V * (1.f - std::exp(-K * tf)) / K;
        }
        b.zr = zr;
        b.tf = tf;
        b.tr = (zr + cfg_->approach) / V;
        const float side = (i % 2) ? 1.f : -1.f;
        const float lxAim = dot(b.aim - r.target, r.lat);
        b.vel = r.dir * V + r.lat * ((lxAim - side * kBayX) / tf);   // lateral drift to the aim point; vertical 0 at release
    }
    r.tOpen = r.bombs[0].tr - 1.2f;
    r.tClose = r.bombs[r.n - 1].tr + 0.8f;
    r.tEnd = (kDespawn + cfg_->approach) / V;
    lastAlt_ = p.altitude;
    etaPredicted_ = -1.0;
    stats_.aimError = 0.f;
    runs_.push_back(r);
    impacts_.clear();
    ++stats_.runs;
    killAreas_.push_back({r.target, r.dir, ctx.time + r.tEnd + (k == AbilityKind::FlameBombard ? cfg_->poolTime + 10.f : 15.f)});
    return true;
}

void Abilities::impact(Run& r, Bomb& b) {
    b.landed = true;
    ++stats_.landed;
    if (impacts_.empty() && etaPredicted_ > 0.0) stats_.etaError = (float)std::fabs(w_->context().time - etaPredicted_);
    impacts_.push_back(b.pos);
    stats_.aimError = std::max(stats_.aimError, std::hypot(b.pos.x - b.aim.x, b.pos.z - b.aim.z));
    SDL_Log("abilities: impact %s t=%.2f at (%.1f %.1f %.1f)", r.kind == AbilityKind::Bombard ? "HE" : "incendiary", w_->context().time, b.pos.x, b.pos.y, b.pos.z);
    GameContext& ctx = w_->context();
    r.lastImpact = ctx.time;
    const V3 p = b.pos;
    AppState& app = *app_;
    NoiseEvent n; n.pos = p; n.radius = 120.f; n.duration = 6.f; n.intensity = 2.f;
    w_->combat().addNoise(n);
    w_->buildingHorde().noise(n);
    if (r.kind == AbilityKind::Bombard) {
        const float s = cfg_->heScale;
        app.sim.requestExplosion(p.x, p.y + 0.4f, p.z, s);   // zombies: gibs / knockdowns / gore; cars: impulses, damage
        app.renderer.addBlast(p.x, p.y + 0.4f, p.z, s);      // blast volume
        w_->combat().addBlast(p, s);                          // soldiers (friendly fire)
        if (ctx.events) ctx.events->cues.push_back({AudioCueKind::BombBlast, p, s / 1.6f});   // [SOUND HOOK] R20
        for (uint32_t i = 0; i < app.vehicles.count(); ++i) {   // parked cars close by burn (fuse -> blast -> wreck)
            Vehicle& c = app.vehicles.vehicle(i);
            if (c.removed || c.drained || c.state == VehState::Burning || c.state == VehState::Wrecked) continue;
            if (std::hypot(c.p[0] - p.x, c.p[2] - p.z) > cfg_->carRadius) continue;
            if (app.vehicles.parkedAt(c.p[0], c.p[2], 1.5f) != i) continue;   // cars only (not traffic props)
            c.state = VehState::Burning;
            c.fuse = 0.6f + 0.25f * (float)(stats_.carsIgnited % 5);
            ++stats_.carsIgnited;
        }
        if (app.window) app.trauma = std::min(1.f, app.trauma + 0.35f);
    } else {
        const float s = cfg_->fireScale;
        app.renderer.addBlast(p.x, p.y + 0.3f, p.z, s);      // the smaller incendiary burst
        app.sim.requestPush(p.x, p.y + 0.3f, p.z, cfg_->poolRadius + 1.f, 6.f, 0.25f);   // knocked over by the burst
        if (ctx.events) {   // [SOUND HOOK] R20: the incendiary burst, then the pool's burn loop
            ctx.events->cues.push_back({AudioCueKind::IncendiaryBlast, p, 1.f});
            AudioCue c{AudioCueKind::FirePool, p, cfg_->poolRadius / 3.4f};
            c.seconds = cfg_->poolTime;
            ctx.events->cues.push_back(c);
        }
        pools_.push_back({p, ctx.time, -1e9});
        ++stats_.pools;
        if (app.window) app.trauma = std::min(1.f, app.trauma + 0.15f);
    }
}

void Abilities::tick() {
    if (!w_ || !app_) return;
    GameContext& ctx = w_->context();
    const float dt = (float)kTickDt, K = std::max(cfg_->drag, 1e-3f), e = std::exp(-K * dt);
    for (Run& r : runs_) {
        r.T = (float)(ctx.time - r.t0);
        bool falling = false;
        if (!r.flyover && ctx.events) {   // [SOUND HOOK] R20: once per run, at the start of the approach (audio moves it)
            r.flyover = true;
            const float s0 = along(r, r.T);
            AudioCue c{AudioCueKind::BomberFlyover, r.target + r.dir * s0, 1.f};
            c.pos.y = yOf(r, s0);
            c.vel = r.dir * cfg_->speed;
            ctx.events->cues.push_back(c);
        }
        for (int i = 0; i < r.n && ctx.events; ++i) {   // [SOUND HOOK] R20: whistle 1.6 s before the impact (at release if shorter)
            Bomb& b = r.bombs[i];
            if (b.whistled || b.landed || r.T < b.tr + b.tf - 1.6f || r.T < b.tr) continue;
            b.whistled = true;
            ctx.events->cues.push_back({AudioCueKind::BombWhistle, b.aim, 1.f});
        }
        for (int i = 0; i < r.n; ++i) {
            Bomb& b = r.bombs[i];
            if (b.landed) continue;
            if (!b.released) {
                if (r.T < b.tr) { falling = true; continue; }
                b.released = true;
                ++stats_.released;
                const float a = r.T - b.tr;   // released between ticks: start where it is now
                const float side = (i % 2) ? 1.f : -1.f;
                const V3 rel = r.target + r.dir * b.zr + r.lat * (side * kBayX);
                const V3 vh{b.vel.x, 0.f, b.vel.z};
                const float va = dot(vh, r.dir);
                const V3 lat = vh - r.dir * va;
                b.pos = rel + r.dir * (va * (1.f - std::exp(-K * a)) / K) + lat * a;
                b.pos.y = yOf(r, b.zr) + kBayDropY - 0.5f * kG * a * a;
                b.vel = r.dir * (va * std::exp(-K * a)) + lat;   // (lat has no y)
                b.vel.y = -kG * a;
            } else {
                // horizontal drag along the run (exact), gravity
                const float va = dot(V3{b.vel.x, 0.f, b.vel.z}, r.dir);
                const V3 lat = V3{b.vel.x, 0.f, b.vel.z} - r.dir * va;
                b.pos = b.pos + r.dir * (va * (1.f - e) / K) + lat * dt;
                b.pos.y += b.vel.y * dt - 0.5f * kG * dt * dt;
                const float vy = b.vel.y - kG * dt;
                b.vel = r.dir * (va * e) + lat;
                b.vel.y = vy;
            }
            const float g = heightAt(b.pos.x, b.pos.z);
            if (b.pos.y <= g) { b.pos.y = g; impact(r, b); }
            else falling = true;
        }
        if (!falling && r.T >= r.tEnd) r.done = true;
    }
    runs_.erase(std::remove_if(runs_.begin(), runs_.end(), [](const Run& r) { return r.done; }), runs_.end());
    // incendiary pools: a downward flame cone over the pool every 2 s keeps its cells burning (CorpseGas ground fire:
    // zombies and corpses burn there; contained, the fire never spreads); the last cone leaves groundFireTime s of fire
    const float fireTime = w_->config().flame.groundFireTime;
    for (Pool& p : pools_) {
        const double age = ctx.time - p.t0;
        if (ctx.time - p.lastCone < 2.0) continue;
        // burning down: after the main burn, embers flare up only over bodies still lying unburnt in the pool (the last
        // zombies to die in it), for at most kEmbers s, so the strip ends clean of corpses
        const bool embers = age > cfg_->poolTime - fireTime;
        if (embers && (age > cfg_->poolTime - fireTime + kEmbers || w_->gas().corpsesNear(p.pos, 0.9f * cfg_->poolRadius, true) == 0)) continue;
        p.lastCone = ctx.time;
        const float R = cfg_->poolRadius * (age < 1.0 ? 0.6f + 0.4f * (float)age : embers ? 0.9f : 1.f), H = 3.3f;
        FlameCone c;
        c.origin = {p.pos.x, p.pos.y + 0.3f + H, p.pos.z};
        c.dir = {0.f, -1.f, 0.f};
        float lo = p.pos.y;   // the pool spills over kerbs / ledges: reach the lowest ground under it
        for (int k = 0; k < 12; ++k) lo = std::min(lo, heightAt(p.pos.x + R * std::cos(k * 0.5236f), p.pos.z + R * std::sin(k * 0.5236f)));
        c.range = H + 0.4f + (p.pos.y - lo);
        c.coneDeg = std::atan2(R, H) * 180.f / 3.14159265f;
        c.seconds = 2.f;
        c.shooterPacked = 0;
        w_->gas().queueFlame(c);
    }
    pools_.erase(std::remove_if(pools_.begin(), pools_.end(), [&](const Pool& p) { return ctx.time - p.t0 > cfg_->poolTime - fireTime + kEmbers + 0.5; }), pools_.end());
    if (etaPredicted_ < 0.0 && !runs_.empty() && impacts_.empty()) {   // impactIn as the HUD sees it, checked at the first impact
        const std::vector<RunView> v = activeRuns();
        if (!v.empty()) etaPredicted_ = ctx.time + v[0].impactIn;
    }
    if (!runs_.empty() || !pools_.empty()) stats_.airPeak = std::max(stats_.airPeak, app_->sim.stats().airborne);
    killAreas_.erase(std::remove_if(killAreas_.begin(), killAreas_.end(), [&](const Area& a) { return ctx.time > a.until; }), killAreas_.end());
}

void Abilities::noteKills(const std::vector<KillEvent>& kills) {
    if (killAreas_.empty()) return;
    for (const KillEvent& k : kills)
        for (const Area& a : killAreas_) {
            const V3 d = k.pos - a.c;
            const float s = d.x * a.dir.x + d.z * a.dir.z, q = std::fabs(-d.x * a.dir.z + d.z * a.dir.x);
            if (std::fabs(s) <= 0.5f * cfg_->stripLength + 12.f && q <= 14.f) { ++stats_.kills; break; }
        }
}

int Abilities::activePools() const {
    if (!w_) return 0;
    int n = 0;
    for (const Pool& p : pools_) n += w_->context().time - p.t0 <= cfg_->poolTime ? 1 : 0;
    return n;
}

uint32_t Abilities::gibsSinceFirst() const { return gibSet_ && app_ ? app_->sim.stats().tornApart - gib0_ : 0u; }

std::vector<Abilities::RunView> Abilities::activeRuns() const {
    std::vector<RunView> out;
    for (const Run& r : runs_) {
        RunView v;
        v.kind = r.kind;
        v.phase = r.T < r.bombs[0].tr ? 0 : r.T <= r.tClose ? 1 : 2;
        const float s = along(r, r.T);
        v.bomberPos = r.target + r.dir * s;
        v.bomberPos.y = yOf(r, s);
        v.bomberYaw = r.plan.heading;
        float first = 1e9f;   // time to the first impact (estimated before the release, then the next one)
        for (int i = 0; i < r.n; ++i) {
            const Bomb& b = r.bombs[i];
            if (b.landed) continue;
            float tl;
            if (!b.released) tl = b.tr + std::sqrt(2.f * std::max(0.5f, yOf(r, b.zr) + kBayDropY - b.aim.y) / kG);
            else { const float h = std::max(0.f, b.pos.y - b.aim.y), vy = -b.vel.y; tl = r.T + (-vy + std::sqrt(vy * vy + 2.f * kG * h)) / kG; }
            first = std::min(first, tl);
            break;
        }
        v.impactIn = first < 1e8f ? first - r.T : 0.f;
        out.push_back(v);
    }
    return out;
}

void Abilities::bombers(std::vector<BomberPose>& out) const {
    out.clear();
    for (const Run& r : runs_) {
        const float s = along(r, r.T);
        if (s > kDespawn) continue;
        BomberPose p;
        p.kind = r.kind;
        p.pos = r.target + r.dir * s;
        p.pos.y = yOf(r, s);
        p.yaw = r.plan.heading;
        p.pitch = std::atan((yOf(r, s + 1.f) - yOf(r, s - 1.f)) * 0.5f);
        p.doors = sm((r.T - r.tOpen) / 0.6f) - sm((r.T - r.tClose) / 0.6f);
        out.push_back(p);
    }
}

float Abilities::doorsOpen() const {
    for (const Run& r : runs_) return sm((r.T - r.tOpen) / 0.6f) - sm((r.T - r.tClose) / 0.6f);
    return 0.f;
}

void Abilities::bombsFalling(std::vector<BombView>& out) const {
    out.clear();
    for (const Run& r : runs_)
        for (int i = 0; i < r.n; ++i)
            if (r.bombs[i].released && !r.bombs[i].landed) out.push_back({r.bombs[i].pos, r.bombs[i].vel, r.kind == AbilityKind::FlameBombard});
}

// ---- UiR20.h adapter --------------------------------------------------------------------------------------------
void installAbilityHooks(GameWorld& w) {
    UiAbilityHooks& H = w.ui().r20.abilities;
    GameWorld* W = &w;
    H.list = [W](const GameContext&, std::vector<UiAbility>& out) {
        out.clear();
        const Abilities& A = W->abilities();
        const AbilityConfig& C = W->config().abilities;
        for (AbilityKind k : {AbilityKind::Bombard, AbilityKind::FlameBombard}) {
            UiAbility a;
            a.id = Abilities::id(k);
            a.fire = k == AbilityKind::FlameBombard;
            a.label = a.fire ? "Flame bombardment" : "Bombardment";
            a.desc = a.fire ? "The bomber drops incendiary bombs on the marked strip: fire pools burn zombies and get rid of bodies."
                            : "The bomber carpet-bombs the marked strip: zombies are blown apart or knocked down, cars burn. Keep your soldiers clear.";
            a.cost = A.price(k);
            a.cooldown = A.cooldown(k);
            a.remaining = A.cooldownLeft(k);
            a.bombs = std::clamp(C.bombs, 1, 10);
            a.stripLength = C.stripLength;
            a.stripWidth = C.stripWidth;
            for (const Abilities::RunView& v : A.activeRuns()) if (v.kind == k) a.why = "Bomber on its run";
            out.push_back(a);
        }
    };
    H.plan = [W](const GameContext&, const std::string& id, V3 target, float heading, UiRunPlan& out) {
        AbilityKind k;
        if (!Abilities::parse(id, k)) return false;
        const RunPlan p = W->abilities().plan(k, target, heading);
        out.ok = p.ok; out.autoTurned = p.autoTurned; out.heading = p.heading; out.altitude = p.altitude;
        out.start = p.aimStart; out.end = p.aimEnd;
        out.aims.assign(p.aimPoints, p.aimPoints + std::clamp(W->config().abilities.bombs, 1, 10));
        out.why = p.reason;
        return p.ok;
    };
    H.status = [W](const GameContext&, UiRunStatus& out) {
        const std::vector<Abilities::RunView> v = W->abilities().activeRuns();
        if (v.empty()) { out.active = false; return false; }
        out.active = true;
        out.id = Abilities::id(v[0].kind);
        out.impactIn = v[0].impactIn;
        out.target = W->abilities().runTarget(0);
        return true;
    };
    H.call = [W](const GameContext&, const std::string& id, const UiRunPlan& plan, std::string& why) {
        AbilityKind k;
        if (!Abilities::parse(id, k)) { why = "Unknown ability"; return false; }
        const Abilities& A = W->abilities();
        if (A.cooldownLeft(k) > 0.f) { why = "Not ready"; return false; }
        if (!A.canAfford(k)) { why = "Not enough funding"; return false; }
        if (!plan.ok) { why = plan.why.empty() ? "No clear run on this heading" : plan.why; return false; }
        Command c;
        c.type = CommandType::CallAbility;
        c.pos = (plan.start + plan.end) * 0.5f;   // the target (the aim line's middle)
        c.facing = plan.heading;
        c.count = (int)k;
        W->commands().push(c);
        return true;
    };
}

// ---- render: the bomber (LOD by camera distance), its bay doors, falling bombs (MilitaryRenderer props: shadow casters)
namespace {
struct AbQ { float x = 0, y = 0, z = 0, w = 1; };
AbQ aqmul(AbQ a, AbQ b) { return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                                  a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z}; }
AbQ aqaxis(float ax, float ay, float az, float ang) { const float s = std::sin(0.5f * ang); return {ax * s, ay * s, az * s, std::cos(0.5f * ang)}; }
V3 aqrot(AbQ q, V3 v) {
    const V3 u{q.x, q.y, q.z};
    const V3 t{2.f * (u.y * v.z - u.z * v.y), 2.f * (u.z * v.x - u.x * v.z), 2.f * (u.x * v.y - u.y * v.x)};
    return {v.x + q.w * t.x + (u.y * t.z - u.z * t.y), v.y + q.w * t.y + (u.z * t.x - u.x * t.z), v.z + q.w * t.z + (u.x * t.y - u.y * t.x)};
}
void put(MilitaryRenderer& mil, int model, V3 p, AbQ q) {
    MilitaryRenderer::Inst gi{};
    gi.pos[0] = p.x; gi.pos[1] = p.y; gi.pos[2] = p.z; gi.pos[3] = 2.f;
    gi.quat[0] = q.x; gi.quat[1] = q.y; gi.quat[2] = q.z; gi.quat[3] = q.w;
    gi.paint[0] = 1.f; gi.paint[1] = 1.f; gi.paint[2] = 0.f; gi.paint[3] = -1e4f;
    mil.addInstance(model, gi);
}
struct BomberProps { bool init = false; int lod[2] = {-1, -1}, bomb[2] = {-1, -1}; };
BomberProps g_bp;
} // namespace

void drawAbilities(MilitaryRenderer& mil, GameWorld& w, float) {
    if (!g_bp.init) {
        g_bp.init = true;
        g_bp.lod[0] = mil.findProp("bomber"); g_bp.lod[1] = mil.findProp("bomber_lod1");
        g_bp.bomb[0] = mil.findProp("bomb_he"); g_bp.bomb[1] = mil.findProp("bomb_incendiary");
        SDL_Log("abilities: bomber props %d / %d, bombs %d / %d", g_bp.lod[0], g_bp.lod[1], g_bp.bomb[0], g_bp.bomb[1]);
    }
    AppState* app = w.app();
    if (!app || g_bp.lod[0] < 0) return;
    const MilitaryLibrary& lib = mil.library();
    std::vector<Abilities::BomberPose> bs;
    w.abilities().bombers(bs);
    if (w.abilities().display.on) bs.push_back(w.abilities().display.pose);
    const V3 eye = app->camera.eye();
    for (const Abilities::BomberPose& b : bs) {
        const V3 d = b.pos - eye;
        const int prop = std::sqrt(dot(d, d)) > 160.f && g_bp.lod[1] >= 0 ? g_bp.lod[1] : g_bp.lod[0];
        const AbQ q = aqmul(aqaxis(0, 1, 0, b.yaw), aqaxis(1, 0, 0, -b.pitch));
        for (const auto& [m, pv] : lib.props[(size_t)prop].parts) {
            const std::string& n = lib.models[(size_t)m].name;
            float open = 0.f;   // bay doors: hinged on their long edges, rotate about Z by openAngle (bomber_model.js)
            if (n.find("doorLo") != std::string::npos || n.find("doorRi") != std::string::npos) open = 1.75f;
            else if (n.find("doorLi") != std::string::npos || n.find("doorRo") != std::string::npos) open = -1.75f;
            const V3 wp = aqrot(q, {pv[0], pv[1], pv[2]});
            put(mil, m, b.pos + wp, open != 0.f ? aqmul(q, aqaxis(0, 0, 1, open * b.doors)) : q);
        }
    }
    std::vector<Abilities::BombView> bombs;
    w.abilities().bombsFalling(bombs);
    for (const Abilities::BombView& b : bombs) {
        const int prop = g_bp.bomb[b.fire ? 1 : 0];
        if (prop < 0) continue;
        // nose (+Z) along the velocity: yaw, then pitch down
        const float hv = std::hypot(b.vel.x, b.vel.z);
        const AbQ q = aqmul(aqaxis(0, 1, 0, std::atan2(b.vel.x, b.vel.z)), aqaxis(1, 0, 0, std::atan2(-b.vel.y, std::max(hv, 1e-3f))));
        for (const auto& [m, pv] : lib.props[(size_t)prop].parts) put(mil, m, b.pos + aqrot(q, {pv[0], pv[1], pv[2]}), q);
    }
}

// ---- script verbs / metrics (GameScript.cpp)
//   ability bomb|flame X Z HEADING_DEG    order a run (CallAbility command: planned, charged, cooldown) like the HUD
//   abilityplan X Z HEADING_DEG           print the flight plan (test authoring)
//   abilityready bomb|flame               TEST HOOK: clear that cooldown
// metrics: ability_ready K, ability_cooldown K, ability_price K, ability_runs, ability_active, ability_refused,
//   bombs_dropped, bombs_landed, ability_kills, ability_gibs, ability_air_peak, ability_cars, ability_pools, ability_doors, ability_strip_corpses,
//   ability_plan X Z HDG ok|heading|altitude|auto|maxtop|ground|blocker (heading in deg), car_state X Z (-1 none,
//   0 intact 1 damaged 2 burning 3 wrecked: the car nearest within 4 m, now or where it was parked), corpses_near X Z R (gas readback)
namespace {
float fa(const std::vector<std::string>& a, size_t i, float d = 0.f) { return i < a.size() ? (float)std::atof(a[i].c_str()) : d; }
constexpr float kDeg = 3.14159265f / 180.f;
} // namespace

bool abilityVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    if (L.verb == "ability") {
        AbilityKind k;
        if (a.size() < 3 || !Abilities::parse(a[0], k)) { err = "ability bomb|flame X Z [HEADING_DEG]"; return true; }
        Command c;
        c.type = CommandType::CallAbility;
        c.pos = {fa(a, 1), 0.f, fa(a, 2)};
        c.facing = fa(a, 3) * kDeg;
        c.count = (int)k;
        w.commands().push(c);
        return true;
    }
    if (L.verb == "abilityplan") {
        if (a.size() < 2) { err = "abilityplan X Z [HEADING_DEG]"; return true; }
        const RunPlan p = w.abilities().plan(AbilityKind::Bombard, {fa(a, 0), 0.f, fa(a, 1)}, fa(a, 2) * kDeg);
        std::printf("  abilityplan (%.1f %.1f) hdg %.0f: ok %d auto %d heading %.0f altitude %.2f maxtop %.2f ground %.2f%s%s",
                    fa(a, 0), fa(a, 1), fa(a, 2), (int)p.ok, (int)p.autoTurned, p.heading / kDeg, p.altitude, p.maxTop, p.groundY,
                    p.reason.empty() ? "" : " | ", p.reason.c_str());
        if (p.hasBlocker) std::printf(" blocker (%.1f %.1f %.1f)-(%.1f %.1f %.1f)", p.blockerMin.x, p.blockerMin.y, p.blockerMin.z, p.blockerMax.x, p.blockerMax.y, p.blockerMax.z);
        std::printf("\n");
        return true;
    }
    if (L.verb == "abilitymap") {   // debug: abilitymap X Z R STEP: the city height grid as text (rows = z, '.' < 1 m, digits = m / 4)
        if (a.size() < 4) { err = "abilitymap X Z R STEP"; return true; }
        const float x = fa(a, 0), z = fa(a, 1), r = fa(a, 2), st = std::max(0.5f, fa(a, 3));
        for (float zz = z - r; zz <= z + r; zz += st) {
            std::string row;
            for (float xx = x - r; xx <= x + r; xx += st) {
                const float h = w.abilities().heightAt(xx, zz);
                row += h < 1.f ? '.' : (char)('0' + std::min(9, (int)(h / 4.f)));
            }
            std::printf("  %7.1f %s\n", zz, row.c_str());
        }
        return true;
    }
    if (L.verb == "abilitydisplay") {   // captures: abilitydisplay X Y Z YAW_DEG DOORS (0..1) | abilitydisplay off: a static bomber
        if (!a.empty() && a[0] == "off") { w.abilities().display.on = false; return true; }
        if (a.size() < 5) { err = "abilitydisplay X Y Z YAW_DEG DOORS | off"; return true; }
        Abilities::BomberPose& d = w.abilities().display.pose;
        d.kind = AbilityKind::Bombard; d.pos = {fa(a, 0), fa(a, 1), fa(a, 2)}; d.yaw = fa(a, 3) * kDeg; d.pitch = 0.f; d.doors = fa(a, 4);
        w.abilities().display.on = true;
        return true;
    }
    if (L.verb == "abilitylog") {   // debug: bomber poses and falling bombs now
        std::vector<Abilities::BomberPose> bs;
        w.abilities().bombers(bs);
        for (const Abilities::BomberPose& b : bs)
            std::printf("  bomber (%.1f %.1f %.1f) yaw %.2f pitch %.2f doors %.2f\n", b.pos.x, b.pos.y, b.pos.z, b.yaw, b.pitch, b.doors);
        std::vector<Abilities::BombView> bv;
        w.abilities().bombsFalling(bv);
        for (const Abilities::BombView& b : bv) std::printf("  bomb (%.1f %.1f %.1f)\n", b.pos.x, b.pos.y, b.pos.z);
        return true;
    }
    if (L.verb == "abilityready") {
        AbilityKind k;
        if (a.empty() || !Abilities::parse(a[0], k)) { err = "abilityready bomb|flame"; return true; }
        w.abilities().resetCooldown(k);
        return true;
    }
    return false;
}

bool abilityMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const Abilities& A = w.abilities();
    const Abilities::Stats& st = A.stats();
    auto kind = [&](AbilityKind& kk) {
        if (k >= a.size() || !Abilities::parse(a[k], kk)) { err = m + " bomb|flame"; return false; }
        ++k;
        return true;
    };
    AbilityKind kk;
    if (m == "ability_ready") { if (kind(kk)) out = A.cooldownLeft(kk) <= 0.f ? 1 : 0; return true; }
    if (m == "ability_cooldown") { if (kind(kk)) out = A.cooldownLeft(kk); return true; }
    if (m == "ability_price") { if (kind(kk)) out = A.price(kk); return true; }
    if (m == "ability_runs") { out = (double)st.runs; return true; }
    if (m == "ability_active") { out = (double)A.activeRuns().size(); return true; }
    if (m == "ability_refused") { out = (double)st.refused; return true; }
    if (m == "bombs_dropped") { out = (double)st.released; return true; }
    if (m == "bombs_landed") { out = (double)st.landed; return true; }
    if (m == "ability_kills") { out = (double)st.kills; return true; }
    if (m == "ability_gibs") { out = (double)A.gibsSinceFirst(); return true; }
    if (m == "ability_air_peak") { out = (double)st.airPeak; return true; }
    if (m == "ability_cars") { out = (double)st.carsIgnited; return true; }
    if (m == "ability_pools") { out = (double)A.activePools(); return true; }
    if (m == "ability_eta_error") { out = st.etaError; return true; }   // |first impact - (time + impactIn)| of the last run, s
    if (m == "ability_aim_error") { out = st.aimError; return true; }   // largest horizontal miss of a bomb from its aim point (m)
    if (m == "ability_altitude") { out = A.lastAltitude(); return true; }   // the last run's belly over the strip (world y)
    if (m == "ability_clearance") { out = st.minClearance; return true; }   // the last run: lowest belly clearance over the corridor, whole path
    if (m == "ability_doors") { out = A.doorsOpen(); return true; }
    if (m == "ability_plan") {
        if (k + 3 >= a.size()) { err = "ability_plan X Z HDG ok|heading|altitude|auto|maxtop|ground|blocker"; return true; }
        const RunPlan p = A.plan(AbilityKind::Bombard, {fa(a, k), 0.f, fa(a, k + 1)}, fa(a, k + 2) * kDeg);
        const std::string f = a[k + 3];
        k += 4;
        if (f == "ok") out = p.ok ? 1 : 0;
        else if (f == "heading") { out = p.heading / kDeg; }
        else if (f == "altitude") out = p.altitude;
        else if (f == "auto") out = p.autoTurned ? 1 : 0;
        else if (f == "maxtop") out = p.maxTop;
        else if (f == "ground") out = p.groundY;
        else if (f == "blocker") out = p.hasBlocker ? 1 : 0;
        else err = "unknown ability_plan field " + f;
        return true;
    }
    if (m == "car_state") {
        if (k + 1 >= a.size()) { err = "car_state X Z"; return true; }
        const float x = fa(a, k), z = fa(a, k + 1);
        k += 2;
        out = -1;
        AppState* app = w.app();
        if (!app) return true;
        float best = 4.f;
        for (uint32_t i = 0; i < app->vehicles.count(); ++i) {
            const Vehicle& c = app->vehicles.vehicle(i);
            if (c.removed) continue;
            const float d = std::min(std::hypot(c.p[0] - x, c.p[2] - z), std::hypot(c.bp[0] - x, c.bp[2] - z));   // now, or where it was parked (thrown wrecks)
            if (d < best) { best = d; out = (double)c.state; }
        }
        return true;
    }
    if (m == "ability_strip_corpses") {   // corpses (gas readback) within 0.85 x pool radius of the last run's impact points
        out = 0;
        for (const V3& p : A.lastImpacts()) out += w.gas().corpsesNear(p, 0.85f * w.config().abilities.poolRadius);
        return true;
    }
    if (m == "corpses_near") {
        if (k + 2 >= a.size()) { err = "corpses_near X Z R"; return true; }
        out = w.gas().corpsesNear({fa(a, k), 0.f, fa(a, k + 1)}, fa(a, k + 2));
        k += 3;
        return true;
    }
    return false;
}

} // namespace ttz::game
