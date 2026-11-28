/* === HUMVEE MOTION BEGIN === */
/*
 * Tiny Tiny Zombies — Humvee motion preview (GAME_DESIGN.md §14f, step 1: models and animation preview).
 * Renderer-free library code, evaluated AFTER the military library (same scope; uses finalizeFrame, POSTURE,
 * initPostures, slungPlacement, blendPlacement, fk, eulerMat, mvec, mT, PIVOT, V_M, LEG_L). No DOM, no three.js,
 * no dependency on the Humvee model: vehicle geometry, doors and seats are parameters.
 * Axes: Y up, front = +Z, model's left = +X, metres, radians, seconds.
 *
 * Public API (global functions):
 *   makeHumveeSim(geo)                              suspension + drive sim (exaggerated miniature)
 *   humveeDemoTrack()                               test street: ground, segments to draw, driver script
 *   humveeAirdrop(t, opts)                          4-canopy airdrop sequence (pure function of t)
 *   doorAngle(t, open, openAngle)                   door easing with a small overshoot / slam rebound
 *   authorHumveeClips(add, door, seat, opts)        boarding clips in the military clip format (gen -> finalizeFrame)
 *   humveeBoardPose(kind, t, door, seat, opts)      the same clips sampled to a pose (rootPos, rot, weaponMount ...)
 */
