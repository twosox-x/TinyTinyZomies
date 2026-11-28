/* ---------------------------------------------------------------------------------------------------------------
   HUMVEE MODEL (Vehicle Lab, preview; PENDING OWNER REVIEW). Renderer-free library code, evaluated AFTER the
   military library in the same scope (uses pal / PAL / PALETTE / propSet / B / Bdel / cellLine / textStencil /
   parachute / ammoCrate / jerrycan / pv / PROP_M). No DOM, no three.js.

   Generic light military utility vehicle (no brand marks, no real insignia), real scale next to the 1.7 m soldiers:
   body 4.6 x 2.2 m (2.3 m over the mirrors), roof 1.85 m, wheel radius 0.45 m, ground clearance 0.4 m,
   wheelbase 3.3 m, track 1.8 m. Prop voxels (5 cm). Axes: Y up, front = +Z, model's left = +X, base at y = 0.
   Cells: integer indices, cell (i,j,k) spans [i,i+1] x [j,j+1] x [k,k+1] x 5 cm (library B() convention).
   Every part set is stored relative to its pivot (cells); pivots in the returned metadata are metres, model space,
   rest pose (part transform = T(pivot - parentPivot) * R * local, as in docs/MILITARY_ASSETS.md).
   --------------------------------------------------------------------------------------------------------------- */
const PAL_VEH_COUNT = PALETTE.length;   // palette entries from here on are vehicle-only (the approved files keep theirs)
pal("tyre", "#232423", 0.05); pal("tyreSide", "#2d2e2c", 0.05);
pal("vehGlass", "#3a5560", 0.02, 4); pal("vehGlassCrack", "#a7b9bd", 0.03, 4);
pal("headlight", "#fff1c8", 0, 1); pal("taillight", "#b3291d", 0.02, 1);
pal("seatCanvas", "#6f6a4a", 0.07); pal("interiorDark", "#30332a", 0.05); pal("dashBlack", "#232527", 0.04);
pal("scuff", "#80806a", 0.06, 2); pal("scorch", "#262421", 0.08); pal("mud", "#6a5a42", 0.10);
pal("burnt", "#2e2a26", 0.10, 2); pal("burntLight", "#4c443b", 0.10, 2); pal("wreckRust", "#76472b", 0.10, 2); pal("ash", "#6a655c", 0.08);

const HV = {
  X0: -22, X1: 21, Z0: -46, Z1: 45,            // body box (cells, inclusive): 44 x 92 cells = 2.2 x 4.6 m
  ROOF: 36,                                     // roof cell row: top at 37 cells = 1.85 m
  AXLE_Y: 9, AXLE_Z: 33, R: 9,                  // wheel centre 0.45 m up, axles at z = +-1.65 m, radius 0.45 m
  TW: [14, 21],                                 // left tyre cells (x), right = mirror: 0.4 m wide, track 1.8 m
  ARCH: 11.5,                                   // wheel-arch clearance radius (cells): 2.5 cells (12.5 cm) of air over the tread
  HATCH: [0, -4], HATCH_R: 7, RING_R: [8, 10.5], // roof hatch centre (x, z edges), lid radius, turret ring radii
  DOOR_Z: { F: [1, 15], R: [-15, -1] },         // door cell ranges along z; hinge = front edge (z1 + 1)
  DOOR_Y: [10, 35],
};
const HV_RIG = [[1.05, 1.4, 2.025], [-1.05, 1.4, 2.025], [1.05, 1.4, -2.175], [-1.05, 1.4, -2.175]];   // lift-ring tops: FL, FR, RL, RR

const hvMx = (x0, x1) => [-1 - x1, -1 - x0];   // mirror an inclusive cell range across x = 0 (left +X <-> right -X)
function hvBoth(g, x0, x1, y0, y1, z0, z1, m) { B(g, x0, x1, y0, y1, z0, z1, m); const [a, b] = hvMx(x0, x1); B(g, a, b, y0, y1, z0, z1, m); }
function hvBothDel(g, x0, x1, y0, y1, z0, z1) { Bdel(g, x0, x1, y0, y1, z0, z1); const [a, b] = hvMx(x0, x1); Bdel(g, a, b, y0, y1, z0, z1); }
function hvShift(src, p) { const g = propSet(1); for (const c of src.map.values()) g.set(c.x - p[0], c.y - p[1], c.z - p[2], c.m); return g; }
const hvM = c => c.map(v => v * PROP_M);

