// Infested buildings: population, wake on noise, 4 emission waves through the GPU spawn path. See BuildingHorde.h.
#include "game/BuildingHorde.h"

#include "app/App.h"
#include "city/CityWorld.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/NavGrid.h"
#include "sim/CrowdSim.h"
#include "sim/GpuTypes.h"
#include "gpu/GpuContext.h"

#include <SDL3/SDL_log.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace ttz::game {

namespace {
uint32_t hash32(uint32_t x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return x;
}
float frac01(uint32_t h) { return (float)(h & 0xFFFFFF) / 16777216.f; }
constexpr int kChunk = 48;           // spawn budget burst floor
const char* kStateName[] = {"dormant", "wave1-entrance", "wave2-roof", "wave3-windows", "wave4-all", "alerted", "cooldown"};
} // namespace

bool BuildingHorde::isInfested(const Building& b) const {
    return frac01(hash32(b.bakeId ^ (cfg.seed * 0x9E3779B9u))) < cfg.infestedFraction;
}

int BuildingHorde::capOf(const Building& b) const {
    // R19: minCap + (max - minCap) x t^2 over the volume (footprint m2 x floors) between smallVolume and refVolume:
    // small houses hold the minimum (10), large residential blocks up to 1500, commercial lower; kind House <= houseMax
    const float vol = std::max(b.area(), 1.f) * (float)std::max<int>(b.floors, 1);
    const bool res = residentialKind(b.kind);
    const float ref = res ? cfg.residentialRefVolume : cfg.commercialRefVolume;
    const int mx = res ? cfg.residentialMax : cfg.commercialMax;
    const int mn = std::min(res ? cfg.minCap : cfg.commercialMinCap, mx);
    const float t = std::clamp((vol - cfg.smallVolume) / std::max(ref - cfg.smallVolume, 1.f), 0.f, 1.f);
    int cap = (int)std::lround((float)mn + (float)(mx - mn) * t * t);
    if (b.kind == BuildingKind::House) cap = std::min(cap, cfg.houseMax);
    return std::clamp(cap, mn, mx);
}

void BuildingHorde::initEntry(Entry& e, const Building& b) {
    e = Entry{};
    e.init = true;
    e.infested = isInfested(b);
    e.residential = residentialKind(b.kind);
    e.cap = e.infested ? capOf(b) : 0;
    e.pop = (float)e.cap;
}

void BuildingHorde::wake(BuildingId id) {
    Entry* e = entryMut(id);
    if (!e || !e->infested || (e->state != Dormant)) return;
    e->state = Alerted;
    ++st_.wakes;
}

// One spawn request for `wave` of building b: at most nMax zombies at ONE real opening (R19: no mid-air bursts):
//   1 door      ground spawn in a tight rect just outside the door (walk out)
//   2 roof      level spawn around the roof hatch (flat roofs with a hatch only)
//   3 windows   ground-floor windows (glass rects / Window openings on floor 0): ground spawn just outside (walk out);
//               upper-floor Window openings only for multi-storey buildings with open street below: airborne at the
//               sill (CrowdSim::requestSpawnAir, slow step out, edge-fall rules on landing)
//   4 all       any of the above openings
// Returns the number requested (0: no usable opening for this wave).
int BuildingHorde::spawnFor(const Building& b, Entry& e, int wave, int nMax, CrowdSim& sim) {
    const uint32_t h = hash32(b.bakeId * 31u + e.rr * 7919u + (uint32_t)wave);
    ++e.rr;
    struct Pt { float x, y, z, nx, nz, half; uint8_t kind; };   // kind 0 door, 1 ground window, 2 upper window
    static thread_local std::vector<Pt> pts;
    pts.clear();
    const bool upperOk = (int)b.floors >= cfg.upperWindowMinFloors;
    for (const Opening& o : b.openings) {
        if (o.type == OpeningType::Door && (wave == 1 || wave == 4))
            pts.push_back({o.pos.x, o.pos.y, o.pos.z, o.nx, o.nz, std::clamp(o.width * 0.35f, 0.3f, 0.5f), 0});
        if (o.type == OpeningType::Window && (wave == 3 || wave == 4)) {
            if (o.floor == 0) pts.push_back({o.pos.x, o.pos.y, o.pos.z, o.nx, o.nz, 0.3f, 1});
            else if (upperOk) pts.push_back({o.pos.x, o.pos.y, o.pos.z, o.nx, o.nz, 0.25f, 2});
        }
    }
    if (wave == 3 || wave == 4)
        for (const WindowCover& c : b.covers)
            if (c.floor == 0) pts.push_back({c.c.x, c.c.y, c.c.z, c.nx, c.nz, 0.3f, 1});
    if (wave == 2) {
        if (!b.flatRoof) return 0;
        for (const Opening& o : b.openings) {
            if (o.type != OpeningType::RoofHatch) continue;
            float y = std::max(o.pos.y, b.roofY);
            if (surface) { const float sy = surface(o.pos.x, o.pos.z); if (std::isfinite(sy) && sy > b.y0 + 1.f) y = sy; }   // the walkable roof cell
            const int n = std::min(nMax, 4);
            const float half = 1.0f;
            sim.requestSpawnLevel({o.pos.x - half, o.pos.z - half, o.pos.x + half, o.pos.z + half}, (uint32_t)n, y);
            note(e, 0.f, half, n, y - b.y0, 3);
            return n;
        }
        return 0;
    }
    // every opening with open ground in front (street / kerb / lawn, not a neighbour's wall or roof), then one at random
    // (a deterministic scan: random tries could miss on buildings whose sides face neighbours and drop the wave)
    static thread_local std::vector<std::pair<uint32_t, float>> ok;   // (index into pts, offset)
    ok.clear();
    static const float kOffDoor[] = {0.7f, 1.2f, 1.8f, 2.5f}, kOffWin[] = {0.6f, 1.0f}, kOffUp[] = {0.7f};
    for (uint32_t i = 0; i < pts.size(); ++i) {
        const Pt& p = pts[i];
        // the first open ground cell in front of the opening (a porch roof / steps in the height grid push it out a bit)
        const float* offs = p.kind == 0 ? kOffDoor : p.kind == 1 ? kOffWin : kOffUp;
        const int nOff = p.kind == 0 ? 4 : p.kind == 1 ? 2 : 1;
        for (int q = 0; q < nOff; ++q) {
            const float sy = surface ? surface(p.x + p.nx * offs[q], p.z + p.nz * offs[q]) : NAN;
            if (!std::isfinite(sy) || sy <= b.y0 + (p.kind == 2 ? 1.5f : 0.6f)) { ok.push_back({i, offs[q]}); break; }
        }
    }
    if (!ok.empty()) {
        const auto [i, off] = ok[h % ok.size()];
        const Pt& p = pts[i];
        const float x = p.x + p.nx * off, z = p.z + p.nz * off;
        const int n = std::min(nMax, p.kind == 0 ? 3 : 2);
        const Rect r{x - p.half, z - p.half, x + p.half, z + p.half};
        if (p.kind == 2) {
            sim.requestSpawnAir(r, (uint32_t)n, p.y + 0.15f, std::atan2(p.nx, p.nz));
            ++windowRequests_;
            note(e, off, p.half, n, p.y + 0.15f - b.y0, 2);
        } else {
            sim.requestSpawn(r, (uint32_t)n);   // ground: they simply walk out
            if (p.kind == 1) ++windowRequests_;
            note(e, off, p.half, n, 0.f, p.kind);
        }
        return n;
    }
    return 0;
}

