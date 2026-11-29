/* ---------------------------------------------------------------------------------------------------------------
   BOMBER + BOMBS (R20 Lab, preview; PENDING OWNER REVIEW). Renderer-free library code, evaluated after the military
   + vehicle libraries in the same scope (uses pal / PAL / propSet / B / PROP_M). No DOM, no three.js.

   Generic stealth flying-wing bomber in the style of a B-2 (original voxel model, no insignia, no markings).
   STYLISED MINIATURE SCALE: span 24 m (real B-2: 52.4 m), length 10.6 m, centre thickness ~1.9 m with the cockpit hump.
   The real span would cover three city blocks; at 24 m it still reads as "huge" next to 4.75 m cars and 1.7 m zombies.
   Voxels: airframe 25 cm cells (5x the prop voxel; 5 cm would be ~1 M cells), bomb-bay doors 12.5 cm (city step),
   bombs 5 cm (PROP_M). Axes: Y up, front = +Z, model's left = +X, origin = centre of the wing at the lower-surface
   datum + 0.5 m (the flat belly is at y = -0.5 m). Parts: body + 4 bomb-bay doors (hinged on their long edges,
   open = rotate Z by openAngle). Sets are stored relative to their pivots (cells); pivots in metres.
   Planform: straight 33 deg leading edges, "double-W" saw-tooth trailing edge whose segments are parallel to the
   leading edges (alternating +-33 deg), as on the real aircraft's outline.
   --------------------------------------------------------------------------------------------------------------- */
pal("b2Grey", "#3d4146", 0.05, 2); pal("b2GreyDark", "#30343a", 0.05, 2); pal("b2Edge", "#4c5157", 0.04, 2);
pal("b2Glass", "#1a2731", 0.02, 4); pal("b2Intake", "#111214", 0.02); pal("b2Exhaust", "#25221f", 0.08, 2);
pal("b2Bay", "#6c7176", 0.05, 2); pal("b2NavRed", "#ff3b2a", 0, 1); pal("b2NavGreen", "#45ff7a", 0, 1);
pal("bombOlive", "#59603d", 0.05, 2); pal("bombFin", "#64676b", 0.04, 2); pal("bombGrey", "#4d5054", 0.05, 2); pal("bombRed", "#a3301e", 0.03);

