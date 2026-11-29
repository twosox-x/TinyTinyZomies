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
   v3 (owner): faceted (low-poly stealth planes, long clean slopes), real windscreen glass, pilots at window level,
   engine humps with intake lip / splitter / compressor face, flat nozzles + heat-shield aft deck, probes, receptacle.
   Design (v2): smooth blended centre hump rising into the wing, straight 33 deg leading edges, "double-W" saw-tooth
   trailing edge (segments parallel to the leading edges), cockpit bulge with 4 angled panes (2 front, 2 side:
   real openings, the seats / consoles / pilots are visible through them), serrated S-lip intakes sunk into the upper
   surface ahead of the engine humps, flat exhaust troughs to the trailing edge, panel lines + tone shifts, lighter
   leading edge, landing-gear door outlines and two bomb bays (4 door parts, hinged on their long edges) underneath.
   Sets are stored relative to their pivots (cells); pivots in metres.
   --------------------------------------------------------------------------------------------------------------- */
pal("b2Skin", "#3b4048", 0.02, 2); pal("b2Skin2", "#383d45", 0.02, 2); pal("b2Dark", "#2f343b", 0.02, 2);
pal("b2Edge", "#474d56", 0.02, 2); pal("b2Line", "#2b3036", 0.01, 2); pal("b2Belly", "#353a41", 0.02, 2); pal("b2GearLine", "#24282e", 0.01, 2);
pal("b2Frame", "#262a30", 0.01, 2); pal("b2Glass", "#2c5672", 0.01, 4);
pal("b2Intake", "#0b0c0e", 0.01); pal("b2Duct", "#16181b", 0.02); pal("b2Fan", "#4a4f55", 0.03, 2); pal("b2Lip", "#59606a", 0.02, 2);
pal("b2Nozzle", "#121314", 0.02, 2); pal("b2Deck", "#9a958a", 0.03, 2); pal("b2Deck2", "#8a8579", 0.03, 2); pal("b2Vent", "#1a1c1f", 0.01, 2); pal("b2Probe", "#8e939a", 0.02, 2);
pal("b2Interior", "#2a2d31", 0.03); pal("b2Floor", "#1f2124", 0.03);
pal("b2Seat", "#4a4a42", 0.04); pal("b2Console", "#16181b", 0.02); pal("b2Screen", "#7fd0ff", 0, 1); pal("b2Bay", "#5d636a", 0.03, 2);
pal("b2NavRed", "#ff3b2a", 0, 1); pal("b2NavGreen", "#45ff7a", 0, 1);
pal("bombOlive", "#59603d", 0.05, 2); pal("bombFin", "#64676b", 0.04, 2); pal("bombGrey", "#4d5054", 0.05, 2); pal("bombRed", "#a3301e", 0.03);

