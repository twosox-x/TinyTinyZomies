// Giant Lab scenes (PREVIEW ONLY, PENDING OWNER REVIEW): the 3 giant designs (Hulk / Behemoth / Colossus), each with its own
// gait, attack and death; uranium sacs that drip and BURST (as the giant is shot down, and all at once when it dies); the
// Behemoth's and Colossus' falls crush what they land on; an assault on a defended wall line with parked cars.
const GIANTS = new Proxy([], { get: (o, k) => /^\d+$/.test(k) ? giantModel(+k) : k === "length" ? GIANT_TIERS.length : o[k] });   // lazy, baked
const gSm = x => smooth(x), gL = lerp;
const G_SAC_BURST = [{ r: 2.0, unit: 40, struct: 100 }, { r: 3.5, unit: 60, struct: 250 }, { r: 5.5, unit: 90, struct: 500 }];   // proposal
const G_FALL = [null, { unit: 999, struct: 3000 }, { unit: 999, struct: 3000, core: { unit: 200, struct: 1500 } }];               // proposal

// ---- actor: outer (world) > tilt (death fall) > root (instantiated model)
function makeGiant(i) {
  const m = GIANTS[i], outer = new THREE.Group(), tilt = new THREE.Group(), root = inst(m.name);
  root.userData.markers.forEach(k => k.visible = false);
  outer.add(tilt); tilt.add(root); own(outer);
  const G = root.userData.groups;
  const glow = new THREE.PointLight(0x9dff3a, 0, m.tier.h * 1.6, 2); glow.position.set(0, m.rig.pivots.torso[1] * 0.3, 0.1 * m.rig.S); G.torso.add(glow);
  const sacs = m.parts.filter(p => p.sac).map((p, k) => ({ name: p.name, g: G[p.name], alive: true, pop: -1, ph: k * 1.7 }));
  const order = sacs.map((_, k) => k).sort((a, b) => ((a * 7919) % 13) - ((b * 7919) % 13));
  return { m, T: m.tier, rig: m.rig, outer, tilt, root, G, glow, sacs, order, last: null, prev: null, blend: 1, clip: null, dripAcc: m.drips.map(() => Math.random()), lastFoot: [0, 0], bounce: 0 };
}
function legIK(R, hip, F, out, n, roll) {   // Hulk (v1): sagittal leg IK
  const dz = F[2] - hip[2], dy = F[1] - hip[1], D = Math.min(Math.hypot(dz, dy), (R.L1 + R.L2) * 0.999);
  const phi = Math.atan2(dz, -dy), a = Math.acos(Math.max(-1, Math.min(1, (R.L1 * R.L1 + D * D - R.L2 * R.L2) / (2 * R.L1 * D)))), b = Math.acos(Math.max(-1, Math.min(1, (R.L2 * R.L2 + D * D - R.L1 * R.L1) / (2 * R.L2 * D))));
  const t1 = phi + a, t2 = phi - b;
  out["thigh" + n] = [-t1, 0, 0]; out["shin" + n] = [-(t2 - t1), 0, 0]; out["foot" + n] = [t2 + (roll || 0), 0, 0];
}
// ---- HULK (tier 1): the v1 clips (owner: the Hulk is right as it is)
function walkPose(A, t, pace) {
  const R = A.rig, S = R.S, T = A.T, cyc = T.cycle, duty = 0.66, u = (t / cyc) % 1, L = T.speed * cyc * duty * (pace === undefined ? 1 : pace);
  const lift = 0.045 * S, rot = {};
  const bob = 0.008 * S * Math.cos(4 * PI * (u - 0.12)), py = R.hip - 0.022 * S + bob;
  const pel = [0.012 * S * Math.sin(2 * PI * u), py, 0];
  const feet = [];
  for (const [n, off, s] of [["L", 0, 1], ["R", 0.5, -1]]) {
    const ph = (u + off) % 1; let z, y = R.ankle, roll = 0;
    if (ph < duty) { z = L / 2 - L * (ph / duty); }
    else { const q = (ph - duty) / (1 - duty); z = -L / 2 + L * gSm(q); y += lift * Math.sin(PI * q); roll = -0.35 * Math.sin(PI * q); }
    legIK(R, [s * R.hipX + pel[0] * 0, py, pel[2]], [s * R.hipX, y, z], rot, n, roll);
    feet.push(ph < 0.04);
  }
  const sw = Math.sin(2 * PI * u), b2 = Math.cos(4 * PI * (u - 0.1));
  rot.pelvis = [0, 0.05 * sw, 0];
  rot.torso = [0.17 + 0.03 * b2, -0.09 * sw, 0.07 * sw];
  rot.head = [-0.2 - 0.03 * b2, 0.12 * sw, -0.05 * sw];
  rot.upperArmL = [-0.12 - 0.3 * sw, 0, 0.14]; rot.forearmL = [-0.35 - 0.15 * Math.max(0, sw), 0, 0];
  rot.upperArmR = [-0.02 + 0.16 * Math.sin(2 * PI * u - 0.6), 0, -0.1]; rot.forearmR = [-0.18, 0, 0];
  return { pel, rot, feet };
}
function idlePose(A, t) {
  const R = A.rig, S = R.S, w = Math.sin(t * 0.9), j = Math.exp(-Math.pow(((t % 5.2) - 3.1) * 5, 2)), rot = {};
  const py = R.hip - 0.03 * S + 0.004 * S * w;
  legIK(R, [R.hipX, py, 0], [R.hipX, R.ankle, 0.04 * S], rot, "L"); legIK(R, [-R.hipX, py, 0], [-R.hipX, R.ankle, -0.035 * S], rot, "R");
  rot.torso = [0.2 + 0.025 * w, 0.06 * Math.sin(t * 0.4), 0.03 * w]; rot.head = [-0.22 - 0.03 * w + 0.15 * j, 0.5 * j * Math.sin(t * 7), 0.15 * j];
  rot.upperArmL = [-0.1 + 0.04 * w, 0, 0.16]; rot.forearmL = [-0.4, 0, 0]; rot.upperArmR = [0.02, 0, -0.12]; rot.forearmR = [-0.15, 0, 0];
  return { pel: [0, py, 0], rot, feet: [false, false] };
}
// slam: wind up both arms overhead, smash both fists into the ground in front (impact at 56 %), recover
function slamPose(A, t) {
  const R = A.rig, S = R.S, D = A.T.slam, s = Math.min(t / D, 1), rot = {};
  const w = gSm(s / 0.42), m = Math.pow(clamp01((s - 0.42) / 0.14), 1.6), r = gSm((s - 0.72) / 0.28);
  const k = w * (1 - m), hit = m * (1 - r);
  const py = R.hip - 0.03 * S - 0.02 * S * w - 0.06 * S * hit + 0.05 * S * r * 0;
  legIK(R, [R.hipX, py, 0], [R.hipX, R.ankle, 0.06 * S], rot, "L"); legIK(R, [-R.hipX, py, 0], [-R.hipX, R.ankle, -0.05 * S], rot, "R");
  const pitch = gL(gL(0.3, -0.14, w), 0.98, m) * (1 - r) + 0.3 * r;
  rot.torso = [pitch, 0, 0];
  rot.head = [gL(gL(-0.32, -0.1, w), -0.9, m) * (1 - r) - 0.32 * r, 0, 0];
  const up = gL(gL(-0.1, -2.95, w), -1.0, m) * (1 - r) - 0.1 * r, fo = gL(gL(-0.3, -0.75, w), -0.05, m) * (1 - r) - 0.3 * r;
  rot.upperArmL = [up, 0, gL(0.15, -0.12, k) * (1 - r) + 0.14 * r]; rot.forearmL = [fo, 0, 0];
  rot.upperArmR = [up + 0.05, 0, gL(-0.12, 0.12, k) * (1 - r) - 0.1 * r]; rot.forearmR = [fo, 0, 0];
  return { pel: [0, py, 0.02 * S * hit], rot, feet: [false, false], impact: s >= 0.56 };
}
// death: staggers back, knees buckle (kneel at 50 %), falls forward on its face (ground at 88 %), sacs burst
function deathPose(A, t) {
  const R = A.rig, S = R.S, D = A.T.slam * 1.7, s = Math.min(t / D, 1), rot = {};
  const st = gSm(s / 0.18), kn = gSm((s - 0.16) / 0.34), fa = Math.pow(clamp01((s - 0.48) / 0.4), 1.7), bo = Math.sin(PI * clamp01((s - 0.88) / 0.12)) * 0.05;
  const kneelY = R.L1 * Math.cos(0.3) + 0.05 * S;
  const py = gL(R.hip - 0.03 * S, kneelY, kn);
  if (kn < 0.999) { legIK(R, [R.hipX, py, 0], [R.hipX, R.ankle, 0.03 * S], rot, "L"); legIK(R, [-R.hipX, py, 0], [-R.hipX, R.ankle, -0.06 * S], rot, "R"); }
  for (const n of ["L", "R"]) {   // blend IK legs into the kneel (thigh slightly forward, shins flat behind)
    const ik = rot["thigh" + n] || [0, 0, 0], iks = rot["shin" + n] || [0, 0, 0], ikf = rot["foot" + n] || [0, 0, 0];
    rot["thigh" + n] = [gL(ik[0], -0.3, kn), 0, 0]; rot["shin" + n] = [gL(iks[0], 1.87, kn), 0, 0]; rot["foot" + n] = [gL(ikf[0], -0.9, kn), 0, 0];
  }
  rot.torso = [gL(gL(0.3, -0.25, st), 0.35, kn) + 0.25 * fa, 0.15 * st * (1 - kn), 0.1 * kn];
  rot.head = [gL(-0.32, -0.6, st) * (1 - fa) + 0.2 * fa, 0.3 * kn, 0];
  rot.upperArmL = [gL(gL(-0.1, -1.4, st), -0.3, kn) - 2.2 * fa, 0, 0.3 * st + 0.3 * fa]; rot.forearmL = [gL(-0.3, -0.9, st) + 0.6 * fa, 0, 0];
  rot.upperArmR = [gL(gL(0, -0.9, st), 0.1, kn) - 1.6 * fa, 0, -0.25 * st - 0.35 * fa]; rot.forearmR = [-0.3 + 0.2 * fa, 0, 0];
  return { pel: [0, py, 0.05 * S * kn], rot, feet: [false, false], tilt: [1.22 * fa - bo, 0.08 * S], landed: s >= 0.88 };
}

