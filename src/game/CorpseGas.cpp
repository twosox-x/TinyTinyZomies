// Corpse rot gas + flamethrower fire on the GPU (GAME_DESIGN 14d). See CorpseGas.h.
#include "game/CorpseGas.h"

#include "game/Config.h"
#include "game/HordeInterface.h"
#include "game/NavGrid.h"
#include "game/Soldiers.h"
#include "gpu/GpuContext.h"
#include "sim/CrowdSim.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ttz::game {

namespace {
// the walk surface under a soldier (fire cells are on the street / roof surface he stands on)
float nav0Y(const GameContext& ctx, V3 p) { return ctx.nav && ctx.nav->ready() ? ctx.nav->surface(p.x, p.z) : p.y; }
}

namespace {
constexpr SDL_GPUBufferUsageFlags kStorage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
constexpr uint32_t kStatWords = 16;          // == GAS_STAT_WORDS (gas.glsl)
enum : uint32_t { ST_BURNED = 0, ST_BURNING = 1, ST_ROTTING = 2, ST_CORPSES = 3, ST_FLAMED = 4, ST_IGNITED = 5,
                  // R18 #15 decay (gas.glsl GAS_STAT_*): 6..9 per update, 10..15 session totals / max
                  ST_ALIVE = 6, ST_DECAYING = 7, ST_GIBS = 8, ST_GIBS_DECAYING = 9, ST_DECAYED = 10, ST_GIBS_DECAYED = 11,
                  ST_FREED = 12, ST_MAXJUMP = 13, ST_NAN = 14, ST_DROPPED = 15 };
constexpr uint32_t kBoxesPerCell = 9, kVertsPerCell = kBoxesPerCell * 36;   // == gas.vert

struct GasUniforms {   // std140, == GasUniforms in shaders/include/gas.glsl
    UVec4 gdim;
    int32_t gshift[4];
    Vec4 rotP, airP, fireP, miscP;
    Vec4 coneA[CorpseGas::kMaxCones];
    Vec4 coneB[CorpseGas::kMaxCones];
    UVec4 coneC[CorpseGas::kMaxCones];
    Vec4 decayP, decayQ;   // R18 #15: x days now, y start days, z duration days, w jitter / x settle m/s
};
uint32_t fbits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
} // namespace

bool CorpseGas::init(GpuContext& gpu, CrowdSim& sim) {
    gpu_ = &gpu;
    sim_ = &sim;
    const SimParams& p = sim.params();
    gw_ = (uint32_t)p.gridW / kDiv;
    gh_ = (uint32_t)p.gridH / kDiv;
    cells_ = gw_ * gh_;
    corpseCap_ = (uint32_t)p.corpseCapacity;
    cell_ = p.cellSize * (float)kDiv;
    pCorpse_ = gpu.loadCompute("game_gas_corpse", 256);
    pField_ = gpu.loadCompute("game_gas_field", 16);
    pGib_ = gpu.loadCompute("game_gib_decay", 256);
    gibCap_ = (uint32_t)p.gibCapacity;
    field_[0] = gpu.createBuffer(kStorage, cells_ * 16, "gasFieldA");
    field_[1] = gpu.createBuffer(kStorage, cells_ * 16, "gasFieldB");
    accum_ = gpu.createBuffer(kStorage, cells_ * 16, "gasAccum");
    out_ = gpu.createBuffer(kStorage, (cells_ + kStatWords) * 4, "gasOut");
    list_ = gpu.createBuffer(kStorage | SDL_GPU_BUFFERUSAGE_INDIRECT | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, (cells_ + 4) * 4, "gasList");
    rot_buf_ = gpu.createBuffer(kStorage, corpseCap_ * 16, "corpseRot");
    decay_ = gpu.createBuffer(kStorage, corpseCap_ * 16, "corpseDecay");
    for (Slot& s : ring_) {
        SDL_GPUTransferBufferCreateInfo dn{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, (cells_ + kStatWords) * 4, 0};
        s.tb = SDL_CreateGPUTransferBuffer(gpu.device(), &dn);
    }
    if (!pCorpse_ || !pField_ || !pGib_ || !decay_ || !field_[0] || !field_[1] || !accum_ || !out_ || !list_ || !rot_buf_ || !ring_[2].tb) {
        SDL_Log("corpse gas: init failed (pipelines / buffers)");
        shutdown();
        return false;
    }
    std::vector<uint32_t> zero(std::max(cells_ * 4, corpseCap_ * 4), 0u);
    gpu.uploadNow(field_[0], zero.data(), cells_ * 16);
    gpu.uploadNow(field_[1], zero.data(), cells_ * 16);
    gpu.uploadNow(accum_, zero.data(), cells_ * 16);
    gpu.uploadNow(out_, zero.data(), (cells_ + kStatWords) * 4);
    gpu.uploadNow(rot_buf_, zero.data(), corpseCap_ * 16);
    gpu.uploadNow(decay_, zero.data(), corpseCap_ * 16);
    zero[0] = kVertsPerCell;
    gpu.uploadNow(list_, zero.data(), (cells_ + 4) * 4);
    cpu_.assign(cells_ + kStatWords, 0u);
    navCost_.assign(cells_, 0u);
    return true;
}

