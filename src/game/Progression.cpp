// Owner R16 #10 / #15: progression director (night waves, noise heat map, night hostility) and siren cars.
// See Progression.h.
#include "game/Progression.h"

#include "app/App.h"
#include "game/GameContext.h"
#include "game/HordeBridge.h"
#include "game/Soldiers.h"

#include <algorithm>
#include <cmath>

namespace ttz::game {

namespace {
constexpr double kLn2 = 0.69314718055994530942;
int64_t cellKey(int cx, int cz) { return ((int64_t)cx << 32) ^ (int64_t)(uint32_t)cz; }
}

int Progression::hordeSizeFor(const ProgressionConfig& c, int nights) {
    const double s = (double)c.hordeBase * std::pow((double)c.growthPerNight, (double)std::max(nights, 0));
    return (int)std::min<double>(std::lround(s), (double)c.maxHordeSize);
}

int Progression::hordesFor(const ProgressionConfig& c, int nights) {
    return 1 + (int)std::floor((double)std::max(nights, 0) / std::max(c.nightsPerExtraHorde, 1.f));
}

float Progression::pressureRateFor(const ProgressionConfig& c, float soldiers) {
    if (!c.pressureEnabled || soldiers <= 0.f || c.pressureMaxPerMin <= 0.f) return 0.f;
    return c.pressureMaxPerMin * (1.f - std::exp(-soldiers * c.pressurePerSoldier / c.pressureMaxPerMin));
}

void Progression::pressure(AppState& app, GameContext& ctx, HordeBridge& horde, std::vector<Attractor>& attr) {
    st_.pressureRate = 0; st_.pressureGroups = 0;
    if (!enabled_ || !st_.started || !c_.pressureEnabled || !ctx.squads || !ctx.soldiers) return;
    const SoldierPool& P = *ctx.soldiers;
    const auto& squads = ctx.squads->squads;
    if (pressureAcc_.size() < squads.size()) pressureAcc_.resize(squads.size(), 0.f);
    const bool due = ctx.time - lastPressure_ >= c_.pressureInterval;
    const SimParams& S = app.sim.params();
    const float x0 = app.sim.originX(), z0 = app.sim.originZ(), W = S.gridW * S.cellSize, H = S.gridH * S.cellSize;
    int room = std::min((int)(S.agentCapacity * 0.85f), c_.pressureMaxLive) - (int)app.sim.stats().live;
    const float r2 = c_.pressureRadius * c_.pressureRadius;
    for (size_t si = 0; si < squads.size(); ++si) {
        const Squad& q = squads[si];
        if (q.deploying) continue;
        V3 c{};
        int mine = 0;
        for (const SoldierId& m : q.members)
            if (P.valid(m) && P.alive(m.index)) { c = c + P.pos[m.index]; ++mine; }
        if (!mine) continue;
        c = c * (1.f / (float)mine);
        if (!horde.simulated(c.x, c.z)) continue;
        int n = 0;   // soldiers of every squad around this one's centre (the group)
        for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i)
            if (P.used[i] && P.alive(i) && (P.pos[i].x - c.x) * (P.pos[i].x - c.x) + (P.pos[i].z - c.z) * (P.pos[i].z - c.z) <= r2) ++n;
        n = std::max(n, mine);
        const float share = (float)mine / (float)n;   // the group's rate, split over its squads by their share
        const float rate = pressureRateFor(c_, (float)n) * share;
        st_.pressureRate += rate;
        ++st_.pressureGroups;
        pressureAcc_[si] += rate / 60.f * (float)ctx.dt;
        const float reach = std::min(c_.pressureAttractMax, c_.pressureAttractBase + c_.pressureAttractPerSoldier * (float)n);
        attr.push_back({c, 1.f, 3.f, reach});   // the group is a beacon: zombies within reach come
        const int want = (int)pressureAcc_[si];
        if (!due || want < 1 || room < want) continue;
        rng_ = rng_ * 1664525u + 1013904223u;
        const float a = (float)(rng_ >> 8) / 16777216.f * 6.2831853f;
        const float px = std::clamp(c.x + std::cos(a) * c_.pressureSpawnDistance, x0 + 8.f, x0 + W - 8.f);
        const float pz = std::clamp(c.z + std::sin(a) * c_.pressureSpawnDistance, z0 + 8.f, z0 + H - 8.f);
        const float hs = std::clamp(std::sqrt((float)want) * 1.2f, 4.f, 20.f);
        app.sim.requestSpawn(Rect{px - hs, pz - hs, px + hs, pz + hs}, (uint32_t)want);
        pressureAcc_[si] -= (float)want;
        room -= want;
        st_.pressureSpawned += (uint64_t)want;
    }
    if (due) lastPressure_ = ctx.time;
}

