// Standalone runner for the VehicleSim self-test (no SDL / renderer):
//   g++ -std=c++20 -O2 -Wall -Wextra -Isrc tests/vehicle_sim_test.cpp src/game/VehicleSim.cpp src/game/VehicleSimTest.cpp
//     -o build/vehicle_sim_test && ./build/vehicle_sim_test
// With `--trace <dt> <seconds-throttle> <seconds-brake>` prints a CSV of t,speed,pitch,roll,heave (fast mode, flat ground,
// track 1.82) for the JS cross-check.
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "game/VehicleSim.h"

namespace ttz::game { int vehicleSimSelfTest(); }

int main(int argc, char** argv) {
    using namespace ttz::game;
    if (argc >= 5 && std::strcmp(argv[1], "--trace") == 0) {
        const double dt = 1.0 / std::atof(argv[2]), tThr = std::atof(argv[3]), tBrk = std::atof(argv[4]);
        VehicleSimParams g; g.track = 1.82f;
        VehicleSim s; s.init(g);
        const GroundFn flat = [](float, float) { return 0.f; };
        s.reset(ttz::V3{}, 0, flat);
        const int n1 = int(tThr / dt + 0.5), n2 = int(tBrk / dt + 0.5);
        for (int i = 0; i < n1 + n2; ++i) {
            DriveInput in;
            if (i < n1) { in.throttle = 1; in.steer = i * dt > 2 ? 0.5f : 0; } else in.brake = 1;
            s.step(float(dt), in, DriveMode::Fast, flat);
            std::printf("%.9g,%.9g,%.9g,%.9g,%.9g\n", (i + 1) * dt, s.speed, s.pitch, s.roll, s.heave);
        }
        return 0;
    }
    return vehicleSimSelfTest() ? 1 : 0;
}
