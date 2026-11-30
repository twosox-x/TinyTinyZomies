// Launch QA item 2: long soak scripts (tests/game/q1_soak.txt). Health sampling over game days: non-finite values in
// soldiers / Humvees / city cars / zombie field samples / economy, per-day CPU columns (game tick, sim record, render
// record, whole frame; lavapipe: relative trend only, never real performance). Script verbs / metrics:
//   soak grant AMOUNT         TEST HOOK: funding for the soak's purchases (booked as a refund ledger entry)
//   soak log                  print one health line (day, clock, zombies, soldiers, funding, ledger, NaN count, CPU ms)
// metrics: soak_nan (non-finite values now) soak_bad_agents (GPU agents with a non-finite pos / vel / prev / dirs: sync read) soak_day (completed midnights + 1) soak_zcap (agent capacity)
//   soak_ledger (ledger entries) soak_cpu tick|sim|render|frame first|last|ratio (per-day averages; last = the last
//   complete day with samples, or the current one; ratio = last / first)   soak_cpu_max tick (max game tick ms seen)
#include "game/GameScript.h"

#include "app/App.h"
#include "game/GameWorld.h"
#include "game/HordeInterface.h"
#include "sim/GpuTypes.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ttz::game {

namespace {
constexpr int kCols = 4;   // tick, sim, render, frame
struct DayCpu { double sum[kCols] = {0, 0, 0, 0}; uint64_t n = 0; };
struct SoakState {
    std::vector<DayCpu> days{1};
    float lastHours = -1.f;
    double tickMax = 0, gameMax = 0, gameMaxAt = 0;   // gameMax: tick minus the script section (test readbacks)
    uint64_t ticks = 0;
};
SoakState g_soak;

int colOf(const std::string& s) { return s == "tick" ? 0 : s == "sim" ? 1 : s == "render" ? 2 : s == "frame" ? 3 : -1; }

double dayAvg(const DayCpu& d, int c) { return d.n ? d.sum[c] / (double)d.n : 0.0; }

// first / last day that has samples (skip day 1's first ~10 s: city streaming and the first readbacks)
const DayCpu* firstDay() { for (const DayCpu& d : g_soak.days) if (d.n > 0) return &d; return nullptr; }
const DayCpu* lastDay() {
    for (size_t i = g_soak.days.size(); i-- > 0;) {
        const bool complete = i + 1 < g_soak.days.size();
        if (g_soak.days[i].n > 0 && (complete || g_soak.days.size() == 1)) return &g_soak.days[i];
    }
    return g_soak.days.back().n ? &g_soak.days.back() : nullptr;
}

std::string g_firstBad;   // what the first non-finite value of the last scan was (soak log)
uint32_t nonFinite(GameWorld& w) {
    uint32_t bad = 0;
    g_firstBad.clear();
    std::string where;
    auto chkd = [&](double v) { if (!std::isfinite(v)) { if (!bad) g_firstBad = where; ++bad; } };
    auto chk = [&](float v) { chkd((double)v); };
    const SoldierPool& P = *w.context().soldiers;
    for (uint32_t i = 0; i < P.capacity(); ++i) {
        if (!P.used[i]) continue;
        where = "soldier " + std::to_string(i);
        chk(P.pos[i].x); chk(P.pos[i].y); chk(P.pos[i].z); chk(P.yaw[i]); chk(P.health[i]);
    }
    where = "humvee";
    for (const GameVehicle& v : w.vehicles().all()) { chk(v.pos.x); chk(v.pos.y); chk(v.pos.z); chk(v.hp); chk(v.sim.speed); }
    if (AppState* app = w.app()) {
        for (uint32_t i = 0; i < app->vehicles.count(); ++i) {
            const Vehicle& c = app->vehicles.vehicle(i);
            where = "city car " + std::to_string(i);
            for (int k = 0; k < 3; ++k) { chk(c.p[k]); chk(c.v[k]); }
            chk(c.health);
        }
    }
    where = "zombie field sample";
    if (const HordeInterface* h = w.context().horde) {
        for (const ZombieFieldTile& t : h->field().tiles)
            for (uint32_t k = 0; k < t.samples; ++k) {
                if (std::isfinite(t.pos[k].x) && std::isfinite(t.pos[k].y) && std::isfinite(t.pos[k].z)) continue;
                char b[128];
                std::snprintf(b, sizeof(b), "zombie field sample tile %zu (count %u) (%g %g %g)", (size_t)(&t - h->field().tiles.data()), t.count, t.pos[k].x, t.pos[k].y, t.pos[k].z);
                where = b;
                chk(t.pos[k].x); chk(t.pos[k].y); chk(t.pos[k].z);
            }
    }
    const Economy& eco = w.economy();
    where = "economy";
    chkd(eco.funding()); chkd(eco.spentTotal()); chkd(eco.incomePerMinute());
    for (const LedgerEntry& e : eco.ledger()) chkd(e.amount);
    return bad;
}
// Full GPU scan of the live agents (synchronous, tests only): non-finite pos / vel / prev / dirs. Prints the first few.
uint32_t badAgents(GameWorld& w, bool print) {
    AppState* app = w.app();
    if (!app) return 0;
    const uint32_t live = app->sim.stats().live;
    if (!live) return 0;
    std::vector<GpuAgent> ag(live);
    SDL_WaitForGPUIdle(app->gpu.device());
    if (!app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent))) return 0;
    uint32_t bad = 0;
    for (uint32_t i = 0; i < live; ++i) {
        const GpuAgent& g = ag[i];
        const float* f = &g.pos.x;
        bool ok = true;
        for (int c = 0; c < 16; ++c) ok = ok && std::isfinite(f[c]);
        if (ok) continue;
        if (print && bad < 4)
            std::printf("    [soak] bad agent %u state %u pos (%g %g %g %g) vel (%g %g %g %g) prev (%g %g %g %g) dirs (%g %g %g %g) info %08x %08x %08x %08x\n", i,
                        g.info.x & 0xFFu, g.pos.x, g.pos.y, g.pos.z, g.pos.w, g.vel.x, g.vel.y, g.vel.z, g.vel.w, g.prev.x, g.prev.y, g.prev.z, g.prev.w,
                        g.dirs.x, g.dirs.y, g.dirs.z, g.dirs.w, g.info.x, g.info.y, g.info.z, g.info.w);
        ++bad;
    }
    return bad;
}
} // namespace

