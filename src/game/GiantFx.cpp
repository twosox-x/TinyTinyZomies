// [GIANT FX] Giant zombie FX, gameplay side (session D): GiantFx::tick turns B's GiantFxEvents into the draw queue
// (GiantFxRender.cpp makes the voxel effects), keeps the radiation pools that sac bursts / the core burst leave on the
// ground and damages the soldiers standing in them (like corpse gas / ground fire: CorpseGas::tick), plus the script
// test hook (`giantfx KIND TIER X Z [DIRX DIRZ] [INDEX|DAMAGE]`) and metrics (giant_pools, giant_pool_damage, giant_fx KIND).
// All numbers are UNAPPROVED proposals (docs/GIANTS_APPROVED.md 7: radiation-pool damage is open).
#include "game/Giants.h"

#include "app/App.h"
#include "audio/GiantAudio.h"   // [SOUND HOOK] every event makes its sound
#include "game/GameEvents.h"
#include "game/GameContext.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/NavGrid.h"
#include "game/Soldiers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace ttz::game {

void giantFxClearRender();   // GiantFxRender.cpp

namespace {
// UNAPPROVED radiation pools: sac burst by tier (Hulk / Behemoth / Colossus), the Colossus core burst
constexpr float kSacPoolRadius[3] = {1.5f, 2.5f, 4.f};
constexpr float kSacPoolLife = 12.f, kSacPoolDps = 6.f;
constexpr float kCorePoolRadius = 7.f, kCorePoolLife = 18.f, kCorePoolDps = 10.f;
constexpr size_t kMaxPools = 32, kMaxQueue = 1024;
constexpr float kPoolReachY = 1.5f;   // soldiers within 1.5 m of the pool's height (not on a roof above it)

const char* kKindNames[8] = {"footfall", "stomp", "drip", "sacburst", "roar", "hit", "deathfall", "coreburst"};

int tierIndex(GiantTier t) { return std::clamp((int)t, 1, 3) - 1; }
float groundY(const GameContext& ctx, float x, float z, float fallback) {
    return ctx.nav && ctx.nav->ready() ? ctx.nav->surface(x, z) : fallback;
}
} // namespace

const char* giantFxKindName(GiantFxKind k) { return kKindNames[std::min<size_t>((size_t)k, 7)]; }

void GiantFx::tick(GameContext& ctx) {
    // 1. this tick's events: stats, pools, the draw queue (the renderer consumes it every frame)
    for (const GiantFxEvent& e : events) {
        ++stats_.events[std::min<size_t>((size_t)e.kind, 7)];
        if (e.kind == GiantFxKind::SacBurst || e.kind == GiantFxKind::CoreBurst) {
            Pool p;
            p.pos = {e.pos.x, groundY(ctx, e.pos.x, e.pos.z, e.pos.y), e.pos.z};
            if (e.kind == GiantFxKind::CoreBurst) { p.radius = kCorePoolRadius; p.life = kCorePoolLife; p.dps = kCorePoolDps; }
            else { p.radius = kSacPoolRadius[tierIndex(e.tier)]; p.life = kSacPoolLife; p.dps = kSacPoolDps; }
            if (pools_.size() >= kMaxPools) pools_.erase(pools_.begin());   // the oldest goes first
            pools_.push_back(p);
        }
        if (ctx.events) audio::giantAudio(e, *ctx.events);   // footfall / roar / burst ... cues (the engine rate-limits)
        if (drawQueue.size() < kMaxQueue) drawQueue.push_back(e);
    }
    events.clear();

    // 2. pools age; soldiers standing in one take its dps (the glow fades over the last quarter of its life: so does the dose)
    for (Pool& p : pools_) p.age += ctx.dt;
    pools_.erase(std::remove_if(pools_.begin(), pools_.end(), [](const Pool& p) { return p.age >= p.life; }), pools_.end());
    if (pools_.empty() || !ctx.soldiers) return;
    ++stats_.poolTicks;
    SoldierPool& P = *ctx.soldiers;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i) || P.state[i] == SoldierState::Descending || P.post[i] == POST_INSIDE) continue;
        float dose = 0.f;   // overlapping pools do not stack: the strongest one counts
        for (const Pool& p : pools_) {
            const float dx = P.pos[i].x - p.pos.x, dz = P.pos[i].z - p.pos.z;
            if (dx * dx + dz * dz > p.radius * p.radius || std::fabs(P.pos[i].y - p.pos.y) > kPoolReachY) continue;
            const float k = std::clamp((p.life - p.age) / (0.25f * p.life), 0.f, 1.f);
            dose = std::max(dose, p.dps * k);
        }
        if (dose <= 0.f) continue;
        const float d = dose * ctx.dt;
        P.health[i] -= d;   // <= 0: Combat turns it into Dying (like gas / fire damage)
        stats_.poolDamage += d;
    }
}