void BuildingHorde::note(Entry& e, float off, float half, int n, float yAboveGround, int kind) {
    e.spawnMaxOffset = std::max(e.spawnMaxOffset, off);
    e.spawnMaxHalf = std::max(e.spawnMaxHalf, half);
    e.spawnMaxCount = std::max(e.spawnMaxCount, n);
    e.spawnMaxY = std::max(e.spawnMaxY, yAboveGround);
    e.spawnByKind[std::clamp(kind, 0, 3)] += n;
}

void BuildingHorde::tick(BuildingRegistry& reg, CrowdSim& sim, V3 cam, float dt, double time) {
    if (!enabled) { noise_.clear(); return; }
    const std::vector<Building>& B = reg.all();
    if (e_.size() < B.size()) e_.resize(B.size());
    for (size_t i = 0; i < B.size(); ++i) if (!e_[i].init && B[i].prepared) initEntry(e_[i], B[i]);   // prepared: openings known
    // ---- wake from noise -------------------------------------------------------------------------------------------
    for (const NoiseEvent& n : noise_) {
        const float r = std::min(n.radius, cfg.wakeRadius);
        scratch_.clear();
        reg.inRect(n.pos.x - r, n.pos.z - r, n.pos.x + r, n.pos.z + r, scratch_);
        for (BuildingId id : scratch_) {
            Entry* e = entryMut(id);
            if (!e || !e->infested || e->state != Dormant) continue;
            if (e->pop < std::max(1.f, cfg.minWakeFraction * (float)e->cap)) continue;
            const Building& b = B[id.v];
            const V3 c = b.centre();
            if (std::hypot(c.x - n.pos.x, c.z - n.pos.z) - 0.5f * std::max(b.w, b.d) > r) continue;
            e->state = Alerted;
            ++st_.wakes;
        }
    }
    noise_.clear();
    // ---- emitters: promote alerted buildings (nearest to the camera first) up to maxEmitters ------------------------
    int emitting = 0, alerted = 0;
    for (size_t i = 0; i < e_.size(); ++i) {
        const uint8_t s = e_[i].state;
        if (s >= Wave1 && s <= Wave4) ++emitting;
        else if (s == Alerted) ++alerted;
    }
    while (alerted > 0 && emitting < cfg.maxEmitters) {
        int best = -1; float bd = 1e30f;
        for (size_t i = 0; i < e_.size(); ++i) {
            if (e_[i].state != Alerted) continue;
            const V3 c = B[i].centre();
            const float d = std::hypot(c.x - cam.x, c.z - cam.z);
            if (d < bd) { bd = d; best = (int)i; }
        }
        if (best < 0) break;
        Entry& e = e_[(size_t)best];
        e.eventPop = (int)std::floor(e.pop);
        int left = e.eventPop;
        for (int k = 0; k < 4; ++k) { e.quota[k] = std::min(left, (int)std::lround(cfg.waveShare[k] * (float)e.eventPop)); left -= e.quota[k]; e.emitted[k] = 0; }
        e.quota[3] += left;                                         // rounding: the rest goes out with wave 4
        const Building& bw = B[(size_t)best];
        bool hatch = false;
        for (const Opening& o : bw.openings) hatch |= o.type == OpeningType::RoofHatch;
        if (!bw.flatRoof || !hatch) { e.quota[2] += e.quota[1]; e.quota[1] = 0; }   // no flat roof with a hatch: windows instead
        e.small = e.cap <= cfg.smallCap;
        if (e.small) {   // R19: small buildings only trickle out of the door and the ground-floor windows
            e.quota[0] = (e.eventPop + 1) / 2; e.quota[1] = 0; e.quota[2] = e.eventPop - e.quota[0]; e.quota[3] = 0;
        }
        e.state = Wave1; e.waveT = 0; e.want = 0; e.batchT = 0; e.nOrder = 0;
        e.order[e.nOrder++] = 1;
        ++e.events;
        ++emitting; --alerted;
        SDL_Log("bhorde: building %zu wakes (%s, cap %d, %d inside): waves %d / %d / %d / %d", (size_t)best,
                e.residential ? "residential" : "commercial", e.cap, e.eventPop, e.quota[0], e.quota[1], e.quota[2], e.quota[3]);
    }
    // ---- waves -----------------------------------------------------------------------------------------------------
    budget_ = std::min(budget_ + cfg.spawnBudgetPerSecond * dt, std::max(cfg.spawnBudgetPerSecond * 0.25f, (float)kChunk));
    int requests = 0, paused = 0, batched = 0;
    for (size_t i = 0; i < e_.size(); ++i) {
        Entry& e = e_[i];
        if (e.state < Wave1 || e.state > Wave4) continue;
        const Building& b = B[i];
        const V3 c = b.centre();
        const float dist = std::hypot(c.x - cam.x, c.z - cam.z);
        if (dist > cfg.lodFar) { ++paused; continue; }            // off-screen: keeps its count, resumes when near
        {   // R19: never spawn outside the simulation window (agents there are clamped to its edge / parked)
            const float W = (float)sim.params().gridW * sim.params().cellSize, Hh = (float)sim.params().gridH * sim.params().cellSize, m = 6.f;
            const float x0 = sim.originX(), z0 = sim.originZ();
            if (c.x - 0.5f * std::max(b.w, b.d) - m < x0 || c.x + 0.5f * std::max(b.w, b.d) + m > x0 + W ||
                c.z - 0.5f * std::max(b.w, b.d) - m < z0 || c.z + 0.5f * std::max(b.w, b.d) + m > z0 + Hh) { ++paused; continue; }
        }
        const bool batch = dist > cfg.lodNear;
        batched += batch ? 1 : 0;
        int w = e.state - 1;
        e.waveT += dt;
        e.batchT += dt;
        e.want += (float)e.quota[w] / std::max(e.small ? cfg.smallTrickleTime : cfg.waveTime[w], 0.1f) * dt;
        if (batch && e.batchT < cfg.lodInterval) continue;
        e.batchT = 0;
        while (requests < cfg.maxRequestsPerTick && (int)sim.pendingSpawnCount() < cfg.maxPendingSpawns) {
            const int remain = e.quota[w] - e.emitted[w];
            // R19: small batches (1..4) at one opening per request, spread over time (emitted as soon as one is due)
            const int chunk = e.small ? 1 : (w == 1 ? 4 : w == 0 ? 3 : 2);
            int n = std::min({(int)e.want, remain, (int)budget_, chunk});
            if (remain > 0 && n <= 0) break;
            if (remain > 0) {
                n = spawnFor(b, e, w + 1, n, sim);
                if (n <= 0) {   // no usable opening for this wave: the next wave takes it (the last one: dropped)
                    if (w < 3) e.quota[w + 1] += remain;
                    e.quota[w] = e.emitted[w];
                } else {
                    ++requests; ++st_.requests;
                    e.emitted[w] += n; e.want -= (float)n; budget_ -= (float)n;
                    e.pop = std::max(0.f, e.pop - (float)n);
                    st_.emitted += (uint64_t)n; st_.perWave[w] += (uint64_t)n;
                    rateAcc_ += (float)n;
                }
            }
            if (e.emitted[w] >= e.quota[w]) {
                if (w == 3) { e.state = Cooldown; e.cooldownT = cfg.cooldown; break; }
                e.state = (uint8_t)(Wave1 + w + 1);
                e.order[e.nOrder++ & 3] = w + 2;
                e.waveT = 0; e.want = 0;
                ++w;
            }
        }
    }
    // ---- regeneration / cooldown / totals (every tick: cost ~ buildings, a few hundred adds) -------------------------
    const float regen = cfg.regenPerMinute / 60.f * regenMult * dt;
    double popSum = 0;
    int infested = 0;
    for (Entry& e : e_) {
        if (!e.init || !e.infested) continue;
        ++infested;
        if (e.state == Cooldown && (e.cooldownT -= dt) <= 0.f) e.state = Dormant;
        if (e.state == Dormant || e.state == Cooldown) e.pop = std::min((float)e.cap, e.pop + regen * (float)e.cap);
        popSum += e.pop;
    }
    int nb = 0;
    for (const Entry& e : e_) nb += e.init ? 1 : 0;
    st_.buildings = nb; st_.infested = infested; st_.population = popSum;
    st_.emitting = emitting; st_.alerted = alerted; st_.paused = paused; st_.batched = batched;
    rateT_ += dt;
    if (rateT_ >= 1.f) { st_.spawnRate = rateAcc_ / rateT_; rateAcc_ = 0; rateT_ = 0; }
    if ((emitting > 0 || alerted > 0) && time - logT_ >= 5.0) {
        logT_ = time;
        SDL_Log("bhorde: t=%.0f emitters %d (batched %d, paused %d) alerted %d, spawn rate %.0f/s, emitted %llu (requests %llu), population %.0f in %d infested",
                time, emitting, batched, paused, alerted, st_.spawnRate, (unsigned long long)st_.emitted, (unsigned long long)st_.requests, popSum, infested);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// script verbs / metrics

namespace {
// B polish jank hunt: `hscan [R X Z]` reads every live agent back (sync) and measures, over walkers (walk / climb):
// inwall   standing below the top of a solid height-grid cell by > 0.6 m (inside a wall, car, building, fort piece)
// inside   inside a building footprint (0.3 m in) below its roof level - 1 m (interiors are not walkable for the horde)
// lift     max height of a WALKING agent over the walkable surface (ground / roof / corpse-free); riders count separately
// riders   walking agents > 1.2 m above the surface (riding the crowd: GAME_DESIGN crowd piles, expected in big crowds)
// maxstep  max horizontal move in the last sim step (pos - prev), pops: steps > 0.6 m (sprint 4.8 m/s = 0.08 m/step)
// Optional R X Z: only agents within R m of (X, Z). Results stay for the `hscanv FIELD` metric.
struct HScan { int count = 0, inwall = 0, inside = 0, riders = 0, pops = 0, bad = 0, infort = 0; float lift = 0, maxstep = 0; };
HScan g_hscan;
double g_haudit[3] = {0, 0, 0};   // last haudit: seam hole samples, open samples in the owner tile, % of footprint open
} // namespace

bool buildingHordeVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    BuildingHorde& H = w.buildingHorde();
    BuildingPlay& bp = w.buildings();
    const BuildingRegistry& reg = bp.registry();
    if (L.verb == "hpick") {
        if (a.size() < 3) { err = "hpick X Z R [residential|commercial]"; return true; }
        const float x = (float)std::atof(a[0].c_str()), z = (float)std::atof(a[1].c_str()), r = (float)std::atof(a[2].c_str());
        const bool house = a.size() > 3 && a[3] == "house";   // R19: kind House (suburbs), flat roof not required
        const int want = a.size() > 3 ? (a[3] == "residential" || house ? 1 : 0) : -1;
        BuildingId best; float bd = 1e30f;
        for (uint32_t i = 0; i < reg.size(); ++i) {
            const Building& b = reg.all()[i];
            const BuildingHorde::Entry* e = H.entry(BuildingId{i});
            if (!e || !e->infested || (!b.flatRoof && !house) || (want >= 0 && (int)e->residential != want)) continue;
            if (house && b.kind != BuildingKind::House) continue;
            int doors = 0, wins = 0;
            for (const Opening& o : b.openings) { doors += o.type == OpeningType::Door; wins += o.type == OpeningType::Window; }
            if (!doors || (!wins && !house)) continue;
            const V3 c = b.centre();
            const float d = std::hypot(c.x - x, c.z - z);
            if (d < r && d < bd) { bd = d; best = BuildingId{i}; }
        }
        if (!best.valid()) { err = "hpick: no infested building of that class near the point"; return true; }
        bp.selected = best;
        const Building& b = reg.all()[best.v];
        const BuildingHorde::Entry* e = H.entry(best);
        const V3 c = b.centre();
        for (const Opening& o : b.openings)
            if (o.type == OpeningType::Door || o.floor == 0)
                std::printf("    opening %s floor %d at (%.1f %.2f %.1f) n (%.2f %.2f) w %.1f, ground in front %.2f (y0 %.2f)\n", o.type == OpeningType::Door ? "door" : "window",
                            (int)o.floor, o.pos.x, o.pos.y, o.pos.z, o.nx, o.nz, o.width,
                            H.surface ? H.surface(o.pos.x + o.nx * 0.7f, o.pos.z + o.nz * 0.7f) : -1.f, b.y0);
        int gc = 0;
        for (const WindowCover& cv : b.covers) gc += cv.floor == 0;
        std::printf("    ground-floor glass covers %d\n", gc);
        std::printf("  hpick: building %u (%s, %s) centre (%.1f %.1f) %.0fx%.0f m x %d floors, roof %.1f m, cap %d, pop %.0f\n", best.v,
                    kindName(b.kind), e->residential ? "residential" : "commercial", c.x, c.z, b.w, b.d, (int)b.floors, b.roofY, e->cap, e->pop);
        return true;
    }
    if (L.verb == "hdump") {   // hdump FILE: the sim window's static heights (GPU copy) as raw f32, header "ox oz cell w h" in FILE.txt
        AppState* app = w.app();
        if (!app || a.empty()) { err = "hdump FILE"; return true; }
        const Sandbox& sb = app->sandbox;
        const size_t nc = (size_t)sb.gridW * sb.gridH;
        std::vector<float> gh(nc);
        SDL_WaitForGPUIdle(app->gpu.device());
        if (!app->gpu.downloadNow(app->sim.staticHeight(), gh.data(), (uint32_t)(nc * 4))) { err = "hdump: readback failed"; return true; }
        if (FILE* fp = std::fopen(a[0].c_str(), "wb")) { std::fwrite(gh.data(), 4, nc, fp); std::fclose(fp); }
        if (FILE* fp = std::fopen((a[0] + ".txt").c_str(), "w")) { std::fprintf(fp, "%f %f %f %d %d\n", sb.originX, sb.originZ, sb.cellSize, sb.gridW, sb.gridH); std::fclose(fp); }
        return true;
    }
    if (L.verb == "hprofile") {   // hprofile X0 X1 Z: nav (sim) heights along a row (diagnostics)
        const NavGrid* nav = w.context().nav && w.context().nav->ready() ? w.context().nav : nullptr;
        if (!nav || a.size() < 3) { err = "hprofile X0 X1 Z"; return true; }
        const float x0 = (float)std::atof(a[0].c_str()), x1 = (float)std::atof(a[1].c_str()), z = (float)std::atof(a[2].c_str());
        const bool alongZ = a.size() > 3 && a[3] == "z";   // hprofile Z0 Z1 X z: along z instead
        std::printf("  hprofile %s %.1f:", alongZ ? "x" : "z", z);
        for (float x = x0; x <= x1; x += 0.75f) std::printf(" %.1f:%.1f/%.1f", x, alongZ ? nav->surface(z, x) : nav->surface(x, z),
                                                                     w.app() ? (alongZ ? w.app()->cityRenderer.heightAt(z, x) : w.app()->cityRenderer.heightAt(x, z)) : -1.f);
        std::printf("\n");
        return true;
    }
    if (L.verb == "haudit") {   // haudit: buildings in the sim window whose footprint has open (walkable, ground-level) sim cells
        const NavGrid* nav = w.context().nav && w.context().nav->ready() ? w.context().nav : nullptr;
        AppState* app = w.app();
        if (!nav || !app) { err = "haudit: no nav"; return true; }
        const Sandbox& sb = app->sandbox;
        {   // the GPU's own static height grid vs the CPU nav heights (same window)
            const size_t nc = (size_t)sb.gridW * sb.gridH;
            std::vector<float> gh(nc);
            SDL_WaitForGPUIdle(app->gpu.device());
            if (app->gpu.downloadNow(app->sim.staticHeight(), gh.data(), (uint32_t)(nc * 4))) {
                int diff = 0, printed = 0;
                for (int j = 0; j < sb.gridH; ++j)
                    for (int i = 0; i < sb.gridW; ++i) {
                        const float x = sb.originX + (i + 0.5f) * sb.cellSize, z = sb.originZ + (j + 0.5f) * sb.cellSize;
                        const float g = gh[(size_t)j * sb.gridW + i], c = nav->surface(x, z);
                        if (std::fabs(g - c) > 1.f) { ++diff; if (printed++ < 6) std::printf("    haudit gpu/cpu height (%.2f %.2f): gpu %.2f nav %.2f\n", x, z, g, c); }
                    }
                std::printf("  haudit: GPU static heights vs CPU nav: %d of %zu cells differ by > 1 m (window origin %.1f %.1f)\n", diff, nc, sb.originX, sb.originZ);
            }
        }
        const float X0 = sb.originX, Z0 = sb.originZ, X1 = X0 + sb.gridW * sb.cellSize, Z1 = Z0 + sb.gridH * sb.cellSize;
        int nb = 0, bad = 0, seamOpen = 0, ownOpen = 0;   // seam: open cells beyond the owner tile where the building continues
        double openAll = 0, cellsAll = 0;
        const CityAsset& city = app->city;
        for (uint32_t i = 0; i < reg.size(); ++i) {
            const Building& b = reg.all()[i];
            const V3 c = b.centre();
            if (c.x - 0.5f * std::max(b.w, b.d) < X0 || c.x + 0.5f * std::max(b.w, b.d) > X1 || c.z - 0.5f * std::max(b.w, b.d) < Z0 || c.z + 0.5f * std::max(b.w, b.d) > Z1) continue;
            const uint32_t tix = b.bakeId >> 12;
            const float tx0 = city.x0 + (float)(tix & 0xFFu) * city.tileSize, tz0 = city.z0 + (float)(tix >> 8) * city.tileSize, ts = city.tileSize;
            int cells = 0, open = 0, seam = 0;
            float vMin = 1e9f, vMax = -1e9f;   // open cells' depth range (along e2, into the lot)
            for (float u = 1.f; u < b.w - 1.f; u += 0.75f)
                for (float v = 1.f; v < b.d - 1.f; v += 0.75f) {
                    const V3 p = b.toWorld(u, v, 0.f);
                    ++cells;
                    if (nav->surface(p.x, p.z) < b.y0 + 1.f) {
                        ++open; vMin = std::min(vMin, v); vMax = std::max(vMax, v);
                        const bool inOwner = p.x >= tx0 && p.x < tx0 + ts && p.z >= tz0 && p.z < tz0 + ts;
                        if (inOwner) { ++ownOpen; continue; }
                        // the owner tile's cell across the seam: a building there (it continues past the seam) = a seam hole
                        const float sx = std::clamp(p.x, tx0 + 0.4f, tx0 + ts - 0.4f), sz = std::clamp(p.z, tz0 + 0.4f, tz0 + ts - 0.4f);
                        float su, sv; b.toLocal(sx, sz, su, sv);
                        if (su >= 0.f && su <= b.w && sv >= 0.f && sv <= b.d && nav->surface(sx, sz) > b.y0 + 1.f) { ++seam; ++seamOpen; }
                    }
                }
            if (!cells) continue;
            ++nb; openAll += open; cellsAll += cells;
            const float f = (float)open / (float)cells;
            if (f > 0.05f) {
                ++bad;
                std::printf("    haudit building %u (%s, %.0fx%.0f, %d floors) centre (%.1f %.1f): %.0f %% of the footprint open (%.0f m2), depth %.1f..%.1f of %.1f m, seam holes %.0f m2\n", i,
                            kindName(b.kind), b.w, b.d, (int)b.floors, c.x, c.z, 100.f * f, open * 0.5625f, vMin, vMax, b.d, seam * 0.5625f);
            }
        }
        std::printf("  haudit: %d buildings in the window, %d with > 5 %% open footprint cells, %.1f %% of all footprint cells open; "
                    "seam holes %d samples (%.0f m2), open in the owner tile %d samples (%.0f m2: the drawn building's own plazas / arcades)\n", nb, bad,
                    cellsAll > 0 ? 100.0 * openAll / cellsAll : 0.0, seamOpen, seamOpen * 0.5625f, ownOpen, ownOpen * 0.5625f);
        std::printf("  haudit: runtime seam patch raised %.0f m2 in the last window raster\n", g_seamRaisedM2);
        g_haudit[0] = seamOpen; g_haudit[1] = ownOpen; g_haudit[2] = cellsAll > 0 ? 100.0 * openAll / cellsAll : 0.0;
        return true;
    }
    if (L.verb == "hscan") {
        AppState* app = w.app();
        if (!app) { err = "hscan: no app"; return true; }
        const float R = a.size() >= 3 ? (float)std::atof(a[0].c_str()) : 1e9f, cx = a.size() >= 3 ? (float)std::atof(a[1].c_str()) : 0.f,
                    cz = a.size() >= 3 ? (float)std::atof(a[2].c_str()) : 0.f;
        g_hscan = HScan{};
        const uint32_t live = app->sim.stats().live;
        if (!live) return true;
        std::vector<GpuAgent> ag(live);
        SDL_WaitForGPUIdle(app->gpu.device());
        if (!app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent))) { err = "hscan: readback failed"; return true; }
        const NavGrid* nav = w.context().nav && w.context().nav->ready() ? w.context().nav : nullptr;
        std::vector<BuildingId> ids;
        int printed = 0;
        const Sandbox& sb = app->sandbox;
        auto simH = [&](float x, float z) {   // the sim's own static height grid (CPU copy)
            const int cx = (int)std::floor((x - sb.originX) / sb.cellSize), cz = (int)std::floor((z - sb.originZ) / sb.cellSize);
            if (cx < 0 || cz < 0 || cx >= sb.gridW || cz >= sb.gridH || app->staticHeights.size() != (size_t)sb.gridW * sb.gridH) return NAN;
            return app->staticHeights[(size_t)cz * sb.gridW + cx];
        };
        auto report = [&](const char* what, const GpuAgent& g, float v) {
            if (printed++ < 12) std::printf("    hscan %s: state %u pos (%.2f %.2f %.2f) prev (%.2f %.2f %.2f) value %.2f simH %.2f nav %.2f\n", what, g.info.x & 0xFFu,
                                            g.pos.x, g.pos.y, g.pos.z, g.prev.x, g.prev.y, g.prev.z, v, simH(g.pos.x, g.pos.z), nav ? nav->surface(g.pos.x, g.pos.z) : -1.f);
        };
        for (const GpuAgent& g : ag) {
            const float* fv = &g.pos.x;
            bool ok = true;
            for (int q = 0; q < 16; ++q) ok = ok && std::isfinite(fv[q]);
            if (!ok) { ++g_hscan.bad; continue; }
            const uint32_t st = g.info.x & 0xFFu;
            if (st >= 2u) continue;                                   // falling / dying / dead: not walkers
            if (std::hypot(g.pos.x - cx, g.pos.z - cz) > R) continue;
            ++g_hscan.count;
            const float step = std::hypot(g.pos.x - g.prev.x, g.pos.z - g.prev.z);
            if (step > g_hscan.maxstep) g_hscan.maxstep = step;
            if (step > 0.6f) { ++g_hscan.pops; report("pop", g, step); }
            if (nav) {
                const float sy = nav->surface(g.pos.x, g.pos.z);
                if (std::isfinite(sy)) {
                    if (sy > g.pos.y + 0.6f) { ++g_hscan.inwall; report("inwall", g, sy - g.pos.y); }
                    if (st == 0u) {
                        const float l = g.pos.y - std::max(sy, 0.f);
                        if (l > 1.2f) ++g_hscan.riders;
                        if (l > 8.f) report("high", g, l);
                        g_hscan.lift = std::max(g_hscan.lift, l);
                    }
                }
            }
            if (bp.inStampedPiece({g.pos.x, g.pos.y, g.pos.z}, -0.15f)) { ++g_hscan.infort; report("infort", g, 0.f); }   // inside a sandbag / wall box
            ids.clear();
            reg.inRect(g.pos.x - 0.1f, g.pos.z - 0.1f, g.pos.x + 0.1f, g.pos.z + 0.1f, ids);
            for (BuildingId id : ids) {
                const Building* b = reg.get(id);
                if (b && b->contains(g.pos.x, g.pos.z, -0.3f) && g.pos.y < b->roofY - 1.f) {
                    ++g_hscan.inside;
                    if (printed < 12) std::printf("    hscan inside building %u (%s, %.0fx%.0f, y0 %.2f roof %.1f, nav %.2f)\n", id.v, kindName(b->kind), b->w, b->d, b->y0, b->roofY,
                                                  nav ? nav->surface(g.pos.x, g.pos.z) : -1.f);
                    report("inside", g, (float)id.v);
                    break;
                }
            }
        }
        std::printf("  hscan: %d walkers, inwall %d, inside %d, riders %d, lift %.2f, maxstep %.3f, pops %d, bad %d, infort %d\n", g_hscan.count, g_hscan.inwall,
                    g_hscan.inside, g_hscan.riders, g_hscan.lift, g_hscan.maxstep, g_hscan.pops, g_hscan.bad, g_hscan.infort);
        return true;
    }
    if (L.verb == "hordes") { H.enabled = a.empty() || a[0] != "off"; return true; }
    if (L.verb == "hwake") { H.wake(bp.selected); return true; }
    if (L.verb == "hregen") { H.regenMult = a.empty() ? 1.f : (float)std::atof(a[0].c_str()); return true; }
    if (L.verb == "hclear") { if (BuildingHorde::Entry* e = H.entryMut(bp.selected)) e->pop = 0.f; return true; }
    if (L.verb == "hinfo") {
        const BuildingHorde::Stats& s = H.stats();
        std::printf("  bhorde: %d buildings, %d infested, population %.0f, emitting %d (batched %d, paused %d), alerted %d, rate %.0f/s, "
                    "emitted %llu (w1 %llu w2 %llu w3 %llu w4 %llu), requests %llu, wakes %llu\n",
                    s.buildings, s.infested, s.population, s.emitting, s.batched, s.paused, s.alerted, s.spawnRate, (unsigned long long)s.emitted,
                    (unsigned long long)s.perWave[0], (unsigned long long)s.perWave[1], (unsigned long long)s.perWave[2], (unsigned long long)s.perWave[3],
                    (unsigned long long)s.requests, (unsigned long long)s.wakes);
        if (w.app()) std::printf("  bhorde: window requests %llu, edge falls: splats %u, landings %u, live %u, sim window origin (%.1f %.1f)\n", (unsigned long long)H.windowRequests(),
                                 w.app()->sim.stats().fallSplats, w.app()->sim.stats().fallLandings, w.app()->sim.stats().live, w.app()->sim.originX(), w.app()->sim.originZ());
        if (const BuildingHorde::Entry* e = H.entry(bp.selected))
            std::printf("  selected %u: %s, cap %d, pop %.0f, events %d, wave quotas %d %d %d %d emitted %d %d %d %d\n", bp.selected.v,
                        kStateName[e->state], e->cap, e->pop, e->events, e->quota[0], e->quota[1], e->quota[2], e->quota[3],
                        e->emitted[0], e->emitted[1], e->emitted[2], e->emitted[3]);
        return true;
    }
    return false;
}