// ---- BEHEMOTH (tier 2): knuckle-walker. Hind legs (knees forward) + arms as front legs (elbows back), 4-beat lateral gait.
const g_rotX = (v, a) => [v[0], v[1] * Math.cos(a) - v[2] * Math.sin(a), v[1] * Math.sin(a) + v[2] * Math.cos(a)];
function g_ik2(L1, L2, dz, dy, back) {
  const D = Math.min(Math.hypot(dz, dy), (L1 + L2) * 0.999), phi = Math.atan2(dz, -dy);
  const a = Math.acos(Math.max(-1, Math.min(1, (L1 * L1 + D * D - L2 * L2) / (2 * L1 * D)))), b = Math.acos(Math.max(-1, Math.min(1, (L2 * L2 + D * D - L1 * L1) / (2 * L2 * D))));
  return back ? [phi - a, phi + b] : [phi + a, phi - b];
}
// legs: pel = pelvis pivot (root space); feet [{ x, y, z, roll }] L, R
function g_legs(A, rot, pel, feet) {
  const R = A.rig;
  feet.forEach((f, i) => {
    const n = i ? "R" : "L", s = i ? -1 : 1, hx = s * R.hipX + pel[0], dx = f.x - hx, dy = f.y - pel[1], dz = f.z - pel[2];
    const rz = Math.atan2(dx, -dy), [t1, t2] = g_ik2(R.L1, R.L2, dz, -Math.hypot(dx, dy), false);
    rot["thigh" + n] = [-t1, 0, rz]; rot["shin" + n] = [-(t2 - t1), 0, 0]; rot["foot" + n] = [t2 + (f.roll || 0), 0, -rz];
  });
}
// Behemoth arms as front legs: torso pitch p (only pitch is used for the shoulder positions), hands [{ x, y, z }] = wrist targets
function g_arms(A, rot, pel, p, hands) {
  const R = A.rig, pv = R.pivots, tp = [pel[0] + pv.torso[0] - pv.pelvis[0], pel[1] + pv.torso[1] - pv.pelvis[1], pel[2] + pv.torso[2] - pv.pelvis[2]];
  hands.forEach((h, i) => {
    const n = i ? "R" : "L", s = i ? -1 : 1, rel = g_rotX([s * R.sh[0] - pv.torso[0], R.sh[1] - pv.torso[1], R.sh[2] - pv.torso[2]], p);
    const sh = [tp[0] + rel[0], tp[1] + rel[1], tp[2] + rel[2]], dx = h.x - sh[0], dy = h.y - sh[1], dz = h.z - sh[2];
    const rz = Math.atan2(dx, -dy), [t1, t2] = g_ik2(R.A1, R.A2, dz, -Math.hypot(dx, dy), true);
    rot["upperArm" + n] = [-t1 - p, 0, rz]; rot["forearm" + n] = [-(t2 - t1), 0, 0];
  });
}
const g_gait = (ph, duty, L, lift) => {   // stance slides back (ground-locked at the walk speed), swing arcs forward
  if (ph < duty) return { z: L / 2 - L * (ph / duty), y: 0, down: true, roll: 0 };
  const q = (ph - duty) / (1 - duty); return { z: -L / 2 + L * gSm(q), y: lift * Math.sin(PI * q), down: false, roll: -0.3 * Math.sin(PI * q) };
};
function walk2(A, t) {
  const R = A.rig, S = R.S, T = A.T, cyc = T.cycle, duty = 0.7, u = (t / cyc) % 1, L = T.speed * cyc * duty, rot = {};
  const pel = [0.012 * S * Math.sin(2 * PI * u), R.hip - 0.02 * S + 0.008 * S * Math.cos(4 * PI * (u - 0.05)), R.hipZ], p = 0.02 * Math.cos(4 * PI * u);
  const g = k => g_gait((u + k) % 1, duty, L, 0.05 * S), LH = g(0), LF = g(0.75), RH = g(0.5), RF = g(0.25);
  g_legs(A, rot, pel, [{ x: R.hipX, y: R.ankle + LH.y, z: R.hipZ + LH.z, roll: LH.roll }, { x: -R.hipX, y: R.ankle + RH.y, z: R.hipZ + RH.z, roll: RH.roll }]);
  g_arms(A, rot, pel, p, [{ x: R.sh[0], y: R.wrist + LF.y * 1.5, z: R.sh[2] + LF.z }, { x: -R.sh[0], y: R.wrist + RF.y * 1.5, z: R.sh[2] + RF.z }]);
  rot.torso = [p, 0.035 * Math.sin(2 * PI * u), 0.03 * Math.sin(2 * PI * u + 1)];
  rot.head = [-0.04 + 0.06 * Math.sin(4 * PI * u), 0.16 * Math.sin(2 * PI * u + 1.2), 0.04 * Math.sin(2 * PI * u)];
  const hit = k => { const ph = (u + k) % 1; return ph < 0.035; };
  return { pel, rot, feet: [hit(0) || hit(0.75), hit(0.5) || hit(0.25)] };
}
function stance2(A, t, crouch) {   // all fours, breathing
  const R = A.rig, S = R.S, w = Math.sin(t * 0.8), rot = {}, pel = [0, R.hip - 0.025 * S - (crouch || 0) + 0.004 * S * w, R.hipZ], p = 0.015 * w;
  g_legs(A, rot, pel, [{ x: R.hipX, y: R.ankle, z: R.hipZ + 0.03 * S }, { x: -R.hipX, y: R.ankle, z: R.hipZ - 0.03 * S }]);
  g_arms(A, rot, pel, p, [{ x: R.sh[0] * 1.05, y: R.wrist, z: R.sh[2] + 0.02 * S }, { x: -R.sh[0] * 1.05, y: R.wrist, z: R.sh[2] - 0.02 * S }]);
  const j = Math.exp(-Math.pow(((t % 6) - 3.5) * 4, 2));
  rot.torso = [p, 0, 0]; rot.head = [-0.05 + 0.03 * w - 0.25 * j, 0.35 * Math.sin(t * 0.5) * (1 - j), 0];
  return { pel, rot, feet: [false, false] };
}
const g_mix = (a, b, k) => ({ pel: a.pel.map((v, i) => gL(v, b.pel[i], k)), rot: Object.fromEntries(Object.keys(Object.assign({}, a.rot, b.rot)).map(n => [n, (a.rot[n] || [0, 0, 0]).map((v, i) => gL(v, (b.rot[n] || [0, 0, 0])[i], k))])) });
// rear up on the hind legs (roar), both fists overhead, slam them down in front (impact 60 %), drop back onto all fours
function slam2(A, t) {
  const R = A.rig, S = R.S, D = A.T.slam, s = Math.min(t / D, 1), rot = {};
  const w = gSm(s / 0.45), m = Math.pow(clamp01((s - 0.45) / 0.15), 1.6), r = gSm((s - 0.74) / 0.26);
  const p = gL(gL(0, -1.05, w), 0.32, m), pel = [0, R.hip - 0.02 * S - 0.03 * S * w * (1 - m) - 0.05 * S * m, R.hipZ - 0.03 * S * w * (1 - m) + 0.04 * S * m];
  g_legs(A, rot, pel, [{ x: R.hipX, y: R.ankle, z: R.hipZ + 0.04 * S }, { x: -R.hipX, y: R.ankle, z: R.hipZ - 0.02 * S }]);
  const up = gL(gL(0, -2.5, w), -0.55, m), fo = gL(gL(0, -0.7, w), -0.05, m);
  rot.upperArmL = [up, 0, gL(0.05, 0.35, w * (1 - m))]; rot.upperArmR = [up + 0.05, 0, -gL(0.05, 0.35, w * (1 - m))]; rot.forearmL = [fo, 0, 0]; rot.forearmR = [fo, 0, 0];
  rot.torso = [p, 0, 0]; rot.head = [gL(gL(0, 0.55, w), -0.5, m), 0, 0];
  let P = { pel, rot };
  if (r > 0) P = g_mix(P, stance2(A, t), r);
  const loc = [0, -0.33 * S, 0.02 * S];
  return Object.assign(P, { feet: [false, false], impact: s >= 0.6, impactAt: [{ part: "forearmL", at: loc }, { part: "forearmR", at: loc }] });
}
// shot through: rears in pain, the front buckles, it rolls forward onto its right side (lands at 82 %): crushes what it lands on
function death2(A, t) {
  const R = A.rig, S = R.S, D = A.T.slam * 1.6, s = Math.min(t / D, 1);
  const st = gSm(s / 0.22), bk = gSm((s - 0.18) / 0.3), fa = Math.pow(clamp01((s - 0.42) / 0.4), 1.7), bo = Math.sin(PI * clamp01((s - 0.82) / 0.18)) * 0.06;
  const P = stance2(A, t, 0.06 * S * bk), rot = P.rot;
  rot.torso = [gL(-0.35 * st, 0.25, bk), 0.1 * st, 0.15 * bk];
  rot.head = [gL(0.45 * st, -0.2, bk) + 0.3 * fa, 0.3 * bk, 0.2 * fa];
  for (const n of ["L", "R"]) { const a = rot["upperArm" + n], f = rot["forearm" + n]; rot["upperArm" + n] = [gL(a[0], -0.9, bk), 0, a[2] + (n === "L" ? 0.2 : -0.6) * fa]; rot["forearm" + n] = [gL(f[0], 1.4, bk), 0, 0]; }
  for (const n of ["L", "R"]) rot["thigh" + n] = [rot["thigh" + n][0] - 0.5 * fa, 0, rot["thigh" + n][2] + (n === "L" ? 0.3 : -0.1) * fa];
  return { pel: P.pel, rot, feet: [false, false], tilt: [0.6 * fa, 0.3 * S, -(1.25 * fa - bo), -0.3 * S], landed: s >= 0.82, crushAt: { part: "torso", at: [-0.1 * S, 0.05 * S, 0.5 * S], r: 0.45 * S } };
}

