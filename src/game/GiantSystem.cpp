// Giants, Session B core (G1): registry, tick order, movement / steering, poses + footfalls for D. See GiantSystem.h.
#include "game/GiantSystem.h"

#include "app/App.h"
#include "city/Json.h"
#include "game/GameContext.h"
#include "game/GameWorld.h"
#include "game/GiantNav.h"
#include "game/Structures.h"
#include "game/Walls.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

namespace ttz::game {

namespace { double nowMsG() { return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); } }

namespace {
// docs/GIANTS_APPROVED.md (numbers marked open are UNAPPROVED proposals; balance.json "giants" overrides)
GiantTierSpec g_spec[3] = {
    // footprint = the bounding radius of the approved voxel model at rest (tools/giant_lab/giant_model.js buildGiant: Hulk
    // club arm 3.0 m, Behemoth 5.8 m, Colossus 12.4 m with the extra arm): the whole body stays clear of facades
    // name       h      hp     speed cycle atk   impact splash unit  struct foot reach sacs sacR  sacU  sacS  fallR fallU fallS  coreR coreU coreS
    {"Hulk",     5.25f, 400.f, 1.3f, 1.7f, 2.2f, 0.56f, 3.0f, 100.f, 400.f, 3.0f, 3.5f, 7,  2.0f, 40.f, 100.f, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f},
    {"Behemoth", 10.5f, 1500.f, 1.0f, 2.6f, 3.2f, 0.60f, 5.0f, 150.f, 1000.f, 5.8f, 6.5f, 12, 3.5f, 60.f, 250.f, 5.5f, 999.f, 3000.f, 0.f, 0.f, 0.f},
    {"Colossus", 21.0f, 6000.f, 0.8f, 4.6f, 4.2f, 0.58f, 9.0f, 250.f, 2400.f, 12.5f, 9.0f, 19, 5.5f, 90.f, 500.f, 9.8f, 999.f, 3000.f, 12.f, 200.f, 1500.f},
};
constexpr float kMaxTurn[3] = {1.05f, 0.70f, 0.52f};   // rad/s yaw rate (60 / 40 / 30 deg/s)
int ti(GiantTier t) { return std::clamp((int)t - 1, 0, 2); }
float wrapPi(float a) { while (a > 3.14159265f) a -= 6.2831853f; while (a < -3.14159265f) a += 6.2831853f; return a; }
}

const GiantTierSpec& giantSpec(GiantTier t) { return g_spec[ti(t)]; }

void loadGiantSpecs(const std::string& path) {
    std::ifstream f(path);
    if (!f) return;
    std::stringstream ss; ss << f.rdbuf();
    const std::string text = ss.str();
    json::Value root;
    if (!json::Parser(text).parse(root)) return;
    const json::Value& g = root["giants"];
    if (g.type != json::Value::Object) return;
    static const char* keys[3] = {"hulk", "behemoth", "colossus"};
    for (int k = 0; k < 3; ++k) {
        const json::Value& o = g[keys[k]];
        if (o.type != json::Value::Object) continue;
        GiantTierSpec& s = g_spec[k];
        auto rd = [&](const char* n, float& v) { if (o.has(n)) v = o[n].f(v); };
        rd("h", s.h); rd("hp", s.hp); rd("speed", s.speed); rd("cycle", s.cycle); rd("attackTime", s.attackTime);
        rd("impactFrac", s.impactFrac); rd("splash", s.splash); rd("unitDmg", s.unitDmg); rd("structDmg", s.structDmg);
        rd("footprint", s.footprint); rd("reach", s.reach); rd("sacBurstR", s.sacBurstR); rd("sacUnitDmg", s.sacUnitDmg);
        rd("sacStructDmg", s.sacStructDmg); rd("fallR", s.fallR); rd("fallUnitDmg", s.fallUnitDmg); rd("fallStructDmg", s.fallStructDmg);
        rd("coreR", s.coreR); rd("coreUnitDmg", s.coreUnitDmg); rd("coreStructDmg", s.coreStructDmg);
        if (o.has("sacs")) s.sacs = o["sacs"].i(s.sacs);
    }
}

GiantSystem::GiantSystem() : nav_(std::make_unique<GiantNav>()) {}
GiantSystem::~GiantSystem() = default;