bool buildingHordeMetric(GameWorld& w, const std::string& m, const std::vector<std::string>& a, size_t& k, double& out, std::string& err) {
    const BuildingHorde& H = w.buildingHorde();
    if (m == "hstat") {
        if (k >= a.size()) { err = "hstat FIELD"; return false; }
        const std::string f = a[k++];
        const BuildingHorde::Stats& s = H.stats();
        if (f == "buildings") out = s.buildings; else if (f == "infested") out = s.infested;
        else if (f == "population") out = s.population; else if (f == "emitting") out = s.emitting;
        else if (f == "alerted") out = s.alerted; else if (f == "emitted") out = (double)s.emitted;
        else if (f == "requests") out = (double)s.requests; else if (f == "wakes") out = (double)s.wakes;
        else if (f == "windowreq") out = (double)H.windowRequests();
        else if (f == "splats") out = w.app() ? (double)w.app()->sim.stats().fallSplats : 0.0;      // all edge falls (roof + windows)
        else if (f == "landings") out = w.app() ? (double)w.app()->sim.stats().fallLandings : 0.0;  // survived edge falls
        else if (f == "rate") out = s.spawnRate; else if (f == "paused") out = s.paused; else if (f == "batched") out = s.batched;
        else if (f == "wave") { const int n = k < a.size() ? std::atoi(a[k++].c_str()) : 1; out = n >= 1 && n <= 4 ? (double)s.perWave[n - 1] : 0; }
        else { err = "unknown hstat " + f; return false; }
        return true;
    }
    if (m == "haudit") {   // the last `haudit`: seam | own | openpct
        if (k >= a.size()) { err = "haudit seam|own|openpct"; return false; }
        const std::string f = a[k++];
        if (f == "seam") out = g_haudit[0]; else if (f == "own") out = g_haudit[1]; else if (f == "openpct") out = g_haudit[2];
        else if (f == "patched") out = g_seamRaisedM2;   // m2 the runtime seam patch raised in the last window raster
        else { err = "unknown haudit " + f; return false; }
        return true;
    }
    if (m == "hscanv") {   // the last `hscan` (see above)
        if (k >= a.size()) { err = "hscanv count|inwall|inside|riders|lift|maxstep|pops|bad"; return false; }
        const std::string f = a[k++];
        const HScan& s = g_hscan;
        if (f == "count") out = s.count; else if (f == "inwall") out = s.inwall; else if (f == "inside") out = s.inside;
        else if (f == "riders") out = s.riders; else if (f == "lift") out = s.lift; else if (f == "maxstep") out = s.maxstep;
        else if (f == "pops") out = s.pops; else if (f == "bad") out = s.bad; else if (f == "infort") out = s.infort;
        else { err = "unknown hscanv " + f; return false; }
        return true;
    }
    if (m == "hnear") {   // hnear count|maxy|maxspeed|bad|stack|lift|dump R: live agents within R m of the selected building's footprint (sync GPU scan)
        if (k + 2 > a.size()) { err = "hnear count|maxy|maxspeed|bad|stack|lift R"; return false; }
        const std::string f = a[k++];
        const float R = (float)std::atof(a[k++].c_str());
        const Building* b = w.buildings().registry().get(w.buildings().selected);
        AppState* app = w.app();
        if (!b || !app) { err = "hnear: no building selected (hpick)"; return false; }
        out = f == "maxy" ? -1e9 : 0;
        const uint32_t live = app->sim.stats().live;
        if (!live) { if (f == "maxy") out = 0; return true; }
        std::vector<GpuAgent> ag(live);
        SDL_WaitForGPUIdle(app->gpu.device());
        if (!app->gpu.downloadNow(app->sim.agents(), ag.data(), live * (uint32_t)sizeof(GpuAgent))) { err = "hnear: readback failed"; return false; }
        int n = 0, bad = 0, stack = 0, atDoor = 0; float maxy = -1e9f, maxv = 0.f, lift = 0.f;
        static thread_local std::vector<V3> walk;   // walkers near the building (stack: pairs on top of each other)
        walk.clear();
        for (const GpuAgent& g : ag) {
            const float* fv = &g.pos.x;
            bool ok = true;
            for (int q = 0; q < 16; ++q) ok = ok && std::isfinite(fv[q]);
            if (!ok) { ++bad; continue; }
            if ((g.info.x & 0xFFu) >= 3u) continue;          // dying / dead bodies are not walkers
            if (f == "door") {   // walkers within R m of one of its doors (arrivals: the nav leads them there)
                for (const Opening& o : b->openings)
                    if (o.type == OpeningType::Door && std::hypot(g.pos.x - o.pos.x, g.pos.z - o.pos.z) < R && std::fabs(g.pos.y - o.pos.y) < 2.f) { ++atDoor; break; }
                continue;
            }
            if (!b->contains(g.pos.x, g.pos.z, R)) continue;   // within R m of the footprint
            if (f == "dump" && n < 24) std::printf("    hnear agent state %u pos (%.2f %.2f %.2f) vel (%.2f %.2f %.2f)\n", g.info.x & 0xFFu, g.pos.x, g.pos.y, g.pos.z, g.vel.x, g.vel.y, g.vel.z);
            ++n;
            maxy = std::max(maxy, g.pos.y - b->roofY);        // height above the roof / eave
            maxv = std::max(maxv, std::sqrt(g.vel.x * g.vel.x + g.vel.z * g.vel.z));   // horizontal (kerb step-ups pop vertically)
            if ((g.info.x & 0xFFu) == 0u) {   // walking: standing height over the walkable surface (porch rail / fence / roof)
                const float sy = H.surface ? H.surface(g.pos.x, g.pos.z) : NAN;
                if (std::isfinite(sy)) lift = std::max(lift, g.pos.y - std::max(sy, 0.f));
                walk.push_back({g.pos.x, g.pos.y, g.pos.z});
            }
        }
        for (size_t i = 0; i < walk.size(); ++i)   // a walker standing on another: < 0.5 m apart horizontally, > 0.6 m higher
            for (size_t j = i + 1; j < walk.size(); ++j)
                if (std::hypot(walk[i].x - walk[j].x, walk[i].z - walk[j].z) < 0.5f && std::fabs(walk[i].y - walk[j].y) > 0.6f) ++stack;
        if (f == "count" || f == "dump") out = n; else if (f == "maxy") out = n ? maxy : 0; else if (f == "maxspeed") out = maxv; else if (f == "bad") out = bad;
        else if (f == "stack") out = stack; else if (f == "lift") out = lift; else if (f == "door") out = atDoor;
        else { err = "unknown hnear " + f; return false; }
        return true;
    }
    if (m == "hbuilding") {
        if (k >= a.size()) { err = "hbuilding FIELD"; return false; }
        const std::string f = a[k++];
        const BuildingId id = w.buildings().selected;
        const BuildingHorde::Entry* e = H.entry(id);
        const Building* b = w.buildings().registry().get(id);
        if (!e || !b) { err = "hbuilding: no building selected (hpick)"; return false; }
        int total = 0;
        for (int q = 0; q < 4; ++q) total += e->emitted[q];
        if (f == "infested") out = e->infested ? 1 : 0; else if (f == "pop") out = e->pop; else if (f == "cap") out = e->cap;
        else if (f == "state") out = e->state; else if (f == "residential") out = e->residential ? 1 : 0;
        else if (f == "floors") out = b->floors; else if (f == "area") out = b->area(); else if (f == "volume") out = b->area() * b->floors;
        else if (f == "events") out = e->events; else if (f == "emitted") out = total; else if (f == "eventpop") out = e->eventPop;
        else if (f == "wave") { const int n = k < a.size() ? std::atoi(a[k++].c_str()) : 1; out = n >= 1 && n <= 4 ? e->emitted[n - 1] : 0; }
        else if (f == "quota") { const int n = k < a.size() ? std::atoi(a[k++].c_str()) : 1; out = n >= 1 && n <= 4 ? e->quota[n - 1] : 0; }
        else if (f == "order") { const int n = k < a.size() ? std::atoi(a[k++].c_str()) : 1; out = n >= 1 && n <= 4 && n <= e->nOrder ? e->order[n - 1] : 0; }
        else if (f == "spawnoffset") out = e->spawnMaxOffset; else if (f == "spawnhalf") out = e->spawnMaxHalf;
        else if (f == "spawnbatch") out = e->spawnMaxCount; else if (f == "spawny") out = e->spawnMaxY;
        else if (f == "spawnkind") { const int n = k < a.size() ? std::atoi(a[k++].c_str()) : 0; out = n >= 0 && n < 4 ? e->spawnByKind[n] : 0; }
        else if (f == "small") out = e->small ? 1 : 0;
        else if (f == "roofy") out = b->roofY - b->y0;
        else if (f == "capscale") out = (double)e->cap / (double)(e->residential ? H.cfg.residentialMax : H.cfg.commercialMax);
        else { err = "unknown hbuilding " + f; return false; }
        return true;
    }
    return false;
}

} // namespace ttz::game
