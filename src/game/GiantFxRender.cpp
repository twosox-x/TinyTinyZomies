// [GIANT FX] Giant zombie FX, render side (session D): GiantFx::drawQueue (filled by GiantFx::tick from B's events)
// -> voxel effects in the game's own style, drawn through MilitaryRenderer (CPU voxel instances like fxKnock / the
// flame embers, our giant FX materials: MilitaryRenderer::buildGiantFx), the engine's blast volume for the core burst
// (Renderer::addBlast: fireball / smoke / dust + flash light), green point lights (a Renderer extension's lights
// callback, first in the fire-light budget) and the App's screen shake (AppState::trauma, windowed only like the
// explosions). Radiation pools are drawn from GiantFx::pools() every frame; drip puddles live here (visual only).
//
// Effects by tier (Hulk 1 / Behemoth 2 / Colossus 3; S = body scale 6.1 / 12.2 / 24.4 m, docs/GIANTS_APPROVED.md 5):
//   Footfall  dust puff (12 / 18 / 26 voxels, r 0.6 / 1.1 / 2.2 m); shake 0 / 0.2 / 0.35 trauma
//   Stomp     ground dust ring (64 / 96 / 140 voxels running out to the splash radius 3 / 5 / 9 m) + a flat dust shock
//             ring + rubble chunks + a dark ground crack decal (crater + jagged cracks, 20 s) + shake 0.4 / 0.6 / 0.85;
//             Colossus: a green radiation pulse ring to 1.3 x splash + green flash
//   Drip      a glowing droplet falls from the sac to the ground -> a glowing puddle (7-11 s, voxel dissolve)
//   SacBurst  green ichor spray (40 voxels, landing as glowing specks) + green flash light + green ring (2 / 3.5 / 5.5 m)
//             + the radiation pool (GiantFx pools: grows in, glows, dissolves over its last third; a green pool light)
//   Roar      a small breath puff from the head
//   Hit       raw flesh / blood / ichor / bone chunks thrown along the round, scaled by its damage
//   DeathFall a heavy dust burst along the body + shake 0.45 / 0.7 / 0.95; Behemoth / Colossus: dust crush ring (5.5 /
//             9.8 m), ground crack, rubble
//   CoreBurst the engine blast volume (scale 2) + 220 green / white-hot voxels + hot ring (12 m) + green ring + big green
//             flash + the large radiation pool + shake 1
#include "game/Giants.h"

#include "app/App.h"
#include "lab/MilitaryRenderer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ttz::game {

