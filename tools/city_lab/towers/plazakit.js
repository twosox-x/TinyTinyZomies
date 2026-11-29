// Plaza kit: fills the big paved pocket plazas of the city (Rasterizer.blockAreas 'pocket' / 'plaza' blocks; owner
// review r19: "giant area of nothing but empty plazas") with varied, seeded content in the voxel-miniature style and
// the zombie-apocalypse setting:
//   - themes per plaza: abandoned military checkpoint, emergency field hospital, street market, garden, civic
//     (stage, statue, flags) and sports (basketball court, playground); every plaza also gets tree groves on raised
//     grass beds so no plaza reads as one paved field;
//   - layout: the plaza's interior (>= 4.5 m in from the sidewalk and 2.6 m off placeProps' ring of street trees: the
//     edge strip stays a walk) on a 0.5 m grid in a frame square to its main street; 3.5 m lanes cross it (both ways
//     where it is >= 18 m wide, else the one across it) and a circle round the centre piece stays open, so units
//     always have walkable lanes; modules (tent rows on a paved pad, grass beds with trees and shrubs, market
//     canopies, stall rows, depots, an ambulance bay, courts ...) take the largest free rectangles (<= 16 m), at least
//     1.5 m apart, and get a lamp; leftover strips get small beds or low planters, the open paving some litter / tarps;
//   - big pieces are voxel models emitted into the kit mesh (like parkkit / cityparkkit: rigid copies, faces resting
//     on the ground skipped, each copy sunk a few millimetres in its own slot: no coplanar faces); light furniture
//     (benches, cafe tables, kiosks, bins, bike racks) is returned as street props (CityCore.placeProps pushes them),
//     so they stay knockable in the game.
// Determinism: a plaza is laid out only from a window that holds the whole block (same field grid everywhere), keyed
// and seeded by its first global field cell, cached on the net: every page / tile that sees it gets the same layout.
//   CityArch.lib.plazaKit({ PL, C, R, mb, hs, voxel }) -> stats        CityCore.plazaLayout(net, F, R, c) -> layout | null
(function () {
'use strict';
const A = self.CityArch, L = A.lib;
let CC = self.CityCore || null;                         // set again from the kit call (loaders that do not publish CityCore)
const NV = [[0, 1, 0], [1, 0, 0], [-1, 0, 0], [0, 0, 1], [0, 0, -1], [0, -1, 0]];
const VM = (w, h, d, ox, oz) => new (L.VoxModel())(w, h, d, ox, oz);
const G = 0.5;                                              // layout grid (m)
const PLAZA_M = new Set([12, 13]);
// palette ids (arch / prop / park palettes; no emissive or lit-lamp materials)
const M = {
  CONC: 70, CONC2: 109, WHITE: 64, PWHITE: 157, RED: 131, RED2: 95, ORANGE: 170, YEL: 132, STEEL: 130, POLE: 55, BLACK: 58,
  WOOD: 136, WOOD2: 100, BROWN: 121, OLIVE: 97, OLIVE_D: 103, OLIVE_G: 125, SAND: 129, SAND2: 123, KHAKI: 76, BLUE: 127,
  NAVY: 105, GREEN: 65, GRASS: 155, SOIL: 140, LEAF: 133, LEAF_D: 134, BRONZE: 143, GRAN: 142, LIME: 74, AWN_R: 96,
  AWN_G: 97, AWN_B: 98, CREAM: 81, TRIM_D: 85, DARK: 104, SALMON: 106, TAR: 92, BRICK: 71, TERRA: 144, TARP: 139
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

// paved pad (12.5 cm) under a module: vr = m0 * 1000 + m1 (+ 500: ambulance bay markings); m0 field, m1 border and 2 m joints
MODELS.pad = (C, vr, w, d) => {
  const m0 = Math.floor(vr / 1000), rest = vr % 1000, amb = rest >= 500, m1 = rest % 500;
  const Mo = VM(w, 1, d, w >> 1, d >> 1), x0 = -(w >> 1), z0 = -(d >> 1), x1 = x0 + w, z1 = z0 + d;
  Mo.box(x0, 0, z0, x1, 1, z1, m1);
  Mo.box(x0 + 2, 0, z0 + 2, x1 - 2, 1, z1 - 2, m0);
  if (amb) {                                        // bays 3.2 m wide (white lines), a red cross in the middle
    for (let x = x0 + 2; x < x1 - 2; x += 26) Mo.box(x, 0, z0 + 2, x + 1, 1, z1 - 2, M.WHITE);
    Mo.box(-6, 0, -2, 6, 1, 2, M.RED); Mo.box(-2, 0, -6, 2, 1, 6, M.RED);
  } else {
    for (let x = x0 + 17; x < x1 - 4; x += 16) Mo.box(x, 0, z0 + 2, x + 1, 1, z1 - 2, m1);
    for (let z = z0 + 17; z < z1 - 4; z += 16) Mo.box(x0 + 2, 0, z, x1 - 2, 1, z + 1, m1);
  }
  return { M: Mo, sc: 0.125, fp: [x0 * 0.125, z0 * 0.125, x1 * 0.125, z1 * 0.125], top: 0.125 };
};
MODELS.lowplanter = (C, vr) => {                    // 2.5 x 0.75 m concrete trough, 0.5 m, clipped shrubs
  const R = C.mulberry32(hashS('lowpl' + vr)), Mo = VM(20, 6, 6, 10, 3), c = [M.CONC, M.GRAN, M.LIME][vr % 3];
  Mo.box(-10, 0, -3, 10, 4, 3, c); Mo.box(-9, 3, -2, 9, 4, 2, M.SOIL);
  for (let x = -9; x < 9; x += 3) Mo.box(x, 4, -2, x + 3, 5 + (R() < 0.5 ? 1 : 0), 2, pick(R, [M.LEAF, M.LEAF_D, M.LEAF]));
  return { M: Mo, sc: 0.125, fp: [-1.25, -0.375, 1.25, 0.375] };
};
MODELS.debris = (C, vr) => {                        // litter: paper, cardboard, bin bags, a tipped bin, planks
  const R = C.mulberry32(hashS('debris' + vr)), Mo = VM(12, 4, 12, 6, 6);
  for (let i = 0; i < 7; ++i) {
    const x = Math.floor((R() - 0.5) * 9), z = Math.floor((R() - 0.5) * 9), k = R();
    if (k < 0.35) Mo.box(x, 0, z, x + 2, 1, z + 1 + Math.floor(R() * 2), pick(R, [M.WHITE, M.CREAM, M.PWHITE]));
    else if (k < 0.6) Mo.box(x, 0, z, x + 2, 1 + Math.floor(R() * 2), z + 2, pick(R, [M.SAND, M.SAND2, M.BROWN]));
    else if (k < 0.85) Mo.box(x, 0, z, x + 2, 2, z + 2, M.BLACK);
    else Mo.box(x, 0, z, x + 4, 1, z + 1, M.WOOD2);
  }
  return { M: Mo, sc: 0.125, fp: [-0.75, -0.75, 0.75, 0.75] };
};
MODELS.tarp = (C, vr) => {                          // a tarp tied over a pile of supplies, 2 x 1.5 m
  const Mo = VM(16, 8, 12, 8, 6), t = [M.TARP, M.OLIVE, M.AWN_B, M.TARP][vr % 4];
  Mo.box(-8, 0, -6, 8, 4, 6, t); Mo.box(-7, 4, -5, 7, 6, 5, t); Mo.box(-5, 6, -3, 5, 7, 3, t);
  Mo.box(-8, 2, -6, 8, 3, -5, M.SAND); Mo.box(-8, 2, 5, 8, 3, 6, M.SAND);
  return { M: Mo, sc: 0.125, fp: [-1.0, -0.75, 1.0, 0.75] };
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
  // the plaza's paving height: the commonest over its plaza cells (the centroid of a concave block can be off it)
  const hc = new Map();
  for (let i = 0; i < cells.length; i += 2) { R.classify(cells[i], cells[i + 1], o, cls); if (PLAZA_M.has(cls[1])) hc.set(cls[0], (hc.get(cls[0]) || 0) + 1); }
  let h0 = 0, hn = -1; for (const [h, nn] of hc) if (nn > hn || (nn === hn && h < h0)) { h0 = h; hn = nn; }
  // interior: plaza paving of this block, flat, 4.5 m in from the sidewalk (the edge strip stays a walk) and clear of
  // the street trees placeProps rings the plaza with
  const EDGE = 4.5;
  const ringTrees = [];
  {                                         // placeProps' ring trees: the bounds 4 m grid, k even, depth 1.5 .. 3.6
    const b = net.bounds;
    let x0 = 1e9, z0 = 1e9, x1 = -1e9, z1 = -1e9;
    for (let i = 0; i < cells.length; i += 2) { x0 = Math.min(x0, cells[i]); x1 = Math.max(x1, cells[i]); z0 = Math.min(z0, cells[i + 1]); z1 = Math.max(z1, cells[i + 1]); }
    for (let gz = b.z0 + Math.floor((z0 - b.z0) / 4) * 4; gz <= z1; gz += 4) for (let gx = b.x0 + Math.floor((x0 - b.x0) / 4) * 4; gx <= x1; gx += 4) {
      if (F.blockAt(gx, gz) !== comp) continue;
      const k = Math.round((gx - b.x0) / 4) + Math.round((gz - b.z0) / 4);
      if (k % 2 !== 0) continue;
      R.classify(gx, gz, o, cls);
      const dep = o.car - o.sw;
      if (PLAZA_M.has(cls[1]) && dep >= 1.5 && dep < 3.6) ringTrees.push(gx, gz);
    }
  }
  const g = new Uint8Array(nu * nv);                  // 0 unavailable, 1 free, 2 lane / open, 3 used, 4 reserved, 10+ pad / bed id
  let free = 0, fu0 = 1e9, fu1 = -1e9, fv0 = 1e9, fv1 = -1e9;
  for (let j = 0; j < nv; ++j) for (let i = 0; i < nu; ++i) {
    const u = u0 + (i + 0.5) * G, v = v0 + (j + 0.5) * G, [x, z] = W(u, v);
    if (F.blockAt(x, z) !== comp) continue;
    R.classify(x, z, o, cls);
    if (!PLAZA_M.has(cls[1]) || cls[0] !== h0 || o.car - o.sw < EDGE) continue;
    let near = false;
    for (let t = 0; t < ringTrees.length && !near; t += 2) near = Math.hypot(ringTrees[t] - x, ringTrees[t + 1] - z) < 2.6;
    if (near) continue;
    g[j * nu + i] = 1; free++;
    fu0 = Math.min(fu0, u); fu1 = Math.max(fu1, u); fv0 = Math.min(fv0, v); fv1 = Math.max(fv1, v);
  }
  const lay = { key, seed, road: best, theme: null, kit: [], props: [], y: (h0 - R.hs) * R.v };
  if (free * G * G < 80) return null;
  const free0 = free;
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
  // rotate a model footprint by a local yaw, AABB in the local frame
  const box = (fp, a, u, v) => {
    const c = Math.cos(a), s = Math.sin(a), xs = [], zs = [];
    for (const [mx, mz] of [[fp[0], fp[1]], [fp[2], fp[1]], [fp[0], fp[3]], [fp[2], fp[3]]]) { xs.push(u + mx * c - mz * s); zs.push(v + mx * s + mz * c); }
    return [Math.min(...xs), Math.min(...zs), Math.max(...xs), Math.max(...zs)];
  };
  // ON / DY: the paved pad the current module stands on (its id, its top); 0 = the plaza paving
  let ON = 0, DY = 0, padN = 10;
  const newPad = () => { const id = padN; padN = padN >= 250 ? 10 : padN + 1; return id; };
  // kit piece: name, vr, (u, v) local, a local yaw, on: pad id or 0 (the module's ground), extra: { w, d } sized pieces
  const add = (name, vr, u, v, a, on, ex) => {
    const it = model(C, name, vr, ex && ex.w, ex && ex.d), b = box(it.fp, a, u, v), mg = ex && ex.mg !== undefined ? ex.mg : 0.1;
    const base = on || ON, okc = base ? (q) => q === base : (q) => q === 1 || (ex && ex.lane && q === 2) || (ex && ex.open && q === 2);
    if (!all(b[0] - mg, b[1] - mg, b[2] + mg, b[3] + mg, okc)) return null;
    mark(b[0], b[1], b[2], b[3], ex && ex.slab ? ex.slab : 3);
    const [x, z] = W(u, v);
    const P = { name, vr, w: ex && ex.w, d: ex && ex.d, x, z, yaw: Math.atan2(tz, tx) + a, dy: ((ex && ex.dy) || 0) + (on ? 0 : DY), r: Math.hypot(b[2] - b[0], b[3] - b[1]) / 2 };
    lay.kit.push(P);
    return P;
  };
  const tree = (u, v, on, dy, cap) => {
    const P = L.parkParts, sp = pick(Rn, ['maple', 'oak', 'young', 'street', 'tulip', 'red', 'oak']), vr = Math.floor(Rn() * 4), T = P.treeModel(C, sp, vr);
    const sc = Math.min(cap || 1, 2.6 / T.rc), trunk = 0.4;
    if (!all(u - trunk, v - trunk, u + trunk, v + trunk, (q) => q === on)) return false;
    mark(u - trunk, v - trunk, u + trunk, v + trunk, 3);
    const [x, z] = W(u, v);
    lay.kit.push({ tree: { sp, vr, sc }, x, z, yaw: Rn() * 6.283, dy, r: T.rc * sc, lu: u, lv: v });
    return true;
  };
  const bush = (u, v, on, dy) => {
    const P = L.parkParts, kind = pick(Rn, ['shrub', 'mound', 'flowers', 'box']), vr = Math.floor(Rn() * 5), Bm = P.bushModel(C, kind, vr), r = Bm.r;
    if (!all(u - r, v - r, u + r, v + r, (q) => q === on)) return false;
    mark(u - r, v - r, u + r, v + r, 3);
    const [x, z] = W(u, v);
    lay.kit.push({ bush: { kind, vr }, x, z, yaw: Rn() * 6.283, dy, r });
    return true;
  };
  const prop = (type, u, v, a, on) => {                // street prop (instance); a: local yaw as for kit pieces (+z -> (-sin a, cos a))
    const base = on === 'lane' ? 0 : on || ON;
    const b = box(propFp(C, type), a, u, v), okc = on === 'lane' ? (q) => q === 1 || q === 2 : base ? (q) => q === base : (q) => q === 1;
    if (!all(b[0] - 0.1, b[1] - 0.1, b[2] + 0.1, b[3] + 0.1, okc)) return false;
    mark(b[0], b[1], b[2], b[3], 3);
    const [x, z] = W(u, v);
    lay.props.push({ type, x, z, yaw: -(Math.atan2(tz, tx) + a), dy: on === 'lane' ? 0 : DY });
    return true;
  };
  const Q = Math.PI / 2;
  // ---- open lanes: a cross through the centre (3.5 m) where the interior is wide enough for one, and the centre
  // piece's surround; a narrow plaza keeps the lane across it (along it, the 4.5 m edge strips are the walk)
  const LW = 1.75, laneU = fv1 - fv0 >= 18, laneV = fu1 - fu0 >= 18 || !laneU;
  for (let j = 0; j < nv; ++j) for (let i = 0; i < nu; ++i) {
    const k = j * nu + i; if (g[k] !== 1) continue;
    if ((laneV && Math.abs(cellU(i)) < LW) || (laneU && Math.abs(cellV(j)) < LW)) g[k] = 2;
  }
  const inLane = (u, v, m) => (laneV && Math.abs(u) < LW + m) || (laneU && Math.abs(v) < LW + m);
  const centre = { checkpoint: ['flag', 'none'], hospital: ['flag', 'none'], market: ['fountain', 'bigfountain'], garden: ['bigfountain', 'fountain', 'gazebo'],
    civic: ['statue', 'obelisk', 'bigfountain'], sports: ['fountain', 'statue'] }[theme];
  const cp = pick(Rn, centre), cpR = { flag: 0.5, none: 0, fountain: 2.0, bigfountain: 3.5, gazebo: 2.8, statue: 1.0, obelisk: 1.4 }[cp];
  const ring = cpR + 2.5;
  let ringR = 0;
  if (cp !== 'none' && all(-ring, -ring, ring, ring, (q) => q === 1 || q === 2)) {
    ringR = ring + 0.5;
    for (let j = 0; j < nv; ++j) for (let i = 0; i < nu; ++i) if (g[j * nu + i] === 1 && Math.hypot(cellU(i), cellV(j)) < ringR) g[j * nu + i] = 2;
    if (cp === 'flag') {
      for (const [du, dv] of [[-1.5, 0], [0, 0], [1.5, 0]]) add('flagpole', 0, du, dv, 0, 0, { lane: 1, mg: 0 });
    } else {
      add(cp, Math.floor(Rn() * 3), 0, 0, 0, 0, { lane: 1, mg: 0 });
      // benches round it on the diagonals (clear of the lanes); bench: sitter faces -z, back away from the centre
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
          if (Math.min(sh, w) >= 4 && Math.max(sh, w) >= 6 && area > bestA) { bestA = area; bestR = [si + ((w - ww) >> 1), j - sh + 1 + ((sh - hc) >> 1), ww, hc]; }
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
    checkpoint: ['armyTents', 'bunker', 'grove', 'armyTents', 'depot', 'grove', 'barriers', 'grove', 'planters'],
    hospital: ['medTents', 'grove', 'medTents', 'medTents', 'ambulance', 'grove', 'depot', 'bunker', 'grove', 'wards'],
    market: ['market', 'stalls', 'grove', 'market', 'stalls', 'grove', 'cafe', 'depot', 'grove', 'planters'],
    garden: ['grove', 'cafe', 'grove', 'planters', 'grove', 'play', 'grove', 'stalls'],
    civic: ['stage', 'grove', 'market', 'grove', 'cafe', 'planters', 'grove', 'barriers'],
    sports: ['court', 'grove', 'play', 'grove', 'court', 'cafe', 'grove', 'planters']
  }[theme];
  const PAD = { medTents: [M.CONC2, M.CONC], armyTents: [M.CONC2, M.GRAN], bunker: [M.CONC2, M.GRAN], depot: [M.TAR, M.CONC2], ambulance: [M.TAR, M.WHITE],
    market: [M.BRICK, M.TERRA], stalls: [M.TERRA, M.BRICK], cafe: [M.LIME, M.GRAN], stage: [M.GRAN, M.LIME], wards: [M.CONC, M.CONC2], barriers: [M.TAR, M.CONC2] };
  let mi = 0, tries = 0;
  const used = [];
  while (tries++ < 40) {
    const r = largest(); if (!r) break;
    const W2 = r.a1 - r.a0, D2 = r.b1 - r.b0;
    // 1.5 m walk round every module: work in the inset rectangle
    const q = { a0: r.a0 + 0.75, b0: r.b0 + 0.75, a1: r.a1 - 0.75, b1: r.b1 - 0.75 };
    let mod = lists[mi % lists.length];
    const qw = q.a1 - q.a0, qd = q.b1 - q.b0;
    const fitsBig = (w, d) => (qw >= w && qd >= d) || (qw >= d && qd >= w);
    if ((mod === 'stage' && !fitsBig(9, 6.5)) || (mod === 'court' && !fitsBig(11, 8.5)) || (mod === 'play' && !fitsBig(10.5, 8.5)) ||
        ((mod === 'armyTents' || mod === 'medTents') && !fitsBig(5.2, 6.6)) || (mod === 'ambulance' && !fitsBig(8, 6))) mod = Math.min(qw, qd) >= 3 ? 'grove' : 'small';
    else if (Math.min(qw, qd) < 3) mod = 'small';
    // reserve the module rectangle with its walk; the fill uses the inner cells (state 1 inside q)
    mark(r.a0, r.b0, r.a1, r.b1, 4, true);
    mark(q.a0, q.b0, q.a1, q.b1, 1, false);
    ON = 0; DY = 0;
    if (PAD[mod] && qw >= 3 && qd >= 3) {               // a paved pad under the module (paving pattern of the theme)
      const id = newPad(), pv = PAD[mod];
      if (add('pad', (mod === 'ambulance' ? 100 : 0) + pv[0] * 1000 + pv[1], (q.a0 + q.a1) / 2, (q.b0 + q.b1) / 2, 0, 0, { w: Math.round(qw * 8), d: Math.round(qd * 8), slab: id, mg: 0 })) { ON = id; DY = 0.125; }
    }
    fill(mod, q);
    if (ON) lamp(q);
    ON = 0; DY = 0;
    // leftovers of the module become open space (walkable)
    mark(r.a0, r.b0, r.a1, r.b1, 2, true);
    for (let k = 0; k < g.length; ++k) if (g[k] === 4) g[k] = 2;
    used.push(mod); mi++;
  }
  // litter and debris on the open paving off the lanes (never in a lane, the centre surround or on a module)
  const nl = Math.round(free0 * G * G / 140);
  for (let t = 0, n = nl; t < nl * 12 && n > 0; ++t) {
    const u = fu0 + Rn() * (fu1 - fu0), v = fv0 + Rn() * (fv1 - fv0);
    if (inLane(u, v, 0.6) || Math.hypot(u, v) < ringR + 0.5) continue;
    if (add(Rn() < 0.75 ? 'debris' : 'tarp', Math.floor(Rn() * 4), Math.round(u * 4) / 4, Math.round(v * 4) / 4, Math.floor(Rn() * 4) * Q, 0, { open: 1, mg: 0.3 })) n--;
  }
  let cov = 0; for (let k = 0; k < g.length; ++k) if (g[k] === 3 || g[k] >= 10) cov++;
  lay.cover = +(cov / free0).toFixed(2);
  lay.modules = used; if (self.PLAZA_DEBUG) lay._dbg = { g, nu, nv };
  return lay;

  function lamp(q) { for (const [u, v] of [[q.a0 + 0.5, q.b0 + 0.5], [q.a1 - 0.5, q.b1 - 0.5], [q.a1 - 0.5, q.b0 + 0.5]]) if (add('lamp', 0, u, v, 0, 0, { mg: 0.05 })) return; }

  // ---------------------------------------------------------------------------------------------- module fills
  function fill(mod, q) {
    const w = q.a1 - q.a0, d = q.b1 - q.b0, mu = (q.a0 + q.a1) / 2, mv = (q.b0 + q.b1) / 2, long = w >= d;
    const scatter = (names, n) => {                     // small items on free cells of the module
      for (let t = 0; t < n * 6 && n > 0; ++t) {
        const u = q.a0 + 0.9 + Rn() * Math.max(0, w - 1.8), v = q.b0 + 0.9 + Rn() * Math.max(0, d - 1.8), nm = pick(Rn, names);
        if (add(nm, Math.floor(Rn() * 4), Math.round(u * 4) / 4, Math.round(v * 4) / 4, Math.floor(Rn() * 4) * Q, 0)) n--;
      }
    };
    const grid = (pu, pv, mu0, mv0, fn) => {            // centres on a pitch, centred in the module
      const nu2 = Math.max(1, Math.floor((w - mu0) / pu) + 1), nv2 = Math.max(1, Math.floor((d - mv0) / pv) + 1);
      for (let a = 0; a < nu2; ++a) for (let b = 0; b < nv2; ++b) fn(mu + (a - (nu2 - 1) / 2) * pu, mv + (b - (nv2 - 1) / 2) * pv, a, b);
    };
    if (mod === 'small') {
      if (w >= 1.5 && d >= 1.5) {                       // a small grass bed with shrubs (a young tree when there is room)
        const slab = newPad();
        if (add('bed', Math.floor(Rn() * 3), mu, mv, 0, 0, { w: Math.round(w * 8), d: Math.round(d * 8), slab, mg: 0 })) {
          if (w >= 2.6 && d >= 2.6 && Rn() < 0.7) tree(mu, mv, slab, 0.25, 0.6);
          for (let t = 0, nb = Math.max(1, Math.round(w * d / 3)); t < nb * 3 && nb > 0; ++t) if (bush(q.a0 + 0.6 + Rn() * Math.max(0, w - 1.2), q.b0 + 0.6 + Rn() * Math.max(0, d - 1.2), slab, 0.25)) nb--;
          return;
        }
      }
      if (w >= 2.7 && d >= 0.9) { for (let u = q.a0 + 1.3; u <= q.a1 - 1.3; u += 2.9) add('lowplanter', Math.floor(Rn() * 3), u, mv, 0, 0, { mg: 0.05 }); }
      else if (d >= 2.7 && w >= 0.9) { for (let v = q.b0 + 1.3; v <= q.b1 - 1.3; v += 2.9) add('lowplanter', Math.floor(Rn() * 3), mu, v, Q, 0, { mg: 0.05 }); }
      else scatter(['planter', 'debris'], 1);
      return;
    }
    if (mod === 'grove') {
      // a raised grass bed over the module (a 1.2 m strip on one long side for benches), trees and shrubs on it
      const side = Rn() < 0.5 ? -1 : 1;
      let ba0 = q.a0, ba1 = q.a1, bb0 = q.b0, bb1 = q.b1;
      const strip = Math.min(w, d) >= 5;
      if (strip) { if (long) { if (side < 0) bb0 += 1.2; else bb1 -= 1.2; } else { if (side < 0) ba0 += 1.2; else ba1 -= 1.2; } }
      const cw = Math.round((ba1 - ba0) * 8), cd = Math.round((bb1 - bb0) * 8), slab = newPad();
      if (!add('bed', Math.floor(Rn() * 3), (ba0 + ba1) / 2, (bb0 + bb1) / 2, 0, 0, { w: cw, d: cd, slab, mg: 0 })) return;
      const top = 0.25, bw = ba1 - ba0, bd = bb1 - bb0, n = Math.max(1, Math.round(bw * bd / 9));
      const trees = [];
      for (let t = 0; t < n * 6 && trees.length < n; ++t) {
        const u = ba0 + 1.0 + Rn() * Math.max(0, bw - 2), v = bb0 + 1.0 + Rn() * Math.max(0, bd - 2);
        if (trees.some(p => Math.hypot(p[0] - u, p[1] - v) < 2.8)) continue;
        if (tree(u, v, slab, top, 0.95)) trees.push([u, v]);
      }
      for (let t = 0, nb = Math.round(bw * bd / 5); t < nb * 3 && nb > 0; ++t) {
        const u = ba0 + 0.8 + Rn() * Math.max(0, bw - 1.6), v = bb0 + 0.8 + Rn() * Math.max(0, bd - 1.6);
        if (trees.some(p => Math.hypot(p[0] - u, p[1] - v) < 1.2)) continue;
        if (bush(u, v, slab, top)) nb--;
      }
      if (strip) {                                       // benches on the strip, facing out
        const L2 = long ? w : d, nb = Math.floor(L2 / 3.5);
        for (let k = 0; k < nb; ++k) {
          const s = -L2 / 2 + 1.75 + k * 3.5;
          if (long) prop('bench', mu + s, side < 0 ? q.b0 + 0.45 : q.b1 - 0.45, side < 0 ? 0 : Math.PI, 0);
          else prop('bench', side < 0 ? q.a0 + 0.45 : q.a1 - 0.45, mv + s, side < 0 ? -Q : Q, 0);
        }
      }
      return;
    }
    if (mod === 'planters') {
      grid(3.6, 3.6, 2, 2, (u, v, a, b) => {
        if ((a + b) % 2 === 0) {
          const P = add('planter', Math.floor(Rn() * 3), u, v, 0, 0, {});
          if (P) { const T = L.parkParts.treeModel(C, pick(Rn, ['young', 'street', 'maple']), Math.floor(Rn() * 4)); lay.kit.push({ tree: { sp: T.sp, vr: 0, sc: Math.min(0.75, 2.0 / T.rc) }, x: P.x, z: P.z, yaw: Rn() * 6.28, dy: 0.75, r: 1.5, treeOf: T }); }
        } else if (!add('lowplanter', Math.floor(Rn() * 3), u, v, (a & 1) ? 0 : Q, 0, {})) prop('bench', u, v, Math.floor(Rn() * 4) * Q, 0);
      });
      return;
    }
    if (mod === 'armyTents' || mod === 'medTents') {
      // tents in rows (4.8 x 6.3 m; 1 m between tents, 0.7 m between rows, doors alternately facing out), turned
      // whichever way packs more into the module
      const med = mod === 'medTents';
      const cnt = (a, b) => (Math.floor((w - a) / (a + 1.0)) + 1) * (Math.floor((d - b) / (b + 0.7)) + 1);
      const turn = cnt(6.3, 4.8) > cnt(4.8, 6.3), sa = turn ? 6.3 : 4.8, sb = turn ? 4.8 : 6.3;
      grid(sa + 1.0, sb + 0.7, sa, sb, (u, v, ia, ib) => {
        const face = (turn ? ia : ib) & 1 ? Math.PI : 0;
        add('tent', (med ? 3 : 0) + Math.floor(Rn() * 3), u, v, (turn ? Q : 0) + face, 0, { mg: 0.02 });
      });
      scatter(med ? ['cot', 'crates', 'generator', 'cot', 'drums'] : ['crates', 'drums', 'crates', 'generator', 'tarp'], 6);
      return;
    }
    if (mod === 'wards') {                               // rows of cots under the sky, crates, a generator
      for (let u = q.a0 + 0.8; u <= q.a1 - 0.8; u += 1.4) for (let v = q.b0 + 1.4; v <= q.b1 - 1.4; v += 3.0) if (Rn() < 0.85) add('cot', Math.floor(Rn() * 3), u, v, 0, 0, { mg: 0.05 });
      scatter(['crates', 'generator', 'drums'], 3);
      return;
    }
    if (mod === 'ambulance') {                           // a marked ambulance bay (the pad), stretchers, cones, sawhorses
      for (let u = q.a0 + 0.8; u <= q.a1 - 0.8; u += 1.3) add('cot', Math.floor(Rn() * 3), u, q.b1 - 1.3, 0, 0, { mg: 0.05 });
      add('cones', 0, q.a0 + 1.0, q.b0 + 0.5, 0, 0, { mg: 0 }); add('cones', 1, q.a1 - 1.0, q.b0 + 0.5, 0, 0, { mg: 0 });
      add('barricade', 1, q.a0 + 0.5, mv, Q, 0, { mg: 0 }); add('barricade', 1, q.a1 - 0.5, mv, Q, 0, { mg: 0 });
      scatter(['generator', 'crates'], 1);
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
      if (w >= 7 && d >= 8) add('tent', Math.floor(Rn() * 3) + (theme === 'hospital' ? 3 : 0), mu, mv, long ? Q : 0, 0, { mg: 0.3 });
      scatter(['crates', 'drums', 'crates', 'generator', 'tarp'], Math.max(4, Math.round(w * d / 14)));
      return;
    }
    if (mod === 'barriers') {                            // a vehicle checkpoint: two staggered rows of barriers, sawhorses, cones
      const a = long ? 0 : Q, L2 = long ? w : d;
      for (const off of [-1, 1]) for (let s = -L2 / 2 + 1.0; s <= L2 / 2 - 1.0; s += 2.6) {
        const sh = off * Math.min(2.2, (long ? d : w) / 2 - 0.5), u = long ? mu + s + (off > 0 ? 1.3 : 0) : mu + sh, v = long ? mv + sh : mv + s + (off > 0 ? 1.3 : 0);
        add(Rn() < 0.7 ? 'jersey' : 'barricade', Math.floor(Rn() * 4), u, v, a, 0, { mg: 0 });
      }
      scatter(['cones', 'cones', 'drums', 'debris'], 4);
      return;
    }
    if (mod === 'depot') {                               // supply depot: stacks on a 2.4 m grid with aisles, tarps, a generator
      grid(2.6, 2.6, 1.8, 1.8, (u, v) => { if (Rn() < 0.75) add(pick(Rn, ['crates', 'crates', 'drums', 'tarp', 'crates']), Math.floor(Rn() * 4), u, v, Math.floor(Rn() * 4) * Q, 0, { mg: 0.05 }); });
      scatter(['generator'], 1);
      return;
    }
    if (mod === 'market') {                              // canopies in a grid with 1.4 m aisles
      grid(4.5, 4.5, 3.1, 3.1, (u, v) => add('canopy', Math.floor(Rn() * 6), u, v, Math.floor(Rn() * 4) * Q, 0, { mg: 0.05 }));
      scatter(['crates', 'debris'], 2);
      return;
    }
    if (mod === 'stalls') {                              // rows of stalls back to back, counters facing 1.8 m aisles
      const L2 = long ? w : d, D2 = long ? d : w, rows = Math.max(1, Math.floor((D2 + 1.8) / 3.6));
      for (let rI = 0; rI < rows; ++rI) {
        const off = -((rows - 1) * 3.6) / 2 + rI * 3.6, f = rI & 1 ? Math.PI : 0;
        for (let s = -L2 / 2 + 1.4; s <= L2 / 2 - 1.4; s += 2.8) {
          const u = long ? mu + s : mu + off, v = long ? mv + off : mv + s;
          add('stall', Math.floor(Rn() * 4), u, v, (long ? 0 : -Q) + f, 0, { mg: 0.05 });
        }
      }
      scatter(['crates'], 2);
      return;
    }
    if (mod === 'cafe') {                                // a kiosk and cafe tables
      prop(Rn() < 0.5 ? 'newsstand' : 'hotdog', q.a0 + 1.6, q.b0 + 1.4, 0, 0);
      grid(3.3, 3.3, 3.2, 3.2, (u, v) => prop('cafe', u, v, Math.floor(Rn() * 4) * Q, 0));
      if (Rn() < 0.6) prop('trashNYC', q.a1 - 0.5, q.b1 - 0.5, 0, 0);
      return;
    }
    if (mod === 'stage') {                               // stage facing the plaza centre, benches as seating, barricades
      const toC = Math.abs(mu) > Math.abs(mv) ? (mu > 0 ? Q : -Q) : (mv > 0 ? Math.PI : 0);
      const P = add('stage', Math.floor(Rn() * 4), mu, mv, toC, 0, { mg: 0.05 });
      if (P) { scatter(['barricade', 'cones', 'drums'], 3); for (let k = 0; k < 8; ++k) prop('bench', q.a0 + 1 + Rn() * (w - 2), q.b0 + 1 + Rn() * (d - 2), toC, 0); }
      return;
    }
    if (mod === 'court') {
      const cw = Math.min(long ? w : d, 18), cd = Math.min(long ? d : w, 10.5), a = long ? 0 : Q, slab = newPad();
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
      const slab = newPad(), a = long ? 0 : Q;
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
  if (C && !CC) { CC = C; C.plazaLayout = plazaLayout; }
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
      if (it.bush) {
        const Bm = P.bushModel(C, it.bush.kind, it.bush.vr);
        put(Bm.mesh, it.x, lay.y + it.dy + sink(it.x, it.z, Bm.r), it.z, it.yaw, 0.125, 0.125, 'bush');
        continue;
      }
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