void Progression::reset(const ProgressionConfig& c, bool enabled) {
    c_ = c;
    st_ = {};
    enabled_ = enabled;
    prevNight_ = forceNight_ = baseCaptured_ = false;
    startTime_ = 0; lastMaterialize_ = -1e9; hotUpdated_ = -1e9; lastSirenSpawn_ = -1e9; sirenCheck_ = -1e9;
    spawnDist_ = c.spawnDistance;
    heat_.clear(); hordes_.clear(); pulls_.clear(); crowded_.clear();
    pressureAcc_.clear(); lastPressure_ = -1e9;
}

void Progression::addHeat(float x, float z, float amount, double time) {
    const float cs = std::max(c_.heatCell, 4.f);
    const int64_t k = cellKey((int)std::floor(x / cs), (int)std::floor(z / cs));
    auto it = heat_.find(k);
    const double hl = std::max(c_.heatHalfLife, 1.f);
    if (it == heat_.end()) { heat_[k] = {amount, time}; return; }
    it->second.v = (float)(it->second.v * std::exp(-kLn2 * (time - it->second.t) / hl)) + amount;
    it->second.t = time;
}

float Progression::heatAt(float x, float z, double time) const {
    const float cs = std::max(c_.heatCell, 4.f);
    auto it = heat_.find(cellKey((int)std::floor(x / cs), (int)std::floor(z / cs)));
    if (it == heat_.end()) return 0.f;
    return (float)(it->second.v * std::exp(-kLn2 * (time - it->second.t) / std::max(c_.heatHalfLife, 1.f)));
}

void Progression::updateHotSpot(double time) {
    const float cs = std::max(c_.heatCell, 4.f);
    const double hl = std::max(c_.heatHalfLife, 1.f);
    float best = 0;
    for (auto it = heat_.begin(); it != heat_.end();) {
        const float v = (float)(it->second.v * std::exp(-kLn2 * (time - it->second.t) / hl));
        if (v < 1e-3f) { it = heat_.erase(it); continue; }
        if (v > best) {
            best = v;
            const int cx = (int)(it->first >> 32), cz = (int)(int32_t)(uint32_t)(it->first & 0xFFFFFFFF);
            st_.hotX = (cx + 0.5f) * cs; st_.hotZ = (cz + 0.5f) * cs;
        }
        ++it;
    }
    st_.heatMax = best;
}

void Progression::startNight(AppState& app, double time) {
    (void)time;
    ++st_.nights;
    const int size = hordeSizeFor(c_, st_.nights), n = hordesFor(c_, st_.nights);
    if (st_.heatMax <= 0.f) { const V3 t = app.camera.target(); st_.hotX = t.x; st_.hotZ = t.z; }
    for (int h = 0; h < n; ++h) {
        rng_ = rng_ * 1664525u + 1013904223u;
        const float a = (float)(rng_ >> 8) / 16777216.f * 6.2831853f;
        RoamingHorde r;
        r.x = st_.hotX + std::cos(a) * spawnDist_;
        r.z = st_.hotZ + std::sin(a) * spawnDist_;
        r.count = size;
        hordes_.push_back(r);
        ++st_.hordesSpawned;
    }
}

void Progression::sirens(AppState& app, GameContext& ctx, HordeBridge& horde, std::vector<Attractor>& attr) {
    CityVehicles& V = app.vehicles;
    V.sirenFraction = c_.sirenFraction;
    V.sirenCars(sirenScratch_);
    st_.sirenCars = (uint32_t)sirenScratch_.size();
    const V3 cam = app.camera.target();
    uint32_t alive = 0, nAttr = 0;
    for (uint32_t i : crowded_) alive += V.isSiren(i) ? 1u : 0u;
    st_.sirenCrowds = alive;
    for (uint32_t i : sirenScratch_) {
        const Vehicle& v = V.vehicle(i);
        if (!enabled_ || !horde.simulated(v.p[0], v.p[2])) continue;   // exact-count test scenarios: no siren pull
        attr.push_back({{v.p[0], 0.f, v.p[2]}, 1.f, 4.f, c_.sirenAwareness});   // the siren keeps pulling while it runs
        ++nAttr;
        const float d = std::hypot(v.p[0] - cam.x, v.p[2] - cam.z);
        if (!enabled_ || crowded_.count(i) || d > c_.sirenRange || (int)alive >= c_.sirenMaxCrowds) continue;
        if (ctx.time - lastSirenSpawn_ < c_.sirenInterval) continue;
        const SimParams& P = app.sim.params();
        const int room = (int)(P.agentCapacity * 0.85f) - (int)app.sim.stats().live;
        const int n = std::min(c_.sirenCrowd, room);
        if (n < 50) continue;
        const float x0 = app.sim.originX(), z0 = app.sim.originZ(), W = P.gridW * P.cellSize, H = P.gridH * P.cellSize;
        const float hs = 28.f;   // 56 x 56 m around the car (blocked cells rejected by the spawn pass)
        Rect r{std::max(v.p[0] - hs, x0 + 2.f), std::max(v.p[2] - hs, z0 + 2.f), std::min(v.p[0] + hs, x0 + W - 2.f), std::min(v.p[2] + hs, z0 + H - 2.f)};
        app.sim.requestSpawn(r, (uint32_t)n);
        crowded_.insert(i);
        lastSirenSpawn_ = ctx.time;
        st_.sirenSpawned += (uint64_t)n;
        ++alive;
    }
    st_.sirenAttractors = nAttr;
}