void GiantSystem::init(GameWorld& w, AppState& a, const std::string& balancePath) {
    world = &w; app = &a;
    for (int k = 0; k < 3; ++k) {   // D's converted models are the source of truth for height / sac count
        const GiantTier t = (GiantTier)(k + 1);
        if (giantHeight(t) > 0.f) g_spec[k].h = giantHeight(t);
        if (giantSacCount(t) > 0) g_spec[k].sacs = giantSacCount(t);
    }
    loadGiantSpecs(balancePath);
    nav_->setCity(a.city.loaded() ? &a.city : nullptr);
}

GiantEntity* GiantSystem::get(uint32_t id) { for (GiantEntity& g : giants_) if (g.id == id) return &g; return nullptr; }
const GiantEntity* GiantSystem::get(uint32_t id) const { for (const GiantEntity& g : giants_) if (g.id == id) return &g; return nullptr; }

bool GiantSystem::setGoal(uint32_t id, V3 goal) {
    GiantEntity* g = get(id);
    if (!g) return false;
    g->goal = goal; g->hasGoal = true; g->pathValid = false; g->stuckFor = 0.f; g->planPending = false;
    return true;
}

uint32_t GiantSystem::spawn(GiantTier tier, V3 pos, float yaw) {
    const double t0 = nowMsG();
    const uint32_t id = spawnBody(tier, pos, yaw);
    stats_.maxSpawnMs = std::max(stats_.maxSpawnMs, nowMsG() - t0);
    return id;
}

uint32_t GiantSystem::spawnBody(GiantTier tier, V3 pos, float yaw) {
    GiantEntity g;
    g.id = nextId_++;
    g.tier = tier;
    const GiantTierSpec& s = giantSpec(tier);
    // never inside a building: the nearest spot within 30 m where the footprint fits. Its tiles may still be decoding
    // (nav worker): then the giant is placed by placePending() on a later tick (not drawn, not moving until then)
    if (nav_->ready()) {
        const float m = 30.f + s.footprint + 1.f;
        if (nav_->require(pos.x - m, pos.z - m, pos.x + m, pos.z + m)) {
            V3 fit;
            if (!nav_->nearestFit(pos, s.footprint, 30.f, fit)) { SDL_Log("giants: spawn refused at %.1f %.1f (no room for a %s)", pos.x, pos.z, s.name); return 0; }
            pos = fit;
            pos.y = nav_->ground(pos.x, pos.z);
        } else g.placed = false;
    }
    g.pos = pos; g.yaw = yaw;
    g.hp = g.hpMax = s.hp;
    g.goal = pos;
    // sacs: body-local centres from the converted model at its idle pose (giantSocketWorld "sacK" of a giant at the origin
    // facing +Z); a spread placeholder without assets
    g.sacs.resize((size_t)s.sacs);
    GiantPose rest; rest.tier = tier; rest.pos = {0, 0, 0}; rest.yaw = 0.f; rest.clip = GiantClip::Idle; rest.t = 0.f;
    for (int k = 0; k < s.sacs; ++k) {
        GiantSac& sc = g.sacs[(size_t)k];
        sc.r = s.h * 0.035f;
        const std::string nm = "sac" + std::to_string(k);
        V3 p;
        if (giantSocketWorld(rest, nm.c_str(), p)) { sc.local = p; continue; }
        const float a = 2.3999632f * k, hh = s.h * (0.45f + 0.45f * std::fmod(k * 0.618034f, 1.f));
        sc.local = {std::sin(a) * s.footprint * 0.5f, hh, std::cos(a) * s.footprint * 0.4f};
    }
    giants_.push_back(std::move(g));
    ++stats_.spawned;
    return giants_.back().id;
}

void GiantSystem::tick(GameContext& ctx, float dt) {
    const double t0 = nowMsG();
    tickBody(ctx, dt);
    stats_.tickMs = nowMsG() - t0;
    stats_.maxTickMs = std::max(stats_.maxTickMs, stats_.tickMs);
}

