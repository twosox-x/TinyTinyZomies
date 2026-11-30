// R19 #2 soldier zombies (dead soldiers risen, Reanimation.*): script verbs / metrics (tests/game/r19_soldier_zombie.txt).
// Verbs:
//   szspawn X Z                       TEST HOOK: one soldier zombie (infantry 0, balance health) spawned at X Z directly
//   firetest normal|soldier X Z DMG   TEST HOOK: one body round per game tick straight down onto the target nearest X Z
//                                     (soldier: the nearest tracked soldier zombie; normal: a coarse-field walker within 8 m
//                                     that is not one)
//                                     until a kill of that kind; counts the rounds that hit a zombie
//   szprobe on|off                    sample tracked soldier zombie speeds each tick (walking, moving)
//   szrise S                          TEST HOOK: new dead soldiers rise after S s (-1: balance delay)
//   szreps on|off                     per-frame representation count of soldier zombies (GameRender): on resets, off prints
//   szlog                             print the tracked soldier zombies
//   szcamera [YAW PITCH DIST]         the camera on the first tracked soldier zombie (captures; DIST may go below the
//                                     game's minimum camera distance for close-ups)
// Metrics: szombies (tracked living soldier zombies) szombie_health (max) szombie_marked (tracked with the GPU marker)
//   szombie_gpu (sync GPU scan: living agents with the marker) szombie_infantry (infantry index of the first) szombie_kills (kill records flagged as soldier zombies)
//   szombie_nan (non-finite tracked values seen) szombie_speed (mean sampled m/s) szombie_speed_ratio (mean sampled
//   speed / the same agent's normal-zombie pursuit speed baseSpeed x (0.7 + 0.6 vary), sim_predict) szombie_samples
//   firetest_hits normal|soldier   firetest_done normal|soldier   szreps_min / szreps_max / szreps_frames (while szreps on;
//   bodies + walking / dying agents + corpses drawn as the soldier) szreps (last frame) szcorpses szombie_dying rise_lost
#include "game/GameScript.h"

#include "app/App.h"
#include "game/GameWorld.h"
#include "game/GameRender.h"
#include "game/Soldiers.h"
#include "game/HordeBridge.h"
#include "game/HordeInterface.h"
#include "game/NavGrid.h"
#include "game/Reanimation.h"
#include "gpu/GpuContext.h"
#include "sim/CrowdSim.h"
#include "sim/GpuTypes.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ttz::game {

namespace {
struct FireTest { bool on = false, done = false; bool soldier = false; float x = 0, z = 0, dmg = 0.6f; uint64_t hits = 0, hits0 = 0, kills0 = 0, szKills0 = 0, lastFrame = 0; uint32_t rounds = 0; };
struct SzState {
    FireTest ft[2];            // 0 normal, 1 soldier
    bool probe = false;
    double speedSum = 0, ratioSum = 0;
    uint64_t samples = 0;
};
SzState g_sz;
constexpr uint32_t kFireShooter = HordeBridge::kTestShooter;   // test rounds (no soldier owns them)

uint32_t pcgHash(uint32_t v) {   // common.glsl
    uint32_t state = v * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}
float agentVary(uint32_t lookX, uint32_t lookY) { return (float)(pcgHash(lookY ^ (lookX >> 8) * 2654435761u) & 0x00FFFFFFu) / 16777216.f; }
float fa(const std::vector<std::string>& a, size_t i, float d = 0.f) { return i < a.size() ? (float)std::atof(a[i].c_str()) : d; }

const std::vector<TrackedZombie>& tracked(GameWorld& w) {
    static const std::vector<TrackedZombie> none;
    const HordeInterface* h = w.context().horde;
    const std::vector<TrackedZombie>* z = h ? h->soldierZombies() : nullptr;
    return z ? *z : none;
}
// Full GPU scan (synchronous, tests only): living agents carrying the soldier zombie marker; prints them when asked.
uint32_t gpuSoldierZombies(GameWorld& w, bool print) {
    AppState* app = w.app();
    if (!app) return 0;
    const uint32_t live = app->sim.stats().live;
    if (!live) return 0;
    std::vector<GpuAgent> ag(live);
    SDL_WaitForGPUIdle(app->gpu.device());
    if (!app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent))) return 0;
    uint32_t n = 0;
    for (const GpuAgent& g : ag) {
        if (!lookIsSoldierZombie(g.info.y) || (g.info.x & 0xFFu) >= 3u) continue;
        if (print) std::printf("    gpu soldier zombie: state %u pos (%.1f %.1f %.1f) info %08x %08x %08x\n", g.info.x & 0xFFu, g.pos.x, g.pos.y, g.pos.z, g.info.x, g.info.y, g.info.z);
        ++n;
    }
    return n;
}
} // namespace

