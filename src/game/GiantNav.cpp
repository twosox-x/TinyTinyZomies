// Giant navigation (G1), see GiantNav.h.
#include "game/GiantNav.h"

#include "city/CityAsset.h"

#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <cmath>
#include <queue>

namespace ttz::game {

namespace {
double nowMs() { return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency(); }

// 1D squared Euclidean distance transform (Felzenszwalb & Huttenlocher), f -> d over n samples.
void edt1(const float* f, float* d, int n, int* v, float* z) {
    int k = 0;
    v[0] = 0; z[0] = -1e20f; z[1] = 1e20f;
    auto sep = [&](int q, int p) { return ((f[q] + (float)q * q) - (f[p] + (float)p * p)) / (2.f * (float)(q - p)); };
    for (int q = 1; q < n; ++q) {
        float s = sep(q, v[k]);
        while (s <= z[k]) { --k; s = sep(q, v[k]); }
        ++k; v[k] = q; z[k] = s; z[k + 1] = 1e20f;
    }
    k = 0;
    for (int q = 0; q < n; ++q) {
        while (z[k + 1] < (float)q) ++k;
        const float dq = (float)(q - v[k]);
        d[q] = dq * dq + f[v[k]];
    }
}
} // namespace

// ---- tile cache ---------------------------------------------------------------------------------------------------
bool GiantNav::decodeTile(const CityAsset& city, int ti, int tj, Tile& t) {   // worker thread
    const double t0 = nowMs();
    TileCPU c;
    t.ok = false;
    if (city.decodeTileNow(ti, tj, c) && c.gw > 0 && c.heightCm.size() == (size_t)c.gw * c.gh && c.flags.size() == c.heightCm.size()) {
        t.gw = c.gw; t.gh = c.gh; t.gx0 = c.gx0; t.gz0 = c.gz0; t.cell = c.gcell;
        const size_t n = (size_t)c.gw * c.gh;
        t.solid.resize(n); t.groundCm.resize(n);
        for (size_t k = 0; k < n; ++k) {
            const uint8_t f = c.flags[k];
            t.solid[k] = (f & (CELL_BUILDING | CELL_WATER)) ? 1 : 0;
            t.groundCm[k] = (f & CELL_BLOCKED) ? (int16_t)0 : std::max<int16_t>(0, c.heightCm[k]);
        }
        // 4 m blocks (kBlock x kBlock cells) holding any solid cell: clearance scans skip the empty ones
        const int bw = (t.gw + Tile::kBlock - 1) / Tile::kBlock, bh = (t.gh + Tile::kBlock - 1) / Tile::kBlock;
        t.block.assign((size_t)bw * bh, 0);
        for (int j = 0; j < t.gh; ++j)
            for (int i = 0; i < t.gw; ++i)
                if (t.solid[(size_t)j * t.gw + i]) t.block[(size_t)(j / Tile::kBlock) * bw + (size_t)(i / Tile::kBlock)] = 1;
        t.ok = true;
    }
    t.decodeMs = nowMs() - t0;
    return t.ok;
}

void GiantNav::setCity(const CityAsset* city) {
    if (worker_.joinable()) return;   // once per GameWorld (a new game relaunches the process; the city outlives the world)
    city_ = city;
    if (!city_) return;
    worker_ = std::thread([this, city] {   // the worker only reads `city` (const decode), its queues under m_ and its own scratch
        for (;;) {
            int key = -1;
            std::unique_ptr<PlanJob> job;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] { return quit_ || !queue_.empty() || !plans_.empty(); });
                if (quit_) return;
                if (!plans_.empty()) { job = std::move(plans_.front()); plans_.pop_front(); }   // searches before decodes
                else { key = queue_.front(); queue_.pop_front(); }
            }
            if (job) {
                PlanResult res;
                compute(*job, scratch_, res);
                job.reset();   // drop the tile references here, not on the main thread
                std::lock_guard<std::mutex> lk(m_);
                planDone_.push_back(std::move(res));
                continue;
            }
            auto t = std::make_shared<Tile>();
            decodeTile(*city, key % 4096, key / 4096, *t);
            std::lock_guard<std::mutex> lk(m_);
            done_.emplace_back(key, std::move(t));
        }
    });
}