void GiantSystem::tickBody(GameContext& ctx, float dt) {
    planBudget_ = 1;
    ctx_ = &ctx;
    double navT = nowMsG();   // G1's own share of the tick (nav cache, placement, steering, separation; hooks excluded)
    if (nav_->ready()) {
        nav_->beginTick();
        if (app) {   // the sim window (+ 64 m) stays resident: director spawn points, giants walking in
            const Sandbox& sb = app->sandbox;
            nav_->require(sb.originX - 64.f, sb.originZ - 64.f, sb.originX + sb.gridW * sb.cellSize + 64.f, sb.originZ + sb.gridH * sb.cellSize + 64.f);
        }
        const double tp = nowMsG();
        stats_.maxCacheMs = std::max(stats_.maxCacheMs, tp - navT);
        placePending();
        stats_.maxPlaceMs = std::max(stats_.maxPlaceMs, nowMsG() - tp);
    }
    if (fx_.events.size() > 8192) fx_.events.clear();   // nobody consumed them (D's GiantFx::tick not wired yet)
    double navMs = nowMsG() - navT;
    giantsSpawnTick(ctx, *this, dt);
    giantsCombatTick(ctx, *this, dt);
    navT = nowMsG();
    for (GiantEntity& g : giants_) {
        g.stateTime += dt;
        if (!g.placed) continue;
        // its surroundings (and the rest of its path) resident, else it waits this tick (tiles decoding)
        bool here = true;
        if (nav_->ready()) {
            const float m = g.footprintRadius() + 24.f;
            here = nav_->require(g.pos.x - m, g.pos.z - m, g.pos.x + m, g.pos.z + m);
            if (g.pathValid && g.pathNext < g.path.size()) {
                float x0 = g.pos.x, z0 = g.pos.z, x1 = g.pos.x, z1 = g.pos.z;
                for (size_t k = g.pathNext; k < g.path.size(); ++k) { x0 = std::min(x0, g.path[k].x); z0 = std::min(z0, g.path[k].z); x1 = std::max(x1, g.path[k].x); z1 = std::max(z1, g.path[k].z); }
                const float e = g.footprintRadius() + 2.f;
                nav_->require(x0 - e, z0 - e, x1 + e, z1 + e);
            }
        }
        if (!here) { g.vel = {}; g.yawRate = 0.f; g.clipT += dt; continue; }
        const double tm = nowMsG();
        if (g.state == GiantEntity::State::Walk) move(g, dt);
        else { g.vel = {}; g.yawRate = 0.f; g.clipT += dt; }
        const double tq = nowMsG();
        stats_.maxMoveMs = std::max(stats_.maxMoveMs, tq - tm);
        if (nav_->ready()) {
            g.pen = g.state == GiantEntity::State::Dead || g.state == GiantEntity::State::Dying ? 0.f : nav_->penetration(g.pos.x, g.pos.z, g.footprintRadius());
            g.maxPen = std::max(g.maxPen, g.pen);
            stats_.maxPen = std::max(stats_.maxPen, g.pen);
        }
        stats_.maxPenMs = std::max(stats_.maxPenMs, nowMsG() - tq);
    }
    const double ts = nowMsG();
    separate(dt);
    stats_.maxSepMs = std::max(stats_.maxSepMs, nowMsG() - ts);
    navMs += nowMsG() - navT;
    stats_.maxNavTickMs = std::max(stats_.maxNavTickMs, navMs);
    ++stats_.navTicks;
    if (navMs > 2.0) ++stats_.navSlowTicks;
    giantsWorldTick(ctx, *this, dt);
    const size_t before = giants_.size();
    giants_.erase(std::remove_if(giants_.begin(), giants_.end(), [](const GiantEntity& g) { return g.state == GiantEntity::State::Dead && g.stateTime > kDeadLinger; }), giants_.end());
    stats_.removed += before - giants_.size();
    fillPoses();
}