void CorpseGas::shutdown() {
    if (!gpu_) return;
    SDL_GPUDevice* d = gpu_->device();
    SDL_WaitForGPUIdle(d);
    for (Slot& s : ring_) { if (s.tb) SDL_ReleaseGPUTransferBuffer(d, s.tb); s = Slot{}; }
    for (SDL_GPUBuffer** b : {&field_[0], &field_[1], &accum_, &out_, &list_, &rot_buf_, &decay_}) gpu_->releaseBuffer(*b);
    for (SDL_GPUComputePipeline** p : {&pCorpse_, &pField_, &pGib_}) { if (*p) SDL_ReleaseGPUComputePipeline(d, *p); *p = nullptr; }
    gpu_ = nullptr;
}

void CorpseGas::configure(const RotConfig& rot, const FlameConfig& flame) { rot_ = &rot; flame_ = &flame; }

void CorpseGas::queueFlame(const FlameCone& c) {
    if (cones_.size() < 256) cones_.push_back(c);
    if (c.shooterPacked) lastShooter_ = c.shooterPacked;
    if (onFlame) onFlame(c);
}

void CorpseGas::postSim(SDL_GPUCommandBuffer* cmd) {
    if (!gpu_ || !cmd || !rot_ || !flame_) return;
    const double now = sim_->simTime();
    if (lastSim_ < 0.0) lastSim_ = now;
    const float dt = (float)std::min(now - lastSim_, 0.5);
    if (dt < 1.f / 40.f && cones_.empty() && sinceReadback_ < kReadbackEvery) return;   // ~30 Hz is plenty
    lastSim_ = now;
    sinceReadback_ += dt;
    days_ += (double)dt * clockRate_;   // R18 #15: game days (the time-of-day clock rate, not wall time)
    const SimUniforms su = sim_->uniforms();
    const float ox = su.world.x, oz = su.world.y;
    GasUniforms u{};
    u.gdim = {gw_, gh_, cells_, 0};
    if (lastOx_ < 1e29f) {   // the window moved: the field pass reads the previous grid shifted
        u.gshift[0] = (int32_t)std::lround((ox - lastOx_) / cell_);
        u.gshift[1] = (int32_t)std::lround((oz - lastOz_) / cell_);
    }
    lastOx_ = ox; lastOz_ = oz;
    u.gshift[2] = rot_->enabled ? 1 : 0;
    u.gshift[3] = (int32_t)updates_;
    u.rotP = {dt, rot_->delay, rot_->ramp, rot_->emitPerCorpse};
    u.airP = {rot_->diffusion, rot_->decay, rot_->maxGas, flame_->groundFireTime};
    u.fireP = {flame_->corpseIgnite, flame_->corpseBurnTime, flame_->zombieDps, flame_->groundFireDps};
    u.miscP = {(float)corpseCap_, (float)now, 0.6f, 2.5f};
    u.decayP = {(float)days_, rot_->decayStartDays, rot_->decayDays, std::clamp(rot_->decayJitter, 0.f, 0.9f)};
    u.decayQ = {rot_->decaySettleSpeed, 0.f, 0.f, 0.f};
    // cones: the strongest kMaxCones of this update (more than 16 flamers spraying at once share the next update)
    drawn_.clear();
    uint32_t n = 0;
    for (size_t k = 0; k < cones_.size() && n < (uint32_t)kMaxCones; ++k, ++n) {
        const FlameCone& c = cones_[k];
        u.coneA[n] = {c.origin.x, c.origin.y, c.origin.z, c.range};
        u.coneB[n] = {c.dir.x, c.dir.y, c.dir.z, std::cos(c.coneDeg * 3.14159265f / 180.f)};
        u.coneC[n] = {c.shooterPacked, fbits(c.seconds), 0, 0};
        drawn_.push_back(c);
    }
    u.gdim.w = n;
    cones_.erase(cones_.begin(), cones_.begin() + (ptrdiff_t)n);
    if (cones_.size() > 64) cones_.clear();   // runaway backlog (paused sim): drop

    const uint32_t U = sizeof(SimUniforms);
    sim_->fillBuffer(cmd, out_, cells_ + ST_BURNING, 4, 0u);   // per-update stats (burned / ignited are totals)
    sim_->fillBuffer(cmd, out_, cells_ + ST_ALIVE, 4, 0u);     // R18 #15 per-update decay stats
    sim_->fillBuffer(cmd, list_, 1, 1, 0u);                     // render list instance count
    SDL_PushGPUComputeUniformData(cmd, 1, &u, sizeof(u));
    // 1. corpses: age, emit, count, ignite, burn, decay (R18 #15), remove, free slots
    dispatchIndirect(Dispatch{cmd, pCorpse_, {field_[cur_], sim_->staticHeight()},
                              {sim_->corpses(), sim_->corpseHeight(), rot_buf_, accum_, out_, sim_->counters(), decay_}, &su, U},
                     sim_->indirect(), I_CORPSE_DISPATCH * 4);
    // 1b. R18 #15: resting body parts decay; corpse list trimmed when every slot is free
    SDL_PushGPUComputeUniformData(cmd, 1, &u, sizeof(u));
    dispatch(Dispatch{cmd, pGib_, {sim_->staticHeight(), sim_->corpseHeight()}, {sim_->gibs(), out_, sim_->counters()}, &su, U},
             (gibCap_ + 255) / 256);
    // 2. field: shift + diffuse + emit + decay, fire, readback cells, render list
    SDL_PushGPUComputeUniformData(cmd, 1, &u, sizeof(u));
    dispatch(Dispatch{cmd, pField_, {sim_->staticHeight(), field_[cur_]}, {field_[1 - cur_], accum_, out_, list_}, &su, U}, (gw_ + 15) / 16, (gh_ + 15) / 16);
    cur_ = 1 - cur_;
    // (zombie damage: FlameAI::coneRays through HordeBridge's hit path; a GPU pass writing the damage queue directly
    //  crashed lavapipe in the city game after flame kills and was removed, see docs 11)
    ++updates_;
    // 4. readback (async ring)
    if (sinceReadback_ < kReadbackEvery && !sync_) return;
    int si = -1;
    for (int i = 0; i < (int)ring_.size(); ++i) if (!ring_[(size_t)i].pending) { si = i; break; }
    if (si < 0) return;
    sinceReadback_ = 0.f;
    Slot& s = ring_[(size_t)si];
    SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUBufferRegion r{out_, 0, (cells_ + kStatWords) * 4};
    SDL_GPUTransferBufferLocation dst{s.tb, 0};
    SDL_DownloadFromGPUBuffer(cp, &r, &dst);
    SDL_EndGPUCopyPass(cp);
    s.frame = sim_->recordingFrame();
    s.ox = ox; s.oz = oz;
    s.pending = true;
}

