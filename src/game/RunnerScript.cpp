// R20 runner zombies (Runners.*, docs/R20_APPROVED.md 2): script verbs / metrics (tests/game/r20_runner.txt).
// Verbs:
//   rspawn runner|walker X Z [VARIANT]  TEST HOOK: one runner (skin variant 0..3, default from the line) or one plain
//                                      walker (fixed non-runner look) spawned at X Z directly
//   rprobe on|off                      sample speeds each tick (sync GPU scan): pursuing upright walkers, runners apart
//   rclips on|off                      record each tracked runner's clip sequence (runnerClipOf == char_pose.comp choice)
//   rkill [X Z]                        TEST HOOK: lethal test rounds straight down onto the tracked runner nearest X Z
//                                      (default: the first) until it dies
//   rcamera [YAW PITCH DIST]           the camera on the first tracked runner (captures)
//   rlog                               print the tracked runners and the counters
// Metrics: runners (tracked living runners) runners_live (uncapped GPU count) runner_gpu / zombie_gpu (sync scan: living
//   runners / all living agents) runner_share (runner_gpu / zombie_gpu) runner_kills runner_nan (non-finite readback values)
//   agent_nan (sync scan) runner_speed (mean sampled pursuit m/s) runner_samples walker_speed_ratio (mean sampled walker
//   speed / baseSpeed x (0.7 + 0.6 vary), the walker formula) walker_samples
//   ralert runner|walker X Z R (max alert 0..15 of that kind within R m; 15 = pursuing) rnear runner|walker X Z R (count)
//   rclip_sprint_attack rclip_attack_death (runners whose recorded sequence has that order) rclip_idle (runners seen in
//   idle_twitch) rclip_unknown (samples with an out-of-range clip)
//   navdist X Z (nav distance field value at the cell, sync read)
//   rbites rbite_damage rbite_delay (first bite time - the first attack's start, s; -1 none) shrieks acquisitions
//   shriek_max_per_acq shrieks_suppressed footfalls closing closing_count closing_dist (runnersClosing, the HUD query)
#include "game/GameScript.h"

#include "app/App.h"
#include "game/GameWorld.h"
#include "game/HordeBridge.h"
#include "game/HordeInterface.h"
#include "game/NavGrid.h"
#include "game/Runners.h"
#include "gpu/GpuContext.h"
#include "sim/CrowdSim.h"
#include "sim/GpuTypes.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace ttz::game {

namespace {
struct RunState {
    bool probe = false, clips = false;
    double runSum = 0, ratioSum = 0;
    uint64_t runN = 0, walkN = 0, clipUnknown = 0;
    std::map<uint64_t, std::string> seq;   // per runner key: distinct clip sequence ("S", "A", "D", "I")
    double attackStart = -1.0;             // first observed attack start (game time - attack clock)
    bool kill = false;
    float kx = 0, kz = 0;
    uint64_t killRounds = 0, kills0 = 0;
};
RunState g_r;
constexpr uint32_t kShooter = HordeBridge::kTestShooter;

uint32_t pcgHash(uint32_t v) {   // common.glsl
    uint32_t state = v * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
float agentVary(uint32_t lookX, uint32_t lookY) { return (float)(pcgHash(lookY ^ (lookX >> 8) * 2654435761u) & 0x00FFFFFFu) / 16777216.f; }
float fa(const std::vector<std::string>& a, size_t i, float d = 0.f) { return i < a.size() ? (float)std::atof(a[i].c_str()) : d; }

const std::vector<TrackedRunner>& tracked(GameWorld& w) {
    static const std::vector<TrackedRunner> none;
    const HordeInterface* h = w.context().horde;
    const std::vector<TrackedRunner>* r = h ? h->runners() : nullptr;
    return r ? *r : none;
}
// Full GPU scan (synchronous, tests only)
bool scan(GameWorld& w, std::vector<GpuAgent>& ag) {
    AppState* app = w.app();
    ag.clear();
    if (!app) return false;
    const uint32_t live = app->sim.stats().live;
    if (!live) return true;
    ag.resize(live);
    SDL_WaitForGPUIdle(app->gpu.device());
    return app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent));
}
bool living(const GpuAgent& g) { return (g.info.x & 0xFFu) < 3u; }
} // namespace

