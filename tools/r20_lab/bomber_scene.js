// R20 Lab content module 3 (preview only, PENDING OWNER REVIEW): Abilities tab -> Bombardment / Flame bombardment.
// A city block mock, the target-marking UI, the bomber's run over the block, HE and incendiary FX. The FX are JS ports
// of the engine's own: the blast / burning-wreck density fields of shaders/include/fx_volume.glsl + fx_volume_frag.glsl
// and the flamer's ground-fire pools (poolDensity), sampled at the centres of a world-aligned 0.25 m voxel grid.
// Everything in the run is a pure function of the run time T (scrub-safe: window.__bomb.setT(t)).
{
registerVehicleModel("bomber", buildBomber()); registerVehicleModel("bomb_he", buildBomb("he")); registerVehicleModel("bomb_incendiary", buildBomb("incendiary"));
if (!ALL.bmb_humvee) registerVehicleModel("bmb_humvee", ALL.gun_humvee_0 ? Object.assign({}, ALL.gun_humvee_0) : buildHumvee({ damage: 0 }));
const BM = { V: 32, Z0: -150, K: 0.8, G: 9.8, N: 10, STRIP: [-18, 18], STRIP_W: 9, CEIL: 30, CLEAR: 3.5, HALF: BOMBER.SPAN / 2 + 1, CANYON: 19,
             BELLY: -BOMBER.BELLY, COST: { he: 600, fire: 750 }, COOL: { he: 120, fire: 150 }, RUN_END: 10, S_HE: 1.6, S_INC: 0.8, POOL_R: 3.4,
             APRON: [0, -108] };
// city block: [x0, x1, z0, z1, height, facade]; the avenue runs N-S (along Z), kerb-to-kerb 12 m, facade-to-facade 19 m
const BLD = [
  [-21, -9.5, -48, -30, 10.5, "#8c7f6e"], [-19, -9.5, -28, -12, 16.5, "#6f7378"], [-20, -9.5, -10, 8, 7.5, "#9a8b78"], [-22, -9.5, 10, 26, 13.5, "#7a6a5c"], [-18, -9.5, 28, 46, 9, "#858a80"],
  [9.5, 20, -46, -28, 12, "#a39a88"], [9.5, 18, -26, -6, 6, "#6b6460"], [9.5, 19, -4, 14, 18, "#7d8590"], [9.5, 21, 16, 40, 10.5, "#8a7a6a"],
  [24, 38, -8, 8, 34, "#5f666e"], [-36, -24, -12, 6, 22, "#77705f"],
];
const hh = (i, j) => { const s = Math.sin(i * 12.9898 + j * 78.233) * 43758.5453; return s - Math.floor(s); };
const sm = x => x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x);
const CC = hex => new THREE.Color(hex).convertSRGBToLinear();
const softp = (u, w) => w * Math.log(1 + Math.exp(u / w));

function runCheck(heading) {   // straight run over the block at one altitude: roofline in the corridor + clearance; refuse above the ceiling
  let maxH = 0, lim = -1;
  BLD.forEach((b, i) => {
    const hit = heading === "ns" ? (b[0] < BM.HALF && b[1] > -BM.HALF && b[3] > -70 && b[2] < 60) : (b[2] < BM.HALF && b[3] > -BM.HALF && b[1] > -70 && b[0] < 60);
    if (hit && b[4] > maxH) { maxH = b[4]; lim = i; }
  });
  const alt = maxH + BM.CLEAR + BM.BELLY;   // altitude of the wing centre; the belly clears the roofline by CLEAR
  return { maxH, lim, alt, ok: alt <= BM.CEIL };
}
const S = { T: -2.5, running: false, plan: null };
const yOf = z => S.plan.alt + 0.25 * softp(-60 - z, 6) + 0.35 * softp(z - 45, 6);
function planRun() {   // release points from the drop ballistics (gravity + horizontal drag) so the stick lands on the strip
  const A = runCheck("ns").alt, P = { alt: A, bombs: [] }, dy = BOMBER.BAY_DROP[0][1];
  S.plan = P;
  for (let i = 0; i < BM.N; i++) {
    const side = i % 2 ? 1 : -1, lz = BM.STRIP[0] + (BM.STRIP[1] - BM.STRIP[0]) * i / (BM.N - 1), lx = side * 2.4 + (hh(i, 3) - 0.5) * 0.8, bx = side * BOMBER.BAY_DROP[0][0];
    let zr = lz - 30, tf = 2, y0 = A;
    for (let it = 0; it < 4; it++) { y0 = yOf(zr) + dy; tf = Math.sqrt(2 * y0 / BM.G); zr = lz - BM.V * (1 - Math.exp(-BM.K * tf)) / BM.K; }
    const tr = (zr - BM.Z0) / BM.V;
    P.bombs.push({ i, bx, y0, zr, tr, tf, tl: tr + tf, lx, lz, vx: (lx - bx) / tf });
  }
  P.tOpen = P.bombs[0].tr - 1.2; P.tClose = P.bombs[BM.N - 1].tr + 0.8;
}
// ---- incendiary pools: one per bomb, spreading to POOL_R in ~1.5 s; a point catches fire when its pool reaches it
const poolR = a => BM.POOL_R * (1 - Math.exp(-Math.max(0, a) / 0.5)) * (1 - sm((a - 12) / 3));
const poolK = a => 1 - sm((a - 7) / 6);
function fireTig(x, z) { let t = Infinity; for (const b of S.plan.bombs) { const d = Math.hypot(x - b.lx, z - b.lz); if (d < BM.POOL_R * 0.95) t = Math.min(t, b.tl - 0.5 * Math.log(1 - d / BM.POOL_R)); } return t; }

// ---- scene objects
let plane, PG, pilots = [], bombs = { he: [], inc: [] }, lightsHE = [], lightsFire = [], cockpitLamp, zs = [], cars = [], mark, corridor, limiterBox, winMesh, winCols, ui = null, parked = null;
const charMat = new THREE.MeshStandardMaterial({ vertexColors: true, color: new THREE.Color("#3a332c"), roughness: 1, flatShading: true });
const carBurnt = matC("#2a2622", 0.95);
// windscreen: dark tinted glass with a slight blue sheen, partly see-through (pilots visible behind it)
const glassMat = new THREE.MeshStandardMaterial({ vertexColors: true, color: new THREE.Color("#9fc4e0"), emissive: new THREE.Color("#0c2234"), roughness: 0.08, metalness: 0.35, transparent: true, opacity: 0.38, depthWrite: false, flatShading: true });
function hideMarkers(r) { r.userData.markers.forEach(m => m.visible = false); }
function meshesOf(r) { const out = []; r.traverse(o => { if (o.isMesh) out.push({ o, mat: o.material }); }); return out; }

