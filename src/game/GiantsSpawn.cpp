// Giants, G3 spawning by the progression director (Session B). Rare and scaling with the days: at every night start
// (Progression nights + 1) each tier whose first day has come rolls its chance (nightChance + perDay x days since);
// a hit schedules one giant (up to perNight, below the tier's alive cap) a random delay into the night. It enters at a
// point on the edge of the simulation window where its footprint fits (GiantNav), out of sight of every soldier
// (>= minSoldierDist), facing the window, and walks toward the director's noise hot spot (G3 combat then picks units
// / noise as targets). Only while the director runs (density game or `director on`), so exact-count tests are unchanged.
// Values UNAPPROVED (config/balance.json "giants" "spawn"; GiantsCombat.h GiantSpawnTuning).
#include "game/GiantsCombat.h"

#include "app/App.h"
#include "game/GameContext.h"
#include "game/GiantNav.h"
#include "game/Progression.h"
#include "game/Soldiers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace ttz::game {

namespace {
struct Pending { GiantTier tier; double at; int tries = 0; };
std::vector<Pending> gPending;
int gLastNights = -1;
bool gForceRoll = false;

bool farFromSoldiers(const GameContext& ctx, float x, float z, float minD) {
    if (!ctx.soldiers) return true;
    const SoldierPool& P = *ctx.soldiers;
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
        if (P.used[i] && P.alive(i) && std::hypot(P.pos[i].x - x, P.pos[i].z - z) < minD) return false;
    return true;
}

// An entry point on the window edge where the tier fits, out of sight. Deterministic per (seed).
bool entryPoint(const GameContext& ctx, GiantSystem& gs, GiantTier tier, uint32_t seed, V3& out, float& yaw) {
    if (!gs.app) return false;
    const AppState& app = *gs.app;
    const SimParams& P = const_cast<AppState&>(app).sim.params();
    const float x0 = app.sim.originX(), z0 = app.sim.originZ(), W = P.gridW * P.cellSize, H = P.gridH * P.cellSize;
    const float r = giantSpec(tier).footprint + GiantNav::kMargin;
    const float inset = r + 6.f;
    const float cx = x0 + 0.5f * W, cz = z0 + 0.5f * H;
    const GiantSpawnTuning& T = giantSpawnTuning();
    const int N = 96;
    uint32_t rng = seed * 2654435761u + 0x51ED27u;
    const int start = (int)(rand01(rng) * (float)N);
    for (float minD : {T.minSoldierDist, T.minSoldierDist * 0.6f}) {
        for (int k = 0; k < N; ++k) {
            const float u = (float)((start + k * 37) % N) / (float)N;   // around the perimeter
            const float per = 2.f * (W + H - 4.f * inset), s = u * per;
            float x, z;
            const float w = W - 2.f * inset, h = H - 2.f * inset;
            if (s < w) { x = x0 + inset + s; z = z0 + inset; }
            else if (s < w + h) { x = x0 + W - inset; z = z0 + inset + (s - w); }
            else if (s < 2.f * w + h) { x = x0 + W - inset - (s - w - h); z = z0 + H - inset; }
            else { x = x0 + inset; z = z0 + H - inset - (s - 2.f * w - h); }
            if (!farFromSoldiers(ctx, x, z, minD)) continue;
            V3 p{x, 0.f, z};
            if (gs.nav().ready()) {
                V3 q;
                if (!gs.nav().nearestFit(p, r, 12.f, q)) continue;
                p = q;
                if (!farFromSoldiers(ctx, p.x, p.z, minD)) continue;
                p.y = gs.nav().ground(p.x, p.z);
            }
            out = p;
            yaw = std::atan2(cx - p.x, cz - p.z);
            return true;
        }
    }
    return false;
}
} // namespace

void giantsForceSpawnRoll() { gForceRoll = true; }