void runnerTick(GameWorld& w) {
    const std::vector<TrackedRunner>& rs = tracked(w);
    if (g_r.probe && w.app()) {
        std::vector<GpuAgent> ag;
        if (scan(w, ag)) {
            const float base = w.app()->sim.params().baseSpeed;
            for (const GpuAgent& g : ag) {
                if ((g.info.x & 0xFFu) != 0u || (g.info.z >> 28) < 15u || g.pos.w > 0.1f) continue;   // walking, pursuing, upright
                const float sp = std::hypot(g.vel.x, g.vel.z);
                if (sp < 0.3f || g.dirs.w > 0.f) continue;   // moving, not attacking
                if (lookIsRunner(g.info.y)) { g_r.runSum += sp; ++g_r.runN; }
                else { g_r.ratioSum += sp / std::max(base * (0.7f + 0.6f * agentVary(g.info.x & 0xFFFFFF00u, g.info.y)), 1e-3f); ++g_r.walkN; }
            }
        }
    }
    if (g_r.clips)
        for (const TrackedRunner& r : rs) {
            const int c = runnerClipOf(r);
            if (c < -1 || c > 3) { ++g_r.clipUnknown; continue; }
            if (c < 0) continue;
            std::string& s = g_r.seq[r.key()];
            const char ch = "SADI"[c];
            if (s.empty() || s.back() != ch) s.push_back(ch);
        }
    for (const TrackedRunner& r : rs)
        if (g_r.attackStart < 0.0 && r.attacking()) g_r.attackStart = w.context().time - r.timer;
    if (g_r.kill && w.context().horde) {
        if (w.horde().stats().runnerKills > g_r.kills0) { g_r.kill = false; std::printf("  rkill: runner killed after %llu rounds\n", (unsigned long long)g_r.killRounds); return; }
        const TrackedRunner* best = nullptr;
        float bd = 1e18f;
        for (const TrackedRunner& r : rs) {
            if (r.state >= 3u) continue;
            const float d = (r.pos.x - g_r.kx) * (r.pos.x - g_r.kx) + (r.pos.z - g_r.kz) * (r.pos.z - g_r.kz);
            if (d < bd) { bd = d; best = &r; }
        }
        if (!best) return;
        g_r.kx = best->pos.x; g_r.kz = best->pos.z;
        HitRequest h;
        const V3 tgt = best->pos + V3{best->vel.x, 0.f, best->vel.z} * (2.f / 60.f);
        h.origin = {tgt.x, tgt.y + 3.f, tgt.z};
        h.dir = {0.f, -1.f, 0.f};
        h.maxDist = 3.f;
        h.damage = 2.f;
        h.shooterPacked = kShooter;
        h.flags = 0;   // body rounds
        w.context().horde->queueHits({h});
        ++g_r.killRounds;
    }
}