/* ------------------------------------------------------------------ body shell, chassis, interior */
function hvBody(g) {
  const P = "containerOlive", PD = "containerDark";
  // floor / skid plate 0.4 m above the ground (2 cells); the cab floor top is dark rubber matting
  B(g, -20, 19, 8, 9, -45, 44, "steelDark");
  B(g, -20, 19, 9, 9, -16, 15, "interiorDark");
  // lower side walls (2 cells) along the whole length up to the belt line; rocker and belt trim
  hvBoth(g, 20, 21, 8, 25, -46, 43, P);
  hvBoth(g, 20, 21, 8, 9, -46, 43, PD);
  hvBoth(g, 21, 21, 25, 25, -46, 43, PD);
  // door openings (doors are separate parts)
  for (const [z0, z1] of [HV.DOOR_Z.F, HV.DOOR_Z.R]) hvBothDel(g, 20, 21, HV.DOOR_Y[0], HV.DOOR_Y[1], z0, z1);
  // pillars: A (beside the windscreen), B (between the doors), C (cab rear corner)
  hvBoth(g, 20, 21, 26, 35, 16, 19, P); hvBoth(g, 20, 21, 10, 25, 16, 16, P);
  hvBoth(g, 20, 21, 10, 35, 0, 0, P);
  hvBoth(g, 20, 21, 10, 35, -18, -16, P);
  // ---- front: flat hood with a raised centre panel, grille with slats, headlights, bumper
  B(g, -22, 21, 8, 24, 43, 43, P);                                   // nose panel
  B(g, -22, 21, 25, 25, 19, 43, P);                                  // hood
  B(g, -10, 9, 26, 26, 22, 41, P);                                   // raised centre panel
  for (const x of [-11, 10]) B(g, x, x, 25, 25, 20, 42, PD);         // hood seams
  for (let z = 25; z <= 31; z += 2) B(g, -6, 5, 26, 26, z, z, PD);  // louvres
  B(g, -15, 14, 11, 24, 43, 43, PD);                                 // grille frame
  for (let x = -14; x <= 13; x++) for (let y = 12; y <= 23; y++) {
    if ((x + 15) % 3 === 0) { g.del(x + 0.5, y + 0.5, 43.5); g.set(x + 0.5, y + 0.5, 42.5, "black"); }   // slots (recessed)
    else g.set(x + 0.5, y + 0.5, 43.5, P);                                                             // slats
  }
  hvBoth(g, 15, 19, 18, 22, 44, 44, PD);                             // headlight bezels
  hvBoth(g, 16, 18, 19, 21, 44, 44, "headlight");
  hvBoth(g, 16, 18, 15, 16, 44, 44, "black");                        // blackout / indicator lamps
  B(g, -22, 21, 9, 13, 44, 45, "steelDark");                         // bumper
  hvBoth(g, 7, 9, 13, 14, 45, 45, "black");                          // tow hooks on the bumper top
  textStencil(g, -20, 9, 45, "1-5", "stencil", 1);                   // generic unit / vehicle number
  textStencil(g, 5, 9, 45, "A 12", "stencil", 1);
  // windscreen: two flat panes, slightly raked (stepped back one cell every four rows), centre pillar
  B(g, -20, 19, 24, 25, 18, 18, PD);                                 // cowl
  for (let y = 26; y <= 35; y++) {
    const zz = y <= 29 ? 18 : y <= 33 ? 17 : 16, zs = (y === 29 || y === 33) ? [zz, zz - 1] : [zz];
    for (const z of zs) for (let x = -22; x <= 21; x++) {
      const frame = y === 26 || y === 35 || x <= -20 || x >= 19 || x === -1 || x === 0;
      g.set(x + 0.5, y + 0.5, z + 0.5, frame ? PD : "vehGlass");
    }
  }
  hvBoth(g, 22, 22, 26, 30, 17, 19, "blackSoft");                    // side mirrors
  // roof with drip rails and stiffening ribs; hatch opening (lid = part "hatch")
  B(g, -22, 21, HV.ROOF, HV.ROOF, -18, 17, P);
  hvBoth(g, 21, 21, HV.ROOF, HV.ROOF, -18, 17, PD);
  for (const z of [-15, 6, 13]) B(g, -20, 19, HV.ROOF, HV.ROOF, z, z, PD);
  for (let x = -10; x < 10; x++) for (let z = -14; z < 6; z++) if (Math.hypot(x + 0.5 - HV.HATCH[0], z + 0.5 - HV.HATCH[1]) < HV.HATCH_R) g.del(x + 0.5, HV.ROOF + 0.5, z + 0.5);
  // cab rear bulkhead with a small window
  B(g, -20, 19, 10, 35, -18, -17, P);
  Bdel(g, -11, 10, 27, 32, -17, -17); B(g, -11, 10, 27, 32, -18, -18, "vehGlass");
  // ---- cargo / troop bed: raised floor over the rear axle, wheel tubs, tailgate, rear apron, tail lights
  B(g, -19, 18, 14, 15, -45, -19, "steelDark");
  hvBoth(g, 12, 12, 16, 22, -45, -21, "steelDark"); hvBoth(g, 12, 19, 21, 22, -45, -21, "steelDark");
  hvBoth(g, 13, 19, 16, 20, -45, -45, "steelDark"); hvBoth(g, 13, 19, 16, 20, -21, -21, "steelDark");
  B(g, -22, 21, 8, 14, -46, -46, P);                                 // rear apron
  B(g, -20, 19, 15, 25, -46, -46, P);                                // tailgate
  B(g, -20, 19, 25, 25, -46, -46, PD);
  for (const x of [-13, -1, 12]) B(g, x, x, 15, 24, -46, -46, PD);   // tailgate ribs
  textStencil(g, 9, 17, -46, "A 12", "stencil", -1);
  hvBoth(g, 20, 21, 20, 22, -46, -46, "taillight");
  hvBoth(g, 20, 21, 17, 18, -46, -46, "black");
  B(g, -2, 1, 9, 11, -46, -46, "black");                             // pintle hitch
  // bed load: ammo crate, two jerrycans, rolled tarp with straps
  ammoCrate(g, 0, 16, -37, 21, { text: "5 56" });
  jerrycan(g, -11, 16, -24, "tankOlive", 1301); jerrycan(g, -3, 16, -24, "drumOlive", 1302);
  B(g, 4, 11, 16, 18, -24, -21, "canvas"); for (const x of [5, 10]) B(g, x, x, 16, 19, -24, -21, "strap");
  // ---- lift rings on the wall tops (parachute rig, HV_RIG)
  for (const [z0, z1] of [[39, 41], [-45, -43]]) { hvBoth(g, 20, 21, 26, 27, z0, z1, "metal"); hvBothDel(g, 20, 21, 26, 26, z0 + 1, z0 + 1); }
  // ---- cab interior: dashboard, instruments, radio, steering, transmission tunnel, seats, gunner step
  B(g, -19, 18, 20, 25, 14, 15, "dashBlack"); B(g, -19, 18, 22, 25, 16, 17, "dashBlack");
  B(g, 7, 15, 22, 24, 13, 13, "dashBlack"); for (const x of [8, 11, 14]) g.set(x + 0.5, 23.5, 12.5, "lens");
  B(g, -4, 3, 18, 23, 12, 14, "radioGreen"); B(g, -3, -2, 21, 22, 11, 11, "black"); B(g, 0, 2, 19, 20, 11, 11, "lens");
  cellLine(g, [11.5, 22.5, 13.5], [11.5, 25.5, 10.5], "black");
  for (let x = 9; x <= 14; x++) for (let y = 24; y <= 29; y++) if (x === 9 || x === 14 || y === 24 || y === 29) g.set(x + 0.5, y + 0.5, 10.5, "black");
  B(g, -4, 3, 10, 17, 2, 13, "interiorDark");                        // transmission tunnel (front seats only)
  B(g, -2, -2, 18, 21, 8, 8, "black"); B(g, 1, 1, 18, 20, 6, 6, "black");   // levers
  const seat = (x0, x1, zb) => {
    B(g, x0 + 1, x1 - 1, 10, 10, zb + 3, zb + 9, "steelDark");      // frame
    B(g, x0, x1, 11, 13, zb + 2, zb + 10, "seatCanvas");             // cushion (top at 0.70 m: seated helmets clear the 1.80 m inner roof)
    B(g, x0, x1, 14, 27, zb, zb + 1, "seatCanvas");                  // back
    B(g, x0, x1, 27, 27, zb, zb + 1, "oliveDark");
  };
  for (const zb of [2, -15]) { seat(6, 16, zb); seat(-17, -7, zb); }
  B(g, -4, 3, 10, 11, -11, -1, "steelDark");                         // gunner's step under the hatch
  hvBoth(g, 18, 19, 12, 17, 0, 0, "hazardRed");                      // fire extinguishers on the B pillars
  hvBoth(g, 18, 19, 18, 18, 0, 0, "black");
  // wheel-arch flares (dark trim at the arch edge), then cut the arches and the suspension-arm slots
  for (const az of [HV.AXLE_Z, -HV.AXLE_Z]) for (let y = HV.AXLE_Y; y <= 25; y++) for (let z = az - 14; z <= az + 13; z++) {
    const d = Math.hypot(y + 0.5 - HV.AXLE_Y, z + 0.5 - az);
    if (d >= HV.ARCH && d < HV.ARCH + 1.2) { for (const x of [20, 21, -22, -21]) if (g.has(x + 0.5, y + 0.5, z + 0.5)) g.set(x + 0.5, y + 0.5, z + 0.5, PD); }
  }
  for (const c of [...g.map.values()]) {
    const xi = Math.floor(c.x);
    if (!((xi >= HV.TW[0] - 1 && xi <= HV.TW[1] + 1) || (xi >= -2 - HV.TW[1] && xi <= -HV.TW[0]))) continue;
    for (const az of [HV.AXLE_Z, -HV.AXLE_Z]) if (Math.hypot(c.y - HV.AXLE_Y, c.z - az) < HV.ARCH) { g.del(c.x, c.y, c.z); break; }
  }
  for (const az of [HV.AXLE_Z, -HV.AXLE_Z]) hvBothDel(g, 11, 13, 7, 10, az - 2, az + 1);
}