void Progression::tick(AppState& app, GameContext& ctx, const TickEvents& ev, HordeBridge& horde, BalanceConfig& cfg) {
    const double t = ctx.time;
    if (!baseCaptured_) {
        baseSpeed_ = app.sim.params().baseSpeed;
        baseAwareness_ = cfg.threat.awarenessRadius;
        baseDamage_ = cfg.threat.damagePerSecond;
        baseCaptured_ = true;
    }
    if (!st_.started && !ev.shots.empty()) { st_.started = true; startTime_ = t; }
    for (const NoiseEvent& n : ev.noise) addHeat(n.pos.x, n.pos.z, n.intensity * std::max(n.duration, 0.5f), t);
    if (t - hotUpdated_ >= 1.0) { updateHotSpot(t); hotUpdated_ = t; }

    const float h = app.renderSettings.tod.hours;
    st_.night = h >= 18.f || h < 6.f;
    if (st_.started && enabled_ && ((st_.night && !prevNight_) || forceNight_)) startNight(app, t);
    forceNight_ = false;
    prevNight_ = st_.night;
    st_.day = st_.started ? st_.nights + 1 : 0;
    st_.hordeSize = hordeSizeFor(c_, st_.nights);
    st_.hordesPerNight = hordesFor(c_, st_.nights);
    st_.wavePopulation = (uint64_t)st_.hordeSize * (uint64_t)st_.hordesPerNight;

    // night hostility
    const bool hostile = enabled_ && st_.night;
    st_.speedMul = hostile ? c_.nightSpeedMul : 1.f;
    st_.awarenessMul = hostile ? c_.nightAwarenessMul : 1.f;
    st_.damageMul = hostile ? c_.nightDamageMul : 1.f;
    app.sim.params().baseSpeed = baseSpeed_ * st_.speedMul;
    horde.setAwarenessRadius(baseAwareness_ * st_.awarenessMul);
    cfg.threat.damagePerSecond = baseDamage_ * st_.damageMul;

    // off-screen hordes creep toward the hot spot; at the window they materialize (budgeted)
    const SimParams& P = app.sim.params();
    const float x0 = app.sim.originX(), z0 = app.sim.originZ(), W = P.gridW * P.cellSize, H = P.gridH * P.cellSize;
    const float sp = (st_.night ? c_.driftSpeedNight : c_.driftSpeedDay) * (float)ctx.dt;
    // readback lags a few frames: materialize at most every 2 s so the live count catches up between spawns
    int room = t - lastMaterialize_ < 2.0 ? 0 : std::min((int)(P.agentCapacity * 0.85f) - (int)app.sim.stats().live, c_.maxDirectorLive);
    uint64_t pending = 0;
    for (RoamingHorde& r : hordes_) {
        const float inset = 6.f;
        const bool inside = r.x > x0 + inset && r.z > z0 + inset && r.x < x0 + W - inset && r.z < z0 + H - inset;
        if (!inside) {
            const float dx = st_.hotX - r.x, dz = st_.hotZ - r.z, d = std::hypot(dx, dz);
            if (d > 1.f) { r.x += dx / d * std::min(sp, d); r.z += dz / d * std::min(sp, d); }
        } else if (enabled_ && room > 0 && r.count > 0) {
            const int n = std::min(r.count, room);
            const float hs = std::clamp(std::sqrt((float)n * 1.5f) * 0.5f, 8.f, 45.f);
            Rect q{std::max(r.x - hs, x0 + 2.f), std::max(r.z - hs, z0 + 2.f), std::min(r.x + hs, x0 + W - 2.f), std::min(r.z + hs, z0 + H - 2.f)};
            app.sim.requestSpawn(q, (uint32_t)n);
            r.count -= n; room -= n;
            st_.materialized += (uint64_t)n;
            lastMaterialize_ = t;
            if (!r.arrived) { r.arrived = true; ++st_.hordesArrived; }
            const float dist = std::hypot(st_.hotX - r.x, st_.hotZ - r.z);
            pulls_.push_back({{st_.hotX, 0.f, st_.hotZ}, std::max(c_.arrivePull, dist + 30.f), t + c_.arrivePullTime});
        }
        pending += (uint64_t)std::max(r.count, 0);
    }
    hordes_.erase(std::remove_if(hordes_.begin(), hordes_.end(), [](const RoamingHorde& r) { return r.count <= 0; }), hordes_.end());
    st_.pending = pending;

    std::vector<Attractor> attr;
    pulls_.erase(std::remove_if(pulls_.begin(), pulls_.end(), [t](const Pull& p) { return p.until < t; }), pulls_.end());
    for (const Pull& p : pulls_) attr.push_back({p.pos, 1.f, 6.f, p.reach});
    sirens(app, ctx, horde, attr);
    pressure(app, ctx, horde, attr);
    horde.setDirectorAttractors(attr);
}

} // namespace ttz::game
