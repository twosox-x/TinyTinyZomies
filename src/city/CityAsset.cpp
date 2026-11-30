#include "city/CityAsset.h"

#include <SDL3/SDL.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>
#include <cstdio>
#include <cstdlib>

namespace ttz {

bool readFileBytes(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? (size_t)n : 0);
    bool ok = n <= 0 || std::fread(out.data(), 1, out.size(), f) == out.size();
    std::fclose(f);
    return ok;
}

std::string CityAsset::tilePath(int i, int j) const {
    char name[64];
    std::snprintf(name, sizeof(name), "/tiles/%d_%d.bin", i, j);
    return dir_ + name;
}

// Every upward-facing quad (normal y >= 0.7, like the bake's stampQuads) of the tile's LOD0 mesh that reaches beyond the
// tile is sampled every 0.25 m; samples outside the tile are kept, max y per 0.5 m world cell (foliage / water skipped).
void CityAsset::computeSeamSpill(TileCPU& t, float tx0, float tz0, float ts) const {
    t.seamSpill.clear();
    const CityMesh& m = t.lod[0];
    if (!m.idx.empty() || m.verts.size() < 4) return;
    const float sxz = m.scaleXZ, sy = m.scaleY;
    std::unordered_map<uint64_t, float> cells;
    const float c = 0.5f;
    for (size_t q = 0; q + 3 < m.verts.size(); q += 4) {
        const CityVertex& v0 = m.verts[q];
        if (v0.ny < 89) continue;   // 0.7 * 127
        if (v0.mat < materials.size() && (materials[v0.mat].flags & (MAT_FOLIAGE | MAT_WATER))) continue;
        // the bake's own classes (bake.js FOLIAGE: leaves, crowns, hedges never block; WATERM)
        if (v0.mat == 133 || v0.mat == 134 || v0.mat == 155 || v0.mat == 14 || v0.mat == 10 || v0.mat == 152 || v0.mat == 206) continue;
        const CityVertex& v1 = m.verts[q + 1];
        const CityVertex& v3 = m.verts[q + 3];
        const float ax = m.origin[0] + v0.x * sxz, ay = m.origin[1] + v0.y * sy, az = m.origin[2] + v0.z * sxz;
        const float ex = (v1.x - v0.x) * sxz, ey = (v1.y - v0.y) * sy, ez = (v1.z - v0.z) * sxz;
        const float fx = (v3.x - v0.x) * sxz, fy = (v3.y - v0.y) * sy, fz = (v3.z - v0.z) * sxz;
        const float minx = ax + std::min({0.f, ex, fx, ex + fx}), maxx = ax + std::max({0.f, ex, fx, ex + fx});
        const float minz = az + std::min({0.f, ez, fz, ez + fz}), maxz = az + std::max({0.f, ez, fz, ez + fz});
        if (minx >= tx0 && maxx < tx0 + ts && minz >= tz0 && maxz < tz0 + ts) continue;   // all inside: the tile's own HGT0
        if (ay + std::max({0.f, ey, fy, ey + fy}) < 1.0f) continue;   // ground level (roads, sidewalks, lawns): the neighbour's own
        const float le = std::hypot(ex, ez), lf = std::hypot(fx, fz);
        const int nu = std::max(1, (int)std::ceil(le / 0.25f)), nv = std::max(1, (int)std::ceil(lf / 0.25f));
        // samples 0.1 m inside the quad's edges: the quantised mesh puts a wall line a hair either side of a 0.5 m cell
        // border, so edge samples could raise the street cell next to a facade (over-fill vs the baked grid)
        const float ds = le > 0.25f ? 0.1f / le : 0.f, du = lf > 0.25f ? 0.1f / lf : 0.f;
        for (int a = 0; a <= nu; ++a)
            for (int b = 0; b <= nv; ++b) {
                const float s = ds + (1.f - 2.f * ds) * (float)a / nu, u = du + (1.f - 2.f * du) * (float)b / nv;
                const float x = ax + ex * s + fx * u, z = az + ez * s + fz * u, y = ay + ey * s + fy * u;
                if (x >= tx0 && x < tx0 + ts && z >= tz0 && z < tz0 + ts) continue;
                const int64_t gi = (int64_t)std::floor(x / c), gj = (int64_t)std::floor(z / c);
                const uint64_t key = ((uint64_t)(uint32_t)(int32_t)gi << 32) | (uint32_t)(int32_t)gj;
                auto it = cells.find(key);
                if (it == cells.end()) cells.emplace(key, y); else if (y > it->second) it->second = y;
            }
    }
    t.seamSpill.reserve(cells.size() * 3);
    for (const auto& [key, y] : cells) {
        const int32_t gi = (int32_t)(uint32_t)(key >> 32), gj = (int32_t)(uint32_t)(key & 0xFFFFFFFFu);
        t.seamSpill.push_back(((float)gi + 0.5f) * c);
        t.seamSpill.push_back(((float)gj + 0.5f) * c);
        t.seamSpill.push_back(y);
    }
}

bool CityAsset::decodeTileNow(int i, int j, TileCPU& out) const {
    out = TileCPU{};
    out.i = i;
    out.j = j;
    if (i < 0 || j < 0 || i >= ni || j >= nj || !tilePresent[(size_t)j * ni + i]) return false;
    auto t0 = std::chrono::steady_clock::now();
    std::vector<uint8_t> bytes;
    if (!readFileBytes(tilePath(i, j), bytes)) return false;
    out.fileBytes = bytes.size();
    out.ok = decodeTileBytes(bytes, out);
    if (out.ok && !seamStamped) {   // old bake only (city.json without collision.seamSpill)
        const auto ts0 = std::chrono::steady_clock::now();
        computeSeamSpill(out, x0 + i * tileSize, z0 + j * tileSize, tileSize);
        out.spillMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts0).count();
    }
    out.decodeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!out.ok) SDL_Log("city: failed to decode tile %d_%d", i, j);
    return out.ok;
}

void CityAsset::start() {
    if (running_) return;
    quit_ = false;
    running_ = true;
    thread_ = std::thread([this] {
        for (;;) {
            std::pair<int, int> job;
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait(lk, [&] { return quit_ || !queue_.empty(); });
                if (quit_) return;
                job = queue_.front();
                queue_.pop_front();
            }
            TileCPU t;
            decodeTileNow(job.first, job.second, t);   // failures are delivered too (ok = false), so the caller stops waiting
            std::lock_guard<std::mutex> lk(m_);
            done_.push_back(std::move(t));
        }
    });
}

void CityAsset::stop() {
    if (!running_) return;
    {
        std::lock_guard<std::mutex> lk(m_);
        quit_ = true;
        queue_.clear();
    }
    cv_.notify_all();
    thread_.join();
    running_ = false;
    done_.clear();
}

void CityAsset::request(int i, int j) {
    {
        std::lock_guard<std::mutex> lk(m_);
        queue_.emplace_back(i, j);
    }
    cv_.notify_one();
}

std::vector<std::pair<int, int>> CityAsset::cancelQueued() {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<std::pair<int, int>> out(queue_.begin(), queue_.end());
    queue_.clear();
    return out;
}

size_t CityAsset::queued() {
    std::lock_guard<std::mutex> lk(m_);
    return queue_.size();
}

bool CityAsset::pop(TileCPU& out) {
    std::lock_guard<std::mutex> lk(m_);
    if (done_.empty()) return false;
    out = std::move(done_.front());
    done_.pop_front();
    return true;
}

} // namespace ttz