/* ------------------------------------------------------------------ doors (model-space cells) */
function hvDoor(g, side, z0, z1, front) {
  const P = "containerOlive", PD = "containerDark";
  const xo = side > 0 ? 21 : -22, xi = side > 0 ? 20 : -21, [y0, y1] = HV.DOOR_Y;
  B(g, Math.min(xo, xi), Math.max(xo, xi), y0, y1, z0, z1, P);
  B(g, xi, xi, y0, 23, z0 + 1, z1 - 1, "interiorDark");              // inner trim panel
  B(g, xi, xi, 18, 18, z0 + 2, z1 - 2, "black");                     // armrest / pull strap
  Bdel(g, xo, xo, 24, 33, z0 + 2, z1 - 2); B(g, xi, xi, 24, 33, z0 + 2, z1 - 2, "vehGlass");   // recessed window
  B(g, xo, xo, 23, 23, z0 + 1, z1 - 1, PD);                          // window sill trim
  for (const y of [13, 30]) B(g, xo, xo, y, y + 1, z1, z1, PD);      // hinges at the front edge
  B(g, xo + side, xo + side, 21, 21, z0 + 1, z0 + 3, "steel");       // handle at the rear edge (outside the body box)
  if (front) B(g, xo, xo, 11, 12, z0 + 1, z1 - 1, PD);               // kick strip
}

