#pragma once
// Owner R19 #7: cars in parking lots, driveways and service yards. The City Lab bake keeps only the street traffic as
// vehicle instances (VEHI -> CityVehicles); every other parked car is part of the tile's building mesh (vehicle palette
// VEH_*, tools/city_lab/dev/vehicles_check.js) and of the height grid as a static BUILDING cell, so no Vehicle record
// exists for it and every "car at this point" lookup (CityVehicles::parkedAt) missed it: no "Take fuel", no siphoning.
// LotCars recovers them from the decoded tile meshes (vehicle-palette quads clustered into car-sized boxes, axis
// aligned) so fuel can be taken from them. They stay static scenery otherwise (no physics, no explosions, no clearing).
// Ids for FuelLogistics: kIdBit | index (CityVehicles indices never reach bit 31).
#include <cstdint>
#include <memory>
#include <vector>

namespace ttz {
struct TileCPU;
struct CityMaterial;
}

namespace ttz::game {

class LotCars {
public:
    static constexpr uint32_t kIdBit = 0x80000000u;
    struct Car { float cx = 0, cz = 0, hx = 0, hz = 0, y = 0, top = 0; bool drained = false; };
    void addTile(const TileCPU& t, const std::vector<CityMaterial>& mats);   // once per tile (ignored when known)
    // The cars of one tile (pure: any thread). addTile uses t.derived when it holds scan()'s result (R21: the sim
    // window's worker scans prefetched tiles; the main thread only appends them).
    static std::shared_ptr<const std::vector<Car>> scan(const TileCPU& t, const std::vector<CityMaterial>& mats);
    int at(float x, float z, float maxR) const;   // nearest car whose box is within maxR of (x, z); -1 none
    const Car& car(int k) const { return cars_[(size_t)k]; }
    Car& car(int k) { return cars_[(size_t)k]; }
    int size() const { return (int)cars_.size(); }
    static bool isLot(uint32_t vehicle) { return (vehicle & kIdBit) != 0; }
    static int index(uint32_t vehicle) { return (int)(vehicle & ~kIdBit); }

private:
    std::vector<Car> cars_;
    std::vector<int> tiles_;   // i | j << 16 of the tiles scanned
};

} // namespace ttz::game