const HUMVEE_MOTION = (function () {
  "use strict";
  const PI = Math.PI;
  const clampN = (x, a, b) => Math.max(a, Math.min(b, x));
  const c01 = x => clampN(x, 0, 1);
  const sm = x => { x = c01(x); return x * x * (3 - 2 * x); };
  const lp = (a, b, t) => a + (b - a) * t;
  const v3lerp = (a, b, t) => [lp(a[0], b[0], t), lp(a[1], b[1], t), lp(a[2], b[2], t)];
  const wrapPI = a => { while (a > PI) a -= 2 * PI; while (a < -PI) a += 2 * PI; return a; };
  const DEG = PI / 180;

  /* ==================================================================================================
     1. SUSPENSION SIM
     Rigid body with 3 DOF (heave Y, pitch p, roll q) on 4 spring-dampers; rigid tyres that follow the ground
     (tyre-radius contact filter, so a kerb is climbed smoothly); planar bicycle model for speed / yaw.
     Inertial load transfer (squat, dive, roll) is applied as a torque m * a * cgHeight * exaggeration.
     Fixed internal substep (1/240 s), so any frame dt is stable.
     ================================================================================================== */
  const MODES = {
    //          accel m/s2  top m/s  brake m/s2  heave Hz  damping  pitch/roll exaggeration  lat accel max  steer rate  angle clamps   bump travel
    fast:  { accel: 7.5, vmax: 16, brake: 9, freq: 1.25, zeta: 0.2, exP: 1.5, exR: 1.25, latMax: 9.0, steerRate: 3.0, pitchMax: 8 * DEG, rollMax: 10 * DEG, travel: 0.16 },
    quiet: { accel: 2.2, vmax: 6, brake: 5.0, freq: 1.6, zeta: 0.55, exP: 1.0, exR: 0.7, latMax: 4.0, steerRate: 1.5, pitchMax: 4 * DEG, rollMax: 5 * DEG, travel: 0.12 },
  };
  const PKEYS = Object.keys(MODES.fast);
  const MAX_STEER = 0.5;         // rad of front-wheel steer at input |steer| = 1
  const SUB = 1 / 240, G = 9.81;

  function makeHumveeSim(geo) {
    geo = geo || {};
    const wb = geo.wheelBase || 3.3, tr = geo.track || 1.8, r = geo.wheelRadius || 0.45;
    const m = geo.mass || 2400, h = geo.cgHeight || 0.9;
    const zF = geo.frontZ !== undefined ? geo.frontZ : wb / 2, zR = geo.rearZ !== undefined ? geo.rearZ : -wb / 2;
    const WX = [tr / 2, -tr / 2, tr / 2, -tr / 2], WZ = [zF, zF, zR, zR];    // FL FR RL RR
    const S_STATIC = 0.3;                                                        // static spring length (m), arbitrary datum
    const sim = {
      geo: { wheelBase: wb, track: tr, wheelRadius: r, mass: m, cgHeight: h, frontZ: zF, rearZ: zR },
      pos: [0, 0, 0], yaw: 0, speed: 0, yawRate: 0, accel: 0, latAccel: 0,
      body: { heave: 0, pitch: 0, roll: 0 },
      wheels: [0, 1, 2, 3].map(i => ({ x: WX[i], z: WZ[i], compression: 0, travel: 0, spin: 0, steer: 0, contactY: 0, grounded: true, centerY: r })),
      mode: "fast", params: Object.assign({}, MODES.fast), time: 0,
    };
    // body state: Y = world height of the body datum, p = pitch (+ nose up), q = roll (+ left up)
    let Y = 0, vY = 0, p = 0, vp = 0, q = 0, vq = 0, steerA = 0, aLongF = 0;
    let contact = [0, 0, 0, 0];
    const kOf = P => m * (2 * PI * P.freq) ** 2 / 4;
    const LfreeOf = P => S_STATIC + m * G / (4 * kOf(P));
    const fwd = () => [Math.sin(sim.yaw), Math.cos(sim.yaw)], left = () => [Math.cos(sim.yaw), -Math.sin(sim.yaw)];
    function wheelXZ(i) { const f = fwd(), l = left(); return [sim.pos[0] + l[0] * WX[i] + f[0] * WZ[i], sim.pos[2] + l[1] * WX[i] + f[1] * WZ[i]]; }
    // tyre contact: highest ground point under the tyre circle along the heading (smooth kerb climb)
    function contactAt(gh, x, z) {
      const f = fwd(); let best = -Infinity;
      for (let k = -6; k <= 6; k++) { const dx = k / 6 * 0.92 * r; const y = gh(x + f[0] * dx, z + f[1] * dx) - (r - Math.sqrt(r * r - dx * dx)); if (y > best) best = y; }
      return best;
    }
    const meanC = c => (c[0] + c[1] + c[2] + c[3]) / 4;
    sim.reset = function (pos, yaw, groundHeight) {
      const gh = groundHeight || (() => 0);
      sim.pos = (pos || [0, 0, 0]).slice(); sim.yaw = yaw || 0; sim.speed = 0; sim.yawRate = 0; sim.accel = 0; sim.latAccel = 0; sim.time = 0;
      steerA = 0; aLongF = 0;
      for (let i = 0; i < 4; i++) { const w = wheelXZ(i); contact[i] = contactAt(gh, w[0], w[1]); sim.wheels[i].spin = 0; }
      sim.pos[1] = meanC(contact);
      Y = sim.pos[1] + r + S_STATIC; vY = 0; p = 0; vp = 0; q = 0; vq = 0;
      publish();
      return sim;
    };
    // external kick (e.g. airdrop touchdown): body velocities. vy m/s (negative = down), pitch / roll rates rad/s
    sim.impulse = function (vy, pitchRate, rollRate) { vY += vy || 0; vp += pitchRate || 0; vq += rollRate || 0; };
    function publish() {
      const P = sim.params, Lf = LfreeOf(P), sc = m * G / (4 * kOf(P));
      sim.body.heave = Y - (meanC(contact) + r + S_STATIC);
      sim.body.pitch = p; sim.body.roll = q;
      for (let i = 0; i < 4; i++) {
        const w = sim.wheels[i], corner = Y + WZ[i] * p + WX[i] * q;
        const ground = contact[i] + r, hang = corner - Lf;
        w.contactY = contact[i];
        w.grounded = hang <= ground + 1e-4;
        w.centerY = Math.max(ground, hang);                        // world height of the wheel centre
        w.compression = Lf - (corner - w.centerY);                 // from the free length (static = sc)
        w.travel = w.compression - sc;                             // 0 at rest, + = pushed up into the arch (body frame)
      }
      sim.pos[1] = meanC(contact);
    }
    sim.step = function (dt, input, mode, groundHeight) {
      input = input || {}; const gh = groundHeight || (() => 0);
      if (mode && MODES[mode]) sim.mode = mode;
      const T = MODES[sim.mode], P = sim.params;
      // mode change: parameters glide (no pop in ride height)
      const kb = 1 - Math.exp(-dt * 3);
      for (const k of PKEYS) P[k] = lp(P[k], T[k], kb);
      // ---- drive (planar)
      const thr = c01(input.throttle || 0), brk = c01(input.brake || 0), st = clampN(input.steer || 0, -1, 1);
      const v0 = sim.speed;
      let a = thr * P.accel * Math.max(0, 1 - (v0 / P.vmax) ** 2) - 0.25 - 0.0025 * v0 * v0;   // rolling + air drag
      a -= brk * P.brake;
      if (v0 > P.vmax) a = Math.min(a, -1.5);
      let v1 = v0 + a * dt;
      if (v1 < 0) v1 = 0;
      sim.speed = v1;
      const aReal = (v1 - v0) / dt;
      // steering (rate limited), yaw rate with a lateral grip limit (cartoon understeer)
      const sT = st * MAX_STEER;
      steerA += clampN(sT - steerA, -P.steerRate * dt, P.steerRate * dt);
      const vm = (v0 + v1) / 2;
      let yr = vm * Math.tan(steerA) / wb;
      if (Math.abs(vm * yr) > P.latMax) yr = Math.sign(yr) * P.latMax / Math.max(vm, 1e-3);
      sim.yawRate = yr;
      sim.yaw = wrapPI(sim.yaw + yr * dt);
      const f = fwd();
      sim.pos[0] += f[0] * vm * dt; sim.pos[2] += f[1] * vm * dt;
      for (const w of sim.wheels) w.spin += vm * dt / r;
      // wheel steer angles (Ackermann on the front axle)
      if (Math.abs(steerA) > 1e-5) {
        const R = wb / Math.tan(Math.abs(steerA)), inner = Math.atan(wb / Math.max(0.2, R - tr / 2)), outer = Math.atan(wb / (R + tr / 2)), s = Math.sign(steerA);
        sim.wheels[0].steer = s * (s > 0 ? inner : outer); sim.wheels[1].steer = s * (s > 0 ? outer : inner);
      } else { sim.wheels[0].steer = 0; sim.wheels[1].steer = 0; }
      sim.wheels[2].steer = 0; sim.wheels[3].steer = 0;
      // ---- suspension: new contacts, then substeps
      const c0 = contact.slice(), c1 = [0, 1, 2, 3].map(i => { const w = wheelXZ(i); return contactAt(gh, w[0], w[1]); });
      const vC = c1.map((c, i) => (c - c0[i]) / dt);
      aLongF += (aReal - aLongF) * (1 - Math.exp(-dt / 0.04));
      const aLat = vm * yr;
      sim.accel = aLongF; sim.latAccel = aLat;
      const k = kOf(P), cw = 2 * P.zeta * m * (2 * PI * P.freq) / 4, Lf = LfreeOf(P), sc = m * G / (4 * k);
      const Ip = m * (wb / 2) ** 2 * 1.15, Ir = m * (tr / 2) ** 2 * 1.0;
      const tauP = m * aLongF * h * P.exP, tauR = m * aLat * h * P.exR;
      const n = Math.max(1, Math.ceil(dt / SUB - 1e-9)), hdt = dt / n;
      for (let s = 0; s < n; s++) {
        const u = (s + 1) / n;
        let Fsum = 0, Tp = tauP, Tr = tauR;
        for (let i = 0; i < 4; i++) {
          const cy = lp(c0[i], c1[i], u) + r;
          const corner = Y + WZ[i] * p + WX[i] * q, vCorner = vY + WZ[i] * vp + WX[i] * vq;
          const comp = Lf - (corner - cy);
          if (comp <= 0) continue;                                     // wheel hanging: no force
          let F = k * comp + cw * (vC[i] - vCorner);
          const over = comp - sc - P.travel;
          if (over > 0) F += 12 * k * over + 4 * cw * Math.max(0, vC[i] - vCorner);   // bump stop
          if (F < 0) F = 0;
          Fsum += F; Tp += F * WZ[i]; Tr += F * WX[i];
        }
        // semi-implicit Euler
        vY += (Fsum / m - G) * hdt; vp += Tp / Ip * hdt; vq += Tr / Ir * hdt;
        Y += vY * hdt; p += vp * hdt; q += vq * hdt;
        // soft angle limits (cartoon bump stops), hard clamp
        for (const ax of [0, 1]) {
          const lim = ax ? P.rollMax : P.pitchMax;
          let a2 = ax ? q : p, va = ax ? vq : vp;
          if (Math.abs(a2) > lim) { a2 = Math.sign(a2) * lim; if (a2 * va > 0) va = -0.25 * va; }
          if (ax) { q = a2; vq = va; } else { p = a2; vp = va; }
        }
      }
      contact = c1;
      // heave limit relative to the ground datum
      const datum = meanC(contact) + r + S_STATIC;
      if (Y - datum > 0.35) { Y = datum + 0.35; if (vY > 0) vY = 0; }
      if (Y - datum < -0.3) { Y = datum - 0.3; if (vY < 0) vY = 0; }
      sim.time += dt;
      publish();
      return sim;
    };
    sim.reset([0, 0, 0], 0);
    return sim;
  }

  /* ==================================================================================================
     2. DEMO TRACK (~70 m street along +Z, loop 22 s): hard acceleration, speed bump, kerb plateau (up / down),
        slalom through 3 cones, hard braking to a stop, idle (settle). Deterministic (pure function of t, sim).
     ================================================================================================== */
  function humveeDemoTrack() {
    const BUMP = { z: 15, len: 1.0, h: 0.1 };                 // cosine speed bump across the road
    const KERB = { z0: 19.5, z1: 24, h: 0.15, chamfer: 0.04, x0: -4.5, x1: 4.5 };   // raised plateau (crossing) with sharp edges
    const CONES = [{ x: 0, z: 32 }, { x: 0, z: 42 }, { x: 0, z: 52 }];
    const SLALOM = { z0: 27, z1: 57, amp: 2.4, half: 10 };
    const BRAKE_Z = 64, LEN = 76, LOOP = 22;
    function groundHeight(x, z) {
      let y = 0;
      const db = z - BUMP.z;
      if (Math.abs(db) < BUMP.len / 2) y += BUMP.h * 0.5 * (1 + Math.cos(2 * PI * db / BUMP.len));
      if (x > KERB.x0 && x < KERB.x1) {
        const e = Math.min(z - KERB.z0, KERB.z1 - z);
        if (e > 0) y += KERB.h * Math.min(1, e / KERB.chamfer);
      }
      return y;
    }
    const lineX = z => (z > SLALOM.z0 && z < SLALOM.z1) ? -SLALOM.amp * Math.sin(PI * (z - SLALOM.z0) / SLALOM.half) : 0;
    function targetSpeed(z) {
      if (z < 9) return 99;                 // full throttle
      if (z < 17) return 8.5;               // over the bump
      if (z < 25.5) return 4.5;             // kerb up / down
      if (z < 56) return 6.0;               // slalom
      if (z < BRAKE_Z) return 99;           // sprint
      return 0;
    }
    let braking = false;
    function script(t, sim) {
      if (t < 0.6) { braking = false; return { throttle: 0, brake: 0, steer: 0 }; }
      const z = sim.pos[2], x = sim.pos[0], v = sim.speed;
      if (z >= BRAKE_Z || braking) { braking = true; return { throttle: 0, brake: 1, steer: 0 }; }
      const vt = targetSpeed(z);
      let throttle = 0, brake = 0;
      if (vt >= 99) throttle = 1; else { const e = vt - v; if (e > 0) throttle = c01(e * 0.8); else brake = c01(-e * 0.35); }
      // pure pursuit on the lane line
      const Ld = 2.5 + 0.35 * v, tz = z + Ld, tx = lineX(tz);
      const alpha = wrapPI(Math.atan2(tx - x, tz - z) - sim.yaw);
      const delta = Math.atan(2 * sim.geo.wheelBase * Math.sin(alpha) / Ld);
      return { throttle, brake, steer: clampN(delta / MAX_STEER, -1, 1) };
    }
    const segments = [
      { kind: "road", x0: -4.5, x1: 4.5, z0: -6, z1: LEN, y: 0 },
      { kind: "bump", z: BUMP.z, length: BUMP.len, height: BUMP.h, x0: -4.5, x1: 4.5 },
      { kind: "kerb", x0: KERB.x0, x1: KERB.x1, z0: KERB.z0, z1: KERB.z1, height: KERB.h },
    ].concat(CONES.map(c => ({ kind: "cone", x: c.x, z: c.z, height: 0.7, radius: 0.18 })));
    return { groundHeight, segments, script, start: { pos: [0, 0, 0], yaw: 0 }, loopLength: LOOP, length: LEN, lineX,
      reset() { braking = false; } };
  }

  /* ==================================================================================================
     3. AIRDROP (four canopies). Timing mirrors the approved cargo drop: canopy collapse over 2.2 s after
        touchdown (crate/land canopy_ground at 2.2 s), then hold 2.5 s and voxel dissolve 2.5 s
        (MILITARY_ANIMS.md 2.3.3, lab CANOPY_HOLD / CANOPY_DISSOLVE).
     ================================================================================================== */
  const AD = { hold: 2.5, dissolve: 2.5, collapse: 2.2 };
  const adCache = new Map();
  function airdropProfile(o) {
    const key = [o.dropHeight, o.descentSpeed, o.freefall].join("|");
    if (adCache.has(key)) return adCache.get(key);
    const vAt = t => {
      if (t < o.freefall) return G * t;
      const vf = G * o.freefall, u = t - o.freefall;
      return o.descentSpeed + (vf - o.descentSpeed) * Math.exp(-2.6 * u) * Math.cos(2.0 * u);   // opening shock
    };
    const dtI = 1 / 480, ys = [o.dropHeight]; let y = o.dropHeight, t = 0, tTD = null;
    while (t < 200) { const v = (vAt(t) + vAt(t + dtI)) / 2; y -= v * dtI; t += dtI; ys.push(y); if (y <= 0) { tTD = t - (-y) / Math.max(v, 1e-6); break; } }
    const prof = { vAt, ys, dtI, tTD };
    adCache.set(key, prof);
    return prof;
  }
  function humveeAirdrop(t, opts) {
    const o = Object.assign({ dropHeight: 62, descentSpeed: 5, freefall: 1.0, spread: 3.0, rise: 9.0, rigHeight: 2.3, wind: [0.8, 0.6], seed: 0 }, opts || {});
    const prof = airdropProfile(o), tTD = prof.tTD;
    const wl = Math.hypot(o.wind[0], o.wind[1]) || 1, wind = [o.wind[0] / wl, o.wind[1] / wl];
    const tc = t - tTD;                                     // time since touchdown
    // height
    let y;
    if (t <= 0) y = o.dropHeight;
    else if (tc >= 0) y = 0;
    else { const i = Math.min(prof.ys.length - 1, Math.floor(t / prof.dtI)), f = t / prof.dtI - i; y = lp(prof.ys[i], prof.ys[Math.min(prof.ys.length - 1, i + 1)], f); }
    // sway under the cluster (fades out in the final 3 s, so the vehicle lands at the landing point)
    const air = tc < 0 ? sm((t - o.freefall) / 1.5) * sm(-tc / 3) : 0;
    const sx = 0.35 * Math.sin(2 * PI * t / 4.4 + o.seed), sz = 0.25 * Math.sin(2 * PI * t / 3.6 + 1.3 + o.seed);
    // touchdown response (cartoon): big compression and two rebounds
    let heave = 0, kickP = 0, kickR = 0, wheelTravel;
    if (tc >= 0) {
      const e = Math.exp(-2.1 * tc);
      heave = -0.3 * e * Math.sin(7.2 * tc);
      kickP = 0.045 * e * Math.sin(6.4 * tc + 0.6) * Math.min(1, tc * 12);
      kickR = -0.03 * e * Math.sin(5.6 * tc + 1.2) * Math.min(1, tc * 12);
      wheelTravel = -heave;                                   // + = pushed up into the arches
    } else wheelTravel = -0.1 * sm((t - 0.2) / 0.8);          // wheels hang at full droop in the air
    const pitch = air * (0.04 * Math.sin(2 * PI * t / 3.6 + 1.3)) + kickP;
    const roll = air * (-0.05 * Math.sin(2 * PI * t / 4.4)) + kickR;
    const bodyPos = [sx * air, y + heave, sz * air];
    // canopies
    const DIRS4 = [[1, 1], [-1, 1], [1, -1], [-1, -1]].map(d => [d[0] / Math.SQRT2, d[1] / Math.SQRT2]);
    const dis = tc < 0 ? 0 : c01((tc - AD.collapse - AD.hold) / AD.dissolve);
    const chutes = DIRS4.map((d, i) => {
      const t0 = o.freefall - 0.25 + i * 0.12;
      const deploy = sm((t - t0) / 0.45), inflate = c01((t - t0 - 0.35) / 0.7);
      const infl = 1 - Math.pow(1 - inflate, 3);
      const collapse = tc < 0 ? 0 : sm(tc / AD.collapse);
      const top = tc < 0 ? 0 : sm((tc - 0.4) / (AD.collapse - 0.2));
      const ph = i * 1.7 + o.seed;
      const swayA = 0.4 * Math.sin(2 * PI * t / 3.1 + ph), swayB = 0.3 * Math.sin(2 * PI * t / 4.3 + ph * 1.3);
      // canopy centre relative to the vehicle roof confluence: cluster position + drift
      const outward = 0.35 + 0.15 * infl;
      const restOff = [d[0] * o.spread * outward / 0.5, o.rise * lp(0.15, 1, deploy), d[1] * o.spread * outward / 0.5];
      let drift = [swayA * (tc < 0 ? 1 : 1 - collapse), 0.25 * Math.sin(2 * PI * t / 1.3 + ph) * infl * (tc < 0 ? 1 : 0), swayB * (tc < 0 ? 1 : 1 - collapse)];
      // collapse: carried sideways (outward + downwind) and down onto the ground
      if (tc >= 0) {
        const lie = o.spread * 1.9 + 3.0;
        const groundPt = [d[0] * lie + wind[0] * 2.5, 0.25 - o.rigHeight, d[1] * lie + wind[1] * 2.5];
        const cur = [restOff[0] + drift[0], restOff[1] + drift[1], restOff[2] + drift[2]];
        const target = v3lerp(cur, groundPt, top);
        const yc = lp(cur[1], groundPt[1], Math.pow(sm(tc / AD.collapse), 0.8));
        drift = [target[0] - restOff[0], yc - restOff[1], target[2] - restOff[2]];
      }
      const tiltAir = 0.32 * infl + 0.06 * Math.sin(2 * PI * t / 2.7 + ph);
      const tilt = tc < 0 ? tiltAir : lp(tiltAir, PI / 2 * 0.92, top);
      const rel = [restOff[0] + drift[0], restOff[1] + drift[1], restOff[2] + drift[2]];
      const pos = [bodyPos[0] + rel[0], bodyPos[1] + o.rigHeight + rel[1] - (tc >= 0 ? 0.06 * dis : 0), bodyPos[2] + rel[2]];
      if (tc >= 0) pos[1] = Math.max(0.05 - 0.06 * dis, pos[1]);
      // military canopy-track frame (MILITARY_ANIMS.md 2.3, 12 floats) with the pivot at the roof confluence point
      const conf = [bodyPos[0], bodyPos[1] + o.rigHeight, bodyPos[2]];
      const rot = [d[1] * tilt + 0.5 * pitch, 0, -d[0] * tilt + 0.5 * roll];
      const radial = tc < 0 ? lp(0.25, 1, infl) * (1 + 0.035 * Math.sin(2 * PI * t / 1.3 + ph)) : lp(1, 0.8, collapse);
      const height = tc < 0 ? lp(0.3, 1, deploy) * (1 - 0.025 * Math.sin(2 * PI * t / 1.3 + ph)) : lp(1, 0.12, collapse);
      const shear = tc < 0 ? [0, 0] : [(d[0] * 0.75 + wind[0] * 0.3) * top, (d[1] * 0.75 + wind[1] * 0.3) * top];
      const canopy = [conf[0], conf[1], conf[2], rot[0], rot[1], rot[2], radial, height, tc >= 0 ? 1 : 0, deploy > 0.001 && dis < 1 ? 1 : 0, shear[0], shear[1]];
      return { deploy, inflate, collapse, dissolve: dis, offset: drift, rest: restOff, pos, tilt, dir: d, canopy };
    });
    let phase;
    if (t < o.freefall) phase = "freefall";
    else if (tc < 0) phase = "descent";
    else if (tc < 0.6) phase = "touchdown";
    else if (dis < 1) phase = "collapse";
    else phase = "done";
    const descentV = tc < 0 && t > 0 ? prof.vAt(t) : 0;
    return { bodyPos, bodyPitch: pitch, bodyRoll: roll, bodyHeave: heave, wheelTravel, chutes, phase, touchdownT: tTD,
      descentSpeed: descentV, duration: tTD + AD.collapse + AD.hold + AD.dissolve, canopyGroundT: tTD + AD.collapse,
      suspensionKick: { t: tTD, vy: -1.6, pitchRate: 0.25, rollRate: -0.12, active: tc >= 0 && tc < 1 / 30 } };
  }

  /* ==================================================================================================
     4. DOORS: damped spring (overshoot ~9 % opening), slam with a small rebound when closing; ~0.5 s.
     ================================================================================================== */
  function doorAngle(t, open, openAngle) {
    const A = openAngle === undefined ? 1.2 : openAngle;
    if (t <= 0) return open ? 0 : A;
    const z = 0.6, w = 14, wd = w * Math.sqrt(1 - z * z);
    const x = Math.exp(-z * w * t) * (Math.cos(wd * t) + z * w / wd * Math.sin(wd * t));   // 1 -> 0 with overshoot
    if (open) return A * (1 - x);
    // closing: accelerating swing, hits the frame, rebounds (reflected at 0)
    const zc = 0.35, wc = 11, wdc = wc * Math.sqrt(1 - zc * zc);
    const xc = Math.exp(-zc * wc * t) * (Math.cos(wdc * t) + zc * wc / wdc * Math.sin(wdc * t));
    return A * Math.abs(xc) * (xc < 0 ? 0.45 : 1);
  }

  /* ==================================================================================================
     5. BOARDING CLIPS (approved infantry rig, military clip format).
        Clip space = VEHICLE space (origin = the vehicle origin, metres; rootMotion, field space: "vehicle").
        door = { hinge:[x,y,z] (x = door plane), entry:[x,0,z] (on the ground, outside), side:+1|-1 (+1 = left / +X),
                 top?: frame top y (1.55), floorY?: cab floor y (0.5) }
        seat = { pos:[x,y,z] (sit: hip joint point; stand: feet point), yaw (0 = facing +Z), pose:"sit"|"stand",
                 wheel?: [x,y,z] steering-wheel centre (driver hands), grips?: [x,y,z] turret gun grips centre }
     ================================================================================================== */
  const HEAD_TOP_V = [0, 4.5, 0.3];          // top of the helmet above the head pivot (V)
  // non-uniform Catmull-Rom over keys [[t, [..]], ...] (zero tangents at the ends)
  function spline(keys, t) {
    if (t <= keys[0][0]) return keys[0][1].slice();
    const n = keys.length;
    if (t >= keys[n - 1][0]) return keys[n - 1][1].slice();
    let i = 0; while (t > keys[i + 1][0]) i++;
    const [t0, p0] = keys[i], [t1, p1] = keys[i + 1], h = t1 - t0, u = (t - t0) / h;
    const tan = j => { if (j <= 0 || j >= n - 1) return keys[j][1].map(() => 0); const a = keys[j - 1], b = keys[j + 1]; return b[1].map((v, k) => (v - a[1][k]) / (b[0] - a[0])); };
    const m0 = tan(i), m1 = tan(i + 1);
    const h00 = 2 * u ** 3 - 3 * u * u + 1, h10 = u ** 3 - 2 * u * u + u, h01 = -2 * u ** 3 + 3 * u * u, h11 = u ** 3 - u * u;
    return p0.map((v, k) => h00 * v + h10 * h * m0[k] + h01 * p1[k] + h11 * h * m1[k]);
  }
  // eased piecewise keys (each segment smoothstep; holds between)
  function eased(keys, t) {
    if (t <= keys[0][0]) return keys[0][1].slice();
    for (let i = 0; i < keys.length - 1; i++) if (t <= keys[i + 1][0]) { const e = sm((t - keys[i][0]) / (keys[i + 1][0] - keys[i][0])); return keys[i][1].map((v, k) => lp(v, keys[i + 1][1][k], e)); }
    return keys[keys.length - 1][1].slice();
  }
  // foot path: start point + moves [{t0, t1, to:[x,y,z], lift, via?}] -> {p, planted}
  function footPath(p0, moves, t) {
    let p = p0.slice();
    for (const mv of moves) {
      if (t >= mv.t1) { p = mv.to.slice(); continue; }
      if (t <= mv.t0) return { p, planted: true };
      const e = sm((t - mv.t0) / (mv.t1 - mv.t0));
      let q;
      if (mv.via) { q = e < 0.5 ? v3lerp(p, mv.via, sm(e * 2)) : v3lerp(mv.via, mv.to, sm(e * 2 - 1)); }
      else q = v3lerp(p, mv.to, e);
      q[1] += (mv.lift || 0) * Math.sin(PI * e);
      return { p: q, planted: false };
    }
    return { p, planted: true };
  }
  const Ry = (a, v) => [Math.cos(a) * v[0] + Math.sin(a) * v[2], v[1], -Math.sin(a) * v[0] + Math.cos(a) * v[2]];
  const yawTo = (dx, dz) => Math.atan2(dx, dz);

  function boardSetup(door, seat, opts) {
    opts = opts || {};
    const cls = opts.cls || "rifleman";
    if (typeof POSTURE === "undefined") throw new Error("humvee_motion.js: military library not loaded");
    if (!POSTURE[cls]) initPostures([cls]);
    const s = door.side >= 0 ? 1 : -1, hx = door.hinge[0], fl = door.floorY !== undefined ? door.floorY : 0.5;
    const top = door.top !== undefined ? door.top : 1.55;
    const E = [door.entry[0], 0, door.entry[2]], Ps = seat.pos.slice(), yawS = seat.yaw || 0;
    const yIn = yawTo(-s, 0), yOut = yawTo(s, 0);
    const SL = 1.5 * V_M;                                    // half stance (hip pivot x) in metres
    // seated feet on the floor, knees ~90 deg
    const hgt = Math.max(0.1, Ps[1] - fl), L2 = 2 * (LEG_L * V_M) ** 2;
    const reach = Math.sqrt(Math.max(0.03, L2 - hgt * hgt));
    const seatFoot = side => { const lx = side === "L" ? SL * 1.1 : -SL * 1.1; const v = Ry(yawS, [lx, 0, reach]); return [Ps[0] + v[0], fl, Ps[2] + v[2]]; };
    const standFoot = (c, yaw, side, y) => { const v = Ry(yaw, side === "L" ? [SL, 0, 0.03] : [-SL, 0, -0.04]); return [c[0] + v[0], y || 0, c[2] + v[2]]; };
    // lead foot (first onto the floor): the one that ends inboard... for s=+1 facing in, the right foot is toward -Z
    const lead = s > 0 ? "R" : "L", trail = lead === "R" ? "L" : "R";
    const sillX = hx - s * 0.2;
    const zMid = lp(E[2], Ps[2], 0.5);
    return { cls, s, hx, fl, top, E, Ps, yawS, yIn, yOut, seatFoot, standFoot, lead, trail, sillX, zMid };
  }
  // world (vehicle, metres) point -> torso space target (V), given root and torso
  function toTorsoSpace(pW, rootPosV, yaw, torso) {
    const pb = Ry(-yaw, [pW[0] / V_M - rootPosV[0], pW[1] / V_M - rootPosV[1], pW[2] / V_M - rootPosV[2]]);
    return mvec(mT(eulerMat(torso)), [pb[0] - PIVOT.torso[0], pb[1] - PIVOT.torso[1], pb[2] - PIVOT.torso[2]]);
  }
  // spec from hip point (metres) + yaw: rootPos (V) such that the hip joint midpoint [0,8,0] V lands on hipW
  const rootFromHip = hipW => [hipW[0] / V_M, hipW[1] / V_M - PIVOT.thighL[1], hipW[2] / V_M];
  const toV = p => [p[0] / V_M, p[1] / V_M, p[2] / V_M];
  const seatedTorso = [-0.06, 0, 0];
  function seatedHands(K, rootV, yaw, torso, t) {
    if (K.wheel) {
      const c = K.wheel, sw = 0.03 * Math.sin(t * 1.7);
      const l = Ry(K.yawS, [0.17, 0, 0]), r = Ry(K.yawS, [-0.17, 0, 0]);
      return { leftT: toTorsoSpace([c[0] + l[0], c[1] + sw, c[2] + l[2]], rootV, yaw, torso), rightT: toTorsoSpace([c[0] + r[0], c[1] - sw, c[2] + r[2]], rootV, yaw, torso), poleL: [1, -1, -0.2], poleR: [-1, -1, -0.2] };
    }
    // hands resting on the thighs, near the knees
    const P = K.Ps, kl = Ry(K.yawS, [0.13, 0.08, 0.26]), kr = Ry(K.yawS, [-0.13, 0.08, 0.26]);
    return { leftT: toTorsoSpace([P[0] + kl[0], P[1] + kl[1], P[2] + kl[2]], rootV, yaw, torso), rightT: toTorsoSpace([P[0] + kr[0], P[1] + kr[1], P[2] + kr[2]], rootV, yaw, torso), poleL: [1, -0.4, -0.6], poleR: [-1, -0.4, -0.6] };
  }
  // weapon: carry -> slung (jump carry across the chest) while walking up; seated with it slung
  function weaponSpec(cls, k, S, leftFree) {
    const P = POSTURE[cls];
    if (k <= 0) { S.wpn = P.carry; S.sw = 1; return; }
    if (k >= 1) { S.slung = true; S.wpn = slungPlacement(cls); S.sw = 0; return; }
    S.wpn = blendPlacement(P.carry, slungPlacement(cls), sm(k)); S.sw = 1 - sm(k); S.leftT = leftFree;
  }

  // leg IK for boarding (feet up to hip height and above, where the library solveLeg's abduction term is singular):
  // same rig and the same rigid-foot lift as solveLeg, abduction clamped, sagittal angle continuous through the horizontal.
  function legIK(side, target) {
    const th = "thigh" + side, sn = "shin" + side, hip = PIVOT[th], L = LEG_L, rot = {};
    let tgt = target.slice();
    for (let it = 0; it < 4; it++) {
      const dl = vsub(tgt, hip);
      const c = clampN(Math.atan2(dl[0], Math.max(1.0, Math.hypot(dl[1], dl[2]))), -0.45, 0.45);
      const d = Math.min(2 * L - 0.001, Math.max(0.6, Math.hypot(dl[1], dl[2])));
      const sK = Math.acos(clampN((d * d - 2 * L * L) / (2 * L * L), -1, 1));
      const phi = Math.atan2(-dl[2], -dl[1]);
      rot[th] = [phi - sK / 2, 0, c]; rot[sn] = [sK, 0, 0];
      const F = fk(rot), sole = vadd(F[sn].pos, mvec(F[sn].R, [0, -L, 0]));
      let low = 0; for (const z of [-1, 2]) low = Math.min(low, mvec(F[sn].R, [0, -L, z])[1] - mvec(F[sn].R, [0, -L, 0])[1]);
      const err = vsub(sole, vadd(target, [0, -low, 0]));
      if (vlen(err) < 0.005) break;
      tgt = vsub(tgt, err);
    }
    return { thigh: rot[th], shin: rot[sn] };
  }
  function legsFor(rootV, yaw, footLW, footRW) {
    const body = p => Ry(-yaw, [p[0] / V_M - rootV[0], p[1] / V_M - rootV[1], p[2] / V_M - rootV[2]]);
    return { L: legIK("L", body(footLW)), R: legIK("R", body(footRW)) };
  }
  const GET_IN = 1.9, GET_OUT = 1.7;
  function getInSpec(K, t) {
    const { s, hx, fl, E, Ps, yIn, yawS, sillX, zMid } = K;
    const dy = wrapPI(yawS - yIn);
    // hip path (metres, vehicle space)
    const hip = spline([
      [0.0, [E[0], 0.74, E[2]]],
      [0.42, [lp(E[0], hx + s * 0.55, 0.7), 0.66, lp(E[2], zMid, 0.3)]],
      [0.85, [hx + s * 0.30, 0.64, zMid]],
      [1.15, [hx - s * 0.05, fl + 0.5, lp(zMid, Ps[2], 0.6)]],
      [1.45, [Ps[0] + s * 0.06, Ps[1] + 0.07, Ps[2]]],
      [1.62, [Ps[0], Ps[1] - 0.025, Ps[2]]],
      [1.9, [Ps[0], Ps[1], Ps[2]]],
    ], t);
    const yaw = yIn + dy * sm((t - 1.0) / 0.55);
    // duck: torso pitched forward + head down while passing the frame, then upright in the seat
    const lean = eased([[0, [0.08, 0]], [0.12, [0.4, 0.25]], [0.35, [1.0, 0.45]], [0.8, [1.05, 0.4]], [1.2, [0.95, 0.3]], [1.55, [seatedTorso[0], 0]], [1.9, [seatedTorso[0], 0]]], t);
    const torso = [lean[0], 0.05 * Math.sin(PI * c01(t / 1.9)) * s, 0];
    const head = [lean[1], 0, 0];
    // feet
    const fL0 = K.standFoot(E, yIn, "L"), fR0 = K.standFoot(E, yIn, "R");
    const sill = side => { const v = Ry(yIn, side === "L" ? [0.12, 0, 0] : [-0.12, 0, 0]); return [sillX + v[0], fl, zMid + v[2]]; };
    const leadMoves = [
      { t0: 0.05, t1: 0.4, to: K.standFoot([lp(E[0], hx + s * 0.55, 0.85), 0, lp(E[2], zMid, 0.4)], yIn, K.lead), lift: 0.08 },
      { t0: 0.45, t1: 0.85, to: sill(K.lead), via: [hx + s * 0.12, fl + 0.14, zMid], lift: 0.04 },
      { t0: 1.2, t1: 1.5, to: K.seatFoot(K.lead), lift: 0.05 },
    ];
    const trailMoves = [
      { t0: 0.9, t1: 1.42, to: K.seatFoot(K.trail), via: [hx + s * 0.02, fl + 0.1, zMid], lift: 0.03 },
    ];
    const fLead = footPath(K.lead === "L" ? fL0 : fR0, leadMoves, t), fTrail = footPath(K.trail === "L" ? fL0 : fR0, trailMoves, t);
    if (t > 0.5 && t < 1.42) fTrail.planted = false;          // push-off: the rigid foot block rocks (no ankle), not a planted foot
    if (t > 0.85 && t < 1.2) fLead.planted = false;           // weight shift on the sill
    const fL = K.lead === "L" ? fLead : fTrail, fR = K.lead === "R" ? fLead : fTrail;
    const rootV = rootFromHip(hip);
    const S = { torso, head, pelvis: rootV, rootRot: [0, yaw, 0], legs: legsFor(rootV, yaw, fL.p, fR.p), footL: fL.planted, footR: fR.planted };
    // hands: stow the rifle (0.05..0.45), grab the door pillar (outer hand) during the climb, then seated hands
    const grabW = [hx + s * 0.02, 1.12, (K.hingeZ !== undefined ? K.hingeZ : zMid + 0.35)];
    const hands = seatedHands(K, rootV, yaw, torso, t);
    const grab = toTorsoSpace(grabW, rootV, yaw, torso), seatBack = toTorsoSpace([Ps[0], Ps[1] + 0.35, Ps[2] - 0.25], rootV, yaw, torso);
    const kStow = (t - 0.05) / 0.4;
    const leftFree = [1.6, 1.0, 2.4];
    weaponSpec(K.cls, kStow, S, leftFree);
    if (kStow >= 1) {
      const gw = sm((t - 0.45) / 0.25) * (1 - sm((t - 1.15) / 0.3)), sw2 = sm((t - 1.3) / 0.35);
      const outerIsL = (s > 0) === true;   // facing in, the left hand is toward +Z for s=+1 (pillar side)
      const restL = [1.6, 0.8, 2.4], restR = [-1.4, 0.8, 2.6];
      let L = v3lerp(restL, outerIsL ? grab : seatBack, gw), R = v3lerp(restR, outerIsL ? seatBack : grab, gw);
      L = v3lerp(L, hands.leftT, sw2); R = v3lerp(R, hands.rightT, sw2);
      S.leftT = L; S.rightT = R; S.poleL = hands.poleL; S.poleR = hands.poleR;
    }
    return S;
  }
  function getOutSpec(K, t) {
    const { s, hx, fl, E, Ps, yOut, yawS, sillX, zMid } = K;
    const dy = wrapPI(yOut - yawS);
    const land = 1.05;
    const hip = spline([
      [0.0, [Ps[0], Ps[1], Ps[2]]],
      [0.4, [lp(Ps[0], hx, 0.55), Ps[1] + 0.06, lp(Ps[2], zMid, 0.6)]],
      [0.72, [hx - s * 0.12, fl + 0.42, zMid]],
      [0.9, [hx + s * 0.32, fl + 0.38, zMid]],
      [land, [E[0] - s * 0.12, 0.56, lp(zMid, E[2], 0.8)]],
      [1.2, [E[0] - s * 0.06, 0.52, E[2]]],
      [1.45, [E[0], 0.71, E[2]]],
      [1.7, [E[0], 0.74, E[2]]],
    ], t);
    const yaw = yawS + dy * sm(t / 0.5);
    const lean = eased([[0, [seatedTorso[0], 0]], [0.22, [0.95, 0.4]], [0.95, [1.0, 0.35]], [1.15, [0.6, 0.15]], [1.6, [0.08, 0.05]], [1.7, [0.08, 0.05]]], t);
    const torso = [lean[0], 0, 0], head = [lean[1], 0, 0];
    const sill = side => { const v = Ry(yOut, side === "L" ? [0.12, 0, 0] : [-0.12, 0, 0]); return [sillX + s * 0.08 + v[0], fl, zMid + v[2]]; };
    const landP = side => K.standFoot([E[0] - s * 0.02, 0, E[2]], yOut, side);
    const mk = side => [
      { t0: side === "L" ? 0.08 : 0.13, t1: side === "L" ? 0.48 : 0.55, to: sill(side), lift: 0.06 },
      { t0: 0.76, t1: land, to: landP(side), via: [hx + s * 0.35, fl + 0.05, zMid], lift: 0.05 },
    ];
    const fL = footPath(K.seatFoot("L"), mk("L"), t), fR = footPath(K.seatFoot("R"), mk("R"), t);
    const rootV = rootFromHip(hip);
    const S = { torso, head, pelvis: rootV, rootRot: [0, yaw, 0], legs: legsFor(rootV, yaw, fL.p, fR.p), footL: fL.planted, footR: fR.planted };
    const hands = seatedHands(K, rootV, yaw, torso, 0);
    const grabW = [hx - s * 0.02, 1.12, (K.hingeZ !== undefined ? K.hingeZ : zMid + 0.35)];
    const grab = toTorsoSpace(grabW, rootV, yaw, torso);
    // draw the rifle back to carry after landing (1.25..1.65) — ends in the class idle / carry pose
    const kDraw = (t - 1.25) / 0.4;
    if (kDraw < 0) {
      S.slung = true; S.wpn = slungPlacement(K.cls); S.sw = 0;
      const gw = sm(t / 0.3) * (1 - sm((t - 0.85) / 0.2)), back = 1 - sm(t / 0.3);
      const restL = [1.6, 0.8, 2.4], restR = [-1.4, 0.8, 2.6];
      const outerIsL = s < 0;      // facing out, the left hand is toward -Z for s=+1
      S.leftT = v3lerp(v3lerp(restL, outerIsL ? grab : restL, gw), hands.leftT, back);
      S.rightT = v3lerp(v3lerp(restR, outerIsL ? restR : grab, gw), hands.rightT, back);
      S.poleL = [1, -1, -0.4]; S.poleR = [-1, -1, -0.4];
    } else {
      const P = POSTURE[K.cls], k = sm(kDraw);
      if (k >= 1) { S.wpn = P.carry; S.sw = 1; }
      else { S.wpn = blendPlacement(slungPlacement(K.cls), P.carry, k); S.sw = k; S.leftT = [1.6, 0.8, 2.4]; }
    }
    return S;
  }
  function seatedSpec(K, t) {
    const { Ps, yawS } = K, b = Math.sin(t / 3 * 2 * PI), b2 = Math.sin(t / 3 * 4 * PI);
    const hip = [Ps[0], Ps[1] + 0.004 * b2, Ps[2]];
    const torso = [seatedTorso[0] + 0.02 * b2, 0.04 * b, 0.01 * b];
    const rootV = rootFromHip(hip);
    const S = { torso, head: [0.04, 0.35 * Math.sin(t / 3 * 2 * PI + 0.7), 0], pelvis: rootV, rootRot: [0, yawS, 0],
      legs: legsFor(rootV, yawS, K.seatFoot("L"), K.seatFoot("R")), footL: true, footR: true, slung: true, wpn: slungPlacement(K.cls), sw: 0 };
    Object.assign(S, seatedHands(K, rootV, yawS, torso, t));
    return S;
  }
  function turretSpec(K, t) {
    const { Ps, yawS } = K, w = Math.sin(t / 3 * 2 * PI), b = Math.sin(t / 3 * 4 * PI);
    const feet = Ps;                       // stand: seat.pos is the feet point on the gunner platform
    const rootV = [feet[0] / V_M + 0.12 * w, feet[1] / V_M - 0.2 + 0.05 * b, feet[2] / V_M];
    const torso = [0.12 + 0.02 * b, 0.05 * w, 0.01 * w];
    const fl = K.standFoot(feet, yawS, "L", feet[1]), fr = K.standFoot(feet, yawS, "R", feet[1]);
    let leftT = [1.3, 2.6, 5.6], rightT = [-1.3, 2.6, 5.6];
    if (K.grips) {
      const g = K.grips, l = Ry(yawS, [0.11, 0, 0]), r = Ry(yawS, [-0.11, 0, 0]);
      leftT = toTorsoSpace([g[0] + l[0], g[1], g[2] + l[2]], rootV, yawS, torso); rightT = toTorsoSpace([g[0] + r[0], g[1], g[2] + r[2]], rootV, yawS, torso);
    }
    return { torso, head: [0.0, 0.45 * Math.sin(t / 3 * 2 * PI + 1.2), 0], pelvis: rootV, rootRot: [0, yawS, 0],
      legs: legsFor(rootV, yawS, fl, fr), footL: true, footR: true, slung: true, wpn: slungPlacement(K.cls), sw: 0,
      leftT, rightT, poleL: [1, -1, -0.4], poleR: [-1, -1, -0.4] };
  }
  const CLIP_DEFS = {
    get_in_seat: { duration: GET_IN, loop: false, spec: getInSpec, events: [{ t: 0.05, type: "weapon_stow" }, { t: 0.4, type: "footstep", foot: "lead" }, { t: 0.85, type: "step_up" }, { t: 1.45, type: "seat" }] },
    get_out_seat: { duration: GET_OUT, loop: false, spec: getOutSpec, events: [{ t: 0.5, type: "footstep", foot: "L" }, { t: 0.76, type: "hop" }, { t: 1.05, type: "land" }, { t: 1.25, type: "weapon_draw" }] },
    seated_idle: { duration: 3.0, loop: true, spec: seatedSpec, events: [] },
    turret_stand: { duration: 3.0, loop: true, spec: turretSpec, events: [] },
  };
  function makeKit(door, seat, opts) {
    const K = boardSetup(door, seat, opts);
    K.wheel = seat.wheel || null; K.grips = seat.grips || null; K.hingeZ = door.hingeZ;
    return K;
  }
  // add(cls, action, def) exactly like buildAnims' add; clip space = vehicle space (metres in rootPos after baking)
  function authorHumveeClips(add, door, seat, opts) {
    opts = opts || {};
    const classes = opts.classes || ["rifleman"];
    const standSeat = opts.standSeat || seat;
    for (const cls of classes) {
      const K = makeKit(door, seat, { cls }), KS = makeKit(door, Object.assign({}, standSeat, { pose: "stand" }), { cls });
      for (const [action, d] of Object.entries(CLIP_DEFS)) {
        const kit = action === "turret_stand" ? KS : K;
        add(cls, action, { duration: d.duration, loop: d.loop, rootMotion: true, space: "vehicle", checkGround: false, events: d.events.map(e => Object.assign({}, e)),
          door: { hinge: door.hinge.slice(), entry: door.entry.slice(), side: door.side }, seat: { pos: (action === "turret_stand" ? standSeat : seat).pos.slice(), yaw: (action === "turret_stand" ? standSeat : seat).yaw || 0 },
          gen: t => d.spec(kit, t) });
      }
    }
  }
  const kitCache = new Map();
  function humveeBoardPose(kind, t, door, seat, opts) {
    opts = opts || {};
    const cls = opts.cls || "rifleman";
    const d = CLIP_DEFS[kind];
    if (!d) throw new Error("humveeBoardPose: unknown clip " + kind);
    const key = JSON.stringify([cls, door, seat, kind === "turret_stand"]);
    let K = kitCache.get(key);
    if (!K) { K = makeKit(door, kind === "turret_stand" ? Object.assign({}, seat, { pose: "stand" }) : seat, { cls }); kitCache.set(key, K); }
    const tt = d.loop ? ((t % d.duration) + d.duration) % d.duration : clampN(t, 0, d.duration);
    const S = d.spec(K, tt);
    const fr = finalizeFrame(cls, S, null);
    const rot = {}; for (const k of Object.keys(fr.rot)) rot[k] = fr.rot[k].slice();
    // derived points (vehicle space, metres) for checks / debug
    const F = fk(fr.rot), R0 = eulerMat(fr.rootRot);
    const P = v => { const q = mvec(R0, v); return [(fr.rootPos[0] + q[0]) * V_M, (fr.rootPos[1] + q[1]) * V_M, (fr.rootPos[2] + q[2]) * V_M]; };
    const headTop = P(vadd(F.head.pos, mvec(F.head.R, HEAD_TOP_V)));
    const soleL = P(vadd(F.shinL.pos, mvec(F.shinL.R, [0, -LEG_L, 0]))), soleR = P(vadd(F.shinR.pos, mvec(F.shinR.R, [0, -LEG_L, 0])));
    const hip = P([0, PIVOT.thighL[1], 0]);
    return { rootPos: fr.out.slice(30, 33), rootYaw: fr.rootRot[1], rootRot: fr.rootRot.slice(), rot, weaponMount: fr.out.slice(36, 39),
      slung: !!S.slung, supportW: fr.out[39], flags: fr.out[43], out: fr.out, duration: d.duration, loop: d.loop,
      points: { headTop, soleL, soleR, hip } };
  }

  return { makeHumveeSim, humveeDemoTrack, humveeAirdrop, doorAngle, authorHumveeClips, humveeBoardPose, MODES, MAX_STEER, CLIP_DEFS, HEAD_TOP_V };
})();
function makeHumveeSim(geo) { return HUMVEE_MOTION.makeHumveeSim(geo); }
function humveeDemoTrack() { return HUMVEE_MOTION.humveeDemoTrack(); }
function humveeAirdrop(t, opts) { return HUMVEE_MOTION.humveeAirdrop(t, opts); }
function doorAngle(t, open, openAngle) { return HUMVEE_MOTION.doorAngle(t, open, openAngle); }
function authorHumveeClips(add, door, seat, opts) { return HUMVEE_MOTION.authorHumveeClips(add, door, seat, opts); }
function humveeBoardPose(kind, t, door, seat, opts) { return HUMVEE_MOTION.humveeBoardPose(kind, t, door, seat, opts); }
/* === HUMVEE MOTION END === */
