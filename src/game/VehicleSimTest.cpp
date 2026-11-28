// Self-test for game/VehicleSim (mirrors the suspension / airdrop / door parts of tools/vehicle_lab/test_motion.mjs).
#include <cmath>
#include <cstdio>

#include "game/VehicleSim.h"

namespace ttz::game {
namespace {

constexpr double RAD2DEG = 180.0 / 3.14159265358979323846;
int g_fails = 0;

void check(bool ok, const char* label, double val = NAN) {
    if (std::isnan(val)) std::printf("%s %s\n", ok ? "  PASS" : "  FAIL", label);
    else std::printf("%s %s: %.3f\n", ok ? "  PASS" : "  FAIL", label, val);
    if (!ok) ++g_fails;
}

const GroundFn kFlat = [](float, float) { return 0.f; };

VehicleSim makeSim() {
    VehicleSimParams g;
    g.track = 1.82f;   // as the JS self-test GEO
    VehicleSim s;
    s.init(g);
    s.reset(V3{}, 0, kFlat);
    return s;
}

bool finite(const VehicleSim& s) {
    float v[] = {s.pos.x, s.pos.y, s.pos.z, s.yaw, s.speed, s.heave, s.pitch, s.roll};
    for (float x : v) if (!std::isfinite(x)) return false;
    for (const WheelState& w : s.wheels)
        if (!std::isfinite(w.compression) || !std::isfinite(w.spin) || !std::isfinite(w.steer) || !std::isfinite(w.contactY)) return false;
    return true;
}

struct BrakeResult { double squat, dive, tAccel, settle; bool ok; };   // settle < 0 = never
BrakeResult brakeTest(DriveMode mode, double vTarget, double dt) {
    VehicleSim sim = makeSim();
    double squat = 0, t = 0;
    while (sim.speed < vTarget && t < 20) {
        sim.step(float(dt), DriveInput{1, 0, 0}, mode, kFlat);
        squat = std::max(squat, double(sim.pitch));
        t += dt;
    }
    const double tAccel = t;
    double dive = 0, tStop = -1, settle = -1;
    for (t = 0; t < 8; t += dt) {
        sim.step(float(dt), DriveInput{0, 1, 0}, mode, kFlat);
        dive = std::min(dive, double(sim.pitch));
        if (tStop < 0 && sim.speed <= 0) tStop = t;
        if (tStop >= 0) {
            const bool big = std::fabs(sim.pitch) * RAD2DEG > 0.3 || std::fabs(sim.roll) * RAD2DEG > 0.3;
            if (big) settle = -1;
            else if (settle < 0) settle = t - tStop;
        }
    }
    return {squat * RAD2DEG, -dive * RAD2DEG, tAccel, settle, finite(sim)};
}

struct RollResult { double roll; bool ok; };
RollResult rollTest(DriveMode mode, double v, double steerRad, double dt) {
    VehicleSim sim = makeSim();
    double t = 0;
    while (sim.speed < v && t < 20) { sim.step(float(dt), DriveInput{1, 0, 0}, mode, kFlat); t += dt; }
    double roll = 0;
    for (int k = 0; k < 2.5 / dt; ++k) {
        const double e = v - sim.speed;
        DriveInput in;
        in.throttle = float(e > 0 ? std::min(1.0, e) : 0);
        in.brake = float(e < 0 ? std::min(1.0, -e * 0.3) : 0);
        in.steer = float(steerRad / VehicleSim::kMaxSteer);
        sim.step(float(dt), in, mode, kFlat);
        roll = std::max(roll, double(std::fabs(sim.roll)));
    }
    return {roll * RAD2DEG, finite(sim)};
}

}  // namespace

int vehicleSimSelfTest() {
    g_fails = 0;
    std::printf("[vehicle sim] suspension\n");
    for (double dt : {1.0 / 60, 1.0 / 30}) {
        const char* tag = dt < 0.02 ? "dt 1/60" : "dt 1/30";
        char lbl[160];
        const BrakeResult fb = brakeTest(DriveMode::Fast, 15, dt);
        std::printf("  [%s] fast: 0->15 m/s in %.2f s, squat %.2f deg, dive %.2f deg, settle %.2f s after stop\n", tag, fb.tAccel,
                    fb.squat, fb.dive, fb.settle);
        std::snprintf(lbl, sizeof lbl, "%s fast braking from 15 m/s nose-down > 3 deg", tag); check(fb.dive > 3, lbl, fb.dive);
        std::snprintf(lbl, sizeof lbl, "%s fast hard-acceleration squat > 2 deg", tag); check(fb.squat > 2, lbl, fb.squat);
        std::snprintf(lbl, sizeof lbl, "%s settles < 0.3 deg within 3 s of the stop", tag);
        check(fb.settle >= 0 && fb.settle < 3, lbl, fb.settle);
        const RollResult fr = rollTest(DriveMode::Fast, 10, 0.25, dt);
        std::snprintf(lbl, sizeof lbl, "%s fast 0.25 rad steer at 10 m/s roll > 4 deg", tag); check(fr.roll > 4, lbl, fr.roll);
        std::snprintf(lbl, sizeof lbl, "%s fast roll clamped <= 11 deg", tag); check(fr.roll <= 11.01, lbl, fr.roll);
        const BrakeResult qb = brakeTest(DriveMode::Quiet, 5.5, dt);
        const RollResult qr = rollTest(DriveMode::Quiet, 5.5, 0.25, dt);
        std::printf("  [%s] quiet: 0->5.5 m/s in %.2f s, squat %.2f deg, dive %.2f deg, roll %.2f deg\n", tag, qb.tAccel, qb.squat,
                    qb.dive, qr.roll);
        std::snprintf(lbl, sizeof lbl, "%s quiet angles clearly smaller (dive/squat/roll < 60 %% of fast)", tag);
        check(qb.dive < fb.dive * 0.6 && qb.squat < fb.squat * 0.6 && qr.roll < fr.roll * 0.6, lbl);
        std::snprintf(lbl, sizeof lbl, "%s no NaN in the maneuvers", tag);
        check(fb.ok && fr.ok && qb.ok && qr.ok, lbl);
    }

    std::printf("[vehicle sim] airdrop\n");
    const AirdropState a0 = humveeAirdrop(0);
    const float tTD = a0.touchdownT, dur = a0.duration;
    const double vMid = humveeAirdrop(tTD - 4).bodyPos.y - humveeAirdrop(tTD - 3).bodyPos.y;
    const AirdropState end = humveeAirdrop(dur + 0.1f);
    bool nan = false;
    double minHeave = 0;
    int phases[8], nPh = 0;
    int kicks = 0;
    for (double t = 0; t <= dur + 1; t += 1.0 / 30) {
        const AirdropState s = humveeAirdrop(float(t));
        float v[] = {s.bodyPos.x, s.bodyPos.y, s.bodyPos.z, s.bodyPitch, s.bodyRoll};
        for (float x : v) nan |= !std::isfinite(x);
        for (const AirdropChute& c : s.chutes) {
            nan |= !std::isfinite(c.deploy) || !std::isfinite(c.inflate) || !std::isfinite(c.collapse) || !std::isfinite(c.dissolve);
            for (float x : c.canopy) nan |= !std::isfinite(x);
        }
        minHeave = std::min(minHeave, double(s.bodyHeave));
        if ((nPh == 0 || phases[nPh - 1] != s.phase) && nPh < 8) phases[nPh++] = s.phase;
        kicks += s.kickNow ? 1 : 0;
    }
    std::printf("  drop 62 m: descent %.2f m/s, touchdown t=%.2f s, canopy_ground t=%.2f s, done t=%.2f s, touchdown heave min %.3f m\n",
                vMid, tTD, a0.canopyGroundT, dur, minHeave);
    check(std::fabs(vMid - 5) < 0.15, "airdrop steady descent ~5 m/s", vMid);
    check(std::fabs(tTD - 12.2) < 0.3, "airdrop touchdown time ~12.2 s", tTD);
    check(dur > 17 && dur < 23, "airdrop total ~20 s", dur);
    bool dissolved = end.phase == 4;
    for (const AirdropChute& c : end.chutes) dissolved &= c.dissolve >= 1;
    check(dissolved, "airdrop chutes dissolve to 1 by the end");
    bool openBefore = true;
    for (const AirdropChute& c : humveeAirdrop(tTD - 0.5f).chutes) openBefore &= c.inflate >= 1 && c.dissolve == 0;
    check(openBefore, "airdrop canopies fully open before touchdown");
    check(minHeave < -0.12, "airdrop touchdown suspension compression > 12 cm", minHeave);
    check(!nan, "airdrop no NaN");
    bool order = nPh == 5;
    for (int i = 0; i < nPh && order; ++i) order = phases[i] == i;
    check(order, "airdrop phase order freefall,descent,touchdown,collapse,done");
    check(kicks == 1, "airdrop suspension kick fires on exactly one 1/30 s frame", kicks);

    std::printf("[vehicle sim] doors\n");
    double over = 0, closeMin = 9;
    for (double t = 0; t < 1; t += 1.0 / 120) {
        over = std::max(over, double(doorAngle(float(t), true, 1.2f)));
        closeMin = std::min(closeMin, double(doorAngle(float(t), false, 1.2f)));
    }
    std::printf("  open 1.2 rad: overshoot %.3f rad; close min %.3f\n", over - 1.2, closeMin);
    check(over > 1.2 && over < 1.2 * 1.15 && std::fabs(doorAngle(0.5f, true, 1.2f) - 1.2) < 0.05,
          "door opens with a small overshoot, settled by 0.5 s", over - 1.2);
    check(closeMin >= 0 && doorAngle(0.5f, false, 1.2f) < 0.05, "door closes (never through the frame), settled by 0.5 s", closeMin);

    std::printf("[vehicle sim] %s (%d failure%s)\n", g_fails ? "FAIL" : "PASS", g_fails, g_fails == 1 ? "" : "s");
    return g_fails;
}

}  // namespace ttz::game
