// R20 Lab content module 3 (preview only, PENDING OWNER REVIEW): Abilities tab -> Bombardment / Flame bombardment.
// A city block mock (street canyon), the target-marking UI, the bomber's run along the street, HE and incendiary FX.
// Everything in the run is a pure function of the run time T (scrub-safe: window.__bomb.setT(t)).
{
registerVehicleModel("bomber", buildBomber()); registerVehicleModel("bomb_he", buildBomb("he")); registerVehicleModel("bomb_incendiary", buildBomb("incendiary"));
const BM = { V: 30, Z0: -130, K: 0.8, G: 9.8, N: 12, STRIP: [-16, 16], STRIP_W: 9, CEIL: 28, CLEAR: 3.5, HALF: BOMBER.SPAN / 2 + 1, CANYON: 18,
             COST: { he: 600, fire: 750 }, COOL: { he: 120, fire: 150 }, RUN_END: 9 };
// city block: [x0, x1, z0, z1, height, facade]; the avenue runs N-S (along Z), kerb-to-kerb 12 m, facade-to-facade 19 m
const BLD = [
  [-21, -9.5, -48, -30, 10.5, "#8c7f6e"], [-19, -9.5, -28, -12, 16.5, "#6f7378"], [-20, -9.5, -10, 8, 7.5, "#9a8b78"], [-22, -9.5, 10, 26, 13.5, "#7a6a5c"], [-18, -9.5, 28, 46, 9, "#858a80"],
  [9.5, 20, -46, -28, 12, "#a39a88"], [9.5, 18, -26, -6, 6, "#6b6460"], [9.5, 19, -4, 14, 18, "#7d8590"], [9.5, 21, 16, 40, 10.5, "#8a7a6a"],
  [24, 38, -8, 8, 34, "#5f666e"], [-36, -24, -12, 6, 22, "#77705f"],
];
const hh = (i, j) => { const s = Math.sin(i * 12.9898 + j * 78.233) * 43758.5453; return s - Math.floor(s); };
const sm = x => x <= 0 ? 0 : x >= 1 ? 1 : x * x * (3 - 2 * x);
const CC = hex => new THREE.Color(hex).convertSRGBToLinear();
const COL = Object.fromEntries(Object.entries({ white: "#fff6d8", yel: "#ffd25a", amb: "#ffa53a", ora: "#ff7a22", red: "#c8451c", dred: "#7a2a14",
  smk0: "#2b2826", smk1: "#45413c", smk2: "#67625b", asph: "#2f2f2d", conc: "#8d8a80", scorch: "#1d1b19", scorch2: "#2a2622", ash: "#6a655c", ash2: "#8a857b",
  ember: "#ffb347", ember2: "#ff6a1a", gib: "#5d2a22", gib2: "#7d8a45" }).map(([k, v]) => [k, CC(v)]));
const softp = (u, w) => w * Math.log(1 + Math.exp(u / w));

function runCheck(heading) {   // straight run, constant altitude over the whole level segment; refuse if above the ceiling
  let maxH = 0, lim = -1;
  BLD.forEach((b, i) => {
    const hit = heading === "ns" ? (b[0] < BM.HALF && b[1] > -BM.HALF && b[3] > -70 && b[2] < 60) : (b[2] < BM.HALF && b[3] > -BM.HALF && b[1] > -70 && b[0] < 60);
    if (hit && b[4] > maxH) { maxH = b[4]; lim = i; }
  });
  const alt = maxH + BM.CLEAR + 0.5;
  return { maxH, lim, alt, ok: alt <= BM.CEIL };
}
const S = { T: -2.5, running: false, plan: null, he: [], inc: [] };
const yOf = z => S.plan.alt + 0.25 * softp(-60 - z, 6) + 0.35 * softp(z - 45, 6);
function planRun() {   // release points from the drop ballistics (gravity + horizontal drag) so the stick lands on the strip
  const A = runCheck("ns").alt, P = { alt: A, bombs: [] };
  S.plan = P;
  for (let i = 0; i < BM.N; i++) {
    const side = i % 2 ? 1 : -1, lz = BM.STRIP[0] + (BM.STRIP[1] - BM.STRIP[0]) * i / (BM.N - 1), lx = side * 2.2 + (hh(i, 3) - 0.5) * 0.8, bx = side * 1.25;
    let zr = lz - 30, tf = 2, y0 = A;
    for (let it = 0; it < 4; it++) { y0 = yOf(zr) - 0.7; tf = Math.sqrt(2 * y0 / BM.G); zr = lz - BM.V * (1 - Math.exp(-BM.K * tf)) / BM.K; }
    const tr = (zr - BM.Z0) / BM.V;
    P.bombs.push({ i, bx, y0, zr, tr, tf, tl: tr + tf, lx, lz, vx: (lx - bx) / tf });
  }
  P.tOpen = P.bombs[0].tr - 1.1; P.tClose = P.bombs[BM.N - 1].tr + 0.7;
}

// ---- flame sheet cells (0.75 m) and fates
const CELL = 0.75;
let cells = [];
function planFire() {
  cells = [];
  for (let x = -BM.STRIP_W / 2 - 0.75; x <= BM.STRIP_W / 2 + 0.76; x += CELL) for (let z = BM.STRIP[0] - 4; z <= BM.STRIP[1] + 4; z += CELL) {
    let tig = Infinity, str = 0;
    for (const b of S.plan.bombs) { const d = Math.hypot(x - b.lx, z - b.lz); if (d < 4.6) { tig = Math.min(tig, b.tl + d / 7); str = Math.max(str, 1 - d / 4.6); } }
    if (tig < Infinity && hh(x * 3.1, z * 1.7) > 0.12) cells.push({ x, z, tig, str: 0.35 + 0.65 * str, life: 9 + 3 * hh(x, z), sd: hh(z, x) * 6.28 });
  }
}
function cellAt(x, z) { let best = null, bd = 1e9; for (const c of cells) { const d = Math.abs(c.x - x) + Math.abs(c.z - z); if (d < bd) { bd = d; best = c; } } return bd < 1.2 ? best : null; }

// ---- scene objects
let plane, PG, bombs = { he: [], inc: [] }, glow, solid, lightsHE = [], lightsFire = [], zs = [], cars = [], mark, corridor, limiterBox, winMesh, winCols, tags = {}, ui = null;
const charMat = new THREE.MeshStandardMaterial({ vertexColors: true, color: new THREE.Color("#3a332c"), roughness: 1, flatShading: true });
const carBurnt = matC("#2a2622", 0.95);
function hideMarkers(r) { r.userData.markers.forEach(m => m.visible = false); }
function meshesOf(r) { const out = []; r.traverse(o => { if (o.isMesh) out.push({ o, mat: o.material }); }); return out; }
function mkPool(mat, cap) { const m = new THREE.InstancedMesh(cubeGeo, mat, cap); m.instanceColor = new THREE.InstancedBufferAttribute(new Float32Array(cap * 3), 3); m.frustumCulled = false; m.count = 0; own(m); return { m, n: 0, cap }; }
function put(P, x, y, z, sx, sy, sz, c) {
  if (P.n >= P.cap) return; const a = P.m.instanceMatrix.array, o = P.n * 16;
  a[o] = sx; a[o + 1] = 0; a[o + 2] = 0; a[o + 3] = 0; a[o + 4] = 0; a[o + 5] = sy; a[o + 6] = 0; a[o + 7] = 0; a[o + 8] = 0; a[o + 9] = 0; a[o + 10] = sz; a[o + 11] = 0; a[o + 12] = x; a[o + 13] = y; a[o + 14] = z; a[o + 15] = 1;
  const k = P.n * 3, cc = P.m.instanceColor.array; cc[k] = c.r; cc[k + 1] = c.g; cc[k + 2] = c.b; P.n++;
}
function flush(P) { P.m.count = P.n; P.m.instanceMatrix.needsUpdate = true; P.m.instanceColor.needsUpdate = true; P.n = 0; }
const rampFire = f => f < 0.25 ? COL.yel : f < 0.5 ? COL.amb : f < 0.78 ? COL.ora : COL.red;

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
    for (const b of S.plan.bombs) {
      const d = Math.hypot(a.x - b.lx, a.z - b.lz);
      if (!fire) { if (d < 3.2) a.gib = Math.min(a.gib, b.tl); else if (d < 7) a.knock = Math.min(a.knock, b.tl); }
    }
    if (fire) { const c = cellAt(a.x, a.z); if (c) a.burn = c.tig + 0.2; }
  }
  for (const c of cars) { c.burn = Infinity; for (const b of S.plan.bombs) if (Math.hypot(c.x - b.lx, c.z - b.lz) < (fire ? 4.2 : 5)) c.burn = Math.min(c.burn, b.tl + (fire ? 1.5 : 0.05)); }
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
  const len = 130, w = BM.HALF * 2, hgt = 3.2;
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