void CorpseGas::harvest() {
    if (!gpu_ || !sim_) return;
    if (sync_) SDL_WaitForGPUIdle(gpu_->device());
    sim_->pollFences();
    const uint64_t done = sim_->lastCompletedFrame();
    int best = -1;
    for (int i = 0; i < (int)ring_.size(); ++i)
        if (ring_[(size_t)i].pending && (ring_[(size_t)i].frame <= done || sync_) && (best < 0 || ring_[(size_t)i].frame > ring_[(size_t)best].frame)) best = i;
    if (best < 0) return;
    for (Slot& s : ring_) if (s.pending && (s.frame <= done || sync_) && &s != &ring_[(size_t)best]) s.pending = false;
    Slot& s = ring_[(size_t)best];
    s.pending = false;
    const auto* b = (const uint32_t*)SDL_MapGPUTransferBuffer(gpu_->device(), s.tb, false);
    if (!b) return;
    std::memcpy(cpu_.data(), b, (cells_ + kStatWords) * 4);
    SDL_UnmapGPUTransferBuffer(gpu_->device(), s.tb);
    ox_ = s.ox; oz_ = s.oz;
    have_ = true;
    ++readbacks_;
    const uint32_t* st = cpu_.data() + cells_;
    stats_.burned = st[ST_BURNED]; stats_.burning = st[ST_BURNING]; stats_.rotting = st[ST_ROTTING];
    stats_.corpses = st[ST_CORPSES]; stats_.flamed = st[ST_FLAMED]; stats_.ignited = st[ST_IGNITED];
    stats_.alive = st[ST_ALIVE]; stats_.decaying = st[ST_DECAYING]; stats_.gibs = st[ST_GIBS]; stats_.gibsDecaying = st[ST_GIBS_DECAYING];
    stats_.decayed = st[ST_DECAYED]; stats_.gibsDecayed = st[ST_GIBS_DECAYED]; stats_.freed = st[ST_FREED];
    stats_.maxJump = st[ST_MAXJUMP]; stats_.nan = st[ST_NAN]; stats_.dropped = st[ST_DROPPED];
    stats_.maxGas = 0.f; stats_.totalGas = 0.f; stats_.fireCells = 0; stats_.gasCells = 0;
    const float avoid = rot_ ? rot_->navAvoidLevel : 0.35f;
    for (uint32_t c = 0; c < cells_; ++c) {
        if (!cpu_[c]) { navCost_[c] = 0u; continue; }   // empty cell (most of the grid): adds nothing to any statistic
        const float g = (float)(cpu_[c] & 0xFFu) / 64.f;
        stats_.maxGas = std::max(stats_.maxGas, g);
        stats_.totalGas += g;
        stats_.gasCells += g > 0.05f ? 1 : 0;
        stats_.fireCells += (cpu_[c] >> 8 & 0xFFu) ? 1 : 0;
        navCost_[c] = g >= avoid ? (uint8_t)std::min(255.f, g * 64.f) : 0u;
    }
}