// ---- COLOSSUS (tier 3): ponderous swaying shuffle (hips over the stance foot), sumo stomp, kneels while the core bursts, falls on its face
function walk3(A, t) {
  const R = A.rig, S = R.S, T = A.T, cyc = T.cycle, duty = 0.74, u = (t / cyc) % 1, L = T.speed * cyc * duty, rot = {};
  const side = Math.cos(2 * PI * (u - duty / 2)), pel = [0.045 * S * side, R.hip - 0.02 * S + 0.01 * S * Math.cos(4 * PI * (u - 0.08)), 0];
  const fL = g_gait(u, duty, L, 0.035 * S), fR = g_gait((u + 0.5) % 1, duty, L, 0.035 * S);
  g_legs(A, rot, pel, [{ x: R.hipX, y: R.ankle + fL.y, z: fL.z, roll: fL.roll * 0.5 }, { x: -R.hipX, y: R.ankle + fR.y, z: fR.z, roll: fR.roll * 0.5 }]);
  const tw = (k, f) => 0.35 * Math.max(0, Math.sin(t * f + k)) ** 8;   // twitches
  rot.torso = [0.1 + 0.02 * Math.cos(4 * PI * u), 0.05 * Math.sin(2 * PI * u), -0.11 * side];
  rot.head = [-0.08, -0.08 * Math.sin(2 * PI * u), 0.09 * side];
  rot.upperArmR = [-0.08 - 0.22 * Math.cos(2 * PI * u - 0.7), 0, -0.14 - 0.05 * side]; rot.forearmR = [-0.25, 0, 0];
  rot.upperArmL = [0.15 + 0.15 * Math.sin(2 * PI * u - 1.5), 0, 0.08]; rot.forearmL = [-0.6 + tw(0, 3.1), 0, 0];
  rot.upperArmX = [-0.3 + tw(1, 4.3) - tw(2, 2.7), 0.2 * Math.sin(t * 1.7), 0.2 + tw(3, 3.7)]; rot.forearmX = [-0.5 - tw(4, 5.1), 0, 0];
  return { pel, rot, feet: [u < 0.03, ((u + 0.5) % 1) < 0.03] };
}
function idle3(A, t) {
  const R = A.rig, S = R.S, w = Math.sin(t * 0.6), rot = {}, pel = [0.02 * S * w, R.hip - 0.025 * S, 0];
  g_legs(A, rot, pel, [{ x: R.hipX, y: R.ankle, z: 0.03 * S }, { x: -R.hipX, y: R.ankle, z: -0.03 * S }]);
  const tw = (k, f) => 0.4 * Math.max(0, Math.sin(t * f + k)) ** 8;
  rot.torso = [0.1 + 0.02 * w, 0.05 * Math.sin(t * 0.3), -0.05 * w]; rot.head = [-0.1 + 0.05 * Math.sin(t * 0.7), 0.25 * Math.sin(t * 0.35), 0.05 * w];
  rot.upperArmR = [-0.05, 0, -0.15]; rot.forearmR = [-0.3, 0, 0]; rot.upperArmL = [0.2, 0, 0.1]; rot.forearmL = [-0.7 + tw(0, 2.3), 0, 0];
  rot.upperArmX = [-0.4 + tw(1, 3.3), 0.3 * Math.sin(t * 1.1), 0.25 + tw(2, 2.9)]; rot.forearmX = [-0.6 - tw(3, 4.1), 0, 0];
  return { pel, rot, feet: [false, false] };
}
// sumo stomp: weight onto the left, the right knee rises high, arms out; stomps down (impact 58 %): shockwave + radiation pulse
function stomp3(A, t) {
  const R = A.rig, S = R.S, D = A.T.slam, s = Math.min(t / D, 1), rot = {};
  const w = gSm(s / 0.45), m = Math.pow(clamp01((s - 0.45) / 0.13), 2), r = gSm((s - 0.72) / 0.28), up = w * (1 - m);
  const pel = [0.07 * S * w * (1 - r), R.hip - 0.025 * S - 0.05 * S * m * (1 - r) + 0.01 * S * up, 0];
  g_legs(A, rot, pel, [{ x: R.hipX, y: R.ankle, z: 0.02 * S }, { x: -R.hipX - 0.02 * S * up, y: R.ankle + 0.24 * S * up, z: 0.07 * S * up }]);
  rot.torso = [gL(0.1, -0.06, up) + 0.18 * m * (1 - r), 0, gL(0, -0.16, w) * (1 - r)];
  rot.head = [gL(-0.08, -0.35, up) + 0.15 * m * (1 - r), 0, 0.1 * w * (1 - r)];
  rot.upperArmR = [-0.4 * up, 0, gL(-0.14, -1.25, up)]; rot.forearmR = [-0.5 * up - 0.25, 0, 0];
  rot.upperArmL = [0.1, 0, gL(0.08, 0.9, up)]; rot.forearmL = [-0.6, 0, 0];
  rot.upperArmX = [-0.3 - 0.8 * up, 0, 0.2 + 0.6 * up]; rot.forearmX = [-0.5, 0, 0];
  return { pel, rot, feet: [false, false], impact: s >= 0.58, impactAt: [{ part: "footR", at: [0, -R.ankle * 0.5, 0.05 * S] }], pulse: true };
}
// shot through: staggers, sinks to its knees, the core bursts (52 %), slumps and falls forward on its face (lands at 88 %)
function death3(A, t) {
  const R = A.rig, S = R.S, D = A.T.slam * 1.8, s = Math.min(t / D, 1), rot = {};
  const st = gSm(s / 0.18), kn = gSm((s - 0.14) / 0.32), fa = Math.pow(clamp01((s - 0.58) / 0.3), 1.6), bo = Math.sin(PI * clamp01((s - 0.88) / 0.12)) * 0.05;
  const kneelY = R.L1 * Math.cos(0.3) + 0.06 * S, py = gL(R.hip - 0.025 * S, kneelY, kn);
  if (kn < 0.999) g_legs(A, rot, [0, py, 0], [{ x: R.hipX, y: R.ankle, z: 0.03 * S }, { x: -R.hipX, y: R.ankle, z: -0.05 * S }]);
  for (const n of ["L", "R"]) {
    const ik = rot["thigh" + n] || [0, 0, 0], iks = rot["shin" + n] || [0, 0, 0], ikf = rot["foot" + n] || [0, 0, 0];
    rot["thigh" + n] = [gL(ik[0], -0.3, kn), 0, 0]; rot["shin" + n] = [gL(iks[0], 1.87, kn), 0, 0]; rot["foot" + n] = [gL(ikf[0], -0.9, kn), 0, 0];
  }
  const core = clamp01((s - 0.5) / 0.08);
  rot.torso = [gL(gL(0.1, -0.28, st), 0.15, kn) - 0.2 * core * (1 - fa) + 0.3 * fa, 0.12 * st * (1 - kn), 0.06 * kn];
  rot.head = [gL(-0.08, -0.6, st) * (1 - fa) + 0.25 * fa, 0.3 * kn, 0];
  rot.upperArmR = [gL(gL(-0.05, -1.3, st), 0.1, kn) - 2.0 * fa, 0, -0.3 * st - 0.3 * fa]; rot.forearmR = [-0.3 + 0.3 * fa, 0, 0];
  rot.upperArmL = [gL(0.15, -0.8, st) + 0.5 * kn, 0, 0.4 * kn]; rot.forearmL = [-0.9, 0, 0];
  rot.upperArmX = [-0.9 * st + 0.6 * kn, 0, 0.5 * kn]; rot.forearmX = [-1.0 + 0.5 * kn, 0, 0];
  return { pel: [0, py, 0.05 * S * kn], rot, feet: [false, false], tilt: [1.22 * fa - bo, 0.08 * S, 0, 0], coreBurst: s >= 0.52, coreAt: { part: "torso", at: [0, 0.22 * S, 0.15 * S], r: 0.5 * S },
           landed: s >= 0.88, crushAt: { part: "torso", at: [0, 0.05 * S, 0.1 * S], r: 0.4 * S } };
}