GiantNav::~GiantNav() {
    if (worker_.joinable()) {
        { std::lock_guard<std::mutex> lk(m_); quit_ = true; queue_.clear(); plans_.clear(); }
        cv_.notify_all();
        worker_.join();
    }
}

void GiantNav::request(int ti, int tj) {
    const int key = tileKey(ti, tj);
    if (tiles_.count(key)) return;
    Entry& e = tiles_[key];
    e.lastUse = stamp_;
    if ((size_t)ti + (size_t)tj * city_->ni >= city_->tilePresent.size() || !city_->tilePresent[(size_t)ti + (size_t)tj * city_->ni]) {
        e.state = TileState::Absent;   // no tile file: open ground / outside the baked area (solid for giants, like before)
        return;
    }
    e.state = TileState::Pending;
    { std::lock_guard<std::mutex> lk(m_); queue_.push_back(key); }
    cv_.notify_one();
}

void GiantNav::beginTick() {
    ++stamp_;
    {
        std::lock_guard<std::mutex> lk(m_);
        if (!holdDelivery)
        for (auto& [key, t] : done_) {
            auto it = tiles_.find(key);
            if (it == tiles_.end() || it->second.state != TileState::Pending) continue;   // evicted / cancelled meanwhile
            Entry& e = it->second;
            e.lastUse = stamp_;
            ++st_.tilesLoaded;
            st_.tileMs += t->decodeMs;
            st_.tileMaxMs = std::max(st_.tileMaxMs, t->decodeMs);
            if (t->ok) { e.state = TileState::Resident; e.tile = std::move(t); ++st_.tilesResident; st_.cacheBytes += (double)e.tile->bytes(); }
            else e.state = TileState::Absent;
        }
        if (!holdDelivery) done_.clear();
        for (PlanResult& r : planDone_) {   // finished searches (picked up by plan() of the same requester)
            inflight_.erase(r.requester);
            ++st_.queries;
            if (!r.found) ++st_.failed;
            st_.expanded += r.expanded;
            st_.lastMs = r.ms; st_.maxMs = std::max(st_.maxMs, r.ms);
            const uint32_t id = r.requester;
            results_[id] = std::move(r);
        }
        planDone_.clear();
    }
    st_.cacheMaxBytes = std::max(st_.cacheMaxBytes, st_.cacheBytes);
    // LRU eviction over the budget; tiles touched in the previous tick (or loaded now) are in use and stay
    for (int evicted = 0; st_.cacheBytes > (double)budgetBytes && evicted < kMaxEvictPerTick; ++evicted) {   // spread over ticks
        auto victim = tiles_.end();
        for (auto it = tiles_.begin(); it != tiles_.end(); ++it)
            if (it->second.state == TileState::Resident && it->second.lastUse + 1 < stamp_ && (victim == tiles_.end() || it->second.lastUse < victim->second.lastUse))
                victim = it;
        if (victim == tiles_.end()) break;   // everything resident is in use
        st_.cacheBytes -= (double)victim->second.tile->bytes();
        --st_.tilesResident;
        ++st_.tilesEvicted;
        tiles_.erase(victim);
    }
}

bool GiantNav::require(float x0, float z0, float x1, float z1) {
    if (!city_) return true;
    const int i0 = std::max(0, (int)std::floor((x0 - city_->x0) / city_->tileSize)), i1 = std::min(city_->ni - 1, (int)std::floor((x1 - city_->x0) / city_->tileSize));
    const int j0 = std::max(0, (int)std::floor((z0 - city_->z0) / city_->tileSize)), j1 = std::min(city_->nj - 1, (int)std::floor((z1 - city_->z0) / city_->tileSize));
    bool all = true;
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            auto it = tiles_.find(tileKey(i, j));
            if (it == tiles_.end()) { request(i, j); it = tiles_.find(tileKey(i, j)); }
            it->second.lastUse = stamp_;
            if (it->second.state == TileState::Pending) all = false;
        }
    return all;
}

