// Giant Lab scenes (PREVIEW ONLY, PENDING OWNER REVIEW): the 3 giant tiers beside a soldier / walker / car, their clips
// (walk, slam, death, idle), dripping uranium sacs, and an assault on a defended wall line (firepower vs time to kill, splash).
const GIANTS = new Proxy([], { get: (o, k) => /^\d+$/.test(k) ? giantModel(+k) : k === "length" ? GIANT_TIERS.length : o[k] });   // lazy, baked
const gSm = x => smooth(x), gL = lerp;

// ---- actor: outer (world) > tilt (death fall) > root (instantiated model)
function makeGiant(i) {
  const m = GIANTS[i], outer = new THREE.Group(), tilt = new THREE.Group(), root = inst(m.name);
  root.userData.markers.forEach(k => k.visible = false);
  outer.add(tilt); tilt.add(root); own(outer);
  const G = root.userData.groups, rest = {};
  for (const [n, g] of Object.entries(G)) rest[n] = g.position.clone();
  const glow = new THREE.PointLight(0x9dff3a, 0, m.tier.h * 1.6, 2); glow.position.set(0, m.rig.pivots.torso[1] * 1.3, -0.1 * m.rig.S); G.torso.add(glow);
  return { m, T: m.tier, rig: m.rig, outer, tilt, root, G, rest, glow, last: null, prev: null, blend: 1, clip: null, dripAcc: m.drips.map(() => Math.random()), lastFoot: [0, 0] };
}
// leg IK in the sagittal plane: hip (root space), ankle target -> thigh / shin / foot rotation.x (rest legs hang straight down)
function legIK(R, hip, F, out, n, roll) {
  const dz = F[2] - hip[2], dy = F[1] - hip[1], D = Math.min(Math.hypot(dz, dy), (R.L1 + R.L2) * 0.999);
  const phi = Math.atan2(dz, -dy), a = Math.acos(Math.max(-1, Math.min(1, (R.L1 * R.L1 + D * D - R.L2 * R.L2) / (2 * R.L1 * D)))), b = Math.acos(Math.max(-1, Math.min(1, (R.L2 * R.L2 + D * D - R.L1 * R.L1) / (2 * R.L2 * D))));
  const t1 = phi + a, t2 = phi - b;
  out["thigh" + n] = [-t1, 0, 0]; out["shin" + n] = [-(t2 - t1), 0, 0]; out["foot" + n] = [t2 + (roll || 0), 0, 0];
}
// a pose: { pel: [x, y, z] metres (pelvis pivot, root space), rot: { part: [x, y, z] }, tilt: [angle, pivotZ] }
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
const GIANT_CLIPS = { walk: walkPose, idle: idlePose, slam: slamPose, death: deathPose };
function applyGiant(A, P, dt) {
  if (A.blend < 1 && A.prev) {
    A.blend = Math.min(1, A.blend + dt / 0.35); const b = gSm(A.blend), q = A.prev;
    P = { pel: P.pel.map((v, i) => gL(q.pel[i], v, b)), rot: Object.fromEntries(Object.keys(Object.assign({}, q.rot, P.rot)).map(k => [k, (P.rot[k] || [0, 0, 0]).map((v, i) => gL((q.rot[k] || [0, 0, 0])[i], v, b))])), feet: P.feet, tilt: P.tilt, impact: P.impact, landed: P.landed };
  }
  A.last = P;
  for (const [n, g] of Object.entries(A.G)) { const r = P.rot[n] || [0, 0, 0]; g.rotation.set(r[0], r[1], r[2], "XYZ"); }
  A.G.pelvis.position.set(P.pel[0], P.pel[1], P.pel[2]);
  const tl = P.tilt || [0, 0]; A.tilt.position.set(0, 0, tl[1]); A.tilt.rotation.x = tl[0]; A.root.position.set(0, 0, -tl[1]);
  return P;
}
function poseGiant(A, clip, t, dt) { if (A.clip !== clip) { if (A.last) { A.prev = A.last; A.blend = 0; } A.clip = clip; } return applyGiant(A, GIANT_CLIPS[clip](A, t), dt || 0); }