const BOMBER = {
  SPAN: 40, CELL: 0.1, NOSE: 8.0, LE_SLOPE: Math.tan(33 * Math.PI / 180), BELLY: -0.8,
  TE: [[0, -9.75], [3.33, -7.58], [6.67, -9.75], [10.83, -7.05], [15, -9.75], [20, -6.5]],   // |x| m -> z m
  BAY: { x: [0.5, 2.7], z: [-3.5, 1.5] },                       // one bay each side of the centreline (metres)
  BAY_DROP: [[1.6, -1.1, -1.0], [-1.6, -1.1, -1.0]],             // bomb release points (metres, model space)
  SEATS: [[0.62, 0.8, 3.35], [-0.62, 0.8, 3.35]],                 // pilot seat: [x, seat top y, hip z] (facing +Z); heads just behind the windscreen
  GEAR: [[0, 5.9], [4.3, 0.8], [-4.3, 0.8]],                    // gear legs (x, z) for a parked display
  NAC: 4.6, NAC_W: 1.35, LIP: 2.2, NOZ: -5.6,                    // engine humps: centre |x|, half width, intake lip z, nozzle z
  HUMP: { top: 2.5, nose: 7.6, front: 0.55, rear: 0.17, side0: 3.0, side: 0.42 },   // faceted centre body (planes)
  PANES: [[0.1, 0.95], [1.1, 1.75]], PANE_Y: [1.42, 1.98],      // windscreen panes (|x| ranges) on the front facet, height band
};
function bomberTE(ax) { const T = BOMBER.TE; for (let i = 1; i < T.length; i++) if (ax <= T[i][0]) { const [x0, z0] = T[i - 1], [x1, z1] = T[i]; return z0 + (z1 - z0) * (ax - x0) / (x1 - x0); } return T[T.length - 1][1]; }
function bomberLE(ax) { return BOMBER.NOSE - ax * BOMBER.LE_SLOPE; }
// v3 (owner: "simpler, faceted, more realistic"): every surface is the min / max of a few PLANES (low-poly stealth
// facets, long clean voxel slopes): wing = min(front facet from the leading edge, rear facet from the trailing edge,
// thickness cap); centre body = min(nose facet, flat top, side facets, rear facet); top = max(wing, body, engine humps).
function bomberTop(ax, zm) {
  const H = BOMBER.HUMP, zl = bomberLE(ax), zt = bomberTE(ax);
  const wing = Math.min(0.11 * (zl - zm), 0.05 * (zm - zt) + 0.04, 0.78 - 0.026 * ax);
  const body = Math.min(H.front * (H.nose - zm), H.top, H.side0 - H.side * ax, H.rear * (zm + 9.9));
  const d = Math.abs(ax - BOMBER.NAC), nac = zm < BOMBER.LIP + 0.25 * bomberSaw((ax - BOMBER.NAC) / 0.5) && zm > BOMBER.NOZ ? Math.min(0.55, 1.1 * (BOMBER.NAC_W - d), 0.16 * (zm - BOMBER.NOZ + 0.6)) : -1;
  const base = Math.max(wing, body);
  return { top: nac > 0 ? base + nac : base, wing: base, body, nac };
}
function bomberSaw(v) { const m = ((v % 2) + 2) % 2; return Math.abs(m - 1); }
function bomberBot(ax, zm) {
  const zl = bomberLE(ax), zt = bomberTE(ax), cap = ax < 3.6 ? 0.8 : Math.max(0.22, 0.8 - 0.12 * (ax - 3.6));
  return -Math.min(0.07 * (zl - zm), 0.05 * (zm - zt) + 0.02, cap);
}
function buildBomber() {
  const C = BOMBER.CELL, HS = BOMBER.SPAN / 2, body = propSet(1), glass = propSet(1);
  const NX = Math.round(HS / C), KZ0 = -100, KZ1 = 82, W = 2 * NX, D = KZ1 - KZ0;
  const idx = (i, k) => (i + NX) * D + (k - KZ0);
  const TOP = new Int16Array(W * D).fill(-999), BOT = new Int16Array(W * D).fill(999), INFO = new Array(W * D);
  const NAC = BOMBER.NAC, inRect = (ax, zm, x0, x1, z0, z1) => ax >= x0 && ax <= x1 && zm >= z0 && zm <= z1;
  const onEdge = (ax, zm, x0, x1, z0, z1) => inRect(ax, zm, x0, x1, z0, z1) && (ax - x0 < C || x1 - ax < C || zm - z0 < C || z1 - zm < C);
  // ---- heightfield from the facets
  for (let i = -NX; i < NX; i++) for (let k = KZ0; k < KZ1; k++) {
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C, ax = Math.abs(xm);
    const zl = bomberLE(ax), zt = bomberTE(ax);
    if (zm > zl || zm < zt) continue;
    const F = bomberTop(ax, zm); let top = F.top, kind = 0;
    const lip = BOMBER.LIP + 0.25 * bomberSaw((ax - NAC) / 0.5), d = Math.abs(ax - NAC);
    if (F.nac > 0 && d < BOMBER.NAC_W - 0.25) {
      if (zm > lip - 0.9) { top = F.wing + 0.05; kind = zm > lip - 0.75 ? 1 : 2; }                  // intake mouth (deep, dark) and compressor face at its back
      if (Math.abs(ax - NAC) < 0.06 && zm > lip - 0.9) { top = F.top; kind = 3; }                   // splitter (in the mouth only)
    }
    if (F.nac > 0 && d >= BOMBER.NAC_W - 0.4 && zm > lip - 0.2) kind = 3;                             // intake lip
    if (d < BOMBER.NAC_W && zm <= BOMBER.NOZ && zm > BOMBER.NOZ - 0.7) { top = F.wing - 0.1; kind = 4; }   // flat exhaust nozzle slot
    else if (d < BOMBER.NAC_W + 0.5 && zm <= BOMBER.NOZ - 0.7 && zm > zt + 0.15) kind = 5;               // heat-shield tile deck (aft deck)
    const bot = bomberBot(ax, zm);
    const yt = Math.max(Math.ceil(top / C) - 1, Math.floor(bot / C) + 1), yb = Math.floor(bot / C);
    TOP[idx(i, k)] = yt; BOT[idx(i, k)] = yb;
    INFO[idx(i, k)] = { xm, zm, ax, s: zl - zm, kind };
  }
  const topAt = (i, k) => (i < -NX || i >= NX || k < KZ0 || k >= KZ1) ? -999 : TOP[idx(i, k)];
  const botAt = (i, k) => (i < -NX || i >= NX || k < KZ0 || k >= KZ1) ? 999 : BOT[idx(i, k)];
  const skinOf = I => {
    const { ax, zm, xm, s } = I;
    if (I.kind === 1) return "b2Intake";
    if (I.kind === 2) return (Math.floor(xm / C) + Math.floor(zm / C)) % 2 ? "b2Fan" : "b2Duct";   // compressor face hint: grille
    if (I.kind === 3) return "b2Lip";
    if (I.kind === 4) return "b2Nozzle";
    if (I.kind === 5) { const tx = Math.floor(ax / 0.5), tz = Math.floor(zm / 0.5); if ((ax % 0.5) < C || (zm % 0.5) < C) return "b2Deck2"; return (tx + tz) % 2 ? "b2Deck" : "b2Deck2"; }
    if (ax > HS - 0.25 && s < 0.4) return xm > 0 ? "b2NavRed" : "b2NavGreen";
    if (s < 0.3) return "b2Edge";
    // details: refuelling receptacle (top of the hump), access panels + vents by the engines
    if (onEdge(ax, zm, 0, 0.45, 0.0, 1.2)) return "b2Edge";
    if (inRect(ax, zm, 0, 0.25, 0.2, 1.0)) return "b2Intake";
    for (const [x0, x1, z0, z1] of [[2.4, 3.0, -2.6, -0.8], [6.2, 6.9, -2.2, -0.4], [3.6, 5.6, -4.6, -3.4], [1.0, 1.9, -6.5, -5.0]]) if (onEdge(ax, zm, x0, x1, z0, z1)) return "b2Line";
    for (const [x0, z0] of [[2.55, -3.6], [6.35, -3.2], [3.8, 0.8]]) if (inRect(ax, zm, x0, x0 + 0.35, z0, z0 + 0.15) && (Math.floor(zm / C) % 2 === 0 || zm - z0 < C)) return "b2Vent";
    if ((s > 1.0 && s % 4.2 < C) || (ax > 2.0 && ax % 5.5 < C)) return "b2Line";   // a few clean panel lines
    return Math.floor(s / 4.2 + ax / 5.5) % 2 ? "b2Skin2" : "b2Skin";
  };
  const gearLine = (ax, xm, zm) => onEdge(ax, zm, 0, 0.55, 4.8, 7.0) && (Math.abs(xm) > 0.45 || zm - 4.8 < C || 7.0 - zm < C) || Math.abs(xm) < C / 2 + 0.01 && zm > 4.8 && zm < 7.0 || onEdge(ax, zm, 3.4, 5.2, -1.0, 2.6);
  const cockpit = (ax, zm) => ax < 2.4 && zm > 1.6 && zm < 6.8;
  // ---- hollow shell: top + bottom skin, terrace walls filled down / up to the lowest / highest neighbour
  for (let i = -NX; i < NX; i++) for (let k = KZ0; k < KZ1; k++) {
    const yt = TOP[idx(i, k)]; if (yt === -999) continue;
    const yb = BOT[idx(i, k)], I = INFO[idx(i, k)];
    const nt = Math.min(topAt(i + 1, k), topAt(i - 1, k), topAt(i, k + 1), topAt(i, k - 1));
    const nb = Math.max(botAt(i + 1, k), botAt(i - 1, k), botAt(i, k + 1), botAt(i, k - 1));
    const sk = skinOf(I), x = i + 0.5, z = k + 0.5;
    const wall = I.kind === 1 || I.kind === 2 ? "b2Duct" : sk === "b2Line" || sk === "b2Edge" || sk === "b2Vent" ? "b2Skin" : sk;
    if (yt - yb < 4 || nt === -999 || nb === 999) { for (let y = yb; y <= yt; y++) body.set(x, y + 0.5, z, y === yt ? sk : y === yb ? "b2Belly" : "b2Dark"); continue; }
    for (let y = Math.max(yb + 1, Math.min(yt, nt + 1)); y <= yt; y++) body.set(x, y + 0.5, z, y === yt ? sk : wall);
    for (let y = yb; y <= Math.min(yt - 1, Math.max(yb, nb - 1)); y++) body.set(x, y + 0.5, z, y === yb && gearLine(I.ax, I.xm, I.zm) ? "b2GearLine" : "b2Belly");
    if (cockpit(I.ax, I.zm)) { body.set(x, yt - 0.5, z, "b2Interior"); body.set(x, yb + 1.5, z, "b2Interior"); }
  }
  // ---- cockpit: raised floor, rear bulkhead, two seats at window level, console under the windscreen
  for (let i = -22; i < 22; i++) for (let k = 18; k < 60; k++) {
    const yt = topAt(i, k); if (yt < 6) continue;
    body.set(i + 0.5, 2.5, k + 0.5, "b2Floor");
    if (k === 18) for (let y = 3; y < yt; y++) body.set(i + 0.5, y + 0.5, k + 0.5, "b2Interior");
  }
  for (const [sx, sy, sz] of BOMBER.SEATS) {
    const x0 = Math.round((sx - 0.26) / C), x1 = Math.round((sx + 0.26) / C) - 1, kz = Math.round(sz / C), yt = Math.round(sy / C) - 1;
    B(body, x0, x1, 3, yt, kz - 3, kz + 2, "b2Seat");                     // pan, top at the seat height
    B(body, x0, x1, yt + 1, yt + 8, kz - 4, kz - 4, "b2Seat");            // back
  }
  B(body, -14, 13, 3, 11, 44, 46, "b2Console");                          // console top at 1.2 m, under the sill
  for (const x0 of [-12, -5, 2, 8]) B(body, x0, x0 + 3, 11, 11, 44, 45, "b2Screen");
  // ---- windscreen: 4 panes on the nose facet (2 large centre, 2 outboard), framed; glass is its own part
  const [py0, py1] = BOMBER.PANE_Y;
  for (let i = -20; i < 20; i++) for (let k = 30; k < 60; k++) {
    const yt = topAt(i, k); if (yt < 0) continue;
    const xm = (i + 0.5) * C, ax = Math.abs(xm), top = (yt + 1) * C;
    const pane = BOMBER.PANES.find(([a, b]) => ax > a && ax < b);
    if (!pane || top < py0 || top > py1) continue;
    const edge = ax - pane[0] < C * 1.01 || pane[1] - ax < C * 1.01 || top - py0 < C * 1.01 || py1 - top < C * 0.99;
    for (let y = Math.round(py0 / C) - 1; y <= yt; y++) body.del(i + 0.5, y + 0.5, k + 0.5);
    if (edge) body.set(i + 0.5, yt + 0.5, k + 0.5, "b2Frame"); else glass.set(i + 0.5, yt + 0.5, k + 0.5, "b2Glass");
  }
  // ---- probes / antennas: two pitot probes ahead of the nose facet, a blade antenna on the hump, one under the belly
  for (const sx of [-1, 1]) { const x = sx * 13 + 0.5 * sx, z0 = Math.floor(bomberLE(1.3) / C); for (let k = z0 - 1; k < z0 + 5; k++) body.set(x, 1.5, k + 0.5, "b2Probe"); }
  for (let k = -24; k < -19; k++) for (let y = 0; y < (k > -22 ? 3 : 2); y++) body.set(0.5, (topAt(0, k) + 1 + y) + 0.5, k + 0.5, "b2Probe");
  for (let k = 50; k < 54; k++) for (let y = 1; y <= 2; y++) body.set(0.5, -8 - y + 0.5, k + 0.5, "b2Probe");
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
  const parts = [{ name: "body", set: body, unitM: C, pivot: [0, 0, 0], parent: null },
                 { name: "glass", set: glass, unitM: C, pivot: [0, 0, 0], parent: "body", note: "windscreen panes (glass material in the renderer)" }];
  for (const d of doors) parts.push({ name: d.part, set: door(d.cells[0], d.cells[1]), unitM: C, pivot: [d.hinge, yp, zp], parent: "body", note: "hinge on the long edge; open = rotate Z by openAngle" });
  return {
    name: "bomber", label: "Stealth bomber (B-2 style, near real size)", unitM: C, parts,
    doors: doors.map(d => ({ part: d.part, axis: "z", openAngle: d.openAngle })),
    sockets: BOMBER.BAY_DROP.map((p, i) => ({ name: "drop" + i, pos: p, dir: [0, -1, 0] })),
    seats: BOMBER.SEATS, gear: BOMBER.GEAR,
    dims: { span: BOMBER.SPAN, length: BOMBER.NOSE - bomberTE(0), voxels: body.map.size + glass.map.size, belly: BOMBER.BELLY },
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