void GiantSystem::move(GiantEntity& g, float dt) {
    const GiantTierSpec& s = g.spec();
    const float r = s.footprint;
    const bool toTarget = g.hasTarget;
    const V3 dest = toTarget ? g.target : g.goal;
    const float stop = toTarget ? (g.stopDist >= 0.f ? g.stopDist : s.reach * 0.8f) : 0.75f;
    const float distDest = std::hypot(dest.x - g.pos.x, dest.z - g.pos.z);
    auto idle = [&]() {
        g.vel = {}; g.yawRate = 0.f; g.stuckFor = 0.f; g.progressT = 0.f; g.progressBest = 1e9f;
        if (g.clip != GiantClip::Idle) { g.clip = GiantClip::Idle; g.clipT = 0.f; }
        g.clipT += dt; g.clipSpeed = 1.f;
    };
    if ((!toTarget && !g.hasGoal) || distDest <= stop) {
        if (!toTarget && g.hasGoal && distDest <= stop) { g.hasGoal = false; g.pathValid = false; }
        // a target in reach: face it (G3 starts the attack)
        if (toTarget && distDest > 0.1f) {
            const float want = std::atan2(dest.x - g.pos.x, dest.z - g.pos.z);
            const float d = std::clamp(wrapPi(want - g.yaw), -kMaxTurn[ti(g.tier)] * dt, kMaxTurn[ti(g.tier)] * dt);
            g.yaw = wrapPi(g.yaw + d);
        }
        idle();
        return;
    }
    // (re)plan: no path, destination moved (> 4 m or 15 % of the way), periodic refresh for a moving target
    g.repathIn -= dt;
    const bool moved = g.pathValid && std::hypot(dest.x - g.pathDest.x, dest.z - g.pathDest.z) > std::max(4.f, 0.15f * distDest);
    if (!g.pathValid || moved || (toTarget && g.repathIn <= 0.f)) {
        std::vector<V3> pts;
        // one plan computed per tick (no spikes from several giants replanning together); Pending = the search box's
        // tiles are still decoding on the nav worker or the tick's plan is taken: retried next tick
        GiantNav::Plan res = GiantNav::Plan::Pending;
        if (!nav_->ready()) { pts.push_back(dest); res = GiantNav::Plan::Ok; }
        // far destinations are planned in legs of at most kPlanHorizon m (bounded search box: no long-plan spikes); the
        // leg's end is a waypoint, the giant replans from it towards the real destination
        const bool partial = distDest > kPlanHorizon;
        const V3 legTo = partial ? V3{g.pos.x + (dest.x - g.pos.x) * kPlanHorizon / distDest, 0.f, g.pos.z + (dest.z - g.pos.z) * kPlanHorizon / distDest} : dest;
        if (!g.planPending) { g.planTo = legTo; g.planPartial = partial; }   // one request at a time: its goal is kept while it runs
        if (nav_->ready() && planBudget_ > 0) {
            res = nav_->plan(g.id, g.pos, g.planTo, r, pts);
            if (res != GiantNav::Plan::Pending) --planBudget_;
        }
        g.planPending = res == GiantNav::Plan::Pending;
        if (res != GiantNav::Plan::Pending) g.pathPartial = g.planPartial;
        if (res == GiantNav::Plan::Pending) {
            // keep following the current path towards a moved / refreshed target; a new goal waits standing
            if (!g.pathValid || g.pathNext >= g.path.size()) { idle(); return; }
        } else {
            const bool ok = res == GiantNav::Plan::Ok;
            ++g.repaths; ++stats_.repaths;
            if (!ok) ++stats_.pathFails;
            g.pathFailed = !ok;
            g.path = std::move(pts);
            g.pathNext = 0;
            g.pathValid = true;
            g.pathDest = dest;
            g.repathIn = ok ? 3.f : 2.f;
            g.progressBest = 1e9f; g.progressT = 0.f;
            if (!ok) {   // no route: stay put (G3 may pick another target); retried every 2 s
                g.path.clear();
            }
        }
    }
    if (g.pathNext >= g.path.size() && g.pathPartial && !g.pathFailed) { g.pathValid = false; idle(); return; }   // leg done: next leg
    if (g.pathNext >= g.path.size()) {
        if (!g.pathFailed && !toTarget) { g.hasGoal = false; g.pathValid = false; }
        idle();
        return;
    }
    // follow: advance past waypoints within reach, or when the one after is already in straight view
    const float adv = std::max(1.2f, r * 0.4f);
    while (g.pathNext < g.path.size()) {
        const V3& w = g.path[g.pathNext];
        const bool last = g.pathNext + 1 == g.path.size();   // the goal itself: reached within the stop radius, not the corner radius
        if (std::hypot(w.x - g.pos.x, w.z - g.pos.z) > (last && !toTarget && !g.pathPartial ? std::min(adv, stop) : adv)) break;
        ++g.pathNext; g.progressBest = 1e9f; g.progressT = 0.f;
    }
    if (g.pathNext >= g.path.size()) { idle(); return; }
    V3 w = g.path[g.pathNext];
    if (g.pathNext + 1 == g.path.size() && toTarget && !g.pathPartial) w = dest;   // the last leg aims at the live target
    const float dw = std::hypot(w.x - g.pos.x, w.z - g.pos.z);
    // steering: bounded yaw rate, slow down while the heading error is large (turn almost on the spot)
    const float want = std::atan2(w.x - g.pos.x, w.z - g.pos.z);
    const float err = wrapPi(want - g.yaw);
    const float maxTurn = kMaxTurn[ti(g.tier)];
    // smooth the yaw rate itself (no snapping from one turn direction to the other)
    const float wantRate = std::clamp(err * 2.0f, -maxTurn, maxTurn);
    const float rateStep = maxTurn * 3.f * dt;
    g.yawRate += std::clamp(wantRate - g.yawRate, -rateStep, rateStep);
    g.yaw = wrapPi(g.yaw + g.yawRate * dt);
    g.maxYawRate = std::max(g.maxYawRate, std::fabs(g.yawRate));
    const float ae = std::fabs(wrapPi(want - g.yaw));
    float speed = s.speed * std::clamp(std::cos(ae), 0.15f, 1.f);
    if (ae > 1.2f) speed = s.speed * 0.1f;
    const float remaining = toTarget ? distDest - stop : dw + 0.5f;
    speed = std::min(speed, std::max(0.f, remaining) / dt);
    float step = speed * dt;
    const float fx = std::sin(g.yaw), fz = std::cos(g.yaw);
    V3 np{g.pos.x + fx * step, g.pos.y, g.pos.z + fz * step};
    // never into a building: the step may not raise the footprint penetration; try slides along the wall
    bool okStep = true;
    if (nav_->ready() && step > 0.f) {
        const float pen0 = g.pen;
        auto penAt = [&](V3 p) { return nav_->penetration(p.x, p.z, r); };
        if (penAt(np) > pen0) {
            okStep = false;
            for (float da : {0.35f, -0.35f, 0.7f, -0.7f, 1.05f, -1.05f}) {
                const float a = g.yaw + (err >= 0 ? da : -da);
                V3 q{g.pos.x + std::sin(a) * step * 0.8f, g.pos.y, g.pos.z + std::cos(a) * step * 0.8f};
                if (penAt(q) <= pen0) { np = q; okStep = true; break; }
            }
            if (!okStep) np = g.pos;
        }
    }
    // player walls / gates and structures are not nav obstacles (a giant smashes them, G3), but it never walks through
    // them: it stops at its body core (0.6 x footprint) in front of a solid piece until the slam has broken it
    bool fortBlocked = false;
    if (step > 0.f) {
        const float core = 0.6f * r;
        const float before = fortGap(g.pos), after = fortGap(np);
        if (after < core && after < before) { np = g.pos; fortBlocked = true; ++stats_.fortStops; }
    }
    const V3 old = g.pos;
    g.pos = np;
    if (nav_->ready()) g.pos.y = nav_->ground(g.pos.x, g.pos.z);
    const float moved2 = std::hypot(g.pos.x - old.x, g.pos.z - old.z);
    g.vel = {(g.pos.x - old.x) / dt, 0.f, (g.pos.z - old.z) / dt};
    // stuck detection: no 0.5 m of progress towards the current waypoint in 2 s -> repath; > 5 s -> unstick
    const float dNow = std::hypot(w.x - g.pos.x, w.z - g.pos.z);
    if (fortBlocked) { g.progressT = 0.f; g.stuckFor = 0.f; }   // waiting to smash a wall: not stuck
    else if (dNow < g.progressBest - 0.5f) { g.progressBest = dNow; g.progressT = 0.f; g.stuckFor = 0.f; }
    else {
        g.progressT += dt;
        if (g.progressT > 2.f) {
            g.stuckFor += dt;
            g.maxStuck = std::max(g.maxStuck, g.stuckFor);
            if (g.progressT > 2.f && g.progressT - dt <= 2.f) { g.pathValid = false; }   // repath once
            if (g.stuckFor > 3.f) {   // unstick: back off to the nearest roomy spot behind, then repath
                V3 fit;
                if (nav_->ready() && nav_->nearestFit({g.pos.x - fx * r, 0.f, g.pos.z - fz * r}, r + 1.f, 12.f, fit) &&
                    nav_->segmentClear(g.pos, fit, r)) {
                    g.path.insert(g.path.begin() + g.pathNext, fit);
                }
                g.pathValid = false;
                ++g.unsticks; ++stats_.unsticks;
                g.progressT = 0.f; g.progressBest = 1e9f; g.stuckFor = 0.f;
            }
        }
    }
    // walk cycle: the baked walk clip (D: giantClipInfo) sets the cycle length, the ground speed at playback rate 1 and the
    // footfall times (feet planted: clip time advances by distance / clip speed); Footfall events at the striking limb.
    // Without assets: spec cycle, two (Behemoth four) strikes per cycle, feet placed from the footprint.
    const GiantClipInfo* wi = giantClipInfo(g.tier, GiantClip::Walk);
    const float len = wi && wi->length > 0.f ? wi->length : s.cycle;
    const float clipV = wi && wi->speed > 0.f ? wi->speed : s.speed;   // m/s at rate 1
    const float ph0 = g.walkPhase;
    g.walkPhase += moved2 / std::max(0.05f, clipV * len);
    if (moved2 > 0.f) {
        auto emit = [&](V3 p) {
            GiantFxEvent e;
            e.kind = GiantFxKind::Footfall; e.tier = g.tier; e.giant = g.id;
            e.pos = p; e.dir = {fx, 0.f, fz};
            fx_.events.push_back(e);
        };
        if (wi && !wi->footfalls.empty()) {
            for (size_t k = 0; k < wi->footfalls.size(); ++k) {
                const float f = wi->footfalls[k] / len;   // 0..1
                // crossed f (or f + 1) in (ph0, walkPhase]
                if (!((ph0 < f && f <= g.walkPhase) || (ph0 < f + 1.f && f + 1.f <= g.walkPhase))) continue;
                GiantPose pose; pose.tier = g.tier; pose.pos = g.pos; pose.yaw = g.yaw; pose.clip = GiantClip::Walk; pose.t = wi->footfalls[k];
                V3 p = g.pos;
                if (k < wi->footfallParts.size()) giantSocketWorld(pose, wi->footfallParts[k].c_str(), p);
                p.y = g.pos.y;
                emit(p);
            }
        } else {
            const int strikes = g.tier == GiantTier::Behemoth ? 4 : 2;
            const int k0 = (int)std::floor(ph0 * strikes), k1 = (int)std::floor(g.walkPhase * strikes);
            for (int k = k0 + 1; k <= k1; ++k) {
                const int foot = k % strikes;
                const float side = (foot % 2 ? 1.f : -1.f) * r * 0.3f, fwd = g.tier == GiantTier::Behemoth ? (foot < 2 ? -0.4f : 0.4f) * r : 0.f;
                emit({g.pos.x + std::cos(g.yaw) * side + fx * fwd, g.pos.y, g.pos.z - std::sin(g.yaw) * side + fz * fwd});
            }
        }
    }
    g.walkPhase -= std::floor(g.walkPhase);
    if (moved2 > 1e-4f) {
        g.clip = GiantClip::Walk;
        g.clipT = g.walkPhase * len;
        g.clipSpeed = std::clamp(moved2 / dt / clipV, 0.f, 2.f);
    } else {
        if (g.clip != GiantClip::Idle) { g.clip = GiantClip::Idle; g.clipT = 0.f; }
        g.clipT += dt; g.clipSpeed = 1.f;
    }
}

