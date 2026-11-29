// Infested buildings: population, wake on noise, 4 emission waves through the GPU spawn path. See BuildingHorde.h.
#include "game/BuildingHorde.h"

#include "app/App.h"
#include "game/GameScript.h"
#include "game/GameWorld.h"
#include "game/NavGrid.h"
#include "sim/CrowdSim.h"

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
constexpr int kChunk = 48;           // max zombies per spawn request (one rect)
constexpr int kMinBatch = 12;        // min per request (the CrowdSim queue takes one request per sim step)
constexpr int kWindowChunk = 8, kWindowMinBatch = 4;   // wave 3: per window opening
const char* kStateName[] = {"dormant", "wave1-entrance", "wave2-roof", "wave3-windows", "wave4-all", "alerted", "cooldown"};
} // namespace

bool BuildingHorde::isInfested(const Building& b) const {
    return frac01(hash32(b.bakeId ^ (cfg.seed * 0x9E3779B9u))) < cfg.infestedFraction;
}

int BuildingHorde::capOf(const Building& b) const {
    const float vol = std::max(b.area(), 1.f) * (float)std::max<int>(b.floors, 1);
    const bool res = residentialKind(b.kind);
    const float ref = res ? cfg.residentialRefVolume : cfg.commercialRefVolume;
    const int mx = res ? cfg.residentialMax : cfg.commercialMax;
    return std::clamp((int)std::lround((float)mx * std::min(1.f, vol / std::max(ref, 1.f))), std::min(cfg.minCap, mx), mx);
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

// One spawn request for `wave` of building b (n zombies). Returns false when the wave has no spawn points.
bool BuildingHorde::spawnFor(const Building& b, Entry& e, int wave, int n, CrowdSim& sim) {
    const uint32_t h = hash32(b.bakeId * 31u + e.rr * 7919u + (uint32_t)wave);
    ++e.rr;
    auto req = [&](float x, float z, float half) { sim.requestSpawn({x - half, z - half, x + half, z + half}, (uint32_t)n); };
    std::vector<const Opening*> pts;
    if (wave == 1 || wave == 3) {
        const OpeningType t = wave == 1 ? OpeningType::Door : OpeningType::Window;
        for (const Opening& o : b.openings) if (o.type == t) pts.push_back(&o);
        if (pts.empty() && wave == 1) return false;
        if (!pts.empty() && wave == 1) {
            const Opening& o = *pts[h % pts.size()];
            req(o.pos.x + o.nx * 1.6f, o.pos.z + o.nz * 1.6f, 1.0f);
            return true;
        }
        // windows: airborne spawn in the opening at sill height, just outside the glass, climbing out along the facade
        // normal in the roof-edge fall state (CrowdSim::requestSpawnAir): high floors splat, low ones land and walk on.
        // Only windows with open ground below (street / kerb, not a neighbour's wall or roof): up to 8 random tries.
        const float off = 0.85f, half = 0.35f;
        for (uint32_t t = 0; t < 8 && !pts.empty(); ++t) {
            const Opening& o = *pts[hash32(h + t * 0x9E37u) % pts.size()];
            const float x = o.pos.x + o.nx * off, z = o.pos.z + o.nz * off;
            if (surface) { const float sy = surface(x, z); if (std::isfinite(sy) && sy > b.y0 + 1.5f) continue; }
            sim.requestSpawnAir({x - half, z - half, x + half, z + half}, (uint32_t)n, o.pos.y + 0.15f, std::atan2(o.nx, o.nz));
            ++windowRequests_;
            return true;
        }
        // no usable window: fall through to the facade ring (wave 4 points)
        // no window openings: fall through to the facade ring (wave 4 points)
    }
    if (wave == 2) {
        if (!b.flatRoof) return false;
        V3 c = b.toWorld(b.w * 0.5f, b.d * 0.5f, b.roofY);
        for (const Opening& o : b.openings) if (o.type == OpeningType::RoofHatch) { c.x = o.pos.x; c.z = o.pos.z; c.y = std::max(o.pos.y, b.roofY); }
        // spread over the roof (level spawn: only cells of the roof height within the rect)
        const float half = std::max(1.5f, std::min(b.w, b.d) * 0.5f - 1.f);
        float y = c.y;
        if (surface) { const float sy = surface(c.x, c.z); if (std::isfinite(sy) && sy > b.y0 + 1.f) y = sy; }   // the walkable roof cell
        sim.requestSpawnLevel({c.x - half, c.z - half, c.x + half, c.z + half}, (uint32_t)n, y);
        return true;
    }
    // ring around the footprint: a random point on a random side, 2.5 m out
    const int side = (int)(h % 4u);
    const float t = frac01(hash32(h));
    float u = 0, v = 0, nu = 0, nv = 0;
    if (side == 0) { u = t * b.w; v = 0; nv = -1; }
    else if (side == 1) { u = b.w; v = t * b.d; nu = 1; }
    else if (side == 2) { u = t * b.w; v = b.d; nv = 1; }
    else { u = 0; v = t * b.d; nu = -1; }
    const V3 p = b.toWorld(u + nu * 2.5f, v + nv * 2.5f, b.y0);
    req(p.x, p.z, 1.5f);
    return true;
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
        if (!B[(size_t)best].flatRoof) { e.quota[2] += e.quota[1]; e.quota[1] = 0; }   // no walkable roof: windows instead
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
        const bool batch = dist > cfg.lodNear;
        batched += batch ? 1 : 0;
        int w = e.state - 1;
        e.waveT += dt;
        e.batchT += dt;
        e.want += (float)e.quota[w] / std::max(cfg.waveTime[w], 0.1f) * dt;
        if (batch && e.batchT < cfg.lodInterval) continue;
        e.batchT = 0;
        while (requests < cfg.maxRequestsPerTick && (int)sim.pendingSpawnCount() < cfg.maxPendingSpawns) {
            const int remain = e.quota[w] - e.emitted[w];
            // windows: small batches from many openings (one window per request), the others up to kChunk per rect
            const int chunk = w == 2 ? kWindowChunk : kChunk, minBatch = w == 2 ? kWindowMinBatch : kMinBatch;
            const int n = std::min({(int)e.want, remain, (int)budget_, chunk});
            if (remain > 0 && (n <= 0 || n < std::min(remain, minBatch))) break;
            if (remain > 0) {
                if (!spawnFor(b, e, w + 1, n, sim)) {   // no spawn point for this wave (no door): the next wave takes it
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
            } else break;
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

bool buildingHordeVerb(GameWorld& w, const ScriptLine& L, std::string& err) {
    const std::vector<std::string>& a = L.args;
    BuildingHorde& H = w.buildingHorde();
    BuildingPlay& bp = w.buildings();
    const BuildingRegistry& reg = bp.registry();
    if (L.verb == "hpick") {
        if (a.size() < 3) { err = "hpick X Z R [residential|commercial]"; return true; }
        const float x = (float)std::atof(a[0].c_str()), z = (float)std::atof(a[1].c_str()), r = (float)std::atof(a[2].c_str());
        const int want = a.size() > 3 ? (a[3] == "residential" ? 1 : 0) : -1;
        BuildingId best; float bd = 1e30f;
        for (uint32_t i = 0; i < reg.size(); ++i) {
            const Building& b = reg.all()[i];
            const BuildingHorde::Entry* e = H.entry(BuildingId{i});
            if (!e || !e->infested || !b.flatRoof || (want >= 0 && (int)e->residential != want)) continue;
            int doors = 0, wins = 0;
            for (const Opening& o : b.openings) { doors += o.type == OpeningType::Door; wins += o.type == OpeningType::Window; }
            if (!doors || !wins) continue;
            const V3 c = b.centre();
            const float d = std::hypot(c.x - x, c.z - z);
            if (d < r && d < bd) { bd = d; best = BuildingId{i}; }
        }
        if (!best.valid()) { err = "hpick: no infested building of that class near the point"; return true; }
        bp.selected = best;
        const Building& b = reg.all()[best.v];
        const BuildingHorde::Entry* e = H.entry(best);
        const V3 c = b.centre();
        std::printf("  hpick: building %u (%s, %s) centre (%.1f %.1f) %.0fx%.0f m x %d floors, roof %.1f m, cap %d, pop %.0f\n", best.v,
                    kindName(b.kind), e->residential ? "residential" : "commercial", c.x, c.z, b.w, b.d, (int)b.floors, b.roofY, e->cap, e->pop);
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
        if (w.app()) std::printf("  bhorde: window requests %llu, edge falls: splats %u, landings %u, live %u\n", (unsigned long long)H.windowRequests(),
                                 w.app()->sim.stats().fallSplats, w.app()->sim.stats().fallLandings, w.app()->sim.stats().live);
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
        else if (f == "capscale") out = (double)e->cap / (double)(e->residential ? H.cfg.residentialMax : H.cfg.commercialMax);
        else { err = "unknown hbuilding " + f; return false; }
        return true;
    }
    return false;
}

} // namespace ttz::game