// ================= engine FX port: shaders/include/fx_volume.glsl + fx_volume_frag.glsl =================
const FXV = 0.25, FX_WIND = [0.55, 0, 0.25], FX_AMP = 0.7;
const sstep = (a, b, x) => { const t = Math.max(0, Math.min(1, (x - a) / (b - a))); return t * t * (3 - 2 * t); };
const mix = (a, b, t) => a + (b - a) * t;
const fxLife = s => 5.5 + 2.0 * s;                                   // car ~7.5 s, tanker ~10 s
const blastThreshold = (s, t) => { const L = fxLife(s); return 0.05 + 1.8 * Math.pow(sstep(0.12 * L, 0.85 * L, t), 1.1); };
function fxHash(x, y, z) {
  let h = (Math.imul(x, 73856093) ^ Math.imul(y, 19349663) ^ Math.imul(z, 83492791)) >>> 0;
  h ^= h >>> 16; h = Math.imul(h, 0x7feb352d) >>> 0; h ^= h >>> 15; h = Math.imul(h, 0x846ca68b) >>> 0; h ^= h >>> 16; return h >>> 0;
}
const fxH01 = (x, y, z) => (fxHash(x, y, z) & 0xFFFFFF) / 16777216;
function vnoise(x, y, z) {
  const i = Math.floor(x), j = Math.floor(y), k = Math.floor(z); let u = x - i, v = y - j, w = z - k;
  u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v); w = w * w * (3 - 2 * w);
  const a = mix(fxH01(i, j, k), fxH01(i + 1, j, k), u), b = mix(fxH01(i, j + 1, k), fxH01(i + 1, j + 1, k), u);
  const c = mix(fxH01(i, j, k + 1), fxH01(i + 1, j, k + 1), u), d = mix(fxH01(i, j + 1, k + 1), fxH01(i + 1, j + 1, k + 1), u);
  return mix(mix(a, b, v), mix(c, d, v), w);
}
const fbm = (x, y, z) => (0.65 * vnoise(x, y, z) + 0.35 * vnoise(x * 2.13 + 17.1, y * 2.13 + 17.1, z * 2.13 + 17.1)) * 2 - 1;
function firePalette(k) {   // 0 white-hot .. 1 deep red (linear, emissive)
  const m3 = (a, b, t) => [mix(a[0], b[0], t), mix(a[1], b[1], t), mix(a[2], b[2], t)];
  let c = m3([9.0, 8.0, 5.5], [6.0, 2.6, 0.45], sstep(0, 0.3, k)); c = m3(c, [2.2, 0.38, 0.05], sstep(0.3, 0.65, k)); return m3(c, [0.5, 0.06, 0.01], sstep(0.65, 1.0, k));
}
const sh = v => Math.pow(v / 255, 2.2);
const RAMP = [[255, 251, 230], [255, 240, 154], [255, 210, 74], [255, 168, 42], [255, 132, 24], [240, 86, 26]].map(c => c.map(sh));
function flameRamp(kk) {   // v4 ramp: white -> pale yellow -> yellow -> yellow-orange -> orange -> red-orange
  const st = [0, 0.18, 0.36, 0.55, 0.72, 0.9];
  for (let i = 1; i < st.length; i++) if (kk < st[i] || i === st.length - 1) { const t = Math.max(0, Math.min(1, (kk - st[i - 1]) / (st[i] - st[i - 1]))); return [0, 1, 2].map(c => mix(RAMP[i - 1][c], RAMP[i][c], t)); }
}
// HDR -> display (the engine tone-maps its HDR target; ACES fit, exposure 0.55)
const aces = v => { v *= 0.55; return Math.min(1, (v * (2.51 * v + 0.03)) / (v * (2.43 * v + 0.59) + 0.14)); };
function blastShape(cx, cy, cz, s, t) {
  const sb = Math.pow(s, 0.8), ss = Math.sqrt(s), R = 1.9 * sb, grow = 1 - Math.exp(-t / 0.08);
  const b = { r: R * grow * (1 + 0.22 * t), hc: 0.55 * R + 2.6 * ss * t / (1 + 0.12 * t) };
  b.drift = FX_WIND.map(w => w * t * 0.6);
  b.ball = [cx + b.drift[0], cy + b.hc, cz + b.drift[2]];
  b.flt = s > 1.4 ? sstep(0.4, 2.0, t) : 0.25 * sstep(0.6, 2.5, t);
  b.stemR = R * (s > 1.4 ? 0.38 : 0.22) * sstep(0.25, 1.2, t);
  b.ringR = 0.8 + 3.8 * sb * (1 - Math.exp(-t / 0.3)); b.ringT = (0.35 + 0.15 * t) * ss; b.ringK = 1 - sstep(0.6, 2.4, t);
  return b;
}
const MAT = { T: 0, y: 0, z: 0 };
function blastDensity(qx, qy, qz, c, s, t, seed, b, thr) {
  MAT.T = 0; MAT.y = 0; MAT.z = 0;
  const ss = Math.sqrt(s);
  if (qy < c[1] - 0.55) return -1;
  let dx = (qx - b.ball[0]) / (1 + 0.55 * b.flt), dy = (qy - b.ball[1]) / (1 - 0.45 * b.flt), dz = (qz - b.ball[2]) / (1 + 0.55 * b.flt);
  let fb = 1 - Math.hypot(dx, dy, dz) / Math.max(b.r, 1e-3);
  if (b.flt > 0 && dy < 0) fb -= 0.35 * b.flt * sstep(0, 0.6, -dy / b.r) * (1 - Math.hypot(dx, dz) / b.r);   // rolled-up underside
  const h = Math.max(0, Math.min(1, (qy - c[1]) / Math.max(b.ball[1] - c[1], 1e-3)));
  const ax = mix(c[0], b.ball[0], h), az = mix(c[2], b.ball[2], h);
  const fs = b.stemR > 0.01 && qy < b.ball[1] ? 0.85 * (1 - Math.hypot(qx - ax, qz - az) / (b.stemR * (0.7 + 0.5 * h))) : -1;
  const rr = Math.hypot(qx - c[0], qz - c[2]) - b.ringR;
  const fr = b.ringK > 0 ? (1 - Math.hypot(rr, (qy - c[1] + 0.25) * 1.6) / b.ringT) * b.ringK : -1;
  let base = Math.max(fb, fs); const dust = fr > base; base = Math.max(base, fr);
  if (base + FX_AMP < thr) return -1;
  const f = 0.5 / ss, n = fbm(qx * f + seed, qy * f + seed * 0.37 - t * 1.1, qz * f + seed * 1.7);
  const dens = base + FX_AMP * n - thr;
  if (dens <= 0) return dens;
  let T = Math.max(0, Math.min(1, 1 - t / (1.1 * ss)));
  T *= Math.max(0, Math.min(1, fb * 2.2 + 0.35 + 0.5 * n));
  if (t < 0.09) T = Math.max(T, fb >= -0.2 ? 1 : 0);   // the 50-100 ms flash: the whole ball white-hot
  MAT.T = dust ? 0 : T; MAT.y = dust ? 1 : 0; MAT.z = 1 - sstep(0.6, 3.5 * ss, t);
  return dens;
}
const WRECK_H = 13.0;
function wreckDensity(qx, qy, qz, c, len, t, k, seed, flames) {
  MAT.T = 0; MAT.y = 0; MAT.z = 0;
  const y = qy - (c[1] - 0.5); if (y < 0) return -1;
  if (flames) {   // flames: tongues over the wreck, flickering upward (fast noise scroll)
    const rf = 0.32 * len + 0.3, ff = 1 - Math.hypot(qx - c[0], qz - c[2]) / rf - y / (0.6 + 1.8 * k);
    if (ff > -0.6) {
      const n = fbm(qx * 1.3 + seed, qy * 1.3 + seed - t * 4.0, qz * 1.3 + seed * 0.5), df = ff + 0.6 * n - 0.1;
      if (df > 0) { MAT.T = Math.max(0, Math.min(1, 0.35 + 0.8 * ff + 0.3 * n)); MAT.z = 1; return df; }
    }
  }
  // smoke column: bends with the wind, widens, rises in puffs, erodes with height
  if (y < 0.9) return -1;
  const ax = c[0] + FX_WIND[0] * y * 0.45, az = c[2] + FX_WIND[2] * y * 0.45, rc = (0.7 + 0.16 * y) * (0.6 + 0.4 * k);
  const fsm = 1 - Math.hypot(qx - ax, qz - az) / rc, thr = 0.15 + 1.2 * Math.pow(y / WRECK_H, 0.8) + 0.6 * (1 - k);
  if (fsm + 0.7 < thr) return -1;
  const n2 = fbm(qx * 0.6 + seed * 3, qy * 0.6 + seed - t * 2.4, qz * 0.6 + seed * 2);
  MAT.z = 1 - sstep(2.0, 10.0, y);
  return fsm + 0.7 * n2 - thr;
}
// ground-fire pool (kind 3, v5: the flamer's puddles): separate licking tongues per ~0.45 m patch, wobbling edge,
// burning bed; strength k lowers the tongues, the bed turns to embers; thin smoke wisps above
function poolDensity(qx, qy, qz, c, R, t, k, seed) {
  MAT.T = 0; MAT.y = 0; MAT.z = 0;
  const y = qy - (c[1] - 0.03); if (y < 0) return -1;
  const rx = qx - c[0], rz = qz - c[2];
  const edge = 0.86 + 0.28 * vnoise(rx * 1.4 + seed, rz * 1.4 + seed, t * 0.35);
  const dd = Math.hypot(rx, rz) / (R * edge);
  if (dd > 1 || y > 2.3) return -1;
  const gx = Math.floor(qx * 2.2 + seed * 0.37), gz = Math.floor(qz * 2.2 + seed * 0.37), tid = fxH01(gx, gz, Math.floor(seed));
  const flick = 0.62 + 0.38 * Math.sin(t * (8 + 6 * tid) + tid * 40) * Math.sin(t * (3.1 + 2 * tid) + tid * 13);
  const hMax = (0.3 + 0.8 * k) * (1 - dd * dd) * flick * (0.45 + 0.9 * vnoise(gx * 0.9, gz * 0.9, t * 1.6 + tid * 7)) * Math.max(0.8, Math.min(1.5, R / 0.6));
  const lick = vnoise(qx * 4.5 + seed, qy * 2.6 - t * 7.5, qz * 4.5 + seed * 0.5);
  const bed = y < 0.06 + FXV * 0.5 && dd < 0.97 && vnoise(qx * 1.7 + seed, t * 0.9, qz * 1.7) > 0.42 ? 1 : 0;   // (0.25 m grid: the bed is the first voxel row; patchy so the tongues read)
  const dens = Math.max(bed, (hMax * (0.5 + 0.95 * lick) - y) / Math.max(hMax, 0.05));
  if (dens > 0) {
    const hy = Math.max(0, Math.min(1, y / Math.max(hMax * 1.3, 0.05)));
    const ember = bed > 0.5 && k < 0.5 ? (vnoise(qx * 9, qz * 9, t * 0.8) >= 0.55 + 0.35 * k ? 1 : 0) : 0;
    MAT.T = Math.min(0.78, (y < FXV ? 0.45 : 0.25) + 0.55 * hy + 0.15 * dd + 0.5 * ember); MAT.y = 2; return dens;
  }
  const sx = qx - FX_WIND[0] * Math.min(y, 2) * 0.5, sz = qz - FX_WIND[2] * Math.min(y, 2) * 0.5, sy = y - (0.35 + 0.6 * k);
  if (sy > 0 && Math.hypot(sx - c[0], sz - c[2]) < R * 0.55) {
    const n = vnoise(sx * 2.2 + seed, qy * 1.6 - t * 1.3 + seed, sz * 2.2 + seed);
    if (n > 0.74 - 0.12 * (1 - k) + 0.05 * sy) { MAT.z = Math.max(0, Math.min(1, sy * 0.5)); MAT.y = 3; return 0.5; }
  }
  return -1;
}
// sample a density field at the 0.25 m voxel centres inside [lo, hi]; keep the surface voxels; shade them like
// fx_volume_frag.glsl (fire: emissive palette; flamer ramp: emissive, face shaded; smoke / dust / soot: lit albedo)
let scratch = new Uint8Array(1 << 18), scratchM = new Float32Array(3 << 18);
function sampleVolume(lo, hi, dens, shade, out) {
  const i0 = Math.floor(lo[0] / FXV), j0 = Math.max(0, Math.floor(lo[1] / FXV)), k0 = Math.floor(lo[2] / FXV);
  const nx = Math.floor(hi[0] / FXV) - i0 + 1, ny = Math.floor(hi[1] / FXV) - j0 + 1, nz = Math.floor(hi[2] / FXV) - k0 + 1;
  if (nx <= 0 || ny <= 0 || nz <= 0) return;
  const N = nx * ny * nz; if (N > 2.5e6) return;
  if (scratch.length < N) { scratch = new Uint8Array(N); scratchM = new Float32Array(3 * N); } else scratch.fill(0, 0, N);
  const at = (a, b, c) => (a * ny + b) * nz + c;
  for (let a = 0; a < nx; a++) for (let b = 0; b < ny; b++) for (let c = 0; c < nz; c++) {
    if (dens(((i0 + a) + 0.5) * FXV, ((j0 + b) + 0.5) * FXV, ((k0 + c) + 0.5) * FXV) > 0) { const id = at(a, b, c); scratch[id] = 1; scratchM[3 * id] = MAT.T; scratchM[3 * id + 1] = MAT.y; scratchM[3 * id + 2] = MAT.z; }
  }
  const full = (a, b, c) => b < 0 ? (j0 + b < 0) : (a >= 0 && b < ny && c >= 0 && a < nx && c < nz && scratch[at(a, b, c)] === 1);
  for (let a = 0; a < nx; a++) for (let b = 0; b < ny; b++) for (let c = 0; c < nz; c++) {
    const id = at(a, b, c); if (!scratch[id]) continue;
    if (full(a + 1, b, c) && full(a - 1, b, c) && full(a, b + 1, c) && full(a, b - 1, c) && full(a, b, c + 1) && full(a, b, c - 1)) continue;   // surface voxels only
    const I = i0 + a, J = j0 + b, K = k0 + c;
    shade((I + 0.5) * FXV, (J + 0.5) * FXV, (K + 0.5) * FXV, scratchM[3 * id], scratchM[3 * id + 1], scratchM[3 * id + 2], fxH01(I * 7, J * 7, K * 7), out);
  }
}
function pushV(arr, x, y, z, sx, sy, sz, r, g, b) { arr.push(x, y, z, sx, sy, sz, r, g, b); }
function shadeFire(x, y, z, T, my, soot, jit, out, o) {   // o: { s, t, red, kind }
  if (my > 1.5 && my < 2.5) {   // flamer v4 ramp: emissive, face shaded by the geometry, HDR gain 2.6
    const c = flameRamp(T), g = (1 + 0.35 * (1 - T)) * 2.6 * (0.94 + 0.12 * jit);
    pushV(out.glow, x, y, z, FXV, FXV, FXV, aces(c[0] * g), aces(c[1] * g), aces(c[2] * g)); return;
  }
  if (my < 2.5 && T > 0.06) {
    const c = firePalette(Math.min(1, Math.max(0, 1 - T + 0.15 * (jit - 0.5) + (o.red || 0)))), g = 0.85 + 0.3 * jit;
    pushV(out.glow, x, y, z, FXV, FXV, FXV, aces(c[0] * g), aces(c[1] * g), aces(c[2] * g)); return;
  }
  let al = my > 2.5 ? [mix(0.24, 0.16, soot), mix(0.22, 0.146, soot), mix(0.20, 0.135, soot)]
         : my > 0.5 ? [0.12, 0.115, 0.105] : [mix(0.1, 0.022, soot), mix(0.098, 0.02, soot), mix(0.097, 0.019, soot)];
  const f = (0.82 + 0.36 * jit) * 0.8, warm = [1.06, 1.0, 0.9]; al = al.map((v, i) => v * f * warm[i]);   // engine: alb * 2 into its darker shade(); three's lights are brighter
  const glow = o.kind === "blast" ? (1 - sstep(0.4, 1.6 * Math.sqrt(o.s), o.t)) * (1 - my) : 0;   // soot still glowing from the fire inside
  if (glow > 0.25) { const k = glow * 0.3 * (0.5 + jit); pushV(out.glow, x, y, z, FXV, FXV, FXV, aces(al[0] * 0.9 + 1.6 * k), aces(al[1] * 0.9 + 0.35 * k), aces(al[2] * 0.9 + 0.05 * k)); return; }
  pushV(out.lit, x, y, z, FXV, FXV, FXV, al[0], al[1], al[2]);
}
function volBlast(c, s, t, seed, red, out) {
  const b = blastShape(c[0], c[1], c[2], s, t), thr = blastThreshold(s, t), kb = 1 + FX_AMP - thr, slack = Math.max(FX_AMP - thr, 0);
  const lo = [1e9, 1e9, 1e9], hi = [-1e9, -1e9, -1e9], ext = (l, h) => { for (let i = 0; i < 3; i++) { lo[i] = Math.min(lo[i], l[i]); hi[i] = Math.max(hi[i], h[i]); } };
  if (kb > 0) { const R = [b.r * kb * (1 + 0.55 * b.flt), b.r * kb * (1 - 0.45 * b.flt), b.r * kb * (1 + 0.55 * b.flt)]; ext(b.ball.map((v, i) => v - R[i] - 0.25), b.ball.map((v, i) => v + R[i] + 0.25)); }
  if (b.stemR > 0.01 && 0.85 + FX_AMP > thr) { const e = Math.max(b.stemR + 0.6, 1.2 * b.stemR * (1 + slack / 0.85) + 0.25); ext([Math.min(c[0], b.ball[0]) - e, c[1] - 0.6, Math.min(c[2], b.ball[2]) - e], [Math.max(c[0], b.ball[0]) + e, b.ball[1] + 0.25, Math.max(c[2], b.ball[2]) + e]); }
  if (b.ringK > 0 && b.ringK + FX_AMP > thr) { const tube = b.ringT * (1 + slack / b.ringK), E = b.ringR + Math.max(b.ringT * 1.6, tube) + 0.25; ext([c[0] - E, c[1] - 0.6, c[2] - E], [c[0] + E, c[1] - 0.25 + tube / 1.6 + 0.25, c[2] + E]); }
  if (hi[0] < lo[0]) return;
  const o = { s, t, red, kind: "blast" };
  sampleVolume(lo, hi, (x, y, z) => blastDensity(x, y, z, c, s, t, seed, b, thr), (x, y, z, T, my, so, j, ou) => shadeFire(x, y, z, T, my, so, j, ou, o), out);
}
function volWreck(c, len, t, k, seed, flames, out) {
  const rTop = (0.7 + 0.16 * WRECK_H) * 1.7, rf = (0.32 * len + 0.3) * 1.6 + 0.5;
  const top = [c[0] + FX_WIND[0] * WRECK_H * 0.45, c[1] + WRECK_H, c[2] + FX_WIND[2] * WRECK_H * 0.45];
  const lo = [Math.min(c[0] - rf, top[0] - rTop), 0, Math.min(c[2] - rf, top[2] - rTop)], hi = [Math.max(c[0] + rf, top[0] + rTop), top[1] + 0.5, Math.max(c[2] + rf, top[2] + rTop)];
  const o = { kind: "wreck" };
  sampleVolume(lo, hi, (x, y, z) => wreckDensity(x, y, z, c, len, t, k, seed, flames), (x, y, z, T, my, so, j, ou) => shadeFire(x, y, z, T, my, so, j, ou, o), out);
}
function volPool(c, R, t, k, seed, out) {
  if (R < 0.2) return;
  const rf = R * 1.3 + 0.3, o = { kind: "pool" };
  sampleVolume([c[0] - rf, 0, c[2] - rf], [c[0] + rf, 2.4, c[2] + rf], (x, y, z) => poolDensity(x, y, z, c, R, t, k, seed), (x, y, z, T, my, so, j, ou) => shadeFire(x, y, z, T, my, so, j, ou, o), out);
}
// ---- volume cache: each volume re-sampled at <= 12 Hz of its own time, a frame budget, stalest first
const FXQ = 1 / 12, FX_BUDGET_MS = 40, volCache = new Map();
let fxGlow, fxLit;
function mkFxMesh(geo, mat, cap) { const m = new THREE.InstancedMesh(geo, mat, cap); m.instanceColor = new THREE.InstancedBufferAttribute(new Float32Array(cap * 3), 3); m.frustumCulled = false; m.count = 0; own(m); return m; }
const faceGeo = (() => { const g = new THREE.BoxGeometry(1, 1, 1), n = g.attributes.normal.array, col = new Float32Array(n.length);   // face shading: top 1.0, sides 0.86 / 0.78, bottom 0.62
  for (let i = 0; i < n.length; i += 3) { const s = n[i + 1] > 0.5 ? 1.0 : n[i + 1] < -0.5 ? 0.62 : (Math.abs(n[i]) > 0.5 ? 0.86 : 0.78); col[i] = col[i + 1] = col[i + 2] = s; }
  g.setAttribute("color", new THREE.Float32BufferAttribute(col, 3)); return g; })();