// distance from p to the nearest solid player wall piece (its surface) or structure (2 m radius): 1e9 when none near
float GiantSystem::fortGap(V3 p) const {
    float best = 1e9f;
    if (ctx_ && ctx_->walls) {
        const Walls& W = *ctx_->walls;
        for (const WallPiece& wp : W.pieces()) {
            if (!wp.solid()) continue;
            const WallNode &a = W.nodes()[wp.a], &b = W.nodes()[wp.b];
            if (std::fabs(a.x - p.x) > 40.f && std::fabs(b.x - p.x) > 40.f) continue;
            if (std::fabs(a.y - p.y) > 3.f) continue;   // on a roof: not in its way (and out of its reach)
            const float ex = b.x - a.x, ez = b.z - a.z, L2 = ex * ex + ez * ez;
            const float t = L2 > 1e-6f ? std::clamp(((p.x - a.x) * ex + (p.z - a.z) * ez) / L2, 0.f, 1.f) : 0.f;
            best = std::min(best, std::hypot(a.x + ex * t - p.x, a.z + ez * t - p.z) - 0.5f * Walls::width(wp.type));
        }
    }
    if (world)
        for (const Structure& st : world->structures().all())
            if (st.solid() && std::fabs(st.pos.y - p.y) <= 3.f) best = std::min(best, std::hypot(st.pos.x - p.x, st.pos.z - p.z) - 2.f);
    return best;
}