void soldierZombieTick(GameWorld& w) {
    const std::vector<TrackedZombie>& zs = tracked(w);
    const HordeBridge& hb = w.horde();
    if (g_sz.probe && w.app()) {
        const float base = w.app()->sim.params().baseSpeed;
        for (const TrackedZombie& z : zs) {
            const float sp = std::hypot(z.vel.x, z.vel.z);
            if (z.state != 0u || sp < 0.3f || z.prone > 0.1f) continue;   // walking upright and moving (pursuit)
            const float normal = base * (0.7f + 0.6f * agentVary(z.lookX, z.lookY));
            g_sz.speedSum += sp; g_sz.ratioSum += sp / std::max(normal, 1e-3f); ++g_sz.samples;
        }
    }
    for (int k = 0; k < 2; ++k) {
        FireTest& f = g_sz.ft[k];
        if (!f.on || f.done) continue;
        f.hits = hb.stats().hitsByTestShooter - f.hits0;   // test rounds that hit a zombie (every harvested frame)
        const uint64_t szK = hb.stats().soldierZombieKills, allK = hb.stats().killsTotal;
        const bool killed = f.soldier ? szK > f.szKills0 : (allK - szK) > (f.kills0 - f.szKills0);
        if (killed) { f.done = true; std::printf("  firetest %s: killed after %llu hits (%u rounds)\n", f.soldier ? "soldier" : "normal", (unsigned long long)f.hits, f.rounds); continue; }
        // target: nearest to (x, z) within 8 m
        V3 tgt{};
        float best = f.soldier ? 1e18f : 64.f;   // soldier: the nearest tracked one anywhere; normal: within 8 m
        bool found = false;
        if (f.soldier) {
            for (const TrackedZombie& z : zs) {
                const float d = (z.pos.x - f.x) * (z.pos.x - f.x) + (z.pos.z - f.z) * (z.pos.z - f.z);
                if (d < best) { best = d; tgt = z.pos + V3{z.vel.x, 0.f, z.vel.z} * (2.f / 60.f); found = true; }
            }
        } else {
            for (const ZombieFieldTile& t : hb.field().tiles)
                for (uint32_t s = 0; s < t.samples; ++s) {
                    const V3 p = t.pos[s];
                    bool sz = false;
                    for (const TrackedZombie& z : zs) sz = sz || std::hypot(z.pos.x - p.x, z.pos.z - p.z) < 0.6f;
                    const float d = (p.x - f.x) * (p.x - f.x) + (p.z - f.z) * (p.z - f.z);
                    if (!sz && d < best) { best = d; tgt = p; found = true; }
                }
        }
        if (!found || !w.context().horde) continue;
        f.x = tgt.x; f.z = tgt.z;   // follow it
        HitRequest h;
        h.origin = {tgt.x, tgt.y + 3.f, tgt.z};
        h.dir = {0.f, -1.f, 0.f};
        h.maxDist = 3.f;
        h.damage = f.dmg;
        h.shooterPacked = kFireShooter;
        h.flags = 0;   // body rounds
        w.context().horde->queueHits({h});
        ++f.rounds;
    }
}

