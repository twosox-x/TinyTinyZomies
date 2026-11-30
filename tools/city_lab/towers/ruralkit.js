// Rural kit: the countryside past the county line road (city_core growOutskirts, generateCity opts.scale > 1).
//
// CityArch.lib.ruralKit(K) -> stats   (called from buildAll after parkKit)
//   K = { PL, C, R (Rasterizer), mb, hs, voxel, region? {x0, z0, x1, z1} (default: the whole map) }
//
// The ground itself (crop rows, wheat, ploughed soil, pasture, forest floor, lake, farmyard gravel, verges) is the
// road raster (city_core ruralGround). This kit adds the 3D parts:
//  - woods: dense stands of large trees where ruralGround says 'forest' (noise woods and woodlot parcels), on a
//    jittered 5.5 m grid, a few cached models (broad oaks, maples, spruces, pines);
//  - tree lines along the rural roads (5-7.5 m from the carriageway);
//  - hedgerows: lines of bushy trees on some parcel boundaries (hash of the parcel), on the 1.6 m grass headland;
//  - fences: post-and-rail along the boundaries of pasture parcels;
//  - farmsteads (net.plan.farms): farmhouse facing the road, red gambrel barn, silos, an equipment shed.
// Everything is keyed by position / parcel / farm hashes, so any region can be built on its own in any order.
// Copies are sunk a few millimetres (a per-copy slot, distinct among overlapping copies) and skip faces resting on
// the ground: nothing is coplanar with the ground or with another copy.
(function () {
'use strict';
const A = self.CityArch, L = A.lib;
const K = { LEAF: 133, LEAF_D: 134, TRUNK: 135, EVER: 137, DGREEN: 126, SGREEN: 65, AWN_G: 97, SHUT_G: 103, GRASS: 155,
  WHITE: 64, RED: 95, RED_D: 72, ROOF: 93, ROOF_D: 104, CONC: 70, STEEL: 130, WOOD: 136, CREAM: 81, TRIM: 84, DOOR: 102 };
const BV = 0.25;
const NV = [[0, 1, 0], [1, 0, 0], [-1, 0, 0], [0, 0, 1], [0, 0, -1], [0, -1, 0]];
const CACHE = new Map();
const cached = (key, make) => { let v = CACHE.get(key); if (!v) { v = make(); CACHE.set(key, v); } return v; };
// 1 + 4k mm (1..101 mm): never equal to the park kit's 3 + 4k mm slots (in-town woods meet parks), yard-kit phase skipped like there
const SLOTS = []; for (let s = 0; s < 26; ++s) { const mm = 1 + 4 * s, ph = ((mm % 15.625) + 15.625) % 15.625; if (Math.abs(ph - 7.8125) > 1.6) SLOTS.push(mm / 1000); }

function oct(M, cx, cz, r, y0, y1, m) {
  if (y1 <= y0) return;
  const r2 = Math.max(1, Math.round(r * 0.62));
  M.box(cx - r, y0, cz - r2, cx + r, y1, cz + r2, m); M.box(cx - r2, y0, cz - r, cx + r2, y1, cz + r, m);
}
// trees (25 cm voxels): { mesh, rc, h }
function treeModel(C, kind, vr) {
  return cached('t' + kind + vr, () => {
    const R = C.mulberry32(9137 + vr * 101 + kind.length * 7), VM = (L.VoxModel() || C.VoxModel);
    let M, rc, ht;
    if (kind === 'spruce') {
      ht = 40 + Math.floor(R() * 20); rc = 8 + Math.floor(R() * 3);
      M = new VM(2 * rc + 4, ht + 3, 2 * rc + 4, rc + 2, rc + 2);
      M.box(-1, 0, -1, 1, ht - 2, 1, K.TRUNK);
      const m1 = R() < 0.5 ? K.EVER : K.DGREEN, tiers = 6;
      for (let t = 0; t < tiers; ++t) {
        const f = 1 - t / tiers, r = Math.max(1, Math.round(rc * f)), y0 = 4 + Math.round(t * (ht - 6) / tiers), y1 = 4 + Math.round((t + 1) * (ht - 6) / tiers);
        oct(M, 0, 0, r, y0, y1, t & 1 ? K.DGREEN : m1);
      }
      M.box(-1, ht - 3, -1, 1, ht + 1, 1, m1);
    } else if (kind === 'hedge') {
      ht = 12 + Math.floor(R() * 8); rc = 5 + Math.floor(R() * 3);
      M = new VM(2 * rc + 4, ht + 2, 2 * rc + 4, rc + 2, rc + 2);
      M.box(0, 0, 0, 1, 4, 1, K.TRUNK);
      oct(M, 0, 0, rc, 2, ht - 3, R() < 0.5 ? K.LEAF_D : K.SHUT_G);
      oct(M, Math.round((R() - 0.5) * 3), 0, Math.max(2, rc - 2), ht - 3, ht, K.LEAF);
    } else {                                                   // broad deciduous (oak / maple)
      ht = 38 + Math.floor(R() * 18); rc = 11 + Math.floor(R() * 6);
      M = new VM(2 * rc + 6, ht + 2, 2 * rc + 6, rc + 3, rc + 3);
      const base = Math.round(ht * 0.32), lo = [K.LEAF_D, K.DGREEN, K.SHUT_G][vr % 3], hi = [K.LEAF, K.AWN_G, K.SGREEN][vr % 3];
      M.box(-1, 0, -1, 1, Math.round(ht * 0.7), 1, K.TRUNK);
      oct(M, 0, 0, Math.round(rc * 0.85), base, base + Math.round((ht - base) * 0.4), lo);
      const a0 = R() * 6.28;
      for (let i = 0; i < 3; ++i) {
        const an = a0 + i * 2.09, rr = Math.round(rc * 0.5), d = rc - rr;
        oct(M, Math.round(Math.cos(an) * d), Math.round(Math.sin(an) * d), rr, base + Math.round((ht - base) * 0.3), base + Math.round((ht - base) * 0.75), i & 1 ? lo : hi);
      }
      oct(M, 0, 0, Math.round(rc * 0.55), base + Math.round((ht - base) * 0.6), ht, hi);
    }
    return { mesh: C.meshVoxels3D(M), rc: rc * BV, h: ht * BV };
  });
}
// farm buildings (25 cm voxels), +z = front (towards the road)
function farmModel(C, kind, vr) {
  return cached('f' + kind + vr, () => {
    const VM = (L.VoxModel() || C.VoxModel);
    let M;
    if (kind === 'house') {                                    // two-storey white farmhouse, gable roof, porch
      const W = 36, D = 28, H = 24;
      M = new VM(W + 4, H + 16, D + 10, (W + 4) >> 1, (D + 10) >> 1);
      const x0 = -(W >> 1), z0 = -(D >> 1);
      M.box(x0, 0, z0, x0 + W, H, z0 + D, vr & 1 ? K.WHITE : K.CREAM);
      for (let k = 0; k < 14; ++k) M.box(x0 - 1, H + k, z0 - 1 + k, x0 + W + 1, H + k + 1, z0 + D + 1 - k, k < 13 ? K.ROOF : K.ROOF_D);
      M.box(x0 + 3, 0, z0 + D, x0 + W - 3, 1, z0 + D + 6, K.WOOD);                       // porch deck + roof
      M.box(x0 + 3, 11, z0 + D, x0 + W - 3, 12, z0 + D + 6, K.ROOF);
      for (const x of [x0 + 3, x0 + W - 4]) M.box(x, 1, z0 + D + 5, x + 1, 11, z0 + D + 6, K.TRIM);
      M.box(-2, 1, z0 + D, 2, 9, z0 + D + 1, K.DOOR);
      for (const x of [x0 + 5, x0 + 13, x0 + W - 17, x0 + W - 9]) for (const y of [4, 15]) M.box(x, y, z0 + D, x + 4, y + 5, z0 + D + 1, K.TRIM);
      M.box(x0 + W - 8, H, z0 + 6, x0 + W - 5, H + 12, z0 + 9, K.RED_D);                  // chimney
    } else if (kind === 'barn') {                              // red gambrel barn, white trim, big doors on the gable end
      const W = 48, D = 72, H = 20;
      M = new VM(W + 4, H + 26, D + 4, (W + 4) >> 1, (D + 4) >> 1);
      const x0 = -(W >> 1), z0 = -(D >> 1);
      M.box(x0, 0, z0, x0 + W, H, z0 + D, K.RED);
      // gambrel: steep lower slope, shallow upper slope (stepped boxes, full length)
      const prof = [[0, 0], [1, 3], [2, 6], [3, 9], [4, 11], [5, 13], [6, 15], [7, 18], [8, 21], [9, 24]];
      for (const [k, inset] of prof) { const y = H + k * 2; if (W / 2 - inset < 2) break; M.box(x0 + inset - 1, y, z0 - 1, x0 + W - inset + 1, y + 2, z0 + D + 1, K.ROOF_D); }
      for (const z of [z0 + D, z0 - 1]) {
        M.box(-8, 0, z, 8, 16, z + 1, K.RED_D);
        M.box(-8, 15, z, 8, 16, z + 1, K.WHITE); M.box(-8, 0, z, -7, 16, z + 1, K.WHITE); M.box(7, 0, z, 8, 16, z + 1, K.WHITE);
        M.box(-3, 24, z, 3, 30, z + 1, K.WHITE);
      }
    } else if (kind === 'silo') {                              // concrete stave silo with a steel dome
      const r = 7 + vr, H = 56 + vr * 8;
      M = new VM(2 * r + 4, H + 8, 2 * r + 4, r + 2, r + 2);
      for (let z = -r; z <= r; ++z) for (let x = -r; x <= r; ++x) if (x * x + z * z <= r * r) M.box(x, 0, z, x + 1, H, z + 1, K.CONC);
      for (let k = 0; k < 6; ++k) { const rr = Math.round(r * Math.cos(k / 6 * 1.5)); for (let z = -rr; z <= rr; ++z) for (let x = -rr; x <= rr; ++x) if (x * x + z * z <= rr * rr) M.box(x, H + k, z, x + 1, H + k + 1, z + 1, K.STEEL); }
    } else {                                                   // open equipment shed: steel roof on posts
      const W = 40, D = 24;
      M = new VM(W + 2, 22, D + 2, (W + 2) >> 1, (D + 2) >> 1);
      const x0 = -(W >> 1), z0 = -(D >> 1);
      M.box(x0, 0, z0, x0 + W, 16, z0 + 2, K.WOOD);
      for (let x = x0; x < x0 + W; x += 10) M.box(x, 0, z0 + D - 2, x + 2, 16, z0 + D, K.WOOD);
      M.box(x0 - 1, 16, z0 - 1, x0 + W + 1, 18, z0 + D + 1, K.STEEL);
    }
    return { mesh: C.meshVoxels3D(M) };
  });
}
// ------------------------------------------------------------------------------------------------ farm buildings v2
// Voxel-miniature farm buildings (r21, APPROVED by the owner 2026-11-30, docs/ASSET_APPROVALS.md): same 25 cm building
// voxel (L.BV) and building palette (city_arch BM ids) as the town houses. ON by default (the bake uses them); the old
// box models for comparison: CityArch.lib.farmV2 = false, TTZ_FARM_V2=0 in the bake's environment, or ?farm2=0 on a page.
//  - barn: board-and-batten red walls on a concrete plinth, white corner boards / eave frieze / rake fascia, gambrel
//    roof (steep lower, shallow upper slope) with two louvred cupolas, big X-braced sliding doors on both gable ends
//    under a steel track, a hay door with a hood and hoist beam (bales showing), four-pane side windows;
//  - farmhouse: two storeys of lap siding (4 colourways), corner boards, framed sash windows with sills (shutters on
//    some), gable roof with a brick chimney and an attic window, full-width front porch (deck with lattice skirt,
//    posts, rails, shed roof, steps up to the door);
//  - shed: timber equipment shed: vertical plank walls with battens, low gable roof in corrugated metal, two open bays
//    (hay bales / a log pile inside) and a doored bay with Z-braced plank doors.
const FM = { WALL_RED: 96, BATTEN_RED: 95, DOOR_RED: 95, WHITE: 64, TRIM: 84, CONC: 109, ROOF: 93, ROOF2: 110, METAL: 99, SEAM: 151,
  STEEL: 156, GLASS: 86, GLASS_D: 147, HAY: 204, PLANK: 100, PLANK2: 136, PLANK_D: 94, STONE: 75, BRICK: 71, BRICK_D: 72, CAP: 74,
  LATTICE: 85, LOUVER: 151 };
const H2f = (a, b, c) => { let h = (Math.imul(a | 0, 374761393) + Math.imul(b | 0, 668265263) + Math.imul(c | 0, 2246822519)) | 0; h = Math.imul(h ^ (h >>> 13), 1274126177); return ((h ^ (h >>> 16)) >>> 0) / 4294967296; };
// darker siding-course companion of a building colour (city_arch registers them from 113 on), else m itself
function shade(m) {
  const P = A.ARCH_PALETTE || {}, c = P[m]; if (!c) return m;
  const t = c.map(v => Math.round(v * 0.9));
  for (let i = 113; i < 126; ++i) { const p = P[i]; if (p && p[0] === t[0] && p[1] === t[1] && p[2] === t[2]) return i; }
  return m;
}
// voxel access in model coordinates (origin column ox / oz)
const vIdx = (M, x, y, z) => { const X = x + M.ox, Z = z + M.oz; return X < 0 || Z < 0 || y < 0 || X >= M.w || Z >= M.d || y >= M.h ? -1 : (y * M.d + Z) * M.w + X; };
const vGet = (M, x, y, z) => { const i = vIdx(M, x, y, z); return i < 0 ? -1 : M.v[i] - 1; };
const vSet = (M, x, y, z, m) => { const i = vIdx(M, x, y, z); if (i >= 0) M.v[i] = m < 0 ? 0 : m + 1; };
const vPaint = (M, x, y, z, m) => { const i = vIdx(M, x, y, z); if (i >= 0 && M.v[i]) M.v[i] = m + 1; };
// a face of the rect x0..x1 / z0..z1: u runs left to right seen from outside, d = 0 the outer wall layer, d < 0 out
function face(r, s) {
  if (s === 'f') return { len: r.x1 - r.x0, p: (u, d) => [r.x0 + u, r.z1 - 1 - d] };            // +z (front)
  if (s === 'b') return { len: r.x1 - r.x0, p: (u, d) => [r.x1 - 1 - u, r.z0 + d] };            // -z
  if (s === 'r') return { len: r.z1 - r.z0, p: (u, d) => [r.x1 - 1 - d, r.z1 - 1 - u] };        // +x
  return { len: r.z1 - r.z0, p: (u, d) => [r.x0 + d, r.z0 + u] };                               // -x
}
function fbox(M, f, u0, u1, y0, y1, d0, d1, m, paint) {
  for (let d = d0; d < d1; ++d) for (let u = u0; u < u1; ++u) { const p = f.p(u, d); for (let y = y0; y < y1; ++y) paint ? vPaint(M, p[0], y, p[1], m) : vSet(M, p[0], y, p[1], m); }
}
// framed window: casing ring flush (painted), glazing one voxel in, sash rail, sill one out; opts: cross (4 panes),
// shut (shutter material), trim, glass
function fwin(M, f, u, y, w, h, o) {
  o = o || {};
  const tr = o.trim === undefined ? FM.TRIM : o.trim;
  if (o.proud) { fbox(M, f, u - 1, u + w + 1, y - 1, y + h + 1, -1, 0, tr); fbox(M, f, u - 1, u + w + 1, y - 1, y + h + 1, 0, 1, tr, true); }
  else fbox(M, f, u - 1, u + w + 1, y - 1, y + h + 1, 0, 1, tr, true);
  fbox(M, f, u, u + w, y, y + h, o.proud ? -1 : 0, 1, -1);
  fbox(M, f, u, u + w, y, y + h, 1, 2, o.glass === undefined ? FM.GLASS : o.glass);
  if (o.cross) { fbox(M, f, u + (w >> 1), u + (w >> 1) + 1, y, y + h, 1, 2, tr); fbox(M, f, u, u + w, y + (h >> 1), y + (h >> 1) + 1, 1, 2, tr); }
  else if (h >= 5) fbox(M, f, u, u + w, y + (h >> 1), y + (h >> 1) + 1, 1, 2, tr);
  if (o.sill !== false) fbox(M, f, u - 1, u + w + 1, y - 1, y, o.proud ? -2 : -1, o.proud ? -1 : 0, tr);
  if (o.shut !== undefined) { fbox(M, f, u - 2, u - 1, y, y + h, -1, 0, o.shut); fbox(M, f, u + w + 1, u + w + 2, y, y + h, -1, 0, o.shut); }
}
// gable / gambrel roof as a voxel height field over the rect r with the ridge along x ('x') or z ('z'):
// rise(d) for d voxels in from the eave line (d < 0 over the overhang); t skin layers; fill: gable fill material fn
function roofField(M, r, wallTop, ridge, rise, t, ov, mat, fill) {
  const ovS = ov.s, ovE = ov.e;                      // overhang beyond the eave walls / beyond the gable ends
  const along = ridge === 'x';
  const a0 = along ? r.z0 : r.x0, a1 = along ? r.z1 : r.x1, e0 = along ? r.x0 : r.z0, e1 = along ? r.x1 : r.z1;
  const hs = (d) => wallTop + t + Math.floor(rise(d) + 1e-6);
  for (let a = a0 - ovS; a < a1 + ovS; ++a) for (let e = e0 - ovE; e < e1 + ovE; ++e) {
    const d = Math.min(a - a0, a1 - 1 - a), h = hs(d), x = along ? e : a, z = along ? a : e;
    const inside = a >= a0 && a < a1 && e >= e0 && e < e1;
    for (let y = inside ? wallTop : h - t; y < h; ++y) vSet(M, x, y, z, y >= h - t ? (typeof mat === 'function' ? mat(x, y, z, d) : mat) : fill(x, y, z));
  }
  return hs;
}

function barnV2(VM) {
  const W = 48, D = 72, H = 20, ov = 1, X0 = -(W >> 1), Z0 = -(D >> 1), r = { x0: X0, x1: X0 + W, z0: Z0, z1: Z0 + D };
  const M = new VM(W + 2 * ov + 2, 64, D + 2 * ov + 10, (W >> 1) + ov + 1, (D >> 1) + ov + 5);
  M.box(r.x0, 0, r.z0, r.x1, H, r.z1, FM.WALL_RED);
  // gambrel: steep lower slope (1.6) for 8 voxels in, then shallow (0.55) to the ridge; 2-voxel skin
  const rise = (d) => d < 8 ? d * 1.6 : 12.8 + (d - 8) * 0.55;
  const roofM = (x, y, z, d) => d < 0 ? FM.WHITE : (d === 7 || d === 8) && y % 2 ? FM.ROOF2 : FM.ROOF;
  const hs = roofField(M, r, H, 'z', rise, 2, { s: ov, e: ov }, roofM, () => FM.WALL_RED);
  for (const z of [r.z0 - ov, r.z1 + ov - 1]) for (let x = r.x0 - ov; x < r.x1 + ov; ++x) {          // rake fascia (white, under the skin top)
    const d = Math.min(x - r.x0, r.x1 - 1 - x), h = hs(d); vSet(M, x, h - 2, z, FM.WHITE);
  }
  const ridgeY = hs((W >> 1) - 1);
  // board-and-batten (every third board a batten), plinth, white corner boards and eave frieze
  for (let y = 0; y < ridgeY; ++y) {
    for (let x = r.x0; x < r.x1; ++x) for (const z of [r.z0, r.z1 - 1]) if (vGet(M, x, y, z) === FM.WALL_RED && (x - r.x0) % 3 === 1) vSet(M, x, y, z, FM.BATTEN_RED);
    for (let z = r.z0; z < r.z1; ++z) for (const x of [r.x0, r.x1 - 1]) if (vGet(M, x, y, z) === FM.WALL_RED && (z - r.z0) % 3 === 1) vSet(M, x, y, z, FM.BATTEN_RED);
  }
  for (const s of 'fblr') {
    const f = face(r, s);
    fbox(M, f, 0, f.len, 0, 2, 0, 1, FM.CONC, true);
    fbox(M, f, 0, 2, 2, H, 0, 1, FM.WHITE, true); fbox(M, f, f.len - 2, f.len, 2, H, 0, 1, FM.WHITE, true);
    if (s === 'l' || s === 'r') fbox(M, f, 0, f.len, H - 1, H, 0, 1, FM.WHITE, true);
  }
  // gable ends: big double sliding doors (X-braced, white frames, proud by one), steel track, hay door / loft window
  for (const s of ['f', 'b']) {
    const f = face(r, s), c = f.len >> 1, dw = 10, dh = 16;
    fbox(M, f, c - 2 * dw - 1, c + 2 * dw + 1, dh + 1, dh + 2, -1, 0, FM.STEEL);                   // track
    for (const u0 of [c - dw, c]) {
      fbox(M, f, u0, u0 + dw, 0, dh, 0, 1, FM.DOOR_RED);
      fbox(M, f, u0, u0 + dw, 0, dh, -1, 0, -1);
      // frame
      fbox(M, f, u0, u0 + dw, dh - 1, dh, -1, 0, FM.WHITE); fbox(M, f, u0, u0 + dw, 0, 1, -1, 0, FM.WHITE);
      fbox(M, f, u0, u0 + 1, 0, dh, -1, 0, FM.WHITE); fbox(M, f, u0 + dw - 1, u0 + dw, 0, dh, -1, 0, FM.WHITE);
      // one big X brace over the leaf (stepped one row at a time, so the strokes stay unbroken)
      for (let y = 1; y < dh - 1; ++y) {
        const t = (y - 1) / (dh - 3), ua = u0 + 1 + Math.round(t * (dw - 3)), ub = u0 + dw - 2 - Math.round(t * (dw - 3));
        fbox(M, f, ua, ua + 1, y, y + 1, -1, 0, FM.WHITE); fbox(M, f, ub, ub + 1, y, y + 1, -1, 0, FM.WHITE);
      }
    }
    if (s === 'f') {                                                                                   // hay door + hood + hoist beam
      const hy = 24, hh = 9, hw = 8;
      fbox(M, f, c - hw / 2 - 1, c + hw / 2 + 1, hy - 1, hy + hh + 1, -1, 0, FM.WHITE);
      fbox(M, f, c - hw / 2, c + hw / 2, hy, hy + hh, -1, 1, -1);
      fbox(M, f, c - hw / 2, c + hw / 2, hy, hy + hh, 1, 2, FM.STEEL);
      fbox(M, f, c - hw / 2, c + hw / 2, hy, hy + 4, 1, 2, FM.HAY);
      fbox(M, f, c - hw / 2 + 1, c + hw / 2 - 1, hy + 4, hy + 6, 1, 2, FM.HAY);
      const top = hy + hh + 1;
      fbox(M, f, c - hw / 2 - 2, c + hw / 2 + 2, top, top + 1, -4, 0, FM.ROOF);                       // hood
      fbox(M, f, c - hw / 2 - 1, c + hw / 2 + 1, top + 1, top + 2, -4, 0, FM.ROOF);
      fbox(M, f, c - hw / 2 - 2, c + hw / 2 + 2, top - 1, top, -4, -3, FM.WHITE);
      fbox(M, f, c - 1, c + 1, top - 2, top - 1, -5, 0, FM.PLANK);                                     // hoist beam
      fbox(M, f, c - 1, c, top - 6, top - 2, -5, -4, FM.STEEL);                                        // pulley rope
    } else fwin(M, f, c - 3, 27, 6, 6, { cross: true, trim: FM.WHITE, proud: true });
  }
  // four-pane windows along the sides
  for (const s of ['l', 'r']) { const f = face(r, s); for (const u of [8, 24, 43, 59]) fwin(M, f, u, 9, 5, 5, { cross: true, trim: FM.WHITE, proud: true, glass: FM.GLASS_D }); }
  // cupolas on the ridge: white louvred box, pyramid cap, weathervane on the first
  for (const [zc, vane] of [[-16, true], [16, false]]) {
    const y0 = ridgeY - 3, y1 = ridgeY + 5;
    M.box(-3, y0, zc - 3, 3, y1, zc + 3, FM.WHITE);
    for (let y = y0 + 4; y < y1 - 1; ++y) for (let k = -2; k < 2; ++k) if (y % 2) { vSet(M, k, y, zc - 3, FM.LOUVER); vSet(M, k, y, zc + 2, FM.LOUVER); vSet(M, -3, y, zc + k, FM.LOUVER); vSet(M, 2, y, zc + k, FM.LOUVER); }
    for (let k = 0; k < 4; ++k) M.box(-4 + k, y1 + k, zc - 4 + k, 4 - k, y1 + k + 1, zc + 4 - k, k ? FM.ROOF : FM.ROOF2);
    if (vane) { M.box(0, y1 + 4, zc, 1, y1 + 8, zc + 1, FM.STEEL); M.box(-2, y1 + 7, zc, 2, y1 + 8, zc + 1, FM.STEEL); }
  }
  return M;
}

function houseV2(VM, vr) {
  const CW = [
    { wall: 77, trim: 84, door: 95, shut: 104, roof: 110 },        // white, black shutters, red door, slate roof
    { wall: 83, trim: 84, door: 105, shut: null, roof: 93 },       // farmhouse yellow, navy door, grey roof
    { wall: 77, trim: 84, door: 103, shut: 103, roof: 94 },        // white, green shutters, brown roof
    { wall: 81, trim: 84, door: 105, shut: 103, roof: 110 }        // cream, green shutters, slate roof
  ][vr & 3];
  const wall2 = shade(CW.wall);
  const W = 36, D = 28, H = 24, X0 = -(W >> 1), Z0 = -(D >> 1), r = { x0: X0, x1: X0 + W, z0: Z0, z1: Z0 + D };
  const PD = 7, ST = 3;                                            // porch depth, steps
  const M = new VM(W + 6, 50, D + 2 * (PD + ST) + 4, (W >> 1) + 3, (D >> 1) + PD + ST + 2);
  M.box(r.x0, 0, r.z0, r.x1, H, r.z1, CW.wall);
  // lap siding: alternate courses a shade darker
  const lap = (x, y) => (y % 2 ? wall2 : CW.wall);
  const rise = (d) => d * 0.8;
  const hs = roofField(M, r, H, 'x', rise, 1, { s: 2, e: 1 }, (x, y, z, d) => d < 0 && (z === r.z0 - 2 || z === r.z1 + 1) ? CW.trim : CW.roof, (x, y) => lap(x, y));
  for (const s of 'fblr') {
    const f = face(r, s);
    for (let u = 0; u < f.len; ++u) for (let y = 3; y < 50; ++y) { const p = f.p(u, 0); const m = vGet(M, p[0], y, p[1]); if (m === CW.wall || m === wall2) vSet(M, p[0], y, p[1], lap(u, y)); }
    fbox(M, f, 0, f.len, 0, 3, 0, 1, FM.STONE, true);                                                 // stone foundation
    fbox(M, f, 0, 1, 3, H, 0, 1, CW.trim, true); fbox(M, f, f.len - 1, f.len, 3, H, 0, 1, CW.trim, true);   // corner boards
    if (s === 'f' || s === 'b') fbox(M, f, 0, f.len, H - 1, H, 0, 1, CW.trim, true);                  // frieze under the eaves
  }
  // rake boards on the gable ends (the end-overhang column one under the skin)
  for (const x of [r.x0 - 1, r.x1]) for (let z = r.z0 - 2; z < r.z1 + 2; ++z) { const d = Math.min(z - r.z0, r.z1 - 1 - z), h = hs(d); vSet(M, x, h - 2, z, CW.trim); }
  const sh = CW.shut === null ? undefined : CW.shut, wo = (o) => Object.assign({ trim: CW.trim, shut: sh, glass: undefined }, o);
  const glass = (k, y) => (H2f(vr + 7, k, y) < 0.3 ? 87 : 86);
  let k = 0;
  // front: 4 + door below, 5 above
  const ff = face(r, 'f');
  for (const u of [6, 26]) fwin(M, ff, u, 5, 4, 6, wo({ glass: glass(++k, 1) }));
  for (const u of [6, 16, 26]) fwin(M, ff, u, 15, 4, 6, wo({ glass: glass(++k, 2) }));
  fbox(M, ff, 15, 21, 3, 13, 0, 1, CW.trim, true); fbox(M, ff, 16, 20, 3, 12, 0, 1, -1); fbox(M, ff, 16, 20, 3, 12, 1, 2, CW.door);
  fbox(M, ff, 17, 19, 9, 11, 1, 2, FM.GLASS);
  // back: windows and a back door
  const fb = face(r, 'b');
  for (const u of [6, 26]) fwin(M, fb, u, 5, 4, 6, wo({ glass: glass(++k, 3) }));
  for (const u of [6, 16, 26]) fwin(M, fb, u, 15, 4, 6, wo({ glass: glass(++k, 4) }));
  fbox(M, fb, 15, 21, 3, 13, 0, 1, CW.trim, true); fbox(M, fb, 16, 20, 3, 12, 0, 1, -1); fbox(M, fb, 16, 20, 3, 12, 1, 2, CW.door);
  // gable ends: two windows per floor and an attic window
  for (const s of ['l', 'r']) {
    const f = face(r, s);
    for (const u of [6, 18]) { fwin(M, f, u, 5, 4, 6, wo({ glass: glass(++k, 5) })); fwin(M, f, u, 15, 4, 6, wo({ glass: glass(++k, 6) })); }
    fwin(M, f, 12, 27, 4, 4, { trim: CW.trim, cross: true, glass: glass(++k, 7) });
  }
  // brick chimney through the roof, behind the ridge on the right
  const cx0 = r.x1 - 9, ridgeY = hs((D >> 1) - 1);
  M.box(cx0, H - 2, -4, cx0 + 4, ridgeY + 4, -1, FM.BRICK);
  for (let y = H; y < ridgeY + 4; ++y) if (y % 3 === 0) for (let x = cx0; x < cx0 + 4; ++x) { vSet(M, x, y, -4, FM.BRICK_D); vSet(M, x, y, -2, FM.BRICK_D); }
  M.box(cx0 - 1, ridgeY + 4, -5, cx0 + 5, ridgeY + 5, 0, FM.CAP);
  M.box(cx0 + 1, ridgeY + 4, -3, cx0 + 3, ridgeY + 5, -2, FM.STEEL);
  // front porch: deck (lattice skirt), posts, rails, beam, shed roof, steps
  const pz0 = r.z1, pz1 = r.z1 + PD, px0 = r.x0 + 2, px1 = r.x1 - 2;
  M.box(px0, 0, pz0, px1, 3, pz1, FM.PLANK);
  const lat = (a, y) => ((a + y) % 2 ? FM.PLANK_D : FM.PLANK);                                      // lattice skirt
  for (let x = px0; x < px1; ++x) for (let y = 0; y < 2; ++y) vSet(M, x, y, pz1 - 1, lat(x, y));
  for (let z = pz0; z < pz1; ++z) for (let y = 0; y < 2; ++y) { vSet(M, px0, y, z, lat(z, y)); vSet(M, px1 - 1, y, z, lat(z, y)); }
  for (let x = px0; x < px1; ++x) vSet(M, x, 2, pz1 - 1, CW.trim);                                   // deck nosing
  const posts = [px0, px0 + 7, px1 - 8, px1 - 1];
  for (const x of posts) M.box(x, 3, pz1 - 1, x + 1, 12, pz1, CW.trim);
  M.box(px0, 3, pz0, px0 + 1, 12, pz0 + 1, CW.trim); M.box(px1 - 1, 3, pz0, px1, 12, pz0 + 1, CW.trim);
  M.box(px0, 11, pz1 - 1, px1, 12, pz1, CW.trim);                                                     // beam
  M.box(px0 - 1, 12, pz0, px1 + 1, 13, pz0 + 3, CW.roof);                                            // shed roof, two steps
  M.box(px0 - 1, 13, pz0, px1 + 1, 14, pz0 + 1, CW.roof);
  M.box(px0 - 1, 12, pz0 + 3, px1 + 1, 13, pz1 + 1, CW.roof);
  M.box(px0 - 1, 11, pz1, px1 + 1, 12, pz1 + 1, CW.trim);                                            // fascia
  const sx0 = -3, sx1 = 3;                                                                            // steps (centred on the door)
  const rails = (x0, x1, z0, z1) => { M.box(x0, 6, z0, x1, 7, z1, CW.trim); for (let z = z0; z < z1; ++z) for (let x = x0; x < x1; ++x) if ((x + z) % 2 === 0) M.box(x, 3, z, x + 1, 6, z + 1, CW.trim); };
  rails(px0 + 1, sx0, pz1 - 1, pz1); rails(sx1, px1 - 1, pz1 - 1, pz1);
  rails(px0, px0 + 1, pz0 + 1, pz1 - 1); rails(px1 - 1, px1, pz0 + 1, pz1 - 1);
  for (let i = 1; i < ST; ++i) M.box(sx0, 0, pz1 + i - 1, sx1, 3 - i, pz1 + i, FM.PLANK);
  M.box(sx0, 0, pz1 - 1, sx1, 3, pz1, FM.PLANK);
  return M;
}

function shedV2(VM, vr) {
  const W = 40, D = 24, H = 14, X0 = -(W >> 1), Z0 = -(D >> 1), r = { x0: X0, x1: X0 + W, z0: Z0, z1: Z0 + D };
  const M = new VM(W + 4, 30, D + 10, (W >> 1) + 2, (D >> 1) + 5);
  const plank = (x, y, z, u) => (u % 4 === 3 ? FM.PLANK_D : H2f(vr + 3, u, (y / 5) | 0) < 0.25 ? FM.PLANK2 : FM.PLANK);
  M.box(r.x0, 0, r.z0, r.x1, H, r.z1, FM.PLANK);
  M.box(r.x0 + 1, 0, r.z0 + 1, r.x1 - 1, H, r.z1 - 1, -1);                                         // hollow: walls one board thick
  const hs = roofField(M, r, H, 'x', (d) => d * 0.5, 1, { s: 2, e: 1 }, () => FM.METAL, (x, y, z) => plank(x, y, z, x - r.x0));
  // hollow attic too (the gable fill stays one board thick)
  for (let y = H; y < 30; ++y) for (let z = r.z0 + 1; z < r.z1 - 1; ++z) for (let x = r.x0 + 1; x < r.x1 - 1; ++x) { const d = Math.min(z - r.z0, r.z1 - 1 - z); if (y < hs(d) - 1) vSet(M, x, y, z, -1); }
  for (const s of 'fblr') {
    const f = face(r, s);
    for (let u = 0; u < f.len; ++u) for (let y = 0; y < 30; ++y) { const p = f.p(u, 0); const m = vGet(M, p[0], y, p[1]); if (m === FM.PLANK || m === FM.PLANK2 || m === FM.PLANK_D) vSet(M, p[0], y, p[1], plank(p[0], y, p[1], u)); }
    fbox(M, f, 0, 1, 0, H, 0, 1, FM.PLANK_D, true); fbox(M, f, f.len - 1, f.len, 0, H, 0, 1, FM.PLANK_D, true);
  }
  // front: posts split three bays; the left two open (header beam over them), the right one with Z-braced doors
  const ff = face(r, 'f'), bays = [[1, 13], [14, 26], [27, 39]];
  fbox(M, ff, 0, W, H - 2, H, 0, 1, FM.PLANK_D);
  for (const u of [0, 13, 26, 39]) fbox(M, ff, u, u + 1, 0, H, 0, 1, FM.PLANK_D);
  for (const [a, b] of bays.slice(0, 2)) fbox(M, ff, a, b, 0, H - 2, 0, 1, -1);
  const [da, db] = bays[2];
  for (let u = da; u < db; ++u) fbox(M, ff, u, u + 1, 0, H - 2, 0, 1, u % 2 ? FM.PLANK2 : FM.PLANK);
  const half = (db - da) >> 1;
  for (const u0 of [da, da + half]) {
    const w = u0 === da ? half : db - da - half;
    fbox(M, ff, u0, u0 + w, 1, 2, -1, 0, FM.PLANK_D); fbox(M, ff, u0, u0 + w, H - 4, H - 3, -1, 0, FM.PLANK_D); fbox(M, ff, u0, u0 + w, 6, 7, -1, 0, FM.PLANK_D);
    for (let y = 2; y < 6; ++y) { const u = u0 + Math.round((y - 2) * (w - 1) / 3); fbox(M, ff, u, u + 1, y, y + 1, -1, 0, FM.PLANK_D); }
    for (let y = 7; y < H - 4; ++y) { const u = u0 + Math.round((y - 7) * (w - 1) / (H - 12)); fbox(M, ff, u, u + 1, y, y + 1, -1, 0, FM.PLANK_D); }
  }
  fbox(M, ff, da + half - 1, da + half + 1, 7, 8, -2, -1, FM.STEEL);                                  // latch
  // inside: hay bales in the left bay, a log pile in the middle one
  for (const [x, y, z] of [[r.x0 + 2, 0, r.z0 + 2], [r.x0 + 7, 0, r.z0 + 2], [r.x0 + 2, 0, r.z0 + 7], [r.x0 + 4, 3, r.z0 + 3], [r.x0 + 2, 0, r.z0 + 12]]) M.box(x, y, z, x + 4, y + 3, z + 5, FM.HAY);
  for (let y = 0; y < 4; ++y) M.box(r.x0 + 15 + (y & 1), y, r.z0 + 2, r.x0 + 24 - (y & 1), y + 1, r.z0 + 6, y % 2 ? FM.PLANK2 : FM.PLANK_D);
  // a small window on each gable end
  for (const s of ['l', 'r']) fwin(M, face(r, s), 10, 6, 4, 4, { trim: FM.PLANK_D, cross: true, glass: FM.GLASS_D });
  return M;
}

function farmModelV2(C, kind, vr) {
  if (kind === 'silo') return farmModel(C, kind, vr);
  return cached('f2' + kind + vr, () => {
    const VM = (L.VoxModel() || C.VoxModel);
    const M = kind === 'house' ? houseV2(VM, vr) : kind === 'barn' ? barnV2(VM) : shedV2(VM, vr);
    return { mesh: C.meshVoxels3D(M) };
  });
}
const FARM_V2_DEFAULT = (() => {   // approved: on unless explicitly turned off (old models for side-by-side previews)
  try { if (typeof process !== 'undefined' && process.env && process.env.TTZ_FARM_V2 === '0') return false; } catch (e) { /* no process */ }
  try { if (self.location && self.location.search && new URLSearchParams(self.location.search).get('farm2') === '0') return false; } catch (e) { /* no page */ }
  return true;
})();
const farmV2On = () => (L.farmV2 !== undefined ? !!L.farmV2 : FARM_V2_DEFAULT);
// farmstead layout (shared by the kit and the preview): the parts of farm f as { kind, vr, a, b, dyaw, y } in the
// farm frame (a: along the road, b: towards it); same random draws as before
function farmsteadParts(C, f) {
  const R = C.mulberry32(f.seed ^ 0x6a5d);
  const side = R() < 0.5 ? 1 : -1;
  const out = [
    { kind: 'house', vr: f.seed & 3, a: side * 10, b: 9, y: -0.004, rel: true, dyaw: 0 },
    { kind: 'barn', vr: 0, a: -side * 6, b: -6, y: -0.006, rel: true, dyaw: Math.PI / 2 },
    { kind: 'silo', vr: f.seed % 3, a: -side * 19.5, b: -11, y: -0.005, rel: false, dyaw: 0 }
  ];
  if (R() < 0.6) out.push({ kind: 'silo', vr: (f.seed + 1) % 3, a: -side * 19.5, b: -2, y: -0.007, rel: false, dyaw: 0 });
  out.push({ kind: 'shed', vr: 0, a: side * 11, b: -10, y: -0.008, rel: true, dyaw: 0 });
  return out;
}
L.ruralFarm = { farmModel, farmModelV2, farmsteadParts, barnV2, houseV2, shedV2, BV, get on() { return farmV2On(); } };
function fenceModel(C) {                                       // 3 m post-and-rail section along +x (25 cm voxels)
  return cached('fence', () => {
    const M = new ((L.VoxModel() || C.VoxModel))(14, 6, 2, 0, 1);
    M.box(0, 0, 0, 1, 5, 1, K.WOOD);
    M.box(0, 2, 0, 12, 3, 1, K.WHITE); M.box(0, 4, 0, 12, 5, 1, K.WHITE);
    return { mesh: C.meshVoxels3D(M) };
  });
}

function ruralKit(K0) {
  const { PL, C, mb, hs, voxel } = K0, Ra = K0.R, net = PL && PL.net;
  if (!net || !net.plan || !C.ruralGround) return null;
  const t0 = Date.now(), q0 = mb.quads, PV = C.PV, seed = net.seed | 0, F = Ra.F;
  const rg = K0.region || net.bounds;
  const stats = { trees: 0, hedge: 0, fence: 0, farms: 0, quads: 0, ms: 0 };
  const quadW = (ax, ay, az, bx, by, bz, cx, cy, cz, dx, dy, dz, m, Nx, Ny, Nz) => {
    const v = voxel, y0 = hs;
    const Ax = ax / v, Ay = (y0 + ay) / v, Az = az / v, Bx = bx / v, By = (y0 + by) / v, Bz = bz / v;
    const Cx = cx / v, Cy = (y0 + cy) / v, Cz = cz / v, Dx = dx / v, Dy = (y0 + dy) / v, Dz = dz / v;
    const ux = Bx - Ax, uy = By - Ay, uz = Bz - Az, vx = Cx - Ax, vy = Cy - Ay, vz = Cz - Az;
    const crx = uy * vz - uz * vy, cry = uz * vx - ux * vz, crz = ux * vy - uy * vx;
    if (crx * Nx + cry * Ny + crz * Nz < 0) mb.quadN(Ax, Ay, Az, Dx, Dy, Dz, Cx, Cy, Cz, Bx, By, Bz, m, Nx, Ny, Nz);
    else mb.quadN(Ax, Ay, Az, Bx, By, Bz, Cx, Cy, Cz, Dx, Dy, Dz, m, Nx, Ny, Nz);
  };
  const put = (m, x, y, z, yaw, sh) => {
    const c = Math.cos(yaw), s = Math.sin(yaw), P = m.pos, fh = sh / PV;
    if (L.debugPlace) L.debugPlace({ kit: 'rural', mesh: m, map: (u, yy, v) => [x + (u * c - v * s) * fh, hs + y + yy * fh, z + (u * s + v * c) * fh] });
    const X = new Float64Array(4), Y = new Float64Array(4), Z = new Float64Array(4);
    for (let q = 0; q < m.quads; ++q) {
      const n = m.nrm[q * 4], o = q * 12;
      if (n === 5 && P[o + 1] === 0 && P[o + 4] === 0 && P[o + 7] === 0 && P[o + 10] === 0) continue;
      for (let i = 0; i < 4; ++i) { const u = P[o + i * 3] * fh, v = P[o + i * 3 + 2] * fh; X[i] = x + u * c - v * s; Y[i] = y + P[o + i * 3 + 1] * fh; Z[i] = z + u * s + v * c; }
      const N = NV[n];
      quadW(X[0], Y[0], Z[0], X[1], Y[1], Z[1], X[2], Y[2], Z[2], X[3], Y[3], Z[3], m.mat[q * 4], N[0] * c - N[2] * s, N[1], N[0] * s + N[2] * c);
    }
  };
  // sink slot: distinct among overlapping copies (spatial hash of placed copies, 16 m cells)
  const grid = new Map();
  const sink = (x, z, r, h) => {
    const taken = new Set(), gx = Math.floor(x / 16), gz = Math.floor(z / 16);
    for (let dz = -1; dz <= 1; ++dz) for (let dx = -1; dx <= 1; ++dx) for (const o of grid.get((gx + dx) + ',' + (gz + dz)) || []) if (Math.hypot(o[0] - x, o[1] - z) < r + o[2] + 0.3) taken.add(o[3]);
    const st = Math.floor(h * SLOTS.length) % SLOTS.length;
    const si = L.sinkPick(SLOTS, taken, st);
    const key = gx + ',' + gz; let a = grid.get(key); if (!a) grid.set(key, a = []); a.push([x, z, r, si]);
    return -SLOTS[si];
  };
  const o = {};
  const verge = (x, z) => { F.sample(x, z, o); return o.road < 0 || o.car > 900 ? 99 : o.car - o.sw; };
  const inR = (x, z) => x >= rg.x0 && x < rg.x1 && z >= rg.z0 && z < rg.z1;
  const farms = net.plan.farms.filter(f => inR(f.c[0], f.c[1]));
  const nearFarm = (x, z, m) => net.plan.farms.some(f => C.inFarm(f, x, z, m));
  // ---- farmsteads
  for (const f of farms) {
    const yaw = Math.atan2(-f.n[0], f.n[1]), model = farmV2On() ? farmModelV2 : farmModel;
    const at = (a, b) => [f.c[0] + f.n[1] * a + f.n[0] * b, f.c[1] - f.n[0] * a + f.n[1] * b];   // a: along the road, b: towards it
    for (const P of farmsteadParts(C, f)) { const p = at(P.a, P.b); put(model(C, P.kind, P.vr).mesh, p[0], P.y, p[1], P.rel ? yaw + P.dyaw : 0, BV); }
    stats.farms++;
  }
  // ---- woods: jittered 5.5 m grid (crowns 5.5-8.5 m across: a closed canopy), a third of them spruce / pine
  const S = 5.5;
  for (let gz = Math.floor(rg.z0 / S); gz * S < rg.z1; ++gz) for (let gx = Math.floor(rg.x0 / S); gx * S < rg.x1; ++gx) {
    const h1 = C.hash2(gx, gz, seed + 401), h2 = C.hash2(gx, gz, seed + 409), h3 = C.hash2(gx, gz, seed + 419);
    const x = (gx + 0.15 + 0.7 * h1) * S, z = (gz + 0.15 + 0.7 * h2) * S;
    if (!inR(x, z) || !C.isRural(net, x, z)) continue;
    const vg = verge(x, z);
    const g = C.ruralGround(net, x, z, vg);
    if (!g || g.kind !== 'forest' || vg < 4.5 || nearFarm(x, z, 6)) continue;
    const kind = h3 < 0.3 ? 'spruce' : 'broad', T = treeModel(C, kind, Math.floor(h3 * 97) % 5);
    if (vg < T.rc + 1.5) continue;
    put(T.mesh, x, sink(x, z, T.rc, h1), z, h2 * 6.283, BV); stats.trees++;
  }
  // ---- tree lines along the rural roads: a jittered 9 m grid, kept where the point falls 5-7.5 m from the
  // carriageway (just past the verge), on field / pasture / headland ground; gaps by hash so rows read as planted lines
  const SR = 9;
  for (let gz = Math.floor(rg.z0 / SR); gz * SR < rg.z1; ++gz) for (let gx = Math.floor(rg.x0 / SR); gx * SR < rg.x1; ++gx) {
    const h1 = C.hash2(gx, gz, seed + 461), h2 = C.hash2(gx, gz, seed + 467), h3 = C.hash2(gx, gz, seed + 479);
    if (h3 > 0.6) continue;
    const x = (gx + 0.1 + 0.8 * h1) * SR, z = (gz + 0.1 + 0.8 * h2) * SR;
    if (!inR(x, z) || !C.isRural(net, x, z)) continue;
    const vg = verge(x, z);
    if (vg < 5 || vg > 7.5 || nearFarm(x, z, 8)) continue;
    const g = C.ruralGround(net, x, z, vg);
    if (!g || !['field', 'pasture', 'headland', 'verge'].includes(g.kind) || C.waterSD(net, x, z) > -8) continue;
    const T = treeModel(C, h3 < 0.12 ? 'spruce' : h3 < 0.3 ? 'hedge' : 'broad', Math.floor(h3 * 97) % 5);
    if (vg < T.rc + 1.2) continue;
    put(T.mesh, x, sink(x, z, T.rc, h1), z, h2 * 6.283, BV); stats.roadTrees = (stats.roadTrees || 0) + 1;
  }
  // ---- the valley corridor's green strip (city_core ruralGround kind 'park': 14 m of park lawn where the railway
  // was): one row of broad trees down its centre line every 10 m (hash jitter along it, a few gaps, the odd smaller
  // bushy tree), clear of the crossing roads, the water and the farmyards
  if (C.corridorPoints) for (const c of C.corridorPoints(net, rg.x0, rg.z0, rg.x1, rg.z1, 10, (k) => (C.hash2(k, 0, seed + 491) - 0.5) * 2.4)) {
    const h2 = C.hash2(c.k, 1, seed + 491), h3 = C.hash2(c.k, 2, seed + 491);
    if (h3 > 0.88 || nearFarm(c.x, c.z, 8) || C.waterSD(net, c.x, c.z) > -8) continue;
    const g = C.ruralGround(net, c.x, c.z, 99);
    if (!g || g.kind !== 'park') continue;
    const T = treeModel(C, h3 < 0.15 ? 'hedge' : 'broad', Math.floor(h3 * 97) % 5);
    if (verge(c.x, c.z) < T.rc + 1.5) continue;
    put(T.mesh, c.x, sink(c.x, c.z, T.rc, h2), c.z, h2 * 6.283, BV); stats.greenway = (stats.greenway || 0) + 1;
  }
  // ---- parcel boundaries: hedgerows / pasture fences (3 m steps along each boundary line, deduplicated by key)
  const seen = new Set();
  const edgeAt = (x, z, alongX) => {                  // a point on a boundary line; alongX: the line runs along x
    const key = Math.round(x * 2) + ',' + Math.round(z * 2) + (alongX ? 'x' : 'z');
    if (seen.has(key)) return; seen.add(key);
    if (!inR(x, z) || !C.isRural(net, x, z)) return;
    const vg = verge(x, z); if (vg < 4) return;
    const e = 1.0, n = alongX ? [0, e] : [e, 0];
    const ga = C.ruralGround(net, x - n[0] * 2.5, z - n[1] * 2.5, 99), gb = C.ruralGround(net, x + n[0] * 2.5, z + n[1] * 2.5, 99);
    if (!ga || !gb || !ga.p || !gb.p || ga.kind === 'forest' || gb.kind === 'forest' || ['water', 'shore', 'farmyard'].includes(ga.kind) || ['water', 'shore', 'farmyard'].includes(gb.kind)) return;
    if (nearFarm(x, z, 4)) return;
    const hedge = Math.min(ga.p.hedge, gb.p.hedge) < 0.3, past = ga.kind === 'pasture' || gb.kind === 'pasture';
    const hk = C.hash2(Math.round(x), Math.round(z), seed + 431);
    if (hedge) {
      if (((alongX ? x : z) / 3 | 0) % 2) return;
      const T = treeModel(C, hk < 0.15 ? 'broad' : 'hedge', Math.floor(hk * 89) % 5);
      if (vg < T.rc + 1) return;
      put(T.mesh, x, sink(x, z, T.rc, hk), z, hk * 6.283, BV); stats.hedge++;
    } else if (past) {
      put(fenceModel(C).mesh, x, -0.002 - 0.004 * ((alongX ? x : z) / 3 & 1), z, alongX ? 0 : -Math.PI / 2, BV); stats.fence++;
    }
  };
  const step = 3;
  for (let z = Math.floor(rg.z0 / step) * step; z < rg.z1; z += step) for (let x = Math.floor(rg.x0 / step) * step; x < rg.x1; x += step) {
    if (!C.isRural(net, x, z)) continue;
    const p = C.ruralParcel(net, x, z);
    if (p.x1 - x < step) edgeAt(p.x1, Math.round(z / 3) * 3, false);
    if (p.z1 - z < step) edgeAt(Math.round(x / 3) * 3, p.z1, true);
  }
  stats.quads = mb.quads - q0; stats.ms = Date.now() - t0;
  return stats;
}
L.ruralKit = ruralKit;
})();