// giants spawned while their tiles were decoding: placed (nearest fit within 30 m) once resident, or refused (removed)
void GiantSystem::placePending() {
    for (GiantEntity& g : giants_) {
        if (g.placed) continue;
        const float r = g.footprintRadius(), m = 30.f + r + 1.f;
        if (!nav_->require(g.pos.x - m, g.pos.z - m, g.pos.x + m, g.pos.z + m)) continue;
        V3 fit;
        if (!nav_->nearestFit(g.pos, r, 30.f, fit)) {
            SDL_Log("giants: spawn refused at %.1f %.1f (no room for a %s)", g.pos.x, g.pos.z, g.spec().name);
            g.placed = true; g.state = GiantEntity::State::Dead; g.stateTime = kDeadLinger + 1.f; g.hp = 0.f;   // removed this tick
            continue;
        }
        g.pos = fit;
        g.pos.y = nav_->ground(fit.x, fit.z);
        g.goal = g.hasGoal ? g.goal : g.pos;
        g.placed = true;
    }
}

// giants never stand inside each other: overlapping pairs are eased apart (only where the footprint stays clear of buildings)
void GiantSystem::separate(float dt) {
    for (size_t i = 0; i < giants_.size(); ++i)
        for (size_t j = i + 1; j < giants_.size(); ++j) {
            GiantEntity& a = giants_[i];
            GiantEntity& b = giants_[j];
            if (!a.alive() || !b.alive() || !a.placed || !b.placed) continue;
            const float dx = b.pos.x - a.pos.x, dz = b.pos.z - a.pos.z, d = std::hypot(dx, dz), minD = a.footprintRadius() + b.footprintRadius();
            if (d >= minD) continue;
            const float nx = d > 1e-3f ? dx / d : 1.f, nz = d > 1e-3f ? dz / d : 0.f;
            const float push = std::min(0.5f * (minD - d), 1.0f * dt);
            auto tryMove = [&](GiantEntity& g, float sx) {
                const V3 q{g.pos.x + nx * push * sx, g.pos.y, g.pos.z + nz * push * sx};
                if (!nav_->ready() || nav_->penetration(q.x, q.z, g.footprintRadius()) <= g.pen) { g.pos.x = q.x; g.pos.z = q.z; }
            };
            tryMove(a, -1.f);
            tryMove(b, 1.f);
        }
}