const g_hulkFist = A => [{ part: "forearmL", at: [0, -0.3 * A.rig.S, 0.06 * A.rig.S] }, { part: "forearmR", at: [0, -0.3 * A.rig.S, 0.06 * A.rig.S] }];
const GIANT_CLIPS = {
  walk: [walkPose, walk2, walk3],
  idle: [idlePose, (A, t) => stance2(A, t), idle3],
  slam: [(A, t) => Object.assign(slamPose(A, t), { impactAt: g_hulkFist(A) }), slam2, stomp3],
  death: [deathPose, death2, death3],
};
function applyGiant(A, P, dt) {
  const extra = P;
  if (A.blend < 1 && A.prev) { A.blend = Math.min(1, A.blend + dt / 0.35); P = Object.assign(g_mix(A.prev, P, gSm(A.blend)), { feet: P.feet }); }
  A.last = P;
  for (const [n, g] of Object.entries(A.G)) { if (n.startsWith("sac")) continue; const r = P.rot[n] || [0, 0, 0]; g.rotation.set(r[0], r[1], r[2], "XYZ"); }
  A.G.pelvis.position.set(P.pel[0], P.pel[1], P.pel[2]);
  const tl = extra.tilt || [0, 0, 0, 0];
  A.tilt.position.set(tl[3] || 0, 0, tl[1]); A.tilt.rotation.set(tl[0], 0, tl[2] || 0); A.root.position.set(-(tl[3] || 0), 0, -tl[1]);
  return extra;
}
function poseGiant(A, clip, t, dt) { if (A.clip !== clip) { if (A.last) { A.prev = A.last; A.blend = 0; } A.clip = clip; } return applyGiant(A, GIANT_CLIPS[clip][A.T.tier - 1](A, t), dt || 0); }
const g_wp = (A, spec) => { const g = A.G[spec.part]; g.updateWorldMatrix(true, false); const v = new THREE.Vector3(spec.at[0], spec.at[1], spec.at[2]); return g.localToWorld(v); };
function g_impact(A, P) { const v = new THREE.Vector3(); for (const s of P.impactAt) v.add(g_wp(A, s)); v.multiplyScalar(1 / P.impactAt.length); v.y = 0; return v; }

const g_FX_MAX = 6000;
const g_fxMats = { glow: new THREE.MeshBasicMaterial({ color: new THREE.Color("#b6f53c"), toneMapped: false }), hot: new THREE.MeshBasicMaterial({ color: new THREE.Color("#e8ff8a"), toneMapped: false }),
  dust: matC("#8d8473"), debris: matC("#8f8c84"), blood: matC("#4a2a22"), crack: matC("#2c2925") };
const g_fxPools = {};
function g_fxPool(k) {
  if (g_fxPools[k] && g_fxPools[k].mesh.parent) return g_fxPools[k];
  const mesh = new THREE.InstancedMesh(cubeGeo, g_fxMats[k], g_FX_MAX); mesh.count = 0; mesh.frustumCulled = false; mesh.castShadow = k === "debris"; own(mesh);
  return g_fxPools[k] = { mesh, list: [] };
}
function g_fxAdd(k, p) { const P = g_fxPool(k); if (P.list.length < g_FX_MAX) P.list.push(Object.assign({ age: 0, vel: [0, 0, 0], g: 9.8, size: [0.1, 0.1, 0.1], life: 1, grow: 0, land: null, spin: 0 }, p)); }
const g_fxM = new THREE.Matrix4(), g_fxQ = new THREE.Quaternion(), g_fxE = new THREE.Euler(), g_fxS = new THREE.Vector3(), g_fxP = new THREE.Vector3();
function g_fxUpdate(dt) {
  for (const [k, P] of Object.entries(g_fxPools)) {
    if (!P.mesh.parent) continue;
    const keep = [];
    for (const q of P.list) {
      q.age += dt; if (q.age > q.life) continue;
      if (!q.ground) {
        q.vel[1] -= q.g * dt; for (let i = 0; i < 3; i++) q.pos[i] += q.vel[i] * dt;
        if (q.pos[1] <= q.size[1] / 2 && q.vel[1] < 0) { q.pos[1] = q.size[1] / 2; if (q.land) { q.land(q); continue; } q.ground = true; q.vel = [0, 0, 0]; }
      }
      keep.push(q);
    }
    P.list = keep; let n = 0;
    for (const q of P.list) {
      const f = q.age / q.life, sc = q.fade ? Math.max(0.05, 1 - Math.pow(f, 3)) : 1, g = 1 + q.grow * Math.min(1, q.age * 3);
      g_fxE.set(q.spin * q.age, q.spin * q.age * 0.7, 0); g_fxQ.setFromEuler(g_fxE);
      g_fxS.set(q.size[0] * sc * g, q.size[1] * (q.flat ? 1 : sc * g), q.size[2] * sc * g); g_fxP.set(q.pos[0], q.pos[1], q.pos[2]);
      g_fxM.compose(g_fxP, g_fxQ, g_fxS); P.mesh.setMatrixAt(n++, g_fxM); if (n >= g_FX_MAX) break;
    }
    P.mesh.count = n; P.mesh.instanceMatrix.needsUpdate = true;
  }
}
function g_fxClear() { for (const k in g_fxPools) delete g_fxPools[k]; }
const g_gW = new THREE.Vector3();
// uranium drips: each sac drips (faster on foot strikes / slams); drops fall and leave glowing splats that fade
function giantDrips(A, dt, boost) {
  const S = A.rig.S, ds = Math.max(0.06, 0.013 * S);
  A.m.drips.forEach((d, i) => {
    A.dripAcc[i] += dt * (0.55 + 0.25 * Math.sin(i * 7.3)) + boost * (0.25 + 0.5 * ((i * 0.37) % 1));
    if (A.dripAcc[i] < 1) return; A.dripAcc[i] = Math.random() * 0.3;
    const g = A.G[d.part]; g.updateWorldMatrix(true, false); g_gW.set(d.at[0], d.at[1], d.at[2]); g.localToWorld(g_gW);
    const sz = ds * (0.7 + 0.6 * Math.random());
    g_fxAdd(Math.random() < 0.3 ? "hot" : "glow", { pos: [g_gW.x, g_gW.y, g_gW.z], vel: [(Math.random() - 0.5) * 0.4, -0.3, (Math.random() - 0.5) * 0.4], size: [sz * 0.8, sz * 1.5, sz * 0.8], life: 6, g: 9.8,
      land: q => { for (let k = 0; k < 3; k++) { const a = Math.random() * 2 * PI, rr = sz * (0.5 + Math.random() * 1.4); g_fxAdd("glow", { pos: [q.pos[0] + Math.cos(a) * rr, 0.012, q.pos[2] + Math.sin(a) * rr], size: [sz * (1 + Math.random()), 0.02, sz * (1 + Math.random())], ground: true, flat: true, fade: true, life: 7 + 4 * Math.random() }); } } });
  });
}
function g_dustBurst(x, z, r, n, up) {
  for (let i = 0; i < n; i++) { const a = Math.random() * 2 * PI, v = (0.6 + Math.random()) * r * 1.6, s = r * (0.05 + Math.random() * 0.06);
    g_fxAdd("dust", { pos: [x + Math.cos(a) * r * 0.3, s, z + Math.sin(a) * r * 0.3], vel: [Math.cos(a) * v, up * (0.5 + Math.random()), Math.sin(a) * v], size: [s, s, s], g: 3, life: 0.9 + Math.random() * 0.8, fade: true, grow: 1.2 }); }
}
function g_shockwave(x, z, R, col) {
  const m = new THREE.Mesh(new THREE.RingGeometry(0.86, 1, 64), new THREE.MeshBasicMaterial({ color: new THREE.Color(col || "#e9e2c8"), transparent: true, opacity: 0.9, depthWrite: false, side: THREE.DoubleSide }));
  m.rotation.x = -PI / 2; m.position.set(x, 0.05, z); own(m); m.userData.age = 0; m.userData.R = R; return m;
}
const g_shake = { amp: 0, off: new THREE.Vector3() };
function g_shakeUpdate(dt) {
  camera.position.sub(g_shake.off); controls.target.sub(g_shake.off);
  g_shake.amp *= Math.exp(-dt * 5); const a = g_shake.amp;
  g_shake.off.set((Math.random() - 0.5) * a, (Math.random() - 0.5) * a, (Math.random() - 0.5) * a);
  camera.position.add(g_shake.off); controls.target.add(g_shake.off);
}