namespace {
using MR = MilitaryRenderer;

struct Part {          // one voxel
    V3 p, v;
    float size = 0.1f, sy = 1.f;   // edge (m), y stretch
    float age = 0.f, life = 1.f;
    float ground = 0.f;            // the effect's ground height
    float drag = 0.f, grav = 9.8f, grow = 0.f;
    float spin = 0.f;              // tumbling chunks (rad/s); 0: axis aligned like the fx volume voxels
    V3 axis{0, 1, 0};
    int model = -1;
    bool minPx = false;            // gore: kept >= ~2 px on screen (like the muzzle flashes' minimum size), so a hit reads at RTS distance
    uint8_t kind = 0;              // 0 dust / drift, 1 ballistic (lands), 2 flat speck on the ground, 3 drip droplet
    int land = -1;                 // ballistic: GFX model it leaves on the ground (-1 bounce and settle)
    float landSize = 0.f, landLife = 0.f;
};
struct Flat {          // a flat ground model (crack decal, ring, puddle): radius r0 -> r1 over t1 s, dissolves from fade
    int model = -1, n = 20;
    V3 p;
    float r0 = 1.f, r1 = 1.f, t1 = 0.f, age = 0.f, life = 1.f, fade = 0.7f, thick = 0.03f, yaw = 0.f;
};
struct Flash { V3 p; float r, g, b, radius, intensity, age, life; };

struct State {
    std::vector<Part> parts;
    std::vector<Flat> flats;
    std::vector<Flash> flashes;
    std::vector<PointLight> lights;   // this frame's green lights (Renderer extension callback)
    uint32_t rng = 0x2468ACEu;
    Renderer* renderer = nullptr;
    int ext = -1;
};
State g;

constexpr size_t kMaxParts = 3200, kMaxFlats = 96, kMaxLightsOwn = 4;
constexpr float kS[3] = {6.1f, 12.2f, 24.4f};              // body scale S = height / 0.86
constexpr float kSplash[3] = {3.f, 5.f, 9.f};              // attack splash radius (approved spec, open)
constexpr float kSacR[3] = {2.f, 3.5f, 5.5f};              // sac-burst ring radius
constexpr float kCrushR[3] = {0.f, 5.5f, 9.8f};            // fall crush radius (Behemoth 0.45 S, Colossus 0.4 S)

float rnd() { g.rng ^= g.rng << 13; g.rng ^= g.rng >> 17; g.rng ^= g.rng << 5; return (float)(g.rng & 0xFFFFFF) / 16777216.f; }
float rr(float a, float b) { return a + (b - a) * rnd(); }
float smooth(float u) { u = std::clamp(u, 0.f, 1.f); return u * u * (3.f - 2.f * u); }
int ti(GiantTier t) { return std::clamp((int)t, 1, 3) - 1; }
float quant(float s) { return std::max(0.05f, std::round(s / 0.05f) * 0.05f); }   // voxel edges in 5 cm steps

void yawQ(float yaw, float q[4]) { q[0] = 0.f; q[1] = std::sin(0.5f * yaw); q[2] = 0.f; q[3] = std::cos(0.5f * yaw); }

void push(const Part& p) { if (g.parts.size() < kMaxParts && p.model >= 0) g.parts.push_back(p); }
void pushFlat(const Flat& f) {
    if (f.model < 0) return;
    if (g.flats.size() >= kMaxFlats) g.flats.erase(g.flats.begin());
    g.flats.push_back(f);
}
void flash(V3 p, float r, float gg, float b, float radius, float intensity, float life) {
    if (g.flashes.size() >= 16) g.flashes.erase(g.flashes.begin());
    g.flashes.push_back({p, r, gg, b, radius, intensity, 0.f, life});
}
void shake(AppState& app, float amount, bool add) {
    if (!app.window) return;   // like the explosions: no shake in headless captures
    app.trauma = std::min(1.f, add ? app.trauma + amount : std::max(app.trauma, amount));
}

int dustModel(const MR& mil) { const float u = rnd(); return mil.giantFxModel(u < 0.45f ? MR::GFX_DUST0 : u < 0.75f ? MR::GFX_DUST1 : MR::GFX_DUST2); }

// dust: n voxels from a disc of radius r0 around c, thrown out at `speed` (+ up), drag, a light gravity, growing a little
void dust(const MR& mil, V3 c, float ground, float r0, int n, float speed, float up, float s0, float s1, float life, float flatten = 1.f) {
    for (int i = 0; i < n; ++i) {
        const float a = rr(0.f, 6.2832f), d = std::sqrt(rnd()) * r0, v = speed * rr(0.6f, 1.4f);
        Part p;
        p.size = quant(rr(s0, s1));
        p.p = {c.x + std::cos(a) * d, ground + 0.5f * p.size + rr(0.f, 0.3f) * s1, c.z + std::sin(a) * d};
        p.v = {std::cos(a) * v, up * rr(0.3f, 1.2f) * flatten, std::sin(a) * v};
        p.ground = ground;
        p.drag = 2.2f; p.grav = 1.2f; p.grow = rr(0.4f, 0.9f);
        p.life = life * rr(0.7f, 1.3f);
        p.model = dustModel(mil);
        push(p);
    }
}

// ballistic voxels (ichor / chunks / rubble): from c, a cone around dir (or all around when dir is zero)
void spray(V3 c, float ground, int n, V3 dir, float spread, float v0, float v1, float up, float s0, float s1, float life,
           const int* models, const float* weights, int nm, int land, float landScale, float landLife, float spin, bool minPx = false) {
    for (int i = 0; i < n; ++i) {
        Part p;
        float w = rnd(), acc = 0.f;
        int m = models[nm - 1];
        for (int k = 0; k < nm; ++k) { acc += weights[k]; if (w < acc) { m = models[k]; break; } }
        p.model = m;
        const float a = rr(0.f, 6.2832f), e = rr(-0.2f, 0.9f), v = rr(v0, v1);
        V3 rnd3{std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e)};
        V3 d = dir.x * dir.x + dir.z * dir.z > 1e-4f ? normalize(dir + rnd3 * spread) : rnd3;
        p.v = d * v + V3{0.f, up, 0.f};
        p.p = c;
        p.size = quant(rr(s0, s1));
        p.ground = ground;
        p.life = life * rr(0.8f, 1.2f);
        p.kind = 1;
        p.land = land;
        p.landSize = p.size * landScale;
        p.landLife = landLife * rr(0.7f, 1.3f);
        p.spin = spin * rr(0.5f, 1.5f);
        p.minPx = minPx;
        p.axis = normalize(V3{rr(-1.f, 1.f), rr(-1.f, 1.f), rr(-1.f, 1.f)} + V3{0.01f, 0.f, 0.f});
        push(p);
    }
}