// Called every game tick (GameScript::tick): CPU columns of the previous tick / frame into the current day's bucket.
void soakTick(GameWorld& w) {
    AppState* app = w.app();
    if (!app) return;
    const float h = app->renderSettings.tod.hours;
    if (g_soak.lastHours >= 0.f && h + 12.f < g_soak.lastHours) g_soak.days.emplace_back();   // past midnight
    g_soak.lastHours = h;
    if (++g_soak.ticks < 300) return;   // first 10 s: streaming / warm-up
    DayCpu& d = g_soak.days.back();
    const double tick = w.tickCpuMs();
    d.sum[0] += tick; d.sum[1] += app->cpuSim.last; d.sum[2] += app->cpuRender.last; d.sum[3] += app->cpuFrame.last;
    ++d.n;
    if (tick > g_soak.tickMax) g_soak.tickMax = tick;
    double game = 0;   // thread CPU of the previous tick without its script verbs (sync GPU scans are test cost)
    for (int s = 0; s < GameWorld::kTickSections; ++s) if (s != 11) game += w.tickSectionLast(s);
    if (game > g_soak.gameMax) { g_soak.gameMax = game; g_soak.gameMaxAt = w.context().time; }
}

bool soakVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    if (L.verb != "soak") return false;
    if (!L.args.empty() && L.args[0] == "grant") {   // TEST HOOK: soak grant AMOUNT (a ledger entry: the ledger stays balanced)
        if (L.args.size() < 2) { err = "soak grant AMOUNT"; return true; }
        w.economyMut().refund(std::atof(L.args[1].c_str()), "soak test grant", w.context().time);
        return true;
    }
    if (L.args.empty() || L.args[0] != "log") { err = "soak log | soak grant AMOUNT"; return true; }
    AppState* app = w.app();
    const DayCpu& d = g_soak.days.back();
    const uint32_t ba = badAgents(w, true);
    const uint32_t nf = nonFinite(w);   // before the printf: it sets g_firstBad
    std::printf("  [soak] t=%7.1f day %zu %05.2fh zombies %u corpses %u soldiers %u funding %.0f ledger %zu nan %u%s%s bad agents %u | cpu ms day avg: tick %.3f sim %.3f render %.3f frame %.3f (n %llu, tick max %.2f)\n",
                w.context().time, g_soak.days.size(), app ? app->renderSettings.tod.hours : 0.f, app ? app->sim.stats().live : 0u,
                app ? app->sim.stats().corpses : 0u, (unsigned)w.context().soldiers->liveCount(), w.economy().funding(), w.economy().ledger().size(),
                nf, g_firstBad.empty() ? "" : " first: ", g_firstBad.c_str(), ba, dayAvg(d, 0), dayAvg(d, 1), dayAvg(d, 2), dayAvg(d, 3), (unsigned long long)d.n, g_soak.tickMax);
    std::printf("  [soak] game tick max %.2f ms thread CPU at t=%.1f (without script verbs); section max since last log:", g_soak.gameMax, g_soak.gameMaxAt);
    for (int s = 0; s < GameWorld::kTickSections; ++s) std::printf(" %s %.2f", GameWorld::kTickSectionNames[s], w.tickSectionMax(s));
    std::printf("\n");
    w.tickSectionsReset();
    std::fflush(stdout);
    return true;
}

bool soakMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    if (m.rfind("soak_", 0) != 0) return false;
    if (m == "soak_nan") { out = nonFinite(w); return true; }
    if (m == "soak_bad_agents") { out = badAgents(w, false); return true; }
    if (m == "soak_day") { out = (double)g_soak.days.size(); return true; }
    if (m == "soak_zcap") { out = w.app() ? (double)w.app()->sim.params().agentCapacity : 0.0; return true; }
    if (m == "soak_ledger") { out = (double)w.economy().ledger().size(); return true; }
    if (m == "soak_cpu_max") { out = g_soak.tickMax; return true; }
    if (m == "soak_game_max") { out = g_soak.gameMax; return true; }   // tick max without the script section
    if (m == "soak_cpu") {
        if (k + 2 > a.size()) { err = "soak_cpu tick|sim|render|frame first|last|ratio"; return true; }
        const int c = colOf(a[k]);
        const std::string which = a[k + 1];
        k += 2;
        if (c < 0) { err = "soak_cpu: column tick|sim|render|frame"; return true; }
        const DayCpu *f = firstDay(), *l = lastDay();
        const double fa = f ? dayAvg(*f, c) : 0.0, la = l ? dayAvg(*l, c) : 0.0;
        if (which == "first") out = fa;
        else if (which == "last") out = la;
        else if (which == "ratio") out = fa > 0 ? la / fa : 0.0;
        else err = "soak_cpu: first|last|ratio";
        return true;
    }
    err = "unknown metric " + m;
    return true;
}

} // namespace ttz::game