/* ------------------------------------------------------------------ wheel (local cells, centre = origin) */
function hvWheel(side, flat) {
  const g = propSet(1), out = side > 0 ? 3 : -4, inn = side > 0 ? -4 : 3, rec = out - side;
  for (let x = -4; x <= 3; x++) for (let y = -9; y <= 8; y++) for (let z = -9; z <= 8; z++) {
    const yc = y + 0.5, zc = z + 0.5, d = Math.hypot(yc, zc); if (d > HV.R) continue;
    const k = Math.floor(((Math.atan2(yc, zc) + Math.PI) / (2 * Math.PI)) * 22);
    let m = null;
    if (d > 8) { const outer = (x + 0.5) * side > 0; if ((k + (outer ? 1 : 0)) % 2 === 0) m = "tyre"; }   // staggered tread blocks
    else if (d > 5.5) m = (x === out || x === inn) ? "tyreSide" : "tyre";
    else if (x === out) { if (d > 4.6) m = "steelDark"; else if (d < 1.6) m = "steelDark"; }               // beadlock ring, hub
    else if (x === rec) m = (d > 2.4 && d < 3.6 && k % 4 === 0) ? "metal" : "steel";                       // rim face + bolts
    else if (x === inn) m = "steelDark";
    else if (d > 4.6) m = "steel";                                                                        // rim barrel
    if (m) g.set(x + 0.5, yc, zc, m);
  }
  if (flat) {   // squashed bottom (wheel pivot drops 2 cells): drop the lowest rows, bulge the sidewalls
    for (const c of [...g.map.values()]) if (c.y < -7) g.del(c.x, c.y, c.z);
    for (let x = -5; x <= 4; x++) for (let z = -8; z <= 7; z++) if (Math.hypot(6.5, z + 0.5) <= 9.6) g.set(x + 0.5, -6.5, z + 0.5, "tyre");
    g.paint(c => c.m === "steel" ? (pv(77, c.x, c.y, c.z) < 0.6 ? "wreckRust" : "burnt") : c.m === "tyreSide" ? "burnt" : null);
  }
  return g;
}

