#pragma once
// [GUN HUMVEE ASSETS] R20 gun Humvee (docs/R20_APPROVED.md 1), App side drawing + CPU turret geometry. Implemented in
// VehiclesGame.cpp. Props humvee_gun_clean / humvee_gun_damaged / humvee_gun_wreck (assets/military/vehicles.*, from
// tools/r20_lab/gun_humvee_model.js via tools/convert_military.mjs): the plain Humvee's parts minus the roof hatch, plus
//   turret : parent body,   pivot = ringCentre (model space), traverse = rotate Y (turretYaw, relative to the body)
//   gun    : parent turret, pivot = trunnion (turret frame),  elevation = rotate X (gunPitch, negative = up)
// Vehicle frame: Y up, front +Z, left +X (GameVehicle yaw rotates +Z to (sin yaw, cos yaw)); turretYaw 0 = facing front.
#include "render/Math.h"

namespace ttz { class MilitaryRenderer; }

namespace ttz::game {

struct GameVehicle;

struct GunHumveeGeom {   // metres / radians; built-in values = vehicles.json "humvee_gun".turret (overwritten from it on load)
    V3 ringCentre{0.f, 1.85f, -0.2f};     // turret pivot, vehicle model space (body rest pose)
    V3 trunnion{0.f, 0.45f, 0.35f};       // gun pivot, turret frame (from ringCentre)
    V3 muzzle{0.f, -0.025f, 1.45f};       // gun frame (from the trunnion), bore = +Z
    V3 gunnerFeet{0.f, -0.55f, -0.2f};    // turret frame (from ringCentre)
    float gunMinPitch = -0.35f, gunMaxPitch = 0.18f;   // negative = up
    float rpm = 500.f;
    bool fromAssets = false;              // true once read from MilitaryLibrary::findVehicle("humvee_gun")
};
const GunHumveeGeom& gunHumveeGeom();

// Draws a gun Humvee like the plain one (same body rig / wheels / doors / airdrop canopies) with the turret rotated by
// turretYaw about the ring centre (relative to the body) and the gun by gunPitch (clamped to the limits) about the
// trunnion, slid back `recoil` metres along its bore. alpha = render interpolation between v.prev and v.cur (0..1).
void drawGunHumvee(MilitaryRenderer& mil, const GameVehicle& v, float alpha, float turretYaw, float gunPitch, float recoil);

// CPU only (headless-safe): world-space muzzle point and bore direction (unit) at the vehicle's current tick pose
// (v.cur: position, yaw, heave, pitch, roll), gunPitch clamped to the limits. Returns false when the turret is dead
// (wreck / hp <= 0) or the vehicle is still under its canopies; pos / dir are filled in either case.
bool gunMuzzleWorld(const GameVehicle& v, float turretYaw, float gunPitch, V3& pos, V3& dir);

} // namespace ttz::game
