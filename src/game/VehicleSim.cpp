// Port of tools/vehicle_lab/humvee_motion.js (sections 1, 3, 4). Keep in step with the JS: names follow it.
#include "game/VehicleSim.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace ttz::game {
namespace {

constexpr double PI = 3.14159265358979323846;
constexpr double DEG = PI / 180.0;
constexpr double SUB = 1.0 / 240.0, G = 9.81;
constexpr double S_STATIC = 0.3;   // static spring length (m), arbitrary datum

inline double clampN(double x, double a, double b) { return std::max(a, std::min(b, x)); }
inline double c01(double x) { return clampN(x, 0, 1); }
inline double sm(double x) { x = c01(x); return x * x * (3 - 2 * x); }
inline double lp(double a, double b, double t) { return a + (b - a) * t; }
inline double sgn(double x) { return x > 0 ? 1.0 : (x < 0 ? -1.0 : 0.0); }
inline double wrapPI(double a) {
    while (a > PI) a -= 2 * PI;
    while (a < -PI) a += 2 * PI;
    return a;
}

//                                 accel  vmax brake freq  zeta  exP   exR   latMax steerRate pitchMax   rollMax     travel
const VehicleSim::ModeParams kFast{7.5, 16, 9.0, 1.25, 0.2, 1.7, 1.4, 9.0, 3.0, 9 * DEG, 11 * DEG, 0.16};
const VehicleSim::ModeParams kQuiet{2.2, 6, 5.0, 1.6, 0.55, 1.15, 0.8, 4.0, 1.5, 4 * DEG, 5 * DEG, 0.12};

inline double kOf(double m, const VehicleSim::ModeParams& P) { double w = 2 * PI * P.freq; return m * w * w / 4; }
inline double LfreeOf(double m, const VehicleSim::ModeParams& P) { return S_STATIC + m * G / (4 * kOf(m, P)); }

}  // namespace

const VehicleSim::ModeParams& VehicleSim::modeParams(DriveMode md) { return md == DriveMode::Quiet ? kQuiet : kFast; }
float VehicleSim::topSpeed(DriveMode md) const { return float(modeParams(md).vmax); }

void VehicleSim::init(const VehicleSimParams& g) {
    geo_ = g;
    wb_ = g.wheelBase; tr_ = g.track; r_ = g.wheelRadius; m_ = g.mass; h_ = g.cgHeight;
    const double zF = wb_ / 2, zR = -wb_ / 2;
    const double wx[4] = {tr_ / 2, -tr_ / 2, tr_ / 2, -tr_ / 2}, wz[4] = {zF, zF, zR, zR};   // FL FR RL RR
    for (int i = 0; i < 4; ++i) {
        WX_[i] = wx[i]; WZ_[i] = wz[i];
        wheels[i] = WheelState{};
        wheels[i].x = float(wx[i]); wheels[i].z = float(wz[i]); wheels[i].centerY = float(r_);
        spin_[i] = 0;
    }
    mode_ = DriveMode::Fast;
    P_ = kFast;
    reset(V3{}, 0, [](float, float) { return 0.f; });
}

void VehicleSim::wheelXZ(int i, double& x, double& z) const {
    const double fx = std::sin(yaw_), fz = std::cos(yaw_), lx = std::cos(yaw_), lz = -std::sin(yaw_);
    x = px_ + lx * WX_[i] + fx * WZ_[i];
    z = pz_ + lz * WX_[i] + fz * WZ_[i];
}

// tyre contact: highest ground point under the tyre circle along the heading (smooth kerb climb)
double VehicleSim::contactAt(const GroundFn& gh, double x, double z) const {
    const double fx = std::sin(yaw_), fz = std::cos(yaw_);
    double best = -std::numeric_limits<double>::infinity();
    for (int k = -6; k <= 6; ++k) {
        const double dx = k / 6.0 * 0.92 * r_;
        const double y = double(gh(float(x + fx * dx), float(z + fz * dx))) - (r_ - std::sqrt(r_ * r_ - dx * dx));
        if (y > best) best = y;
    }
    return best;
}

static inline double meanC(const double* c) { return (c[0] + c[1] + c[2] + c[3]) / 4; }

