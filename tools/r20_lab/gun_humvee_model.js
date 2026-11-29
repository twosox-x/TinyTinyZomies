/* ---------------------------------------------------------------------------------------------------------------
   GUN HUMVEE (R20 Lab, preview; PENDING OWNER REVIEW). A variant of the APPROVED Humvee (buildHumvee, untouched):
   same body, doors, wheels, damage states; the roof hatch is replaced by a rotating turret ring with a 3-sided armour
   shield and a heavy machine gun on a pitching cradle. No passengers: crew of two (driver = engineer, gunner = MG).
   Renderer-free library code (military + vehicle library scope). Prop voxels (5 cm), approved palette.
   Parts added: turret (parent body, pivot = ring centre on the roof, rotate Y), gun (parent turret, pivot = trunnion,
   rotate X = elevation). Sockets: muzzle (gun frame), gunnerFeet (turret frame).
   --------------------------------------------------------------------------------------------------------------- */
const GH = { RING_Y: HV.ROOF + 1, RING_Z: HV.HATCH[1], TRUN_Y: 9, TRUN_Z: 7 };   // ring centre (cells); trunnion in the turret frame
function ghTurret(dmg) {
  const g = propSet(1), P = "vehTan", PD = "vehTanDark";
  // ring (as the approved one: steel base + segmented tan collar)
  for (let x = -12; x < 12; x++) for (let z = -12; z < 12; z++) {
    const d = Math.hypot(x + 0.5, z + 0.5), a = Math.atan2(z + 0.5, x + 0.5);
    if (d >= HV.RING_R[0] && d < HV.RING_R[1]) { g.set(x + 0.5, 0.5, z + 0.5, "steelDark"); g.set(x + 0.5, 1.5, z + 0.5, Math.round(a / (Math.PI / 8)) % 2 ? PD : P); }
  }
  // gunner platform (inside the ring, below the roof line) and the ring's traverse handle
  for (let x = -7; x < 7; x++) for (let z = -7; z < 7; z++) if (Math.hypot(x + 0.5, z + 0.5) < 7) g.set(x + 0.5, -11.5, z + 0.5, "steelDark");
  B(g, -1, 0, -11, -1, -7, -7, "steelDark");                                // platform post
  // 3-sided armour shield: front plate with a gun slot, two angled side wings; tan with dark edges
  for (let x = -11; x <= 10; x++) for (let y = 2; y <= 13; y++) {
    if (Math.abs(x + 0.5) < 2.5 && y >= 6 && y <= 10) continue;            // gun slot
    g.set(x + 0.5, y + 0.5, 10.5, y === 13 || x === -11 || x === 10 ? PD : P);
    g.set(x + 0.5, y + 0.5, 11.5, P);
  }
  for (let k = 0; k <= 9; k++) for (let y = 2; y <= 12; y++) {             // side wings, swept back
    const z = 10 - k;
    for (const s of [1, -1]) { const x = s > 0 ? 11 + Math.floor(k * 0.35) : -12 - Math.floor(k * 0.35); g.set(x + 0.5, y + 0.5, z + 0.5, y === 12 || k === 9 ? PD : P); }
  }
  B(g, -11, 10, 14, 14, 10, 11, PD);                                         // top lip
  // vision block (thick glass) in the front plate, right of the gun slot
  B(g, 4, 7, 9, 10, 12, 12, "vehGlass");
  // ammo can + feed chute on the left of the cradle
  B(g, 4, 8, 3, 7, 1, 6, "olive"); B(g, 4, 8, 7, 7, 1, 6, "steelDark");
  if (dmg >= 1) for (const c of [...g.map.values()]) { const h = pv(5207 + dmg, c.x, c.y, c.z); if (c.m === P && h < 0.12 * dmg) c.m = dmg === 2 ? "burnt" : "scuff"; }
  if (dmg === 2) for (const c of [...g.map.values()]) if (c.y > 2 && c.z > 9 && pv(911, c.x, c.y, c.z) < 0.18) g.del(c.x, c.y, c.z);
  return g;
}
function ghGun(dmg) {   // heavy MG (generic, M2-style proportions): receiver, perforated jacket, long barrel, spade grips
  const g = propSet(1), K = "gunBlack", M = "gunMetal";
  // pivot (0,0,0) = trunnion; +Z = muzzle
  B(g, -2, 1, -2, 1, -5, 4, K);                    // receiver
  B(g, -2, 1, 2, 2, -4, 3, M);                     // top cover
  B(g, -1, 0, -1, 0, 5, 10, M);                    // barrel jacket (perforated)
  for (let z = 5; z <= 10; z += 2) { g.del(-1.5, 0.5, z + 0.5); }
  B(g, -1, 0, -1, 0, 11, 26, K);                   // barrel
  B(g, -1, 0, -1, 0, 27, 28, M);                   // flash hider
  B(g, -3, 2, -1, 0, -7, -6, M);                   // back plate
  B(g, -3, -2, -3, 1, -9, -8, K); B(g, 1, 2, -3, 1, -9, -8, K);   // spade grips
  B(g, -1, 0, 3, 4, -1, 1, M);                     // rear sight
  B(g, -2, 1, -5, -3, -1, 2, M);                   // cradle yoke
  B(g, 2, 3, -1, 0, -2, 1, "olive");               // feed tray (belt from the can)
  if (dmg === 2) for (const c of [...g.map.values()]) if (pv(733, c.x, c.y, c.z) < 0.15) c.m = "burnt";
  return g;
}
// owner R20 review: in the turret the gunner is part of the vehicle model (not the full soldier actor with its own
// weapon): an upper-body crew figure at the soldiers' voxel size (V_M), hands on the MG's spade grips; turns with the turret.
function ghCrewFigure() {
  const g = makeSet(1);   // cells of V_M (1.7 / 18 m), the soldiers' voxel; origin = ring centre
  const cam = (x, y, z) => ["mcTan", "mcGreen", "mcBrown", "mcTan"][Math.floor(pv(77, x, y, z) * 4)];
  const put = (x0, x1, y0, y1, z0, z1, m) => { for (let x = x0; x <= x1; x++) for (let y = y0; y <= y1; y++) for (let z = z0; z <= z1; z++) g.set(x + 0.5, y + 0.5, z + 0.5, typeof m === "function" ? m(x, y, z) : m); };
  put(-2, 1, -6, 3, -6, -4, cam);                 // torso (from inside the cab up through the ring)
  put(-2, 1, 0, 3, -7, -7, "coyote");             // plate carrier back
  put(-2, 1, 0, 2, -3, -3, "coyote");             // plate carrier front + pouches
  put(-1, 0, 2, 2, -2, -2, "coyoteDark");
  put(-1, 0, 4, 4, -5, -4, "skin2");              // neck
  put(-1, 0, 5, 6, -5, -4, "skin2");              // head
  put(-1, 0, 5, 5, -3, -3, "lens");               // goggles
  put(-2, 1, 7, 7, -6, -3, "coyote");             // helmet
  put(-2, 1, 6, 6, -6, -6, "coyoteDark"); put(-2, -2, 5, 6, -5, -4, "coyoteDark"); put(1, 1, 5, 6, -5, -4, "coyoteDark");
  for (const sx of [-1, 1]) {                     // arms: shoulders -> forearms forward -> gloves on the grips
    const xa = sx < 0 ? -3 : 2;
    put(xa, xa, 2, 3, -5, -4, cam);
    put(xa, xa, 2, 2, -3, -2, cam);
    put(sx < 0 ? -2 : 1, sx < 0 ? -2 : 1, 2, 2, -1, -1, "black");
  }
  return g;
}
function buildGunHumvee(opts) {
  const dmg = (opts && opts.damage) | 0;
  const m = buildHumvee({ damage: dmg });
  m.parts = m.parts.filter(p => p.name !== "hatch");                       // the turret replaces the hatch lid
  const ringC = [0, GH.RING_Y, GH.RING_Z];
  m.parts.push({ name: "turret", set: ghTurret(dmg), unitM: PROP_M, pivot: hvM(ringC), parent: "body", note: "ring centre; traverse = rotate Y" });
  const trun = [0, GH.TRUN_Y, GH.TRUN_Z];
  const trunModel = [0, GH.RING_Y + GH.TRUN_Y, GH.RING_Z + GH.TRUN_Z];   // pivots are model-space (library convention)
  m.parts.push({ name: "gun", set: ghGun(dmg), unitM: PROP_M, pivot: hvM(trunModel), parent: "turret", note: "trunnion (turret frame); elevation = rotate X (negative = up)" });
  m.parts.push({ name: "crew", set: ghCrewFigure(), unitM: V_M, pivot: hvM(ringC), parent: "turret", note: "turret gunner figure (V_M voxels); hidden when the gunner is out" });
  m.name = "gun_humvee"; m.label = ["Gun Humvee", "Gun Humvee (damaged)", "Gun Humvee (wreck)"][dmg];
  m.hatch = null;
  m.turret = { part: "turret", gun: "gun", traverse: [-Math.PI, Math.PI], elevation: [-0.35, 0.18], rpm: 500,
               muzzle: hvM([0, -0.5, 29]), gunnerFeet: hvM([0, -11, -4]), ringCentre: hvM(ringC), trunnion: hvM(trun) };
  m.capacity = 2;   // owner R20: no passengers; crew = driver (engineer) + gunner (MG)
  m.crew = [{ role: "driver", cls: "engineer", seat: "driver" }, { role: "gunner", cls: "mg", seat: "turret" }];
  m.dims.Hturret = (GH.RING_Y + 15) * PROP_M;
  return m;
}