void GiantNav::loadNow(float x0, float z0, float x1, float z1) {
    if (!city_) return;
    while (!require(x0, z0, x1, z1)) {   // debug only: wait for the worker
        SDL_Delay(2);
        --stamp_;                        // same tick: nothing becomes evictable while waiting
        beginTick();
    }
}

const GiantNav::Tile* GiantNav::tileAt(float x, float z) {
    if (!city_) return nullptr;
    const int ti = (int)std::floor((x - city_->x0) / city_->tileSize), tj = (int)std::floor((z - city_->z0) / city_->tileSize);
    if (ti < 0 || tj < 0 || ti >= city_->ni || tj >= city_->nj) return nullptr;
    auto it = tiles_.find(tileKey(ti, tj));
    if (it == tiles_.end()) { request(ti, tj); return nullptr; }
    it->second.lastUse = stamp_;
    return it->second.tile.get();
}

int GiantNav::solidAt(float x, float z) {
    const Tile* t = tileAt(x, z);
    if (!t) return -1;
    const int i = (int)std::floor((x - t->gx0) / t->cell), j = (int)std::floor((z - t->gz0) / t->cell);
    if (i < 0 || j < 0 || i >= t->gw || j >= t->gh) return -1;
    return t->solid[(size_t)j * t->gw + i];
}

namespace {
// street level at (x, z) / clearance around it, over any tile source (main thread: the cache; worker: a plan job's tiles)
template <class Lookup> float groundAt(Lookup&& at, float x, float z) {
    const GiantNav::Tile* t = at(x, z);
    if (!t) return 0.f;
    const int i = std::clamp((int)std::floor((x - t->gx0) / t->cell), 0, t->gw - 1), j = std::clamp((int)std::floor((z - t->gz0) / t->cell), 0, t->gh - 1);
    // street level: the lowest non-solid of the 3 x 3 cells (curbs, car roofs and props never lift a giant)
    float g = 1e9f;
    for (int dj = -1; dj <= 1; ++dj)
        for (int di = -1; di <= 1; ++di) {
            const int a = std::clamp(i + di, 0, t->gw - 1), b = std::clamp(j + dj, 0, t->gh - 1);
            const size_t k = (size_t)b * t->gw + a;
            if (!t->solid[k]) g = std::min(g, t->groundCm[k] * 0.01f);
        }
    return g > 1e8f ? 0.f : std::min(g, 0.3f);
}
// Distance from (x, z) to the nearest solid (or missing) fine cell square, capped. Walks the tiles overlapping the cap
// square (tile grid origin ox, oz and size ts), in each the 4 m blocks (Tile::kBlock cells, tile-aligned) overlapping it,
// skipping blocks farther than the best so far and blocks without any solid cell, then the cells of the others.
template <class Lookup> float clearanceAt(Lookup&& at, float ox, float oz, float ts, float x, float z, float cap) {
    constexpr int B = GiantNav::Tile::kBlock;
    float best = cap * cap;
    auto rectD2 = [&](float rx0, float rz0, float rx1, float rz1) {
        const float ex = std::max({0.f, rx0 - x, x - rx1}), ez = std::max({0.f, rz0 - z, z - rz1});
        return ex * ex + ez * ez;
    };
    const int ti0 = (int)std::floor((x - cap - ox) / ts), ti1 = (int)std::floor((x + cap - ox) / ts);
    const int tj0 = (int)std::floor((z - cap - oz) / ts), tj1 = (int)std::floor((z + cap - oz) / ts);
    for (int tj = tj0; tj <= tj1; ++tj)
        for (int ti = ti0; ti <= ti1; ++ti) {
            const float tx0 = ox + ti * ts, tz0 = oz + tj * ts;
            const float d2t = rectD2(tx0, tz0, tx0 + ts, tz0 + ts);
            if (d2t >= best) continue;
            const GiantNav::Tile* t = at(tx0 + 0.5f * ts, tz0 + 0.5f * ts);
            if (!t) { best = d2t; continue; }   // missing tile: solid
            const float c = t->cell, bs = B * c;
            const int bw = (t->gw + B - 1) / B, bh = (t->gh + B - 1) / B;
            const int bi0 = std::max(0, (int)std::floor((x - cap - t->gx0) / bs)), bi1 = std::min(bw - 1, (int)std::floor((x + cap - t->gx0) / bs));
            const int bj0 = std::max(0, (int)std::floor((z - cap - t->gz0) / bs)), bj1 = std::min(bh - 1, (int)std::floor((z + cap - t->gz0) / bs));
            for (int bj = bj0; bj <= bj1; ++bj)
                for (int bi = bi0; bi <= bi1; ++bi) {
                    if (!t->block[(size_t)bj * bw + bi]) continue;
                    const float bx = t->gx0 + bi * bs, bz = t->gz0 + bj * bs;
                    if (rectD2(bx, bz, bx + bs, bz + bs) >= best) continue;
                    const int i1 = std::min(t->gw, (bi + 1) * B), j1 = std::min(t->gh, (bj + 1) * B);
                    for (int j = bj * B; j < j1; ++j)
                        for (int i = bi * B; i < i1; ++i) {
                            if (!t->solid[(size_t)j * t->gw + i]) continue;
                            const float cx0 = t->gx0 + i * c, cz0 = t->gz0 + j * c;
                            best = std::min(best, rectD2(cx0, cz0, cx0 + c, cz0 + c));
                        }
                }
        }
    return std::sqrt(best);
}
} // namespace

