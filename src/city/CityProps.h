#pragma once
// [VEHICLES HOOK] Owner feedback r18 #1: knockable street furniture (lamps, signs, hydrants, bins, benches, meters ...).
//
//  - The baked props are kind-1 instances of the city tiles (CityAsset::props types, drawn by CityRenderer). Each one
//    blocks movement through one 0.5 m HGT0 sample at its base raised to ground + 1 m (tools/city_lab/bake heightGrid),
//    which lands in one 0.75 m cell of the simulation window grid (CityVehicles base heights -> zombie obstacle grid,
//    soldier NavGrid via Fortifications::navRows, Humvee footprint test via the NavGrid).
//  - State lives here on the CPU, keyed by tile + instance index (registerTile from the renderer's tile uploads, like
//    CityVehicles): a knocked prop stays down when its tile is evicted and re-uploaded, or the window moves away and back.
//  - knock(): the prop tips over along the push direction (about its base, ~0.4-0.8 s with a little slide; light
//    bins / bags slide further) and lies on the ground (drawn rotated by CityRenderer); its blocking cell becomes ground
//    (CityVehicles::addGroundPatch: persistent, rows re-uploaded -> NavGrid patch); a fallen street lamp stops lighting
//    (lamp grid rebuilt, nearestLamps skips it). A debris event is queued for the FX layer (takeFx: dust + bits).
#include "city/CityAsset.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace ttz {

class CityVehicles;

// What a prop is made of (the caller picks the impact sound: metal clang / plastic thud / wood crack / glass).
enum class PropMaterial : uint8_t { Metal = 0, Plastic = 1, Wood = 2, Glass = 3, Soft = 4 };

struct CityPropType {
    std::string name;                       // city.json props.types[].name ("lamp", "hydrant", "trashNYC" ...)
    bool knockable = false;
    PropMaterial material = PropMaterial::Metal;
    float bmin[3] = {-0.2f, 0, -0.2f}, bmax[3] = {0.2f, 1, 0.2f};   // model bounds (props lod0)
};

struct CityProp {
    float x, y, z;                          // baked origin (base)
    float q[4];                             // baked rotation
    float yaw;                              // baked yaw (local X = (cos, -sin))
    float cellX, cellZ, top;                // blocking HGT0 sample centre and its baked top (top < -1e8: none)
    uint16_t type;
    bool down = false;
    // fall (valid while down): direction, progress 0..1, slide distance; rendered pose below
    float dirX = 0, dirZ = 1, t = 0, dur = 0.6f, slide = 0, lift = 0;
    float rp[3], rq[4];                     // render pose (origin, rotation) when down
};

struct CityPropFx { float x, y, z, dirX, dirZ, length; PropMaterial material; };

class CityProps {
public:
    void init(const CityAsset& city);       // types (names, materials, model bounds)
    void setVehicles(CityVehicles* v) { vehicles_ = v; }
    void clear();
    // Props (kind 1) of a tile; tiles already known are ignored (state persists). Tile height grid for the blocking cell.
    void registerTile(int key, const std::vector<CityInstance>& instances, const TileCPU& tile);

    // ---- gameplay API
    // Nearest standing knockable prop whose ground box is within r of (x, z); UINT32_MAX: none.
    uint32_t propAt(float x, float z, float r, bool any = false) const;   // [GIANTS HOOK] any: also trees / kiosks / trucks
    // Knock prop `id` over along (dirX, dirZ) at `speed` m/s (falls / slides, debris FX, blocking cell cleared,
    // persistent). False: unknown, not knockable or already down.
    bool knock(uint32_t id, float dirX, float dirZ, float speed, bool force = false);   // [GIANTS HOOK] force: any prop
    bool knockable(uint32_t id) const { return id < all_.size() && types_[all_[id].type].knockable; }
    bool isDown(uint32_t id) const { return id < all_.size() && all_[id].down; }
    const std::string& name(uint32_t id) const;            // type name ("" if unknown)
    PropMaterial material(uint32_t id) const;
    float height(uint32_t id) const;                        // model height (m)
    // Ground box {cx, cz, hx, hz, yaw} of a prop (standing pose).
    void groundBox(uint32_t id, float& cx, float& cz, float& hx, float& hz, float& yaw) const;
    const CityProp& prop(uint32_t id) const { return all_[id]; }
    uint32_t count() const { return (uint32_t)all_.size(); }
    uint32_t downCount() const { return down_; }
    const CityPropType& type(uint32_t id) const { return types_[all_[id].type]; }

    // ---- per frame: fall animation (dt = simulated seconds)
    void update(float dt);
    // Debris events since the last call (FX layer: VehiclesGame drawVehicles -> MilitaryRenderer::fxKnock).
    std::vector<CityPropFx> takeFx() { std::vector<CityPropFx> o; o.swap(fx_); return o; }

    // ---- rendering (CityRenderer)
    // The props of tile `key`: first instance index they correspond to and count; null if unknown / none down.
    const CityProp* tileDown(int key, uint32_t& instFirst, uint32_t& count) const;
    uint64_t serial() const { return serial_; }             // bumped on every knock (lamp grid)

private:
    struct Tile { uint32_t first, count, instFirst, down; };
    std::vector<CityPropType> types_;
    std::vector<CityProp> all_;
    std::unordered_map<int, Tile> tiles_;
    std::unordered_map<int64_t, std::vector<uint32_t>> grid_;   // 8 m buckets -> props
    std::vector<uint32_t> falling_;
    std::vector<int> propTile_;                                // prop -> tile key
    std::vector<CityPropFx> fx_;
    CityVehicles* vehicles_ = nullptr;
    uint32_t down_ = 0;
    uint64_t serial_ = 0;
    static int64_t bucket(int bx, int bz) { return ((int64_t)bx << 32) ^ (int64_t)(uint32_t)bz; }
    void pose(CityProp& p) const;
};

} // namespace ttz