void GiantSystem::fillPoses() {
    // D's giantshow TEST HOOK poses (ids 0x7000..0x7fff) stay; ours are rebuilt
    fx_.poses.erase(std::remove_if(fx_.poses.begin(), fx_.poses.end(), [](const GiantPose& p) { return p.id < 0x7000u || p.id >= 0x8000u; }), fx_.poses.end());
    for (const GiantEntity& g : giants_) {
        if (!g.placed) continue;   // spawn pending (tiles decoding)
        GiantPose p;
        p.id = g.id; p.tier = g.tier; p.pos = g.pos; p.yaw = g.yaw;
        p.clip = g.state == GiantEntity::State::Dying || g.state == GiantEntity::State::Dead ? GiantClip::Death
               : g.state == GiantEntity::State::Attack ? GiantClip::Attack : g.clip;
        p.t = g.clipT; p.speed = g.clipSpeed;
        uint32_t m = 0;
        for (size_t k = 0; k < g.sacs.size() && k < 32; ++k) if (!g.sacs[k].burst) m |= 1u << k;
        p.sacsAlive = m;
        p.damage = g.hpMax > 0.f ? std::clamp(1.f - g.hp / g.hpMax, 0.f, 1.f) : 0.f;
        p.visible = true;
        fx_.poses.push_back(p);
    }
}

void giantsHudList(const GiantSystem& gs, std::vector<GiantHudRow>& out) {
    out.clear();
    for (const GiantEntity& g : gs.giants()) {
        if (g.state == GiantEntity::State::Dead || !g.placed) continue;
        GiantHudRow r;
        r.id = g.id; r.tier = (int)g.tier; r.name = g.spec().name;
        r.head = {g.pos.x, g.pos.y + g.height(), g.pos.z};
        r.hp = g.hp; r.hpMax = g.hpMax;
        r.sacsMax = (int)g.sacs.size();
        for (const GiantSac& s : g.sacs) r.sacs += s.burst ? 0 : 1;
        r.alive = g.alive(); r.dying = g.state == GiantEntity::State::Dying;
        out.push_back(r);
    }
}

} // namespace ttz::game