bool runnerVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    if (L.verb == "rspawn") {
        if (a.size() < 3 || (a[0] != "runner" && a[0] != "walker") || !w.context().horde) { err = "rspawn runner|walker X Z [VARIANT]"; return true; }
        // plain walker look: recently infected office worker (modules 0, tier 0), never a runner / soldier zombie
        const uint32_t s = pcgHash(0x52554Eu + (uint32_t)L.line * 7919u);
        uint32_t lx = 0u, ly = (pcgHash(s) & ~((0x3FFu) | (3u << 25) | (7u << 27))) | (1u << 27);   // modules 0, tier 0, hat 1, tie 0
        if (a[0] == "runner") { lx = (s << 8) & 0xFFFFFF00u; ly = runnerLookY(pcgHash(s), a.size() > 3 ? (uint32_t)std::atoi(a[3].c_str()) : s & 3u); }
        const float x = fa(a, 1), z = fa(a, 2);
        const float y = w.context().nav && w.context().nav->ready() ? w.context().nav->surface(x, z) : 0.f;
        if (!w.context().horde->spawnZombie({x, std::isfinite(y) ? y : 0.f, z}, 0.f, 1.f, lx, ly)) err = "rspawn: outside the simulated window";
        return true;
    }
    if (L.verb == "rprobe") { g_r.probe = a.empty() || a[0] != "off"; if (g_r.probe) { g_r.runSum = g_r.ratioSum = 0; g_r.runN = g_r.walkN = 0; } return true; }
    if (L.verb == "rclips") { g_r.clips = a.empty() || a[0] != "off"; return true; }
    if (L.verb == "rkill") { g_r.kill = true; g_r.kx = fa(a, 0, 1e9f); g_r.kz = fa(a, 1, 1e9f); g_r.killRounds = 0; g_r.kills0 = w.horde().stats().runnerKills; return true; }
    if (L.verb == "rcamera") {
        const std::vector<TrackedRunner>& rs = tracked(w);
        AppState* app = w.app();
        if (!app || rs.empty()) { err = "rcamera: no tracked runner"; return true; }
        static float gameMin = -1.f;
        if (gameMin < 0.f) gameMin = app->camera.settings.minDistance;
        app->camera.settings.minDistance = std::min(gameMin, std::max(3.f, fa(a, 2, gameMin)));
        app->camera.setImmediate({rs[0].pos.x, rs[0].pos.y, rs[0].pos.z}, fa(a, 0, app->camera.yaw()), fa(a, 1, app->camera.pitch()), fa(a, 2, app->camera.distance()));
        return true;
    }
    if (L.verb == "rlog") {
        const std::vector<TrackedRunner>& rs = tracked(w);
        const RunnerSystem& R = w.runners();
        std::printf("  runners: %zu tracked (%u live), %llu killed, bites %llu (%.0f hp), shrieks %llu / acquisitions %llu (suppressed %llu)\n", rs.size(),
                    w.horde().runnersLive(), (unsigned long long)w.horde().stats().runnerKills, (unsigned long long)w.combat().runnerBites(),
                    w.combat().runnerBiteDamage(), (unsigned long long)R.shrieks(), (unsigned long long)R.acquisitions(), (unsigned long long)R.suppressed());
        for (const TrackedRunner& r : rs)
            std::printf("    v%u state %u alert %2u hp %.2f pos (%.1f %.1f %.1f) speed %.2f clock %.2f clip %d\n", r.variant, r.state, r.alert, r.health,
                        r.pos.x, r.pos.y, r.pos.z, std::hypot(r.vel.x, r.vel.z), r.timer, runnerClipOf(r));
        for (const auto& kv : g_r.seq) std::printf("    clips %016llx: %s\n", (unsigned long long)kv.first, kv.second.c_str());
        return true;
    }
    return false;
}

