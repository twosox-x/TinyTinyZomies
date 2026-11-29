/* ---- Giant irradiated zombies (Giant Lab, PREVIEW ONLY, PENDING OWNER REVIEW). Renderer-free library code, evaluated in the
   military library scope (pal, PAL, makeSet, V_M). Owner brief: giants mutated by a nuclear-plant explosion + the virus, 3 height
   tiers (3x / 6x / 12x a 1.75 m zombie: 5.25 / 10.5 / 21 m), slower the bigger, splash damage to units and structures, need a lot
   of firepower; uranium sacs all over the body dripping as they walk.
   Same 9.4 cm voxel (V_M) as every other unit, so the giants keep the game's pixel size. One sculpt (signed distance primitives,
   design units: standing height 0.86) scaled per tier; mutations grow with the tier (more sacs, heavier club arm, bone spurs).
   Rig: pelvis (root) > torso > head / upperArm > forearm; pelvis > thigh > shin > foot. Pivots model-space cells, sets relative
   to their pivot (vehicle-library convention). Ragged remains of the plant worker's hazmat coverall around the hips. */
const GIANT_TIERS = [   // proposal (UNAPPROVED); hp in zombie units (a walker = 1, a rifle round 0.6)
  { tier: 1, name: "Hulk", h: 5.25, hp: 400, speed: 1.3, cycle: 1.7, slam: 2.2, splash: 3.0, unitDmg: 60, structDmg: 250, club: 0.85, spurs: 0 },
  { tier: 2, name: "Behemoth", h: 10.5, hp: 1500, speed: 1.0, cycle: 2.8, slam: 3.0, splash: 5.0, unitDmg: 120, structDmg: 700, club: 1.0, spurs: 1 },
  { tier: 3, name: "Colossus", h: 21.0, hp: 6000, speed: 0.8, cycle: 4.4, slam: 4.0, splash: 9.0, unitDmg: 220, structDmg: 2000, club: 1.15, spurs: 2 },
];
const GIANT_D = 0.86;   // design units: standing height (hump top)
pal("gSkin", "#7d8a4f", 0.07); pal("gSkin2", "#6f7b45", 0.07); pal("gShade", "#535b35", 0.06); pal("gBlotch", "#6e5961", 0.06);
pal("gBurn", "#2f2c25", 0.05); pal("gRaw", "#7a2f2e", 0.06); pal("gRawDark", "#4f1f24", 0.05); pal("gBone", "#d3caaf", 0.05);
pal("gNail", "#3e3530", 0.04); pal("gMouth", "#1a0f10", 0.02); pal("gTeeth", "#c4b994", 0.05); pal("gInflamed", "#8a4f4a", 0.06);
pal("gSacSkin", "#556b1e", 0.06); pal("gSacVein", "#3c4a16", 0.05);
pal("gHaz", "#c39d2a", 0.07); pal("gHazDirty", "#7f6c2c", 0.07); pal("gHazStrip", "#b4b4a6", 0.04);
pal("gEye", "#eaff6a", 0.0, 1); pal("gSacGlow", "#d0f53c", 0.05, 1); pal("gSacHot", "#f4ff9a", 0.03, 1); pal("gVein", "#9ad62c", 0.04, 1);

// ---- tiny deterministic value noise (design space)
function gHash(x, y, z) { let h = Math.imul(x | 0, 374761393) ^ Math.imul(y | 0, 668265263) ^ Math.imul(z | 0, 2147483647); h = Math.imul(h ^ (h >>> 13), 1274126177); return ((h ^ (h >>> 16)) >>> 0) / 4294967296; }
function gNoise(x, y, z) {
  const xi = Math.floor(x), yi = Math.floor(y), zi = Math.floor(z), xf = x - xi, yf = y - yi, zf = z - zi;
  const s = t => t * t * (3 - 2 * t), u = s(xf), v = s(yf), w = s(zf), L = (a, b, t) => a + (b - a) * t;
  const c = (dx, dy, dz) => gHash(xi + dx, yi + dy, zi + dz);
  return L(L(L(c(0, 0, 0), c(1, 0, 0), u), L(c(0, 1, 0), c(1, 1, 0), u), v), L(L(c(0, 0, 1), c(1, 0, 1), u), L(c(0, 1, 1), c(1, 1, 1), u), v), w);
}
const gN = (p, f, o) => gNoise(p[0] * f + (o || 0), p[1] * f + 3.1 * (o || 0), p[2] * f);

