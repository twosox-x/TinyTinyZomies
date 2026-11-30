// Giant irradiated zombies, G2 world (docs/GIANTS_APPROVED.md 2 "Cars", owner: they plough through the horde and kick
// cars aside). giantsWorldTick runs inside GiantSystem::tick after movement (final positions of this tick):
//
//  - Horde plough: every living giant (up to kMaxGiantDiscs = 4, nearest the camera first) is a moving repulsor disc
//    of its footprint radius in the GPU crowd sim (CrowdSim::setGiantDiscs -> SimUniforms.giantD -> sim_solve: agents
//    inside the disc, between its base and its height, are moved out to the rim radially, infinite mass, like the
//    soldier / Humvee body capsules but sized to the giant: capsules are limited to one 0.75 m sim cell, and a 12.5 m
//    Colossus would need ~500 of them). No new buffer binding (uniform block only). While a giant walks into zombies
//    (coarse zombie field tile in front of it not empty) a silent push (CrowdSim::requestPush, the Humvee run-over /
//    shake-off path) ahead of it knocks them aside: they stumble / fall.
//  - Car shove: a parked / wrecked city car whose ground box touches the footprint gets kicked aside
//    (CityVehicles::ram: an impulse of kickSpeed m/s away from the giant's path, a hop and a spin; the rigid body
//    then integrates, collides with walls and settles; its obstacle stamp in the zombies' grid and the soldiers'
//    NavGrid follow it (CityVehicles re-stamps moving / sleeping vehicles every update)). The side is the one the car's
//    centre is on, unless a building is right there (then the other side / straight ahead). A car still touching
//    after rekick s is kicked again (wedged against a wall).
//  - Car explosions: Behemoth / Colossus roll explodeChance (15 %) once per car per contact (a contact ends when the
//    car stayed clear of the footprint for contactEnd s); a hit sets the car burning with a short fuse (the existing
//    car-explosion path: CityVehicles fuse -> CrowdSim explosion, FX, chain reactions). Hulk: never (the kick damage
//    is capped so a kick alone never ignites a car).
//  - D's FX: every kick pushes a GiantFxEvent::Hit (pos = car, dir = kick, scale = kick speed); metal impact cues.
// Values: config/balance.json "giantsWorld" (UNAPPROVED).
//
// Script (tests/game/giants_cars.txt): verbs
//   gcarseed N                 seed of the explosion rolls (TEST HOOK)
//   gcarrolls TIER N           N synthetic car hits through the same roll as a real contact (rate check; no car touched)
//   gzsnap                     snapshot the living agents (sync GPU scan; gz_displaced compares with it)
//   gzprobe on|off             per-tick sync scan (every 6th tick): zombies inside a giant footprint (max), NaN agents
//   gcarignite X Z R [plain]   TEST HOOK: an intact parked car near X Z set burning, giant-caused (or "plain")
//   gcarhit ID X Z R           TEST HOOK: giantHitCar (G3's attack / fall path) on every car within R of X Z, by giant ID
//   gcarlog on|off             log every kick's displacement after 1 s
//   gworldlog                  print the counters
// metrics: gcar_contacts gcar_kicks gcar_rolls gcar_explosions gcar_disp1_min gcar_disp1_mean gcar_disp1_n gcar_disp1_frac2
//   ([TIER]: hulk|behemoth|colossus, that tier only) gcar_dominoes gcar_in_building gcar_nan gcar_roll_rate TIER (synthetic explosions / rolls) gcar_rolls_synth TIER
//   gz_inside (now, sync scan) gz_inside_max (probe, ticks after the first contact) gz_probe_ticks gz_nan
//   gz_displaced [D] (agents of the snapshot within the swept corridor that moved >= D m, default 1)
//   gz_still [D] (agents of the snapshot outside the corridor that moved >= D m: wander baseline) gz_discs (last tick)
//   gz_pushes  gcar_settled gcar_bad_tilt (settled kicked cars between 30 and 150 deg) gcar_roof gcar_tilt_max (wheels-down
//   ones) gcar_overlap_max (m a car box was inside a giant footprint) gcar_overlap_parked_max (a car at rest) gcar_overlap_ticks (> 0.1 m) gcar_righted
//   gfire_blasts gfire_rolls gfire_chained gfire_rate (chained / rolls) gfire_chain_max (per blast) gfire_normal_chained
//   (neighbours set burning by other blasts) gfire_explosions (all car explosions)
#include "game/GiantSystem.h"

#include "app/App.h"
#include "city/CityProps.h"
#include "city/CityVehicles.h"
#include "city/Json.h"
#include "game/Combat.h"
#include "game/GameContext.h"
#include "game/GameEvents.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/HordeInterface.h"
#include "gpu/GpuContext.h"
#include "sim/CrowdSim.h"
#include "sim/GpuTypes.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace ttz::game {