// ---- per-frame state from T
function poseAll(T) {
  const fire = R20.opt.bombAbility === "fire", P = S.plan, flying = S.check.ok && T >= 0 && T <= BM.RUN_END;
  // plane
  const z = BM.Z0 + BM.V * Math.max(0, T), y = yOf(z), slope = (yOf(z + 1) - yOf(z - 1)) / 2;
  plane.visible = flying || R20.opt.bombCam === "close";
  plane.position.set(0, y, z); plane.rotation.set(-Math.atan(slope), 0, 0);
  const o = sm((T - P.tOpen) / 0.6) - sm((T - P.tClose) / 0.6);
  for (const d of ALL.bomber.doors) PG[d.part].rotation.z = d.openAngle * o;
  // bombs
  const list = fire ? bombs.inc : bombs.he, other = fire ? bombs.he : bombs.inc;
  other.forEach(b => b.visible = false);
  P.bombs.forEach((b, i) => {
    const m = list[i], a = T - b.tr;
    if (!S.check.ok || a < 0 || a >= b.tf) { m.visible = false; return; }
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
  for (const c of cars) { const b = S.check.ok && T >= c.burn; for (const m of c.ms) m.o.material = b ? carBurnt : m.mat; }
  // marker fades after the first impact
  const mf = 1 - sm((T - P.bombs[0].tl) / 1.5) * 0.85;
  mark.userData.mats[0].opacity = 0.17 * mf; mark.userData.mats[1].opacity = 0.85 * mf;
}
function drawFX(T) {
  const fire = R20.opt.bombAbility === "fire", night = R20.light === "night", P = S.plan;
  if (S.check.ok && T >= 0) for (const b of P.bombs) {
    const a = T - b.tl; if (a < 0) continue;
    const cx = b.lx, cz = b.lz, i = b.i;
    // scorch decal (both kinds)
    for (let j = 0; j < 9; j++) { const r = j ? 0.8 + 1.4 * hh(i, j) : 0, an = j * 0.9 + i; const s = fire ? 1.2 : 1.6 - 0.1 * j; put(solid, cx + Math.cos(an) * r, 0.07, cz + Math.sin(an) * r, s, 0.04, s, j % 3 ? COL.scorch : COL.scorch2); }
    if (!fire) {
      if (a < 0.09) put(glow, cx, 2.2, cz, 5.5, 5.5, 5.5, COL.white);
      if (a < 1.1) for (let j = 0; j < 24; j++) {
        const th = hh(i, j) * 6.28, ph = 0.1 + hh(j, i) * 1.3, r = 4.2 * (1 - Math.exp(-7 * a)) * (0.45 + 0.55 * hh(i + 9, j));
        const s = (1.8 + 1.6 * a) * (1 - sm((a - 0.6) / 0.5)) * (0.7 + 0.6 * hh(j, 3));
        const f = a * 1.25 + hh(i, j + 40) * 0.25;
        put(glow, cx + Math.cos(th) * Math.cos(ph) * r, 0.8 + Math.sin(ph) * r + 1.6 * a, cz + Math.sin(th) * Math.cos(ph) * r, s, s, s, f < 0.15 ? COL.white : rampFire(f));
      }
      if (a > 0.25 && a < 6) for (let j = 0; j < 26; j++) {
        const s0 = (a - 0.25) / 5.75, th = hh(i, j + 20) * 6.28, r = 1.2 + 2.6 * Math.sqrt(s0);
        const sz = (0.9 + 1.8 * s0) * (1 - sm((s0 - 0.7) / 0.3)) * (0.7 + 0.5 * hh(j, 21));
        put(solid, cx + Math.cos(th) * r, 1.6 + 9 * s0 * (0.4 + 0.8 * hh(j, 22)), cz + Math.sin(th) * r + s0 * 1.5, sz, sz, sz, s0 < 0.1 ? COL.dred : j % 3 ? COL.smk1 : COL.smk0);
      }
      for (let j = 0; j < 12; j++) {   // debris: ballistic, comes to rest as rubble
        const th = hh(i, j + 60) * 6.28, up = 7 + 6 * hh(j, 61), out = 3 + 5 * hh(j, 62);
        let tt = Math.min(a, (up + Math.sqrt(up * up + 2 * BM.G * 0.15)) / BM.G);
        const y = Math.max(0.15, 0.15 + up * tt - 0.5 * BM.G * tt * tt), s = j % 3 ? 0.3 : 0.45;
        put(solid, cx + Math.cos(th) * out * tt, y, cz + Math.sin(th) * out * tt, s, s, s, j % 2 ? COL.asph : COL.conc);
      }
    } else {
      if (a < 0.6) for (let j = 0; j < 10; j++) {
        const th = hh(i, j) * 6.28, r = 2.4 * (1 - Math.exp(-8 * a)), s = (1.0 + a) * (1 - sm((a - 0.35) / 0.25));
        put(glow, cx + Math.cos(th) * r, 0.5 + hh(j, i) * 1.5 + a * 2, cz + Math.sin(th) * r, s, s, s, a < 0.08 ? COL.white : j % 2 ? COL.amb : COL.ora);
      }
      if (a < 0.9) for (let j = 0; j < 10; j++) {   // splashing incendiary blobs
        const th = hh(i, j + 30) * 6.28, up = 3 + 3 * hh(j, 31), out = 3 + 4 * hh(j, 32), tt = a, y = 0.2 + up * tt - 0.5 * BM.G * tt * tt;
        if (y > 0.1) put(glow, cx + Math.cos(th) * out * tt, y, cz + Math.sin(th) * out * tt, 0.25, 0.25, 0.25, COL.yel);
      }
    }
  }
  // gibs (HE)
  if (!fire) for (const z of zs) { const a = T - z.gib; if (a < 0 || a > 1.6) continue; for (let j = 0; j < 7; j++) { const th = hh(j, z.x) * 6.28, up = 4 + 4 * hh(z.z, j), out = 4 + 3 * hh(j, 5); let tt = Math.min(a, (2 * up) / BM.G + 0.05); const y = Math.max(0.1, 0.8 + up * tt - 0.5 * BM.G * tt * tt); put(solid, z.x + Math.cos(th) * out * tt, y, z.z + Math.sin(th) * out * tt, 0.18, 0.18, 0.18, j % 3 ? COL.gib : COL.gib2); } }
  // fire sheet, embers, smoke (incendiary)
  let burnSum = [0, 0, 0, 0];
  if (fire && S.check.ok && T >= 0) {
    for (const c of cells) {
      const a = T - c.tig; if (a < 0) continue;
      if (a > 1) put(solid, c.x, 0.065, c.z, CELL, 0.04, CELL, hh(c.x, c.z) > 0.5 ? COL.scorch : COL.scorch2);
      const I = sm(a / 0.4) * (1 - sm((a - c.life + 3.5) / 3.5)); if (I <= 0.02) continue;
      const q = Math.floor((c.z - BM.STRIP[0] + 4) / 12); if (q >= 0 && q < 4) burnSum[q] += I;
      const fl = 0.5 + 0.5 * Math.sin(T * 9 + c.sd) * Math.sin(T * 5.3 + c.sd * 2.1);
      const n = Math.round(I * c.str * (0.2 + 3.6 * fl + 1.4 * hh(c.x, c.z + 1)));
      for (let v = 0; v < n; v++) { const s = CELL * (1 - v * 0.17), jx = Math.sin(T * 7 + c.sd + v) * 0.08; put(glow, c.x + jx, 0.32 + v * 0.62, c.z + jx * 0.7, s, 0.66, s, rampFire(v / Math.max(n, 3) + 0.05 * fl)); }
    }
    for (let j = 0; j < 110 && cells.length; j++) {   // embers
      const c = cells[(j * 37) % cells.length], per = 1.8 + hh(j, 1), u = ((T + hh(j, 2) * per) % per) / per, a = T - c.tig;
      if (a < 0.5 || a > c.life) continue;
      put(glow, c.x + Math.sin(u * 6 + j) * 0.8, 0.6 + u * 6.5, c.z + u * 1.2, 0.13, 0.13, 0.13, j % 2 ? COL.ember : COL.ember2);
    }
    for (let pl = 0; pl < 7; pl++) {   // smoke plumes: small lit voxels, rising and drifting downwind
      const c = cells[Math.floor((pl + 0.5) / 7 * cells.length)], a = T - c.tig; if (a < 0.8 || a > c.life + 1.5) continue;
      const k = Math.min(1, (a - 0.8) / 1.5) * (1 - sm((a - c.life) / 1.5));
      for (let j = 0; j < 22; j++) {
        const per = 3.5 + 1.5 * hh(j, pl), u = ((T + hh(j, pl + 9) * per) % per) / per, sz = (0.35 + 1.1 * u) * k;
        const sw = Math.sin(u * 5 + j) * (0.5 + 1.6 * u);
        put(solid, c.x + sw + u * 3, 2.5 + u * 13 + hh(j, 3) * 1.5, c.z + Math.cos(u * 4 + j) * (0.4 + 1.2 * u) + u * 2, sz, sz, sz, u < 0.12 ? COL.dred : j % 3 ? COL.smk0 : COL.smk1);
      }
    }
    for (const z of zs) {   // burning bodies
      const a = T - z.burn, ash0 = z.burn + (z.corpse ? 4.5 : 6.5);
      if (a < 0) continue;
      if (T < ash0 + 2) for (let j = 0; j < 6; j++) { const fl = 0.5 + 0.5 * Math.sin(T * 11 + j * 2 + z.x); const lying = z.corpse || T > z.burn + 1.6; put(glow, z.x + (hh(j, z.z) - 0.5) * (lying ? 0.5 : 0.4), (lying ? 0.25 : 0.4 + j * 0.22) + fl * 0.25, z.z + (hh(z.x, j) - 0.5) * (lying ? 1.4 : 0.4), 0.22, 0.3 + fl * 0.2, 0.22, rampFire(fl * 0.8)); }
      if (T > ash0 + 0.8) { const k = sm((T - ash0 - 0.8) / 1.4); for (let j = 0; j < 5; j++) put(solid, z.x + (hh(j, z.z + 3) - 0.5) * 0.6, 0.05, z.z + (hh(z.x + 3, j) - 0.5) * 1.4, 0.4 * k, 0.1 * k, 0.5 * k, j % 2 ? COL.ash : COL.ash2); }
    }
  }
  flush(glow); flush(solid);
  // flash lights (HE) and fire lights (incendiary); constant light count, intensity only
  lightsHE.forEach((L, j) => {
    let I = 0, p = null;
    if (!fire && S.check.ok) for (const b of P.bombs) { if (b.i % 3 !== j) continue; const a = T - b.tl; if (a >= 0 && a < 0.7) { I = (night ? 40 : 10) * Math.pow(1 - a / 0.7, 2); p = b; } }
    L.intensity = I; if (p) L.position.set(p.lx, 3, p.lz);
  });
  lightsFire.forEach((L, j) => { const fl = 0.8 + 0.2 * Math.sin(T * 13 + j * 2.3) * Math.sin(T * 7.1 + j); L.intensity = Math.min(1, burnSum[j] / 40) * (night ? 16 : 5) * fl; });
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
    planRun(); planFire();
    buildCity(); buildZombies(); buildMarker(); buildCorridor();
    plane = inst("bomber"); hideMarkers(plane); own(plane); PG = plane.userData.groups;
    bombs = { he: [], inc: [] };
    for (let i = 0; i < BM.N; i++) for (const k of ["he", "inc"]) { const b = inst(k === "he" ? "bomb_he" : "bomb_incendiary"); hideMarkers(b); b.visible = false; own(b); bombs[k].push(b); }
    glow = mkPool(new THREE.MeshBasicMaterial({ toneMapped: false }), 4000);
    solid = mkPool(new THREE.MeshStandardMaterial({ roughness: 1, flatShading: true }), 4000);
    lightsHE = [0, 1, 2].map(() => own(new THREE.PointLight(0xffb04a, 0, 45, 2)));
    lightsFire = [0, 1, 2, 3].map(j => { const L = own(new THREE.PointLight(0xff7a2a, 0, 30, 2)); L.position.set(0, 2.2, BM.STRIP[0] - 2 + j * 12); return L; });
    buildUI();
    S.T = -2.5; S.running = true;
    layoutHeading(); computeFates(); this.onChange("bombCam", R20.opt.bombCam);
    corridor.visible = limiterBox.visible = !!R20.opt.bombCorridor;
  },
  exit() { ground.position.y = 0; const e = $("bmbUI"); if (e) e.remove(); ui = null; zs = []; cars = []; },
  onChange(k, v) {
    if (k === "bombAbility") { S.T = -1.5; S.running = S.check.ok; computeFates(); }
    if (k === "bombHeading") { layoutHeading(); computeFates(); if (S.check.ok) { S.T = -1.5; S.running = true; } if (R20.opt.bombCam === "overview") this.onChange("bombCam", "overview"); }
    if (k === "bombCorridor") { corridor.visible = limiterBox.visible = v; }
    if (k === "bombCam" && v === "overview") { if (R20.opt.bombHeading === "ew") { controls.target.set(6, 8, 0); camera.position.set(-40, 82, -92); } else { controls.target.set(0, 1, 3); camera.position.set(-12, 44, -58); } }
  },
  onLight() { paintWindows(); },
  update(dt) {
    if (S.running) S.T += dt;
    const T = S.T;
    poseAll(T); drawFX(T);
    const cam = R20.opt.bombCam;
    if (cam === "follow") { const p = plane.position; controls.target.set(p.x, p.y * 0.4, p.z + 14); camera.position.set(p.x + 16, p.y + 9, p.z - 30); }
    if (cam === "close") { const p = plane.position; controls.target.set(p.x, p.y - 0.3, p.z); if (!S.closeSet || S.closeSet !== Math.round(p.z)) { S.closeSet = Math.round(p.z); camera.position.set(p.x - 3, p.y + 9, p.z + 33); } }
    updateUI();
  },
  beforeRender() {   // steep sun for this scene: the bomber's shadow falls on the avenue; light far enough to see the plane
    const c = controls.target; key.position.set(c.x + 4, c.y + 80, c.z + 52); key.target.position.copy(c);
    const sc = key.shadow.camera, span = Math.max(sc.right, 40); sc.left = sc.bottom = -span; sc.right = sc.top = span; sc.far = 300; sc.updateProjectionMatrix();
  },
  afterRender() {
    if (!ui) return;
    const chk = S.check, show = !!R20.opt.bombCorridor, h = R20.opt.bombHeading, b = BLD[chk.lim];
    placeLabel("bmbLblC", new THREE.Vector3(h === "ns" ? 0 : -50, (chk.ok ? chk.alt : BM.CEIL) + 2.6, h === "ns" ? -50 : 0), show ? (chk.ok
      ? "Run corridor " + (BM.HALF * 2) + " m wide · alt " + chk.alt.toFixed(1) + " m · clear" : "Corridor blocked · ceiling " + BM.CEIL + " m") : "", chk.ok ? "ok" : "bad");
    placeLabel("bmbLblL", new THREE.Vector3((b[0] + b[1]) / 2, b[4] + 1.5, (b[2] + b[3]) / 2), show ? (chk.ok
      ? "Tallest on the line: " + b[4] + " m (+" + BM.CLEAR + " m clearance)" : "Blocks the run: " + b[4] + " m &gt; ceiling " + BM.CEIL + " m") : "", chk.ok ? "amb" : "bad");
  },
  info() {
    const m = ALL.bomber, chk = S.check || runCheck("ns"), fire = R20.opt.bombAbility === "fire";
    return [["Span / length", m.dims.span + " m / " + m.dims.length.toFixed(1) + " m (miniature; real 52 m)"], ["Voxels", "airframe 25 cm (" + m.dims.voxels + "), doors 12.5 cm, bombs 5 cm"],
      ["Run speed", BM.V + " m/s (" + Math.round(BM.V * 3.6) + " km/h)"], ["Run altitude", chk.ok ? chk.alt.toFixed(1) + " m (roofline " + chk.maxH + " m + " + BM.CLEAR + ")" : "refused (" + chk.maxH + " m on line)"],
      ["Canyon fit", "facades " + BM.CANYON + " m apart < span + 2 m: over the roofline"], ["Bombs per run", BM.N + (fire ? " incendiary" : " HE") + ", 2 bays"],
      ["Strip", (BM.STRIP[1] - BM.STRIP[0] + 8) + " x " + BM.STRIP_W + " m"], ["Cost / cooldown", "$" + BM.COST[fire ? "fire" : "he"] + " / " + BM.COOL[fire ? "fire" : "he"] + " s (proposed)"]];
  },
  notes: [
    ["Scale", "The bomber is a 24 m-span miniature (real B-2: 52 m). Still wider than our 19 m avenue, so it always runs just over the roofline, never inside the canyon. Keep 24 m, or shrink to ~16 m so it can drop into wide avenues?"],
    ["Cost and cooldown", "Proposed $600 / 120 s (Bombardment) and $750 / 150 s (Flame). One run per call, 12 bombs on a 40 m strip. Too cheap or too dear against $3k mid-game?"],
    ["Fire spread", "Here the fire stays on the strip and burns out in ~12 s. Should it spread to cars and buildings, and hurt our own soldiers inside the strip?"],
    ["Refused runs", "When no heading fits (tower on the line) the call is refused with a red corridor. Or should the game auto-pick the nearest heading that fits?"],
    ["Sound", "Proposal: distant jet rumble that rises from ~3 s before the pass, bay-door clunk, whistle of falling bombs, then the blasts (or a whoosh + crackle for fire). OK?"],
  ],
});
window.__bomb = {
  setT(t) { S.T = t; S.running = false; }, run() { S.T = 0; S.running = true; }, get T() { return S.T; },
  set(k, v) { R20.opt[k] = v; R20.cur.onChange && R20.cur.onChange(k, v); renderControls(); updateInfo(); },
  light(n) { R20.light = n; setLight(n); R20.cur.onLight && R20.cur.onLight(n); },
};
}
