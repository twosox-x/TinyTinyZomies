#pragma once
// Humvee motion (GAME_DESIGN.md §14f): faithful C++ port of the approved Vehicle Lab code
// (tools/vehicle_lab/humvee_motion.js: makeHumveeSim, humveeAirdrop, doorAngle). Pure CPU, deterministic.
// Axes: Y up, front = +Z, model's left = +X, metres, radians, seconds.
//   VehicleSim       per-wheel spring-damper suspension (3 DOF body: heave / pitch / roll) on a planar bicycle model,
//                    load transfer as exaggerated torques, soft angle clamps, fixed 1/240 s internal substeps.
//   humveeAirdrop    4-canopy airdrop sequence, pure function of t (freefall -> descent -> touchdown -> collapse -> done).
//   doorAngle        door easing with a small overshoot (open) / slam rebound (close).
// Internal state is kept in double precision so the numbers track the JS reference closely.
#include <cstdint>
#include <functional>

#include "render/Math.h"

namespace ttz::game {

struct VehicleSimParams {
    float wheelBase = 3.3f, track = 1.8f, wheelRadius = 0.45f, mass = 2400.f, cgHeight = 0.9f;
};
enum class DriveMode : uint8_t { Fast = 0, Quiet = 1 };
struct DriveInput {
    float throttle = 0, brake = 0, steer = 0;   // throttle / brake 0..1; steer -1..1, +1 = turn left (yaw increases)
    float reverse = 0;                          // 0..1: reverse gear (game extension, not in the JS lab: 0 = the lab path)
};
struct WheelState {
    float compression = 0;   // spring compression from the free length (static = m g / 4k)
    float travel = 0;        // 0 at rest, + = pushed up into the arch (body frame)
    float spin = 0;          // accumulated rolling angle (rad)
    float steer = 0;         // wheel steer angle (rad, Ackermann on the front axle)
    float contactY = 0;      // ground contact height under the tyre
    float centerY = 0;       // world height of the wheel centre
    float x = 0, z = 0;      // local mount position (x = +left, z = +front)
    bool grounded = true;
};
using GroundFn = std::function<float(float, float)>;   // ground height at world (x, z)

class VehicleSim {
public:
    void init(const VehicleSimParams&);
    void reset(V3 pos, float yaw, const GroundFn& ground);
    void step(float dt, const DriveInput&, DriveMode, const GroundFn& ground);
    // external kick (e.g. airdrop touchdown): body velocities; vy m/s (negative = down), pitch / roll rates rad/s
    void impulse(float vy, float pitchRate, float rollRate);
    void setSpeed(float v);   // external (collision stop / ram slowdown); clamped >= 0

    float topSpeed(DriveMode) const;   // target-mode vmax (m/s)
    DriveMode mode() const { return mode_; }
    const VehicleSimParams& params() const { return geo_; }

    V3 pos;                    // x, z = vehicle origin; y = mean ground contact height
    float yaw = 0, speed = 0, yawRate = 0, accel = 0, latAccel = 0;
    float heave = 0, pitch = 0, roll = 0;   // body (pitch + = nose up, roll + = left side up), JS conventions
    float time = 0;
    WheelState wheels[4];                   // FL, FR, RL, RR (FL = +X side, front = +Z)

    // Mode parameter set (MODES in the JS). The active set glides towards the target mode's set (no ride-height pop).
    struct ModeParams {
        double accel, vmax, brake, freq, zeta, exP, exR, latMax, steerRate, pitchMax, rollMax, travel;
    };
    static const ModeParams& modeParams(DriveMode);
    static constexpr float kMaxSteer = 0.5f;   // rad of front-wheel steer at |steer| = 1

private:
    void publish();
    double contactAt(const GroundFn& gh, double x, double z) const;
    void wheelXZ(int i, double& x, double& z) const;

    VehicleSimParams geo_;
    double wb_ = 3.3, tr_ = 1.8, r_ = 0.45, m_ = 2400, h_ = 0.9;
    double WX_[4] = {}, WZ_[4] = {};
    DriveMode mode_ = DriveMode::Fast;
    ModeParams P_{};
    // double-precision mirrors of the public planar state
    double px_ = 0, pz_ = 0, yaw_ = 0, speed_ = 0;
    // body state: Y = world height of the body datum, p = pitch, q = roll
    double Y_ = 0, vY_ = 0, p_ = 0, vp_ = 0, q_ = 0, vq_ = 0, steerA_ = 0, aLongF_ = 0;
    double contact_[4] = {};
    double spin_[4] = {};
};

struct AirdropChute {
    float deploy, inflate, collapse, dissolve;
    float canopy[12];   // military canopy-track frame (MILITARY_ANIMS.md 2.3): conf xyz, rot xyz, radial, height,
                        // grounded flag, visible flag, shear xz; pivot at the roof confluence point
};
struct AirdropState {
    V3 bodyPos;
    float bodyPitch, bodyRoll, bodyHeave, wheelTravel;
    int phase;   // 0 freefall 1 descent 2 touchdown 3 collapse 4 done
    float touchdownT, canopyGroundT, duration;
    float descentSpeed;   // m/s (0 outside the air phase)
    AirdropChute chutes[4];
    bool kickNow;   // first frame (1/30 s) after touchdown: apply kickVy/kickPitchRate/kickRollRate via VehicleSim::impulse
    float kickVy, kickPitchRate, kickRollRate;
};
AirdropState humveeAirdrop(float t, float dropHeight = 62.f, uint32_t seed = 0);
float doorAngle(float t, bool open, float amp = 1.2f);

}  // namespace ttz::game