function g_footFx(A) {   // foot strikes: dust puff, the sacs bounce and drip, camera shake for the big ones
  const S = A.rig.S;
  (A.last.feet || []).forEach((on, i) => {
    if (on && !A.lastFoot[i]) {
      const f = A.G[i ? "footR" : "footL"]; f.updateWorldMatrix(true, false); g_gW.set(0, 0, 0.04 * S); f.localToWorld(g_gW);
      g_dustBurst(g_gW.x, g_gW.z, 0.09 * S, 10 + A.T.tier * 6, 0.12 * S); g_shake.amp = Math.max(g_shake.amp, [0.0, 0.06, 0.18][A.T.tier - 1]); A.dripBoost = 1; A.bounce = 1;
    }
    A.lastFoot[i] = on;
  });
}

// ---- uranium sacs: jiggle (bounce on foot strikes), swell and BURST: a spray of glowing ichor, a green flash ring, a glowing pool
function g_sacPop(A, k) { const s = A.sacs[k]; if (s && s.alive && s.pop < 0) s.pop = 0; }
function g_sacsReset(A) { for (const s of A.sacs) { s.alive = true; s.pop = -1; s.wait = 0; s.g.visible = true; s.g.scale.setScalar(1); } }
function g_sacsUpdate(A, t, dt, onBurst) {
  A.bounce *= Math.exp(-dt * 6);
  for (const s of A.sacs) {
    if (!s.alive) continue;
    if (s.wait > 0) { s.wait -= dt; if (s.wait <= 0) s.pop = 0; }
    let k = 1 + 0.035 * Math.sin(t * 2.6 + s.ph) + 0.1 * A.bounce * Math.sin(t * 22 + s.ph);
    if (s.pop >= 0) {
      s.pop += dt; k = 1 + 0.55 * gSm(s.pop / 0.22) + 0.06 * Math.sin(s.pop * 80);
      if (s.pop >= 0.22) { s.alive = false; s.g.visible = false; const p = g_wp(A, { part: s.name, at: [0, 0, 0] }); g_sacBurstFx(A, p); if (onBurst) onBurst(p); continue; }
    }
    s.g.scale.setScalar(k);
  }
  if (A.flash > 0) A.flash = Math.max(0, A.flash - dt * 3);
}
function g_sacBurstFx(A, p) {
  const S = A.rig.S, B = G_SAC_BURST[A.T.tier - 1], sz = Math.max(0.07, 0.016 * S);
  for (let k = 0; k < 40; k++) { const a = Math.random() * 2 * PI, e = Math.random() * 0.9 - 0.2, v = 3 + Math.random() * 5 + S * 0.15;
    g_fxAdd(Math.random() < 0.45 ? "hot" : "glow", { pos: [p.x, p.y, p.z], vel: [Math.cos(a) * Math.cos(e) * v, Math.sin(e) * v + 2, Math.sin(a) * Math.cos(e) * v], size: [sz, sz, sz], life: 3, g: 9.8,
      land: q => g_fxAdd("glow", { pos: [q.pos[0], 0.012, q.pos[2]], size: [sz * 2, 0.02, sz * 2], ground: true, flat: true, fade: true, life: 10 + 4 * Math.random() }) }); }
  for (let k = 0; k < 24; k++) { const a = Math.random() * 2 * PI, rr = Math.sqrt(Math.random()) * B.r * 0.6;
    g_fxAdd("glow", { pos: [p.x + Math.cos(a) * rr, 0.013, p.z + Math.sin(a) * rr], size: [sz * 2.5, 0.022, sz * 2.5], ground: true, flat: true, fade: true, life: 12 + 5 * Math.random() }); }
  const ring = g_shockwave(p.x, p.z, B.r, "#c8ff3c"); A.rings = A.rings || []; A.rings.push(ring); A.flash = 1;
}
function g_ringsUpdate(A, dt) {
  A.rings = (A.rings || []).filter(m => { const u = (m.userData.age += dt) / (m.userData.life || 0.6); m.scale.setScalar(Math.max(0.01, m.userData.R * gSm(u))); m.material.opacity = 0.9 * (1 - u); if (u >= 1) { scene.remove(m); return false; } return true; });
}
function giantDripsSafe(A, dt, boost) {   // drips only from intact sacs
  const keep = A.m.drips; A.m.drips = keep.map(d => { const s = A.sacs.find(q => q.name === d.sac); return s && !s.alive ? null : d; });
  const acc = A.dripAcc; A.m.drips = A.m.drips.filter(Boolean); A.dripAcc = keep.map((d, i) => acc[i]).filter((_, i) => { const s = A.sacs.find(q => q.name === keep[i].sac); return !s || s.alive; });
  giantDrips(A, dt, boost);
  let j = 0; const out = keep.map((d, i) => { const s = A.sacs.find(q => q.name === d.sac); return !s || s.alive ? A.dripAcc[j++] : acc[i]; });
  A.m.drips = keep; A.dripAcc = out;
}
// death events shared by both scenes: remaining sacs pop (staggered), the fall crush (Behemoth / Colossus), the Colossus' core
function g_deathEvents(A, P, hit) {
  const S = A.rig.S;
  if (P.coreBurst && !A.coreDone) {
    A.coreDone = true; const c = g_wp(A, P.coreAt);
    for (let k = 0; k < 220; k++) { const a = Math.random() * 2 * PI, e = Math.random() * 1.2 - 0.2, v = 6 + Math.random() * 14; const sz = 0.1 + Math.random() * 0.25;
      g_fxAdd(Math.random() < 0.5 ? "hot" : "glow", { pos: [c.x, c.y, c.z], vel: [Math.cos(a) * Math.cos(e) * v, Math.sin(e) * v + 3, Math.sin(a) * Math.cos(e) * v], size: [sz, sz, sz], life: 4, g: 9.8,
        land: q => g_fxAdd("glow", { pos: [q.pos[0], 0.014, q.pos[2]], size: [sz * 2.4, 0.022, sz * 2.4], ground: true, flat: true, fade: true, life: 14 }) }); }
    const ring = g_shockwave(c.x, c.z, P.coreAt.r, "#d8ff4a"); ring.userData.life = 0.9; A.rings = A.rings || []; A.rings.push(ring);
    g_shake.amp = 0.7; A.flash = 2; A.G.torso.children.forEach(o => { if (o.isPointLight) o.intensity = 12; });
    if (hit) hit(c, P.coreAt.r, G_FALL[2].core, "core");
  }
  if (P.landed && !A.landDone) {
    A.landDone = true; A.order.forEach((k, i) => { const q = A.sacs[k]; if (q.alive && q.pop < 0) q.wait = 0.01 + 0.09 * i; });
    if (P.crushAt) {
      const c = g_wp(A, P.crushAt); g_dustBurst(c.x, c.z, P.crushAt.r, 160, 0.15 * S); g_shake.amp = [0.2, 0.45, 0.8][A.T.tier - 1];
      const ring = g_shockwave(c.x, c.z, P.crushAt.r, "#ff5a3a"); ring.userData.life = 0.8; A.rings = A.rings || []; A.rings.push(ring);
      if (hit) hit(c, P.crushAt.r, G_FALL[A.T.tier - 1], "crush");
    } else { const c = g_wp(A, { part: "torso", at: [0, 0, 0] }); g_dustBurst(c.x, c.z, 0.3 * S, 80, 0.1 * S); g_shake.amp = 0.15; }
  }
}
function g_deathReset(A) { A.coreDone = false; A.landDone = false; }

