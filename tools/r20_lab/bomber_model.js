/* ---------------------------------------------------------------------------------------------------------------
   BOMBER + BOMBS (R20 Lab, preview; PENDING OWNER REVIEW). Renderer-free library code, evaluated after the military
   + vehicle libraries in the same scope (uses pal / PAL / propSet / B / PROP_M). No DOM, no three.js.

   v2 (owner 2026-11-29: "match the pixel size of units, people can sit in it"): generic B-2-style stealth flying
   wing (original voxel model, no insignia, no markings) at NEAR REAL SIZE next to the 1.7 m soldiers:
   span 40 m (real B-2: 52.4 m; 0.76x keeps it inside one city block), length 17.75 m, hull 2.6 m thick at the
   centre + a 0.75 m cockpit bulge. The 2-seat cockpit has a 1.7 m-tall pilot seated with ~0.95 m of headroom.
   VOXELS: 10 cm (2x the 5 cm prop / Humvee voxel; at 5 cm the hollow shell would be ~4x the cells, too heavy for the
   lab mesher), hollow shell 1 voxel thick (2 around the cockpit, interior layer dark), bomb-bay doors 10 cm,
   bombs 5 cm (PROP_M). Axes: Y up, front = +Z, model's left = +X, origin = wing centre, flat belly at y = -0.8 m.
   Design: smooth blended centre hump rising into the wing, straight 33 deg leading edges, "double-W" saw-tooth
   trailing edge (segments parallel to the leading edges), cockpit bulge with 4 angled panes (2 front, 2 side:
   real openings, the seats / consoles / pilots are visible through them), serrated S-lip intakes sunk into the upper
   surface ahead of the engine humps, flat exhaust troughs to the trailing edge, panel lines + tone shifts, lighter
   leading edge, landing-gear door outlines and two bomb bays (4 door parts, hinged on their long edges) underneath.
   Sets are stored relative to their pivots (cells); pivots in metres.
   --------------------------------------------------------------------------------------------------------------- */
pal("b2Skin", "#3b4048", 0.03, 2); pal("b2Skin2", "#383d45", 0.03, 2); pal("b2Skin3", "#3f444c", 0.03, 2); pal("b2Dark", "#2f343b", 0.03, 2);
pal("b2Edge", "#4a5059", 0.03, 2); pal("b2Line", "#2a2e34", 0.02, 2); pal("b2Belly", "#353a41", 0.03, 2); pal("b2GearLine", "#24282e", 0.02, 2);
pal("b2Intake", "#0d0e10", 0.02); pal("b2Exhaust", "#2b2825", 0.06, 2); pal("b2Interior", "#2a2d31", 0.04); pal("b2Floor", "#1f2124", 0.04);
pal("b2Seat", "#4a4a42", 0.05); pal("b2Console", "#16181b", 0.03); pal("b2Screen", "#7fd0ff", 0, 1); pal("b2Bay", "#5d636a", 0.04, 2);
pal("b2NavRed", "#ff3b2a", 0, 1); pal("b2NavGreen", "#45ff7a", 0, 1);
pal("bombOlive", "#59603d", 0.05, 2); pal("bombFin", "#64676b", 0.04, 2); pal("bombGrey", "#4d5054", 0.05, 2); pal("bombRed", "#a3301e", 0.03);