namespace {


struct WorldCfg {   // balance.json "giantsWorld" (UNAPPROVED)
    float discMargin = 0.2f;                  // m added to the footprint in the sim (the disc lags the giant by a tick)
    float pushInterval = 0.4f, pushStrength[3] = {3.f, 4.f, 5.f}, pushLethality = 0.02f, pushUp = 0.25f;
    float kickSpeed[3] = {10.f, 9.f, 11.f};    // m/s (CityVehicles::ram caps the car at 12 m/s)
    float kickHop[3] = {2.f, 2.f, 2.5f};      // m/s extra lift (airborne: less ground friction, the car flies a few metres)
    float kickSpin[3] = {2.5f, 3.f, 3.5f};    // rad/s extra yaw spin
    float kickDamage = 20.f;                  // car health off per kick (capped: a kick alone never ignites)
    float explodeChance[3] = {0.f, 0.15f, 0.15f};
    float explodeFuse = 0.5f;                 // s, then the existing car explosion
    float chainChance = 0.25f;                // a giant-caused car blast ignites each neighbour the normal rule would ...
    int chainMax = 2;                         // ... at this chance, at most chainMax, which chain no further
    float rightRate = 8.f;                    // 1/s: a kicked car is turned back to wheels-down while it moves (never on end)
    float contactMargin = 0.25f, rekick = 0.25f, contactEnd = 1.5f;
};
WorldCfg g_cfg;
bool g_cfgLoaded = false;

void loadCfg() {
    g_cfgLoaded = true;
    std::string text;
    for (const std::string& p : {std::string("config/balance.json"), std::string(TTZ_SOURCE_DIR) + "/config/balance.json"}) {
        std::ifstream f(p);
        if (!f) continue;
        std::stringstream ss; ss << f.rdbuf(); text = ss.str();
        break;
    }
    if (text.empty()) return;
    json::Value root;
    json::Parser ps(text);
    if (!ps.parse(root)) return;
    const json::Value& w = root["giantsWorld"];
    if (w.type != json::Value::Object) return;
    auto rd = [&](const char* k, float& v) { if (w.has(k)) v = (float)w[k].n(v); };
    auto rd3 = [&](const char* k, float* v) { if (w.has(k) && w[k].type == json::Value::Array) for (size_t i = 0; i < 3; ++i) v[i] = (float)w[k][i].n(v[i]); };
    rd("discMargin", g_cfg.discMargin); rd("pushInterval", g_cfg.pushInterval); rd3("pushStrength", g_cfg.pushStrength); rd("pushLethality", g_cfg.pushLethality); rd("pushUp", g_cfg.pushUp);
    rd3("kickSpeed", g_cfg.kickSpeed); rd3("kickSpin", g_cfg.kickSpin); rd3("kickHop", g_cfg.kickHop); rd("kickDamage", g_cfg.kickDamage);
    rd3("explodeChance", g_cfg.explodeChance); rd("explodeFuse", g_cfg.explodeFuse);
    rd("chainChance", g_cfg.chainChance); { float cm = (float)g_cfg.chainMax; rd("chainMax", cm); g_cfg.chainMax = (int)cm; } rd("rightRate", g_cfg.rightRate);
    rd("contactMargin", g_cfg.contactMargin); rd("rekick", g_cfg.rekick); rd("contactEnd", g_cfg.contactEnd);
}

struct Contact { double lastTouch = -1e9, lastKick = -1e9; bool spawnIn = false; };   // spawnIn: under the giant when it appeared
struct KickTrack { uint32_t car; double t0; float x0, z0, street; bool rekick = false; int tier = 0; bool d1 = false, settled = false; float maxD = 0.f; int fixes = 0; };
struct Stats {
    uint64_t contacts = 0, kicks = 0, rolls = 0, explosions = 0, pushes = 0, dominoes = 0, props = 0, trees = 0, propsInside = 0;
    uint64_t synthRolls[3] = {}, synthExpl[3] = {};
    double disp1Sum = 0; uint64_t disp1N = 0; float disp1Min = 1e9f;
    double tSum[3] = {}; uint64_t tN[3] = {}, t2[3] = {}; float tMin[3] = {1e9f, 1e9f, 1e9f};   // per tier
    uint64_t inBuilding = 0, carNan = 0;
    uint32_t caps = 0;
    int insideMax = 0; uint64_t probeTicks = 0, zNan = 0; float penMax = 0.f;
    uint64_t settled = 0, badTilt = 0, roofDown = 0, righted = 0, outPush = 0; float tiltMax = 0.f;   // settled kicked cars (tilt deg, 0..90 band)
    float overlapMax = 0.f, overlapParkedMax = 0.f; uint64_t overlapTicks = 0;   // car boxes inside a giant footprint (m deep, car-ticks > 0.1 m)
};
struct State {
    std::unordered_map<uint64_t, Contact> contacts;   // (giant id << 32) | car
    std::vector<KickTrack> kicks;
    std::unordered_map<uint32_t, double> pushT;       // giant id -> last push time
    std::unordered_map<uint32_t, double> born;        // giant id -> first tick seen
    std::unordered_map<uint32_t, double> pinT;        // car -> last time its pile was shoved
    uint32_t rng = 0x6A5D39E1u;
    Stats st;
    bool probe = false, verbose = false; uint64_t probeN = 0; bool contactSeen = false;
    std::vector<V3> snap;                             // gzsnap agent positions
    std::vector<V3> swept;                            // giant positions sampled since the snapshot (corridor)
    std::vector<float> sweptR;
};
State g_s;

float rand01() { uint32_t& x = g_s.rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return (float)(x & 0xFFFFFFu) / 16777216.f; }

int tierIx(GiantTier t) { return std::clamp((int)t - 1, 0, 2); }

// One explosion roll of a car hit by a giant of tier t (real contacts and the synthetic rate test share it).
bool rollExplosion(GiantTier t) { const float c = g_cfg.explodeChance[tierIx(t)]; return c > 0.f && rand01() < c; }

// distance from (x, z) to the car's ground box (0 inside)
float boxDist(float x, float z, float cx, float cz, float hx, float hz, float yaw) {
    const float dx = x - cx, dz = z - cz, c = std::cos(yaw), s = std::sin(yaw);
    const float lx = dx * c - dz * s, lz = dx * s + dz * c;   // local X = (cos yaw, -sin yaw), local Z = (sin yaw, cos yaw)
    const float ex = std::max(0.f, std::fabs(lx) - hx), ez = std::max(0.f, std::fabs(lz) - hz);
    return std::hypot(ex, ez);
}

// free run (m) from (x, z) along (dx, dz), starting `start` m out (past the car's own box), up to `reach`: buildings
// (baked heights) only, or also sleeping vehicles / parked cars (solid)
// (street props higher than 0.6 m count unless they can be knocked over: the kicked car flattens them)
float freeRun(const CityVehicles& cv, const CityProps& props, float x, float z, float dx, float dz, float street, float start, float reach, bool solid) {
    for (float t = start; t <= reach; t += 0.5f) {
        const float px = x + dx * t, pz = z + dz * t;
        const float h = solid ? cv.solidAt(px, pz) : cv.groundAt(px, pz);
        if (h <= street + (solid ? 0.5f : 0.6f)) continue;
        if (!solid && h <= street + 1.2f) { const uint32_t pr = props.propAt(px, pz, 0.6f); if (pr != UINT32_MAX && props.knockable(pr)) continue; }
        return t - start;
    }
    return reach - start;
}

bool finite3(const float* p) { return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); }

// CityVehicles bodies: q = (x, y, z, w) model -> world; model X = length, Y = up, Z = width
void qrot3(const float* q, const float* v, float* o) {
    const float t[3] = {2.f * (q[1] * v[2] - q[2] * v[1]), 2.f * (q[2] * v[0] - q[0] * v[2]), 2.f * (q[0] * v[1] - q[1] * v[0])};
    o[0] = v[0] + q[3] * t[0] + (q[1] * t[2] - q[2] * t[1]);
    o[1] = v[1] + q[3] * t[1] + (q[2] * t[0] - q[0] * t[2]);
    o[2] = v[2] + q[3] * t[2] + (q[0] * t[1] - q[1] * t[0]);
}
float tiltDeg(const Vehicle& c) {   // angle between the car's up axis and the world up (0 wheels down, 180 on the roof)
    const float up[3] = {0.f, 1.f, 0.f};
    float u[3]; qrot3(c.q, up, u);
    return std::acos(std::clamp(u[1], -1.f, 1.f)) * 57.29578f;
}
// Turn the car toward wheels-down about its centre of mass, keeping its heading (owner: never left on end / on its side);
// damps the pitch / roll rates. alpha 1 = at once.
void rightCar(Vehicle& c, float alpha) {
    const float ex[3] = {1.f, 0.f, 0.f}, ez[3] = {0.f, 0.f, 1.f};
    float ax[3], az[3];
    qrot3(c.q, ex, ax); qrot3(c.q, ez, az);
    float th;   // yaw of the upright target: q_t maps model X to (cos th, 0, -sin th)
    if (std::fabs(ax[1]) < 0.95f) th = std::atan2(-ax[2], ax[0]);
    else th = std::atan2(-az[2], az[0]) - 1.5707963f;   // long axis vertical: heading from the width axis
    float qt[4] = {0.f, std::sin(0.5f * th), 0.f, std::cos(0.5f * th)};
    const float d = c.q[0] * qt[0] + c.q[1] * qt[1] + c.q[2] * qt[2] + c.q[3] * qt[3];
    if (d < 0.f) for (float& x : qt) x = -x;
    float l = 0.f;
    for (int k = 0; k < 4; ++k) { c.q[k] += (qt[k] - c.q[k]) * alpha; l += c.q[k] * c.q[k]; }
    l = std::sqrt(std::max(l, 1e-12f));
    for (float& x : c.q) x /= l;
    c.w[0] *= 1.f - alpha; c.w[2] *= 1.f - alpha;
}

