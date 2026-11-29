#pragma once
// Giant navigation (G1): per-tier coarse-grid pathfinding on the baked city, independent of the soldiers' NavGrid (which
// only covers the simulation window and is stamped with cars).
//
// Source: the baked tiles' 0.5 m HGT0 collision grid (heights + flags), decoded on demand (tiles around a query; the
// HGT0 section is cheap next to the meshes, CityAsset::decodeTileNow). A 0.5 m cell is SOLID for a giant when it is a
// building (CELL_BUILDING, or raised > kSolidRise above the street level around it and not vegetation / a vehicle),
// or water. Cars, zombies, props, trees, fences and player walls never block a giant (G2 shoves, G3 smashes).
// Coarse grid: 1 m cells (kCell); a coarse cell is blocked when any of its 4 fine cells is solid. Clearance = exact
// Euclidean distance (Felzenszwalb) from the coarse cell centre to the nearest blocked cell's square, computed per query
// over the query's box; a tier may stand on a cell whose clearance >= its footprint radius (+ kMargin). So a Colossus
// only walks the wide avenues / plazas / parks, a Hulk fits every street.
// A*: 8-connected, octile heuristic, extra cost near the clearance limit (paths keep to the middle of the street);
// path smoothing: line-of-sight string pulling on the tier's walkable cells; steering (GiantSystem) follows it with a
// bounded yaw rate.
// Penetration (tests): footprint circle vs the fine solid cells (penetration() = how far the circle reaches into the
// nearest solid cell square, 0 = clear).
#include "game/GameTypes.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace ttz { class CityAsset; }

namespace ttz::game {

class GiantNav {
public:
    static constexpr float kCell = 1.0f;        // coarse cell (m)
    static constexpr float kMargin = 0.5f;      // m kept on top of the footprint radius
    static constexpr float kSolidRise = 2.0f;   // m above the local street level: solid (walls of a building the bake did not flag)
    static constexpr int kMaxExpand = 600000;   // A* node budget per query

    void setCity(const CityAsset* city) { city_ = city; }
    bool ready() const { return city_ != nullptr; }

    // Plan from -> to for a footprint radius r. out = smoothed waypoints (world, y = ground), excluding `from`.
    // `to` is moved to the nearest cell where the giant fits (within max(40, 4 r) m) when it does not fit there.
    // Returns false when no route exists (out then holds a straight fallback towards to, never into a building).
    bool plan(V3 from, V3 to, float r, std::vector<V3>& out);
    // Ground height (street level) at x z (0 outside the city / unloaded).
    float ground(float x, float z);
    // How far a footprint circle of radius r at (x, z) reaches into building / water cells (0 = clear).
    float penetration(float x, float z, float r);
    // Clearance (m) at a point: distance to the nearest solid fine cell square (capped at cap).
    float clearance(float x, float z, float cap = 16.f);
    // The giant fits at (x, z): clearance >= r.
    bool fits(float x, float z, float r) { return clearance(x, z, r + 1.f) >= r; }
    // Straight segment a -> b keeps the circle r clear of solid cells (sampled every 0.5 m).
    bool segmentClear(V3 a, V3 b, float r);
    // Nearest point within maxR where a footprint r fits (ring search on fine cells).
    bool nearestFit(V3 p, float r, float maxR, V3& out);

    struct Stats { uint64_t queries = 0, failed = 0, expanded = 0, tilesLoaded = 0; double lastMs = 0, maxMs = 0, tileMs = 0; };
    const Stats& stats() const { return st_; }

private:
    struct Tile {
        int gw = 0, gh = 0;
        float gx0 = 0, gz0 = 0, cell = 0.5f;
        std::vector<uint8_t> solid;     // per fine cell
        std::vector<float> ground;      // per fine cell: street level (m)
        bool ok = false;
    };
    const CityAsset* city_ = nullptr;
    std::unordered_map<int, Tile> tiles_;   // key ti + tj * 4096
    Stats st_;
    const Tile* tileAt(float x, float z);   // loads on demand; null outside the city
    int solidAt(float x, float z);          // 1 solid, 0 free, -1 outside / no tile (treated as solid)
    // query scratch
    std::vector<float> clr_, g_;
    std::vector<uint32_t> parent_;
    std::vector<uint8_t> closed_;
};

} // namespace ttz::game
