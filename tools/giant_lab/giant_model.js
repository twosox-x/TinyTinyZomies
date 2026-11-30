/* ---- Giant irradiated zombies (Giant Lab, PREVIEW ONLY, PENDING OWNER REVIEW). Renderer-free library code, evaluated in the
   military library scope (pal, PAL, makeSet, V_M). Owner brief: giants mutated by a nuclear-plant explosion + the virus, 3 height
   tiers (3x / 6x / 12x a 1.75 m zombie: 5.25 / 10.5 / 21 m), slower the bigger, splash damage to units and structures, need a lot
   of firepower; uranium sacs all over the body dripping as they walk. Owner v2: three DIFFERENT designs, each moving its own way:
   - Hulk (5 m): the fresh mutation, an upright brawler still in its torn hazmat coverall (respirator hanging), one arm fused into
     a tumour club full of sacs; lurching stride; one-arm hammer-fist; dies falling on its back.
   - Behemoth (10.5 m): a knuckle-walking beast on four limbs, huge forearms, short hind legs, low tusked head, a ridge of sacs and
     bone spines along the back; 4-beat gait; rears up and slams both fists; dies rolling onto its side.
   - Colossus (21 m): a bloated walking reactor, chest split open over a glowing uranium core behind its ribs, three eyes, a withered
     arm and an extra arm sprouting from its flank, pillar legs; swaying shuffle; sumo stomp with a radiation pulse; dies on its
     knees as the core bursts.
   Same 9.4 cm voxel (V_M) as every unit (the game's pixel size). Signed-distance sculpts in design units (height 0.86 = the tier's
   height). Rig: pelvis (root) > torso > head / arms; pelvis > thigh > shin > foot. Pivots model-space cells, sets relative to
   their pivot (vehicle-library convention). */
const GIANT_TIERS = [   // proposal (UNAPPROVED); hp in zombie units (a walker = 1, a rifle round 0.6); reach = attack impact ahead (design)
  { tier: 1, name: "Hulk", h: 5.25, hp: 400, speed: 1.3, cycle: 1.7, slam: 2.2, splash: 3.0, unitDmg: 100, structDmg: 400, reach: [0, 0.3], attack: "double-fist slam" },
  { tier: 2, name: "Behemoth", h: 10.5, hp: 1500, speed: 1.0, cycle: 2.6, slam: 3.2, splash: 5.0, unitDmg: 150, structDmg: 1000, reach: [0, 0.62], attack: "rear-up slam" },
  { tier: 3, name: "Colossus", h: 21.0, hp: 6000, speed: 0.8, cycle: 4.6, slam: 4.2, splash: 9.0, unitDmg: 250, structDmg: 2400, reach: [-0.17, 0.08], attack: "stomp + radiation pulse" },
];
const GIANT_D = 0.86;   // design units: standing height
pal("gSkin", "#7d8a4f", 0.07); pal("gSkin2", "#6f7b45", 0.07); pal("gShade", "#535b35", 0.06); pal("gBlotch", "#6e5961", 0.06);
pal("gSkinA", "#8d9a58", 0.07); pal("gSkinA2", "#7f8b4e", 0.07);                                  // Hulk: fresh, closest to the walkers
pal("gSkinB", "#5f6944", 0.07); pal("gSkinB2", "#535c3c", 0.07); pal("gBlotchB", "#5a4652", 0.06);  // Behemoth: dark, mottled
pal("gSkinC", "#8b8a4a", 0.07); pal("gSkinC2", "#7b7a41", 0.07); pal("gBlotchC", "#7a5f54", 0.06);  // Colossus: jaundiced, cooked
pal("gBurn", "#2f2c25", 0.05); pal("gRaw", "#7a2f2e", 0.06); pal("gRawDark", "#4f1f24", 0.05); pal("gBone", "#d3caaf", 0.05);
pal("gNail", "#3e3530", 0.04); pal("gMouth", "#1a0f10", 0.02); pal("gTeeth", "#c4b994", 0.05); pal("gInflamed", "#8a4f4a", 0.06);
pal("gSacSkin", "#556b1e", 0.06); pal("gSacVein", "#3c4a16", 0.05);
pal("gHaz", "#c39d2a", 0.07); pal("gHazDirty", "#7f6c2c", 0.07); pal("gHazStrip", "#b4b4a6", 0.04); pal("gMask", "#2d2f2c", 0.04); pal("gMask2", "#5b5e57", 0.05, 2);
pal("gEye", "#eaff6a", 0.0, 1); pal("gSacGlow", "#d0f53c", 0.05, 1); pal("gSacHot", "#f4ff9a", 0.03, 1); pal("gVein", "#9ad62c", 0.04, 1); pal("gCore", "#e9ff7a", 0.05, 1);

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