void ring(const MR& mil, int which, V3 c, float ground, float r1, float t1, float life, float y) {
    Flat f;
    f.model = mil.giantFxModel(which);
    f.n = 32;
    f.p = {c.x, ground + y, c.z};
    f.r0 = 0.15f * r1; f.r1 = r1; f.t1 = t1; f.life = life; f.fade = 0.3f; f.thick = 0.05f;
    f.yaw = rr(0.f, 6.2832f);
    pushFlat(f);
}
void crack(const MR& mil, V3 c, float ground, float r, float life) {
    Flat f;
    f.model = mil.giantFxModel(MR::GFX_CRACK0 + (int)(rnd() * 2.999f));
    f.n = 49;
    f.p = {c.x, ground + 0.02f, c.z};
    f.r0 = f.r1 = r; f.life = life; f.fade = 0.75f; f.thick = 0.025f;
    f.yaw = rr(0.f, 6.2832f);
    pushFlat(f);
}

float groundAt(const MR& mil, float x, float z, float fallback) {
    if (!mil.groundHeight) return fallback;
    const float h = mil.groundHeight(x, z);
    return h < 90.f ? h : fallback;
}

void spawn(MR& mil, AppState& app, const GiantFxEvent& e) {
    const int t = ti(e.tier);
    const float S = kS[t], tier = (float)(t + 1);
    const V3 c = e.pos;
    const int GH = mil.giantFxModel(MR::GFX_GLOW_HOT), GL = mil.giantFxModel(MR::GFX_GLOW), GD = mil.giantFxModel(MR::GFX_GLOW_DIM);
    const int CO = mil.giantFxModel(MR::GFX_CORE), RB = mil.giantFxModel(MR::GFX_RUBBLE), CR = mil.giantFxModel(MR::GFX_CRACK);
    switch (e.kind) {
    case GiantFxKind::Footfall: {
        const float gy = c.y;
        dust(mil, c, gy, 0.09f * S, 8 + 6 * (t + 1) - (t == 2 ? 0 : 2), 0.09f * S * 1.4f, 0.12f * S * 0.6f, 0.1f + 0.07f * tier, 0.18f + 0.12f * tier, 1.1f + 0.3f * tier);
        shake(app, t == 0 ? 0.f : t == 1 ? 0.2f : 0.35f, false);
        break;
    }
    case GiantFxKind::Stomp: {
        const float gy = c.y, R = kSplash[t];
        const int n = 64 + 38 * t;
        for (int i = 0; i < n; ++i) {   // the dust ring: voxels running out along the ground to ~R
            const float a = 6.2832f * ((float)i + rr(-0.4f, 0.4f)) / (float)n, v = R * 2.4f * rr(0.8f, 1.2f);
            Part p;
            p.size = quant(rr(0.12f, 0.22f) + 0.09f * tier);
            const float r0 = 0.3f * R * rnd();
            p.p = {c.x + std::cos(a) * r0, gy + 0.5f * p.size, c.z + std::sin(a) * r0};
            p.v = {std::cos(a) * v, rr(0.2f, 0.8f) * std::sqrt(tier), std::sin(a) * v};   // low: it runs along the ground
            p.ground = gy; p.drag = 2.0f; p.grav = 0.6f; p.grow = rr(0.5f, 1.0f);
            p.life = (1.3f + 0.4f * tier) * rr(0.8f, 1.2f);
            p.model = dustModel(mil);
            push(p);
        }
        dust(mil, c, gy, 0.35f * R, 10 + 8 * t, 0.5f * R, 1.6f + 1.2f * tier, 0.18f + 0.1f * tier, 0.3f + 0.15f * tier, 1.6f + 0.4f * tier);   // the burst at the centre
        const int rub[2] = {RB, CR};
        const float rw[2] = {0.7f, 0.3f};
        spray({c.x, gy + 0.2f, c.z}, gy, 6 + 5 * t, {}, 0.f, 2.f + tier, 4.f + 2.f * tier, 2.5f + tier, 0.08f + 0.05f * tier, 0.16f + 0.08f * tier, 3.f, rub, rw, 2, -1, 0.f, 0.f, 9.f);
        ring(mil, MR::GFX_RING_DUST, c, gy, R, 0.45f + 0.1f * tier, 0.9f + 0.15f * tier, 0.06f);
        crack(mil, c, gy, 0.8f * R, 20.f);
        if (t == 2) {   // Colossus: the radiation pulse ring + green flash
            ring(mil, MR::GFX_RING_GREEN, c, gy, 1.3f * R, 0.8f, 1.4f, 0.09f);
            ring(mil, MR::GFX_RING_HOT, c, gy, 0.9f * R, 0.5f, 0.9f, 0.1f);
            flash({c.x, gy + 2.f, c.z}, 0.55f, 1.f, 0.2f, 14.f, 6.f, 0.6f);
        }
        shake(app, t == 0 ? 0.4f : t == 1 ? 0.6f : 0.85f, true);
        break;
    }
    case GiantFxKind::Drip: {
        Part p;
        p.kind = 3;
        p.model = rnd() < 0.3f ? GH : GL;
        p.size = quant(std::max(0.1f, 0.013f * S) * rr(0.8f, 1.2f));
        p.sy = 1.6f;
        p.p = c;
        p.v = {rr(-0.2f, 0.2f), -0.3f, rr(-0.2f, 0.2f)};
        p.ground = groundAt(mil, c.x, c.z, c.y - 0.55f * 5.25f * tier);
        p.life = 8.f;
        p.landSize = p.size * rr(3.5f, 5.5f);
        p.landLife = rr(7.f, 11.f);
        push(p);
        break;
    }
    case GiantFxKind::SacBurst: {
        const float gy = groundAt(mil, c.x, c.z, c.y - 3.f), sz = std::clamp(0.016f * S, 0.1f, 0.25f);
        const int m[3] = {GH, GL, GD};
        const float w[3] = {0.45f, 0.4f, 0.15f};
        spray(c, gy, 40, {}, 0.f, 1.5f + 0.05f * S, 4.5f + 0.05f * S, 1.5f, 0.8f * sz, 1.3f * sz, 3.f, m, w, 3, GD, 1.4f, 12.f, 0.f);
        ring(mil, MR::GFX_RING_GREEN, c, gy, kSacR[t], 0.5f, 0.8f, 0.08f);
        flash(c, 0.55f, 1.f, 0.2f, 6.f + 3.f * tier, 6.f + 2.f * tier, 0.35f);
        shake(app, 0.08f * tier, true);
        break;
    }
    case GiantFxKind::Roar: {   // a small breath puff in front of the head
        const V3 d = e.dir.x * e.dir.x + e.dir.z * e.dir.z > 1e-4f ? normalize(e.dir) : V3{0, 0, 1};
        for (int i = 0; i < 10 + 5 * t; ++i) {
            Part p;
            p.size = quant(rr(0.1f, 0.2f) * tier);
            p.p = c + d * (0.06f * S);
            p.v = d * rr(2.f, 4.f) * std::sqrt(tier) + V3{rr(-0.6f, 0.6f), rr(-0.3f, 0.5f), rr(-0.6f, 0.6f)};
            p.ground = c.y - 30.f; p.drag = 2.5f; p.grav = -0.3f; p.grow = 1.2f;
            p.life = rr(0.5f, 0.9f);
            p.model = mil.giantFxModel(MR::GFX_DUST2);
            push(p);
        }
        break;
    }
    case GiantFxKind::Hit: {
        const float gy = groundAt(mil, c.x, c.z, c.y - 3.f);
        const int n = std::clamp((int)std::lround(2.f + 1.2f * std::sqrt(std::max(e.scale, 0.f))), 2, 16);
        const int m[4] = {mil.giantFxModel(MR::GFX_FLESH), mil.giantFxModel(MR::GFX_BLOOD), GL, mil.giantFxModel(MR::GFX_BONE)};
        const float w[4] = {0.42f, 0.3f, 0.18f, 0.1f};
        const float k = 1.3f + 0.35f * (tier - 1.f);
        spray(c, gy, n, e.dir, 0.55f, 2.f, 5.f, 1.5f, 0.07f * k, 0.15f * k, 2.2f, m, w, 4, mil.giantFxModel(MR::GFX_BLOOD), 1.6f, 6.f, 12.f, true);
        const int sp[2] = {mil.giantFxModel(MR::GFX_BLOOD), GL};
        const float sw[2] = {0.7f, 0.3f};
        spray(c, gy, n, e.dir, 0.8f, 3.f, 6.f, 0.5f, 0.05f, 0.05f, 0.35f, sp, sw, 2, -1, 0.f, 0.f, 0.f);   // a quick puff of specks
        break;
    }
    case GiantFxKind::DeathFall: {
        const float gy = c.y;
        V3 d = e.dir.x * e.dir.x + e.dir.z * e.dir.z > 1e-4f ? normalize(V3{e.dir.x, 0.f, e.dir.z}) : V3{0, 0, 1};
        const V3 side{d.z, 0.f, -d.x};
        const float L = t == 0 ? 4.5f : t == 1 ? 9.f : 16.f, W = 0.35f * L;
        const int n = 60 + 50 * t;
        for (int i = 0; i < n; ++i) {   // dust squeezed out from under the body, along its length
            const float u = rr(-0.5f, 0.5f), s = rnd() < 0.5f ? -1.f : 1.f;
            Part p;
            p.size = quant(rr(0.16f, 0.3f) + 0.1f * tier);
            p.p = c + d * (u * L) + side * (s * rr(0.2f, 0.5f) * W);
            p.p.y = gy + 0.5f * p.size;
            p.v = side * (s * rr(2.f, 5.f) * std::sqrt(tier)) + d * (u * rr(1.f, 3.f)) + V3{0.f, rr(0.5f, 2.5f) * std::sqrt(tier), 0.f};
            p.ground = gy; p.drag = 1.8f; p.grav = 0.8f; p.grow = rr(0.6f, 1.2f);
            p.life = (1.8f + 0.5f * tier) * rr(0.7f, 1.3f);
            p.model = dustModel(mil);
            push(p);
        }
        if (t >= 1) {
            ring(mil, MR::GFX_RING_DUST, c, gy, kCrushR[t], 0.6f, 1.2f, 0.06f);
            crack(mil, c, gy, 0.7f * kCrushR[t], 22.f);
            const int rub[2] = {RB, CR};
            const float rw[2] = {0.7f, 0.3f};
            spray({c.x, gy + 0.3f, c.z}, gy, 8 + 6 * t, {}, 0.f, 3.f, 6.f, 3.f, 0.12f, 0.3f, 3.f, rub, rw, 2, -1, 0.f, 0.f, 8.f);
        }
        shake(app, t == 0 ? 0.45f : t == 1 ? 0.7f : 0.95f, true);
        break;
    }
    case GiantFxKind::CoreBurst: {
        const float gy = groundAt(mil, c.x, c.z, c.y - 6.f);
        app.renderer.addBlast(c.x, std::max(gy + 0.4f, c.y - 2.f), c.z, 2.0f);   // the engine fireball / smoke / dust volume + its lights
        const int m[4] = {CO, GH, GL, GD};
        const float w[4] = {0.2f, 0.35f, 0.3f, 0.15f};
        spray(c, gy, 220, {}, 0.f, 6.f, 20.f, 3.f, 0.12f, 0.35f, 4.f, m, w, 4, GD, 1.2f, 14.f, 0.f);
        ring(mil, MR::GFX_RING_HOT, c, gy, 7.f, 0.6f, 0.9f, 0.1f);
        ring(mil, MR::GFX_RING_GREEN, c, gy, 16.f, 1.3f, 2.f, 0.08f);
        crack(mil, c, gy, 7.f, 24.f);
        flash(c, 0.6f, 1.f, 0.35f, 28.f, 8.f, 0.7f);
        flash({c.x, gy + 1.f, c.z}, 0.9f, 1.f, 0.7f, 10.f, 6.f, 0.3f);
        shake(app, 1.f, true);
        break;
    }
    }
}