float GiantNav::ground(float x, float z) { return groundAt([this](float a, float b) { return tileAt(a, b); }, x, z); }
float GiantNav::clearance(float x, float z, float cap) {
    if (!city_) return 0.f;
    return clearanceAt([this](float a, float b) { return tileAt(a, b); }, city_->x0, city_->z0, city_->tileSize, x, z, cap);
}

float GiantNav::penetration(float x, float z, float r) {
    return std::max(0.f, r - clearance(x, z, r + 0.5f));
}

bool GiantNav::segmentClear(V3 a, V3 b, float r) {
    const float L = std::hypot(b.x - a.x, b.z - a.z);
    const int n = std::max(1, (int)std::ceil(L / 0.5f));
    for (int k = 1; k <= n; ++k) {
        const float t = (float)k / n;
        if (clearance(a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t, r + 0.1f) < r) return false;
    }
    return true;
}

bool GiantNav::nearestFit(V3 p, float r, float maxR, V3& out) {
    if (clearance(p.x, p.z, r + 0.1f) >= r) { out = p; return true; }
    for (float rad = 0.5f; rad <= maxR; rad += 0.5f) {
        const int n = std::max(8, (int)(rad * 6.f));
        for (int k = 0; k < n; ++k) {
            const float a = 6.2831853f * k / n;
            const float x = p.x + std::sin(a) * rad, z = p.z + std::cos(a) * rad;
            if (clearance(x, z, r + 0.1f) >= r) { out = {x, ground(x, z), z}; return true; }
        }
    }
    return false;
}

