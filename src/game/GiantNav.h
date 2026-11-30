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
// Tile cache (release: no frame spikes, bounded memory): tiles are decoded on a small worker thread (the CityAsset /
// CitySimWindow pattern; the codebase has no job system), never on the game tick. A tile that is not resident yet reads
// as solid; callers ask require(box) first (it requests what is missing) and wait: plan() returns Pending until every
// tile of its search box is resident (the giant keeps its last path or stands), GiantSystem does not move or place a
// giant whose surroundings are not resident. beginTick() takes the decoded tiles and evicts least-recently-used tiles
// over budgetBytes; a tile touched in this or the previous tick (a giant's surroundings, its path, the sim window) is
// never evicted. Resident tile: 64 KB solid mask + 128 KB ground (cm).
#include "game/GameTypes.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ttz { class CityAsset; }

namespace ttz::game {

class GiantNav {
public:
    // one baked tile's 0.5 m grid as giants see it (immutable once decoded; shared with search jobs on the worker)
    struct Tile {
        int gw = 0, gh = 0;
        float gx0 = 0, gz0 = 0, cell = 0.5f;
        std::vector<uint8_t> solid;     // per fine cell
        std::vector<int16_t> groundCm;  // per fine cell: street level (cm)
        static constexpr int kBlock = 8;   // cells per block side (4 m)
        std::vector<uint8_t> block;     // per block: any solid cell in it
        bool ok = false;
        double decodeMs = 0;
        size_t bytes() const { return solid.size() + block.size() + groundCm.size() * sizeof(int16_t); }
    };
    static constexpr float kCell = 1.0f;        // coarse cell (m)
    static constexpr float kMargin = 0.5f;      // m kept on top of the footprint radius
    static constexpr float kSolidRise = 2.0f;   // m above the local street level: solid (walls of a building the bake did not flag)
    static constexpr int kMaxExpand = 600000;
    static constexpr int kMaxEvictPerTick = 4;  // LRU evictions per tick (a budget drop frees a few tiles per tick, no spike)   // A* node budget per query

    GiantNav() = default;
    ~GiantNav();
    GiantNav(const GiantNav&) = delete;
    GiantNav& operator=(const GiantNav&) = delete;
    void setCity(const CityAsset* city);   // starts the decode worker
    bool ready() const { return city_ != nullptr; }
    size_t budgetBytes = 16u << 20;
    bool syncDebug = false;
    bool holdDelivery = false;               // TEST HOOK (`giant navhold on`): decoded tiles wait (a deterministic 'not resident yet' window)                  // TEST HOOK (`giant navsync on`): blocking loads + searches on the game tick          // resident tile budget (UNAPPROVED; tiles in use may exceed it)

    // Main thread, once per game tick before any query: decoded tiles become resident, LRU eviction over the budget.
    void beginTick();
    // True when every tile overlapping the box is resident (tiles outside the city count as resident); requests the
    // missing ones from the worker and marks all of them in use this tick.
    bool require(float x0, float z0, float x1, float z1);
    // Synchronous load of the box (debug verbs only: blocks on the decode).
    void loadNow(float x0, float z0, float x1, float z1);

    // Plan from -> to for a footprint radius r. out = smoothed waypoints (world, y = ground), excluding `from`.
    // `to` is moved to the nearest cell where the giant fits (within max(40, 4 r) m) when it does not fit there.
    // Asynchronous: the first call queues the tiles of the search box, then the search, both on the worker, and returns
    // Pending; ask again every tick with the same requester / goal / radius: Ok (out = path) or NoRoute once it is done.
    // A result for a different goal or radius is dropped and a new search queued. The game tick never runs a search.
    enum class Plan : uint8_t { Ok, NoRoute, Pending };
    Plan plan(uint32_t requester, V3 from, V3 to, float r, std::vector<V3>& out);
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

    // maxMs / lastMs: search CPU on the worker; tileMs: worker decode total (the game tick runs neither)
    struct Stats { uint64_t queries = 0, failed = 0, pending = 0, expanded = 0, tilesLoaded = 0, tilesEvicted = 0, tilesResident = 0;
                   double lastMs = 0, maxMs = 0, tileMs = 0, tileMaxMs = 0, cacheBytes = 0, cacheMaxBytes = 0; };
    const Stats& stats() const { return st_; }

private:
    enum class TileState : uint8_t { Pending, Resident, Absent };
    struct Entry { TileState state = TileState::Pending; uint32_t lastUse = 0; std::shared_ptr<const Tile> tile; };
    // a search handed to the worker: its inputs and shared references to the (immutable) tiles of its box
    struct PlanJob {
        uint32_t requester = 0; V3 from, to; float r = 0.f;
        float bx0 = 0, bz0 = 0, bx1 = 0, bz1 = 0, x0 = 0, z0 = 0, tileSize = 128.f;
        std::unordered_map<int, std::shared_ptr<const Tile>> tiles;
    };
    struct PlanResult { uint32_t requester = 0; V3 from, to; float r = 0.f; bool found = false; std::vector<V3> path; uint64_t expanded = 0; double ms = 0; };
    struct PlanScratch { std::vector<float> clr, g; std::vector<uint32_t> parent; std::vector<uint8_t> closed; };
    static void compute(const PlanJob& job, PlanScratch& S, PlanResult& res);   // worker thread
    const CityAsset* city_ = nullptr;
    std::unordered_map<int, Entry> tiles_;               // key ti + tj * 4096 (Pending / Resident / Absent)
    std::unordered_map<uint32_t, PlanResult> results_;   // finished searches by requester (main thread)
    std::unordered_set<uint32_t> inflight_;              // requesters with a search queued / running
    uint32_t stamp_ = 1;
    Stats st_;
    const Tile* tileAt(float x, float z);   // resident tile (marks it in use) or null (requests it; outside: null)
    int tileKey(int ti, int tj) const { return ti + tj * 4096; }
    void request(int ti, int tj);           // Pending + queued for the worker (no-op when known)
    static bool decodeTile(const CityAsset& city, int ti, int tj, Tile& out);
    int solidAt(float x, float z);          // 1 solid, 0 free, -1 outside / no tile (treated as solid)
    // worker: tile decodes and searches
    std::thread worker_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<int> queue_;                                      // keys to decode
    std::vector<std::pair<int, std::shared_ptr<Tile>>> done_;   // decoded, waiting for beginTick
    std::deque<std::unique_ptr<PlanJob>> plans_;                 // searches to run (before decodes)
    std::vector<PlanResult> planDone_;                           // finished searches, waiting for beginTick
    PlanScratch scratch_;                                        // worker only
    PlanScratch syncScratch_;                                    // syncDebug searches (main thread)
    bool quit_ = false;
};

} // namespace ttz::game
