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

const GiantNav::Tile* GiantNav::tileAt(float x, float z) {
    if (!city_) return nullptr;
    const int ti = (int)std::floor((x - city_->x0) / city_->tileSize), tj = (int)std::floor((z - city_->z0) / city_->tileSize);
    if (ti < 0 || tj < 0 || ti >= city_->ni || tj >= city_->nj) return nullptr;
    const int key = ti + tj * 4096;
    auto it = tiles_.find(key);
    if (it != tiles_.end()) return it->second.ok ? &it->second : nullptr;
    Tile& t = tiles_[key];
    if ((size_t)(ti + tj * city_->ni) < city_->tilePresent.size() && !city_->tilePresent[(size_t)ti + (size_t)tj * city_->ni]) return nullptr;
    const double t0 = nowMs();
    TileCPU c;
    if (city_->decodeTileNow(ti, tj, c) && c.gw > 0 && c.heightCm.size() == (size_t)c.gw * c.gh) {
        t.gw = c.gw; t.gh = c.gh; t.gx0 = c.gx0; t.gz0 = c.gz0; t.cell = c.gcell;
        const size_t n = (size_t)c.gw * c.gh;
        t.solid.resize(n); t.ground.resize(n);
        for (size_t k = 0; k < n; ++k) {
            const uint8_t f = c.flags[k];
            t.solid[k] = (f & (CELL_BUILDING | CELL_WATER)) ? 1 : 0;
            t.ground[k] = (f & CELL_BLOCKED) ? 0.f : std::max(0.f, c.heightCm[k] * 0.01f);
        }
        t.ok = true;
    }
    ++st_.tilesLoaded;
    st_.tileMs += nowMs() - t0;
    return t.ok ? &t : nullptr;
}

int GiantNav::solidAt(float x, float z) {
    const Tile* t = tileAt(x, z);
    if (!t) return -1;
    const int i = (int)std::floor((x - t->gx0) / t->cell), j = (int)std::floor((z - t->gz0) / t->cell);
    if (i < 0 || j < 0 || i >= t->gw || j >= t->gh) return -1;
    return t->solid[(size_t)j * t->gw + i];
}

float GiantNav::ground(float x, float z) {
    const Tile* t = tileAt(x, z);
    if (!t) return 0.f;
    const int i = std::clamp((int)std::floor((x - t->gx0) / t->cell), 0, t->gw - 1), j = std::clamp((int)std::floor((z - t->gz0) / t->cell), 0, t->gh - 1);
    // street level: the lowest non-solid of the 3 x 3 cells (curbs, car roofs and props never lift a giant)
    float g = 1e9f;
    for (int dj = -1; dj <= 1; ++dj)
        for (int di = -1; di <= 1; ++di) {
            const int a = std::clamp(i + di, 0, t->gw - 1), b = std::clamp(j + dj, 0, t->gh - 1);
            const size_t k = (size_t)b * t->gw + a;
            if (!t->solid[k]) g = std::min(g, t->ground[k]);
        }
    return g > 1e8f ? 0.f : std::min(g, 0.3f);
}

float GiantNav::clearance(float x, float z, float cap) {
    const float c = 0.5f;   // fine cell
    const int n = (int)std::ceil(cap / c) + 1;
    float best = cap * cap;
    const Tile* t = nullptr;
    for (int dj = -n; dj <= n; ++dj)
        for (int di = -n; di <= n; ++di) {
            // fine cell centre near (x, z)
            const float cx = (std::floor(x / c) + di + 0.5f) * c, cz = (std::floor(z / c) + dj + 0.5f) * c;
            const float ex = std::max(0.f, std::fabs(cx - x) - 0.5f * c), ez = std::max(0.f, std::fabs(cz - z) - 0.5f * c);
            const float d2 = ex * ex + ez * ez;
            if (d2 >= best) continue;
            if (!t || cx < t->gx0 || cz < t->gz0 || cx >= t->gx0 + t->gw * t->cell || cz >= t->gz0 + t->gh * t->cell) t = tileAt(cx, cz);
            int s;
            if (!t) s = -1;
            else {
                const int i = (int)std::floor((cx - t->gx0) / t->cell), j = (int)std::floor((cz - t->gz0) / t->cell);
                s = (i < 0 || j < 0 || i >= t->gw || j >= t->gh) ? -1 : t->solid[(size_t)j * t->gw + i];
            }
            if (s != 0) best = d2;
        }
    return std::sqrt(best);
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

bool GiantNav::plan(V3 from, V3 to, float r, std::vector<V3>& out) {
    out.clear();
    if (!city_) { out.push_back(to); return false; }
    const double t0 = nowMs();
    ++st_.queries;
    const float need = r + kMargin;
    const float dist = std::hypot(to.x - from.x, to.z - from.z);
    const float pad = std::clamp(dist * 0.35f, 48.f, 256.f) + need;
    float bx0 = std::min(from.x, to.x) - pad, bz0 = std::min(from.z, to.z) - pad;
    float bx1 = std::max(from.x, to.x) + pad, bz1 = std::max(from.z, to.z) + pad;
    bx0 = std::max(bx0, city_->x0); bz0 = std::max(bz0, city_->z0); bx1 = std::min(bx1, city_->x1); bz1 = std::min(bz1, city_->z1);
    bx0 = std::floor(bx0); bz0 = std::floor(bz0);
    const int W = std::max(2, (int)std::ceil((bx1 - bx0) / kCell)), H = std::max(2, (int)std::ceil((bz1 - bz0) / kCell));
    const size_t N = (size_t)W * H;
    // blocked coarse cells (any of the 2 x 2 fine cells solid / outside) -> squared EDT
    clr_.assign(N, 0.f);
    {
        std::vector<float> f(std::max(W, H)), d(std::max(W, H)), z(std::max(W, H) + 1);
        std::vector<int> v(std::max(W, H));
        const float INF = 1e12f;
        for (int j = 0; j < H; ++j)
            for (int i = 0; i < W; ++i) {
                const float x = bx0 + i * kCell, zz = bz0 + j * kCell;
                bool b = false;
                for (int q = 0; q < 4 && !b; ++q) b = solidAt(x + 0.25f + 0.5f * (q & 1), zz + 0.25f + 0.5f * (q >> 1)) != 0;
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
    if (clr_[(size_t)gj * W + gi] < need && !nearestCell(gi, gj, std::max(40.f, 4.f * r), need, gi, gj)) {
        ++st_.failed;
        st_.lastMs = nowMs() - t0; st_.maxMs = std::max(st_.maxMs, st_.lastMs);
        return false;
    }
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
    st_.expanded += (uint64_t)expanded;
    if (!found) {
        ++st_.failed;
        st_.lastMs = nowMs() - t0; st_.maxMs = std::max(st_.maxMs, st_.lastMs);
        return false;
    }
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
        if (k + 1 == keep.size() && std::hypot(to.x - p.x, to.z - p.z) < 1.0f && clearance(to.x, to.z, need) >= r) p = to;
        p.y = ground(p.x, p.z);
        out.push_back(p);
    }
    if (out.empty()) out.push_back({to.x, ground(to.x, to.z), to.z});
    st_.lastMs = nowMs() - t0; st_.maxMs = std::max(st_.maxMs, st_.lastMs);
    return true;
}

} // namespace ttz::game