// ---- scene 1: the giants (each design, lineup for scale, clips, drips, sac bursts)
const G_FOCUS_CAM = [[8.5, 4, 11.5], [20, 9, 24], [36, 16, 46]];
const G_LINE_X = [4.5, 15, 37];
R20.scene({ id: "giants", label: "Giants",
  controls: [
    { type: "seg", key: "gTier", label: "Giant", value: 0, options: [[0, "Hulk 5 m"], [1, "Behemoth 10 m"], [2, "Colossus 21 m"], ["all", "Lineup"]] },
    { type: "seg", key: "gClip", label: "Clip", value: "walk", options: [["walk", "Walk"], ["slam", "Attack"], ["death", "Death"], ["idle", "Idle"]] },
    { type: "buttons", label: "Uranium sacs", buttons: [["gBurst", "Burst a sac", () => { const S = R20.cur; for (const A of S.A) if (A) { const k = A.order.find(k => A.sacs[k].alive && A.sacs[k].pop < 0); if (k !== undefined) g_sacPop(A, k); } }],
      ["gHeal", "Restore sacs", () => { for (const A of R20.cur.A) if (A) g_sacsReset(A); }]] },
    { type: "check", key: "gDrips", label: "Drips", text: "Sacs drip (glowing splats fade)", value: true },
    { type: "check", key: "gScale", label: "Scale", text: "Rifleman, walker zombie and a car beside it", value: true },
  ],
  enter() {
    g_fxClear(); streetSlab(16, 140);
    const all0 = R20.opt.gTier === "all";
    this.A = GIANT_TIERS.map((T, i) => all0 || i === +R20.opt.gTier ? makeGiant(i) : null);
    this.soldier = ownActor(makeActor("rifleman_a", 0, 0, 0)); this.walker = ownActor(makeActor("zombie_walker", 0, 0, 0));
    this.car = own(cityCarStandIn("#8a3a32"));
    this.tags = GIANT_TIERS.map(() => { const e = document.createElement("div"); e.className = "tag"; $("labels").appendChild(e); return e; });
    this.t = 0; this.place(); this.frame();
  },
  place() {
    const all = R20.opt.gTier === "all";
    this.A.forEach((A, i) => { if (!A) return; A.outer.visible = true; A.outer.position.set(all ? G_LINE_X[i] : 0, 0, 0); A.clip = null; A.prev = null; A.last = null; });
    const sc = !!R20.opt.gScale, side = all ? -3 : -(this.cur().rig.S * 0.36 + 1.5);
    this.soldier.outer.visible = this.walker.outer.visible = this.car.visible = sc;
    this.soldier.outer.position.set(side, 0, 1.2); this.walker.outer.position.set(side - 1.1, 0, 0.2); this.car.position.set(side - 1.4, 0, -4);
  },
  cur() { return this.A[R20.opt.gTier === "all" ? 2 : +R20.opt.gTier]; },
  frame() {
    if (R20.opt.gTier === "all") { controls.target.set(16, 6, 0); camera.position.set(16 + 32, 17, 54); return; }
    const i = +R20.opt.gTier, c = G_FOCUS_CAM[i], h = GIANT_TIERS[i].h; controls.target.set(0, h * (i === 1 ? 0.36 : 0.45), 0); camera.position.set(c[0], c[1], c[2]);
  },
  onChange(k) { this.t = 0; if (k === "gTier") { setScene("giants"); return; } if (k === "gScale") { this.place(); return; } for (const A of this.A) if (A) { A.clip = null; A.prev = null; g_sacsReset(A); g_deathReset(A); A.fired = false; } },
  update(dt) {
    this.t += dt; const t = this.t, o = R20.opt, clip = o.gClip, all = o.gTier === "all";
    this.A.forEach((A, i) => {
      const e = this.tags[i]; if (!A) { e.style.display = "none"; return; }
      const D = clip === "slam" ? A.T.slam + 1.4 : clip === "death" ? A.T.slam * 1.8 + 4 : 1e9, tt = t % D;
      if (tt < (A.tPrev || 0)) { A.fired = false; g_deathReset(A); g_sacsReset(A); A.clip = null; A.prev = null; }
      A.tPrev = tt;
      const P = poseGiant(A, clip, tt, dt);
      A.dripBoost = 0;
      if (clip === "walk") g_footFx(A);
      if (P.impact && !A.fired) {
        A.fired = true; const imp = g_impact(A, P);
        g_dustBurst(imp.x, imp.z, A.T.splash * 0.5, 40 + 30 * A.T.tier, A.rig.S * 0.15); A.rings = A.rings || []; A.rings.push(g_shockwave(imp.x, imp.z, A.T.splash));
        if (P.pulse) { const pr = g_shockwave(imp.x, imp.z, A.T.splash * 1.3, "#c8ff3c"); pr.userData.life = 1.0; A.rings.push(pr); A.flash = 1.5; }
        g_shake.amp = [0.12, 0.3, 0.6][A.T.tier - 1]; A.dripBoost = 2; A.bounce = 1.5;
      }
      if (clip === "death") g_deathEvents(A, P, null);
      g_sacsUpdate(A, t, dt, null); g_ringsUpdate(A, dt);
      if (o.gDrips && !(clip === "death" && P.landed)) giantDripsSafe(A, dt, A.dripBoost);
      A.glow.intensity = (R20.light === "night" ? 2.2 + 0.5 * Math.sin(t * 3 + i) : 0.4) + 6 * (A.flash || 0);
      e.style.display = "";
      const v = new THREE.Vector3(A.outer.position.x, A.T.h * 1.05, 0).project(camera), st = $("stage"); e.style.left = ((v.x + 1) / 2 * st.clientWidth) + "px"; e.style.top = ((1 - v.y) / 2 * st.clientHeight - 24) + "px";
      e.textContent = A.T.name + " · " + A.T.h + " m · " + A.sacs.filter(s => s.alive).length + "/" + A.sacs.length + " sacs";
    });
    poseActor(this.soldier, CLIP["rifleman/idle"], t, dt);
    g_fxUpdate(dt); g_shakeUpdate(dt);
    if (R20.spin && !all) { const c = controls.target, a = dt * 0.18, dx = camera.position.x - c.x, dz = camera.position.z - c.z; camera.position.x = c.x + dx * Math.cos(a) - dz * Math.sin(a); camera.position.z = c.z + dx * Math.sin(a) + dz * Math.cos(a); }
    const A = this.cur(); say(A.T.name + " · " + ({ walk: "walk " + A.T.speed + " m/s", slam: "attack: " + A.T.attack, death: "death", idle: "idle" })[clip]);
  },
  info() {
    const A = this.cur(), T = A.T, vox = A.root.userData.info.voxels;
    return [["Designs", "Hulk 5.25 m: hunched brute, club arm, hazmat shorts · Behemoth 10.5 m: knuckle-walker, tusks, spine ridge · Colossus 21 m: bloated, open chest over a uranium core, 3 eyes, extra arm"],
      ["Movement", GIANT_TIERS.map(x => x.name + " " + x.speed + " m/s").join(" · ") + " (walker 1.6, soldier walk 1.3; proposal)"],
      ["Attack", GIANT_TIERS.map(x => x.name + ": " + x.attack + " " + x.splash + " m, units " + x.unitDmg + " / structures " + x.structDmg).join(" · ")],
      ["Health", GIANT_TIERS.map(x => x.name + " " + x.hp).join(" · ") + " (a walker = 1, a rifle round 0.6; proposal)"],
      ["Sac burst", GIANT_TIERS.map((x, i) => x.name + " " + G_SAC_BURST[i].r + " m, units " + G_SAC_BURST[i].unit + " / structures " + G_SAC_BURST[i].struct).join(" · ")],
      ["Fall", "Behemoth / Colossus crush everything under the body (units 999, structures 3000); Colossus core burst " + (0.5 * GIANTS[2].rig.S).toFixed(0) + " m (units 200 / structures 1500); Hulk: no damage"],
      ["Voxels", (vox / 1000).toFixed(0) + "k (" + T.name + "), " + (V_M * 100).toFixed(1) + " cm voxels; Behemoth / Colossus shapes on a 2x / 3x block lattice (head 3x / 4x) so they stay as blocky as the Hulk"]];
  },
  notes: [["Designs", "Hulk kept as you liked it. Behemoth = a knuckle-walking beast, Colossus = a bloated walking reactor with a burst-open chest. Right direction for the two big ones?"],
    ["Sacs", "Proposal: sacs burst one by one as the giant is shot down (each a small radioactive explosion that hurts what's near), and all at once when it dies. Also burst them on purpose (e.g. snipers aiming for sacs)?"],
    ["Names", "Hulk / Behemoth / Colossus: keep?"],
    ["Radiation", "Burst sacs leave glowing pools; only visual here. Should pools hurt soldiers standing in them?"]],
});