function writeMesh(m, lists) {
  const A = m.instanceMatrix.array, Cc = m.instanceColor.array, cap = A.length / 16; let n = 0;
  for (const L of lists) for (let p = 0; p < L.length && n < cap; p += 9, n++) {
    const o = n * 16; A.fill(0, o, o + 16); A[o] = L[p + 3]; A[o + 5] = L[p + 4]; A[o + 10] = L[p + 5]; A[o + 12] = L[p]; A[o + 13] = L[p + 1]; A[o + 14] = L[p + 2]; A[o + 15] = 1;
    Cc[n * 3] = L[p + 6]; Cc[n * 3 + 1] = L[p + 7]; Cc[n * 3 + 2] = L[p + 8];
  }
  m.count = n; m.instanceMatrix.needsUpdate = true; m.instanceColor.needsUpdate = true; return n;
}
function buildCity() {
  streetSlab(12, 150);
  for (const s of [-1, 1]) boxMesh(s * 27, 0.075, 0, 36, 0.15, 150, matC("#8f8b80"));
  const wins = [];
  BLD.forEach((b, bi) => {
    const [x0, x1, z0, z1, h, col] = b, w = x1 - x0, l = z1 - z0;
    boxMesh((x0 + x1) / 2, 0.15 + h / 2, (z0 + z1) / 2, w, h, l, matC(col));
    boxMesh((x0 + x1) / 2, 0.15 + h + 0.125, (z0 + z1) / 2, w + 0.25, 0.25, l + 0.25, matC(new THREE.Color(col).multiplyScalar(0.8).getStyle()));
    boxMesh((x0 + x1) / 2 + (hh(bi, 1) - 0.5) * w * 0.4, 0.15 + h + 0.75, (z0 + z1) / 2 + (hh(bi, 2) - 0.5) * l * 0.4, 2.5, 1.0, 2.0, matC("#9b9990"));
    const fx = Math.abs(x0) < Math.abs(x1) ? x0 : x1, dir = fx === x0 ? -1 : 1;
    for (let y = 1.75; y < h - 1; y += 3) {
      for (let z = z0 + 1.5; z < z1 - 1; z += 2.5) wins.push([fx + dir * 0.06, y + 0.15, z + 0.6, 0.125, 1.5, 1.25, bi]);
      for (const zf of [z0, z1]) for (let x = x0 + 1.5; x < x1 - 1; x += 2.5) wins.push([x + 0.6, y + 0.15, zf + (zf === z0 ? -0.06 : 0.06), 1.25, 1.5, 0.125, bi]);
    }
  });
  winMesh = new THREE.InstancedMesh(cubeGeo, new THREE.MeshBasicMaterial({ toneMapped: true }), wins.length);
  winMesh.instanceColor = new THREE.InstancedBufferAttribute(new Float32Array(wins.length * 3), 3);
  const m4 = new THREE.Matrix4();
  wins.forEach((w, i) => { m4.makeScale(w[3], w[4], w[5]); m4.setPosition(w[0], w[1], w[2]); winMesh.setMatrixAt(i, m4); });
  winCols = wins.map((w, i) => hh(i, 7)); own(winMesh); paintWindows();
  const carCols = ["#8a9aa8", "#7a2a24", "#c9c3b4", "#2f3a46", "#b39a6e", "#55603f", "#9aa0a6"];
  [[-5.4, -26, 0], [-5.4, -9, 1], [-5.4, 11, 2], [5.4, -19, 3], [5.4, 3, 4], [5.4, 22, 5], [-5.4, 30, 6]].forEach(([x, z, i]) => {
    const c = cityCarStandIn(carCols[i]); c.position.set(x, 0, z); c.rotation.y = x < 0 ? 0 : PI; own(c);
    const ms = []; c.traverse(o => { if (o.isMesh) ms.push({ o, mat: o.material }); }); cars.push({ g: c, x, z, ms });
  });
}
function paintWindows() {
  const night = R20.light === "night", c = new THREE.Color();
  winCols.forEach((r, i) => { if (night && r > 0.55) c.copy(r > 0.8 ? CC("#ffd9a0") : CC("#f2b56a")); else c.copy(CC(r > 0.5 ? "#2a323a" : "#222930")).multiplyScalar(night ? 0.6 : 1); winMesh.setColorAt(i, c); });
  winMesh.instanceColor.needsUpdate = true;
}
function buildZombies() {
  zs = [];
  for (let i = 0; i < 18; i++) {
    const inStrip = i < 14, r = inst(i % 2 ? "zombie_walker" : "zombie_drone"); hideMarkers(r); own(r);
    const x = inStrip ? (hh(i, 1) - 0.5) * 9 : (i % 2 ? 7.2 : -7.2), z = inStrip ? -15 + 30 * hh(i, 2) : (i < 16 ? -24 - 4 * hh(i, 4) : 25 + 4 * hh(i, 4));
    zs.push({ r, x, z, yaw: -0.8 + 1.6 * hh(i, 3) + (i % 3 ? 0 : PI), corpse: false, ms: meshesOf(r), ph: hh(i, 5) * 6 });
  }
  for (let i = 0; i < 7; i++) { const r = inst(i % 2 ? "zombie_walker" : "zombie_drone"); hideMarkers(r); own(r); zs.push({ r, x: (hh(i, 11) - 0.5) * 8, z: -13 + 26 * hh(i, 12), yaw: hh(i, 13) * 6, corpse: true, ms: meshesOf(r), ph: 0 }); }
}
function computeFates() {
  const fire = R20.opt.bombAbility === "fire";
  for (const a of zs) {
    a.gib = Infinity; a.knock = Infinity; a.burn = Infinity;
    if (!fire) for (const b of S.plan.bombs) { const d = Math.hypot(a.x - b.lx, a.z - b.lz); if (d < 3.6) a.gib = Math.min(a.gib, b.tl); else if (d < 8) a.knock = Math.min(a.knock, b.tl + 0.05); }
    if (fire) a.burn = fireTig(a.x, a.z) + 0.2;
  }
  for (const c of cars) {
    c.burn = Infinity;
    for (const b of S.plan.bombs) { const d = Math.hypot(c.x - b.lx, c.z - b.lz); if (!fire && d < 6) c.burn = Math.min(c.burn, b.tl + 0.05); }
    if (fire) { const t = fireTig(c.x - Math.sign(c.x) * 1.0, c.z); if (t < Infinity) c.burn = t + 1.0; }
  }
}
// ---- target-marking UI on the ground + corridor check
function buildMarker() {
  mark = new THREE.Group(); own(mark);
  const gold = 0xf4b740, fillM = new THREE.MeshBasicMaterial({ color: gold, transparent: true, opacity: 0.17, depthWrite: false });
  const disc = new THREE.Mesh(new THREE.CircleGeometry(1, 56).rotateX(-PI / 2), fillM); disc.scale.set(BM.STRIP_W / 2 + 1, 1, (BM.STRIP[1] - BM.STRIP[0]) / 2 + 4); disc.position.y = 0.07; disc.renderOrder = 3; mark.add(disc);
  const pts = []; for (let i = 0; i <= 64; i++) { const a = i / 64 * PI * 2; pts.push(new THREE.Vector3(Math.cos(a) * disc.scale.x, 0.08, Math.sin(a) * disc.scale.z)); }
  mark.add(new THREE.Line(new THREE.BufferGeometry().setFromPoints(pts), new THREE.LineBasicMaterial({ color: gold })));
  const sh = new THREE.Shape(); sh.moveTo(-1.1, 4); sh.lineTo(1.1, 4); sh.lineTo(1.1, -2); sh.lineTo(2.8, -2); sh.lineTo(0, -6.5); sh.lineTo(-2.8, -2); sh.lineTo(-1.1, -2); sh.closePath();
  const arrowM = new THREE.MeshBasicMaterial({ color: gold, transparent: true, opacity: 0.85, depthWrite: false });
  const ar = new THREE.Mesh(new THREE.ShapeGeometry(sh).rotateX(-PI / 2), arrowM); ar.position.y = 0.09; ar.renderOrder = 4; mark.add(ar);
  for (let z = -62; z < 62; z += 4) { if (Math.abs(z) < 25) continue; const d = new THREE.Mesh(new THREE.PlaneGeometry(0.35, 2).rotateX(-PI / 2), arrowM); d.position.set(0, 0.09, z + 1); mark.add(d); }
  for (const b of S.plan.bombs) { const d = new THREE.Mesh(new THREE.PlaneGeometry(0.6, 0.6).rotateX(-PI / 2), arrowM); d.position.set(b.lx, 0.09, b.lz); mark.add(d); }
  mark.userData.mats = [fillM, arrowM];
}
function buildCorridor() {
  corridor = new THREE.Group(); own(corridor);
  const geo = new THREE.BoxGeometry(1, 1, 1);
  const fm = new THREE.MeshBasicMaterial({ color: 0x8fd46a, transparent: true, opacity: 0.08, depthWrite: false }), lm = new THREE.LineBasicMaterial({ color: 0x8fd46a, transparent: true, opacity: 0.7 });
  const box = new THREE.Mesh(geo, fm), edges = new THREE.LineSegments(new THREE.EdgesGeometry(geo), lm);
  corridor.add(box, edges); corridor.userData = { box, edges, fm, lm };
  limiterBox = new THREE.Group(); own(limiterBox);
  const lf = new THREE.MeshBasicMaterial({ color: 0xff5b47, transparent: true, opacity: 0.22, depthWrite: false });
  limiterBox.add(new THREE.Mesh(geo, lf), new THREE.LineSegments(new THREE.EdgesGeometry(geo), new THREE.LineBasicMaterial({ color: 0xff5b47 })));
  limiterBox.userData.lf = lf;
}
function layoutHeading() {
  const h = R20.opt.bombHeading, chk = runCheck(h), C = corridor.userData;
  const ok = chk.ok, col = ok ? 0x8fd46a : 0xff5b47, yc = ok ? chk.alt : BM.CEIL;
  C.fm.color.set(col); C.lm.color.set(col); C.fm.opacity = ok ? 0.07 : 0.14;
  const len = 130, w = BM.HALF * 2, hgt = 4.2;
  if (h === "ns") { corridor.position.set(0, yc + 0.6, -5); corridor.scale.set(w, hgt, len); } else { corridor.position.set(-5, yc + 0.6, 0); corridor.scale.set(len, hgt, w); }
  mark.rotation.y = h === "ns" ? 0 : -PI / 2;
  const b = BLD[chk.lim];
  limiterBox.position.set((b[0] + b[1]) / 2, 0.15 + b[4] / 2, (b[2] + b[3]) / 2); limiterBox.scale.set(b[1] - b[0] + 0.6, b[4] + 0.6, b[3] - b[2] + 0.6);
  limiterBox.userData.lf.color.set(ok ? 0xf4b740 : 0xff5b47); limiterBox.userData.lf.opacity = ok ? 0.12 : 0.25;
  limiterBox.children[1].material.color.set(ok ? 0xf4b740 : 0xff5b47);
  S.check = chk;
  if (!ok) { S.running = false; S.T = -1; say("No clear run on this heading: " + b[4] + " m building on the line, ceiling " + BM.CEIL + " m"); }
  else say("Run along the avenue: " + chk.alt.toFixed(1) + " m (roofline " + chk.maxH + " m + " + BM.CLEAR + " m clearance)");
}