void VehicleSim::reset(V3 pos0, float yaw0, const GroundFn& ground) {
    GroundFn gh = ground ? ground : GroundFn([](float, float) { return 0.f; });
    px_ = pos0.x; pz_ = pos0.z; yaw_ = yaw0; speed_ = 0;
    yawRate = 0; accel = 0; latAccel = 0; time = 0;
    steerA_ = 0; aLongF_ = 0;
    for (int i = 0; i < 4; ++i) {
        double x, z; wheelXZ(i, x, z);
        contact_[i] = contactAt(gh, x, z);
        spin_[i] = 0;
    }
    Y_ = meanC(contact_) + r_ + S_STATIC; vY_ = 0; p_ = 0; vp_ = 0; q_ = 0; vq_ = 0;
    publish();
}

void VehicleSim::impulse(float vy, float pitchRate, float rollRate) { vY_ += vy; vp_ += pitchRate; vq_ += rollRate; }

void VehicleSim::setSpeed(float v) { speed_ = std::max(0.f, v); speed = float(speed_); }

void VehicleSim::publish() {
    const ModeParams& P = P_;
    const double Lf = LfreeOf(m_, P), sc = m_ * G / (4 * kOf(m_, P));
    heave = float(Y_ - (meanC(contact_) + r_ + S_STATIC));
    pitch = float(p_); roll = float(q_);
    for (int i = 0; i < 4; ++i) {
        WheelState& w = wheels[i];
        const double corner = Y_ + WZ_[i] * p_ + WX_[i] * q_;
        const double groundC = contact_[i] + r_, hang = corner - Lf;
        const double cY = std::max(groundC, hang);
        w.contactY = float(contact_[i]);
        w.grounded = hang <= groundC + 1e-4;
        w.centerY = float(cY);
        const double comp = Lf - (corner - cY);
        w.compression = float(comp);
        w.travel = float(comp - sc);
        w.spin = float(spin_[i]);
    }
    pos = V3{float(px_), float(meanC(contact_)), float(pz_)};
    yaw = float(yaw_); speed = float(speed_);
}