const BOMBER = {
  SPAN: 40, CELL: 0.1, NOSE: 8.0, LE_SLOPE: Math.tan(33 * Math.PI / 180), BELLY: -0.8,
  TE: [[0, -9.75], [3.33, -7.58], [6.67, -9.75], [10.83, -7.05], [15, -9.75], [20, -6.5]],   // |x| m -> z m
  BAY: { x: [0.5, 2.7], z: [-3.5, 1.5] },                       // one bay each side of the centreline (metres)
  BAY_DROP: [[1.6, -1.1, -1.0], [-1.6, -1.1, -1.0]],             // bomb release points (metres, model space)
  SEATS: [[0.8, 0.1, 3.55], [-0.8, 0.1, 3.55]],                   // pilot seat: [x, seat top y, hip z] (facing +Z)
  GEAR: [[0, 5.9], [4.3, 0.8], [-4.3, 0.8]],                    // gear legs (x, z) for a parked display
};
function bomberTE(ax) { const T = BOMBER.TE; for (let i = 1; i < T.length; i++) if (ax <= T[i][0]) { const [x0, z0] = T[i - 1], [x1, z1] = T[i]; return z0 + (z1 - z0) * (ax - x0) / (x1 - x0); } return T[T.length - 1][1]; }
function bomberLE(ax) { return BOMBER.NOSE - ax * BOMBER.LE_SLOPE; }
function buildBomber() {
  const C = BOMBER.CELL, HS = BOMBER.SPAN / 2, body = propSet(1);
  const ss = (a, b, x) => { const t = Math.max(0, Math.min(1, (x - a) / (b - a))); return t * t * (3 - 2 * t); };
  const NX = Math.round(HS / C), KZ0 = -100, KZ1 = 82, W = 2 * NX, D = KZ1 - KZ0;
  const idx = (i, k) => (i + NX) * D + (k - KZ0);
  const TOP = new Int16Array(W * D).fill(-999), BOT = new Int16Array(W * D).fill(999), INFO = new Array(W * D);
  const saw = v => { const m = ((v % 2) + 2) % 2; return Math.abs(m - 1); };
  const NAC = 4.6;
  // ---- heightfield (metres -> cells)
  for (let i = -NX; i < NX; i++) for (let k = KZ0; k < KZ1; k++) {
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C, ax = Math.abs(xm);
    const zl = bomberLE(ax), zt = bomberTE(ax);
    if (zm > zl || zm < zt) continue;
    const chord = zl - zt, u = (zl - zm) / chord;
    const t = (0.09 * chord + 1.0 * Math.exp(-Math.pow(ax / 4.0, 2))) * Math.pow(u, 0.7) * (1 - u) / 0.316;
    let top = 0.7 * t + 0.75 * Math.exp(-Math.pow(ax / 2.1, 4)) * Math.exp(-Math.pow((zm - 3.4) / 2.6, 4));
    const cw = 1 - ss(2.8, 3.6, ax), uw = ss(0.1, 0.2, u) * (1 - ss(0.8, 0.9, u));
    const bot = -Math.max(0.3 * t, 0.8 * cw * uw);
    // engine humps with a serrated, sunk intake at their front, fading out aft
    const wn = Math.exp(-Math.pow((ax - NAC) / 1.3, 4)), lip = 2.0 + 0.35 * saw((ax - NAC) / 0.45);
    let kind = 0;
    if (wn > 0.05 && zm < lip && zm > -7.5) { top += 0.55 * wn * ss(-7.5, -4.5, zm); if (zm > lip - 0.5 && wn > 0.3) { top -= 0.3 * wn; kind = 1; } }
    if (ax > 2.4 && ax < 7.0 && zm < zt + 2.4) { top -= 0.25; kind = 2; }                              // exhaust trough
    const yt = Math.max(Math.ceil(top / C) - 1, Math.floor(bot / C) + 1), yb = Math.floor(bot / C);
    TOP[idx(i, k)] = yt; BOT[idx(i, k)] = yb;
    INFO[idx(i, k)] = { xm, zm, ax, s: zl - zm, kind, lipNear: wn > 0.3 && zm > lip - 0.8 && zm < lip + 0.15 };
  }
  const topAt = (i, k) => (i < -NX || i >= NX || k < KZ0 || k >= KZ1) ? -999 : TOP[idx(i, k)];
  const botAt = (i, k) => (i < -NX || i >= NX || k < KZ0 || k >= KZ1) ? 999 : BOT[idx(i, k)];
  const hsh = (a, b) => { const s = Math.sin(a * 127.1 + b * 311.7) * 43758.5453; return s - Math.floor(s); };
  const skinOf = I => {
    if (I.kind === 1) return "b2Intake";
    if (I.kind === 2) return "b2Exhaust";
    if (I.ax > HS - 0.25 && I.s < 0.4) return I.xm > 0 ? "b2NavRed" : "b2NavGreen";
    if (I.s < 0.35) return "b2Edge";
    if ((I.s > 0.6 && I.s % 2.4 < C) || (I.ax > 1.0 && I.ax % 3.2 < C)) return "b2Line";
    const h = hsh(Math.floor(I.s / 2.4), Math.floor(I.ax / 3.2) + (I.xm < 0 ? 50 : 0));
    return h < 0.33 ? "b2Skin2" : h < 0.66 ? "b2Skin" : "b2Skin3";
  };
  const gearLine = (ax, xm, zm) => {
    const rect = (x0, x1, z0, z1) => ax >= x0 && ax <= x1 && zm >= z0 && zm <= z1 && (ax - x0 < C || x1 - ax < C || zm - z0 < C || z1 - zm < C);
    return rect(0, 0.55, 4.8, 7.0) && Math.abs(xm) > 0.45 || rect(0, 0.55, 4.8, 7.0) && (zm - 4.8 < C || 7.0 - zm < C) || rect(3.4, 5.2, -1.0, 2.6) || Math.abs(xm) < C / 2 + 0.01 && zm > 4.8 && zm < 7.0;
  };
  const cockpit = (ax, zm) => ax < 2.4 && zm > 0.6 && zm < 6.8;
  // ---- hollow shell: top + bottom skin, terrace walls filled down / up to the lowest / highest neighbour
  for (let i = -NX; i < NX; i++) for (let k = KZ0; k < KZ1; k++) {
    const yt = TOP[idx(i, k)]; if (yt === -999) continue;
    const yb = BOT[idx(i, k)], I = INFO[idx(i, k)];
    const nt = Math.min(topAt(i + 1, k), topAt(i - 1, k), topAt(i, k + 1), topAt(i, k - 1));
    const nb = Math.max(botAt(i + 1, k), botAt(i - 1, k), botAt(i, k + 1), botAt(i, k - 1));
    const sk = skinOf(I), x = i + 0.5, z = k + 0.5;
    if (yt - yb < 4 || nt === -999 || nb === 999) { for (let y = yb; y <= yt; y++) body.set(x, y + 0.5, z, y === yt ? sk : y === yb ? "b2Belly" : "b2Dark"); continue; }
    for (let y = Math.max(yb + 1, Math.min(yt, nt + 1)); y <= yt; y++) body.set(x, y + 0.5, z, y === yt ? sk : (I.lipNear ? "b2Intake" : sk === "b2Line" || sk === "b2Edge" ? "b2Skin" : sk));
    for (let y = yb; y <= Math.min(yt - 1, Math.max(yb, nb - 1)); y++) body.set(x, y + 0.5, z, y === yb ? (gearLine(I.ax, I.xm, I.zm) ? "b2GearLine" : "b2Belly") : "b2Belly");
    if (cockpit(I.ax, I.zm)) { body.set(x, yt - 0.5, z, "b2Interior"); body.set(x, yb + 1.5, z, "b2Interior"); }
  }
  // ---- cockpit interior: floor, rear bulkhead, two seats, instrument console (seen through the window openings)
  const cellsX = (a, b) => [Math.round(a / C), Math.round(b / C) - 1];
  for (let i = -20; i < 20; i++) for (let k = 10; k < 64; k++) {
    const yt = topAt(i, k); if (yt < 0) continue;
    body.set(i + 0.5, -4.5, k + 0.5, "b2Floor");
    if (k === 10) for (let y = -5; y < yt; y++) body.set(i + 0.5, y + 0.5, k + 0.5, "b2Interior");
  }
  for (const [sx, , sz] of BOMBER.SEATS) {
    const [x0, x1] = cellsX(sx - 0.28, sx + 0.28), kz = Math.round(sz / C);
    B(body, x0, x1, -4, 0, kz - 3, kz + 2, "b2Seat");                    // pan, top at 0.1 m
    B(body, x0, x1, 1, 9, kz - 4, kz - 4, "b2Seat");                      // back, to 1.0 m
    B(body, x0 + 1, x1 - 1, 10, 11, kz - 4, kz - 4, "b2Seat");            // headrest
  }
  B(body, -16, 15, -4, 3, 47, 52, "b2Console");
  for (const x0 of [-13, -6, 2, 9]) B(body, x0, x0 + 3, 4, 4, 49, 51, "b2Screen");
  // ---- window openings: 4 angled panes cut through the bulge (2 front, 2 side), frames left standing
  for (let i = -21; i < 21; i++) for (let k = 20; k < 64; k++) {
    const yt = topAt(i, k); if (yt < 0) continue;
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C, ax = Math.abs(xm), top = (yt + 1) * C;
    const front = ax > 0.15 && ax < 1.15 && zm > 4.2 && zm < 5.4 && top > 1.5 && top < 2.3;
    const side = ax > 1.6 && ax < 2.3 && zm > 3.0 && zm < 4.0 && top > 1.55 && top < 2.25;
    if (front || side) for (let y = 14; y <= yt; y++) body.del(i + 0.5, y + 0.5, k + 0.5);
  }
  // ---- bomb bays: open the belly over each bay, bay walls + roof 1.2 m up
  const bayIn = (xm, zm) => Math.abs(xm) >= BOMBER.BAY.x[0] && Math.abs(xm) <= BOMBER.BAY.x[1] && zm >= BOMBER.BAY.z[0] && zm <= BOMBER.BAY.z[1];
  const by = Math.round(BOMBER.BELLY / C);   // -8
  for (let i = -28; i < 28; i++) for (let k = -36; k < 16; k++) {
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C; if (!bayIn(xm, zm)) continue;
    for (let y = by; y < by + 12; y++) body.del(i + 0.5, y + 0.5, k + 0.5);
    body.set(i + 0.5, by + 12.5, k + 0.5, "b2Bay");
    const edge = !bayIn(xm + C, zm) || !bayIn(xm - C, zm) || !bayIn(xm, zm + C) || !bayIn(xm, zm - C);
    if (edge) for (let y = by + 1; y < by + 12; y++) body.set(i + 0.5, y + 0.5, k + 0.5, "b2Bay");
  }
  // doors: per bay an outer and an inner door, 1.1 x 5.0 m, 1 voxel thick, hinged on their long edges
  const L = Math.round((BOMBER.BAY.z[1] - BOMBER.BAY.z[0]) / C), Wd = Math.round((BOMBER.BAY.x[1] - BOMBER.BAY.x[0]) / 2 / C);
  const door = (x0, x1) => { const g = propSet(1); B(g, x0, x1, 0, 0, 0, L - 1, (x, y, z) => (z === 0 || z === L - 1 || x === x0 || x === x1) ? "b2GearLine" : "b2Belly"); return g; };
  const zp = BOMBER.BAY.z[0], yp = BOMBER.BELLY, bx0 = BOMBER.BAY.x[0], bx1 = BOMBER.BAY.x[1];
  const doors = [
    { part: "doorLo", hinge: bx1, cells: [-Wd, -1], openAngle: 1.75 }, { part: "doorLi", hinge: bx0, cells: [0, Wd - 1], openAngle: -1.75 },
    { part: "doorRo", hinge: -bx1, cells: [0, Wd - 1], openAngle: -1.75 }, { part: "doorRi", hinge: -bx0, cells: [-Wd, -1], openAngle: 1.75 },
  ];
  const parts = [{ name: "body", set: body, unitM: C, pivot: [0, 0, 0], parent: null }];
  for (const d of doors) parts.push({ name: d.part, set: door(d.cells[0], d.cells[1]), unitM: C, pivot: [d.hinge, yp, zp], parent: "body", note: "hinge on the long edge; open = rotate Z by openAngle" });
  return {
    name: "bomber", label: "Stealth bomber (B-2 style, near real size)", unitM: C, parts,
    doors: doors.map(d => ({ part: d.part, axis: "z", openAngle: d.openAngle })),
    sockets: BOMBER.BAY_DROP.map((p, i) => ({ name: "drop" + i, pos: p, dir: [0, -1, 0] })),
    seats: BOMBER.SEATS, gear: BOMBER.GEAR,
    dims: { span: BOMBER.SPAN, length: BOMBER.NOSE - bomberTE(0), voxels: body.map.size, belly: BOMBER.BELLY },
  };
}
// bombs (5 cm cells), long axis = Z (nose +Z), centred on the origin. HE 2.4 m x 0.4 m (Mk 83-ish), incendiary 2.0 m.
function buildBomb(kind) {
  const g = propSet(1), inc = kind === "incendiary";
  const len = inc ? 40 : 48, z0 = -Math.floor(len / 2), bodyM = inc ? "bombGrey" : "bombOlive", band = inc ? "bombRed" : "stencilYellow";
  for (let z = z0; z < z0 + len; z++) {
    const k = z - z0, f = k / len;
    const r = f < 0.12 ? 2 + f / 0.12 * 2 : f > 0.8 ? Math.max(0.6, 4 * Math.sqrt(Math.max(0, (1 - f) / 0.2))) : 4;   // tail cone, body, ogive nose
    const bandHere = inc ? (k >= len - 9 && k <= len - 8) || k === Math.round(len * 0.45) : (k >= len - 11 && k <= len - 9);
    const rc = Math.ceil(r);
    for (let x = -rc; x < rc; x++) for (let y = -rc; y < rc; y++) if ((x + 0.5) * (x + 0.5) + (y + 0.5) * (y + 0.5) <= r * r + 0.3) g.set(x + 0.5, y + 0.5, z + 0.5, bandHere ? band : bodyM);
  }
  if (inc) { for (let z = z0 - 3; z < z0 + 4; z++) for (let a = -7; a < 7; a++) for (const [x, y] of [[a, -7], [a, 6], [-7, a], [6, a]]) g.set(x + 0.5, y + 0.5, z + 0.5, "bombFin"); for (let z = z0 - 3; z < z0 + 4; z++) for (let a = -7; a < 7; a++) { g.set(a + 0.5, 0.5, z + 0.5, "bombFin"); g.set(0.5, a + 0.5, z + 0.5, "bombFin"); } }
  else for (let z = z0 - 3; z < z0 + 6; z++) { const e = z < z0 + 3 ? 8 : 6; for (let a = -e; a < e; a++) { g.set(a + 0.5, 0.5, z + 0.5, "bombFin"); g.set(-0.5, a + 0.5, z + 0.5, "bombFin"); } }
  return { name: inc ? "bomb_incendiary" : "bomb_he", label: inc ? "Incendiary bomb (red bands, box fin)" : "HE bomb (yellow nose band, cross fins)", unitM: PROP_M,
           parts: [{ name: "body", set: g, unitM: PROP_M, pivot: [0, 0, 0], parent: null }], sockets: [], dims: { length: (len + 3) * PROP_M, diameter: 8 * PROP_M } };
}