// ---- overlay mock-up (HUD v2 "Counters": dark bevelled tokens, Archivo, gold #f4b740, bone #f1ead8)
const ICON = {
  units: '<circle cx="12" cy="6" r="3.2"/><path d="M6.5 21v-6.5c0-2.6 2.2-4.5 5.5-4.5s5.5 1.9 5.5 4.5V21z"/>',
  structures: '<path d="M4 21V9l8-5 8 5v12h-6v-6h-4v6z"/>',
  supplies: '<path d="M3 8l9-4 9 4v10l-9 4-9-4zM12 12v9M3 8l9 4 9-4" fill="none" stroke="currentColor" stroke-width="2"/>',
  engineering: '<path d="M20.5 7.5l-3.2 3.2-3.9-1.1-1.1-3.9 3.2-3.2a5.5 5.5 0 0 0-6.9 6.9L2.5 15.5a2.1 2.1 0 0 0 3 3l6.1-6.1a5.5 5.5 0 0 0 6.9-6.9z"/>',
  vehicles: '<path d="M3 16v-4l2.2-4.6c.3-.6.9-1 1.6-1h10.4c.7 0 1.3.4 1.6 1L21 12v4zM5 12h14l-1.6-3.6H6.6z"/><circle cx="7" cy="17.5" r="2"/><circle cx="17" cy="17.5" r="2"/>',
  abilities: '<path d="M12 4l10 8.5-2.5 1.2L18 12l-1.5 1.6L15 12l-1.5 1.6L12 12l-1.5 1.6L9 12l-1.5 1.6L6 12l-1.5 1.7L2 12.5z"/>',
  he: '<path d="M12 2.5c2 0 3.2 1.6 3.2 4.2V14l-3.2 3-3.2-3V6.7C8.8 4.1 10 2.5 12 2.5zM8.8 12.5l-2.6 3v-4zM15.2 12.5l2.6 3v-4z"/><path d="M5 19.5l2.5 1.5M12 19v3M19 19.5l-2.5 1.5" stroke="currentColor" stroke-width="1.8" fill="none"/>',
  fire: '<path d="M12 2c1 3.5 5.5 5.5 5.5 11a5.5 5.5 0 0 1-11 0c0-2.8 1.5-4.2 2.6-5.6.3 1.8 1 2.8 2 3.2C10.6 7.6 11 4.8 12 2zm0 12.2c-1.3 1.2-2 2.2-2 3.3a2 2 0 0 0 4 0c0-1.1-.7-2.1-2-3.3z"/>',
};
const svg = (k, s) => '<svg viewBox="0 0 24 24" width="' + (s || 16) + '" height="' + (s || 16) + '" fill="currentColor" aria-hidden="true">' + ICON[k] + "</svg>";
const UI_CSS = `
#bmbUI { position:absolute; left:348px; right:0; top:0; bottom:0; pointer-events:none; font-family:"Archivo","Arial Narrow",sans-serif; color:#f1ead8; --gold:#f4b740; --bone:#f1ead8; --dim:#a8a28d; --tok:#1a1d17; --glass:rgba(16,18,14,.82); --bad:#ff5b47; --ok:#8fd46a; }
#bmbUI .tok { position:relative; display:grid; place-items:center; background:var(--tok); color:var(--bone); border-radius:4px; box-shadow:inset 0 1px 0 rgba(255,255,255,.09), inset 0 -2px 0 rgba(0,0,0,.45), 0 2px 5px rgba(0,0,0,.5); }
#bmbUI .tok.round { border-radius:50%; } #bmbUI .tok.on { background:var(--gold); color:#15170f; }
#bmbUI .ring { position:absolute; inset:-4px; border-radius:50%; background:conic-gradient(var(--rc,var(--ok)) calc(var(--v,1)*360deg), rgba(0,0,0,.55) 0);
  -webkit-mask:radial-gradient(closest-side, transparent calc(100% - 3.5px), #000 calc(100% - 3px)); mask:radial-gradient(closest-side, transparent calc(100% - 3.5px), #000 calc(100% - 3px)); }
#bmbUI .dock { position:absolute; left:50%; bottom:14px; transform:translateX(-50%); width:440px; height:100px; }
#bmbUI .cats { position:absolute; left:0; right:0; top:0; height:26px; display:flex; justify-content:center; gap:2px; }
#bmbUI .cats span { display:flex; align-items:center; gap:5px; padding:0 8px; height:24px; border-radius:3px; color:var(--bone); font:600 12px/1 inherit; font-family:inherit; filter:drop-shadow(0 1px 1px #000) drop-shadow(0 0 3px rgba(0,0,0,.8)); }
#bmbUI .cats span.on { background:var(--glass); filter:none; } #bmbUI .cats span.on b { font-weight:700; } #bmbUI .cats span.new { color:var(--gold); }
#bmbUI .row { position:absolute; left:18px; right:18px; top:32px; display:flex; gap:10px; justify-content:center; }
#bmbUI .slot { flex:0 0 50px; display:grid; justify-items:center; gap:5px; }
#bmbUI .slot .tok { width:46px; height:46px; } #bmbUI .slot .c { font:700 11px/1 inherit; font-family:inherit; color:var(--gold); }
#bmbUI .slot.empty .tok { background:rgba(0,0,0,.18); box-shadow:inset 0 0 0 1px rgba(255,255,255,.07); border-radius:4px; }
#bmbUI .tok .n { position:absolute; right:-5px; bottom:-4px; font:800 10px/1 inherit; font-family:inherit; background:#0c0d0a; color:var(--bone); padding:2px 3px; border-radius:2px; }
#bmbUI .tok .k { position:absolute; left:-5px; top:-4px; font:700 9px/1 inherit; font-family:inherit; background:#0c0d0a; color:var(--dim); padding:2px 3px; border-radius:2px; }
#bmbUI .tip { position:absolute; left:50%; bottom:124px; transform:translateX(-50%); width:250px; padding:9px 11px 10px; background:var(--glass); border-radius:4px; font-size:12.5px; line-height:1.35; }
#bmbUI .tip h5 { margin:0 0 3px; font:700 14px/1.1 inherit; font-family:inherit; display:flex; justify-content:space-between; } #bmbUI .tip h5 i { font-style:normal; color:var(--gold); }
#bmbUI .tip p { margin:0 0 5px; color:var(--dim); } #bmbUI .tip .st { display:flex; gap:12px; font-weight:600; } #bmbUI .tip .st em { font-style:normal; color:var(--dim); font-weight:500; }
#bmbUI .banner { position:absolute; left:50%; top:14px; transform:translateX(-50%); display:flex; align-items:center; gap:10px; padding:7px 12px; background:var(--glass); border-radius:4px; font:600 13px/1.2 inherit; font-family:inherit; white-space:nowrap; text-shadow:0 1px 0 #000; }
#bmbUI .banner b { color:var(--gold); } #bmbUI .banner.bad { box-shadow:inset 0 0 0 1px var(--bad); } #bmbUI .banner.bad b { color:var(--bad); }
#bmbUI .banner kbd { font:700 11px/1 inherit; font-family:inherit; background:#0c0d0a; border-radius:2px; padding:2px 4px; color:var(--bone); }
#bmbUI .money { position:absolute; left:14px; top:12px; font:800 15px/1 inherit; font-family:inherit; color:var(--gold); text-shadow:0 1px 0 #000, 0 0 4px #000; }
#bmbUI .blab { position:absolute; transform:translate(-50%,-100%); font:600 11px/1.25 inherit; font-family:inherit; color:var(--bone); background:var(--glass); padding:4px 7px; border-radius:3px; white-space:nowrap; }
#bmbUI .blab.ok { box-shadow:inset 3px 0 0 var(--ok); } #bmbUI .blab.bad { box-shadow:inset 3px 0 0 var(--bad); color:#ffd0c8; } #bmbUI .blab.amb { box-shadow:inset 3px 0 0 var(--gold); }
`;
function buildUI() {
  const root = document.createElement("div"); root.id = "bmbUI";
  root.innerHTML = "<style>" + UI_CSS + "</style>" +
    '<div class="money">$3,120</div><div class="banner" id="bmbBanner"></div>' +
    '<div class="tip" id="bmbTip"></div>' +
    '<div class="dock"><div class="cats">' + ["units", "structures", "supplies", "engineering", "vehicles"].map(k => "<span>" + svg(k, 15) + "</span>").join("") +
    '<span class="on new">' + svg("abilities", 15) + "<b>Abilities</b></span></div>" +
    '<div class="row"><div class="slot" id="bmbSlotHe"><div class="tok round">' + svg("he", 26) + '<span class="ring"></span><span class="k">1</span><span class="n"></span></div><span class="c">$' + BM.COST.he + "</span></div>" +
    '<div class="slot" id="bmbSlotFire"><div class="tok round">' + svg("fire", 26) + '<span class="ring"></span><span class="k">2</span><span class="n"></span></div><span class="c">$' + BM.COST.fire + "</span></div>" +
    '<div class="slot empty"><div class="tok"></div></div><div class="slot empty"><div class="tok"></div></div><div class="slot empty"><div class="tok"></div></div><div class="slot empty"><div class="tok"></div></div></div></div>' +
    '<div class="blab" id="bmbLblC"></div><div class="blab amb" id="bmbLblL"></div>';
  $("overlay").appendChild(root); ui = { root, last: {} };
}
const setHTML = (id, html) => { if (ui.last[id] === html) return; ui.last[id] = html; $(id).innerHTML = html; };
const mmss = s => Math.floor(s / 60) + ":" + String(Math.floor(s % 60)).padStart(2, "0");
function updateUI() {
  if (!ui) return;
  const fire = R20.opt.bombAbility === "fire", T = S.T, chk = S.check, name = fire ? "Flame bombardment" : "Bombardment";
  let ban;
  if (!chk.ok) ban = '<span class="banner-ic">' + svg(fire ? "fire" : "he", 16) + "</span><b>No clear run on this heading</b> · wheel: turn the run · <kbd>Esc</kbd> cancel";
  else if (T < 0) ban = svg(fire ? "fire" : "he", 16) + "<b>" + name + "</b> · <kbd>LMB</kbd> mark the target · <kbd>wheel</kbd> turn the run · <kbd>Esc</kbd> cancel";
  else if (T < S.plan.bombs[0].tl) ban = svg("abilities", 16) + "<b>Bomber inbound</b> · impact in " + Math.max(0, S.plan.bombs[0].tl - T).toFixed(1) + " s";
  else ban = svg("abilities", 16) + "<b>" + name + "</b> · cooldown " + mmss(Math.max(0, BM.COOL[fire ? "fire" : "he"] - T));
  setHTML("bmbBanner", ban); $("bmbBanner").className = "banner" + (chk.ok ? "" : " bad");
  for (const [id, k] of [["bmbSlotHe", "he"], ["bmbSlotFire", "fire"]]) {
    const el = $(id), sel = (k === "fire") === fire, used = sel && T >= 0, v = used ? Math.min(1, T / BM.COOL[k]) : 1;
    el.querySelector(".tok").classList.toggle("on", sel && T < 0);
    el.querySelector(".ring").style.cssText = "--v:" + v.toFixed(3) + ";--rc:" + (used ? "#a8a28d" : "#8fd46a");
    el.querySelector(".n").textContent = used ? mmss(Math.max(0, BM.COOL[k] - T)) : "";
    el.querySelector(".n").style.display = used ? "" : "none";
  }
  setHTML("bmbTip", "<h5>" + name + " <i>$" + BM.COST[fire ? "fire" : "he"] + "</i></h5><p>" + (fire
    ? "The bomber drops incendiaries along the marked strip. A sheet of fire burns zombies and bodies to ash."
    : "The bomber carpet-bombs the marked strip with a stick of high-explosive bombs.") + "</p>" +
    '<div class="st"><span><em>Strip</em> ' + (BM.STRIP[1] - BM.STRIP[0] + 8) + ' m</span><span><em>Bombs</em> ' + BM.N + '</span><span><em>Cooldown</em> ' + BM.COOL[fire ? "fire" : "he"] + " s</span></div>");
}
function placeLabel(id, p, html, cls) {
  const el = $(id); if (!el) return;
  const v = p.clone().project(camera), r = ui.root.getBoundingClientRect(), W = stageEl.clientWidth, H = stageEl.clientHeight;
  if (v.z > 1 || !html) { el.style.display = "none"; return; }
  el.style.display = ""; el.style.left = ((v.x + 1) / 2 * W - r.left) + "px"; el.style.top = ((1 - v.y) / 2 * H) + "px";
  if (cls) el.className = "blab " + cls; setHTML(id, html);
}