/* ------------------------------------------------------------------ damage */
const HV_PAINT = new Set(["containerOlive", "containerDark", "olive", "oliveDark", "steel", "steelDark", "metal", "interiorDark", "dashBlack", "radioGreen", "tankOlive", "drumOlive", "woodDark", "wood", "mud", "scuff", "blackSoft", "hazardRed", "stencil", "stencilYellow", "strap", "rope"]);
function hvScorch(g, centres, seed) {
  for (const c of g.map.values()) for (const [x, y, z, r] of centres) {
    const d = Math.hypot(c.x - x, c.y - y, c.z - z) + (pv(seed, c.x, c.y, c.z) - 0.5) * 3;
    if (d < r && HV_PAINT.has(c.m)) c.m = d < r * 0.55 ? "scorch" : (pv(seed + 1, c.x, c.y, c.z) < 0.5 ? "scorch" : "burntLight");
  }
}
function hvWear(g, dmg, seed) {
  if (dmg === 1) {
    g.paint(c => {
      const h = pv(seed, c.x, c.y, c.z);
      if ((c.m === "containerOlive" || c.m === "containerDark" || c.m === "steelDark") && (c.y < 13 || (c.y < 19 && h < 0.3))) return h < 0.6 ? "mud" : null;
      if (c.m === "containerOlive" && h > 0.94) return "scuff";
      return null;
    });
    hvScorch(g, [[21, 17, 30, 6], [-4, 26, 36, 5], [-22, 18, -30, 6], [5, 37, -12, 4]], seed + 7);
  } else if (dmg === 2) {
    for (const c of [...g.map.values()]) {
      const h = pv(seed, c.x, c.y, c.z);
      if (c.m === "vehGlass" || c.m === "vehGlassCrack") { if (h < 0.85 || c.y > 30) { g.del(c.x, c.y, c.z); continue; } c.m = "black"; }
      else if (c.m === "headlight" || c.m === "taillight" || c.m === "lens") c.m = "black";
      else if (c.m === "seatCanvas" || c.m === "canvas" || c.m === "canvasLight") c.m = h < 0.55 ? "ash" : "burnt";
      else if (c.m === "tyre" || c.m === "tyreSide" || c.m === "black") c.m = h < 0.3 ? "burnt" : c.m;
      else if (c.m === "stencil" || c.m === "stencilYellow") c.m = "burntLight";
      else c.m = h < 0.42 ? "burnt" : h < 0.68 ? "burntLight" : h < 0.92 ? "wreckRust" : "scorch";
    }
  }
}
function hvMoveCells(g, pred, dx, dy, dz) {   // re-seat matching cells by an offset (bent panels)
  const mv = [...g.map.values()].filter(pred);
  for (const c of mv) g.del(c.x, c.y, c.z);
  for (const c of mv) { const f = typeof dx === "function" ? dx(c) : [dx, dy, dz]; g.set(c.x + f[0], c.y + f[1], c.z + f[2], c.m); }
}
// voxel-rotate a set about a vertical hinge (pivot cells) by yaw, then droop (roll about the door's own x axis)
function hvRotateSet(src, pivot, yaw, droop) {
  const g = propSet(1), cells = [...src.map.values()];
  const R = mmul(eulerMat([0, yaw, 0]), eulerMat([droop, 0, 0])), Ri = mT(R);
  let mn = [1e9, 1e9, 1e9], mx = [-1e9, -1e9, -1e9];
  for (const c of cells) { const p = mvec(R, [c.x - pivot[0], c.y - pivot[1], c.z - pivot[2]]); for (let i = 0; i < 3; i++) { mn[i] = Math.min(mn[i], p[i] + pivot[i]); mx[i] = Math.max(mx[i], p[i] + pivot[i]); } }
  for (let x = Math.floor(mn[0]) - 1; x <= mx[0] + 1; x++) for (let y = Math.floor(mn[1]) - 1; y <= mx[1] + 1; y++) for (let z = Math.floor(mn[2]) - 1; z <= mx[2] + 1; z++) {
    const q = mvec(Ri, [x + 0.5 - pivot[0], y + 0.5 - pivot[1], z + 0.5 - pivot[2]]);
    const s = src.get(Math.floor(q[0] + pivot[0]) + 0.5, Math.floor(q[1] + pivot[1]) + 0.5, Math.floor(q[2] + pivot[2]) + 0.5);
    if (s) g.set(x + 0.5, y + 0.5, z + 0.5, s.m);
  }
  return g;
}