// ---- the sculpts (design units, +X = the giant's left, +Z = forward, y up). Each design: rig (legs hang straight down from the
// hip pivots; the Behemoth's arms hang straight down from the shoulders to the knuckles), parts, sacs [part, approx pos, radius].
const gLegs = (P, R, o) => {   // thigh / shin / foot for both sides
  for (const s of [1, -1]) {
    const n = s > 0 ? "L" : "R", x = s * R.hipX, z = R.hipZ || 0, hy = R.hip, kn = hy - R.L1, an = R.ankle;
    P["thigh" + n] = { pivot: [x, hy, z], parent: "pelvis", prims: [gE([x, hy, z], [o.th * 0.9, o.th * 0.85, o.th * 0.9], o.cloth), gC([x, hy, z], [x, kn, z], o.th, o.th * 0.8, o.cloth)] };
    P["shin" + n] = { pivot: [x, kn, z], parent: "thigh" + n, prims: [gE([x, kn, z + 0.01], [o.sh * 1.02, o.sh, o.sh * 1.05], o.cloth), gC([x, kn, z], [x, an, z - 0.005], o.sh, o.sh * 0.78, o.cloth), gE([x, kn - 0.07, z - 0.035], [o.sh * 0.8, o.sh, o.sh * 0.75], o.cloth)] };
    const f = o.foot;
    P["foot" + n] = { pivot: [x, an, z], parent: "shin" + n, prims: [gE([x, an, z], [f[0] * 0.8, 0.045, f[2] * 0.6]), gE([x, f[1], z + 0.04], f),
      gC([x - 0.04 * f[3], 0.02, z + 0.04 + f[2] * 0.75], [x - 0.045 * f[3], 0.012, z + 0.04 + f[2] + 0.02], 0.016 * f[3], 0.008, "nail"), gC([x, 0.022, z + 0.05 + f[2] * 0.75], [x, 0.012, z + 0.05 + f[2] + 0.025], 0.017 * f[3], 0.008, "nail"),
      gC([x + 0.04 * f[3], 0.02, z + 0.04 + f[2] * 0.75], [x + 0.045 * f[3], 0.012, z + 0.04 + f[2] + 0.02], 0.016 * f[3], 0.008, "nail")] };
  }
};
const GIANT_DESIGNS = {
  1: () => {   // HULK (owner: this design is perfect; v1 sculpt kept as is): hunched brute, club arm, hazmat shorts

  const k = 0.85, sp = 0, R = { hip: 0.37, L1: 0.17, L2: 0.15, ankle: 0.05, hipX: 0.145 };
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
    return { R, P, sacs: [["torso", [0.08, 0.76, -0.17], 0.052], ["torso", [-0.11, 0.7, -0.18], 0.045], ["torso", [0.15, 0.47, 0.13], 0.036], ["forearmR", [-0.42, 0.33, 0.06], 0.042], ["thighL", [0.21, 0.3, 0.06], 0.035], ["head", [0.055, 0.84, 0.17], 0.024], ["torso", [-0.28, 0.8, -0.02], 0.04]], skin: ["gSkin", "gSkin2", "gBlotch"], mouthY: 0.757, strip: [0.335], clothMinY: 0.285, q: 1 };
  },
  2: () => {   // BEHEMOTH: knuckle-walker; arms straight down from the shoulders to the knuckles (wrist 0.13)
    const R = { hip: 0.34, L1: 0.16, L2: 0.14, ankle: 0.04, hipX: 0.13, hipZ: -0.3, sh: [0.27, 0.66, 0.13], A1: 0.26, A2: 0.27, wrist: 0.13 }, P = {}, sx = R.sh[0], sz = R.sh[2];
    P.pelvis = { pivot: [0, R.hip, R.hipZ], parent: null, prims: [gE([0, 0.37, -0.32], [0.17, 0.11, 0.13]), gE([0.13, R.hip, -0.3], [0.1, 0.09, 0.1]), gE([-0.13, R.hip, -0.3], [0.1, 0.09, 0.1])] };
    P.torso = { pivot: [0, 0.4, -0.26], parent: "pelvis", prims: [gE([0, 0.47, -0.2], [0.19, 0.14, 0.16]), gE([0, 0.58, -0.02], [0.25, 0.17, 0.2]), gE([0, 0.6, 0.13], [0.25, 0.14, 0.15]),
      gE([0, 0.72, 0.03], [0.21, 0.13, 0.18]), gE([sx, 0.66, sz], [0.12, 0.12, 0.12]), gE([-sx, 0.66, sz], [0.125, 0.12, 0.12]), gE([0, 0.6, 0.25], [0.12, 0.09, 0.1]),
      gE([0, 0.44, 0.02], [0.15, 0.08, 0.14], "raw"),
      ...[-0.22, -0.12, -0.02, 0.08, 0.17].map((z, i) => gC([0, 0.79 - Math.abs(z - 0.03) * 0.5, z], [0, 0.87 - Math.abs(z - 0.03) * 0.55 + (i % 2) * 0.02, z - 0.05], 0.022, 0.004, "bone"))] };
    P.head = { pivot: [0, 0.59, 0.27], parent: "torso", prims: [gE([0, 0.575, 0.345], [0.08, 0.072, 0.08]), gE([0, 0.525, 0.375], [0.088, 0.045, 0.08]), gE([0, 0.605, 0.4], [0.082, 0.026, 0.036]),
      gC([0, 0.59, 0.27], [0, 0.58, 0.33], 0.075, 0.07),
      gC([0.055, 0.52, 0.43], [0.08, 0.6, 0.47], 0.02, 0.004, "bone"), gC([-0.055, 0.52, 0.43], [-0.08, 0.6, 0.47], 0.02, 0.004, "bone"),
      gE([0.035, 0.585, 0.423], [0.012, 0.01, 0.009], "eye"), gE([-0.035, 0.585, 0.423], [0.012, 0.01, 0.009], "eye"),
      gX([0, 0.535, 0.445], [0.062, 0.017, 0.04], "mouth"), gX([0.035, 0.587, 0.436], [0.016, 0.013, 0.012], "socket"), gX([-0.035, 0.587, 0.436], [0.016, 0.013, 0.012], "socket")] };
    for (const s of [1, -1]) {
      const n = s > 0 ? "L" : "R", x = s * sx, ey = R.sh[1] - R.A1, wy = R.wrist;
      P["upperArm" + n] = { pivot: [x, R.sh[1], sz], parent: "torso", prims: [gE([x, R.sh[1], sz], [0.11, 0.11, 0.11]), gC([x, R.sh[1], sz], [x, ey, sz], 0.105, 0.088)] };
      P["forearm" + n] = { pivot: [x, ey, sz], parent: "upperArm" + n, prims: [gE([x, ey, sz], [0.088, 0.088, 0.088]), gC([x, ey, sz], [x, wy + 0.03, sz], 0.1, 0.082),
        gE([x, 0.07, sz + 0.02], [0.09, 0.07, 0.1]), ...[-0.045, 0, 0.045].map(dx => gC([x + dx, 0.03, sz + 0.09], [x + dx * 1.1, 0.012, sz + 0.12], 0.018, 0.008, "nail")),
        gC([x + s * 0.07, 0.25, sz - 0.03], [x + s * 0.12, 0.29, sz - 0.08], 0.018, 0.003, "bone")] };
    }
    gLegs(P, R, { th: 0.095, sh: 0.072, foot: [0.07, 0.033, 0.09, 1.0] });
    const sacs = [["torso", [0.0, 0.83, -0.1], 0.05], ["torso", [0.09, 0.79, -0.02], 0.045], ["torso", [-0.09, 0.8, 0.07], 0.045], ["torso", [0.0, 0.7, -0.3], 0.04], ["torso", [0.14, 0.73, 0.12], 0.04],
      ["torso", [-0.14, 0.68, -0.15], 0.042], ["torso", [-0.23, 0.53, -0.04], 0.04], ["torso", [0.0, 0.41, -0.04], 0.055], ["forearmL", [0.34, 0.3, 0.12], 0.035], ["forearmR", [-0.35, 0.34, 0.11], 0.035],
      ["thighL", [0.2, 0.27, -0.33], 0.03], ["head", [-0.06, 0.63, 0.32], 0.026]];
    return { R, P, sacs, skin: ["gSkinB", "gSkinB2", "gBlotchB"], mouthY: 0.535, q: 2, qHead: 3 };
  },
  3: () => {   // COLOSSUS: bloated walking reactor
    const R = { hip: 0.33, L1: 0.15, L2: 0.14, ankle: 0.04, hipX: 0.17 }, P = {};
    P.pelvis = { pivot: [0, R.hip, 0], parent: null, prims: [gE([0, 0.35, -0.01], [0.21, 0.1, 0.15]), gE([0.17, R.hip, 0], [0.12, 0.1, 0.12]), gE([-0.17, R.hip, 0], [0.12, 0.1, 0.12])] };
    P.torso = { pivot: [0, 0.38, 0], parent: "pelvis", prims: [gE([0, 0.45, 0.07], [0.25, 0.165, 0.22]), gE([0, 0.61, 0.03], [0.27, 0.15, 0.19]), gE([0.01, 0.72, -0.07], [0.25, 0.12, 0.16]),
      gE([0.28, 0.69, -0.01], [0.1, 0.1, 0.1]), gE([-0.29, 0.7, 0], [0.12, 0.115, 0.115]), gE([0, 0.37, 0.12], [0.18, 0.08, 0.14], "raw"),
      gX([0, 0.6, 0.2], [0.115, 0.125, 0.11], "cavity"),
      gE([0, 0.6, 0.13], [0.1, 0.11, 0.085], "core"), ...[0.52, 0.565, 0.61, 0.655, 0.695].map((y, i) => gC([-0.115 + 0.01 * i, y, 0.175], [0.115 - 0.01 * i, y + 0.012, 0.18], 0.011, 0.011, "rib")),
      gC([0, 0.5, 0.17], [0, 0.7, 0.19], 0.014, 0.014, "rib"),
      ...[-0.2, -0.09, 0.02].map((z, i) => gC([0.02 * i, 0.8 - i * 0.02, z - 0.05], [0.03 * i, 0.9 - i * 0.03, z - 0.12], 0.028, 0.004, "bone")), gC([-0.3, 0.79, 0], [-0.36, 0.87, -0.05], 0.022, 0.003, "bone")] };
    P.head = { pivot: [0, 0.73, 0.07], parent: "torso", prims: [gE([0, 0.79, 0.11], [0.075, 0.07, 0.07]), gE([0, 0.745, 0.14], [0.075, 0.038, 0.062]), gC([0, 0.73, 0.07], [0, 0.77, 0.11], 0.07, 0.06),
      gE([0.03, 0.8, 0.172], [0.011, 0.01, 0.009], "eye"), gE([-0.03, 0.8, 0.172], [0.011, 0.01, 0.009], "eye"), gE([0, 0.826, 0.16], [0.011, 0.01, 0.009], "eye"),
      gX([0, 0.752, 0.18], [0.05, 0.017, 0.035], "mouth"), gX([0.03, 0.8, 0.183], [0.015, 0.013, 0.012], "socket"), gX([-0.03, 0.8, 0.183], [0.015, 0.013, 0.012], "socket"), gX([0, 0.826, 0.171], [0.015, 0.013, 0.012], "socket")] };
    P.upperArmR = { pivot: [-0.29, 0.7, 0], parent: "torso", prims: [gE([-0.29, 0.7, 0], [0.105, 0.105, 0.105]), gC([-0.29, 0.7, 0], [-0.34, 0.47, 0.04], 0.1, 0.085)] };
    P.forearmR = { pivot: [-0.34, 0.47, 0.04], parent: "upperArmR", prims: [gE([-0.34, 0.47, 0.04], [0.085, 0.085, 0.085]), gC([-0.34, 0.47, 0.04], [-0.36, 0.26, 0.07], 0.085, 0.07),
      gE([-0.365, 0.2, 0.08], [0.07, 0.07, 0.072]), ...[-0.035, 0, 0.035].map(dx => gC([-0.365 + dx, 0.15, 0.12], [-0.365 + dx * 1.2, 0.11, 0.15], 0.017, 0.006, "nail"))] };
    P.upperArmL = { pivot: [0.28, 0.7, 0], parent: "torso", prims: [gE([0.28, 0.7, 0], [0.07, 0.07, 0.07]), gC([0.28, 0.7, 0], [0.31, 0.55, 0.08], 0.058, 0.042)] };   // withered
    P.forearmL = { pivot: [0.31, 0.55, 0.08], parent: "upperArmL", prims: [gC([0.31, 0.55, 0.08], [0.3, 0.42, 0.16], 0.04, 0.03), gE([0.3, 0.4, 0.17], [0.035, 0.035, 0.035]),
      gC([0.29, 0.38, 0.19], [0.28, 0.35, 0.21], 0.009, 0.004, "nail"), gC([0.31, 0.38, 0.19], [0.32, 0.35, 0.21], 0.009, 0.004, "nail")] };
    P.upperArmX = { pivot: [0.22, 0.55, 0.1], parent: "torso", prims: [gE([0.22, 0.55, 0.1], [0.05, 0.05, 0.05], "raw"), gC([0.22, 0.55, 0.1], [0.33, 0.46, 0.17], 0.045, 0.037)] };   // the extra arm
    P.forearmX = { pivot: [0.33, 0.46, 0.17], parent: "upperArmX", prims: [gC([0.33, 0.46, 0.17], [0.36, 0.34, 0.23], 0.035, 0.026), gE([0.365, 0.32, 0.24], [0.03, 0.032, 0.03]),
      gC([0.36, 0.3, 0.26], [0.36, 0.27, 0.28], 0.008, 0.004, "nail"), gC([0.375, 0.3, 0.25], [0.39, 0.27, 0.27], 0.008, 0.004, "nail")] };
    gLegs(P, R, { th: 0.11, sh: 0.095, foot: [0.1, 0.035, 0.11, 1.25] });
    const sacs = [["torso", [0.08, 0.79, -0.17], 0.052], ["torso", [-0.11, 0.73, -0.19], 0.048], ["torso", [0.18, 0.66, -0.15], 0.042], ["torso", [-0.2, 0.6, -0.12], 0.04], ["torso", [0.0, 0.62, -0.22], 0.045],
      ["torso", [-0.04, 0.82, -0.05], 0.04], ["torso", [0.24, 0.47, 0.06], 0.04], ["torso", [-0.22, 0.42, 0.12], 0.038], ["torso", [0.12, 0.33, 0.2], 0.034], ["torso", [-0.3, 0.8, -0.03], 0.04],
      ["torso", [0.3, 0.77, -0.04], 0.034], ["head", [0.06, 0.84, 0.08], 0.03], ["head", [-0.07, 0.81, 0.07], 0.026], ["upperArmR", [-0.37, 0.6, -0.03], 0.036], ["forearmR", [-0.41, 0.33, 0.05], 0.04],
      ["thighL", [0.27, 0.27, 0.03], 0.035], ["thighR", [-0.27, 0.24, -0.05], 0.032], ["shinL", [0.2, 0.12, -0.08], 0.028], ["pelvis", [0.12, 0.36, -0.15], 0.034]];
    return { R, P, sacs, skin: ["gSkinC", "gSkinC2", "gBlotchC"], mouthY: 0.752, q: 3, qHead: 4 };
  },
};
function buildGiant(T) {
  const S = T.h / GIANT_D, cellD = V_M / S;   // design units per voxel
  const D = GIANT_DESIGNS[T.tier](), P = D.P, sacs = [], R = D.R;
  const S2 = S; void S2;
  const POST = { eye: 1, core: 1, rib: 1 };   // added after the carves (they sit inside sockets / the chest cavity)
  const bodyD = (part, p) => { let d = 1e9; for (const q of part.prims) if (q.t !== "x") d = smin(d, primD(q, p), 0.022); return d; };
  for (const [pn, c0, r] of D.sacs) {
    const part = P[pn], p = c0.slice(), e = 0.002;
    for (let it = 0; it < 12; it++) {   // walk onto the surface along the gradient
      const d = bodyD(part, p), g = [bodyD(part, [p[0] + e, p[1], p[2]]) - bodyD(part, [p[0] - e, p[1], p[2]]), bodyD(part, [p[0], p[1] + e, p[2]]) - bodyD(part, [p[0], p[1] - e, p[2]]), bodyD(part, [p[0], p[1], p[2] + e]) - bodyD(part, [p[0], p[1], p[2] - e])];
      const gl = gv.len(g) || 1; for (let i = 0; i < 3; i++) p[i] -= d * g[i] / gl;
      if (it === 11) { const n = g.map(v => v / gl), rr = r * 1.35; for (let i = 0; i < 3; i++) p[i] += n[i] * rr * 0.55; sacs.push({ part: pn, c: p, r: rr, n }); }
    }
  }
  const parts = [], drips = [];
  for (const [name, part] of Object.entries(P)) {
    const mySacs = [];   // sacs are separate parts (they burst); the host only gets the inflamed bed + veins
    let bb = [1e9, -1e9, 1e9, -1e9, 1e9, -1e9];
    for (const q of part.prims) { if (q.t === "x") continue; const b = primBox(q); for (let i = 0; i < 6; i++) bb[i] = i % 2 ? Math.max(bb[i], b[i]) : Math.min(bb[i], b[i]); }
    for (const s of mySacs) { bb[0] = Math.min(bb[0], s.c[0] - s.r * 1.2); bb[1] = Math.max(bb[1], s.c[0] + s.r * 1.2); bb[2] = Math.min(bb[2], s.c[1] - s.r * 1.4); bb[3] = Math.max(bb[3], s.c[1] + s.r * 1.2); bb[4] = Math.min(bb[4], s.c[2] - s.r * 1.2); bb[5] = Math.max(bb[5], s.c[2] + s.r * 1.2); }
    const pad = 0.02; bb = bb.map((v, i) => v + (i % 2 ? pad : -pad));
    const pc = part.pivot.map(v => v / cellD);   // pivot in cells (model space)
    const set = makeSet(1), shell = 1.7 * cellD, Q = (name === "head" ? D.qHead : D.q) || 1, mcache = new Map();
    const macroD = (mi, mj, mk, A, X, SC) => { const key = mi + "," + mj + "," + mk; let v = mcache.get(key);
      if (v === undefined) { v = field([(mi + 0.5) * Q * cellD, (mj + 0.5) * Q * cellD, (mk + 0.5) * Q * cellD], A, [], X, SC)[0]; mcache.set(key, v); } return v; };
    const i0 = Math.floor(bb[0] / cellD - pc[0]), i1 = Math.ceil(bb[1] / cellD - pc[0]), j0 = Math.floor(bb[2] / cellD - pc[1]), j1 = Math.ceil(bb[3] / cellD - pc[1]), k0 = Math.floor(bb[4] / cellD - pc[2]), k1 = Math.ceil(bb[5] / cellD - pc[2]);
    const adds = part.prims.filter(q => q.t !== "x" && !POST[q.tag]), eyes = part.prims.filter(q => POST[q.tag]), subs = part.prims.filter(q => q.t === "x");
    const field = (p, A, E, X, SC) => {   // -> [dd, d (flesh), ds (sac), carve, best, bd, sac, ctag]
      let d = 1e9, best = null, bd = 1e9;
      for (const q of A) { const dq = primD(q, p); if (dq < bd) { bd = dq; best = q; } d = smin(d, dq, q.tag === "bone" || q.tag === "nail" ? 0.006 : 0.022); }
      d += (gN(p, 10) - 0.5) * 0.011;   // lumpy flesh
      let ds = 1e9, sac = null;
      for (const s of SC) { const dq = sdEll(p, [s.c[0], s.c[1] - s.r * 0.12, s.c[2]], [s.r, s.r * 1.14, s.r]) + (gN(p, 90, 3) - 0.5) * 0.004; if (dq < ds) { ds = dq; sac = s; } }
      let dd = Math.min(smin(d, ds, 0.012), ds), carve = 1e9, ctag = null;
      for (const q of X) { const dq = primD(q, p); if (dq < carve) { carve = dq; ctag = q.tag; } }
      if (-carve > dd) dd = -carve;
      for (const q of E) { const dq = primD(q, p); if (dq < dd || (q.tag === "rib" && dq < 0)) { dd = Math.min(dd, dq); best = q; bd = dq; d = dq; } }   // eyes / ribs / core sit in the carved sockets / cavity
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
      if (f0 > half + Q * cellD || f0 < -(half + shell + Q * cellD)) continue;
      for (let i = bi; i < bi + BK && i <= i1; i++) for (let j = bj; j < bj + BK && j <= j1; j++) for (let kk = bk; kk < bk + BK && kk <= k1; kk++) {
      const p = [(pc[0] + i + 0.5) * cellD, (pc[1] + j + 0.5) * cellD, (pc[2] + kk + 0.5) * cellD];
      const [dd0, d, ds, carve, best, bd, sac, ctag] = field(p, A, Ey, Xs, SC);
      if (Q > 1) {   // blocky like the Hulk: the shape lives on a macro lattice (Q cells), one fine voxel thick on its boundary;
        // colours stay per fine voxel; eyes / ribs / core stay fine
        let eyeIn = false; for (const q of Ey) { const e = primD(q, p); if (e <= 0 && e > -shell) eyeIn = true; }
        const mi = Math.floor((pc[0] + i) / Q), mj = Math.floor((pc[1] + j) / Q), mk = Math.floor((pc[2] + kk) / Q);
        if (macroD(mi, mj, mk, A, Xs, SC) > 0) { if (!eyeIn) continue; }
        else if (!eyeIn) {
          let edge = false;
          for (const [di, dj, dk] of [[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]]) {
            const ni = Math.floor((pc[0] + i + di) / Q), nj = Math.floor((pc[1] + j + dj) / Q), nk = Math.floor((pc[2] + kk + dk) / Q);
            if ((ni !== mi || nj !== mj || nk !== mk) && macroD(ni, nj, nk, all.A.map(x => x[0]), all.X.map(x => x[0]), all.S.map(x => x[0])) > 0) { edge = true; break; }
          }
          if (!edge) continue;
        }
      } else if (dd0 > 0 || dd0 < -shell) continue;
      const dd = dd0;
      let m;
      if (ds <= d + 0.003 && sac) {
        const n = gN(p, 60, 11), vn = Math.abs(gN(p, 16, 5) - 0.5), up = (p[1] - sac.c[1]) / sac.r;
        m = vn < 0.035 ? "gSacVein" : n > 0.8 ? "gSacHot" : up > 0.55 && n < 0.45 ? "gSacSkin" : "gSacGlow";   // membrane veins, thicker skin on top
        if (p[1] < sac.c[1] - sac.r * 0.9 && n > 0.4) m = "gSacHot";   // the drip lip
      } else if (best && best.tag === "eye") m = "gEye";
      else if (best && best.tag === "core") { const n = gN(p, 50, 4); m = Math.abs(gN(p, 14, 8) - 0.5) < 0.04 ? "gSacVein" : n > 0.62 ? "gCore" : "gSacGlow"; }
      else if (best && best.tag === "rib") m = gN(p, 70) > 0.2 ? "gBone" : "gInflamed";
      else if (carve < 0.006 && ctag === "cavity") m = gN(p, 40) > 0.5 ? "gRawDark" : "gRaw";
      else if (carve < 0.006 && -carve <= dd + 0.006) {
        m = ctag === "mouth" ? (Math.abs(p[1] - D.mouthY) > 0.009 && gN(p, 160) > 0.45 ? "gTeeth" : "gMouth") : "gMouth";
      } else if (best && best.tag === "bone") m = bd < -0.004 || gN(p, 80) > 0.25 ? "gBone" : "gInflamed";
      else if (best && best.tag === "nail") m = "gNail";
      else if (best && best.tag === "mask") m = "gMask";
      else if (best && best.tag === "mask2") m = "gMask2";
      else {
        let sd = 1e9; for (const s of sacs) sd = Math.min(sd, gv.len(gv.sub(p, s.c)) - s.r * 1.15);   // all sacs (veins cross parts)
        const n1 = gN(p, 9, 1), n2 = gN(p, 30, 2), vein = Math.abs(gN(p, 34, 9) - 0.5);
        if (sd < -0.004) m = gN(p, 50, 6) > 0.5 ? "gRawDark" : "gSacSkin";   // the sac's bed (seen after it bursts)
        else if (sd < 0.01) m = "gInflamed";
        else if (sd < 0.085 && vein < 0.028 + 0.02 * (1 - sd / 0.085)) m = "gVein";
        else if (best && best.tag === "raw") m = n2 > 0.55 ? "gRawDark" : "gRaw";
        else if (best && best.tag === "cloth" && p[1] > (D.clothMinY || 0) && gN(p, 22, 4) > 0.28) m = D.strip && D.strip.some(y => Math.abs(p[1] - y) < 0.009) ? "gHazStrip" : n2 > 0.62 ? "gHazDirty" : "gHaz";
        else if (n1 > 0.72 && n2 > 0.3) m = n2 > 0.75 ? "gRaw" : D.skin[2];
        else if (n2 > 0.84) m = "gBurn";
        else if (p[1] < 0.06 && name.startsWith("foot")) m = "gShade";
        else m = n2 > 0.5 ? D.skin[1] : D.skin[0];
      }
      set.set(i + 0.5, j + 0.5, kk + 0.5, m);
      }
    }
    parts.push({ name, set, unitM: V_M, pivot: pc, parent: part.parent, weaponSpace: true, rigid: true });
    for (const s of []) drips.push({ part: name, r: s.r * S, at: [s.c[0] * S - part.pivot[0] * S, (s.c[1] - s.r * 1.15) * S - part.pivot[1] * S, s.c[2] * S - part.pivot[2] * S] });   // metres, part-local
  }
  sacs.forEach((sc, k) => {   // each sac: its own part (pivot = its centre, parent = the host) so it can jiggle, swell and burst
    const host = P[sc.part], pc = sc.c.map(v => v / cellD), set = makeSet(1), rc = Math.ceil(sc.r * 1.3 / cellD) + 1;
    for (let i = -rc; i <= rc; i++) for (let j = -rc - 1; j <= rc; j++) for (let kk = -rc; kk <= rc; kk++) {
      const p = [(pc[0] + i + 0.5) * cellD, (pc[1] + j + 0.5) * cellD, (pc[2] + kk + 0.5) * cellD];
      const Qs = D.q || 1, pq = Qs > 1 ? [(Math.floor((pc[0] + i) / Qs) + 0.5) * Qs * cellD, (Math.floor((pc[1] + j) / Qs) + 0.5) * Qs * cellD, (Math.floor((pc[2] + kk) / Qs) + 0.5) * Qs * cellD] : p;
      const dd = sdEll(pq, [sc.c[0], sc.c[1] - sc.r * 0.12, sc.c[2]], [sc.r, sc.r * 1.14, sc.r]) + (gN(pq, 90, 3) - 0.5) * 0.004;
      if (dd > 0 || dd < -1.7 * cellD - (Qs - 1) * cellD) continue;
      const n = gN(p, 60, 11), vn = Math.abs(gN(p, 16, 5) - 0.5), up = (p[1] - sc.c[1]) / sc.r;
      let m = vn < 0.035 ? "gSacVein" : n > 0.8 ? "gSacHot" : up > 0.55 && n < 0.45 ? "gSacSkin" : "gSacGlow";
      if (p[1] < sc.c[1] - sc.r * 0.9 && n > 0.4) m = "gSacHot";
      set.set(i + 0.5, j + 0.5, kk + 0.5, m);
    }
    parts.push({ name: "sac" + k, set, unitM: V_M, pivot: pc, parent: sc.part, weaponSpace: true, rigid: true, sac: true });
    drips.push({ part: sc.part, sac: "sac" + k, r: sc.r * S, at: [sc.c[0] * S - host.pivot[0] * S, (sc.c[1] - sc.r * 1.15) * S - host.pivot[1] * S, sc.c[2] * S - host.pivot[2] * S] });
  });
  const rig = { S, hip: R.hip * S, L1: R.L1 * S, L2: R.L2 * S, ankle: R.ankle * S, hipX: R.hipX * S, hipZ: (R.hipZ || 0) * S,
    sh: R.sh ? R.sh.map(v => v * S) : null, A1: (R.A1 || 0) * S, A2: (R.A2 || 0) * S, wrist: (R.wrist || 0) * S,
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
    return { name: p.name, pivot: p.pivot, parent: p.parent, sac: !!p.sac, data: Buffer.from(a.buffer).toString("base64") };
  });
  return { tier: m.tier.tier, mats, parts, rig: m.rig, drips: m.drips, sacCount: m.sacCount };
}
function giantUnbake(T, B) {
  const parts = B.parts.map(p => {
    const bin = atob(p.data), u8 = new Uint8Array(bin.length); for (let i = 0; i < bin.length; i++) u8[i] = bin.charCodeAt(i);
    const a = new Int16Array(u8.buffer), set = makeSet(1);
    for (let i = 0; i < a.length; i += 4) set.set(a[i] + 0.5, a[i + 1] + 0.5, a[i + 2] + 0.5, B.mats[a[i + 3]]);
    return { name: p.name, set, unitM: V_M, pivot: p.pivot, parent: p.parent, weaponSpace: true, rigid: true, sac: p.sac };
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
