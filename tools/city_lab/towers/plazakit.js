// Plaza kit: fills the big paved pocket plazas of the city (Rasterizer.blockAreas 'pocket' / 'plaza' blocks; owner
// review r19: "giant area of nothing but empty plazas") with varied, seeded content in the voxel-miniature style and
// the zombie-apocalypse setting:
//   - themes per plaza: abandoned military checkpoint, emergency field hospital, street market, garden, civic
//     (stage, statue, flags) and sports (basketball court, playground); every plaza also gets tree groves on raised
//     grass beds so no plaza reads as one paved field;
//   - layout: the plaza's interior (>= 6 m in from the sidewalk, so placeProps' ring of street trees, benches and the
//     bollards stay clear) on a 0.5 m grid in a frame square to its main street; two 3.5 m lanes cross it and a
//     circle round the centre piece stays open, so units always have walkable lanes; modules (tents, beds, courts,
//     stalls ...) take the largest free rectangles, at least 1.5 m apart;
//   - big pieces are voxel models emitted into the kit mesh (like parkkit / cityparkkit: rigid copies, faces resting
//     on the ground skipped, each copy sunk a few millimetres in its own slot: no coplanar faces); light furniture
//     (benches, cafe tables, kiosks, bins, bike racks) is returned as street props (CityCore.placeProps pushes them),
//     so they stay knockable in the game.
// Determinism: a plaza is laid out only from a window that holds the whole block (same field grid everywhere), keyed
// and seeded by its first global field cell, cached on the net: every page / tile that sees it gets the same layout.
//   CityArch.lib.plazaKit({ PL, C, R, mb, hs, voxel }) -> stats        CityCore.plazaLayout(net, F, R, c) -> layout | null
(function () {
'use strict';
const A = self.CityArch, L = A.lib, CC = self.CityCore;
const NV = [[0, 1, 0], [1, 0, 0], [-1, 0, 0], [0, 0, 1], [0, 0, -1], [0, -1, 0]];
const VM = (w, h, d, ox, oz) => new (L.VoxModel())(w, h, d, ox, oz);
const G = 0.5;                                              // layout grid (m)
const PLAZA_M = new Set([12, 13]);
// palette ids (arch / prop / park palettes; no emissive or lit-lamp materials)
const M = {
  CONC: 70, CONC2: 109, WHITE: 64, PWHITE: 157, RED: 131, RED2: 95, ORANGE: 170, YEL: 132, STEEL: 130, POLE: 55, BLACK: 58,
  WOOD: 136, WOOD2: 100, BROWN: 121, OLIVE: 97, OLIVE_D: 103, OLIVE_G: 125, SAND: 129, SAND2: 123, KHAKI: 76, BLUE: 127,
  NAVY: 105, GREEN: 65, GRASS: 155, SOIL: 140, LEAF: 133, LEAF_D: 134, BRONZE: 143, GRAN: 142, LIME: 74, AWN_R: 96,
  AWN_G: 97, AWN_B: 98, CREAM: 81, TRIM_D: 85, DARK: 104, SALMON: 106
};
const hashS = (s) => { let h = 2166136261; for (let i = 0; i < s.length; ++i) { h ^= s.charCodeAt(i); h = Math.imul(h, 16777619); } return h >>> 0; };
const pick = (R, a) => a[Math.floor(R() * a.length) % a.length];
const CACHE = new Map();
const cached = (key, make) => { let v = CACHE.get(key); if (!v) { v = make(); CACHE.set(key, v); } return v; };

// ------------------------------------------------------------------------------------------------ models (12.5 cm)
// each returns { M, sc, fp: [u0, v0, u1, v1] m in model space }; front = +z
const MODELS = {
  sandbags(C, vr) {                 // 2 m of sandbag wall, 3 courses staggered + a cap course, 0.5 m deep, ~0.9 m high
    const R = C.mulberry32(hashS('sb' + vr)), Mo = VM(17, 8, 4, 8, 2);
    for (let row = 0; row < 4; ++row) {
      const off = row & 1 ? 2 : 0, y = row * 2, inset = row === 3 ? 1 : 0;
      for (let x = -8 + off - (off ? 4 : 0); x < 8; x += 4) {
        const a = Math.max(-8, x), b = Math.min(8, x + 4); if (b - a < 2) continue;
        Mo.box(a, y, -2 + inset, b, y + 2, 2 - inset, pick(R, [M.SAND, M.SAND2, M.KHAKI, M.SAND]));
      }
    }
    return { M: Mo, sc: 0.125, fp: [-1.0, -0.25, 1.0, 0.25] };
  },
  jersey(C, vr) {                   // 2 m concrete jersey barrier, 0.85 m
    const R = C.mulberry32(hashS('jb' + vr)), Mo = VM(16, 7, 5, 8, 2), c = pick(R, [M.CONC, M.CONC2, M.CONC]);
    Mo.box(-8, 0, -2, 8, 2, 3, c); Mo.box(-8, 2, -1, 8, 5, 2, c); Mo.box(-8, 5, -1, 8, 7, 2, c);
    if (R() < 0.5) { Mo.box(-6, 5, 2, -3, 6, 3, M.ORANGE); Mo.box(3, 5, 2, 6, 6, 3, M.ORANGE); }
    return { M: Mo, sc: 0.125, fp: [-1.0, -0.25, 1.0, 0.38] };
  },
  tent(C, vr) {                     // ridge tent 4.5 x 6 m, door at +z; vr: 0-2 army (olive), 3-5 medical (white, red crosses)
    const med = vr >= 3, R = C.mulberry32(hashS('tent' + vr)), Mo = VM(38, 24, 50, 19, 25);
    const can = med ? pick(R, [M.WHITE, M.PWHITE]) : pick(R, [M.OLIVE, M.OLIVE_G, M.OLIVE]), dk = med ? M.CONC2 : M.OLIVE_D;
    Mo.box(-18, 0, -24, 18, 10, 24, can);                                         // walls 1.25 m
    for (let i = 0; i < 12; ++i) { const x0 = -18 + Math.round(i * 1.5); Mo.box(x0, 10 + i, -24, -x0, 11 + i, 24, can); }
    Mo.box(-1, 22, -25, 1, 23, 25, dk);                                           // ridge
    Mo.box(-18, 0, -24, -17, 10, 24, dk); Mo.box(17, 0, -24, 18, 10, 24, dk);      // wall skirts darker
    Mo.box(-4, 0, 24, 4, 14, 25, M.DARK);                                         // open door (dark interior)
    Mo.box(-5, 0, 24, -4, 15, 25, dk); Mo.box(4, 0, 24, 5, 15, 25, dk);
    if (med) {                                                                     // red crosses: both roof slopes and the gable
      const paint = (cx, cz, s) => { for (let z = cz - 3 * s; z < cz + 3 * s; ++z) for (let x = cx - 3 * s; x < cx + 3 * s; ++x) {
        const ax = Math.abs(x - cx + 0.5), az = Math.abs(z - cz + 0.5); if (!(ax < s || az < s)) continue;
        for (let y = Mo.h - 1; y >= 0; --y) { const k = (y * Mo.d + z + Mo.oz) * Mo.w + x + Mo.ox; if (Mo.v[k]) { Mo.v[k] = M.RED + 1; break; } } } };
      paint(-9, 0, 2); paint(9, 0, 2);
      Mo.box(-2, 15, 24, 2, 17, 25, M.RED); Mo.box(-1, 14, 24, 1, 18, 25, M.RED);
      Mo.box(-2, 15, -25, 2, 17, -24, M.RED); Mo.box(-1, 14, -25, 1, 18, -24, M.RED);
    } else Mo.box(-6, 16, 24, 6, 17, 25, M.OLIVE_D);
    return { M: Mo, sc: 0.125, fp: [-2.4, -3.1, 2.4, 3.2] };
  },
  canopy(C, vr) {                   // 3 x 3 m pop-up market canopy, striped valance, trestle table with produce crates
    const R = C.mulberry32(hashS('canopy' + vr)), Mo = VM(24, 20, 24, 12, 12);
    const a = [M.AWN_R, M.AWN_G, M.AWN_B, M.YEL, M.ORANGE, M.WHITE][vr % 6], b = a === M.WHITE ? M.AWN_B : M.WHITE;
    for (const [x, z] of [[-12, -12], [11, -12], [-12, 11], [11, 11]]) Mo.box(x, 0, z, x + 1, 18, z + 1, M.STEEL);
    Mo.box(-12, 18, -12, 12, 19, 12, a); Mo.box(-9, 19, -9, 9, 20, 9, a);
    for (let x = -12; x < 12; x += 2) { Mo.box(x, 17, -12, x + 1, 18, -11, b); Mo.box(x, 17, 11, x + 1, 18, 12, b); }
    Mo.box(-8, 5, -3, 8, 6, 3, M.WOOD); for (const x of [-7, 6]) Mo.box(x, 0, -2, x + 1, 5, 2, M.STEEL);
    for (let x = -7; x < 7; x += 3) { Mo.box(x, 6, -2, x + 3, 7, 2, M.WOOD2); Mo.box(x, 7, -2, x + 2, 8, 1, pick(R, [M.RED, M.YEL, M.ORANGE, M.GREEN, M.LEAF])); }
    if (R() < 0.6) { Mo.box(-10, 0, 6, -6, 3, 10, M.WOOD2); Mo.box(5, 0, -10, 9, 3, -6, M.WOOD2); }
    return { M: Mo, sc: 0.125, fp: [-1.55, -1.55, 1.55, 1.55] };
  },
  stall(C, vr) {                    // wooden market stall 2.5 x 1.5 m with a sloping striped awning; counter faces +z
    const R = C.mulberry32(hashS('stall' + vr)), Mo = VM(20, 20, 14, 10, 7), a = [M.AWN_R, M.AWN_G, M.AWN_B, M.ORANGE][vr % 4];
    Mo.box(-10, 0, -6, 10, 8, 6, M.WOOD); Mo.box(-10, 8, -6, 10, 9, 7, M.WOOD2);
    for (const x of [-10, 9]) { Mo.box(x, 9, -6, x + 1, 19, -5, M.WOOD2); Mo.box(x, 9, 5, x + 1, 16, 6, M.WOOD2); }
    for (let i = 0; i < 7; ++i) for (let x = -10; x < 10; x += 2) Mo.box(x, 19 - i, -6 + i * 2, x + 2, 20 - i, -4 + i * 2, ((x + 10) >> 1) & 1 ? M.WHITE : a);
    for (let x = -8; x < 8; x += 4) Mo.box(x, 9, -2, x + 3, 10, 4, pick(R, [M.RED, M.YEL, M.ORANGE, M.LEAF, M.CREAM]));
    return { M: Mo, sc: 0.125, fp: [-1.3, -0.8, 1.3, 1.0] };
  },
  crates(C, vr) {                   // stacked supply crates (military olive or wood)
    const R = C.mulberry32(hashS('crates' + vr)), Mo = VM(14, 12, 14, 7, 7), cols = vr & 1 ? [M.OLIVE_D, M.OLIVE, M.OLIVE_G] : [M.WOOD, M.WOOD2, M.BROWN];
    Mo.box(-7, 0, -7, -1, 4, -1, pick(R, cols)); Mo.box(0, 0, -7, 7, 5, -1, pick(R, cols)); Mo.box(-7, 0, 0, 0, 4, 7, pick(R, cols));
    if (R() < 0.7) Mo.box(1, 0, 1, 6, 3, 6, pick(R, cols));
    Mo.box(-6, 4, -6, -1, 8, -1, pick(R, cols)); if (R() < 0.6) Mo.box(-5, 8, -5, -2, 11, -2, pick(R, cols));
    for (const [x, z] of [[-4, -7], [3, -7], [-7, 3]]) Mo.box(x, 1, z, x + 1, 3, z + 1, M.BLACK);
    return { M: Mo, sc: 0.125, fp: [-0.9, -0.9, 0.9, 0.9] };
  },
  drums(C, vr) {                    // a cluster of oil drums
    const R = C.mulberry32(hashS('drums' + vr)), Mo = VM(14, 8, 14, 7, 7);
    for (const [x, z] of [[-5, -5], [0, -5], [-5, 0], [1, 1]]) {
      if (R() < 0.2) continue;
      const c = pick(R, [M.BLUE, M.RED2, M.OLIVE_D, M.OLIVE, M.YEL]);
      Mo.box(x, 0, x === 1 ? z : z, x + 4, 7, z + 4, c); Mo.box(x + 1, 0, z - 0, x + 3, 7, z + 4, c); Mo.box(x, 2, z, x + 4, 3, z + 4, M.BLACK);
    }
    return { M: Mo, sc: 0.125, fp: [-0.75, -0.75, 0.75, 0.75] };
  },
  cot(C, vr) {                      // field cot 2 x 0.75 m with a blanket
    const Mo = VM(6, 4, 16, 3, 8), b = [M.WHITE, M.OLIVE, M.AWN_B][vr % 3];
    for (const [x, z] of [[-3, -8], [2, -8], [-3, 7], [2, 7]]) Mo.box(x, 0, z, x + 1, 3, z + 1, M.STEEL);
    Mo.box(-3, 3, -8, 3, 4, 8, M.OLIVE_G); Mo.box(-3, 3, -2, 3, 4, 8, b); Mo.box(-2, 3, -7, 2, 4, -5, M.WHITE);
    return { M: Mo, sc: 0.125, fp: [-0.4, -1.05, 0.4, 1.05] };
  },
  generator(C, vr) {                // trailer generator 2 x 1.2 m
    const Mo = VM(16, 11, 10, 8, 5), c = vr & 1 ? M.OLIVE : M.YEL;
    Mo.box(-8, 2, -4, 6, 9, 4, c); Mo.box(-7, 9, -3, 5, 10, 3, c); Mo.box(3, 9, -1, 4, 11, 0, M.BLACK);
    for (const z of [-5, 4]) Mo.box(-4, 0, z, -1, 3, z + 1, M.BLACK);
    Mo.box(6, 2, -1, 8, 3, 1, M.STEEL); Mo.box(-8, 4, 4, 2, 7, 5, M.DARK);
    return { M: Mo, sc: 0.125, fp: [-1.05, -0.7, 1.05, 0.7] };
  },
  barricade(C, vr) {                // police sawhorse barricade 2 m, striped boards
    const Mo = VM(16, 9, 5, 8, 2), s = vr & 1 ? M.ORANGE : M.RED;
    for (const x of [-7, 6]) { Mo.box(x, 0, -2, x + 1, 1, 3, M.STEEL); Mo.box(x, 1, 0, x + 1, 8, 1, M.STEEL); }
    for (const y of [5, 7]) for (let x = -8; x < 8; x += 2) Mo.box(x, y, 1, x + 2, y + 1, 2, ((x + 8) >> 1) & 1 ? M.WHITE : s);
    return { M: Mo, sc: 0.125, fp: [-1.0, -0.25, 1.0, 0.38] };
  },
  cones(C, vr) {                    // three traffic cones
    const Mo = VM(14, 6, 6, 7, 3);
    for (const x of [-6, -1, 4]) { Mo.box(x, 0, -2, x + 3, 1, 1, M.ORANGE); Mo.box(x + 1, 1, -1, x + 2, 5, 0, M.ORANGE); Mo.box(x + 1, 3, -1, x + 2, 4, 0, M.WHITE); }
    return { M: Mo, sc: 0.125, fp: [-0.8, -0.3, 0.8, 0.2] };
  },
  stage(C, vr) {                    // 8 x 5 m event stage, deck at 1 m, truss frame 4.5 m, speaker stacks, backdrop; faces +z
    const R = C.mulberry32(hashS('stage' + vr)), Mo = VM(66, 38, 42, 33, 21), bd = pick(R, [M.AWN_R, M.AWN_B, M.NAVY, M.AWN_G]);
    Mo.box(-32, 0, -20, 32, 7, 20, M.BLACK); Mo.box(-32, 7, -20, 32, 8, 20, M.TRIM_D);
    for (let i = 0; i < 4; ++i) Mo.box(-28, 0, 20 + i - 0, -22, 7 - i * 2, 21 + i, M.TRIM_D);    // steps at the front left
    for (const x of [-32, 30]) for (const z of [-20, 18]) Mo.box(x, 8, z, x + 2, 36, z + 2, M.STEEL);
    Mo.box(-32, 34, -20, 32, 36, -18, M.STEEL); Mo.box(-32, 34, 18, 32, 36, 20, M.STEEL);
    Mo.box(-32, 34, -18, -30, 36, 18, M.STEEL); Mo.box(30, 34, -18, 32, 36, 18, M.STEEL);
    Mo.box(-30, 8, -19, 30, 32, -18, bd); Mo.box(-20, 22, -18, 20, 26, -17, M.WHITE);           // backdrop with a banner
    for (const x of [-30, 25]) { Mo.box(x, 8, 12, x + 5, 20, 17, M.BLACK); Mo.box(x + 1, 13, 17, x + 4, 16, 18, M.TRIM_D); }
    for (let x = -26; x <= 22; x += 8) Mo.box(x, 32, 16, x + 2, 34, 18, M.BLACK);             // lights on the front truss
    Mo.box(-2, 8, 6, -1, 19, 7, M.BLACK); Mo.box(-3, 18, 6, 0, 19, 8, M.BLACK);              // abandoned mic stand
    return { M: Mo, sc: 0.125, fp: [-4.1, -2.6, 4.1, 2.75] };
  },
  statue(C, vr) {                   // bronze figure on a granite plinth, ~4 m
    const R = C.mulberry32(hashS('statue' + vr)), Mo = VM(14, 32, 14, 7, 7), st = pick(R, [M.GRAN, M.LIME, M.CONC]);
    Mo.box(-7, 0, -7, 7, 2, 7, st); Mo.box(-5, 2, -5, 5, 12, 5, st); Mo.box(-6, 12, -6, 6, 13, 6, st);
    Mo.box(-2, 3, 5, 2, 5, 6, M.BRONZE);                                                    // plaque
    const b = M.BRONZE;
    Mo.box(-3, 13, -2, 3, 14, 2, b);                                                        // base slab of the figure
    Mo.box(-2, 14, -1, 0, 20, 1, b); Mo.box(1, 14, -1, 3, 20, 1, b);                         // legs
    Mo.box(-2, 20, -1, 3, 26, 1, b); Mo.box(-1, 26, -1, 2, 29, 1, b);                        // torso, head
    Mo.box(-3, 21, -1, -2, 25, 0, b);                                                       // arm down
    if (vr & 1) { Mo.box(3, 24, -1, 4, 31, 0, b); Mo.box(3, 30, -1, 4, 32, 2, b); }          // arm raised with a torch
    else { Mo.box(3, 24, 0, 4, 25, 4, b); Mo.box(3, 21, 0, 4, 25, 1, b); }                   // arm pointing ahead
    return { M: Mo, sc: 0.125, fp: [-0.9, -0.9, 0.9, 0.9] };
  },
  // per-size pieces (model built for the size, cached by size)
  slab(C, vr, w, d) {               // 12.5 cm slab: vr 0 basketball court (painted), 1 mulch (playground)
    const Mo = VM(w, 1, d, w >> 1, d >> 1), x0 = -(w >> 1), z0 = -(d >> 1), x1 = x0 + w, z1 = z0 + d;
    if (vr === 1) { Mo.box(x0, 0, z0, x1, 1, z1, M.SOIL); return { M: Mo, sc: 0.125, fp: [x0 * 0.125, z0 * 0.125, x1 * 0.125, z1 * 0.125], top: 0.125 }; }
    Mo.box(x0, 0, z0, x1, 1, z1, M.GREEN); Mo.box(x0 + 3, 0, z0 + 3, x1 - 3, 1, z1 - 3, M.BLUE);
    const L1 = (a, b, c, e) => Mo.box(a, 0, b, c, 1, e, M.WHITE);
    L1(x0 + 3, z0 + 3, x1 - 3, z0 + 4); L1(x0 + 3, z1 - 4, x1 - 3, z1 - 3); L1(x0 + 3, z0 + 3, x0 + 4, z1 - 3); L1(x1 - 4, z0 + 3, x1 - 3, z1 - 3);
    L1(-1, z0 + 3, 0, z1 - 3);                                                              // centre line (court long along x)
    for (let a = 0; a < 32; ++a) { const t = a * Math.PI / 16, x = Math.round(Math.cos(t) * 12) - (Math.cos(t) < 0 ? 1 : 0), z = Math.round(Math.sin(t) * 12) - (Math.sin(t) < 0 ? 1 : 0); L1(x, z, x + 1, z + 1); }
    for (const s of [-1, 1]) {                                                              // keys
      const xe = s < 0 ? x0 + 3 : x1 - 3, xk = xe - s * 46, a = Math.min(xe, xk), b = Math.max(xe, xk);
      L1(a, -8, b, -7); L1(a, 7, b, 8); L1(s < 0 ? b - 1 : a, -8, s < 0 ? b : a + 1, 8);
    }
    return { M: Mo, sc: 0.125, fp: [x0 * 0.125, z0 * 0.125, x1 * 0.125, z1 * 0.125], top: 0.125 };
  }
};
function model(C, name, vr, w, d) {
  return cached(name + ':' + (vr || 0) + ':' + (w || 0) + ':' + (d || 0), () => {
    let it;
    if (MODELS[name]) it = MODELS[name](C, vr || 0, w, d);
    else { const P = L.parkParts; it = P.itemModel(C, name, vr || 0); return it; }       // park kit items (fountain, planter ...)
    it.mesh = C.meshVoxels3D(it.M); it.M = null; return it;
  });
}
// raised grass bed with a concrete curb, w x d cells of 12.5 cm (VoxModel stores m + 1: material -1 clears)
MODELS.bed = (C, vr, w, d) => {
  const Mo = VM(w, 3, d, w >> 1, d >> 1), x0 = -(w >> 1), z0 = -(d >> 1), x1 = x0 + w, z1 = z0 + d, rim = [M.CONC, M.GRAN, M.LIME][vr % 3];
  Mo.box(x0, 0, z0, x1, 3, z1, rim); Mo.box(x0 + 1, 2, z0 + 1, x1 - 1, 3, z1 - 1, -1);
  Mo.box(x0 + 1, 0, z0 + 1, x1 - 1, 1, z1 - 1, M.SOIL); Mo.box(x0 + 1, 1, z0 + 1, x1 - 1, 2, z1 - 1, M.GRASS);
  return { M: Mo, sc: 0.125, fp: [x0 * 0.125, z0 * 0.125, x1 * 0.125, z1 * 0.125], top: 2 * 0.125 };
};

// street-prop footprints (CityCore PROP_TYPES at PV = 5 cm; prop yaw maps local +x to (cos, -sin))
const PROPFP = {};
function propFp(C, type) {
  if (!PROPFP[type]) { const m = C.PROP_TYPES[type](), p = C.PV; PROPFP[type] = [-m.ox * p, -m.oz * p, (m.w - m.ox) * p, (m.d - m.oz) * p]; }
  return PROPFP[type];
}

// ------------------------------------------------------------------------------------------------ layout
const THEMES = ['checkpoint', 'hospital', 'market', 'garden', 'civic', 'sports'];
function plazaLayout(net, F, R, c) {
  const C = CC;
  if (!net || net.kind !== 'city' || !R || !R.blockArea) return null;
  const kind = R.blockArea.get(c);
  if (kind !== 'pocket' && kind !== 'plaza') return null;
  // the block's cells; a block that reaches the window border is not complete here
  let n = 0, sx = 0, sz = 0, kx = -1, kz = -1;
  const cells = [];
  for (let iz = 0; iz < F.nz; ++iz) for (let ix = 0; ix < F.nx; ++ix) {
    if (F.comp[iz * F.nx + ix] !== c) continue;
    if (ix === 0 || iz === 0 || ix === F.nx - 1 || iz === F.nz - 1) return null;
    if (kx < 0) { kx = F.oix + ix; kz = F.oiz + iz; }
    const x = F.bX0 + (F.oix + ix) * F.cell, z = F.bZ0 + (F.oiz + iz) * F.cell;
    cells.push(x, z); n++; sx += x; sz += z;
  }
  if (n * F.cell * F.cell < 700) return null;
  const key = kx + ',' + kz;
  const memo = net._plazaLay || (net._plazaLay = new Map());
  if (memo.has(key)) return memo.get(key);
  const lay = buildLayout(net, F, R, c, cells, Math.round(sx / n / G) * G, Math.round(sz / n / G) * G, key, C);
  memo.set(key, lay);
  return lay;
}

function buildLayout(net, F, R, comp, cells, cx, cz, key, C) {
  const seed = (hashS('plaza' + key) ^ ((net.seed || 1) * 2654435761)) >>> 0, Rn = C.mulberry32(seed);
  const o = {}, cls = [0, 0];
  // frame: square to the street with the most frontage
  const front = new Map();
  for (let i = 0; i < cells.length; i += 2) {
    R.classify(cells[i], cells[i + 1], o, cls);
    if (o.car - o.sw < 2.5 && o.road >= 0) { const f = front.get(o.road) || [0, 0]; f[0]++; f[1] += o.s; front.set(o.road, f); }
  }
  let best = -1, bn = 0;
  for (const [r, f] of front) if (f[0] > bn || (f[0] === bn && r < best)) { best = r; bn = f[0]; }
  if (best < 0) return null;
  const road = net.roads[best], pt = C.pointAt(road, Math.max(0, Math.min(road.len, front.get(best)[1] / bn)));
  const tx = pt[2], tz = pt[3];
  const W = (u, v) => [cx + u * tx - v * tz, cz + u * tz + v * tx];
  // local grid over the block's rotated bounds
  let u0 = 1e9, u1 = -1e9, v0 = 1e9, v1 = -1e9;
  for (let i = 0; i < cells.length; i += 2) {
    const dx = cells[i] - cx, dz = cells[i + 1] - cz, u = dx * tx + dz * tz, v = -dx * tz + dz * tx;
    u0 = Math.min(u0, u); u1 = Math.max(u1, u); v0 = Math.min(v0, v); v1 = Math.max(v1, v);
  }
  u0 = Math.floor(u0 / G) * G - G; v0 = Math.floor(v0 / G) * G - G;
  const nu = Math.ceil((u1 - u0) / G) + 2, nv = Math.ceil((v1 - v0) / G) + 2;
  R.classify(cx, cz, o, cls);
  const h0 = cls[0];
  const g = new Uint8Array(nu * nv);                  // 0 unavailable, 1 free, 2 lane / open, 3 used, 10+ slab id
  let free = 0;
  for (let j = 0; j < nv; ++j) for (let i = 0; i < nu; ++i) {
    const [x, z] = W(u0 + (i + 0.5) * G, v0 + (j + 0.5) * G);
    if (F.blockAt(x, z) !== comp) continue;
    R.classify(x, z, o, cls);
    if (!PLAZA_M.has(cls[1]) || cls[0] !== h0 || o.car - o.sw < 6.0) continue;
    g[j * nu + i] = 1; free++;
  }
  const lay = { key, seed, road: best, theme: null, kit: [], props: [], y: (h0 - R.hs) * R.v };
  if (free * G * G < 120) return null;
  const theme = THEMES[Math.floor(Rn() * THEMES.length)];
  lay.theme = theme;
  const iu = (u) => Math.floor((u - u0) / G), jv = (v) => Math.floor((v - v0) / G);
  const cellU = (i) => u0 + (i + 0.5) * G, cellV = (j) => v0 + (j + 0.5) * G;
  const mark = (a0, b0, a1, b1, val, onlyFree) => {
    for (let j = Math.max(0, jv(b0)); j <= Math.min(nv - 1, jv(b1 - 1e-6)); ++j) for (let i = Math.max(0, iu(a0)); i <= Math.min(nu - 1, iu(a1 - 1e-6)); ++i) {
      const k = j * nu + i; if (!onlyFree || g[k] === 1) g[k] = val;
    }
  };
  const all = (a0, b0, a1, b1, ok) => {
    for (let j = jv(b0); j <= jv(b1 - 1e-6); ++j) for (let i = iu(a0); i <= iu(a1 - 1e-6); ++i) {
      if (i < 0 || j < 0 || i >= nu || j >= nv || !ok(g[j * nu + i])) return false;
    }
    return true;
  };
  // rotate a model footprint by a local quarter-turn yaw, AABB in the local frame
  const box = (fp, a, u, v) => {
    const c = Math.cos(a), s = Math.sin(a), xs = [], zs = [];
    for (const [mx, mz] of [[fp[0], fp[1]], [fp[2], fp[1]], [fp[0], fp[3]], [fp[2], fp[3]]]) { xs.push(u + mx * c - mz * s); zs.push(v + mx * s + mz * c); }
    return [Math.min(...xs), Math.min(...zs), Math.max(...xs), Math.max(...zs)];
  };
  // kit piece: name, vr, (u, v) local, a local yaw (quarter turns), on: slab id or 0, extra: { w, d } for sized pieces
  const add = (name, vr, u, v, a, on, ex) => {
    const it = model(C, name, vr, ex && ex.w, ex && ex.d), b = box(it.fp, a, u, v), mg = ex && ex.mg !== undefined ? ex.mg : 0.1;
    const okc = on ? (q) => q === on : (q) => q === 1 || (ex && ex.lane && q === 2);
    if (!all(b[0] - mg, b[1] - mg, b[2] + mg, b[3] + mg, okc)) return null;
    mark(b[0], b[1], b[2], b[3], ex && ex.slab ? ex.slab : 3);
    const [x, z] = W(u, v);
    const P = { name, vr, w: ex && ex.w, d: ex && ex.d, x, z, yaw: Math.atan2(tz, tx) + a, dy: (ex && ex.dy) || 0, r: Math.hypot(b[2] - b[0], b[3] - b[1]) / 2, tree: ex && ex.tree };
    lay.kit.push(P);
    return P;
  };
  const tree = (u, v, on, dy, cap) => {
    const P = L.parkParts, sp = pick(Rn, ['maple', 'oak', 'young', 'street', 'tulip', 'red']), vr = Math.floor(Rn() * 4), T = P.treeModel(C, sp, vr);
    const sc = Math.min(cap || 1, 2.6 / T.rc), trunk = 0.4;
    if (!all(u - trunk, v - trunk, u + trunk, v + trunk, (q) => q === on)) return false;
    mark(u - trunk, v - trunk, u + trunk, v + trunk, 3);
    const [x, z] = W(u, v);
    lay.kit.push({ tree: { sp, vr, sc }, x, z, yaw: Rn() * 6.283, dy, r: T.rc * sc });
    return true;
  };
  const prop = (type, u, v, a, on) => {                // street prop (instance); a: local yaw as for kit pieces (+z -> (-sin a, cos a))
    const b = box(propFp(C, type), a, u, v), okc = on === 'lane' ? (q) => q === 1 || q === 2 : on ? (q) => q === on : (q) => q === 1;
    if (!all(b[0] - 0.1, b[1] - 0.1, b[2] + 0.1, b[3] + 0.1, okc)) return false;
    mark(b[0], b[1], b[2], b[3], 3);
    const [x, z] = W(u, v);
    lay.props.push({ type, x, z, yaw: -(Math.atan2(tz, tx) + a) });
    return true;
  };
  const Q = Math.PI / 2;
  // ---- open lanes: a cross through the centre (3.5 m) and the centre piece's surround
  const LW = 1.75;
  for (let j = 0; j < nv; ++j) for (let i = 0; i < nu; ++i) {
    const k = j * nu + i; if (g[k] !== 1) continue;
    if (Math.abs(cellU(i)) < LW || Math.abs(cellV(j)) < LW) g[k] = 2;
  }
  const centre = { checkpoint: ['flag', 'none'], hospital: ['flag', 'none'], market: ['fountain', 'bigfountain'], garden: ['bigfountain', 'fountain', 'gazebo'],
    civic: ['statue', 'obelisk', 'bigfountain'], sports: ['fountain', 'statue'] }[theme];
  const cp = pick(Rn, centre), cpR = { flag: 0.5, none: 0, fountain: 2.0, bigfountain: 3.5, gazebo: 2.8, statue: 1.0, obelisk: 1.4 }[cp];
  const ring = cpR + 2.5;
  if (cp !== 'none' && all(-ring, -ring, ring, ring, (q) => q === 1 || q === 2)) {
    for (let j = 0; j < nv; ++j) for (let i = 0; i < nu; ++i) if (g[j * nu + i] === 1 && Math.hypot(cellU(i), cellV(j)) < ring + 0.5) g[j * nu + i] = 2;
    if (cp === 'flag') {
      for (const [du, dv] of [[-1.5, 0], [0, 0], [1.5, 0]]) add('flagpole', 0, du, dv, 0, 0, { lane: 1, mg: 0 });
    } else {
      add(cp, Math.floor(Rn() * 3), 0, 0, 0, 0, { lane: 1, mg: 0 });
      // benches round it on the diagonals (clear of the lanes)
      // (bench: sitter faces -z; back away from the centre)
      for (let q = 0; q < 4; ++q) { const t = Q / 2 + q * Q, rr = cpR + 1.3; if (Rn() < 0.85) prop('bench', Math.cos(t) * rr, Math.sin(t) * rr, t - Q, 'lane'); }
    }
  }
  // ---- modules in the largest free rectangles
  const largest = () => {                              // maximal rectangle of free (1) cells
    const hgt = new Int32Array(nu); let bestA = 0, bestR = null;
    for (let j = 0; j < nv; ++j) {
      for (let i = 0; i < nu; ++i) hgt[i] = g[j * nu + i] === 1 ? hgt[i] + 1 : 0;
      const st = [];
      for (let i = 0; i <= nu; ++i) {
        const hh = i < nu ? hgt[i] : 0; let s = i;
        while (st.length && st[st.length - 1][1] >= hh) {
          const [si, sh] = st.pop(), w = i - si;
          const ww = Math.min(w, 32), hc = Math.min(sh, 32), area = ww * hc;      // modules up to 16 x 16 m
          if (sh >= 6 && w >= 6 && area > bestA) { bestA = area; bestR = [si + ((w - ww) >> 1), j - sh + 1 + ((sh - hc) >> 1), ww, hc]; }
          s = si;
        }
        st.push([s, hh]);
      }
    }
    if (!bestR) return null;
    const [i0, j0, w, h] = bestR;
    return { a0: u0 + i0 * G, b0: v0 + j0 * G, a1: u0 + (i0 + w) * G, b1: v0 + (j0 + h) * G };
  };
  const lists = {
    checkpoint: ['bunker', 'armyTents', 'barriers', 'grove', 'depot', 'bunker'],
    hospital: ['medTents', 'medTents', 'wards', 'grove', 'depot', 'barriers'],
    market: ['market', 'stalls', 'cafe', 'grove', 'market', 'planters'],
    garden: ['grove', 'grove', 'planters', 'cafe', 'grove', 'play'],
    civic: ['stage', 'grove', 'planters', 'barriers', 'cafe', 'grove'],
    sports: ['court', 'play', 'grove', 'court', 'planters', 'grove']
  }[theme];
  let mi = 0, tries = 0;
  const used = [];
  while (tries++ < 14) {
    const r = largest(); if (!r) break;
    const W2 = r.a1 - r.a0, D2 = r.b1 - r.b0;
    // 1.5 m walk round every module: work in the inset rectangle
    const q = { a0: r.a0 + 0.75, b0: r.b0 + 0.75, a1: r.a1 - 0.75, b1: r.b1 - 0.75 };
    let mod = lists[mi % lists.length];
    const fitsBig = (w, d) => (q.a1 - q.a0 >= w && q.b1 - q.b0 >= d) || (q.a1 - q.a0 >= d && q.b1 - q.b0 >= w);
    if ((mod === 'stage' && !fitsBig(9, 6.5)) || (mod === 'court' && !fitsBig(11, 8.5)) || (mod === 'play' && !fitsBig(10.5, 8.5)) ||
        ((mod === 'armyTents' || mod === 'medTents') && !fitsBig(5.2, 6.6))) mod = W2 * D2 > 30 ? 'grove' : 'small';
    if (W2 * D2 < 20) mod = 'small';
    // reserve the module rectangle with its walk; the fill uses the inner cells (state 1 inside q)
    mark(r.a0, r.b0, r.a1, r.b1, 4, true);
    mark(q.a0, q.b0, q.a1, q.b1, 1, false);
    // cells of q that were not free before stay unavailable: re-check against the reserved state
    fill(mod, q);
    // leftovers of the module become open space (walkable)
    mark(r.a0, r.b0, r.a1, r.b1, 2, true);
    for (let k = 0; k < g.length; ++k) if (g[k] === 4) g[k] = 2;
    used.push(mod); mi++;
  }
  lay.modules = used; if (self.PLAZA_DEBUG) lay._dbg = { g, nu, nv };
  return lay;

  // ---------------------------------------------------------------------------------------------- module fills
  function fill(mod, q) {
    const w = q.a1 - q.a0, d = q.b1 - q.b0, mu = (q.a0 + q.a1) / 2, mv = (q.b0 + q.b1) / 2, long = w >= d;
    const scatter = (names, n) => {                     // small items on free cells of the module
      for (let t = 0; t < n * 6 && n > 0; ++t) {
        const u = q.a0 + 0.9 + Rn() * Math.max(0, w - 1.8), v = q.b0 + 0.9 + Rn() * Math.max(0, d - 1.8), nm = pick(Rn, names);
        if (add(nm, Math.floor(Rn() * 4), Math.round(u * 4) / 4, Math.round(v * 4) / 4, Math.floor(Rn() * 4) * Q, 0)) n--;
      }
    };
    if (mod === 'grove' || mod === 'small') {
      if (w < 3 || d < 3) { scatter(['planter'], 1); return; }
      // a raised grass bed (leaving a 1 m strip on one long side for benches), trees on it
      const bw = Math.min(w, 14), bd = Math.min(d, 14), side = Rn() < 0.5 ? -1 : 1;
      let ba0 = mu - bw / 2, ba1 = mu + bw / 2, bb0 = mv - bd / 2, bb1 = mv + bd / 2;
      const strip = mod === 'grove' && Math.min(bw, bd) >= 5;
      if (strip) { if (long) { if (side < 0) bb0 += 1.2; else bb1 -= 1.2; } else { if (side < 0) ba0 += 1.2; else ba1 -= 1.2; } }
      const cw = Math.round((ba1 - ba0) * 8), cd = Math.round((bb1 - bb0) * 8), slab = 10 + (lay.kit.length % 200);
      const bc = [(ba0 + ba1) / 2, (bb0 + bb1) / 2];
      if (!add('bed', Math.floor(Rn() * 3), bc[0], bc[1], 0, 0, { w: cw, d: cd, slab, mg: 0 })) return;
      const top = 0.25, n = Math.max(1, Math.round((ba1 - ba0) * (bb1 - bb0) / 16));
      for (let t = 0; t < n * 5 && n > 0; ++t) {
        const u = ba0 + 1.0 + Rn() * Math.max(0, ba1 - ba0 - 2), v = bb0 + 1.0 + Rn() * Math.max(0, bb1 - bb0 - 2);
        if (lay.kit.some(k => k.tree && Math.hypot(k.lu - u, k.lv - v) < 3.2)) continue;
        if (tree(u, v, slab, top, 1)) { const T = lay.kit[lay.kit.length - 1]; T.lu = u; T.lv = v; }
      }
      if (strip) {                                       // benches on the strip, facing out
        const nb = Math.floor((long ? bw : bd) / 3.5);
        for (let k = 0; k < nb; ++k) {
          const s = -(long ? bw : bd) / 2 + 1.75 + k * 3.5;
          if (long) prop('bench', mu + s, side < 0 ? q.b0 + 0.45 : q.b1 - 0.45, side < 0 ? 0 : Math.PI, 0);
          else prop('bench', side < 0 ? q.a0 + 0.45 : q.a1 - 0.45, mv + s, side < 0 ? -Q : Q, 0);
        }
      }
      return;
    }
    if (mod === 'planters') {
      for (let u = q.a0 + 1.2; u <= q.a1 - 1.2; u += 4.2) for (let v = q.b0 + 1.2; v <= q.b1 - 1.2; v += 4.2) {
        const P = add('planter', Math.floor(Rn() * 3), u, v, 0, 0, {});
        if (P) { const T = L.parkParts.treeModel(C, pick(Rn, ['young', 'street', 'maple']), Math.floor(Rn() * 4)); lay.kit.push({ tree: { sp: T.sp, vr: 0, sc: Math.min(0.75, 2.0 / T.rc) }, x: P.x, z: P.z, yaw: Rn() * 6.28, dy: 0.75, r: 1.5, treeOf: T }); }
        else if (Rn() < 0.5) prop('bench', u, v, Math.floor(Rn() * 4) * Q, 0);
      }
      return;
    }
    if (mod === 'armyTents' || mod === 'medTents') {
      // a row of tents along the module's long side: across the row (6.3 m deep) when the module is deep enough, else along it
      const med = mod === 'medTents', along = long ? w : d, deep = (long ? d : w) >= 6.5, step = deep ? 6.0 : 7.5;
      const nt = Math.max(1, Math.floor((along - (deep ? 4.8 : 6.3)) / step) + 1), face = Rn() < 0.5 ? 0 : Math.PI;
      for (let k = 0; k < nt; ++k) {
        const s = -((nt - 1) * step) / 2 + k * step;
        const u = long ? mu + s : mu, v = long ? mv : mv + s;
        add('tent', (med ? 3 : 0) + Math.floor(Rn() * 3), u, v, (long === deep ? 0 : Q) + face, 0, { mg: 0.05 });
      }
      scatter(med ? ['cot', 'crates', 'generator', 'cot'] : ['crates', 'drums', 'crates', 'generator'], 4);
      return;
    }
    if (mod === 'wards') {                               // rows of cots under the sky, crates, a generator
      for (let u = q.a0 + 0.8; u <= q.a1 - 0.8; u += 1.4) for (let v = q.b0 + 1.4; v <= q.b1 - 1.4; v += 3.2) if (Rn() < 0.8) add('cot', Math.floor(Rn() * 3), u, v, 0, 0, { mg: 0.05 });
      scatter(['crates', 'generator', 'drums'], 2);
      return;
    }
    if (mod === 'bunker') {                              // sandbag ring with gaps, supplies and a tent or a generator inside
      const segs = [];
      for (let u = q.a0 + 1.0; u <= q.a1 - 1.0 + 1e-6; u += 2.0) { segs.push([u, q.b0 + 0.25, 0]); segs.push([u, q.b1 - 0.25, 0]); }
      for (let v = q.b0 + 1.5; v <= q.b1 - 1.5 + 1e-6; v += 2.0) { segs.push([q.a0 + 0.25, v, Q]); segs.push([q.a1 - 0.25, v, Q]); }
      for (const [u, v, a] of segs) {
        if ((a === 0 && Math.abs(u - mu) < 1.5) || (a === Q && Math.abs(v - mv) < 1.5)) continue;     // openings
        add('sandbags', Math.floor(Rn() * 4), u, v, a, 0, { mg: 0 });
      }
      if (w >= 7 && d >= 8 && Rn() < 0.6) add('tent', Math.floor(Rn() * 3), mu, mv, long ? Q : 0, 0, { mg: 0.3 });
      scatter(['crates', 'drums', 'crates', 'generator'], 4);
      return;
    }
    if (mod === 'barriers') {                            // a vehicle checkpoint: two staggered rows of barriers, sawhorses, cones
      const a = long ? 0 : Q, L2 = long ? w : d;
      for (const off of [-1, 1]) for (let s = -L2 / 2 + 1.0; s <= L2 / 2 - 1.0; s += 2.6) {
        const sh = off * Math.min(2.2, (long ? d : w) / 2 - 0.5), u = long ? mu + s + (off > 0 ? 1.3 : 0) : mu + sh, v = long ? mv + sh : mv + s + (off > 0 ? 1.3 : 0);
        add(Rn() < 0.7 ? 'jersey' : 'barricade', Math.floor(Rn() * 4), u, v, a, 0, { mg: 0 });
      }
      scatter(['cones', 'cones', 'drums'], 3);
      return;
    }
    if (mod === 'depot') { scatter(['crates', 'crates', 'drums', 'generator', 'crates'], Math.max(2, Math.round(w * d / 8))); return; }
    if (mod === 'market') {                              // canopies in a grid with 1.6 m aisles
      for (let u = q.a0 + 1.55; u <= q.a1 - 1.55; u += 4.7) for (let v = q.b0 + 1.55; v <= q.b1 - 1.55; v += 4.7) add('canopy', Math.floor(Rn() * 6), u, v, Math.floor(Rn() * 4) * Q, 0, { mg: 0.05 });
      scatter(['crates'], 2);
      return;
    }
    if (mod === 'stalls') {                              // stalls along both long edges, counters facing the aisle
      const L2 = long ? w : d;
      for (const sd of [-1, 1]) for (let s = -L2 / 2 + 1.4; s <= L2 / 2 - 1.4; s += 3.0) {
        const u = long ? mu + s : (sd < 0 ? q.a0 + 0.9 : q.a1 - 0.9), v = long ? (sd < 0 ? q.b0 + 0.9 : q.b1 - 0.9) : mv + s;
        add('stall', Math.floor(Rn() * 4), u, v, long ? (sd < 0 ? 0 : Math.PI) : (sd < 0 ? -Q : Q), 0, { mg: 0.05 });
      }
      scatter(['crates'], 2);
      return;
    }
    if (mod === 'cafe') {                                // a kiosk and cafe tables
      prop(Rn() < 0.5 ? 'newsstand' : 'hotdog', q.a0 + 1.6, q.b0 + 1.4, 0, 0);
      for (let u = q.a0 + 1.6; u <= q.a1 - 1.6; u += 3.4) for (let v = q.b0 + 1.6; v <= q.b1 - 1.6; v += 3.4) prop('cafe', u, v, Math.floor(Rn() * 4) * Q, 0);
      if (Rn() < 0.6) prop('trashNYC', q.a1 - 0.5, q.b1 - 0.5, 0, 0);
      return;
    }
    if (mod === 'stage') {                               // stage facing the plaza centre, benches as seating, barricades
      const toC = Math.abs(mu) > Math.abs(mv) ? (mu > 0 ? Q : -Q) : (mv > 0 ? Math.PI : 0);
      const P = add('stage', Math.floor(Rn() * 4), mu, mv, toC, 0, { mg: 0.05 });
      if (P) { scatter(['barricade', 'cones'], 2); for (let k = 0; k < 6; ++k) prop('bench', q.a0 + 1 + Rn() * (w - 2), q.b0 + 1 + Rn() * (d - 2), toC, 0); }
      return;
    }
    if (mod === 'court') {
      const cw = Math.min(long ? w : d, 18), cd = Math.min(long ? d : w, 10.5), a = long ? 0 : Q, slab = 10 + (lay.kit.length % 200);
      const wc = Math.round(cw * 8) & ~1, dc = Math.round(cd * 8) & ~1;
      if (!add('slab', 0, mu, mv, a, 0, { w: wc, d: dc, slab, mg: 0 })) return;
      const hx = wc / 16 - 0.45;
      for (const s of (cw >= 13 ? [-1, 1] : [-1])) {
        const u = long ? mu + s * hx : mu, v = long ? mv : mv + s * hx;
        add('hoop', 0, u, v, long ? (s < 0 ? -Q : Q) : (s < 0 ? 0 : Math.PI), slab, { mg: 0, dy: 0.125 });
      }
      return;
    }
    if (mod === 'play') {
      const slab = 10 + (lay.kit.length % 200), a = long ? 0 : Q;
      if (!add('slab', 1, mu, mv, a, 0, { w: 80, d: 64, slab, mg: 0 })) return;
      add('playground', Math.floor(Rn() * 3), mu, mv, a, slab, { mg: -0.2, dy: 0.125 });
      for (const s of [-1, 1]) prop('bench', long ? mu + s * 3 : mu + s * 4.6, long ? mv + s * 4.6 : mv + s * 3, long ? (s < 0 ? 0 : Math.PI) : (s < 0 ? -Q : Q), 0);
      return;
    }
  }
}

// ------------------------------------------------------------------------------------------------ kit emission
function plazaKit(K0) {
  const { PL, C, R, mb, hs, voxel } = K0;
  if (!PL || !PL.net || PL.net.kind !== 'city' || !R || !L.parkParts) return null;
  const net = PL.net, F = R.F || PL.F, t0 = Date.now(), q0 = mb.quads, stats = { plazas: 0, pieces: 0, props: 0, quads: 0, ms: 0, themes: {} };
  if (!R.blockArea) R.blockAreas();
  const seen = new Set();
  for (const [c, kd] of R.blockArea) {
    if (kd !== 'pocket' && kd !== 'plaza') continue;
    const lay = plazaLayout(net, F, R, c);
    if (!lay || seen.has(lay.key)) continue;
    seen.add(lay.key);
    emit(lay);
    stats.plazas++; stats.pieces += lay.kit.length; stats.props += lay.props.length; stats.themes[lay.theme] = (stats.themes[lay.theme] || 0) + 1;
  }
  stats.quads = mb.quads - q0; stats.ms = Date.now() - t0;
  if (self.PLAZA_DEBUG) console.log("plazaKit", JSON.stringify(stats));
  return stats;

  function emit(lay) {
    const P = L.parkParts, Rs = C.mulberry32((lay.seed ^ 0x51ab) >>> 0), slots = new Map(); slots.maxR = 0;
    const sink = (x, z, r) => {
      const taken = new Set(), gx = Math.floor(x / 16), gz = Math.floor(z / 16), e = Math.ceil((r + slots.maxR + 0.3) / 16);
      for (let dz = -e; dz <= e; ++dz) for (let dx = -e; dx <= e; ++dx) for (const o of slots.get((gx + dx) + ',' + (gz + dz)) || [])
        if (Math.abs(o[0] - x) < r + o[2] + 0.3 && Math.abs(o[1] - z) < r + o[2] + 0.3) taken.add(o[3]);
      const si = L.sinkPick(P.SLOTS, taken, Math.floor(Rs() * P.SLOTS.length)), key = gx + ',' + gz;
      let a = slots.get(key); if (!a) slots.set(key, a = []);
      a.push([x, z, r, si]); slots.maxR = Math.max(slots.maxR, r);
      return -P.SLOTS[si];
    };
    for (const it of lay.kit) {
      if (it.tree) {
        const T = it.treeOf || P.treeModel(C, it.tree.sp, it.tree.vr), s = it.tree.sc;
        put(T.mesh, it.x, lay.y + it.dy + sink(it.x, it.z, T.rc * s), it.z, it.yaw, P.BV * s, P.BV * s, 'tree');
        continue;
      }
      const m = model(C, it.name, it.vr, it.w, it.d);
      put(m.mesh, it.x, lay.y + it.dy + sink(it.x, it.z, it.r), it.z, it.yaw, m.sc, m.sc, it.name);
    }
  }
  function quadW(X, Y, Z, m, Nx, Ny, Nz) {
    const v = voxel, p = [0, 1, 2, 3].map(i => [X[i] / v, (hs + Y[i]) / v, Z[i] / v]);
    const ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], uz = p[1][2] - p[0][2], vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1], vz = p[2][2] - p[0][2];
    const cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
    if (cx * Nx + cy * Ny + cz * Nz < 0) mb.quadN(...p[0], ...p[3], ...p[2], ...p[1], m, Nx, Ny, Nz);
    else mb.quadN(...p[0], ...p[1], ...p[2], ...p[3], m, Nx, Ny, Nz);
  }
  function put(m, x, y, z, yaw, sh, sv, name) {
    const c = Math.cos(yaw), s = Math.sin(yaw), Pp = m.pos, fh = sh / C.PV, fv = (sv || sh) / C.PV;
    if (L.debugPlace) L.debugPlace({ kit: 'plaza:' + name, mesh: m, map: (u, yy, v) => [x + (u * c - v * s) * fh, hs + y + yy * fv, z + (u * s + v * c) * fh] });
    const X = new Float64Array(4), Y = new Float64Array(4), Z = new Float64Array(4);
    for (let q = 0; q < m.quads; ++q) {
      const n = m.nrm[q * 4], o = q * 12;
      if (n === 5 && Pp[o + 1] === 0 && Pp[o + 4] === 0 && Pp[o + 7] === 0 && Pp[o + 10] === 0) continue;
      for (let i = 0; i < 4; ++i) { const u = Pp[o + i * 3] * fh, v = Pp[o + i * 3 + 2] * fh; X[i] = x + u * c - v * s; Y[i] = y + Pp[o + i * 3 + 1] * fv; Z[i] = z + u * s + v * c; }
      const N = NV[n];
      quadW(X, Y, Z, m.mat[q * 4], N[0] * c - N[2] * s, N[1], N[0] * s + N[2] * c);
    }
  }
}

L.plazaKit = plazaKit;
L.plazaModels = MODELS;
if (CC) CC.plazaLayout = plazaLayout;
})();