/* ------------------------------------------------------------------ the model */
function buildHumvee(opts) {
  const dmg = (opts && opts.damage) | 0;
  const body = propSet(1); hvBody(body);
  // doors
  const DOORS = [
    { part: "doorFL", side: 1, z: HV.DOOR_Z.F, seat: "driver", front: true },
    { part: "doorFR", side: -1, z: HV.DOOR_Z.F, seat: "front", front: true },
    { part: "doorRL", side: 1, z: HV.DOOR_Z.R, seat: "rearL", front: false },
    { part: "doorRR", side: -1, z: HV.DOOR_Z.R, seat: "rearR", front: false },
  ];
  const doorSets = {};
  for (const d of DOORS) { const g = propSet(1); hvDoor(g, d.side, d.z[0], d.z[1], d.front); d.pivotC = [d.side > 0 ? HV.X1 + 1 : HV.X0, 0, d.z[1] + 1]; doorSets[d.part] = g; }
  // hatch lid (in the roof opening, hinge at the rear edge) and turret ring (on the roof, rotates about Y)
  const hatch = propSet(1), turret = propSet(1);
  for (let x = -10; x < 10; x++) for (let z = -14; z < 6; z++) {
    const d = Math.hypot(x + 0.5 - HV.HATCH[0], z + 0.5 - HV.HATCH[1]);
    if (d < HV.HATCH_R) hatch.set(x + 0.5, HV.ROOF + 0.5, z + 0.5, d > HV.HATCH_R - 1.2 ? "containerDark" : "containerOlive");
  }
  B(hatch, -2, 1, HV.ROOF + 1, HV.ROOF + 1, 0, 0, "steel");          // grab handle
  for (let x = -12; x < 12; x++) for (let z = -16; z < 8; z++) {
    const d = Math.hypot(x + 0.5 - HV.HATCH[0], z + 0.5 - HV.HATCH[1]), a = Math.atan2(z + 0.5 - HV.HATCH[1], x + 0.5);
    if (d >= HV.RING_R[0] && d < HV.RING_R[1]) { turret.set(x + 0.5, HV.ROOF + 1.5, z + 0.5, "steelDark"); turret.set(x + 0.5, HV.ROOF + 2.5, z + 0.5, Math.round(a / (Math.PI / 8)) % 2 ? "containerDark" : "containerOlive"); }
  }
  B(turret, -2, 1, HV.ROOF + 3, HV.ROOF + 4, 5, 6, "gunMetal");      // empty pintle cradle at the ring front
  B(turret, -1, 0, HV.ROOF + 5, HV.ROOF + 5, 5, 6, "gunBlack");
  // suspension arms (body mount -> wheel hub), parent body
  const arms = [];
  for (const [n, sx, sz] of [["armFL", 1, 1], ["armFR", -1, 1], ["armRL", 1, -1], ["armRR", -1, -1]]) {
    const g = propSet(1), az = sz * HV.AXLE_Z;
    if (sx > 0) B(g, 11, 13, 8, 9, az - 1, az, "steelDark"); else B(g, -14, -12, 8, 9, az - 1, az, "steelDark");
    arms.push({ name: n, set: g, pivotC: [sx * 11, HV.AXLE_Y, az] });
  }
  // ---- damage
  const seed = 4100 + dmg * 17;
  if (dmg >= 1) {
    // bent front bumper (left end pushed back and down), cracked right windscreen pane with a bullet hole
    const k = dmg === 2 ? 2 : 1;   // wreck: the corner droops further (z push stays 1 cell so the tyre keeps its air gap)
    hvMoveCells(body, c => c.z > 43.9 && c.y > 8.9 && c.y < 14 && c.x > 10, c => [0, c.x > 17 ? -k : c.x > 14 ? -1 : 0, -1]);
    for (const c of [...body.map.values()]) if (c.m === "vehGlass" && c.z > 15 && c.x < 0) {
      const d = Math.hypot(c.x + 9, c.y - 30.5), h = pv(seed, c.x, c.y, c.z);
      if (d < 1) body.del(c.x, c.y, c.z); else if (d < 4.5 && (h < 0.55 || Math.abs(c.x + 9 - (c.y - 30.5)) < 0.8)) c.m = "vehGlassCrack";
    }
  }
  if (dmg === 2) {
    // dented hood, holes in the roof, sagging rear corner of the bed wall
    hvMoveCells(body, c => c.y > 24.9 && c.y < 27 && Math.hypot(c.x - 3, c.z - 34) < 6, 0, -1, 0);
    for (const c of [...body.map.values()]) if (c.y > HV.ROOF && c.y < HV.ROOF + 1 && Math.hypot(c.x - 12, c.z - 9) + pv(seed, c.x, 0, c.z) * 2 < 4) body.del(c.x, c.y, c.z);
    hvMoveCells(body, c => c.x < -19.9 && c.z < -40 && c.y > 21 && c.y < 26, -1, -1, 0);
  }
  if (dmg >= 1) {
    hvWear(body, dmg, seed);
    for (const [n, g] of Object.entries(doorSets)) hvWear(g, dmg, seed + n.length * 3 + (n.endsWith("L") ? 1 : 2));
    hvWear(hatch, dmg, seed + 5); hvWear(turret, dmg, seed + 6);
    for (const a of arms) hvWear(a.set, dmg, seed + 8);
  }
  // wreck: front-right door hangs open on one hinge (baked into the voxels), rear-right door is missing
  if (dmg === 2) doorSets.doorFR = hvRotateSet(doorSets.doorFR, [DOORS[1].pivotC[0], 13, DOORS[1].pivotC[2]], 0.62, -0.12);   // about the lower hinge: rear edge drops
  // ---- assemble
  const parts = [{ name: "body", set: body, unitM: PROP_M, pivot: [0, 0, 0], parent: null }];
  const doors = [];
  for (const d of DOORS) {
    const missing = dmg === 2 && d.part === "doorRR", jammed = dmg === 2 && d.part === "doorFR";
    if (!missing) parts.push({ name: d.part, set: hvShift(doorSets[d.part], d.pivotC), unitM: PROP_M, pivot: hvM(d.pivotC), parent: "body", note: "hinge at the door's front edge; open = rotate Y by openAngle" });
    const zMid = (d.z[0] + d.z[1] + 1) / 2 * PROP_M;
    doors.push({ part: d.part, side: d.side, openAngle: (jammed || missing) ? 0 : -d.side * 1.3, entry: jammed ? [d.side * 1.4, 0, -0.05] : [d.side * 1.6, 0, Math.round((zMid - 0.08) * 1000) / 1000], seat: d.seat,
      hinge: hvM(d.pivotC), missing: missing || undefined, jammed: jammed || undefined });
  }
  parts.push({ name: "hatch", set: hvShift(hatch, [0, HV.ROOF + 1, HV.HATCH[1] - HV.HATCH_R]), unitM: PROP_M, pivot: hvM([0, HV.ROOF + 1, HV.HATCH[1] - HV.HATCH_R]), parent: "body", note: "hinge at the rear edge; open = rotate X by hatch.openAngle" });
  parts.push({ name: "turret", set: hvShift(turret, [HV.HATCH[0], HV.ROOF + 1, HV.HATCH[1]]), unitM: PROP_M, pivot: hvM([HV.HATCH[0], HV.ROOF + 1, HV.HATCH[1]]), parent: "body", note: "ring centre; traverse = rotate Y" });
  for (const a of arms) parts.push({ name: a.name, set: hvShift(a.set, a.pivotC), unitM: PROP_M, pivot: hvM(a.pivotC), parent: "body", note: "body mount; swing = rotate Z" });
  const wheels = [];
  const flat = dmg === 2, wy = HV.AXLE_Y - (flat ? 2 : 0);
  for (const [n, sx, sz] of [["wheelFL", 1, 1], ["wheelFR", -1, 1], ["wheelRL", 1, -1], ["wheelRR", -1, -1]]) {
    const pc = [sx * (HV.TW[0] + HV.TW[1] + 1) / 2, wy, sz * HV.AXLE_Z];
    parts.push({ name: n, set: hvWheel(sx, flat), unitM: PROP_M, pivot: hvM(pc), parent: null, note: "wheel centre; spin = rotate X, steer = rotate Y (front)" });
    wheels.push({ part: n, pos: hvM(pc), radius: HV.R * PROP_M, flat: flat || undefined, steer: sz > 0 });
  }
  const sy = 0.72;   // hip height when seated (cushion top 0.70 m; head top ~1.71 m under the 1.80 m inner roof)
  const seats = [
    { name: "driver", pos: [0.575, sy, 0.3], yaw: 0, door: "doorFL", pose: "sit" },
    { name: "front", pos: [-0.575, sy, 0.3], yaw: 0, door: "doorFR", pose: "sit" },
    { name: "rearL", pos: [0.575, sy, -0.55], yaw: 0, door: "doorRL", pose: "sit" },
    { name: "rearR", pos: [-0.575, sy, -0.55], yaw: 0, door: "doorRR", pose: "sit" },
    { name: "turret", pos: [0, 0.6 + 0.7556, HV.HATCH[1] * PROP_M], yaw: 0, door: null, pose: "stand", note: "feet on the gunner's step (0.60 m), torso out of the hatch; enters through any door" },
  ];
  return {
    name: "humvee", label: ["Humvee", "Humvee (damaged)", "Humvee (wreck)"][dmg], damage: dmg, unitM: PROP_M,
    parts, doors, seats, wheels,
    hatch: { part: "hatch", axis: [1, 0, 0], openAngle: -1.9 },
    turretRing: { part: "turret", axis: [0, 1, 0], radius: HV.RING_R[1] * PROP_M, weapon: null },
    lights: dmg === 2 ? { head: [], tail: [] } : { head: [[0.875, 1.0, 2.25], [-0.875, 1.0, 2.25]], tail: [[1.05, 1.075, -2.3], [-1.05, 1.075, -2.3]] },
    chuteRig: HV_RIG.map(p => p.slice()),
    dims: { L: (HV.Z1 + 1 - HV.Z0) * PROP_M, W: (HV.X1 + 1 - HV.X0) * PROP_M, H: (HV.ROOF + 1) * PROP_M, wheelBase: 2 * HV.AXLE_Z * PROP_M, track: (HV.TW[0] + HV.TW[1] + 1) * PROP_M,
            wheelRadius: HV.R * PROP_M, groundClearance: 8 * PROP_M, Wmirrors: 2 * 23 * PROP_M, Hturret: (HV.ROOF + 6) * PROP_M },
  };
}

/* ------------------------------------------------------------------ four airdrop parachutes */
// Approved canopy style (parachute() with the para_infantry / para_cargo materials), bigger. Each entry:
// { parts: [canopy, lines] (pivot = riser point, the page puts it on chuteRig[rig]), rig, rigPoint, tilt }.
// tilt = suggested Euler XYZ (rad) leaning each canopy outward so the four canopies do not intersect.
function buildHumveeChutes() {
  const MATS = [{ a: "canopyOlive", b: "canopyDark", seam: "canopyDark", skirt: "canopyDark" }, { a: "canopyTan", b: "canopyOlive", seam: "canopyDark", skirt: "canopyDark" }];
  return HV_RIG.map((rp, i) => {
    const parts = parachute({ R: 3.2, H: 2.4, lineLen: 6.0, gores: 24, unitC: 0.10, mats: MATS[(i + (i >> 1)) % 2], name: "humvee_chute" + i });
    return { parts: parts.map(p => Object.assign({}, p, { parent: null })), rig: i, rigPoint: rp.slice(), tilt: [Math.sign(rp[2]) * 0.22, 0, -Math.sign(rp[0]) * 0.40] };
  });
}