bool runnerMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const std::vector<TrackedRunner>& rs = tracked(w);
    if (m == "runners") { out = (double)rs.size(); return true; }
    if (m == "runners_live") { out = (double)w.horde().runnersLive(); return true; }
    if (m == "runner_gpu" || m == "zombie_gpu" || m == "runner_share" || m == "agent_nan") {
        std::vector<GpuAgent> ag;
        scan(w, ag);
        double nr = 0, nz = 0, bad = 0;
        for (const GpuAgent& g : ag) {
            const float f[8] = {g.pos.x, g.pos.y, g.pos.z, g.pos.w, g.vel.x, g.vel.y, g.vel.z, g.dirs.w};
            for (float v : f) if (!std::isfinite(v)) { ++bad; break; }
            if (!living(g)) continue;
            ++nz;
            if (lookIsRunner(g.info.y)) ++nr;
        }
        out = m == "runner_gpu" ? nr : m == "zombie_gpu" ? nz : m == "agent_nan" ? bad : (nz > 0 ? nr / nz : 0);
        return true;
    }
    if (m == "ralert" || m == "rnear") {
        if (k + 3 >= a.size() + 0 || (a[k] != "runner" && a[k] != "walker")) { err = m + " runner|walker X Z R"; return true; }
        const bool runner = a[k] == "runner";
        const float x = (float)std::atof(a[k + 1].c_str()), z = (float)std::atof(a[k + 2].c_str()), R = (float)std::atof(a[k + 3].c_str());
        k += 4;
        std::vector<GpuAgent> ag;
        scan(w, ag);
        out = m == "ralert" ? -1 : 0;
        for (const GpuAgent& g : ag) {
            if (!living(g) || lookIsRunner(g.info.y) != runner || lookIsSoldierZombie(g.info.y)) continue;
            if (std::hypot(g.pos.x - x, g.pos.z - z) > R) continue;
            if (m == "ralert") out = std::max(out, (double)(g.info.z >> 28)); else out += 1;
        }
        return true;
    }
    if (m == "navdist") {   // navdist X Z: the shared nav distance field at the cell (sync read; gate offsets included)
        if (k + 1 >= a.size() || !w.app()) { err = "navdist X Z"; return true; }
        AppState* app = w.app();
        const float x = (float)std::atof(a[k].c_str()), z = (float)std::atof(a[k + 1].c_str());
        k += 2;
        const SimParams& p = app->sim.params();
        const int cx = (int)std::floor((x - app->sim.originX()) / p.cellSize), cz = (int)std::floor((z - app->sim.originZ()) / p.cellSize);
        out = -1;
        if (cx < 0 || cz < 0 || cx >= p.gridW || cz >= p.gridH) return true;
        float d = 0.f;
        SDL_WaitForGPUIdle(app->gpu.device());
        if (app->gpu.downloadNow(app->sim.navDist(), &d, 4, (uint32_t)(cz * p.gridW + cx) * 4)) out = d;
        return true;
    }
    if (m == "runner_kills") { out = (double)w.horde().stats().runnerKills; return true; }
    if (m == "runner_nan") { out = (double)w.horde().stats().runnerNaN; return true; }
    if (m == "runner_speed") { out = g_r.runN ? g_r.runSum / (double)g_r.runN : 0; return true; }
    if (m == "runner_samples") { out = (double)g_r.runN; return true; }
    if (m == "walker_speed_ratio") { out = g_r.walkN ? g_r.ratioSum / (double)g_r.walkN : 0; return true; }
    if (m == "walker_samples") { out = (double)g_r.walkN; return true; }
    if (m == "rclip_sprint_attack" || m == "rclip_attack_death" || m == "rclip_idle") {
        out = 0;
        for (const auto& kv : g_r.seq) {
            const std::string& s = kv.second;
            if (m == "rclip_idle") out += s.find('I') != std::string::npos ? 1 : 0;
            else if (m == "rclip_sprint_attack") out += s.find("SA") != std::string::npos ? 1 : 0;
            else out += s.find("AD") != std::string::npos ? 1 : 0;
        }
        return true;
    }
    if (m == "rclip_unknown") { out = (double)g_r.clipUnknown; return true; }
    if (m == "rbites") { out = (double)w.combat().runnerBites(); return true; }
    if (m == "rbite_damage") { out = w.combat().runnerBiteDamage(); return true; }
    if (m == "rbite_delay") { out = w.combat().runnerFirstBite() >= 0 && g_r.attackStart >= 0 ? w.combat().runnerFirstBite() - g_r.attackStart : -1; return true; }
    if (m == "shrieks") { out = (double)w.runners().shrieks(); return true; }
    if (m == "acquisitions") { out = (double)w.runners().acquisitions(); return true; }
    if (m == "shriek_max_per_acq") { out = (double)w.runners().maxShrieksPerAcquisition(); return true; }
    if (m == "footfalls") { out = (double)w.runners().footfalls(); return true; }
    if (m == "runner_bites") { out = (double)w.runners().bites(); return true; }   // [SOUND HOOK] R20 (D): RunnerBite cues
    if (m == "shrieks_suppressed") { out = (double)w.runners().suppressed(); return true; }
    if (m == "closing" || m == "closing_count" || m == "closing_dist") {
        RunnerAlert al;
        const bool c = runnersClosing(w.context(), al);
        out = m == "closing" ? (c ? 1 : 0) : m == "closing_count" ? al.count : (c ? al.distance : -1);
        return true;
    }
    return false;
}

} // namespace ttz::game
