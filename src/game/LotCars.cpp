// Owner R19 #7: parked cars baked into the tile mesh (parking lots, driveways). See LotCars.h.
#include "game/LotCars.h"

#include "city/CityAsset.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <unordered_map>

namespace ttz::game {

void LotCars::addTile(const TileCPU& t, const std::vector<CityMaterial>& mats) {
    const int key = t.i | (t.j << 16);
    if (std::find(tiles_.begin(), tiles_.end(), key) != tiles_.end()) return;
    tiles_.push_back(key);
    const std::shared_ptr<const std::vector<Car>> cars =
        t.derived ? std::static_pointer_cast<const std::vector<Car>>(t.derived) : scan(t, mats);
    cars_.insert(cars_.end(), cars->begin(), cars->end());
}

std::shared_ptr<const std::vector<LotCars::Car>> LotCars::scan(const TileCPU& t, const std::vector<CityMaterial>& mats) {
    auto out = std::make_shared<std::vector<Car>>();
    std::vector<Car>& cars_ = *out;
    const CityMesh& M = t.lod[0];
    if (!t.ok || !M.idx.empty() || M.verts.size() < (size_t)M.quads * 4) return out;   // implicit quad lists only (the bake's)
    std::vector<uint8_t> veh(256, 0);
    for (size_t m = 0; m < mats.size() && m < 256; ++m) veh[m] = mats[m].name.rfind("VEH_", 0) == 0 ? 1 : 0;
    struct Box { float a[3], b[3]; };
    std::vector<Box> q;
    for (uint32_t k = 0; k < M.quads; ++k) {
        const CityVertex* v = &M.verts[(size_t)k * 4];
        if (!veh[v[0].mat]) continue;
        Box b{{1e9f, 1e9f, 1e9f}, {-1e9f, -1e9f, -1e9f}};
        for (int c = 0; c < 4; ++c) {
            const float p[3] = {M.origin[0] + v[c].x * M.scaleXZ, M.origin[1] + v[c].y * M.scaleY, M.origin[2] + v[c].z * M.scaleXZ};
            for (int d = 0; d < 3; ++d) { b.a[d] = std::min(b.a[d], p[d]); b.b[d] = std::max(b.b[d], p[d]); }
        }
        q.push_back(b);
    }
    if (q.empty()) return out;
    // union-find on AABBs closer than 8 cm (wheels sit inside their arches), 1 m hash grid
    std::vector<int> par(q.size());
    std::iota(par.begin(), par.end(), 0);
    auto find = [&](int i) { while (par[(size_t)i] != i) i = par[(size_t)i] = par[(size_t)par[(size_t)i]]; return i; };
    std::unordered_map<int64_t, std::vector<int>> grid;
    constexpr float tol = 0.08f;
    for (int i = 0; i < (int)q.size(); ++i) {
        const Box& A = q[(size_t)i];
        for (int x = (int)std::floor(A.a[0]); x <= (int)std::floor(A.b[0]); ++x)
            for (int z = (int)std::floor(A.a[2]); z <= (int)std::floor(A.b[2]); ++z) {
                std::vector<int>& l = grid[(int64_t)x * 1000003 + z];
                for (int j : l) {
                    const Box& B = q[(size_t)j];
                    bool o = true;
                    for (int d = 0; d < 3 && o; ++d) o = A.a[d] <= B.b[d] + tol && B.a[d] <= A.b[d] + tol;
                    if (o) par[(size_t)find(i)] = find(j);
                }
                l.push_back(i);
            }
    }
    std::unordered_map<int, Box> cl;
    for (int i = 0; i < (int)q.size(); ++i) {
        const int r = find(i);
        auto it = cl.find(r);
        if (it == cl.end()) { cl[r] = q[(size_t)i]; continue; }
        for (int d = 0; d < 3; ++d) { it->second.a[d] = std::min(it->second.a[d], q[(size_t)i].a[d]); it->second.b[d] = std::max(it->second.b[d], q[(size_t)i].b[d]); }
    }
    for (const auto& [r, b] : cl) {
        const float ex = b.b[0] - b.a[0], ez = b.b[2] - b.a[2], ey = b.b[1] - b.a[1];
        const float lo = std::min(ex, ez), hi = std::max(ex, ez);
        if (hi < 2.5f || hi > 9.f || lo < 1.2f || ey < 0.9f || ey > 4.f) continue;   // car / van / pickup sized (any yaw)
        Car c;
        c.cx = 0.5f * (b.a[0] + b.b[0]); c.cz = 0.5f * (b.a[2] + b.b[2]);
        c.hx = 0.5f * ex; c.hz = 0.5f * ez; c.y = b.a[1]; c.top = b.b[1];
        cars_.push_back(c);
    }
    return out;
}

int LotCars::at(float x, float z, float maxR) const {
    int best = -1;
    float bd = maxR;
    for (int k = 0; k < (int)cars_.size(); ++k) {
        const Car& c = cars_[(size_t)k];
        const float d = std::hypot(std::max(0.f, std::fabs(x - c.cx) - c.hx), std::max(0.f, std::fabs(z - c.cz) - c.hz));
        if (d <= bd) { bd = d; best = k; }
    }
    return best;
}

} // namespace ttz::game