void VehicleSim::step(float dtf, const DriveInput& input, DriveMode md, const GroundFn& ground) {
    if (!(dtf > 0)) return;
    const double dt = dtf;
    GroundFn gh = ground ? ground : GroundFn([](float, float) { return 0.f; });
    // public setters may have been written directly (e.g. pos/yaw teleport); pick them up
    if (float(px_) != pos.x) px_ = pos.x;
    if (float(pz_) != pos.z) pz_ = pos.z;
    if (float(yaw_) != yaw) yaw_ = yaw;
    if (float(speed_) != speed) speed_ = std::max(0.f, speed);

    mode_ = md;
    const ModeParams& T = modeParams(mode_);
    ModeParams& P = P_;
    // mode change: parameters glide (no pop in ride height)
    const double kb = 1 - std::exp(-dt * 3);
    for (double ModeParams::*f : {&ModeParams::accel, &ModeParams::vmax, &ModeParams::brake, &ModeParams::freq,
                                  &ModeParams::zeta, &ModeParams::exP, &ModeParams::exR, &ModeParams::latMax,
                                  &ModeParams::steerRate, &ModeParams::pitchMax, &ModeParams::rollMax, &ModeParams::travel})
        P.*f = lp(P.*f, T.*f, kb);
    // ---- drive (planar)
    const double thr = c01(input.throttle), brk = c01(input.brake), st = clampN(input.steer, -1, 1);
    const double v0 = speed_;
    const double vr = v0 / P.vmax;
    double a = thr * P.accel * std::max(0.0, 1 - vr * vr) - 0.25 - 0.0025 * v0 * v0;   // rolling + air drag
    a -= brk * P.brake;
    if (v0 > P.vmax) a = std::min(a, -1.5);
    double v1 = v0 + a * dt;
    if (v1 < 0) v1 = 0;
    // game extension: reverse gear (backing out of a tight spot), max 2.5 m/s; braking from reverse back to 0
    const double rev = c01(input.reverse);
    if (rev > 0 && v0 <= 0.05) v1 = std::max(-2.5, std::min(0.0, v0 - rev * 2.5 * dt));
    else if (v0 < 0) v1 = std::min(0.0, v0 + P.brake * dt);
    speed_ = v1;
    const double aReal = (v1 - v0) / dt;
    // steering (rate limited), yaw rate with a lateral grip limit (cartoon understeer)
    const double sT = st * kMaxSteer;
    steerA_ += clampN(sT - steerA_, -P.steerRate * dt, P.steerRate * dt);
    const double vm = (v0 + v1) / 2;
    double yr = vm * std::tan(steerA_) / wb_;
    if (std::fabs(vm * yr) > P.latMax) yr = sgn(yr) * P.latMax / std::max(std::fabs(vm), 1e-3);
    yawRate = float(yr);
    yaw_ = wrapPI(yaw_ + yr * dt);
    const double fx = std::sin(yaw_), fz = std::cos(yaw_);
    px_ += fx * vm * dt; pz_ += fz * vm * dt;
    for (int i = 0; i < 4; ++i) spin_[i] += vm * dt / r_;
    // wheel steer angles (Ackermann on the front axle)
    if (std::fabs(steerA_) > 1e-5) {
        const double R = wb_ / std::tan(std::fabs(steerA_));
        const double inner = std::atan(wb_ / std::max(0.2, R - tr_ / 2)), outer = std::atan(wb_ / (R + tr_ / 2));
        const double s = sgn(steerA_);
        wheels[0].steer = float(s * (s > 0 ? inner : outer));
        wheels[1].steer = float(s * (s > 0 ? outer : inner));
    } else {
        wheels[0].steer = 0; wheels[1].steer = 0;
    }
    wheels[2].steer = 0; wheels[3].steer = 0;
    // ---- suspension: new contacts, then substeps
    double c0[4], c1[4], vC[4];
    for (int i = 0; i < 4; ++i) {
        c0[i] = contact_[i];
        double x, z; wheelXZ(i, x, z);
        c1[i] = contactAt(gh, x, z);
        vC[i] = (c1[i] - c0[i]) / dt;
    }
    aLongF_ += (aReal - aLongF_) * (1 - std::exp(-dt / 0.04));
    const double aLat = vm * yr;
    accel = float(aLongF_); latAccel = float(aLat);
    const double k = kOf(m_, P), cw = 2 * P.zeta * m_ * (2 * PI * P.freq) / 4, Lf = LfreeOf(m_, P), sc = m_ * G / (4 * k);
    const double Ip = m_ * (wb_ / 2) * (wb_ / 2) * 1.15, Ir = m_ * (tr_ / 2) * (tr_ / 2) * 1.0;
    const double tauP = m_ * aLongF_ * h_ * P.exP, tauR = m_ * aLat * h_ * P.exR;
    // 1e-4 (JS: 1e-9): dt arrives as float, float(1/60) / (1/240) = 4.0000003 must still give 4 substeps
    const int n = std::max(1, int(std::ceil(dt / SUB - 1e-4)));
    const double hdt = dt / n;
    for (int s = 0; s < n; ++s) {
        const double u = double(s + 1) / n;
        double Fsum = 0, Tp = tauP, Tr = tauR;
        for (int i = 0; i < 4; ++i) {
            const double cy = lp(c0[i], c1[i], u) + r_;
            const double corner = Y_ + WZ_[i] * p_ + WX_[i] * q_, vCorner = vY_ + WZ_[i] * vp_ + WX_[i] * vq_;
            const double comp = Lf - (corner - cy);
            if (comp <= 0) continue;   // wheel hanging: no force
            double F = k * comp + cw * (vC[i] - vCorner);
            const double over = comp - sc - P.travel;
            if (over > 0) F += 12 * k * over + 4 * cw * std::max(0.0, vC[i] - vCorner);   // bump stop
            if (F < 0) F = 0;
            Fsum += F; Tp += F * WZ_[i]; Tr += F * WX_[i];
        }
        // semi-implicit Euler
        vY_ += (Fsum / m_ - G) * hdt; vp_ += Tp / Ip * hdt; vq_ += Tr / Ir * hdt;
        Y_ += vY_ * hdt; p_ += vp_ * hdt; q_ += vq_ * hdt;
        // soft angle limits (cartoon bump stops), hard clamp
        for (int ax = 0; ax < 2; ++ax) {
            const double lim = ax ? P.rollMax : P.pitchMax;
            double& a2 = ax ? q_ : p_;
            double& va = ax ? vq_ : vp_;
            if (std::fabs(a2) > lim) {
                a2 = sgn(a2) * lim;
                if (a2 * va > 0) va = -0.25 * va;
            }
        }
    }
    for (int i = 0; i < 4; ++i) contact_[i] = c1[i];
    // heave limit relative to the ground datum
    const double datum = meanC(contact_) + r_ + S_STATIC;
    if (Y_ - datum > 0.35) { Y_ = datum + 0.35; if (vY_ > 0) vY_ = 0; }
    if (Y_ - datum < -0.3) { Y_ = datum - 0.3; if (vY_ < 0) vY_ = 0; }
    time += float(dt);
    publish();
}