// ---- scene 2: assault on a defended wall line (cars parked along the street)
const FIREPOWER = {   // dps against a giant: rifle 0.6 / 0.3 s x 0.8 hit, MG 0.5 / 0.083 s x 0.6, sniper 1.2 / 1.9 s (balance.json weapons)
  squad: { label: "Rifle squad (5)", rifle: 5, mg: 0, sniper: 0 },
  mg: { label: "Squad + MG team (5 + 3)", rifle: 5, mg: 3, sniper: 0 },
  platoon: { label: "Platoon (10 + 3 MG + 2 snipers)", rifle: 10, mg: 3, sniper: 2 },
};
const DPS = { rifle: 0.6 / 0.3 * 0.8, mg: 0.5 / 0.083 * 0.6, sniper: 1.2 / 1.9 };
const fpDps = f => f.rifle * DPS.rifle + f.mg * DPS.mg + f.sniper * DPS.sniper;
const G_CAR_HP = 300;
R20.scene({ id: "assault", label: "Assault",
  controls: [
    { type: "seg", key: "aTier", label: "Giant", value: 1, options: [[0, "Hulk"], [1, "Behemoth"], [2, "Colossus"]] },
    { type: "seg", key: "aFire", label: "Defenders", value: "mg", options: Object.entries(FIREPOWER).map(([k, f]) => [k, f.label]) },
    { type: "seg", key: "aEnd", label: "Ending", value: "fight", options: [["fight", "Fight it out"], ["fall", "It dies at the wall (fall damage)"]] },
    { type: "seg", key: "aTime", label: "Speed", value: 2, options: [[1, "1x"], [2, "2x"], [4, "4x"]] },
    { type: "check", key: "aRing", label: "Splash", text: "Show the attack's splash radius", value: true },
  ],
  enter() {
    g_fxClear(); streetSlab(26, 170);
    const T = GIANT_TIERS[+R20.opt.aTier], F = FIREPOWER[R20.opt.aFire];
    this.A = makeGiant(+R20.opt.aTier); this.T = T; this.F = F; const S = this.A.rig.S;
    this.hp = T.hp; this.t = 0; this.mode = "walk"; this.modeT = 0; this.slams = 0; this.burstN = 0;
    this.stopZ = R20.opt.aEnd === "fall" ? -[0.32, 0.2, 0.1][T.tier - 1] * S : -T.reach[1] * S - 0.8; this.z = this.stopZ - 62;   // fall ending: it dies right at the wall
    const W = ALL.wall_reinforced_straight, probe = inst(W.name), bb = new THREE.Box3().setFromObject(probe), len = Math.max(bb.max.x - bb.min.x, bb.max.z - bb.min.z), alongX = bb.max.x - bb.min.x >= bb.max.z - bb.min.z;
    this.walls = [];
    for (let i = -3; i <= 3; i++) { const r = inst(W.name); r.userData.markers.forEach(k => k.visible = false); const g = new THREE.Group(); g.add(r); g.position.set(i * len, 0, 0); if (!alongX) g.rotation.y = PI / 2; own(g); this.walls.push({ g, hp: 1800, x: i * len, z: 0, fall: 0, dead: false }); }
    this.cars = [[11, -5], [-11, -9], [11, -17], [-11, -24], [10.5, 6], [-10.5, 9], [4, -14]].map(([x, z], i) => { const g = own(cityCarStandIn(["#8a3a32", "#3a4f6a", "#c9c3b5", "#2f3b2e", "#8f7a3a", "#4a4a52", "#6a2a2a"][i])); g.position.set(x, 0, z); g.rotation.y = i === 6 ? 0.4 : 0; return { g, hp: G_CAR_HP, x, z, wreck: 0, dead: false }; });
    this.troops = [];
    const cls = [...Array(F.rifle).fill("rifleman"), ...Array(F.mg).fill("mg"), ...Array(F.sniper).fill("sniper")];
    cls.forEach((c, i) => { const row = i % 2, x = (i - (cls.length - 1) / 2) * 1.5, z = 2.2 + row * 1.6 + (c === "sniper" ? 3 : 0);
      const a = ownActor(makeActor(c + "_a", x, z, PI)); this.troops.push({ a, cls: c, hp: c === "mg" ? 120 : c === "sniper" ? 80 : 100, dead: false, deadT: 0, next: Math.random() * 0.3, kb: [0, 0], x, z }); });
    this.tr = []; this.trMat = new THREE.MeshBasicMaterial({ color: new THREE.Color("#ffd27a"), toneMapped: false });
    this.ring = new THREE.Mesh(new THREE.RingGeometry(T.splash - 0.08, T.splash + 0.08, 96), new THREE.MeshBasicMaterial({ color: new THREE.Color("#ff5a3a"), transparent: true, opacity: 0.8, depthWrite: false }));
    this.ring.rotation.x = -PI / 2; this.ring.position.y = 0.04; own(this.ring);
    this.bar = document.createElement("div"); this.bar.className = "tag"; $("labels").appendChild(this.bar);
    this.log = []; const h = T.h; controls.target.set(0, h * 0.3, -12); camera.position.set(h * 1.5 + 20, h * 0.9 + 12, 26);
  },
  onChange() { setScene("assault"); },
  hit(c, R, dmg, what) {   // area damage: soldiers, wall pieces, cars (full at the centre, half at the edge; crush = full everywhere)
    const full = what === "crush", f = d => full ? 1 : 1 - 0.5 * d / R;
    let k = 0, w = 0, cars = 0;
    for (const q of this.troops) { if (q.dead) continue; const dx = q.x - c.x, dz = q.z - c.z, d = Math.hypot(dx, dz); if (d > R) continue; q.hp -= dmg.unit * f(d);
      if (q.hp <= 0) { q.dead = true; q.deadT = 0; k++; const kk = full ? 0.3 : (R - d) * 0.5 + 1; q.kb = [dx / (d || 1) * kk, dz / (d || 1) * kk]; } }
    for (const p of this.walls) { if (p.dead) continue; const d = Math.hypot(p.x - c.x, p.z - c.z); if (d > R + 1.5) continue; p.hp -= dmg.struct * f(Math.min(d, R));
      for (let j = 0; j < 10; j++) { const s = 0.12 + Math.random() * 0.25; g_fxAdd("debris", { pos: [p.x + (Math.random() - 0.5) * 3, 1 + Math.random(), 0.3], vel: [(Math.random() - 0.5) * 4, 2 + Math.random() * 5, 2 + Math.random() * 4], size: [s, s, s], life: 3, spin: 6, fade: true }); }
      if (p.hp <= 0) { p.dead = true; w++; } }
    for (const q of this.cars) { if (q.dead) continue; const d = Math.hypot(q.x - c.x, q.z - c.z); if (d > R + 1) continue; q.hp -= dmg.struct * f(Math.min(d, R)); if (q.hp <= 0) { q.dead = true; cars++; } }
    this.log.unshift((what === "sac" ? "Sac burst" : what === "crush" ? "Body fall" : what === "core" ? "Core burst" : "Attack") + ": " + k + " soldiers, " + w + " wall pieces, " + cars + " cars"); this.log.length = Math.min(this.log.length, 3);
  },
  update(dtRaw) {
    const dt = dtRaw * (+R20.opt.aTime || 1), A = this.A, T = this.T, S = A.rig.S;
    this.t += dt; this.modeT += dt;
    let P;
    if (this.mode === "walk") {
      this.z = Math.min(this.stopZ, this.z + T.speed * dt);
      P = poseGiant(A, "walk", this.t, dt); g_footFx(A);
      if (this.z >= this.stopZ - 1e-3) { if (R20.opt.aEnd === "fall") this.hp = 0; else { this.mode = "slam"; this.modeT = 0; A.fired = false; } }
    } else if (this.mode === "slam") {
      P = poseGiant(A, "slam", this.modeT, dt);
      if (P.impact && !A.fired) { A.fired = true; const imp = g_impact(A, P); g_dustBurst(imp.x, imp.z, T.splash * 0.5, 50 + 40 * T.tier, S * 0.15); A.rings = A.rings || []; A.rings.push(g_shockwave(imp.x, imp.z, T.splash)); if (P.pulse) A.rings.push(g_shockwave(imp.x, imp.z, T.splash * 1.3, "#c8ff3c"));
        g_shake.amp = [0.15, 0.3, 0.6][T.tier - 1]; A.dripBoost = 2; A.bounce = 1.5; this.hit(imp, T.splash, { unit: T.unitDmg, struct: T.structDmg }, "attack"); }
      if (this.modeT > T.slam + 0.9) { this.slams++; if (this.slams >= 2 || this.troops.every(q => q.dead)) { this.mode = "end"; this.modeT = 0; } else { this.modeT = 0; A.fired = false; A.clip = null; } }
    } else if (this.mode === "dead") {
      P = poseGiant(A, "death", this.modeT, dt);
      g_deathEvents(A, P, (c, r, dmg, what) => this.hit(c, r, dmg, what));
      if (this.modeT > T.slam * 1.8 + 10) setScene("assault");
    } else { P = poseGiant(A, "idle", this.t, dt); if (this.modeT > 4) setScene("assault"); }
    A.outer.position.set(0, 0, this.z);
    if (this.mode !== "dead") giantDripsSafe(A, dt, A.dripBoost || 0); A.dripBoost = 0;
    g_sacsUpdate(A, this.t, dt, p => this.hit(p, G_SAC_BURST[T.tier - 1].r, G_SAC_BURST[T.tier - 1], "sac")); g_ringsUpdate(A, dt);
    A.glow.intensity = (R20.light === "night" ? 2.4 : 0.4) + 6 * (A.flash || 0);
    // sacs burst as it is shot down: sac k pops when the health falls below 1 - (k + 1) / (n + 1)
    const n = A.sacs.length;
    while (this.mode !== "dead" && this.burstN < n && this.hp / T.hp < 1 - (this.burstN + 1) / (n + 1)) g_sacPop(A, A.order[this.burstN++]);
    const dist = -this.z, alive = this.mode !== "dead";
    for (const q of this.troops) {
      if (q.dead) { q.deadT += dt; q.a.outer.position.x = q.x + q.kb[0] * gSm(q.deadT / 0.5); q.a.outer.position.z = q.z + q.kb[1] * gSm(q.deadT / 0.5); poseActor(q.a, CLIP[q.cls + "/death_a"], q.deadT, dt); continue; }
      const range = q.cls === "sniper" ? 220 : q.cls === "mg" ? 55 : 60, inR = alive && dist < range;
      poseActor(q.a, CLIP[q.cls + (inR ? "/fire" : "/aim")], inR ? (this.t % CLIP[q.cls + "/fire"].duration) : this.t, dt);
      if (!inR) continue;
      q.next -= dt; const iv = q.cls === "mg" ? 0.083 : q.cls === "sniper" ? 1.9 : 0.3;
      while (q.next <= 0) { q.next += iv; this.hp -= q.cls === "mg" ? 0.5 * 0.6 : q.cls === "sniper" ? 1.2 : 0.6 * 0.8; if (q.cls !== "mg" || Math.random() < 0.35) this.tracer(q, A); }
    }
    if (this.hp <= 0 && this.mode !== "dead") { this.hp = 0; this.mode = "dead"; this.modeT = 0; g_deathReset(A); }
    this.post(dt, dtRaw);
  },
  post(dt, dtRaw) {
    const A = this.A, T = this.T, S = A.rig.S;
    this.tr = this.tr.filter(l => { l.userData.age += dt; if (l.userData.age > 0.07) { scene.remove(l); return false; } return true; });
    for (const w of this.walls) if (w.dead && w.fall < 1) { w.fall = Math.min(1, w.fall + dt * 1.4); w.g.rotation.x = -1.45 * gSm(w.fall); w.g.position.y = -0.4 * w.fall; }
    for (const c of this.cars) if (c.dead && c.wreck < 1) {   // crushed: flattened, tipped, scorched
      if (c.wreck === 0) { for (let j = 0; j < 14; j++) { const s = 0.1 + Math.random() * 0.2; g_fxAdd("debris", { pos: [c.x, 0.8, c.z], vel: [(Math.random() - 0.5) * 5, 2 + Math.random() * 4, (Math.random() - 0.5) * 5], size: [s, s, s], life: 3, spin: 6, fade: true }); }
        c.g.traverse(o => { if (o.isMesh) { o.material = o.material.clone(); o.material.color.multiplyScalar(0.35); } }); }
      c.wreck = Math.min(1, c.wreck + dt * 3); c.g.scale.y = 1 - 0.6 * c.wreck; c.g.rotation.z = 0.12 * c.wreck; }
    this.ring.visible = !!R20.opt.aRing && this.mode !== "dead"; this.ring.position.x = T.reach[0] * S; this.ring.position.z = this.z + T.reach[1] * S;
    g_fxUpdate(dt); g_shakeUpdate(dtRaw);
    const v = new THREE.Vector3(0, T.h * 1.08, this.z).project(camera), st = $("stage"), f = Math.max(0, this.hp / T.hp);
    this.bar.style.left = ((v.x + 1) / 2 * st.clientWidth) + "px"; this.bar.style.top = ((1 - v.y) / 2 * st.clientHeight - 30) + "px";
    this.bar.innerHTML = T.name + " · " + Math.ceil(this.hp) + " / " + T.hp + " · sacs " + A.sacs.filter(s => s.alive).length + "/" + A.sacs.length + '<div style="margin-top:3px;width:150px;height:6px;background:#0006;border-radius:3px"><div style="width:' + (f * 100).toFixed(1) + '%;height:100%;border-radius:3px;background:' + (f > 0.5 ? "#9ee03a" : f > 0.2 ? "#f0b13a" : "#e5482e") + '"></div></div>';
    const dps = fpDps(this.F), ttk = T.hp / dps, reach = 62 / T.speed;
    say(T.name + " vs " + this.F.label + ": " + dps.toFixed(1) + " dps → " + ttk.toFixed(0) + " s to kill; reaches the wall in ~" + reach.toFixed(0) + " s" + (this.log.length ? " · " + this.log[0] : ""));
    if (R20.spin) controls.target.z += ((this.z * 0.5 - 4) - controls.target.z) * Math.min(1, dt * 0.8);
  },
  tracer(q, A) {   // a glowing streak (stretched emissive voxel) from the muzzle toward the giant, 70 ms
    const S = A.rig.S, x0 = q.a.outer.position.x, z0 = q.a.outer.position.z - 0.5;
    const tx = (Math.random() - 0.5) * 0.35 * S, ty = (0.3 + Math.random() * 0.35) * S, tz = this.z + 0.12 * S + (A.T.tier === 2 ? 0.3 * S : 0);
    const a = new THREE.Vector3(x0, 1.4, z0), b = new THREE.Vector3(tx, ty, tz), d = b.clone().sub(a), L = d.length(), u = 0.25 + Math.random() * 0.5;
    const l = new THREE.Mesh(cubeGeo, this.trMat); l.scale.set(0.05, 0.05, Math.min(6, L * 0.35)); l.position.copy(a).addScaledVector(d, u); l.lookAt(b); l.userData.age = 0; own(l); this.tr.push(l);
    if (Math.random() < 0.5) g_fxAdd(Math.random() < 0.5 ? "blood" : "glow", { pos: [tx, ty, tz + 0.05 * S], vel: [(Math.random() - 0.5) * 2, 1 + Math.random() * 2, -1 - Math.random() * 2], size: [0.08, 0.08, 0.08], life: 0.8, fade: true });
  },
  info() {
    const T = this.T || GIANT_TIERS[1], F = this.F || FIREPOWER.mg, dps = fpDps(F);
    return [["Giant", T.name + " " + T.h + " m · " + T.hp + " hp · " + T.speed + " m/s · " + T.attack],
      ["Defenders", F.label + " = " + dps.toFixed(1) + " dps (rifle " + DPS.rifle.toFixed(1) + ", MG " + DPS.mg.toFixed(1) + ", sniper " + DPS.sniper.toFixed(2) + " per soldier; balance.json weapons)"],
      ["Time to kill", (T.hp / dps).toFixed(0) + " s; it walks the last 62 m in " + (62 / T.speed).toFixed(0) + " s"],
      ["Attack", T.splash + " m · units " + T.unitDmg + " (half at the edge) · structures " + T.structDmg + " (reinforced wall 1800, car " + G_CAR_HP + ")"],
      ["Sacs", "burst one by one as it is shot down: " + G_SAC_BURST[T.tier - 1].r + " m, units " + G_SAC_BURST[T.tier - 1].unit + " / structures " + G_SAC_BURST[T.tier - 1].struct],
      ["Death", T.tier === 1 ? "no fall damage" : "the body crushes everything it lands on" + (T.tier === 3 ? "; the core bursts first" : "")]];
  },
  notes: [["Firepower", "Proposal: a rifle squad kills a Hulk; a Behemoth needs an MG team too; a Colossus walks through a platoon: it needs the bombardment (or several squads). Right balance?"],
    ["Fall damage", "Pick 'It dies at the wall' to see the Behemoth / Colossus crush the wall, soldiers and cars when it falls."]],
});
window.__giant = { cam(x, y, z, tx, ty, tz) { R20.spin = false; controls.target.set(tx, ty, tz); camera.position.set(x, y, z); } };