void giantsSpawnTick(GameContext& ctx, GiantSystem& gs, float dt) {
    (void)dt;
    const Progression* prog = ctx.progression;
    if (!prog) return;
    const ProgressionStats& st = prog->stats();
    const GiantSpawnTuning& T = giantSpawnTuning();
    GiantCombatStats& S = giantCombatStats();
    if (gLastNights < 0) gLastNights = st.nights;
    const bool newNight = prog->enabled() && st.started && st.nights > gLastNights;
    if (newNight || gForceRoll) {
        gLastNights = st.nights;
        gForceRoll = false;
        S.lastNightRolled = st.nights;
        const int day = st.day;
        // the delay stays inside this night (half of what is left of it at the clock's rate: fast clocks in tests)
        float delayCap = T.delayMax;
        if (gs.app) {
            const TimeOfDaySettings& tod = gs.app->renderSettings.tod;
            const float h = tod.hours, left = h >= 18.f ? 24.f - h + 6.f : (h < 6.f ? 6.f - h : 0.f);
            const float rate = tod.paused ? 0.f : tod.speed * tod.hoursPerSecond(h);
            if (rate > 0.f && left > 0.f) delayCap = std::min(delayCap, 0.5f * left / rate);
        }
        for (int t = 0; t < 3; ++t) {
            if (day < T.minDay[t]) continue;
            int alive = 0;
            for (const GiantEntity& g : gs.giants()) alive += g.alive() && (int)g.tier == t + 1 ? 1 : 0;
            for (const Pending& p : gPending) alive += (int)p.tier == t + 1 ? 1 : 0;
            float chance = std::min(0.95f, T.nightChance[t] + T.perDay[t] * (float)(day - T.minDay[t]));
            if (S.spawned[t] == 0 && day >= T.minDay[t] + T.firstBy) chance = 1.f;   // first appearance at the latest firstBy days late
            for (int n = 0; n < T.perNight[t] && alive < T.cap[t]; ++n) {
                uint32_t r = (uint32_t)(st.nights * 7919 + t * 104729 + n * 31337) ^ 0xA511E9B3u;
                const float roll = rand01(r);
                if (roll >= chance) continue;
                gPending.push_back({(GiantTier)(t + 1), ctx.time + (double)(rand01(r) * delayCap)});
                ++alive;
                std::printf("  [giants] night %d (day %d): %s scheduled (roll %.2f < %.2f)\n", st.nights, day, giantSpec((GiantTier)(t + 1)).name, roll, chance);
            }
        }
    }
    if (st.nights < gLastNights) gLastNights = st.nights;   // director reset (scripts)
    for (size_t k = 0; k < gPending.size();) {
        Pending& p = gPending[k];
        if (ctx.time < p.at) { ++k; continue; }
        V3 pos;
        float yaw = 0.f;
        uint32_t id = 0;
        if (entryPoint(ctx, gs, p.tier, (uint32_t)(ctx.tick + (uint64_t)k * 977u), pos, yaw)) id = gs.spawn(p.tier, pos, yaw);
        if (!id) {
            if (++p.tries < 12) { p.at = ctx.time + 5.0; ++k; continue; }
            std::printf("  [giants] no entry point for a %s: dropped\n", giantSpec(p.tier).name);
        } else {
            const int t = (int)p.tier - 1;
            ++S.spawned[t];
            if (!S.firstDay[t]) S.firstDay[t] = st.day;
            V3 hot{st.hotX, 0.f, st.hotZ};
            if (st.heatMax <= 0.f && gs.app) { const SimParams& sp = gs.app->sim.params(); hot = {gs.app->sim.originX() + 0.5f * sp.gridW * sp.cellSize, 0.f, gs.app->sim.originZ() + 0.5f * sp.gridH * sp.cellSize}; }
            gs.setGoal(id, hot);   // toward the noise hot spot (targets take over in sight)
            std::printf("  [giants] %s #%u spawned at (%.0f %.0f) day %d\n", giantSpec(p.tier).name, id, pos.x, pos.z, st.day);
        }
        gPending[k] = gPending.back();
        gPending.pop_back();
    }
}

} // namespace ttz::game