GasCell CorpseGas::at(float x, float z) const {
    GasCell r;
    if (!have_) return r;
    const int i = (int)std::floor((x - ox_) / cell_), j = (int)std::floor((z - oz_) / cell_);
    if (i < 0 || j < 0 || i >= (int)gw_ || j >= (int)gh_) return r;
    const uint32_t v = cpu_[(size_t)j * gw_ + (size_t)i];
    r.gas = (float)(v & 0xFFu) / 64.f;
    r.fire = (float)(v >> 8 & 0xFFu) / 32.f;
    r.corpses = (int)(v >> 16 & 0xFFu);
    r.rotting = (int)(v >> 24);
    return r;
}

bool CorpseGas::findPile(V3 c, float r, int minCorpses, float minGas, V3& out, int* corpses) const {
    if (!have_) return false;
    const int i0 = std::max(0, (int)std::floor((c.x - r - ox_) / cell_)), i1 = std::min((int)gw_ - 1, (int)std::floor((c.x + r - ox_) / cell_));
    const int j0 = std::max(0, (int)std::floor((c.z - r - oz_) / cell_)), j1 = std::min((int)gh_ - 1, (int)std::floor((c.z + r - oz_) / cell_));
    float best = 0.f;
    bool found = false;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const uint32_t v = cpu_[(size_t)j * gw_ + (size_t)i];
            const int n = (int)(v >> 16 & 0xFFu), rotting = (int)(v >> 24);
            const float g = (float)(v & 0xFFu) / 64.f;
            if (n <= 0 || (v >> 8 & 0xFFu)) continue;   // nothing to burn / already burning
            if (n < minCorpses && !(g >= minGas && rotting > 0)) continue;
            const float x = ox_ + ((float)i + 0.5f) * cell_, z = oz_ + ((float)j + 0.5f) * cell_;
            const float d = std::sqrt((x - c.x) * (x - c.x) + (z - c.z) * (z - c.z));
            if (d > r) continue;
            // whole pile around the cell (3 x 3) counts; rotting / gas weigh more; nearer piles win ties
            int pile = 0;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const int a = i + di, b = j + dj;
                    if (a >= 0 && b >= 0 && a < (int)gw_ && b < (int)gh_) pile += (int)(cpu_[(size_t)b * gw_ + (size_t)a] >> 16 & 0xFFu);
                }
            const float score = (float)pile + 2.f * (float)rotting + 6.f * g - 0.05f * d;
            if (score > best) { best = score; out = {x, c.y, z}; found = true; if (corpses) *corpses = pile; }
        }
    return found;
}