bool soldierZombieVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    if (L.verb == "szspawn") {
        if (a.size() < 2 || !w.context().horde) { err = "szspawn X Z"; return true; }
        uint32_t lx, ly;
        zombieSoldierLook(0x5EEDu + (uint32_t)L.line, 0, lx, ly);
        const float x = fa(a, 0), z = fa(a, 1);
        const float y = w.context().nav && w.context().nav->ready() ? w.context().nav->surface(x, z) : 0.f;
        if (!w.context().horde->spawnZombie({x, y, z}, 0.f, std::max(0.1f, w.config().reanimation.healthMul), lx, ly)) err = "szspawn: outside the simulated window";
        return true;
    }
    if (L.verb == "szcorpsefill") {   // TEST HOOK (B polish): szcorpsefill N X Z R: N soldier zombie corpses (own looks) in a square
        if (a.size() < 3 || !w.app()) { err = "szcorpsefill N X Z [R]"; return true; }
        const int n = std::atoi(a[0].c_str());
        const float x = fa(a, 1), z = fa(a, 2), r = fa(a, 3, 8.f);
        for (int i = 0; i < n; ++i) {
            uint32_t lx, ly;
            zombieSoldierLook(0xC0A5u + (uint32_t)i * 7u, i % 3, lx, ly);
            w.app()->sim.requestSpawnLook({x - r, z - r, x + r, z + r}, 1, lx, ly, true);
        }
        return true;
    }
    if (L.verb == "firetest") {
        if (a.size() < 4 || (a[0] != "normal" && a[0] != "soldier")) { err = "firetest normal|soldier X Z DAMAGE"; return true; }
        FireTest& f = g_sz.ft[a[0] == "soldier" ? 1 : 0];
        f = FireTest{};
        f.on = true; f.soldier = a[0] == "soldier"; f.x = fa(a, 1); f.z = fa(a, 2); f.dmg = fa(a, 3, 0.6f);
        f.kills0 = w.horde().stats().killsTotal; f.hits0 = w.horde().stats().hitsByTestShooter; f.szKills0 = w.horde().stats().soldierZombieKills; f.lastFrame = w.horde().hitResultsFrame();
        return true;
    }
    if (L.verb == "szcamera") {   // szcamera [YAW PITCH DIST]: the camera on the first tracked soldier zombie (captures)
        const std::vector<TrackedZombie>& zs = tracked(w);
        AppState* app = w.app();
        // the first tracked soldier zombie, else its corpse, else a dead / rising soldier body
        V3 at{0.f, -1e9f, 0.f};
        if (!zs.empty()) at = zs[0].pos;
        else if (const std::vector<TrackedCorpse>* cs = w.context().horde ? w.context().horde->soldierZombieCorpses() : nullptr; cs && !cs->empty()) at = (*cs)[0].pos;
        else if (const SoldierPool* P = w.context().soldiers)
            for (uint32_t i = 0; i < P->capacity() && at.y < -1e8f; ++i) if (P->used[i] && !P->alive(i)) at = P->pos[i];
        if (!app || at.y < -1e8f) { err = "szcamera: no soldier zombie, corpse or body"; return true; }
        static float gameMin = -1.f;   // close-ups below the game's minimum distance (captures only; restored at >= it)
        if (gameMin < 0.f) gameMin = app->camera.settings.minDistance;
        app->camera.settings.minDistance = std::min(gameMin, std::max(3.f, fa(a, 2, gameMin)));
        app->camera.setImmediate({at.x, at.y, at.z}, fa(a, 0, app->camera.yaw()), fa(a, 1, app->camera.pitch()), fa(a, 2, app->camera.distance()));
        return true;
    }
    if (L.verb == "szrise") { w.reanimation().delayOverride = fa(a, 0, -1.f); return true; }   // TEST HOOK: rise delay s (-1: config)
    if (L.verb == "szreps") {   // per-frame soldier zombie representation count (GameRender): szreps on (resets) | off
        GameRender& r = w.gameRender();
        r.szRepsOn = a.empty() || a[0] != "off";
        if (r.szRepsOn) { r.szRepsMin = 1 << 30; r.szRepsMax = 0; r.szRepsFrames = 0; }
        else std::printf("  szreps: %llu frames, representations min %d max %d\n", (unsigned long long)r.szRepsFrames, r.szRepsMin, r.szRepsMax);
        return true;
    }
    if (L.verb == "szprobe") { g_sz.probe = a.empty() || a[0] != "off"; return true; }
    if (L.verb == "szlog") {
        const std::vector<TrackedZombie>& zs = tracked(w);
        std::printf("  soldier zombies: %zu tracked, %llu killed\n", zs.size(), (unsigned long long)w.horde().stats().soldierZombieKills);
        gpuSoldierZombies(w, true);
        for (const TrackedZombie& z : zs)
            std::printf("    inf %d state %u hp %.2f pos (%.1f %.1f %.1f) speed %.2f heading %.2f severed %03x\n", z.infantry, z.state, z.health, z.pos.x, z.pos.y, z.pos.z,
                        std::hypot(z.vel.x, z.vel.z), z.heading, z.severed);
        return true;
    }
    return false;
}