/* ================================================================================================== airdrop */
namespace {

constexpr double AD_HOLD = 2.5, AD_DISSOLVE = 2.5, AD_COLLAPSE = 2.2;
constexpr double AD_DESCENT = 5.0, AD_FREEFALL = 1.0, AD_RIG = 2.3;   // JS spread 3 / rise 9 only place the lab canopy centre
constexpr double AD_WIND_X = 0.8, AD_WIND_Z = 0.6;

double vAt(double t) {
    if (t < AD_FREEFALL) return G * t;
    const double vf = G * AD_FREEFALL, u = t - AD_FREEFALL;
    return AD_DESCENT + (vf - AD_DESCENT) * std::exp(-2.6 * u) * std::cos(2.0 * u);   // opening shock
}

struct AirdropProfile {
    double dropHeight = -1;
    std::vector<double> ys;
    double dtI = 1.0 / 480;
    double tTD = 0;
};

const AirdropProfile& airdropProfile(double dropHeight) {
    thread_local AirdropProfile prof;   // one-entry cache (the JS caches per option set)
    if (prof.dropHeight == dropHeight && !prof.ys.empty()) return prof;
    prof.dropHeight = dropHeight;
    prof.ys.clear();
    prof.ys.push_back(dropHeight);
    const double dtI = prof.dtI;
    double y = dropHeight, t = 0, tTD = 200;
    while (t < 200) {
        const double v = (vAt(t) + vAt(t + dtI)) / 2;
        y -= v * dtI; t += dtI;
        prof.ys.push_back(y);
        if (y <= 0) { tTD = t - (-y) / std::max(v, 1e-6); break; }
    }
    prof.tTD = tTD;
    return prof;
}

}  // namespace