// ---- script test hook (GameScript: verbs / metrics of other modules are tried in turn)
bool giantFxVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    if (L.verb == "giantcam") {   // giantcam X Z YAW PITCH DIST: the script camera, closer than the game's 45 m minimum (review shots)
        AppState* app = w.app();
        if (!app || L.args.size() < 5) { err = "giantcam X Z YAW PITCH DIST"; return true; }
        static float gameMin = -1.f;
        if (gameMin < 0.f) gameMin = app->camera.settings.minDistance;
        const float d = (float)std::atof(L.args[4].c_str());
        app->camera.settings.minDistance = std::min(gameMin, std::max(3.f, d));
        const float x = (float)std::atof(L.args[0].c_str()), z = (float)std::atof(L.args[1].c_str());
        app->camera.setImmediate({x, groundY(w.context(), x, z, 0.f), z}, (float)std::atof(L.args[2].c_str()), (float)std::atof(L.args[3].c_str()), d);
        return true;
    }
    if (L.verb != "giantfx") return false;
    const std::vector<std::string>& a = L.args;
    auto f = [&](size_t k, float def) { return k < a.size() ? (float)std::atof(a[k].c_str()) : def; };
    if (!a.empty() && a[0] == "clear") { w.giantFx().clearFx(); giantFxClearRender(); return true; }   // review scripts: a clean street
    if (a.size() < 4) { err = "giantfx KIND TIER X Z [DIRX DIRZ] [INDEX|DAMAGE]"; return true; }
    int kind = -1;
    std::string kn = a[0];
    for (char& ch : kn) ch = (char)std::tolower((unsigned char)ch);   // "SacBurst" == "sacburst"
    for (int k = 0; k < 8; ++k) if (kn == kKindNames[k]) kind = k;
    if (kind < 0) { err = "giantfx: unknown kind " + a[0]; return true; }
    GiantFxEvent e;
    e.kind = (GiantFxKind)kind;
    e.tier = (GiantTier)std::clamp(std::atoi(a[1].c_str()), 1, 3);
    const float x = f(2, 0.f), z = f(3, 0.f);
    const float g = groundY(w.context(), x, z, 0.f);
    const float H = 5.25f * (float)(1 << ((int)e.tier - 1));   // 5.25 / 10.5 / 21 m
    // the event height where B would put it: sacs on the body, the head, the core, a hit on the torso
    const float up = e.kind == GiantFxKind::Drip || e.kind == GiantFxKind::SacBurst ? 0.55f * H
                   : e.kind == GiantFxKind::Roar ? 0.95f * H : e.kind == GiantFxKind::CoreBurst ? 0.3f * H
                   : e.kind == GiantFxKind::Hit ? 0.6f * H : 0.f;
    e.pos = {x, g + up, z};
    float dx = f(4, 0.f), dz = f(5, 1.f);
    const float l = std::sqrt(dx * dx + dz * dz);
    e.dir = l > 1e-3f ? V3{dx / l, 0.f, dz / l} : V3{0.f, 0.f, 1.f};
    if (e.kind == GiantFxKind::Hit) e.scale = f(6, 30.f);   // damage of the round(s)
    else e.index = a.size() > 6 ? std::atoi(a[6].c_str()) : -1;
    w.giantFx().events.push_back(e);
    return true;
}

bool giantFxMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const GiantFx& g = w.giantFx();
    if (m == "giant_pools") { out = (double)g.pools().size(); return true; }
    if (m == "giant_pool_damage") { out = g.stats().poolDamage; return true; }
    if (m == "giant_fx") {
        if (k >= a.size()) { err = "giant_fx KIND"; return true; }
        const std::string kn = a[k++];
        for (int q = 0; q < 8; ++q)
            if (kn == kKindNames[q]) { out = (double)g.stats().events[q]; return true; }
        err = "giant_fx: unknown kind " + kn;
        return true;
    }
    return false;
}

} // namespace ttz::game