// ---- SDF primitives (design units)
const gv = { sub: (a, b) => [a[0] - b[0], a[1] - b[1], a[2] - b[2]], dot: (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2], len: a => Math.hypot(a[0], a[1], a[2]) };
function sdEll(p, c, r) {
  const q = [(p[0] - c[0]) / r[0], (p[1] - c[1]) / r[1], (p[2] - c[2]) / r[2]], k0 = gv.len(q);
  const k1 = Math.hypot(q[0] / r[0], q[1] / r[1], q[2] / r[2]);
  return k1 > 1e-9 ? k0 * (k0 - 1) / k1 : -Math.min(r[0], r[1], r[2]);
}
function sdCap(p, a, b, r0, r1) {
  const ba = gv.sub(b, a), pa = gv.sub(p, a), t = Math.max(0, Math.min(1, gv.dot(pa, ba) / gv.dot(ba, ba)));
  return gv.len([pa[0] - ba[0] * t, pa[1] - ba[1] * t, pa[2] - ba[2] * t]) - (r0 + (r1 - r0) * t);
}
function smin(a, b, k) { const h = Math.max(k - Math.abs(a - b), 0) / k; return Math.min(a, b) - h * h * k * 0.25; }
const gE = (c, r, tag) => ({ t: "e", c, r, tag }), gC = (a, b, r0, r1, tag) => ({ t: "c", a, b, r0, r1, tag }), gX = (c, r, tag) => ({ t: "x", c, r, tag });
function primD(q, p) { return q.t === "c" ? sdCap(p, q.a, q.b, q.r0, q.r1) : sdEll(p, q.c, q.r); }
function primBox(q) {
  if (q.t === "c") { const m = Math.max(q.r0, q.r1); return [Math.min(q.a[0], q.b[0]) - m, Math.max(q.a[0], q.b[0]) + m, Math.min(q.a[1], q.b[1]) - m, Math.max(q.a[1], q.b[1]) + m, Math.min(q.a[2], q.b[2]) - m, Math.max(q.a[2], q.b[2]) + m]; }
  return [q.c[0] - q.r[0], q.c[0] + q.r[0], q.c[1] - q.r[1], q.c[1] + q.r[1], q.c[2] - q.r[2], q.c[2] + q.r[2]];
}