AirdropState humveeAirdrop(float tf, float dropHeightF, uint32_t seedU) {
    const double t = tf, dropHeight = dropHeightF, seed = double(seedU);
    const AirdropProfile& prof = airdropProfile(dropHeight);
    const double tTD = prof.tTD;
    const double wl0 = std::hypot(AD_WIND_X, AD_WIND_Z), wl = wl0 > 0 ? wl0 : 1;
    const double windX = AD_WIND_X / wl, windZ = AD_WIND_Z / wl;
    const double tc = t - tTD;   // time since touchdown
    // height
    double y;
    const int nys = int(prof.ys.size());
    if (t <= 0) y = dropHeight;
    else if (tc >= 0) y = 0;
    else {
        const int i = std::min(nys - 1, int(std::floor(t / prof.dtI)));
        const double f = t / prof.dtI - i;
        y = lp(prof.ys[i], prof.ys[std::min(nys - 1, i + 1)], f);
    }
    // sway under the cluster (fades out in the final 3 s, so the vehicle lands at the landing point)
    const double air = tc < 0 ? sm((t - AD_FREEFALL) / 1.5) * sm(-tc / 3) : 0;
    const double sx = 0.35 * std::sin(2 * PI * t / 4.4 + seed), sz = 0.25 * std::sin(2 * PI * t / 3.6 + 1.3 + seed);
    // touchdown response (cartoon): big compression and two rebounds
    double heave = 0, kickP = 0, kickR = 0, wheelTravel;
    if (tc >= 0) {
        const double e = std::exp(-2.1 * tc);
        heave = -0.3 * e * std::sin(7.2 * tc);
        kickP = 0.045 * e * std::sin(6.4 * tc + 0.6) * std::min(1.0, tc * 12);
        kickR = -0.03 * e * std::sin(5.6 * tc + 1.2) * std::min(1.0, tc * 12);
        wheelTravel = -heave;   // + = pushed up into the arches
    } else {
        wheelTravel = -0.1 * sm((t - 0.2) / 0.8);   // wheels hang at full droop in the air
    }
    const double pitch = air * (0.04 * std::sin(2 * PI * t / 3.6 + 1.3)) + kickP;
    const double roll = air * (-0.05 * std::sin(2 * PI * t / 4.4)) + kickR;
    const double bx = sx * air, by = y + heave, bz = sz * air;

    AirdropState S{};
    S.bodyPos = V3{float(bx), float(by), float(bz)};
    S.bodyPitch = float(pitch); S.bodyRoll = float(roll); S.bodyHeave = float(heave); S.wheelTravel = float(wheelTravel);

    // canopies
    const double R2 = std::sqrt(0.5);
    const double DIRS4[4][2] = {{R2, R2}, {-R2, R2}, {R2, -R2}, {-R2, -R2}};
    const double dis = tc < 0 ? 0 : c01((tc - AD_COLLAPSE - AD_HOLD) / AD_DISSOLVE);
    for (int i = 0; i < 4; ++i) {
        const double dx = DIRS4[i][0], dz = DIRS4[i][1];
        const double t0 = AD_FREEFALL - 0.25 + i * 0.12;
        const double deploy = sm((t - t0) / 0.45), inflate = c01((t - t0 - 0.35) / 0.7);
        const double infl = 1 - std::pow(1 - inflate, 3);
        const double collapse = tc < 0 ? 0 : sm(tc / AD_COLLAPSE);
        const double top = tc < 0 ? 0 : sm((tc - 0.4) / (AD_COLLAPSE - 0.2));
        const double ph = i * 1.7 + seed;
        const double tiltAir = 0.32 * infl + 0.06 * std::sin(2 * PI * t / 2.7 + ph);
        const double tilt = tc < 0 ? tiltAir : lp(tiltAir, PI / 2 * 0.92, top);
        // conf / rot / radial / height / shear: the canopy-track frame (the JS also derives the canopy centre `pos`
        // and `offset`, which only the lab renderer uses; the frame below is what the game consumes)
        const double confX = bx, confY = by + AD_RIG, confZ = bz;
        const double rot0 = dz * tilt + 0.5 * pitch, rot2 = -dx * tilt + 0.5 * roll;
        const double radial = tc < 0 ? lp(0.25, 1, infl) * (1 + 0.035 * std::sin(2 * PI * t / 1.3 + ph)) : lp(1, 0.8, collapse);
        const double height = tc < 0 ? lp(0.3, 1, deploy) * (1 - 0.025 * std::sin(2 * PI * t / 1.3 + ph)) : lp(1, 0.12, collapse);
        const double shX = tc < 0 ? 0 : (dx * 0.75 + windX * 0.3) * top, shZ = tc < 0 ? 0 : (dz * 0.75 + windZ * 0.3) * top;
        AirdropChute& c = S.chutes[i];
        c.deploy = float(deploy); c.inflate = float(inflate); c.collapse = float(collapse); c.dissolve = float(dis);
        const double cv[12] = {confX, confY, confZ, rot0, 0, rot2, radial, height, tc >= 0 ? 1.0 : 0.0,
                               deploy > 0.001 && dis < 1 ? 1.0 : 0.0, shX, shZ};
        for (int j = 0; j < 12; ++j) c.canopy[j] = float(cv[j]);
    }
    if (t < AD_FREEFALL) S.phase = 0;
    else if (tc < 0) S.phase = 1;
    else if (tc < 0.6) S.phase = 2;
    else if (dis < 1) S.phase = 3;
    else S.phase = 4;
    S.descentSpeed = float(tc < 0 && t > 0 ? vAt(t) : 0);
    S.touchdownT = float(tTD);
    S.duration = float(tTD + AD_COLLAPSE + AD_HOLD + AD_DISSOLVE);
    S.canopyGroundT = float(tTD + AD_COLLAPSE);
    S.kickNow = tc >= 0 && tc < 1.0 / 30;
    S.kickVy = -1.6f; S.kickPitchRate = 0.25f; S.kickRollRate = -0.12f;
    return S;
}

/* ================================================================================================== doors */
float doorAngle(float tf, bool open, float amp) {
    const double A = amp, t = tf;
    if (t <= 0) return open ? 0.f : amp;
    const double z = 0.6, w = 14, wd = w * std::sqrt(1 - z * z);
    const double x = std::exp(-z * w * t) * (std::cos(wd * t) + z * w / wd * std::sin(wd * t));   // 1 -> 0 with overshoot
    if (open) return float(A * (1 - x));
    // closing: accelerating swing, hits the frame, rebounds (reflected at 0)
    const double zc = 0.35, wc = 11, wdc = wc * std::sqrt(1 - zc * zc);
    const double xc = std::exp(-zc * wc * t) * (std::cos(wdc * t) + zc * wc / wdc * std::sin(wdc * t));
    return float(A * std::fabs(xc) * (xc < 0 ? 0.45 : 1));
}

}  // namespace ttz::game