int CorpseGas::corpsesNear(V3 c, float r, bool unlitOnly) const {
    if (!have_) return 0;
    int n = 0;
    const int i0 = std::max(0, (int)std::floor((c.x - r - ox_) / cell_)), i1 = std::min((int)gw_ - 1, (int)std::floor((c.x + r - ox_) / cell_));
    const int j0 = std::max(0, (int)std::floor((c.z - r - oz_) / cell_)), j1 = std::min((int)gh_ - 1, (int)std::floor((c.z + r - oz_) / cell_));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            const float x = ox_ + ((float)i + 0.5f) * cell_ - c.x, z = oz_ + ((float)j + 0.5f) * cell_ - c.z;
            const uint32_t v = cpu_[(size_t)j * gw_ + (size_t)i];
            if (x * x + z * z <= r * r && !(unlitOnly && (v >> 8 & 0xFFu))) n += (int)(v >> 16 & 0xFFu);
        }
    return n;
}

void CorpseGas::fireSpots(float x, float z, int maxN, std::vector<std::array<float, 4>>& out) const {
    if (!have_ || maxN <= 0) return;
    // every burning cell (ground fire, burning bodies), clustered into pools of <= ~2.5 m: x z centre, radius, strength.
    // R21 owner ("fire moves with the camera and glitches"): the cells are clustered in world order (rows of z, then x;
    // the window moves by whole cells, so this order does not change when it does), never nearest-the-pivot first:
    // the greedy clusters (centre, radius and the position-derived seed of the drawn puddle) then depend only on which
    // cells burn, not on where the camera looks. Only the choice of the maxN pools drawn is by distance to (x, z).
    struct P { float x, z, n, k; };
    std::vector<P> pools;
    for (uint32_t c = 0; c < cells_; ++c) {
        const uint32_t v = cpu_[c];
        const float fire = (float)(v >> 8 & 0xFFu) / 32.f;
        if (fire <= 0.f) continue;
        const float wx = ox_ + ((float)(c % gw_) + 0.5f) * cell_, wz = oz_ + ((float)(c / gw_) + 0.5f) * cell_;
        const float bodies = (float)(v >> 16 & 0xFFu);
        const float k = std::min(1.f, 0.35f + 0.25f * fire + 0.1f * bodies);
        bool merged = false;
        for (P& p : pools)
            if ((p.x - wx) * (p.x - wx) + (p.z - wz) * (p.z - wz) < 2.6f * 2.6f) {
                p.x = (p.x * p.n + wx) / (p.n + 1.f); p.z = (p.z * p.n + wz) / (p.n + 1.f); p.n += 1.f; p.k = std::max(p.k, k);
                merged = true;
                break;
            }
        if (!merged) pools.push_back({wx, wz, 1.f, k});
    }
    auto d2 = [&](const P& p) { return (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z); };
    std::stable_sort(pools.begin(), pools.end(), [&](const P& a, const P& b) { return d2(a) < d2(b); });   // nearest first
    if ((int)pools.size() > maxN) pools.resize((size_t)maxN);
    for (const P& p : pools) out.push_back({p.x, std::min(2.4f, 0.6f + 0.45f * std::sqrt(p.n) * cell_ * 0.5f), p.z, p.k});
}