void lightsCallback(std::vector<PointLight>& out) {   // ours first: short flashes / pools are not crowded out by street fires
    out.insert(out.begin(), g.lights.begin(), g.lights.end());
    if (out.size() > (size_t)kMaxLights) out.resize((size_t)kMaxLights);
}
} // namespace

void giantFxClearRender() { g.parts.clear(); g.flats.clear(); g.flashes.clear(); g.lights.clear(); }   // `giantfx clear` (test hook)

void giantFxDraw(MilitaryRenderer& mil, GiantFx& fx, AppState& app, float frameDt) {
    if (g.renderer != &app.renderer) {   // green lights through the renderer's extension list (removed never: static state)
        g.renderer = &app.renderer;
        Renderer::Extension ext;
        ext.lights = lightsCallback;
        g.ext = app.renderer.addExtension(ext);
    }
    if (mil.giantFxModel(MR::GFX_DUST0) < 0) { fx.drawQueue.clear(); return; }   // palette full: no giant FX
    for (const GiantFxEvent& e : fx.drawQueue) spawn(mil, app, e);
    fx.drawQueue.clear();
    const float dt = std::clamp(frameDt, 0.f, 0.1f);

    // ---- voxels
    for (Part& p : g.parts) {
        p.age += dt;
        if (p.kind == 2) continue;
        if (p.kind == 0) {   // dust: drag, light gravity, rests on the ground
            p.v = p.v * std::exp(-p.drag * dt);
            p.v.y -= p.grav * dt;
            p.p = p.p + p.v * dt;
            if (p.p.y < p.ground + 0.5f * p.size) { p.p.y = p.ground + 0.5f * p.size; if (p.v.y < 0.f) p.v.y = 0.f; }
            continue;
        }
        p.v.y -= 9.8f * dt;
        p.p = p.p + p.v * dt;
        if (p.p.y - 0.5f * p.size * p.sy > p.ground || p.v.y > 0.f) continue;
        if (p.kind == 3) {   // a drip lands: a glowing puddle
            Flat f;
            f.model = mil.giantFxModel(rnd() < 0.5f ? MR::GFX_PUDDLE0 : MR::GFX_PUDDLE1);
            f.n = 8;
            f.p = {p.p.x, p.ground + 0.03f, p.p.z};
            f.r0 = 0.25f * p.landSize; f.r1 = 0.5f * p.landSize; f.t1 = 0.25f; f.life = p.landLife; f.fade = 0.55f; f.thick = 0.02f;
            f.yaw = rr(0.f, 6.2832f);
            pushFlat(f);
            p.life = 0.f;   // removed below
            continue;
        }
        if (p.land >= 0) {   // ichor / blood: a flat speck where it lands
            p.kind = 2; p.model = p.land; p.size = quant(p.landSize); p.sy = 0.025f / std::max(p.size, 0.01f);
            p.p.y = p.ground + 0.0125f + 0.01f * rnd(); p.age = 0.f; p.life = p.landLife; p.spin = 0.f; p.v = {};
            continue;
        }
        p.p.y = p.ground + 0.5f * p.size;   // chunks / rubble: bounce, then settle
        p.v = {p.v.x * 0.35f, -p.v.y * 0.25f, p.v.z * 0.35f};
        p.spin *= 0.5f;
        if (std::fabs(p.v.y) < 0.6f) { p.v = {}; p.kind = 2; p.spin = 0.f; }
    }
    g.parts.erase(std::remove_if(g.parts.begin(), g.parts.end(), [](const Part& p) { return p.age >= p.life; }), g.parts.end());
    const V3 eye = app.camera.eye();
    for (const Part& p : g.parts) {
        const float u = p.age / std::max(p.life, 1e-3f);
        float s = p.size * (1.f + p.grow * std::min(u * 2.f, 1.f));
        if (p.minPx) s = std::max(s, std::min(0.3f, 0.0014f * std::sqrt(dot(p.p - eye, p.p - eye))));
        if (u > 0.65f) s *= std::max(0.f, 1.f - (u - 0.65f) / 0.35f);   // shrink away (voxel steps)
        s = std::round(s / 0.05f) * 0.05f;
        if (s < 0.04f) continue;
        float q[4] = {0, 0, 0, 1};
        if (p.spin != 0.f) {
            const float a = 0.5f * p.spin * p.age, sn = std::sin(a);
            q[0] = p.axis.x * sn; q[1] = p.axis.y * sn; q[2] = p.axis.z * sn; q[3] = std::cos(a);
        }
        mil.addFxInstance(p.model, p.p, q, s, p.kind == 2 ? p.size * p.sy : s * p.sy);
    }

    // ---- flat ground models: cracks, rings, puddles
    for (Flat& f : g.flats) f.age += dt;
    g.flats.erase(std::remove_if(g.flats.begin(), g.flats.end(), [](const Flat& f) { return f.age >= f.life; }), g.flats.end());
    for (const Flat& f : g.flats) {
        const float r = f.t1 > 0.f ? f.r0 + (f.r1 - f.r0) * smooth(f.age / f.t1) : f.r1;
        const float u = f.age / f.life, d = u > f.fade ? (u - f.fade) / (1.f - f.fade) : 0.f;
        float q[4];
        yawQ(f.yaw, q);
        mil.addFxInstance(f.model, f.p, q, 2.f * r, f.thick * (float)f.n, d);
    }

    // ---- radiation pools (GiantFx gameplay pools): grow in, glow, dissolve over the last third
    g.lights.clear();
    for (size_t i = 0; i < fx.pools().size(); ++i) {
        const GiantFx::Pool& p = fx.pools()[i];
        const uint32_t h = (uint32_t)(std::fabs(p.pos.x) * 131.f) * 2654435761u ^ (uint32_t)(std::fabs(p.pos.z) * 71.f) * 40503u;
        const float u = p.age / std::max(p.life, 1e-3f), d = u > 0.66f ? (u - 0.66f) / 0.34f : 0.f;
        const float r = p.radius * (0.35f + 0.65f * smooth(p.age / 0.45f));
        float q[4];
        yawQ((float)(h % 628u) * 0.01f, q);
        mil.addFxInstance(mil.giantFxModel(MR::GFX_POOL0 + (int)(h % 3u)), {p.pos.x, p.pos.y + 0.035f, p.pos.z}, q, 2.f * r, 0.03f * 20.f, d);
        if (g.lights.size() < 2) {   // pool glow (night): a soft green light, flickering a little
            const float fl = 0.85f + 0.15f * std::sin(p.age * 5.3f + (float)(h % 97u));
            g.lights.push_back({p.pos.x, p.pos.y + 0.8f, p.pos.z, 2.f * p.radius + 2.f, 0.45f, 1.f, 0.15f, (1.2f + 0.25f * p.radius) * (1.f - d) * fl});
        }
    }
    // ---- green flashes (sac / core bursts, the Colossus pulse): sharp, fading out
    for (Flash& f : g.flashes) f.age += dt;
    g.flashes.erase(std::remove_if(g.flashes.begin(), g.flashes.end(), [](const Flash& f) { return f.age >= f.life; }), g.flashes.end());
    for (const Flash& f : g.flashes) {
        if (g.lights.size() >= kMaxLightsOwn) break;
        const float k = 1.f - f.age / f.life;
        g.lights.insert(g.lights.begin(), PointLight{f.p.x, f.p.y, f.p.z, f.radius, f.r, f.g, f.b, f.intensity * k * k});
    }
    if (g.lights.size() > kMaxLightsOwn) g.lights.resize(kMaxLightsOwn);
}

} // namespace ttz::game