bool scanAgents(AppState* app, std::vector<GpuAgent>& ag) {
    ag.clear();
    if (!app) return false;
    const uint32_t live = app->sim.stats().live;
    if (!live) return true;
    ag.resize(live);
    SDL_WaitForGPUIdle(app->gpu.device());
    return app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent));
}
bool living(const GpuAgent& a) { return (a.info.x & 0xFFu) < 3u; }

int insideCount(const GiantSystem& gs, const std::vector<GpuAgent>& ag, uint64_t* nan) {
    int n = 0;
    for (const GpuAgent& a : ag) {
        if (!std::isfinite(a.pos.x) || !std::isfinite(a.pos.y) || !std::isfinite(a.pos.z)) { if (nan) ++*nan; continue; }
        if (!living(a)) continue;
        for (const GiantEntity& g : gs.giants()) {
            if (!giantActive(g)) continue;   // [G1 gate] placed giants only
            const float R = g.footprintRadius();
            if (a.pos.y < g.pos.y - 0.5f || a.pos.y > g.pos.y + g.height()) continue;
            const float d = std::hypot(a.pos.x - g.pos.x, a.pos.z - g.pos.z);
            if (d < R) {
                ++n;
                if (R - d > g_s.st.penMax) g_s.st.penMax = R - d;
                if (g_s.verbose) SDL_Log("giants: zombie inside giant %u: %.2f m deep at %.1f %.1f %.1f (state %u)", g.id, R - d, a.pos.x, a.pos.y, a.pos.z, a.info.x & 0xFFu);
                break;
            }
        }
    }
    return n;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------------
void giantsWorldTick(GameContext& ctx, GiantSystem& gs, float dt) {
    (void)dt;
    if (!g_cfgLoaded) loadCfg();
    AppState* app = gs.app;
    GameWorld* world = gs.world;
    if (!app) return;
    {   // the horde repulsor discs (nearest the camera first)
        std::vector<const GiantEntity*> live;
        for (const GiantEntity& g : gs.giants()) if (giantActive(g)) live.push_back(&g);   // [G1 gate] placed giants only
        const V3 cam = app->camera.target();
        std::sort(live.begin(), live.end(), [&](const GiantEntity* x, const GiantEntity* y) {
            return (x->pos.x - cam.x) * (x->pos.x - cam.x) + (x->pos.z - cam.z) * (x->pos.z - cam.z) < (y->pos.x - cam.x) * (y->pos.x - cam.x) + (y->pos.z - cam.z) * (y->pos.z - cam.z);
        });
        float d[kMaxGiantDiscs][5] = {};
        const int n = std::min((int)live.size(), kMaxGiantDiscs);
        for (int k = 0; k < n; ++k) { const GiantEntity& g = *live[(size_t)k]; d[k][0] = g.pos.x; d[k][1] = g.pos.z; d[k][2] = g.footprintRadius() + g_cfg.discMargin; d[k][3] = g.pos.y; d[k][4] = g.height() + 1.f; }
        app->sim.setGiantDiscs(d, n);
        g_s.st.caps = (uint32_t)n;
    }
    CityVehicles& cv = app->vehicles;
    const double now = ctx.time;
    cv.giantChainChance = g_cfg.chainChance; cv.giantChainMax = g_cfg.chainMax;

    for (const GiantEntity& g : gs.giants()) {
        if (!giantActive(g)) continue;   // [G1 gate] placed giants only
        const int ti = tierIx(g.tier);
        const float R = g.footprintRadius();
        const float fx = std::sin(g.yaw), fz = std::cos(g.yaw);
        const float sp = std::hypot(g.vel.x, g.vel.z);
        if (!g_s.snap.empty()) { g_s.swept.push_back(g.pos); g_s.sweptR.push_back(R); }

        // ---- horde: stumble push ahead while walking into zombies
        if (ctx.horde && sp > 0.2f) {
            const V3 ahead{g.pos.x + fx * R * 0.7f, g.pos.y, g.pos.z + fz * R * 0.7f};
            const ZombieFieldTile* t = ctx.horde->field().at(ahead.x, ahead.z);
            double& last = g_s.pushT[g.id];
            if (t && t->count > 0 && now - last >= g_cfg.pushInterval) {
                last = now;
                app->sim.requestPush(ahead.x, ahead.y + 0.2f, ahead.z, R + 1.2f, g_cfg.pushStrength[ti], g_cfg.pushLethality, g_cfg.pushUp);
                ++g_s.st.pushes;
            }
        }

        // ---- everything standing under the footprint goes down (owner: zero clipping): trees topple, lamps, benches, bins,
        // kiosks, bus stops fall away from the giant (CityProps::knock forced: fall animation, debris FX, blocking cell
        // cleared, persistent); D gets a GiantFxEvent::Hit per tree (leaf burst)
        for (int n = 0; n < 12; ++n) {
            const uint32_t pr = app->cityProps.propAt(g.pos.x, g.pos.z, R + 0.3f, true);
            if (pr == UINT32_MAX) break;
            const CityProp& P = app->cityProps.prop(pr);
            float ox = P.x - g.pos.x, oz = P.z - g.pos.z;
            const float ol = std::hypot(ox, oz);
            ox = ol > 0.1f ? ox / ol : fx; oz = ol > 0.1f ? oz / ol : fz;
            const float kx = ox + 0.5f * fx, kz = oz + 0.5f * fz;   // away from the giant, the way it walks
            if (!app->cityProps.knock(pr, kx, kz, std::max(3.f, 2.f * sp + 3.f), true)) break;
            ++g_s.st.props;
            const bool tree = app->cityProps.name(pr) == "tree";
            if (tree) {
                ++g_s.st.trees;
                GiantFxEvent ev; ev.kind = GiantFxKind::Hit; ev.tier = g.tier; ev.giant = g.id;
                ev.pos = {P.x, P.y + 0.6f * app->cityProps.height(pr), P.z}; ev.dir = {kx, 0.5f, kz}; ev.scale = 0.f;   // scale 0: a toppled tree
                gs.fx().events.push_back(ev);
            }
            if (ctx.events) ctx.events->cues.push_back({tree || app->cityProps.material(pr) == PropMaterial::Wood ? AudioCueKind::ImpactWood : AudioCueKind::ImpactMetal, {P.x, P.y, P.z}, 1.2f});
        }
        if (app->cityProps.propAt(g.pos.x, g.pos.z, R - 0.2f, true) != UINT32_MAX) ++g_s.st.propsInside;   // still standing inside

        // ---- cars: kick the ones the footprint touches
        const float reach = R + g_cfg.contactMargin;
        for (uint32_t i = 0; i < cv.count(); ++i) {
            const Vehicle& c = cv.vehicle(i);
            if (c.removed || !c.inWindow) continue;
            if (std::fabs(c.p[0] - g.pos.x) > reach + 4.f || std::fabs(c.p[2] - g.pos.z) > reach + 4.f) continue;
            if (!cv.model(c.variant).dynamic) continue;
            if (c.p[1] > g.pos.y + g.height() || c.p[1] < g.pos.y - 3.f) continue;   // on a roof / under the street
            float cx, cz, hx, hz, yaw;
            cv.groundBox(i, cx, cz, hx, hz, yaw);
            const float bd = boxDist(g.pos.x, g.pos.z, cx, cz, hx, hz, yaw);
            if (bd > reach) continue;
            Contact& ct0 = g_s.contacts[((uint64_t)g.id << 32) | i];
            double& born = g_s.born[g.id];
            if (born == 0.0) born = now + 1e-6;
            if (bd < R && now - born < 0.5) ct0.spawnIn = true;   // spawned on top of it (G1 fits the footprint to buildings only)
            if (bd < R && !ct0.spawnIn) {
                if (R - bd > g_s.st.overlapMax && g_s.verbose)
                    SDL_Log("giants: car %u %.2f m inside giant %u (%s, v %.1f %.1f %.1f, contact %d, tilt %.0f, at %.1f %.1f y %.2f, ground %.2f solid %.2f)", i, R - bd, g.id, c.active ? "moving" : "parked",
                            c.v[0], c.v[1], c.v[2], (int)c.contact, tiltDeg(c), cx, cz, c.p[1], cv.groundAt(cx, cz), cv.solidAt(cx, cz));
                g_s.st.overlapMax = std::max(g_s.st.overlapMax, R - bd);
                if (!c.active) g_s.st.overlapParkedMax = std::max(g_s.st.overlapParkedMax, R - bd);   // a car at rest in it
                if (R - bd > 0.1f) ++g_s.st.overlapTicks;
            }
            const uint64_t key = ((uint64_t)g.id << 32) | i;
            Contact& ct = g_s.contacts[key];
            const bool fresh = now - ct.lastTouch > g_cfg.contactEnd;
            ct.lastTouch = now;
            if (now - ct.lastKick < g_cfg.rekick) continue;
            ct.lastKick = now;
            g_s.contactSeen = true;
            // direction: away from the path (the side the car is on), a bit forward; never into a building; prefer a
            // lane free of parked cars (the kick is a few metres: buildings first, then other cars)
            const float lx = fz, lz = -fx;   // giant's right
            const float tox = cx - g.pos.x, toz = cz - g.pos.z;
            float side = tox * lx + toz * lz >= 0.f ? 1.f : -1.f;
            const float fwd = sp > 0.2f ? 0.3f : 0.f;
            const float street = cv.groundAt(cx, cz);
            const float kr = 0.6f * g_cfg.kickSpeed[ti] + 1.f;
            const float rl = std::max(0.1f, std::hypot(tox, toz));
            // only directions away from the giant (out of its footprint, never under its body); a re-kick (the car is
            // still touching) goes straight out from the centre
            const float cand[5][3] = {{fwd * fx + side * lx, fwd * fz + side * lz, side}, {side * lx, side * lz, side},
                                      {tox / rl, toz / rl, side}, {0.5f * fx + side * lx, 0.5f * fz + side * lz, side}, {-0.3f * fx + side * lx, -0.3f * fz + side * lz, side}};
            float dx = tox / rl, dz = toz / rl, best = -1e9f;
            for (int q = 0; q < 5; ++q) {
                float ux = cand[q][0], uz = cand[q][1];
                // must point out of the footprint (a re-kick of a car still touching may also slide it along the rim)
                if ((ux * tox + uz * toz) < (fresh ? 0.35f : 0.f) * rl * std::hypot(ux, uz)) continue;
                const float ul = std::hypot(ux, uz);
                if (ul < 1e-3f) continue;
                ux /= ul; uz /= ul;
                const float c0 = std::cos(yaw), s0 = std::sin(yaw);   // own box extent along the direction
                const float ext = std::fabs(ux * c0 - uz * s0) * hx + std::fabs(ux * s0 + uz * c0) * hz;
                const float fb = freeRun(cv, app->cityProps, cx, cz, ux, uz, street, ext + 0.3f, ext + 0.3f + kr, false);
                float fs = freeRun(cv, app->cityProps, cx, cz, ux, uz, street, ext + 0.3f, ext + 0.3f + kr, true);
                if (fs < kr - 0.01f) {   // a parked car in the way that has room itself: the domino clears the lane
                    const float bx = cx + ux * (ext + 0.55f + fs), bz = cz + uz * (ext + 0.55f + fs);
                    const uint32_t j = cv.groundAt(bx, bz) > street + 0.6f ? UINT32_MAX : cv.parkedAt(bx, bz, 0.6f);
                    if (j != UINT32_MAX && j != i) {
                        float jx, jz, jhx, jhz, jyaw;
                        cv.groundBox(j, jx, jz, jhx, jhz, jyaw);
                        const float cj = std::cos(jyaw), sj = std::sin(jyaw);
                        const float ej = std::fabs(ux * cj - uz * sj) * jhx + std::fabs(ux * sj + uz * cj) * jhz;
                        const float runJ = freeRun(cv, app->cityProps, jx, jz, ux, uz, street, ej + 0.3f, ej + 0.3f + kr, true);
                        fs += 0.8f * runJ;
                    }
                }
                const float score = (fb >= kr - 0.01f ? 100.f : 10.f * fb) + fs - 0.3f * (float)q;   // buildings first, then cars, then order
                if (score > best) { best = score; dx = ux; dz = uz; side = cand[q][2]; }
            }
            const float l = std::max(1e-3f, std::hypot(dx, dz));
            dx /= l; dz /= l;
            if (g_s.verbose) SDL_Log("giants: kick car %u at %.1f %.1f dir %.2f %.2f (score %.1f)", i, cx, cz, dx, dz, best);
            for (float t = 1.f; t <= 1.f + 0.6f * g_cfg.kickSpeed[ti] + 2.f; t += 0.75f) {   // lamps / bins in its way go down
                const uint32_t pr = app->cityProps.propAt(cx + dx * t, cz + dz * t, 0.8f);
                if (pr != UINT32_MAX && app->cityProps.knockable(pr) && app->cityProps.knock(pr, dx, dz, g_cfg.kickSpeed[ti])) ++g_s.st.props;
            }
            const float dmg = std::clamp(std::min(g_cfg.kickDamage, c.health - 1.f), 0.f, g_cfg.kickDamage);
            const float vy0 = c.v[1];
            if (!cv.ram(i, dx, dz, g_cfg.kickSpeed[ti], dmg)) continue;
            Vehicle& cm = cv.vehicle(i);
            cm.w[0] = 0.f; cm.w[2] = 0.f;            // a flat spin: no tumble onto its end
            if (fresh) { cm.w[1] += side * g_cfg.kickSpin[ti]; cm.v[1] += g_cfg.kickHop[ti]; }   // spins away from the giant, hops
            else {   // a re-kick of a car still touching: a horizontal shove only (repeated hops would launch it upward)
                cm.v[0] = dx * g_cfg.kickSpeed[ti]; cm.v[2] = dz * g_cfg.kickSpeed[ti]; cm.v[1] = std::max(vy0, 0.5f);
            }
            ++g_s.st.kicks;
            g_s.kicks.push_back({i, now, cx, cz, street, !fresh, ti});
            {   // domino: a parked car right in the kick's way is shoved along too (else the kicked car just bumps it)
                const float c0 = std::cos(yaw), s0 = std::sin(yaw);
                const float ext = std::fabs(dx * c0 - dz * s0) * hx + std::fabs(dx * s0 + dz * c0) * hz;
                for (float t = ext + 0.3f; t <= ext + 0.3f + 0.6f * g_cfg.kickSpeed[ti]; t += 0.5f) {
                    const float px = cx + dx * t, pz = cz + dz * t;
                    if (cv.groundAt(px, pz) > street + 1.2f) break;   // a building: nothing to shove
                    if (cv.solidAt(px, pz) <= street + 0.5f) continue;
                    const uint32_t j = cv.parkedAt(px, pz, 0.6f);
                    if (g_s.verbose) SDL_Log("giants:   in the way at %.1f m: car %d", t, j == UINT32_MAX ? -1 : (int)j);
                    if (j == UINT32_MAX || j == i || !cv.model(cv.vehicle(j).variant).dynamic) break;
                    const Vehicle& cj = cv.vehicle(j);
                    float jx, jz, jhx, jhz, jyaw;
                    cv.groundBox(j, jx, jz, jhx, jhz, jyaw);
                    const float dj = std::clamp(std::min(0.5f * g_cfg.kickDamage, cj.health - 1.f), 0.f, g_cfg.kickDamage);
                    if (cv.ram(j, dx, dz, g_cfg.kickSpeed[ti], dj)) {
                        Vehicle& cjm = cv.vehicle(j);
                        cjm.v[1] += 0.8f * g_cfg.kickHop[ti];
                        cjm.w[0] = 0.f; cjm.w[2] = 0.f;
                        cjm.w[1] += side * 0.5f * g_cfg.kickSpin[ti];
                        ++g_s.st.dominoes;
                        g_s.contacts[((uint64_t)g.id << 32) | j].lastKick = now;
                        g_s.kicks.push_back({j, now, jx, jz, cv.groundAt(jx, jz), true, ti});
                    }
                    break;
                }
            }
            const V3 at{cx, street + 0.6f, cz};
            GiantFxEvent ev; ev.kind = GiantFxKind::Hit; ev.tier = g.tier; ev.giant = g.id; ev.pos = at; ev.dir = {dx, 0.3f, dz}; ev.scale = g_cfg.kickSpeed[ti];
            gs.fx().events.push_back(ev);
            if (ctx.events) {
                ctx.events->cues.push_back({AudioCueKind::ImpactMetal, at, std::min(2.f, 0.6f + 0.15f * g_cfg.kickSpeed[ti])});
                ctx.events->cues.push_back({AudioCueKind::VehicleRam, at, 1.2f});
            }
            if (world) { NoiseEvent n; n.pos = at; n.intensity = 1.0f; n.radius = 60.f; n.duration = 2.f; world->combat().addNoise(n); }
            if (fresh) {   // one explosion roll per car per contact (Behemoth / Colossus 15 %, Hulk never)
                ++g_s.st.contacts;
                if (g_cfg.explodeChance[ti] > 0.f) {
                    ++g_s.st.rolls;
                    if (rollExplosion(g.tier) && !cm.drained && cm.state != VehState::Burning && cm.state != VehState::Wrecked) {
                        cm.state = VehState::Burning;   // the existing car-explosion path (same as shots / flames: fuse -> blast)
                        cm.fuse = g_cfg.explodeFuse;
                        cm.giantFire = 1;               // its blast: neighbours at chainChance, at most chainMax (CityVehicles)
                        ++g_s.st.explosions;
                    }
                }
            }
        }
    }

    // ---- moving cars near a giant (kicked, chained, thrown by a blast): wheels-down, and out of / away from the footprint
    {
        const float alpha = 1.f - std::exp(-g_cfg.rightRate * std::max(dt, 1e-3f));
        for (uint32_t i = 0; i < cv.count(); ++i) {
            Vehicle& c = cv.vehicle(i);
            if (!c.active || c.removed || !c.inWindow || !finite3(c.p)) continue;
            bool near = false;
            for (const GiantEntity& g : gs.giants()) {
                if (!giantActive(g)) continue;   // [G1 gate] placed giants only
                const float R = g.footprintRadius();
                const float ddx = c.p[0] - g.pos.x, ddz = c.p[2] - g.pos.z, dd = std::hypot(ddx, ddz);
                if (dd > R + 15.f) continue;
                near = true;
                float cx, cz, hx, hz, yaw;
                cv.groundBox(i, cx, cz, hx, hz, yaw);
                if (boxDist(g.pos.x, g.pos.z, cx, cz, hx, hz, yaw) < R + 0.3f && c.p[1] < g.pos.y + g.height()) {
                    // inside (or about to touch) the footprint: at least giant speed + 2 m/s straight out, never back in
                    float rx = dd > 1e-3f ? ddx / dd : std::sin(g.yaw), rz = dd > 1e-3f ? ddz / dd : std::cos(g.yaw);
                    {   // straight out blocked (a wall / parked car right behind it): slide along the rim, the way the giant walks
                        const float street = cv.groundAt(cx, cz), c0 = std::cos(yaw), s0 = std::sin(yaw);
                        const float ext = std::fabs(rx * c0 - rz * s0) * hx + std::fabs(rx * s0 + rz * c0) * hz;
                        if (freeRun(cv, app->cityProps, cx, cz, rx, rz, street, ext + 0.2f, ext + 1.4f, true) < 1.f) {
                            float tx = -rz, tz = rx;
                            if (tx * std::sin(g.yaw) + tz * std::cos(g.yaw) < 0.f) { tx = -tx; tz = -tz; }
                            const float ux = 0.3f * rx + tx, uz = 0.3f * rz + tz, ul = std::hypot(ux, uz);
                            rx = ux / ul; rz = uz / ul;
                        }
                    }
                    const float need = std::hypot(g.vel.x, g.vel.z) + 4.f, vr = c.v[0] * rx + c.v[2] * rz;
                    if (vr < need) { c.v[0] += rx * (need - vr); c.v[2] += rz * (need - vr); ++g_s.st.outPush; }
                    // pinned in a pile of parked cars (it does not move although pushed): the parked cars on its outer
                    // side are shoved out too (they hold it in)
                    const float depth = R - boxDist(g.pos.x, g.pos.z, cx, cz, hx, hz, yaw);
                    double& lastP = g_s.pinT[i];
                    if (depth > 0.15f && now - lastP > 0.5) {
                        lastP = now;
                        for (uint32_t j = 0; j < cv.count(); ++j) {
                            const Vehicle& cj = cv.vehicle(j);
                            if (j == i || cj.removed || cj.active || !cj.inWindow || !cv.model(cj.variant).dynamic) continue;
                            const float jx = cj.p[0] - c.p[0], jz = cj.p[2] - c.p[2];
                            if (jx * jx + jz * jz > 5.5f * 5.5f || jx * rx + jz * rz < -0.5f) continue;
                            const float jl = std::max(0.1f, std::hypot(cj.p[0] - g.pos.x, cj.p[2] - g.pos.z));
                            if (cv.ram(j, (cj.p[0] - g.pos.x) / jl, (cj.p[2] - g.pos.z) / jl, g_cfg.kickSpeed[tierIx(g.tier)], 0.f)) {
                                Vehicle& cjm = cv.vehicle(j); cjm.w[0] = 0.f; cjm.w[2] = 0.f; ++g_s.st.dominoes;
                                g_s.kicks.push_back({j, now, cj.p[0], cj.p[2], cv.groundAt(cj.p[0], cj.p[2]), true, tierIx(g.tier)});
                            }
                        }
                    }
                }
            }
            if (!near) for (const KickTrack& k : g_s.kicks) if (k.car == i) { near = true; break; }
            if (!near) continue;
            const float t = tiltDeg(c);
            // airborne: turned wheels-down; on the ground only when tipping over (> 45 deg: on its side / end), so the
            // righting never fights a car resting on a kerb or a pile (rotating into the ground lifts it)
            if (t > (c.contact ? 45.f : 20.f) && t < 160.f) { rightCar(c, t > 60.f ? std::max(alpha, 0.35f) : alpha); ++g_s.st.righted; }
            else if (t >= 160.f) { c.w[0] *= 1.f - alpha; c.w[2] *= 1.f - alpha; }   // on the roof: let it lie, no more tumbling
        }
    }

    // ---- kicked cars: displacement after 1 s, never left inside a building, no NaN
    for (KickTrack& k : g_s.kicks) {
        if (k.settled || k.car >= cv.count()) { k.settled = true; continue; }
        if (cv.vehicle(k.car).active) cv.vehicle(k.car).giantKick = true;   // in flight: no zombie / shot-grid stamp (CityVehicles)
        const Vehicle& c = cv.vehicle(k.car);
        if (!finite3(c.p) || !finite3(c.v)) { ++g_s.st.carNan; k.settled = true; continue; }
        float cx, cz, hx, hz, yaw;
        cv.groundBox(k.car, cx, cz, hx, hz, yaw);
        if (!k.d1) k.maxD = std::max(k.maxD, std::hypot(cx - k.x0, cz - k.z0));
        if (!k.d1 && now - k.t0 >= 1.0) {   // the first kick of a contact (a re-kick of a car wedged against a wall is not counted)
            k.d1 = true;
            const float d = k.maxD;   // the furthest it got within 1 s of the kick
            if (!k.rekick) {
                g_s.st.disp1Sum += d; ++g_s.st.disp1N; g_s.st.disp1Min = std::min(g_s.st.disp1Min, d);
                g_s.st.tSum[k.tier] += d; ++g_s.st.tN[k.tier]; if (d >= 2.f) ++g_s.st.t2[k.tier]; g_s.st.tMin[k.tier] = std::min(g_s.st.tMin[k.tier], d);
            }
            if (g_s.verbose) SDL_Log("giants: car %u kicked%s at %.1f: %.2f m within 1 s (%.2f m at 1 s)", k.car, k.rekick ? " again" : "", k.t0, d, std::hypot(cx - k.x0, cz - k.z0));
        }
        if (now - k.t0 >= 4.0 && (!c.active || now - k.t0 >= 8.0)) {
            if (c.removed) { k.settled = true; continue; }
            {   // landed wheels-down (< 30 deg) or on its roof (> 150 deg), never on its side / end
                const float t = tiltDeg(c);
                if (t >= 30.f && t <= 150.f && k.fixes < 3) {   // wake it with a small hop: the righting above stands it up
                    ++k.fixes; k.t0 = now - 2.5;
                    Vehicle& cm = cv.vehicle(k.car);
                    // resting tilted on something (a pile / kerb): hop it off toward the side it leans to, set wheels-down
                    const float up0[3] = {0.f, 1.f, 0.f};
                    float u[3]; qrot3(cm.q, up0, u);
                    const float ul = std::hypot(u[0], u[2]);
                    const float sx = ul > 1e-3f ? u[0] / ul : 1.f, sz = ul > 1e-3f ? u[2] / ul : 0.f;
                    if (!cm.active) cv.ram(k.car, sx, sz, 0.01f, 0.f);
                    rightCar(cm, 1.f);
                    cm.v[0] += sx * 2.5f; cm.v[2] += sz * 2.5f;
                    cm.v[1] = std::max(cm.v[1], 2.5f);
                    if (g_s.verbose) SDL_Log("giants: kicked car %u settled at %.0f deg tilt: righting (%d)", k.car, t, k.fixes);
                    continue;
                }
                k.settled = true;
                ++g_s.st.settled;
                if (t > 150.f) ++g_s.st.roofDown;
                else g_s.st.tiltMax = std::max(g_s.st.tiltMax, t);
                if (t >= 30.f && t <= 150.f) { ++g_s.st.badTilt; SDL_Log("giants: kicked car %u settled at %.0f deg tilt (%.1f %.1f)", k.car, t, cx, cz); }
            }
            if (cv.groundAt(cx, cz) > k.street + 1.0f) {   // landed in a building cell: kick it back out to the street
                ++g_s.st.inBuilding;
                const float bx = k.x0 - cx, bz = k.z0 - cz, bl = std::max(0.1f, std::hypot(bx, bz));
                if (cv.ram(k.car, bx / bl, bz / bl, std::min(6.f, 1.5f + bl), 0.f)) cv.vehicle(k.car).giantKick = true;
                SDL_Log("giants: car %u ended in a building cell at %.1f %.1f (kicked back toward %.1f %.1f)", k.car, cx, cz, k.x0, k.z0);
            }
        }
    }
    g_s.kicks.erase(std::remove_if(g_s.kicks.begin(), g_s.kicks.end(), [](const KickTrack& k) { return k.settled; }), g_s.kicks.end());
    // forget stale contacts
    if ((ctx.tick & 63u) == 0u)
        for (auto it = g_s.contacts.begin(); it != g_s.contacts.end();) { if (now - it->second.lastTouch > 10.0) it = g_s.contacts.erase(it); else ++it; }

    // ---- test probe (sync GPU scan every 3rd tick)
    if (g_s.probe && (++g_s.probeN % 6u) == 0u) {
        std::vector<GpuAgent> ag;
        if (scanAgents(app, ag)) {
            const int n = insideCount(gs, ag, &g_s.st.zNan);
            ++g_s.st.probeTicks;
            if (g_s.contactSeen || n == 0) g_s.st.insideMax = std::max(g_s.st.insideMax, n);
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// ---------------------------------------------------------------------------------------------------------------------
namespace {
float fa(const std::vector<std::string>& a, size_t i, float d = 0.f) { return i < a.size() ? (float)std::atof(a[i].c_str()) : d; }
int parseTier(const std::string& s) {
    if (s == "hulk" || s == "1") return 0;
    if (s == "behemoth" || s == "2") return 1;
    if (s == "colossus" || s == "3") return 2;
    return -1;
}
GiantSystem* systemOf(GameWorld& w);
} // namespace

bool giantsWorldVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    if (!g_cfgLoaded) loadCfg();
    if (L.verb == "gcarseed") { g_s.rng = a.empty() ? 1u : (uint32_t)std::strtoul(a[0].c_str(), nullptr, 10) | 1u; return true; }
    if (L.verb == "gcarrolls") {
        const int t = a.size() >= 2 ? parseTier(a[0]) : -1;
        if (t < 0) { err = "gcarrolls hulk|behemoth|colossus N"; return true; }
        const int n = std::max(0, std::atoi(a[1].c_str()));
        for (int i = 0; i < n; ++i) { ++g_s.st.synthRolls[t]; if (rollExplosion((GiantTier)(t + 1))) ++g_s.st.synthExpl[t]; }
        std::printf("  gcarrolls %s: %llu explosions / %llu hits\n", a[0].c_str(), (unsigned long long)g_s.st.synthExpl[t], (unsigned long long)g_s.st.synthRolls[t]);
        return true;
    }
    if (L.verb == "gzsnap") {
        std::vector<GpuAgent> ag;
        g_s.snap.clear(); g_s.swept.clear(); g_s.sweptR.clear();
        if (!scanAgents(w.app(), ag)) { err = "gzsnap: no GPU scan"; return true; }
        for (const GpuAgent& x : ag) g_s.snap.push_back(living(x) ? V3{x.pos.x, x.pos.y, x.pos.z} : V3{1e9f, 0.f, 1e9f});
        std::printf("  gzsnap: %zu agents\n", g_s.snap.size());
        return true;
    }
    if (L.verb == "gcarignite") {   // TEST HOOK: gcarignite X Z R [plain]: one intact parked car within R set burning (0.3 s
        // fuse), giant-caused (tagged: neighbours at chainChance, at most chainMax) unless "plain" (the normal chain)
        AppState* app = w.app();
        if (!app || a.size() < 3) { err = "gcarignite X Z R [plain]"; return true; }
        CityVehicles& cv = app->vehicles;
        const float x = fa(a, 0), z = fa(a, 1), r = fa(a, 2);
        std::vector<uint32_t> cs;
        for (uint32_t i = 0; i < cv.count(); ++i) {
            const Vehicle& c = cv.vehicle(i);
            if (c.removed || !c.inWindow || c.active || c.drained || c.state == VehState::Burning || c.state == VehState::Wrecked || !cv.model(c.variant).dynamic) continue;
            float cx, cz, hx, hz, yaw; cv.groundBox(i, cx, cz, hx, hz, yaw);
            if (std::hypot(cx - x, cz - z) <= r && hx > 1.5f) cs.push_back(i);
        }
        if (cs.empty()) { std::printf("  gcarignite: no parked car left there\n"); return true; }
        const uint32_t i = cs[(size_t)(rand01() * (float)cs.size()) % cs.size()];
        Vehicle& c = cv.vehicle(i);
        c.state = VehState::Burning; c.fuse = 0.3f;
        const bool plain = a.size() > 3 && a[3] == "plain";
        c.giantFire = plain ? 0 : 1;
        std::printf("  gcarignite: car %u at %.1f %.1f%s\n", i, c.p[0], c.p[2], plain ? " (plain)" : " (giant-caused)");
        return true;
    }
    if (L.verb == "gcarhit") {   // TEST HOOK: gcarhit ID X Z R: giantHitCars (G3's attack / fall path) by giant ID
        if (a.size() < 4) { err = "gcarhit ID X Z R"; return true; }
        const GiantEntity* g = w.giants().get((uint32_t)std::atoi(a[0].c_str()));
        AppState* app = w.app();
        if (!g || !app) { err = "gcarhit: no such giant"; return true; }
        const float x = fa(a, 1), z = fa(a, 2), r = fa(a, 3);
        int n = 0;
        CityVehicles& cv = app->vehicles;
        for (uint32_t i = 0; i < cv.count(); ++i) {
            const Vehicle& c = cv.vehicle(i);
            if (c.removed || !c.inWindow || !cv.model(c.variant).dynamic) continue;
            float cx, cz, hx, hz, yaw; cv.groundBox(i, cx, cz, hx, hz, yaw);
            if (boxDist(x, z, cx, cz, hx, hz, yaw) > r) continue;
            giantHitCar(w.context(), w.giants(), *g, i, {cx - x, 0.f, cz - z}, 20.f);
            ++n;
        }
        std::printf("  gcarhit: %d cars\n", n);
        return true;
    }
    if (L.verb == "gcarlog") { g_s.verbose = !a.empty() && a[0] == "on"; return true; }
    if (L.verb == "gzprobe") { g_s.probe = !a.empty() && a[0] == "on"; return true; }
    if (L.verb == "gworldlog") {
        const Stats& s = g_s.st;
        std::printf("  giants world: discs %u pushes %llu | cars contacts %llu kicks %llu (+%llu dominoes) rolls %llu explosions %llu disp1 n %llu min %.2f mean %.2f in-building %llu nan %llu | zombies inside max %d (probe ticks %llu) nan %llu\n",
                    s.caps, (unsigned long long)s.pushes, (unsigned long long)s.contacts, (unsigned long long)s.kicks, (unsigned long long)s.dominoes, (unsigned long long)s.rolls,
                    (unsigned long long)s.explosions, (unsigned long long)s.disp1N, s.disp1N ? s.disp1Min : 0.f, s.disp1N ? s.disp1Sum / (double)s.disp1N : 0.0,
                    (unsigned long long)s.inBuilding, (unsigned long long)s.carNan, s.insideMax, (unsigned long long)s.probeTicks, (unsigned long long)s.zNan);
        return true;
    }
    return false;
}

bool giantsWorldMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const Stats& s = g_s.st;
    if (m == "gcar_contacts") { out = (double)s.contacts; return true; }
    if (m == "gcar_kicks") { out = (double)s.kicks; return true; }
    if (m.rfind("gfire_", 0) == 0) {
        AppState* app = w.app();
        if (!app) { err = "no app"; return true; }
        const VehicleStats& v = app->vehicles.stats();
        if (m == "gfire_blasts") out = v.giantBlasts;
        else if (m == "gfire_rolls") out = v.giantRolls;
        else if (m == "gfire_chained") out = v.giantChained;
        else if (m == "gfire_rate") out = v.giantRolls ? (double)v.giantChained / (double)v.giantRolls : -1.0;
        else if (m == "gfire_chain_max") out = v.giantChainMaxSeen;
        else if (m == "gfire_normal_chained") out = v.normalChained;
        else if (m == "gfire_explosions") out = v.explosions;
        else { err = "unknown " + m; }
        return true;
    }
    if (m == "gcar_settled") { out = (double)s.settled; return true; }
    if (m == "gcar_bad_tilt") { out = (double)s.badTilt; return true; }
    if (m == "gcar_roof") { out = (double)s.roofDown; return true; }
    if (m == "gcar_tilt_max") { out = s.tiltMax; return true; }
    if (m == "gcar_overlap_max") { out = s.overlapMax; return true; }
    if (m == "gcar_overlap_parked_max") { out = s.overlapParkedMax; return true; }
    if (m == "gcar_overlap_ticks") { out = (double)s.overlapTicks; return true; }
    if (m == "gcar_righted") { out = (double)s.righted; return true; }
    if (m == "gtrees_knocked") { out = (double)s.trees; return true; }
    if (m == "gprops_inside") { out = (double)s.propsInside; return true; }
    if (m == "gprops_knocked") { out = (double)s.props; return true; }
    if (m == "gcar_dominoes") { out = (double)s.dominoes; return true; }
    if (m == "gcar_rolls") { out = (double)s.rolls; return true; }
    if (m == "gcar_explosions") { out = (double)s.explosions; return true; }
    if (m == "gcar_disp1_frac2") {   // TIER: share of that tier's first kicks that moved the car >= 2 m within 1 s
        const int t = k < a.size() ? parseTier(a[k]) : -1;
        if (t < 0) { err = m + " hulk|behemoth|colossus"; return true; }
        ++k;
        out = s.tN[t] ? (double)s.t2[t] / (double)s.tN[t] : -1.0;
        return true;
    }
    if (m == "gcar_disp1_min" || m == "gcar_disp1_mean" || m == "gcar_disp1_n") {   // [TIER]: one tier's first kicks only
        const int t = k < a.size() ? parseTier(a[k]) : -1;
        if (t >= 0) ++k;
        const uint64_t n = t >= 0 ? s.tN[t] : s.disp1N;
        const double sum = t >= 0 ? s.tSum[t] : s.disp1Sum;
        const float mn = t >= 0 ? s.tMin[t] : s.disp1Min;
        out = m == "gcar_disp1_n" ? (double)n : !n ? -1.0 : m == "gcar_disp1_min" ? (double)mn : sum / (double)n;
        return true;
    }
    if (m == "gcar_in_building") { out = (double)s.inBuilding; return true; }
    if (m == "gcar_nan") { out = (double)s.carNan; return true; }
    if (m == "gcar_roll_rate" || m == "gcar_rolls_synth") {
        const int t = k < a.size() ? parseTier(a[k]) : -1;
        if (t < 0) { err = m + " hulk|behemoth|colossus"; return true; }
        ++k;
        out = m == "gcar_rolls_synth" ? (double)s.synthRolls[t] : s.synthRolls[t] ? (double)s.synthExpl[t] / (double)s.synthRolls[t] : -1.0;
        return true;
    }
    if (m == "gz_inside") {
        std::vector<GpuAgent> ag;
        GiantSystem* gs = systemOf(w);
        if (!gs || !scanAgents(w.app(), ag)) { err = "gz_inside: no giants / GPU scan"; return true; }
        out = insideCount(*gs, ag, nullptr);
        return true;
    }
    if (m == "gz_inside_max") { out = s.insideMax; return true; }
    if (m == "gz_pen_max") { out = s.penMax; return true; }
    if (m == "gz_probe_ticks") { out = (double)s.probeTicks; return true; }
    if (m == "gz_nan") { out = (double)s.zNan; return true; }
    if (m == "gz_discs") { out = s.caps; return true; }
    if (m == "gz_pushes") { out = (double)s.pushes; return true; }
    if (m == "gz_displaced" || m == "gz_still") {
        float D = 1.f;
        if (k < a.size() && (std::isdigit((unsigned char)a[k][0]) || a[k][0] == '.')) D = fa(a, k++);
        std::vector<GpuAgent> ag;
        if (g_s.snap.empty() || !scanAgents(w.app(), ag)) { err = m + ": gzsnap first"; return true; }
        // agents are re-sorted every step (no stable index): a snapshot agent counts as moved when no living agent is
        // within D / 2 of its snapshot spot now (gz_displaced: inside the swept corridor; gz_still: outside, baseline)
        out = 0;
        std::vector<V3> cur;
        for (const GpuAgent& x : ag) if (living(x)) cur.push_back({x.pos.x, x.pos.y, x.pos.z});
        for (const V3& p : g_s.snap) {
            if (p.x > 1e8f) continue;
            bool inCorr = false;
            for (size_t i = 0; i < g_s.swept.size() && !inCorr; ++i) {
                const float r = g_s.sweptR[i] + 1.f;
                inCorr = (p.x - g_s.swept[i].x) * (p.x - g_s.swept[i].x) + (p.z - g_s.swept[i].z) * (p.z - g_s.swept[i].z) < r * r;
            }
            if (inCorr != (m == "gz_displaced")) continue;
            bool there = false;
            for (const V3& q : cur) if ((p.x - q.x) * (p.x - q.x) + (p.z - q.z) * (p.z - q.z) < D * D * 0.25f) { there = true; break; }
            if (!there) out += 1;
        }
        return true;
    }
    return false;
}

namespace {
GiantSystem* systemOf(GameWorld& w) { return &w.giants(); }
} // namespace

// [G3 -> G2] giant attack / fall / core-burst hits on a car (GiantsCombat.cpp areaDamage): the kick + the contact roll above.
void giantHitCar(GameContext& ctx, GiantSystem& gs, const GiantEntity& g, uint32_t i, V3 dir, float speed) {
    if (!g_cfgLoaded) loadCfg();
    if (!gs.app) return;
    CityVehicles& cv = gs.app->vehicles;
    if (i >= cv.count()) return;
    const Vehicle& c = cv.vehicle(i);
    if (c.removed || !cv.model(c.variant).dynamic) return;
    const int ti = tierIx(g.tier);
    const double now = ctx.time;
    Contact& ct = g_s.contacts[((uint64_t)g.id << 32) | i];
    const bool fresh = now - ct.lastTouch > g_cfg.contactEnd;
    ct.lastTouch = now;
    ct.lastKick = now;
    float dx = dir.x, dz = dir.z;
    const float l = std::hypot(dx, dz);
    if (l < 1e-3f) { dx = std::sin(g.yaw); dz = std::cos(g.yaw); } else { dx /= l; dz /= l; }
    const float dmg = std::clamp(std::min(g_cfg.kickDamage, c.health - 1.f), 0.f, g_cfg.kickDamage);
    float cx, cz, hx, hz, yaw;
    cv.groundBox(i, cx, cz, hx, hz, yaw);
    if (cv.ram(i, dx, dz, std::clamp(speed, 1.f, g_cfg.kickSpeed[ti]), dmg)) {
        Vehicle& cm = cv.vehicle(i);
        cm.w[0] = 0.f; cm.w[2] = 0.f;   // a flat spin: no tumble onto its end (giantsWorldTick keeps it wheels-down)
        cm.v[1] += g_cfg.kickHop[ti];
        ++g_s.st.kicks;
        const float street = cv.groundAt(cx, cz);
        g_s.kicks.push_back({i, now, cx, cz, street, true, ti});   // settle checks (tilt, building), not the walk-kick stats
        GiantFxEvent ev; ev.kind = GiantFxKind::Hit; ev.tier = g.tier; ev.giant = g.id; ev.pos = {cx, street + 0.6f, cz}; ev.dir = {dx, 0.3f, dz}; ev.scale = speed;
        gs.fx().events.push_back(ev);
    }
    if (fresh) {   // one explosion roll per car per contact (Behemoth / Colossus 15 %, Hulk never)
        ++g_s.st.contacts;
        if (g_cfg.explodeChance[ti] > 0.f) {
            ++g_s.st.rolls;
            Vehicle& cm = cv.vehicle(i);
            if (rollExplosion(g.tier) && !cm.drained && cm.state != VehState::Burning && cm.state != VehState::Wrecked) {
                cm.state = VehState::Burning;
                cm.fuse = g_cfg.explodeFuse;
                cm.giantFire = 1;   // giant-caused: its blast ignites neighbours at chainChance, at most chainMax (CityVehicles)
                ++g_s.st.explosions;
            }
        }
    }
}

} // namespace ttz::game