// ---- the sculpt (design units, +X = the giant's left, +Z = forward, y up; standing height GIANT_D)
const GIANT_RIG = { hip: 0.37, L1: 0.17, L2: 0.15, ankle: 0.05, hipX: 0.145 };   // design units (legs straight down in rest)
function giantParts(T) {
  const k = T.club, sp = T.spurs, R = GIANT_RIG;
  const P = {};
  P.pelvis = { pivot: [0, R.hip, 0], parent: null, prims: [gE([0, 0.39, -0.02], [0.19, 0.1, 0.14], "cloth"), gE([0, 0.435, 0.02], [0.17, 0.085, 0.15], "cloth"),
    gE([R.hipX, R.hip, 0], [0.1, 0.085, 0.1], "cloth"), gE([-R.hipX, R.hip, 0], [0.1, 0.085, 0.1], "cloth")] };
  P.torso = { pivot: [0, 0.43, 0], parent: "pelvis", prims: [
    gE([0, 0.49, 0.02], [0.18, 0.12, 0.17]), gE([0, 0.625, 0.04], [0.215, 0.13, 0.165]), gE([0.025, 0.71, -0.07], [0.2, 0.14, 0.16]),
    gE([0.215, 0.69, 0.045], [0.095, 0.09, 0.095]), gE([-0.245, 0.705, 0.035], [0.12 * k, 0.11 * k, 0.115 * k]),
    gE([0, 0.755, 0.07], [0.12, 0.06, 0.1]), gE([0.06, 0.6, 0.17], [0.07, 0.06, 0.04]), gE([-0.07, 0.6, 0.17], [0.075, 0.06, 0.04]),   // pecs
    ...(sp >= 1 ? [gC([0.01, 0.8, -0.1], [0.0, 0.88, -0.2], 0.022, 0.004, "bone"), gC([0.06, 0.76, -0.15], [0.08, 0.81, -0.26], 0.02, 0.004, "bone"), gC([-0.05, 0.75, -0.16], [-0.07, 0.79, -0.27], 0.018, 0.004, "bone")] : []),
    ...(sp >= 2 ? [gC([-0.02, 0.67, -0.18], [-0.03, 0.69, -0.29], 0.018, 0.003, "bone"), gC([-0.28, 0.79, 0.0], [-0.33, 0.87, -0.04], 0.02, 0.003, "bone"), gC([-0.31, 0.77, 0.07], [-0.37, 0.83, 0.1], 0.016, 0.003, "bone"),
                   gE([-0.12, 0.55, 0.15], [0.05, 0.045, 0.03], "raw"), gE([0.14, 0.52, -0.12], [0.05, 0.06, 0.04], "raw")] : [])] };
  P.head = { pivot: [0, 0.75, 0.12], parent: "torso", prims: [gE([0, 0.79, 0.205], [0.064, 0.07, 0.07]), gE([0, 0.815, 0.252], [0.066, 0.024, 0.034]),
    gE([0, 0.748, 0.235], [0.064, 0.036, 0.064]), gC([0, 0.75, 0.12], [0, 0.78, 0.19], 0.058, 0.05), gE([0.045, 0.755, 0.2], [0.03, 0.03, 0.04]), gE([-0.045, 0.755, 0.2], [0.03, 0.03, 0.04]),
    gE([0.028, 0.797, 0.268], [0.013, 0.011, 0.01], "eye"), gE([-0.026, 0.795, 0.268], [0.014, 0.012, 0.01], "eye"),
    gX([0, 0.757, 0.285], [0.042, 0.016, 0.04], "mouth"), gX([0.028, 0.798, 0.282], [0.018, 0.014, 0.014], "socket"), gX([-0.026, 0.796, 0.282], [0.019, 0.015, 0.014], "socket")] };
  P.upperArmL = { pivot: [0.235, 0.69, 0.045], parent: "torso", prims: [gE([0.235, 0.69, 0.045], [0.085, 0.085, 0.085]), gC([0.235, 0.69, 0.045], [0.29, 0.49, 0.08], 0.07, 0.058)] };
  P.forearmL = { pivot: [0.29, 0.49, 0.08], parent: "upperArmL", prims: [gE([0.29, 0.49, 0.08], [0.06, 0.06, 0.06]), gC([0.29, 0.49, 0.08], [0.305, 0.3, 0.12], 0.06, 0.045),
    gE([0.307, 0.255, 0.13], [0.047, 0.06, 0.05]), gC([0.287, 0.23, 0.15], [0.28, 0.18, 0.165], 0.014, 0.008, "nail"), gC([0.307, 0.225, 0.155], [0.307, 0.17, 0.172], 0.014, 0.008, "nail"),
    gC([0.327, 0.23, 0.15], [0.335, 0.18, 0.163], 0.013, 0.007, "nail"), gC([0.27, 0.27, 0.15], [0.255, 0.22, 0.175], 0.013, 0.007, "nail")] };
  P.upperArmR = { pivot: [-0.265, 0.7, 0.035], parent: "torso", prims: [gE([-0.265, 0.7, 0.035], [0.105 * k, 0.105 * k, 0.105 * k]), gC([-0.265, 0.7, 0.035], [-0.33, 0.47, 0.07], 0.095 * k, 0.082 * k)] };
  P.forearmR = { pivot: [-0.33, 0.47, 0.07], parent: "upperArmR", prims: [gE([-0.33, 0.47, 0.07], [0.085 * k, 0.085 * k, 0.085 * k]), gC([-0.33, 0.47, 0.07], [-0.345, 0.25, 0.11], 0.092 * k, 0.078 * k),
    gE([-0.35, 0.175, 0.12], [0.098 * k, 0.088 * k, 0.1 * k]),
    gC([-0.31, 0.15, 0.2], [-0.3, 0.125, 0.235], 0.022, 0.007, "bone"), gC([-0.35, 0.145, 0.205], [-0.35, 0.115, 0.245], 0.022, 0.007, "bone"), gC([-0.39, 0.15, 0.2], [-0.4, 0.125, 0.235], 0.02, 0.006, "bone"),
    ...(sp >= 1 ? [gC([-0.42, 0.3, 0.06], [-0.48, 0.33, 0.03], 0.02, 0.004, "bone")] : [])] };
  for (const s of [1, -1]) {
    const n = s > 0 ? "L" : "R", x = s * R.hipX, kn = R.hip - R.L1, an = R.ankle;
    P["thigh" + n] = { pivot: [x, R.hip, 0], parent: "pelvis", prims: [gE([x, R.hip, 0], [0.08, 0.08, 0.08], "cloth"), gC([x, R.hip, 0], [x, kn, 0.0], 0.1, 0.078), gE([x + s * 0.02, 0.3, 0.01], [0.088, 0.075, 0.088], "cloth")] };
    P["shin" + n] = { pivot: [x, kn, 0], parent: "thigh" + n, prims: [gE([x, kn, 0.012], [0.078, 0.075, 0.08]), gC([x, kn, 0], [x, an, -0.005], 0.075, 0.058), gE([x, 0.13, -0.035], [0.062, 0.07, 0.055])] };
    P["foot" + n] = { pivot: [x, an, 0], parent: "shin" + n, prims: [gE([x, an, 0], [0.06, 0.05, 0.06]), gE([x, 0.032, 0.04], [0.074, 0.034, 0.1]),
      gC([x - 0.035, 0.02, 0.11], [x - 0.04, 0.012, 0.14], 0.016, 0.008, "nail"), gC([x, 0.022, 0.12], [x, 0.012, 0.15], 0.017, 0.008, "nail"), gC([x + 0.035, 0.02, 0.11], [x + 0.04, 0.012, 0.14], 0.016, 0.008, "nail")] };
  }
  return P;
}
// uranium sacs: [part, approximate design position, radius, min tier]; projected onto the body surface at build time
const GIANT_SACS = [
  ["torso", [0.08, 0.76, -0.17], 0.052, 1], ["torso", [-0.11, 0.7, -0.18], 0.045, 1], ["torso", [0.15, 0.47, 0.13], 0.036, 1], ["forearmR", [-0.42, 0.33, 0.06], 0.042, 1],
  ["thighL", [0.21, 0.3, 0.06], 0.035, 1], ["head", [0.055, 0.84, 0.17], 0.024, 1], ["torso", [-0.28, 0.8, -0.02], 0.04, 1],
  ["torso", [0.0, 0.64, -0.2], 0.04, 2], ["torso", [0.15, 0.66, -0.15], 0.035, 2], ["torso", [-0.1, 0.59, 0.19], 0.03, 2], ["upperArmL", [0.31, 0.61, 0.0], 0.03, 2],
  ["thighR", [-0.21, 0.27, -0.05], 0.032, 2], ["forearmR", [-0.3, 0.27, 0.19], 0.03, 2],
  ["torso", [0.05, 0.42, 0.17], 0.03, 3], ["torso", [-0.17, 0.77, -0.11], 0.038, 3], ["shinL", [0.14, 0.14, -0.08], 0.026, 3], ["forearmL", [0.34, 0.4, 0.07], 0.026, 3],
  ["torso", [0.22, 0.75, -0.04], 0.03, 3], ["pelvis", [-0.12, 0.38, -0.12], 0.03, 3], ["upperArmR", [-0.37, 0.6, -0.02], 0.035, 3],
];