// ---- FX: instanced voxel particles (uranium drops, ground splats, dust, debris)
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
function g_footFx(A) {   // foot strikes: dust puff, drips shaken loose, camera g_shake for the big ones
  const S = A.rig.S;
  A.last.feet.forEach((on, i) => {
    if (on && !A.lastFoot[i]) { const f = A.G[i ? "footR" : "footL"]; f.updateWorldMatrix(true, false); g_gW.set(0, 0, 0.04 * S); f.localToWorld(g_gW); g_dustBurst(g_gW.x, g_gW.z, 0.09 * S, 10 + A.T.tier * 6, 0.12 * S); g_shake.amp = Math.max(g_shake.amp, [0.0, 0.05, 0.16][A.T.tier - 1]); A.dripBoost = 1; }
    A.lastFoot[i] = on;
  });
}

// ---- scene 1: the giants (lineup for scale, clips, drips)
const G_FOCUS_CAM = [[8.5, 4, 11.5], [17, 8, 23], [34, 16, 46]];
R20.scene({ id: "giants", label: "Giants",
  controls: [
    { type: "seg", key: "gTier", label: "Giant", value: 0, options: [[0, "Hulk 5 m"], [1, "Behemoth 10 m"], [2, "Colossus 21 m"], ["all", "Lineup"]] },
    { type: "seg", key: "gClip", label: "Clip", value: "walk", options: [["walk", "Walk"], ["slam", "Slam"], ["death", "Death"], ["idle", "Idle"]] },
    { type: "check", key: "gDrips", label: "Uranium", text: "Sacs drip (glowing splats fade)", value: true },
    { type: "check", key: "gScale", label: "Scale", text: "Rifleman, walker zombie and a car beside it", value: true },
  ],
  enter() {
    g_fxClear(); streetSlab(14, 120);
    const all0 = R20.opt.gTier === "all"; this.A = GIANT_TIERS.map((T, i) => all0 || i === +R20.opt.gTier ? makeGiant(i) : null);
    this.soldier = ownActor(makeActor("rifleman_a", 0, 0, 0)); this.walker = ownActor(makeActor("zombie_walker", 0, 0, 0));
    this.car = own(cityCarStandIn("#8a3a32"));
    this.tags = GIANT_TIERS.map(m => { const e = document.createElement("div"); e.className = "tag"; $("labels").appendChild(e); return e; });
    this.t = 0; this.place(); this.frame();
  },
  place() {
    const all = R20.opt.gTier === "all";
    this.A.forEach((A, i) => { if (!A) return; A.outer.visible = all || i === +R20.opt.gTier; A.outer.position.set(all ? [4.5, 14, 33][i] : 0, 0, 0); A.outer.rotation.y = all ? 0 : 0; A.clip = null; A.prev = null; A.last = null; });
    const sc = !!R20.opt.gScale, side = all ? -3 : -(this.cur().rig.S * 0.32 + 1.5);
    this.soldier.outer.visible = this.walker.outer.visible = this.car.visible = sc;
    this.soldier.outer.position.set(side, 0, 1.2); this.walker.outer.position.set(side - 1.1, 0, 0.2); this.car.position.set(side - 1.2, 0, -4); this.car.rotation.y = 0;
  },
  cur() { return this.A[R20.opt.gTier === "all" ? 2 : +R20.opt.gTier]; },
  frame() {
    if (R20.opt.gTier === "all") { controls.target.set(14, 6, 0); camera.position.set(14 + 34, 17, 52); return; }
    const i = +R20.opt.gTier, c = G_FOCUS_CAM[i], h = GIANTS[i].tier.h; controls.target.set(0, h * 0.45, 0); camera.position.set(c[0], c[1], c[2]);
  },
  onChange(k) { this.t = 0; if (k === "gTier") { setScene("giants"); return; } if (k === "gScale") { this.place(); } else this.A.forEach(A => { if (A) { A.clip = null; A.prev = null; } }); },
  update(dt) {
    this.t += dt; const t = this.t, o = R20.opt, clip = o.gClip, all = o.gTier === "all";
    const per = clip === "walk" || clip === "idle" ? 1e9 : (clip === "slam" ? 1.6 : 1.3) * GIANTS[0].tier.slam;
    this.A.forEach((A, i) => {
      const e0 = this.tags[i]; if (!A || !A.outer.visible) { e0.style.display = "none"; return; }
      const D = clip === "slam" ? A.T.slam + 1.2 : clip === "death" ? A.T.slam * 1.7 + 2.5 : 1e9, tt = t % D;
      if (tt < (A.tPrev || 0)) { A.fired = false; A.burst = false; }
      A.tPrev = tt;
      const P = poseGiant(A, clip, tt, dt);
      A.dripBoost = 0;
      if (clip === "walk") g_footFx(A);
      if (P.impact && !A.fired) { A.fired = true; const imp = this.impactPoint(A); g_dustBurst(imp.x, imp.z, A.T.splash * 0.5, 40 + 30 * A.T.tier, A.rig.S * 0.15); A.ring = g_shockwave(imp.x, imp.z, A.T.splash); g_shake.amp = [0.12, 0.25, 0.5][A.T.tier - 1]; A.dripBoost = 2; }
      if (P.landed && !A.burst) { A.burst = true; this.burst(A); }
      if (A.ring) { const u = (A.ring.userData.age += dt) / 0.6; A.ring.scale.setScalar(Math.max(0.01, A.ring.userData.R * gSm(u))); A.ring.material.opacity = 0.9 * (1 - u); if (u >= 1) { scene.remove(A.ring); A.ring = null; } }
      if (o.gDrips && !(clip === "death" && P.landed)) giantDrips(A, dt, A.dripBoost);
      A.glow.intensity = R20.light === "night" ? 2.2 + 0.5 * Math.sin(t * 3 + i) : 0.4;
      const e = this.tags[i]; e.style.display = A.outer.visible ? "" : "none";
      if (A.outer.visible) { const v = new THREE.Vector3(A.outer.position.x, A.T.h * 1.05, 0).project(camera), st = $("stage"); e.style.left = ((v.x + 1) / 2 * st.clientWidth) + "px"; e.style.top = ((1 - v.y) / 2 * st.clientHeight - 24) + "px"; e.textContent = A.T.name + " · " + A.T.h + " m · " + A.m.sacCount + " sacs"; }
    });
    void per;
    const idle = CLIP["rifleman/idle"]; poseActor(this.soldier, idle, t, dt);
    g_fxUpdate(dt); g_shakeUpdate(dt);
    if (R20.spin && !all) { const c = controls.target, a = dt * 0.18, dx = camera.position.x - c.x, dz = camera.position.z - c.z; camera.position.x = c.x + dx * Math.cos(a) - dz * Math.sin(a); camera.position.z = c.z + dx * Math.sin(a) + dz * Math.cos(a); }
    const A = this.cur(); say(A.T.name + " · " + clip + (clip === "slam" ? " · " + A.T.slam.toFixed(1) + " s, impact at 56 %" : clip === "walk" ? " · " + A.T.speed + " m/s, " + A.T.cycle + " s cycle" : ""));
  },
  impactPoint(A) { const v = new THREE.Vector3(), w = new THREE.Vector3(); for (const n of ["forearmL", "forearmR"]) { A.G[n].updateWorldMatrix(true, false); const p = A.rig.pivots; w.set(0, -0.3 * A.rig.S, 0.06 * A.rig.S); A.G[n].localToWorld(w); v.add(w); } v.multiplyScalar(0.5); v.y = 0; return v; },
  burst(A) {
    const S = A.rig.S, p = A.outer.position, fz = p.z + 0.5 * S;
    g_dustBurst(p.x, fz, 0.35 * S, 120, 0.1 * S); g_shake.amp = [0.15, 0.3, 0.6][A.T.tier - 1];
    for (let k = 0; k < 160 + 120 * A.T.tier; k++) { const a = Math.random() * 2 * PI, rr = Math.sqrt(Math.random()) * 0.45 * S, sz = (0.02 + 0.03 * Math.random()) * S;
      g_fxAdd("glow", { pos: [p.x + Math.cos(a) * rr * 0.8, 0.015, fz + Math.sin(a) * rr], size: [sz, 0.025, sz], ground: true, flat: true, fade: true, life: 9 + 5 * Math.random() }); }
    A.m.drips.forEach(d => { const g = A.G[d.part]; g.updateWorldMatrix(true, false); g_gW.set(d.at[0], d.at[1], d.at[2]); g.localToWorld(g_gW);
      for (let k = 0; k < 14; k++) { const s = d.r * 0.25; g_fxAdd(Math.random() < 0.4 ? "hot" : "glow", { pos: [g_gW.x, g_gW.y, g_gW.z], vel: [(Math.random() - 0.5) * 4, 2 + Math.random() * 4, (Math.random() - 0.5) * 4], size: [s, s, s], life: 5, fade: true }); } });
  },
  info() {
    const A = this.cur(), T = A.T, vox = A.root.userData.info.voxels;
    return [["Tier", GIANT_TIERS.map(x => x.name + " " + x.h + " m (" + (x.h / 1.75).toFixed(0) + "x a zombie)").join(" · ")],
      ["Speed", GIANT_TIERS.map(x => x.name + " " + x.speed + " m/s").join(" · ") + " (walker 1.6, soldier walk 1.3; proposal)"],
      ["Health", GIANT_TIERS.map(x => x.name + " " + x.hp).join(" · ") + " (a walker = 1, a rifle round 0.6; proposal)"],
      ["Slam splash", GIANT_TIERS.map(x => x.name + " " + x.splash + " m, units " + x.unitDmg + " / structures " + x.structDmg).join(" · ") + " (full at the centre, half at the edge; proposal)"],
      ["Uranium sacs", GIANT_TIERS.map((x, i) => x.name + " " + GIANT_SACS.filter(q => q[3] <= x.tier).length).join(" · ")],
      ["Voxels", (vox / 1000).toFixed(0) + "k (" + T.name + "), same " + (V_M * 100).toFixed(1) + " cm voxel as every unit"]];
  },
  notes: [["Names", "Hulk (5 m), Behemoth (10.5 m), Colossus (21 m): keep, or other names?"],
    ["Look", "Hunched, one club arm swollen with mutation, glowing uranium sacs + glowing veins, bone spurs on the bigger two, scraps of the plant worker's yellow hazmat suit around the hips. Right direction?"],
    ["Spawning", "When should they appear? Proposal: Hulk from night 3, Behemoth from night 8, Colossus as a rare night-15+ event."],
    ["Radiation", "The uranium splats only glow (no damage) in this preview. Should they hurt soldiers who stand in them?"]],
});