GiantNav::Plan GiantNav::plan(uint32_t requester, V3 from, V3 to, float r, std::vector<V3>& out) {
    out.clear();
    if (!city_) { out.push_back(to); return Plan::NoRoute; }
    // a finished job for this request (same goal and radius; the giant may have moved a little while it waited)
    auto rit = results_.find(requester);
    if (rit != results_.end()) {
        PlanResult res = std::move(rit->second);
        results_.erase(rit);
        if (std::hypot(res.to.x - to.x, res.to.z - to.z) < 0.5f && res.r == r && std::hypot(res.from.x - from.x, res.from.z - from.z) < 8.f) {
            out = std::move(res.path);
            return res.found ? Plan::Ok : Plan::NoRoute;
        }
    }
    if (inflight_.count(requester)) { ++st_.pending; return Plan::Pending; }
    const float need = r + kMargin;
    const float dist = std::hypot(to.x - from.x, to.z - from.z);
    const float pad = std::clamp(dist * 0.35f, 48.f, 256.f) + need;
    float bx0 = std::min(from.x, to.x) - pad, bz0 = std::min(from.z, to.z) - pad;
    float bx1 = std::max(from.x, to.x) + pad, bz1 = std::max(from.z, to.z) + pad;
    bx0 = std::max(bx0, city_->x0); bz0 = std::max(bz0, city_->z0); bx1 = std::min(bx1, city_->x1); bz1 = std::min(bz1, city_->z1);
    bx0 = std::floor(bx0); bz0 = std::floor(bz0);
    // every tile of the search box resident first (decoded on the worker), then the search itself runs on the worker on
    // shared, immutable tiles (eviction on the main thread cannot pull them away)
    if (syncDebug) loadNow(bx0 - 1.f, bz0 - 1.f, bx1 + 1.f, bz1 + 1.f);   // TEST HOOK: blocking (A/B against the async path)
    if (!require(bx0 - 1.f, bz0 - 1.f, bx1 + 1.f, bz1 + 1.f)) { ++st_.pending; return Plan::Pending; }
    auto job = std::make_unique<PlanJob>();
    job->requester = requester; job->from = from; job->to = to; job->r = r;
    job->bx0 = bx0; job->bz0 = bz0; job->bx1 = bx1; job->bz1 = bz1;
    job->x0 = city_->x0; job->z0 = city_->z0; job->tileSize = city_->tileSize;
    const int i0 = std::max(0, (int)std::floor((bx0 - 1.f - city_->x0) / city_->tileSize)), i1 = std::min(city_->ni - 1, (int)std::floor((bx1 + 1.f - city_->x0) / city_->tileSize));
    const int j0 = std::max(0, (int)std::floor((bz0 - 1.f - city_->z0) / city_->tileSize)), j1 = std::min(city_->nj - 1, (int)std::floor((bz1 + 1.f - city_->z0) / city_->tileSize));
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i) {
            auto it = tiles_.find(tileKey(i, j));
            if (it != tiles_.end() && it->second.tile) job->tiles[tileKey(i, j)] = it->second.tile;
        }
    if (syncDebug) {   // TEST HOOK: search on the calling thread (the worker never touches this job)
        PlanResult res;
        compute(*job, syncScratch_, res);
        ++st_.queries; if (!res.found) ++st_.failed;
        out = std::move(res.path);
        return res.found ? Plan::Ok : Plan::NoRoute;
    }
    inflight_.insert(requester);
    ++st_.pending;
    { std::lock_guard<std::mutex> lk(m_); plans_.push_back(std::move(job)); }
    cv_.notify_one();
    return Plan::Pending;
}