const BOMBER = {
  SPAN: 24, CELL: 0.25, DOOR_CELL: 0.125, NOSE: 4.8, LE_SLOPE: Math.tan(33 * Math.PI / 180),
  // trailing edge (|x| m -> z m), saw-tooth "double W"; segments alternate +-LE_SLOPE
  TE: [[0, -5.85], [2, -4.55], [4, -5.85], [6.5, -4.23], [9, -5.85], [12, -3.9]],
  BAY: { x: [0.25, 2.25], z: [-2.25, 1.75], floorY: -0.5 },   // one bay each side of the centreline (metres)
  BAY_DROP: [[1.25, -0.7, -0.25], [-1.25, -0.7, -0.25]],      // bomb release points (metres, model space)
};
function bomberTE(ax) { const T = BOMBER.TE; for (let i = 1; i < T.length; i++) if (ax <= T[i][0]) { const [x0, z0] = T[i - 1], [x1, z1] = T[i]; return z0 + (z1 - z0) * (ax - x0) / (x1 - x0); } return T[T.length - 1][1]; }
function bomberLE(ax) { return BOMBER.NOSE - ax * BOMBER.LE_SLOPE; }
function buildBomber() {
  const C = BOMBER.CELL, HS = BOMBER.SPAN / 2, body = propSet(1);
  const n = Math.round(HS / C);   // 48 cells half span
  const tmaxOf = ax => 0.45 + 1.0 * Math.exp(-(ax / 3.4) * (ax / 3.4));
  const inBay = (xm, zm) => Math.abs(xm) >= BOMBER.BAY.x[0] && Math.abs(xm) <= BOMBER.BAY.x[1] && zm >= BOMBER.BAY.z[0] && zm <= BOMBER.BAY.z[1];
  const top = new Map();
  for (let i = -n; i < n; i++) for (let k = -26; k < 22; k++) {
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C, ax = Math.abs(xm);
    if (ax > HS) continue;
    const zl = bomberLE(ax), zt = bomberTE(ax);
    if (zm > zl || zm < zt) continue;
    const u = (zl - zm) / (zl - zt), t = tmaxOf(ax) * Math.sqrt(u) * (1 - u) / 0.385;
    let yt = Math.max(1, Math.round(0.7 * t / C)), yb = -Math.min(2, Math.floor(0.3 * t / C + 0.5));
    // cockpit hump (centre, forward)
    if (ax < 1.3 && zm > 1.25 && zm < 3.6) yt += (zm > 1.6 && zm < 3.1) ? 2 : 1;
    // engine nacelles on top, with intakes
    if (ax > 2.0 && ax < 4.3 && zm > -1.6 && zm < 1.3) yt += (ax > 2.5 && ax < 3.8 && zm > -1.1 && zm < 0.8) ? 2 : 1;
    const edge = zl - zm < C * 1.2;
    for (let y = yb; y < yt; y++) {
      let m = y === yt - 1 ? (edge ? "b2Edge" : "b2Grey") : "b2GreyDark";
      if (y === yt - 1 && ax > 2.0 && ax < 4.6 && zm < zt + 1.4) m = "b2Exhaust";            // exhaust troughs (top, at the TE)
      if (y === yt - 1 && ax > HS - 0.3 && zl - zm < C * 2.5) m = xm > 0 ? "b2NavRed" : "b2NavGreen";             // nav lights (left = +X = red)
      body.set(i + 0.5, y + 0.5, k + 0.5, m);
    }
    top.set(i + "," + k, yt);
  }
  // windows: front row of the hump's top cells (two panes + divider) and one side pane each side
  for (let i = -6; i < 6; i++) for (let k = 0; k < 22; k++) {
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C, yt = top.get(i + "," + k); if (yt === undefined || Math.abs(xm) >= 1.3) continue;
    const front = top.get(i + "," + (k + 1)) === undefined || top.get(i + "," + (k + 1)) < yt;
    if (zm > 2.6 && zm < 3.6 && front && Math.abs(xm) > 0.25) { body.set(i + 0.5, yt - 0.5, k + 0.5, "b2Glass"); body.set(i + 0.5, yt - 1.5, k + 0.5, "b2Glass"); }
    if ((i === -5 || i === 4) && zm > 2.0 && zm < 2.8) body.set(i + 0.5, yt - 0.5, k + 0.5, "b2Glass");
  }
  // intake mouths: front face of each nacelle
  for (let i = -n; i < n; i++) for (let k = -26; k < 22; k++) {
    const xm = (i + 0.5) * C, zm = (k + 0.5) * C, ax = Math.abs(xm), yt = top.get(i + "," + k);
    if (yt === undefined || !(ax > 2.1 && ax < 4.2)) continue;
    const nf = top.get(i + "," + (k + 1));
    if (nf !== undefined && nf < yt && zm > 0.2 && zm < 1.4) body.set(i + 0.5, yt - 0.5, k + 0.5, "b2Intake");
  }
  // bomb bays: carve the belly 0.5 m deep, light-grey bay roof
  for (const c of [...body.map.values()]) {
    const xm = c.x * C, zm = c.z * C;
    if (!inBay(xm, zm)) continue;
    if (c.y < 0) body.del(c.x, c.y, c.z); else if (c.y === 0.5) c.m = "b2Bay";
  }
  // doors (12.5 cm cells): per bay an outer and an inner door, 1.0 x 4.0 m, hinged on their long edges
  const D = BOMBER.DOOR_CELL, L = Math.round((BOMBER.BAY.z[1] - BOMBER.BAY.z[0]) / D), W = Math.round((BOMBER.BAY.x[1] - BOMBER.BAY.x[0]) / 2 / D);
  const door = (x0, x1) => { const g = propSet(1); B(g, x0, x1, 0, 0, 0, L - 1, (x, y, z) => (z === 0 || z === L - 1 || x === x0 || x === x1) ? "b2GreyDark" : "b2Grey"); return g; };
  const zp = BOMBER.BAY.z[0], yp = BOMBER.BAY.floorY, bx0 = BOMBER.BAY.x[0], bx1 = BOMBER.BAY.x[1];
  const doors = [
    { part: "doorLo", hinge: bx1, cells: [-W, -1], openAngle: 1.75 }, { part: "doorLi", hinge: bx0, cells: [0, W - 1], openAngle: -1.75 },
    { part: "doorRo", hinge: -bx1, cells: [0, W - 1], openAngle: -1.75 }, { part: "doorRi", hinge: -bx0, cells: [-W, -1], openAngle: 1.75 },
  ];
  const parts = [{ name: "body", set: body, unitM: C, pivot: [0, 0, 0], parent: null }];
  for (const d of doors) parts.push({ name: d.part, set: door(d.cells[0], d.cells[1]), unitM: D, pivot: [d.hinge, yp, zp], parent: "body", note: "hinge on the long edge; open = rotate Z by openAngle" });
  return {
    name: "bomber", label: "Stealth bomber (B-2 style, miniature)", unitM: C, parts,
    doors: doors.map(d => ({ part: d.part, axis: "z", openAngle: d.openAngle })),
    sockets: BOMBER.BAY_DROP.map((p, i) => ({ name: "drop" + i, pos: p, dir: [0, -1, 0] })),
    dims: { span: BOMBER.SPAN, length: BOMBER.NOSE - bomberTE(0), voxels: body.map.size },
  };
}
// bombs (5 cm cells), long axis = Z (nose +Z), centred on the origin
function buildBomb(kind) {
  const g = propSet(1), inc = kind === "incendiary";
  const len = inc ? 20 : 24, z0 = -Math.floor(len / 2), bodyM = inc ? "bombGrey" : "bombOlive", band = inc ? "bombRed" : "stencilYellow";
  for (let z = z0; z < z0 + len; z++) {
    const k = z - z0, r = k < 4 ? 1 : k > len - 4 ? (k > len - 2 ? 0 : 1) : 2;   // tail cone, body, ogive nose
    const bandHere = inc ? (k === len - 5 || k === len - 6 || k === 8) : (k === len - 6 || k === len - 7);
    for (let x = -r; x <= r; x++) for (let y = -r; y <= r; y++) { if (r === 2 && Math.abs(x) === 2 && Math.abs(y) === 2) continue; g.set(x + 0.5, y + 0.5, z + 0.5, bandHere ? band : bodyM); }
  }
  if (inc) { for (let z = z0 - 2; z < z0 + 3; z++) for (let a = -4; a <= 4; a++) { for (const [x, y] of [[a, -4], [a, 4], [-4, a], [4, a]]) g.set(x + 0.5, y + 0.5, z + 0.5, "bombFin"); } for (let z = z0 - 2; z < z0 + 3; z++) for (let a = -3; a <= 3; a++) { g.set(a + 0.5, 0.5, z + 0.5, "bombFin"); g.set(0.5, a + 0.5, z + 0.5, "bombFin"); } }
  else for (let z = z0 - 2; z < z0 + 4; z++) { const e = z < z0 + 2 ? 4 : 3; for (let a = -e; a <= e; a++) { g.set(a + 0.5, 0.5, z + 0.5, "bombFin"); g.set(0.5, a + 0.5, z + 0.5, "bombFin"); } }
  return { name: inc ? "bomb_incendiary" : "bomb_he", label: inc ? "Incendiary bomb (red bands, box fin)" : "HE bomb (yellow nose band, cross fins)", unitM: PROP_M,
           parts: [{ name: "body", set: g, unitM: PROP_M, pivot: [0, 0, 0], parent: null }], sockets: [], dims: { length: (len + 2) * PROP_M, diameter: 5 * PROP_M } };
}