// Ground fire hurts zombies standing in it (flame.groundFireDps). Once per readback: 4 knee-high hit rays across each
// burning cell (two along x, two along z, offset a quarter cell from the centre line) through HordeBridge's bullet path
// (credited, quiet; deaths / kill records / rewards unchanged). A ray stops at the first zombie, so a crowded cell
// burns its zombies one per ray per readback; a lone zombie is crossed by ~1.6 rays on average (damage per ray is
// 0.6 x the rate). Rays enter from alternating sides each readback, so the hit push does not walk zombies out. A GPU pass writing the damage queue was removed in the corpse-gas milestone (docs 11).
void CorpseGas::groundFire(GameContext& ctx) {
    if (!ctx.horde || !flame_ || flame_->groundFireDps <= 0.f || readbacks_ == groundFireSeen_) return;
    groundFireSeen_ = readbacks_;
    const double prev = groundFireAt_;
    groundFireAt_ = ctx.time;
    if (prev < 0.0 || stats_.fireCells <= 0) return;
    const float dt = (float)std::min(ctx.time - prev, 1.0);
    if (dt <= 0.f) return;
    const float dmg = 0.6f * flame_->groundFireDps * dt;
    std::vector<HitRequest> hits;
    for (uint32_t j = 0; j < gh_ && hits.size() < 1024; ++j)
        for (uint32_t i = 0; i < gw_ && hits.size() < 1024; ++i) {
            if (!((cpu_[(size_t)j * gw_ + i] >> 8) & 0xFFu)) continue;
            const float x0 = ox_ + (float)i * cell_, z0 = oz_ + (float)j * cell_;
            const float y = (ctx.nav && ctx.nav->ready() ? ctx.nav->surface(x0 + 0.5f * cell_, z0 + 0.5f * cell_) : 0.f) + 0.5f;
            const bool flip = (readbacks_ & 1u) != 0;   // alternate sides per readback: the rounds' small push cancels out
            for (int k = 0; k < 4; ++k) {
                const float off = (k & 1) ? 0.75f : 0.25f;
                const float e = flip ? cell_ + 0.05f : -0.05f, sg = flip ? -1.f : 1.f;
                HitRequest h;
                h.origin = (k < 2) ? V3{x0 + e, y, z0 + off * cell_} : V3{x0 + off * cell_, y, z0 + e};
                h.dir = (k < 2) ? V3{sg, 0, 0} : V3{0, 0, sg};
                h.maxDist = cell_ + 0.1f; h.damage = dmg; h.shooterPacked = lastShooter_; h.flags = 2u;   // quiet: small puff
                hits.push_back(h);
            }
        }
    if (hits.empty()) return;
    groundFireRays_ += hits.size();
    ctx.horde->queueHits(hits);
}

void CorpseGas::tick(GameContext& ctx) {
    if (!ctx.soldiers || !ctx.cfg) return;
    SoldierPool& P = *ctx.soldiers;
    const RotConfig& R = ctx.cfg->rot;
    exposure_.resize(P.capacity(), 0.f);
    std::fill(exposure_.begin(), exposure_.end(), 0.f);
    if (!have_) return;
    groundFire(ctx);
    for (uint32_t i = 0; i < (uint32_t)P.capacity(); ++i) {
        if (!P.used[i] || !P.alive(i) || P.state[i] == SoldierState::Descending) continue;
        if (P.post[i] == POST_INSIDE) continue;                       // hospital patients are indoors
        const GasCell g = at(P.pos[i].x, P.pos[i].z);
        // owner r18 #6: fire hurts soldiers too (a burning ground cell: burning corpses, flame spray, fuel)
        if (g.fire > 0.5f && std::fabs(P.pos[i].y - nav0Y(ctx, P.pos[i])) < 1.5f) {
            const float fd = kSoldierFireDps * ctx.dt;
            P.health[i] -= fd;
            fireDamage_ += fd;
        }
        if (P.pos[i].y > 3.f && g.gas <= 0.f) continue;
        exposure_[i] = g.gas;
        if (g.gas <= R.damageThreshold) continue;
        const float dmg = std::min(R.maxDamagePerSecond, R.damagePerSecond * g.gas) * ctx.dt;
        P.health[i] -= dmg;
        gasDamage_ += dmg;
    }
    if (ctx.squads)
        for (Squad& s : ctx.squads->squads)
            for (const SoldierId& m : s.members)
                if (P.valid(m) && P.alive(m.index) && exposure_[m.index] > R.warnLevel) { s.flags |= SQ_GAS; break; }
}

} // namespace ttz::game