// worker thread: the search of one job (only the job's tiles and this function's scratch are touched)
void GiantNav::compute(const PlanJob& job, PlanScratch& S, PlanResult& res) {
    const double t0 = nowMs();
    res.requester = job.requester; res.from = job.from; res.to = job.to; res.r = job.r; res.found = false;
    auto at = [&job](float x, float z) -> const Tile* {
        const int ti = (int)std::floor((x - job.x0) / job.tileSize), tj = (int)std::floor((z - job.z0) / job.tileSize);
        auto it = job.tiles.find(ti + tj * 4096);
        return it == job.tiles.end() ? nullptr : it->second.get();
    };
    const V3 from = job.from, to = job.to;
    const float r = job.r, need = r + kMargin;
    const float bx0 = job.bx0, bz0 = job.bz0, bx1 = job.bx1, bz1 = job.bz1;
    std::vector<float>& clr_ = S.clr;
    std::vector<float>& g_ = S.g;
    std::vector<uint32_t>& parent_ = S.parent;
    std::vector<uint8_t>& closed_ = S.closed;
    std::vector<V3>& out = res.path;
    auto finish = [&](bool ok) { res.found = ok; res.ms = nowMs() - t0; };
    const int W = std::max(2, (int)std::ceil((bx1 - bx0) / kCell)), H = std::max(2, (int)std::ceil((bz1 - bz0) / kCell));
    const size_t N = (size_t)W * H;
    // blocked coarse cells (any of the 2 x 2 fine cells solid / outside) -> squared EDT
    clr_.assign(N, 0.f);
    {
        std::vector<float> f(std::max(W, H)), d(std::max(W, H)), z(std::max(W, H) + 1);
        std::vector<int> v(std::max(W, H));
        const float INF = 1e12f;
        const Tile* t = nullptr;   // cached while the samples stay inside it (no per-sample hash lookup)
        auto solid = [&](float x, float z) -> bool {
            if (!t || x < t->gx0 || z < t->gz0 || x >= t->gx0 + t->gw * t->cell || z >= t->gz0 + t->gh * t->cell) t = at(x, z);
            if (!t) return true;
            const int i = (int)((x - t->gx0) / t->cell), j = (int)((z - t->gz0) / t->cell);
            return i < 0 || j < 0 || i >= t->gw || j >= t->gh || t->solid[(size_t)j * t->gw + i];
        };
        for (int j = 0; j < H; ++j)
            for (int i = 0; i < W; ++i) {
                const float x = bx0 + i * kCell, zz = bz0 + j * kCell;
                bool b = false;
                for (int q = 0; q < 4 && !b; ++q) b = solid(x + 0.25f + 0.5f * (q & 1), zz + 0.25f + 0.5f * (q >> 1));
                clr_[(size_t)j * W + i] = b ? 0.f : INF;
            }
        for (int i = 0; i < W; ++i) {   // columns
            for (int j = 0; j < H; ++j) f[j] = clr_[(size_t)j * W + i];
            edt1(f.data(), d.data(), H, v.data(), z.data());
            for (int j = 0; j < H; ++j) clr_[(size_t)j * W + i] = d[j];
        }
        for (int j = 0; j < H; ++j) {   // rows
            float* row = &clr_[(size_t)j * W];
            for (int i = 0; i < W; ++i) f[i] = row[i];
            edt1(f.data(), d.data(), W, v.data(), z.data());
            for (int i = 0; i < W; ++i) row[i] = std::sqrt(d[i]) * kCell - 0.5f * kCell;   // centre -> nearest blocked square (conservative)
        }
        // the box edge counts as blocked only where the city ends; inside the city a box edge is not an obstacle, so
        // keep paths away from it by the pad (it is wide), nothing else to do
    }
    auto cellOf = [&](V3 p, int& i, int& j) {
        i = std::clamp((int)std::floor((p.x - bx0) / kCell), 0, W - 1);
        j = std::clamp((int)std::floor((p.z - bz0) / kCell), 0, H - 1);
    };
    auto centre = [&](int i, int j) { const float x = bx0 + (i + 0.5f) * kCell, z = bz0 + (j + 0.5f) * kCell; return V3{x, 0.f, z}; };
    int si, sj, gi, gj;
    cellOf(from, si, sj);
    cellOf(to, gi, gj);
    // goal: nearest fitting cell within 40 m
    auto nearestCell = [&](int ci, int cj, float rad, float th, int& oi, int& oj) {
        const int R = (int)(rad / kCell);
        float bd = 1e18f;
        for (int dj = -R; dj <= R; ++dj)
            for (int di = -R; di <= R; ++di) {
                const int a = ci + di, b = cj + dj;
                if (a < 0 || b < 0 || a >= W || b >= H) continue;
                if (clr_[(size_t)b * W + a] < th) continue;
                const float dd = (float)(di * di + dj * dj);
                if (dd < bd) { bd = dd; oi = a; oj = b; }
            }
        return bd < 1e17f;
    };
    if (clr_[(size_t)gj * W + gi] < need && !nearestCell(gi, gj, std::max(40.f, 4.f * r), need, gi, gj)) { finish(false); return; }
    // start: where the giant stands may be tighter than `need` (spawned at a corner, pushed): accept the start cell and let
    // the search leave through cells at least as clear as the start (never tighter), until it reaches a fitting cell
    const float startClr = clr_[(size_t)sj * W + si];
    const float startNeed = std::min(need, std::max(0.f, startClr - 0.01f));
    g_.assign(N, 1e30f);
    parent_.assign(N, UINT32_MAX);
    closed_.assign(N, 0);
    struct O { float f; uint32_t c; bool operator<(const O& o) const { return f > o.f; } };
    std::priority_queue<O> open;
    const uint32_t sc = (uint32_t)(sj * W + si), gc = (uint32_t)(gj * W + gi);
    g_[sc] = 0.f;
    auto h = [&](int i, int j) { const float dx = (float)std::abs(i - gi), dz = (float)std::abs(j - gj); return (std::max(dx, dz) + 0.41421356f * std::min(dx, dz)) * kCell; };
    open.push({h(si, sj), sc});
    static const int DI[8] = {1, -1, 0, 0, 1, 1, -1, -1}, DJ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    int expanded = 0;
    bool found = false;
    while (!open.empty()) {
        const O o = open.top(); open.pop();
        if (closed_[o.c]) continue;
        closed_[o.c] = 1;
        if (o.c == gc) { found = true; break; }
        if (++expanded > kMaxExpand) break;
        const int ci = (int)(o.c % W), cj = (int)(o.c / W);
        const bool inStart = clr_[o.c] < need;
        for (int k = 0; k < 8; ++k) {
            const int ni = ci + DI[k], nj = cj + DJ[k];
            if (ni < 0 || nj < 0 || ni >= W || nj >= H) continue;
            const uint32_t nc = (uint32_t)(nj * W + ni);
            if (closed_[nc]) continue;
            const float c = clr_[nc];
            if (c < need && !(inStart && c >= startNeed && c >= clr_[o.c] - 0.01f)) continue;
            if (k >= 4) {   // diagonal: both orthogonal neighbours must fit (no corner cutting)
                const float c1 = clr_[(size_t)cj * W + ni], c2 = clr_[(size_t)nj * W + ci];
                if ((c1 < need || c2 < need) && !inStart) continue;
            }
            const float step = (k >= 4 ? 1.41421356f : 1.f) * kCell;
            const float slack = c - need;
            const float pen = slack < 4.f ? (4.f - slack) * 0.35f : 0.f;   // keep to the middle of the street
            const float ng = g_[o.c] + step * (1.f + pen);
            if (ng < g_[nc]) { g_[nc] = ng; parent_[nc] = o.c; open.push({ng + h(ni, nj), nc}); }
        }
    }
    res.expanded = (uint64_t)expanded;
    if (!found) { finish(false); return; }
    std::vector<uint32_t> cells;
    for (uint32_t c = gc; c != UINT32_MAX; c = parent_[c]) cells.push_back(c);
    std::reverse(cells.begin(), cells.end());
    // string pulling on the coarse clearance: a leg is kept straight while every cell it crosses fits
    auto lineFits = [&](uint32_t a, uint32_t b) {
        const V3 pa = centre((int)(a % W), (int)(a / W)), pb = centre((int)(b % W), (int)(b / W));
        const float L = std::hypot(pb.x - pa.x, pb.z - pa.z);
        const int n = std::max(1, (int)std::ceil(L / (0.35f * kCell)));
        for (int k = 0; k <= n; ++k) {
            const float t = (float)k / n;
            int i, j;
            cellOf({pa.x + (pb.x - pa.x) * t, 0.f, pa.z + (pb.z - pa.z) * t}, i, j);
            const float c = clr_[(size_t)j * W + i];
            if (c < need + 0.25f && c < clr_[a] - 0.01f) return false;   // never tighter than need (start: than the start)
        }
        return true;
    };
    std::vector<uint32_t> keep;
    size_t a = 0;
    keep.push_back(cells[0]);
    while (a + 1 < cells.size()) {
        size_t b = a + 1;
        // farthest visible (bounded look-ahead keeps it cheap)
        for (size_t c = std::min(cells.size() - 1, a + 400); c > a + 1; --c)
            if (lineFits(cells[a], cells[c])) { b = c; break; }
        keep.push_back(cells[b]);
        a = b;
    }
    for (size_t k = 1; k < keep.size(); ++k) {
        V3 p = centre((int)(keep[k] % W), (int)(keep[k] / W));
        if (k + 1 == keep.size() && std::hypot(to.x - p.x, to.z - p.z) < 1.0f && clearanceAt(at, job.x0, job.z0, job.tileSize, to.x, to.z, need) >= r) p = to;
        p.y = groundAt(at, p.x, p.z);
        out.push_back(p);
    }
    if (out.empty()) out.push_back({to.x, groundAt(at, to.x, to.z), to.z});
    finish(true);
}

} // namespace ttz::game