bool soldierZombieMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const std::vector<TrackedZombie>& zs = tracked(w);
    if (m == "szombies") { out = (double)zs.size(); return true; }
    if (m == "szombie_health") { out = 0; for (const TrackedZombie& z : zs) out = std::max(out, (double)z.health); return true; }
    if (m == "szombie_gpu") { out = (double)gpuSoldierZombies(w, false); return true; }
    if (m == "szombie_marked") { out = 0; for (const TrackedZombie& z : zs) out += lookIsSoldierZombie(z.lookY) ? 1 : 0; return true; }
    if (m == "szombie_infantry") { out = zs.empty() ? -1 : zs[0].infantry; return true; }
    if (m == "szreps_min") { out = w.gameRender().szRepsFrames ? w.gameRender().szRepsMin : -1; return true; }
    if (m == "szreps_max") { out = w.gameRender().szRepsMax; return true; }
    if (m == "szreps_frames") { out = (double)w.gameRender().szRepsFrames; return true; }
    if (m == "szreps") { out = w.gameRender().szRepsLast; return true; }
    if (m == "szcorpses") { const std::vector<TrackedCorpse>* cs = w.context().horde ? w.context().horde->soldierZombieCorpses() : nullptr; out = cs ? (double)cs->size() : 0; return true; }
    if (m == "szcorpses_all") { out = (double)w.horde().soldierZombieCorpsesAll(); return true; }    // every living one (GPU)
    if (m == "szcorpses_lost") { out = (double)w.horde().soldierZombieCorpsesLost(); return true; }  // tracked, over the list
    if (m == "szkeep") { out = w.app() ? (double)w.app()->sim.szCorpseKeep : 1.0; return true; }
    if (m == "szombie_dying") { out = 0; for (const TrackedZombie& z : zs) out += z.state == 3u ? 1 : 0; return true; }
    if (m == "rise_lost") { out = (double)w.reanimation().riseLost(); return true; }
    if (m == "szombie_kills") { out = (double)w.horde().stats().soldierZombieKills; return true; }
    if (m == "szombie_nan") { out = (double)w.horde().stats().soldierZombieNaN; return true; }
    if (m == "szombie_speed") { out = g_sz.samples ? g_sz.speedSum / (double)g_sz.samples : 0; return true; }
    if (m == "szombie_speed_ratio") { out = g_sz.samples ? g_sz.ratioSum / (double)g_sz.samples : 0; return true; }
    if (m == "szombie_samples") { out = (double)g_sz.samples; return true; }
    if (m == "firetest_hits" || m == "firetest_done") {
        if (k >= a.size() || (a[k] != "normal" && a[k] != "soldier")) { err = m + " normal|soldier"; return true; }
        const FireTest& f = g_sz.ft[a[k++] == "soldier" ? 1 : 0];
        out = m == "firetest_hits" ? (double)f.hits : f.done ? 1 : 0;
        return true;
    }
    return false;
}

} // namespace ttz::game