// ---- scene 2: assault on a defended wall line
const FIREPOWER = {   // dps against a giant: rifle 0.6 / 0.3 s x 0.8 hit, MG 0.5 / 0.083 s x 0.6, sniper 1.2 / 1.9 s (balance.json weapons)
  squad: { label: "Rifle squad (5)", rifle: 5, mg: 0, sniper: 0 },
  mg: { label: "Squad + MG team (5 + 3)", rifle: 5, mg: 3, sniper: 0 },
  platoon: { label: "Platoon (10 + 3 MG + 2 snipers)", rifle: 10, mg: 3, sniper: 2 },
};
const DPS = { rifle: 0.6 / 0.3 * 0.8, mg: 0.5 / 0.083 * 0.6, sniper: 1.2 / 1.9 };
const fpDps = f => f.rifle * DPS.rifle + f.mg * DPS.mg + f.sniper * DPS.sniper;
R20.scene({ id: "assault", label: "Assault",
  controls: [
    { type: "seg", key: "aTier", label: "Giant", value: 0, options: [[0, "Hulk"], [1, "Behemoth"], [2, "Colossus"]] },
    { type: "seg", key: "aFire", label: "Defenders", value: "mg", options: Object.entries(FIREPOWER).map(([k, f]) => [k, f.label]) },
    { type: "seg", key: "aTime", label: "Speed", value: 2, options: [[1, "1x"], [2, "2x"], [4, "4x"]] },
    { type: "check", key: "aRing", label: "Splash", text: "Show the slam's splash radius", value: true },
  ],
  enter() {
    g_fxClear(); streetSlab(26, 160);
    const T = GIANT_TIERS[+R20.opt.aTier], F = FIREPOWER[R20.opt.aFire];
    this.A = makeGiant(+R20.opt.aTier); this.T = T; this.F = F;
    this.hp = T.hp; this.t = 0; this.mode = "walk"; this.z = -62 - 0.3 * this.A.rig.S; this.modeT = 0; this.slams = 0;
    // wall line (approved reinforced wall pieces) across the street
    const W = ALL.wall_reinforced_straight; const probe = inst(W.name); const bb = new THREE.Box3().setFromObject(probe); const len = Math.max(bb.max.x - bb.min.x, bb.max.z - bb.min.z), alongX = bb.max.x - bb.min.x >= bb.max.z - bb.min.z;
    this.walls = [];
    for (let i = -3; i <= 3; i++) { const r = inst(W.name); r.userData.markers.forEach(k => k.visible = false); const g = new THREE.Group(); g.add(r); g.position.set(i * len, 0, 0); if (!alongX) g.rotation.y = PI / 2; own(g); this.walls.push({ g, hp: 1800, x: i * len, fall: 0, dead: false }); }
    // defenders behind the wall, facing the street (-z)
    this.troops = [];
    const cls = [...Array(F.rifle).fill("rifleman"), ...Array(F.mg).fill("mg"), ...Array(F.sniper).fill("sniper")];
    cls.forEach((c, i) => { const row = i % 2, x = (i - (cls.length - 1) / 2) * 1.5, z = 2.2 + row * 1.6 + (c === "sniper" ? 3 : 0);
      const a = ownActor(makeActor(c + (c === "sniper" ? "_a" : "_a"), x, z, PI)); this.troops.push({ a, cls: c, hp: c === "mg" ? 120 : c === "sniper" ? 80 : 100, dead: false, deadT: 0, next: Math.random() * 0.3, kb: [0, 0], x, z }); });
    // tracers
    this.tr = []; this.trMat = new THREE.MeshBasicMaterial({ color: new THREE.Color("#ffd27a"), toneMapped: false });
    this.ring = new THREE.Mesh(new THREE.RingGeometry(T.splash - 0.08, T.splash + 0.08, 96), new THREE.MeshBasicMaterial({ color: new THREE.Color("#ff5a3a"), transparent: true, opacity: 0.8, depthWrite: false }));
    this.ring.rotation.x = -PI / 2; this.ring.position.y = 0.04; own(this.ring);
    this.bar = document.createElement("div"); this.bar.className = "tag"; $("labels").appendChild(this.bar);
    const h = T.h; controls.target.set(0, h * 0.3, -14); camera.position.set(h * 1.6 + 18, h * 0.9 + 10, 22);
  },
  onChange() { setScene("assault"); },
  update(dtRaw) {
    const dt = dtRaw * (+R20.opt.aTime || 1), A = this.A, T = this.T, S = A.rig.S;
    this.t += dt; this.modeT += dt;
    const stopZ = -0.3 * S - 0.6;   // the impact point lands on the wall line
    let P;
    if (this.mode === "walk") {
      this.z = Math.min(stopZ, this.z + T.speed * dt);
      P = poseGiant(A, "walk", this.t, dt); g_footFx(A);
      if (this.z >= stopZ - 1e-3) { this.mode = "slam"; this.modeT = 0; A.fired = false; }
    } else if (this.mode === "slam") {
      P = poseGiant(A, "slam", this.modeT, dt);
      if (P.impact && !A.fired) { A.fired = true; this.slam(); }
      if (this.modeT > T.slam + 0.9) { this.slams++; if (this.slams >= 2 || this.troops.every(q => q.dead)) { this.mode = "end"; this.modeT = 0; } else { this.modeT = 0; A.fired = false; A.clip = null; } }
    } else if (this.mode === "dead") {
      P = poseGiant(A, "death", this.modeT, dt);
      if (P.landed && !A.burst) { A.burst = true; R20.scenes.find(s => s.id === "giants").burst.call(null, A); }
      if (this.modeT > T.slam * 1.7 + 5) setScene("assault");
    } else { P = poseGiant(A, "idle", this.t, dt); if (this.modeT > 4) setScene("assault"); return this.post(dt, dtRaw); }
    A.outer.position.set(0, 0, this.z);
    giantDrips(A, dt, A.dripBoost || 0); A.dripBoost = 0;
    A.glow.intensity = R20.light === "night" ? 2.4 : 0.4;
    // defenders: fire while the giant is within range and alive
    const dist = -this.z, alive = this.mode !== "dead";
    for (const q of this.troops) {
      if (q.dead) { q.deadT += dt; q.a.outer.position.x = q.x + q.kb[0] * gSm(q.deadT / 0.5); q.a.outer.position.z = q.z + q.kb[1] * gSm(q.deadT / 0.5); poseActor(q.a, CLIP[q.cls + "/death_a"], q.deadT, dt); continue; }
      const range = q.cls === "sniper" ? 220 : q.cls === "mg" ? 55 : 60, inR = alive && dist < range;
      poseActor(q.a, CLIP[q.cls + (inR ? "/fire" : "/aim")], inR ? (this.t % CLIP[q.cls + "/fire"].duration) : this.t, dt);
      if (!inR) continue;
      q.next -= dt;
      const iv = q.cls === "mg" ? 0.083 : q.cls === "sniper" ? 1.9 : 0.3;
      while (q.next <= 0) {
        q.next += iv; this.hp -= q.cls === "mg" ? 0.5 * 0.6 : q.cls === "sniper" ? 1.2 : 0.6 * 0.8;
        if (q.cls !== "mg" || Math.random() < 0.35) this.tracer(q, A);
      }
    }
    if (this.hp <= 0 && this.mode !== "dead") { this.hp = 0; this.mode = "dead"; this.modeT = 0; A.burst = false; }
    this.post(dt, dtRaw);
  },
  post(dt, dtRaw) {
    const A = this.A, T = this.T, S = A.rig.S;
    // tracers age
    this.tr = this.tr.filter(l => { l.userData.age += dt; if (l.userData.age > 0.07) { scene.remove(l); return false; } return true; });
    // walls falling
    for (const w of this.walls) if (w.dead && w.fall < 1) { w.fall = Math.min(1, w.fall + dt * 1.4); w.g.rotation.x = -1.45 * gSm(w.fall); w.g.position.y = -0.4 * w.fall; }
    // splash ring preview at the would-be impact point
    this.ring.visible = !!R20.opt.aRing && this.mode !== "dead"; this.ring.position.x = 0; this.ring.position.z = this.z + 0.3 * S;
    if (this.wave) { const u = (this.wave.userData.age += dt) / 0.6; this.wave.scale.setScalar(Math.max(0.01, T.splash * gSm(u))); this.wave.material.opacity = 0.9 * (1 - u); if (u >= 1) { scene.remove(this.wave); this.wave = null; } }
    g_fxUpdate(dt); g_shakeUpdate(dtRaw);
    // HP bar tag above the giant
    const v = new THREE.Vector3(0, T.h * 1.08, this.z).project(camera), st = $("stage"), f = Math.max(0, this.hp / T.hp);
    this.bar.style.left = ((v.x + 1) / 2 * st.clientWidth) + "px"; this.bar.style.top = ((1 - v.y) / 2 * st.clientHeight - 30) + "px";
    this.bar.innerHTML = T.name + " · " + Math.ceil(this.hp) + " / " + T.hp + '<div style="margin-top:3px;width:150px;height:6px;background:#0006;border-radius:3px"><div style="width:' + (f * 100).toFixed(1) + '%;height:100%;border-radius:3px;background:' + (f > 0.5 ? "#9ee03a" : f > 0.2 ? "#f0b13a" : "#e5482e") + '"></div></div>';
    const dps = fpDps(this.F), ttk = T.hp / dps, reach = (62 - 0) / T.speed;
    say(T.name + " vs " + this.F.label + ": " + dps.toFixed(1) + " dps → " + ttk.toFixed(0) + " s to kill; it reaches the wall in ~" + reach.toFixed(0) + " s" + (this.mode === "dead" ? " · killed" : this.mode === "slam" || this.mode === "end" ? " · at the wall" : ""));
    if (R20.spin) { controls.target.z += ((this.z * 0.5 - 4) - controls.target.z) * Math.min(1, dt * 0.8); }
  },
  tracer(q, A) {   // a glowing streak (stretched emissive voxel) from the muzzle toward the giant, 70 ms
    const S = A.rig.S, x0 = q.a.outer.position.x, z0 = q.a.outer.position.z - 0.5;
    const tx = (Math.random() - 0.5) * 0.35 * S, ty = (0.35 + Math.random() * 0.4) * S, tz = this.z + 0.12 * S;
    const a = new THREE.Vector3(x0, 1.4, z0), b = new THREE.Vector3(tx, ty, tz), d = b.clone().sub(a), L = d.length(), u = 0.25 + Math.random() * 0.5;
    const l = new THREE.Mesh(cubeGeo, this.trMat); l.scale.set(0.05, 0.05, Math.min(6, L * 0.35)); l.position.copy(a).addScaledVector(d, u); l.lookAt(b); l.userData.age = 0; own(l); this.tr.push(l);
    if (Math.random() < 0.5) g_fxAdd(Math.random() < 0.5 ? "blood" : "glow", { pos: [tx, ty, tz + 0.05 * S], vel: [(Math.random() - 0.5) * 2, 1 + Math.random() * 2, -1 - Math.random() * 2], size: [0.08, 0.08, 0.08], life: 0.8, fade: true });
  },
  slam() {
    const A = this.A, T = this.T, S = A.rig.S, cx = 0, cz = this.z + 0.3 * S;
    g_dustBurst(cx, cz, T.splash * 0.5, 50 + 40 * T.tier, S * 0.15); this.wave = g_shockwave(cx, cz, T.splash); this.wave.userData.age = 0;
    g_shake.amp = [0.15, 0.3, 0.6][T.tier - 1]; A.dripBoost = 2;
    for (const w of this.walls) {
      if (w.dead) continue; const d = Math.abs(w.x - cx) + Math.abs(cz) * 0, f = d < T.splash ? 1 - 0.5 * d / T.splash : 0; if (!f) continue;
      w.hp -= T.structDmg * f;
      for (let k = 0; k < 18 * f; k++) { const s = 0.12 + Math.random() * 0.25; g_fxAdd("debris", { pos: [w.x + (Math.random() - 0.5) * 3, 1 + Math.random(), 0.3], vel: [(Math.random() - 0.5) * 4, 2 + Math.random() * 5, 2 + Math.random() * 4], size: [s, s, s], life: 3, spin: 6, fade: true }); }
      if (w.hp <= 0) w.dead = true;
    }
    for (const q of this.troops) {
      if (q.dead) continue; const dx = q.x - cx, dz = q.z - cz, d = Math.hypot(dx, dz); if (d > T.splash) continue;
      const dmg = T.unitDmg * (1 - 0.5 * d / T.splash); q.hp -= dmg;
      if (q.hp <= 0) { q.dead = true; q.deadT = 0; const k = (T.splash - d) * 0.5 + 1; q.kb = [dx / (d || 1) * k, dz / (d || 1) * k]; }
    }
  },
  info() {
    const T = this.T || GIANT_TIERS[0], F = this.F || FIREPOWER.mg, dps = fpDps(F);
    return [["Giant", T.name + " " + T.h + " m · " + T.hp + " hp · " + T.speed + " m/s"],
      ["Defenders", F.label + " = " + dps.toFixed(1) + " dps (rifle " + DPS.rifle.toFixed(1) + ", MG " + DPS.mg.toFixed(1) + ", sniper " + DPS.sniper.toFixed(2) + " per soldier; balance.json weapons)"],
      ["Time to kill", (T.hp / dps).toFixed(0) + " s; it walks the last 62 m in " + (62 / T.speed).toFixed(0) + " s"],
      ["Slam", T.splash + " m splash · units " + T.unitDmg + " (half at the edge) · structures " + T.structDmg + " (reinforced wall 1800)"]];
  },
  notes: [["Firepower", "Proposal: a rifle squad kills a Hulk; a Behemoth needs an MG team too; a Colossus walks through a platoon: it needs the bombardment (or several squads). Right balance?"],
    ["Slam", "Every slam hits everything in the radius: soldiers die or are thrown, a reinforced wall breaks only to a Colossus. Should giants also stomp (smaller splash on every step)?"]],
});
window.__giant = { cam(x, y, z, tx, ty, tz) { R20.spin = false; controls.target.set(tx, ty, tz); camera.position.set(x, y, z); }, seek(t) { const S = R20.cur; for (let k = 0; k < Math.round(t / 0.05); k++) tick(0.05); void S; } };