// ---- parked display (close-up): apron, gear legs, scale references (soldier + Humvee)
function buildParked() {
  const g = new THREE.Group(); own(g); parked = g;
  const [ax, az] = BM.APRON;
  boxMesh(0, -0.5 + 0.015, 0, 70, 1, 44, matC("#8a877e"), g).position.set(ax, -0.485, az);
  const gearM = matC("#55595e", 0.7), tyre = matC("#1d1f21", 0.9), H = 2.2;
  for (const [x, z] of BOMBER.GEAR) { boxMesh(ax + x, H / 2 + 0.3, az + z, 0.25, H - 0.6, 0.25, gearM, g); for (const s of (x ? [-0.45, 0.45] : [-0.3, 0.3])) boxMesh(ax + x + s, 0.5, az + z, 0.35, 1.0, 1.0, tyre, g); }
  const sol = inst("rifleman_a"); hideMarkers(sol); sol.position.set(ax + 3, 0, az + 12.5); sol.rotation.y = PI * 0.9; g.add(sol);
  const hv = inst("bmb_humvee"); hideMarkers(hv); hv.position.set(ax + 8.5, 0, az + 13); hv.rotation.y = -0.6; g.add(hv);
  g.userData.refs = { sol, hv };
}
function seatPilots() {   // two pilots (soldier model, no rifle) in the seats, hands forward on the controls
  pilots = BOMBER.SEATS.map(([x, y, z], i) => {
    const r = inst(i ? "rifleman_b" : "rifleman_a"); hideMarkers(r); const G = r.userData.groups;
    if (G.weapon) G.weapon.visible = false;
    G.thighL.rotation.x = G.thighR.rotation.x = -1.5; G.shinL.rotation.x = G.shinR.rotation.x = 1.45;
    G.upperArmL.rotation.x = G.upperArmR.rotation.x = -0.75; G.forearmL.rotation.x = G.forearmR.rotation.x = -0.7;
    r.position.set(x, y + 0.1 - PIVOT.thighL[1] * V_M, z); plane.add(r); return r;
  });
}
// ---- per-frame state from T
function poseAll(T) {
  const fire = R20.opt.bombAbility === "fire", P = S.plan, close = R20.opt.bombCam === "close", flying = S.check.ok && T >= 0 && T <= BM.RUN_END;
  parked.visible = close; cockpitLamp.intensity = close ? 2.5 : 0;
  if (close) {   // parked on the apron, bay doors cycling (5 s), for inspection
    plane.visible = true; plane.position.set(BM.APRON[0], 2.2 + BM.BELLY, BM.APRON[1]); plane.rotation.set(0, 0, 0);
    const o = sm(((R20.t % 6) - 1) / 0.8) - sm(((R20.t % 6) - 4) / 0.8);
    for (const d of ALL.bomber.doors) PG[d.part].rotation.z = d.openAngle * o;
  } else {
    const z = BM.Z0 + BM.V * Math.max(0, T), y = yOf(z), slope = (yOf(z + 1) - yOf(z - 1)) / 2;
    plane.visible = flying; plane.position.set(0, y, z); plane.rotation.set(-Math.atan(slope), 0, 0);
    const o = sm((T - P.tOpen) / 0.6) - sm((T - P.tClose) / 0.6);
    for (const d of ALL.bomber.doors) PG[d.part].rotation.z = d.openAngle * o;
  }
  // bombs
  const list = fire ? bombs.inc : bombs.he, other = fire ? bombs.he : bombs.inc;
  other.forEach(b => b.visible = false);
  P.bombs.forEach((b, i) => {
    const m = list[i], a = T - b.tr;
    if (close || !S.check.ok || a < 0 || a >= b.tf) { m.visible = false; return; }
    const vz = BM.V * Math.exp(-BM.K * a), vy = -BM.G * a;
    m.visible = true; m.position.set(b.bx + b.vx * a, b.y0 - 0.5 * BM.G * a * a, b.zr + BM.V * (1 - Math.exp(-BM.K * a)) / BM.K);
    m.rotation.set(Math.atan2(-vy, vz), 0, 0);
  });
  // zombies
  for (const a of zs) {
    const tFall = fire ? a.burn + 1.4 : a.knock, tChar = fire ? a.burn + (a.corpse ? 1.8 : 3.2) : Infinity, ash0 = fire ? a.burn + (a.corpse ? 4.5 : 6.5) : Infinity;
    const gone = T >= a.gib || T >= ash0 + 2.2;
    a.r.visible = !gone;
    if (gone) continue;
    const G = a.r.userData.groups, down = a.corpse ? 1 : sm((T - tFall) / 0.45);
    const walk = a.corpse || down > 0 ? 0 : 1, ph = R20.t * 3.2 + a.ph, burning = T >= a.burn;
    const sp = burning ? 2.2 : 1;
    G.thighL.rotation.x = Math.sin(ph * sp) * 0.45 * walk; G.thighR.rotation.x = -Math.sin(ph * sp) * 0.45 * walk;
    G.upperArmL.rotation.x = (burning ? -2.4 + Math.sin(ph * 3) * 0.6 : -1.35 + Math.sin(ph) * 0.1) * walk; G.upperArmR.rotation.x = (burning ? -2.6 - Math.sin(ph * 3) * 0.6 : -1.3 - Math.sin(ph) * 0.1) * walk;
    const drift = a.corpse ? 0 : Math.sin(R20.t * 0.35 + a.ph) * 0.6 * walk;
    a.r.position.set(a.x + Math.sin(a.yaw) * drift, 0.2 * down, a.z + Math.cos(a.yaw) * drift);
    a.r.rotation.set(-PI / 2 * down, a.yaw, 0);
    const shrink = sm((T - ash0) / 2.2); a.r.scale.set(1 + 0.15 * shrink, 1, 1 - 0.85 * shrink);
    const ch = T >= tChar;
    for (const m of a.ms) m.o.material = ch ? (m.mat === bodyMat ? charMat : m.mat) : m.mat;
  }
  for (const c of cars) { const b = S.check.ok && T >= c.burn + 0.6; for (const m of c.ms) m.o.material = b ? carBurnt : m.mat; }
  const mf = 1 - sm((T - P.bombs[0].tl) / 1.5) * 0.85;
  mark.userData.mats[0].opacity = 0.17 * mf; mark.userData.mats[1].opacity = 0.85 * mf;
}
// ---- FX for the frame: cached volumes (blasts, incendiary bursts, pools, burning wrecks) + per-frame specks / decals
const GORE = ["#4a0d0b", "#5e1410", "#3a0a09", "#6b1a12", "#2c2522"].map(CC), SCORCH = ["#141210", "#1b1815", "#221e1a"].map(CC), SPARK = ["#ffcf6a", "#ff9a3a"].map(CC);
const ZB = [CC("#8a9b4c"), CC("#556b3a"), CC("#4c5560"), CC("#5e1410")];
function activeVolumes(T) {
  const fire = R20.opt.bombAbility === "fire", out = [];
  if (!S.check.ok || T < 0 || R20.opt.bombCam === "close") return out;
  for (const b of S.plan.bombs) {
    const a = T - b.tl; if (a < 0) continue;
    const c = [b.lx, 0, b.lz], seed = 3.7 + b.i * 1.93;
    if (!fire) { if (a < fxLife(BM.S_HE)) out.push({ key: "b" + b.i, t: a, fn: o => volBlast(c, BM.S_HE, Math.floor(a / FXQ) * FXQ + 1e-3, seed, 0, o) }); }
    else {
      if (a < fxLife(BM.S_INC)) out.push({ key: "i" + b.i, t: a, fn: o => volBlast([c[0], 0, c[2]], BM.S_INC, Math.floor(a / FXQ) * FXQ + 1e-3, seed, 0.22, o) });
      const R = poolR(a), tq = Math.floor(a / FXQ) * FXQ;
      if (R > 0.2) out.push({ key: "p" + b.i, t: a, fn: o => volPool(c, poolR(tq), tq + 1e-3, poolK(tq), seed, o) });
    }
  }
  for (const c of cars) { const a = T - c.burn; if (a < 0) continue; const k = (1 - sm((a - 25) / 20)) * sm(a / 1.5), tq = Math.floor(a / FXQ) * FXQ; out.push({ key: "w" + c.x + "," + c.z, t: a, fn: o => volWreck([c.x, 0.5, c.z], 4.75, tq + 1e-3, k, 5.1 + c.z, true, o) }); }
  return out;
}
function drawFX(T) {
  const fire = R20.opt.bombAbility === "fire", night = R20.light === "night", P = S.plan, close = R20.opt.bombCam === "close";
  const act = activeVolumes(T), keep = new Set(act.map(v => v.key)), t0 = performance.now();
  for (const k of [...volCache.keys()]) if (!keep.has(k)) volCache.delete(k);
  const stale = act.filter(v => { const e = volCache.get(v.key); return !e || e.tq !== Math.floor(v.t / FXQ); }).sort((a, b) => (volCache.has(a.key) ? 1 : 0) - (volCache.has(b.key) ? 1 : 0));
  for (const v of stale) {
    if (performance.now() - t0 > FX_BUDGET_MS && volCache.has(v.key)) continue;
    const o = { glow: [], lit: [] }; v.fn(o); volCache.set(v.key, { tq: Math.floor(v.t / FXQ), o });
  }
  const glowL = [], litL = [], spk = { glow: [], lit: [] };
  for (const v of act) { const e = volCache.get(v.key); if (e) { glowL.push(e.o.glow); litL.push(e.o.lit); } }
  if (S.check.ok && T >= 0 && !close) for (const b of P.bombs) {
    const a = T - b.tl; if (a < 0) continue;
    const i = b.i, cx = b.lx, cz = b.lz;
    // scorch decal: dark voxel blot on the 0.25 m grid, noisy edge (fire: under the pool, after it has burnt a while)
    if (!fire || a > 1.2) {
      const Rs = fire ? BM.POOL_R * 0.95 : 3.0;
      for (let x = Math.floor((cx - Rs * 1.3) / FXV); x <= Math.floor((cx + Rs * 1.3) / FXV); x++) for (let z = Math.floor((cz - Rs * 1.3) / FXV); z <= Math.floor((cz + Rs * 1.3) / FXV); z++) {
        const px = (x + 0.5) * FXV, pz = (z + 0.5) * FXV, d = Math.hypot(px - cx, pz - cz) / Rs, e = 0.7 + 0.55 * vnoise(px * 0.9 + i, pz * 0.9, i);
        if (d > e) continue; const j = fxH01(x, z, i); if (d > e - 0.15 && j < 0.5) continue;
        pushV(spk.lit, px, 0.075, pz, FXV, 0.03, FXV, SCORCH[Math.floor(j * 3)].r, SCORCH[Math.floor(j * 3)].g, SCORCH[Math.floor(j * 3)].b);
      }
    }
    if (!fire) {   // gore / debris specks flung outward (they come to rest on the street), sparks for the first second
      for (let j = 0; j < 160; j++) {
        const th = fxH01(i, j, 1) * 6.283, sp = 3 + 12 * Math.pow(fxH01(i, j, 2), 1.5), up = 2 + 9 * fxH01(i, j, 3), y0 = 0.6 + 1.2 * fxH01(i, j, 4);
        const tl = (up + Math.sqrt(up * up + 2 * BM.G * y0)) / BM.G, tt = Math.min(a, tl), drag = (1 - Math.exp(-1.5 * tt)) / 1.5;
        const x = cx + Math.cos(th) * sp * drag, z = cz + Math.sin(th) * sp * drag, y = tt >= tl ? 0.09 : Math.max(0.09, y0 + up * tt - 0.5 * BM.G * tt * tt);
        const s = 0.06 + 0.1 * fxH01(i, j, 5), c = GORE[j % 5];
        pushV(spk.lit, x, y, z, s, tt >= tl ? 0.03 : s, s, c.r, c.g, c.b);
        if (j < 40 && a < 1.4) { const c2 = SPARK[j % 2], ts = Math.min(a, 1.4), k = 1 - ts / 1.4; pushV(spk.glow, cx + Math.cos(th + 1) * (sp + 4) * drag * 1.2, Math.max(0.1, y0 + (up + 3) * ts - 0.5 * BM.G * ts * ts), cz + Math.sin(th + 1) * (sp + 4) * drag * 1.2, 0.1, 0.1, 0.1, c2.r * k + 0.05, c2.g * k + 0.02, c2.b * k); }
      }
    }
  }
  if (!fire && S.check.ok && !close) for (const z of zs) {   // body parts of blown-up zombies
    const a = T - z.gib; if (a < 0) continue;
    for (let j = 0; j < 10; j++) {
      const th = fxH01(j, Math.floor(z.x * 10), 7) * 6.283, up = 3 + 5 * fxH01(j, Math.floor(z.z * 10), 8), out = 3 + 4 * fxH01(j, 5, 9), tl = (up + Math.sqrt(up * up + 2 * BM.G * 0.9)) / BM.G, tt = Math.min(a, tl);
      const y = tt >= tl ? 0.12 : Math.max(0.12, 0.9 + up * tt - 0.5 * BM.G * tt * tt), c = ZB[j % 4], s = j % 3 ? 0.18 : 0.26;
      pushV(spk.lit, z.x + Math.cos(th) * out * tt, y, z.z + Math.sin(th) * out * tt, s, s, s * 1.6, c.r, c.g, c.b);
    }
  }
  glowL.push(spk.glow); litL.push(spk.lit);
  writeMesh(fxGlow, glowL); writeMesh(fxLit, litL);
  // flash + fireball lights (HE); fire lights on the pools / burning cars (warm light pools at night)
  lightsHE.forEach((L, j) => {
    let I = 0, p = null;
    if (!fire && S.check.ok && !close) for (const b of P.bombs) { if (b.i % 3 !== j) continue; const a = T - b.tl; if (a >= 0 && a < 3) { I = (night ? 70 : 14) * (Math.exp(-a / 0.15) + 0.35 * (1 - sstep(0.2, 2.5, a))); p = b; } }
    L.intensity = I; if (p) L.position.set(p.lx, 3.5, p.lz);
  });
  const burning = cars.filter(c => T >= c.burn && T - c.burn < 45);
  lightsFire.forEach((L, j) => {
    const fl = 0.8 + 0.2 * Math.sin(T * 13 + j * 2.3) * Math.sin(T * 7.1 + j), pk = night ? 26 : 6;
    if (close || !S.check.ok) { L.intensity = 0; return; }
    if (fire) { let k = 0, n = 0, zc = 0; for (const b of P.bombs) { if (Math.floor(b.i * 4 / BM.N) !== j) continue; n++; zc += b.lz; const a = T - b.tl; if (a > 0) k += poolK(a) * Math.min(1, poolR(a) / BM.POOL_R); } L.position.set(0, 2.0, zc / n); L.intensity = (k / n) * pk * fl; }
    else { const c = burning[j]; if (c) { L.position.set(c.x, 2.0, c.z); L.intensity = pk * 0.6 * fl * Math.min(1, (T - c.burn) / 1.5); } else L.intensity = 0; }
  });
}
R20.scene({ id: "bomb", label: "Abilities",
  controls: [
    { type: "seg", key: "bombAbility", label: "Ability", options: [["he", "Bombardment"], ["fire", "Flame bombardment"]], value: "he" },
    { type: "buttons", label: "Run", buttons: [["bmbFly", "Fly the run", () => { if (!S.check.ok) { say("No clear run on this heading"); return; } S.T = 0; S.running = true; }], ["bmbReset", "Reset", () => { S.T = -1; S.running = false; }]] },
    { type: "seg", key: "bombHeading", label: "Approach heading", options: [["ns", "Along the avenue (N-S)"], ["ew", "Across (E-W)"]], value: "ns" },
    { type: "seg", key: "bombCam", label: "Camera", options: [["follow", "Follow plane"], ["overview", "Overview"], ["close", "Bomber close-up"]], value: "overview" },
    { type: "check", key: "bombCorridor", label: "Flight path check", text: "Show corridor check", value: true },
  ],
  enter() {
    ground.position.y = -1;   // lab ground out of the way: the street / decals never z-fight it (software GL has a coarse depth buffer)
    volCache.clear();
    planRun();
    buildCity(); buildZombies(); buildMarker(); buildCorridor();
    plane = inst("bomber"); hideMarkers(plane); own(plane); PG = plane.userData.groups;
    seatPilots();
    if (PG.glass) PG.glass.traverse(o => { if (o.isMesh) { o.material = glassMat; o.castShadow = false; o.renderOrder = 5; } });
    cockpitLamp = new THREE.PointLight(0xffe2b0, 0, 4, 2); cockpitLamp.position.set(0, 2.1, 4.0); plane.add(cockpitLamp);
    buildParked();
    bombs = { he: [], inc: [] };
    for (let i = 0; i < BM.N; i++) for (const k of ["he", "inc"]) { const b = inst(k === "he" ? "bomb_he" : "bomb_incendiary"); hideMarkers(b); b.visible = false; own(b); bombs[k].push(b); }
    fxGlow = mkFxMesh(faceGeo, new THREE.MeshBasicMaterial({ vertexColors: true, toneMapped: false }), 90000);
    fxLit = mkFxMesh(cubeGeo, new THREE.MeshStandardMaterial({ roughness: 1, flatShading: true }), 90000);
    lightsHE = [0, 1, 2].map(() => own(new THREE.PointLight(0xffa040, 0, 40, 2)));
    lightsFire = [0, 1, 2, 3].map(() => own(new THREE.PointLight(0xff7a2a, 0, 28, 2)));
    buildUI();
    S.T = -2.5; S.running = true;
    layoutHeading(); computeFates(); this.onChange("bombCam", R20.opt.bombCam);
    corridor.visible = limiterBox.visible = !!R20.opt.bombCorridor;
  },
  exit() { ground.position.y = 0; volCache.clear(); const e = $("bmbUI"); if (e) e.remove(); ui = null; zs = []; cars = []; pilots = []; },
  onChange(k, v) {
    if (k === "bombAbility") { S.T = -1.5; S.running = S.check.ok; computeFates(); volCache.clear(); }
    if (k === "bombHeading") { layoutHeading(); computeFates(); if (S.check.ok) { S.T = -1.5; S.running = true; } if (R20.opt.bombCam === "overview") this.onChange("bombCam", "overview"); }
    if (k === "bombCorridor") { corridor.visible = limiterBox.visible = v; }
    if (k === "bombCam" && v === "overview") { if (R20.opt.bombHeading === "ew") { controls.target.set(6, 8, 0); camera.position.set(-40, 82, -92); } else { controls.target.set(0, 2, 3); camera.position.set(-14, 48, -62); } }
    if (k === "bombCam" && v === "close") { const [ax, az] = BM.APRON; controls.target.set(ax - 4, 1.5, az + 3); camera.position.set(ax + 2, 22, az + 47); }
  },
  onLight() { paintWindows(); },
  update(dt) {
    if (S.running) S.T += dt;
    const T = S.T;
    poseAll(T); drawFX(T);
    if (R20.opt.bombCam === "follow") { const p = plane.position; controls.target.set(p.x, p.y * 0.45, p.z + 18); camera.position.set(p.x + 26, p.y + 13, p.z - 46); }
    updateUI();
  },
  beforeRender() {   // steep sun for this scene: the bomber's shadow falls on the avenue; light far enough to see the plane
    const c = controls.target; key.position.set(c.x + 4, c.y + 80, c.z + 52); key.target.position.copy(c);
    const sc = key.shadow.camera, span = Math.max(sc.right, 40); sc.left = sc.bottom = -span; sc.right = sc.top = span; sc.far = 300; sc.updateProjectionMatrix();
  },
  afterRender() {
    if (!ui) return;
    const chk = S.check, show = !!R20.opt.bombCorridor && R20.opt.bombCam !== "close", h = R20.opt.bombHeading, b = BLD[chk.lim];
    placeLabel("bmbLblC", new THREE.Vector3(h === "ns" ? 0 : -50, (chk.ok ? chk.alt : BM.CEIL) + 2.6, h === "ns" ? -50 : 0), show ? (chk.ok
      ? "Run corridor " + (BM.HALF * 2) + " m wide · alt " + chk.alt.toFixed(1) + " m · clear" : "Corridor blocked · ceiling " + BM.CEIL + " m") : "", chk.ok ? "ok" : "bad");
    placeLabel("bmbLblL", new THREE.Vector3((b[0] + b[1]) / 2, b[4] + 1.5, (b[2] + b[3]) / 2), show ? (chk.ok
      ? "Tallest under the wing: " + b[4] + " m (+" + BM.CLEAR + " m clearance)" : "Blocks the run: " + b[4] + " m &gt; ceiling " + BM.CEIL + " m") : "", chk.ok ? "amb" : "bad");
  },
  info() {
    const m = ALL.bomber, chk = S.check || runCheck("ns"), fire = R20.opt.bombAbility === "fire";
    return [["Span / length", m.dims.span + " m / " + m.dims.length.toFixed(1) + " m (real B-2: 52.4 / 21 m)"], ["Voxels", "airframe 10 cm hollow shell (" + m.dims.voxels + "), bombs 5 cm"],
      ["Cockpit", "2 seats at window level, pilots 1.7 m, heads behind the windscreen"], ["Run speed", BM.V + " m/s (" + Math.round(BM.V * 3.6) + " km/h)"],
      ["Run altitude", chk.ok ? chk.alt.toFixed(1) + " m (roofline " + chk.maxH + " m + " + BM.CLEAR + " m under the belly)" : "refused (" + chk.maxH + " m on line)"],
      ["Corridor", (BM.HALF * 2) + " m (span + 2 m) > " + BM.CANYON + " m canyon: over the block"], ["Bombs per run", BM.N + (fire ? " incendiary (2.0 m)" : " HE (2.4 m)") + ", 2 bays"],
      ["FX", fire ? "engine blast s " + BM.S_INC + " (redder) + flamer pools R " + BM.POOL_R + " m" : "engine blast s " + BM.S_HE + ", life " + fxLife(BM.S_HE).toFixed(1) + " s, 0.25 m voxels"],
      ["Strip", (BM.STRIP[1] - BM.STRIP[0] + 8) + " x " + BM.STRIP_W + " m"], ["Cost / cooldown", "$" + BM.COST[fire ? "fire" : "he"] + " / " + BM.COOL[fire ? "fire" : "he"] + " s (proposed)"]];
  },
  notes: [
    ["Scale", "Now near real size: 40 m span (real B-2: 52 m), built at 10 cm voxels with two seated pilots. 52 m would cover more than one city block; keep 40 m or go full size?"],
    ["Cost and cooldown", "Proposed $600 / 120 s (Bombardment) and $750 / 150 s (Flame). One run per call, 12 bombs on a 40 m strip. Too cheap or too dear against $3k mid-game?"],
    ["Fire spread", "The pools stay on the strip and burn out in ~15 s; cars caught in them burn as wrecks. Should fire spread further, or hurt our own soldiers in the strip?"],
    ["Refused runs", "When no heading fits (tower on the line) the call is refused with a red corridor. Or should the game auto-pick the nearest heading that fits?"],
    ["Sound", "Proposal: distant jet rumble that rises from ~3 s before the pass, bay-door clunk, whistle of falling bombs, then the blasts (or a whoosh + crackle for fire). OK?"],
  ],
});
window.__bomb = {
  setT(t) { S.T = t; S.running = false; }, at(dt, i) { S.T = S.plan.bombs[i || 0].tl + dt; S.running = false; }, run() { S.T = 0; S.running = true; }, get T() { return S.T; },
  set(k, v) { R20.opt[k] = v; R20.cur.onChange && R20.cur.onChange(k, v); renderControls(); updateInfo(); },
  light(n) { R20.light = n; setLight(n); R20.cur.onLight && R20.cur.onLight(n); document.querySelectorAll('.seg[data-group="light"] button').forEach(b => b.setAttribute("aria-pressed", String(b.dataset.v === n))); },
  cam(p, t) { camera.position.set(p[0], p[1], p[2]); controls.target.set(t[0], t[1], t[2]); },
};
}