function buildGiant(T) {
  const S = T.h / GIANT_D, cellD = V_M / S;   // design units per voxel
  const P = giantParts(T), sacs = [];
  const bodyD = (part, p) => { let d = 1e9; for (const q of part.prims) if (q.t !== "x") d = smin(d, primD(q, p), 0.022); return d; };
  for (const [pn, c0, r, tmin] of GIANT_SACS) {
    if (T.tier < tmin) continue;
    const part = P[pn], p = c0.slice(), e = 0.002;
    for (let it = 0; it < 12; it++) {   // walk onto the surface along the gradient
      const d = bodyD(part, p), g = [bodyD(part, [p[0] + e, p[1], p[2]]) - bodyD(part, [p[0] - e, p[1], p[2]]), bodyD(part, [p[0], p[1] + e, p[2]]) - bodyD(part, [p[0], p[1] - e, p[2]]), bodyD(part, [p[0], p[1], p[2] + e]) - bodyD(part, [p[0], p[1], p[2] - e])];
      const gl = gv.len(g) || 1; for (let i = 0; i < 3; i++) p[i] -= d * g[i] / gl;
      if (it === 11) { const n = g.map(v => v / gl), rr = r * 1.35; for (let i = 0; i < 3; i++) p[i] += n[i] * rr * 0.55; sacs.push({ part: pn, c: p, r: rr, n }); }
    }
  }
  const parts = [], drips = [];
  for (const [name, part] of Object.entries(P)) {
    const mySacs = sacs.filter(s => s.part === name);
    let bb = [1e9, -1e9, 1e9, -1e9, 1e9, -1e9];
    for (const q of part.prims) { if (q.t === "x") continue; const b = primBox(q); for (let i = 0; i < 6; i++) bb[i] = i % 2 ? Math.max(bb[i], b[i]) : Math.min(bb[i], b[i]); }
    for (const s of mySacs) { bb[0] = Math.min(bb[0], s.c[0] - s.r * 1.2); bb[1] = Math.max(bb[1], s.c[0] + s.r * 1.2); bb[2] = Math.min(bb[2], s.c[1] - s.r * 1.4); bb[3] = Math.max(bb[3], s.c[1] + s.r * 1.2); bb[4] = Math.min(bb[4], s.c[2] - s.r * 1.2); bb[5] = Math.max(bb[5], s.c[2] + s.r * 1.2); }
    const pad = 0.02; bb = bb.map((v, i) => v + (i % 2 ? pad : -pad));
    const pc = part.pivot.map(v => v / cellD);   // pivot in cells (model space)
    const set = makeSet(1), shell = 1.7 * cellD;
    const i0 = Math.floor(bb[0] / cellD - pc[0]), i1 = Math.ceil(bb[1] / cellD - pc[0]), j0 = Math.floor(bb[2] / cellD - pc[1]), j1 = Math.ceil(bb[3] / cellD - pc[1]), k0 = Math.floor(bb[4] / cellD - pc[2]), k1 = Math.ceil(bb[5] / cellD - pc[2]);
    const adds = part.prims.filter(q => q.t !== "x" && q.tag !== "eye"), eyes = part.prims.filter(q => q.tag === "eye"), subs = part.prims.filter(q => q.t === "x");
    const field = (p, A, E, X, SC) => {   // -> [dd, d (flesh), ds (sac), carve, best, bd, sac, ctag]
      let d = 1e9, best = null, bd = 1e9;
      for (const q of A) { const dq = primD(q, p); if (dq < bd) { bd = dq; best = q; } d = smin(d, dq, q.tag === "bone" || q.tag === "nail" ? 0.006 : 0.022); }
      d += (gN(p, 10) - 0.5) * 0.011;   // lumpy flesh
      let ds = 1e9, sac = null;
      for (const s of SC) { const dq = sdEll(p, [s.c[0], s.c[1] - s.r * 0.12, s.c[2]], [s.r, s.r * 1.14, s.r]) + (gN(p, 90, 3) - 0.5) * 0.004; if (dq < ds) { ds = dq; sac = s; } }
      let dd = Math.min(smin(d, ds, 0.012), ds), carve = 1e9, ctag = null;
      for (const q of X) { const dq = primD(q, p); if (dq < carve) { carve = dq; ctag = q.tag; } }
      if (-carve > dd) dd = -carve;
      for (const q of E) { const dq = primD(q, p); if (dq < dd) { dd = dq; best = q; bd = dq; d = dq; } }   // eyes sit in the carved sockets
      return [dd, d, ds, carve, best, bd, sac, ctag];
    };
    const BK = 4, half = BK * cellD * 0.5 * Math.sqrt(3) * 1.25 + 0.012, near = (bx, q) => bx[0] <= q[1] && bx[1] >= q[0] && bx[2] <= q[3] && bx[3] >= q[2] && bx[4] <= q[5] && bx[5] >= q[4];
    const all = { A: adds.map(q => [q, primBox(q)]), E: eyes.map(q => [q, primBox(q)]), X: subs.map(q => [q, primBox(q)]), S: mySacs.map(s => [s, [s.c[0] - s.r * 1.2, s.c[0] + s.r * 1.2, s.c[1] - s.r * 1.4, s.c[1] + s.r * 1.2, s.c[2] - s.r * 1.2, s.c[2] + s.r * 1.2]]) };
    for (let bi = i0; bi <= i1; bi += BK) for (let bj = j0; bj <= j1; bj += BK) for (let bk = k0; bk <= k1; bk += BK) {
      const cc = [(pc[0] + bi + BK / 2) * cellD, (pc[1] + bj + BK / 2) * cellD, (pc[2] + bk + BK / 2) * cellD];
      const r = half + 0.03, bx = [cc[0] - r, cc[0] + r, cc[1] - r, cc[1] + r, cc[2] - r, cc[2] + r];
      const pick = k => all[k].filter(([, b]) => near(bx, b)).map(([q]) => q);
      const A = pick("A"), Ey = pick("E"), Xs = pick("X"), SC = pick("S");
      if (!A.length && !Ey.length && !SC.length) continue;
      const f0 = field(cc, A, Ey, Xs, SC)[0];
      if (f0 > half || f0 < -(half + shell)) continue;
      for (let i = bi; i < bi + BK && i <= i1; i++) for (let j = bj; j < bj + BK && j <= j1; j++) for (let kk = bk; kk < bk + BK && kk <= k1; kk++) {
      const p = [(pc[0] + i + 0.5) * cellD, (pc[1] + j + 0.5) * cellD, (pc[2] + kk + 0.5) * cellD];
      const [dd, d, ds, carve, best, bd, sac, ctag] = field(p, A, Ey, Xs, SC);
      if (dd > 0 || dd < -shell) continue;
      let m;
      if (ds <= d + 0.003 && sac) {
        const n = gN(p, 60, 11), vn = Math.abs(gN(p, 16, 5) - 0.5), up = (p[1] - sac.c[1]) / sac.r;
        m = vn < 0.035 ? "gSacVein" : n > 0.8 ? "gSacHot" : up > 0.55 && n < 0.45 ? "gSacSkin" : "gSacGlow";   // membrane veins, thicker skin on top
        if (p[1] < sac.c[1] - sac.r * 0.9 && n > 0.4) m = "gSacHot";   // the drip lip
      } else if (best && best.tag === "eye") m = "gEye";
      else if (carve < 0.006 && -carve <= dd + 0.006) {
        m = ctag === "mouth" ? (Math.abs(p[1] - 0.757) > 0.009 && gN(p, 160) > 0.45 ? "gTeeth" : "gMouth") : "gMouth";
      } else if (best && best.tag === "bone") m = bd < -0.004 || gN(p, 80) > 0.25 ? "gBone" : "gInflamed";
      else if (best && best.tag === "nail") m = "gNail";
      else {
        let sd = 1e9; for (const s of sacs) sd = Math.min(sd, gv.len(gv.sub(p, s.c)) - s.r * 1.15);   // all sacs (veins cross parts)
        const n1 = gN(p, 9, 1), n2 = gN(p, 30, 2), vein = Math.abs(gN(p, 34, 9) - 0.5);
        if (sd < 0.01) m = "gInflamed";
        else if (sd < 0.085 && vein < 0.028 + 0.02 * (1 - sd / 0.085)) m = "gVein";
        else if (best && best.tag === "raw") m = n2 > 0.55 ? "gRawDark" : "gRaw";
        else if (best && best.tag === "cloth" && p[1] > 0.285 && gN(p, 22, 4) > 0.3) m = Math.abs(p[1] - 0.335) < 0.009 ? "gHazStrip" : n2 > 0.62 ? "gHazDirty" : "gHaz";
        else if (n1 > 0.72 && n2 > 0.3) m = n2 > 0.75 ? "gRaw" : "gBlotch";
        else if (n2 > 0.84) m = "gBurn";
        else if (p[1] < 0.06 && name.startsWith("foot")) m = "gShade";
        else m = n2 > 0.5 ? "gSkin2" : "gSkin";
      }
      set.set(i + 0.5, j + 0.5, kk + 0.5, m);
      }
    }
    parts.push({ name, set, unitM: V_M, pivot: pc, parent: part.parent, weaponSpace: true, rigid: true });
    for (const s of mySacs) drips.push({ part: name, r: s.r * S, at: [s.c[0] * S - part.pivot[0] * S, (s.c[1] - s.r * 1.15) * S - part.pivot[1] * S, s.c[2] * S - part.pivot[2] * S] });   // metres, part-local
  }
  const rig = { S, hip: GIANT_RIG.hip * S, L1: GIANT_RIG.L1 * S, L2: GIANT_RIG.L2 * S, ankle: GIANT_RIG.ankle * S, hipX: GIANT_RIG.hipX * S,
    pivots: Object.fromEntries(Object.entries(P).map(([n, p]) => [n, p.pivot.map(v => v * S)])) };
  return { name: "giant_t" + T.tier, label: "Giant " + T.name + " (" + T.h + " m, proposal)", kind: "giant", cat: "giant", tier: T, unitM: V_M,
           parts, sockets: [], rig, drips, sacCount: sacs.length, dims: { H: T.h } };
}
// ---- baking: the voxelization is slow for the Colossus (300k+ voxels), so build_page.mjs bakes all tiers in node and embeds
// them (GIANT_BAKED); the page only rebuilds the sets. Per voxel 4 x int16: cell x, y, z (centre - 0.5), material index.
function giantBake(m) {
  const mats = [], mi = {};
  const parts = m.parts.map(p => {
    const a = new Int16Array(p.set.map.size * 4); let k = 0;
    for (const c of p.set.map.values()) { if (!(c.m in mi)) { mi[c.m] = mats.length; mats.push(c.m); } a[k++] = Math.round(c.x - 0.5); a[k++] = Math.round(c.y - 0.5); a[k++] = Math.round(c.z - 0.5); a[k++] = mi[c.m]; }
    return { name: p.name, pivot: p.pivot, parent: p.parent, data: Buffer.from(a.buffer).toString("base64") };
  });
  return { tier: m.tier.tier, mats, parts, rig: m.rig, drips: m.drips, sacCount: m.sacCount };
}
function giantUnbake(T, B) {
  const parts = B.parts.map(p => {
    const bin = atob(p.data), u8 = new Uint8Array(bin.length); for (let i = 0; i < bin.length; i++) u8[i] = bin.charCodeAt(i);
    const a = new Int16Array(u8.buffer), set = makeSet(1);
    for (let i = 0; i < a.length; i += 4) set.set(a[i] + 0.5, a[i + 1] + 0.5, a[i + 2] + 0.5, B.mats[a[i + 3]]);
    return { name: p.name, set, unitM: V_M, pivot: p.pivot, parent: p.parent, weaponSpace: true, rigid: true };
  });
  return { name: "giant_t" + T.tier, label: "Giant " + T.name + " (" + T.h + " m, proposal)", kind: "giant", cat: "giant", tier: T, unitM: V_M,
           parts, sockets: [], rig: B.rig, drips: B.drips, sacCount: B.sacCount, dims: { H: T.h } };
}
function giantModel(i) {   // baked when available, else built live (slow for the Colossus)
  const T = GIANT_TIERS[i];
  if (!giantModel.cache) giantModel.cache = {};
  if (giantModel.cache[i]) return giantModel.cache[i];
  const B = typeof GIANT_BAKED !== "undefined" && GIANT_BAKED[i];
  const m = B ? giantUnbake(T, B) : buildGiant(T);
  ALL[m.name] = m; return giantModel.cache[i] = m;
}
