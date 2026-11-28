#!/usr/bin/env node
// Self-test of the Humvee model (tools/vehicle_lab/humvee_model.js), no renderer.
//   node tools/vehicle_lab/test_model.mjs
// Evaluates the approved military library (cut out of tools/military_lab/military_lab_v1.html between the library
// markers, like tools/convert_military.mjs) and then humvee_model.js in the same vm context (browser order), builds
// damage 0 / 1 / 2 and the four airdrop canopies, prints parts / bounds / dims / seats / doors and exits 1 when:
//   - a door / wheel / arm / hatch / turret cell overlaps a body cell (model space, rest pose),
//   - dims are outside L 4.3-4.9, W 2.0-2.4, H 1.7-2.0 m,
//   - a seat position lies outside the body bounds, a door entry point lies inside the body footprint,
//   - a required part is missing, a part set is empty, a material is unknown, a cell is off the part lattice.
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, "../..");
const html = fs.readFileSync(path.join(root, "tools/military_lab/military_lab_v1.html"), "utf8");
const A = "/* === MILITARY LIBRARY BEGIN === */", Bm = "/* === MILITARY LIBRARY END === */";
const a = html.indexOf(A), b = html.indexOf(Bm);
if (a < 0 || b < 0) throw new Error("military library markers missing");
const libSrc = html.slice(a, b), vehSrc = fs.readFileSync(path.join(here, "humvee_model.js"), "utf8");

// 1) browser order inside one strict IIFE (as the built page runs it): must evaluate and build without errors
{
  const ctx = { console, Math }; vm.createContext(ctx);
  vm.runInContext(`(function () { "use strict";\n${libSrc}\n${vehSrc}\n;[0, 1, 2].forEach(d => buildHumvee({ damage: d })); buildHumveeChutes(); })();`, ctx, { filename: "page_order.js" });
}
// 2) two scripts in one context (library first, then the vehicle file) for the checks
const ctx = { console, Math }; vm.createContext(ctx);
vm.runInContext(libSrc, ctx, { filename: "military_library.js" });
vm.runInContext(vehSrc, ctx, { filename: "humvee_model.js" });
const L = vm.runInContext("({ buildHumvee, buildHumveeChutes, PALETTE, PAL, PROP_M, PAL_VEH_COUNT })", ctx);

let fails = 0;
const fail = msg => { fails++; console.log("  FAIL: " + msg); };
const f3 = v => "[" + v.map(x => x.toFixed(3)).join(", ") + "]";
const REQUIRED = ["body", "doorFL", "doorFR", "doorRL", "doorRR", "hatch", "wheelFL", "wheelFR", "wheelRL", "wheelRR"];
if (L.PALETTE.length > 256) fail("palette has " + L.PALETTE.length + " entries (8-bit index)");
console.log(`palette: ${L.PALETTE.length} entries (vehicle-only from index ${L.PAL_VEH_COUNT}: ${L.PALETTE.slice(L.PAL_VEH_COUNT).map(p => p.name).join(", ")})`);

function modelCells(p) {   // model-space cell keys (integer floor of the centre) + bounds in metres
  const u = p.unitM, piv = p.pivot.map(v => v / u), keys = new Map();
  const mn = [1e9, 1e9, 1e9], mx = [-1e9, -1e9, -1e9];
  for (const c of p.set.map.values()) {
    const w = [c.x + piv[0], c.y + piv[1], c.z + piv[2]];
    if (w.some(v => Math.abs(v - Math.floor(v) - 0.5) > 1e-6)) { fail(`${p.name}: cell off the lattice ${f3(w)}`); break; }
    if (!(c.m in L.PAL)) fail(`${p.name}: unknown material ${c.m}`);
    keys.set(w.map(Math.floor).join(","), c.m);
    for (let i = 0; i < 3; i++) { mn[i] = Math.min(mn[i], (w[i] - 0.5) * u); mx[i] = Math.max(mx[i], (w[i] + 0.5) * u); }
  }
  return { keys, mn, mx };
}

for (const dmg of [0, 1, 2]) {
  const m = L.buildHumvee({ damage: dmg });
  console.log(`\n=== buildHumvee({ damage: ${dmg} }) : ${m.label} ===`);
  const names = m.parts.map(p => p.name);
  for (const r of REQUIRED) if (!names.includes(r) && !(dmg === 2 && r === "doorRR")) fail("missing part " + r);
  if (m.unitM !== L.PROP_M) fail("unitM != PROP_M");
  const MC = {};
  let total = 0, all = [1e9, 1e9, 1e9, -1e9, -1e9, -1e9];
  const jammed = new Set(m.doors.filter(d => d.jammed).map(d => d.part));
  let fit = [1e9, -1e9];   // closed-pose width (a door that hangs open is left out)
  for (const p of m.parts) {
    if (!p.set.map.size) fail(p.name + ": empty set");
    if (p.parent && !names.includes(p.parent)) fail(p.name + ": unknown parent " + p.parent);
    const c = MC[p.name] = modelCells(p); total += p.set.map.size;
    for (let i = 0; i < 3; i++) { all[i] = Math.min(all[i], c.mn[i]); all[i + 3] = Math.max(all[i + 3], c.mx[i]); }
    if (!jammed.has(p.name)) fit = [Math.min(fit[0], c.mn[0]), Math.max(fit[1], c.mx[0])];
    console.log(`  ${p.name.padEnd(8)} cells ${String(p.set.map.size).padStart(6)}  pivot ${f3(p.pivot)}  parent ${String(p.parent).padEnd(5)}  bbox ${f3(c.mn)} .. ${f3(c.mx)}`);
  }
  console.log(`  total cells ${total}; overall bbox ${f3(all.slice(0, 3))} .. ${f3(all.slice(3))}`);
  // overlaps with the body (and wheel / arm clearance)
  const body = MC.body;
  for (const p of m.parts) {
    if (p.name === "body") continue;
    let n = 0; for (const k of MC[p.name].keys.keys()) if (body.keys.has(k)) n++;
    if (n) fail(`${p.name}: ${n} cells overlap the body`);
  }
  for (const [x, y] of [["wheelFL", "armFL"], ["wheelFR", "armFR"], ["wheelRL", "armRL"], ["wheelRR", "armRR"]]) {
    if (!MC[x] || !MC[y]) continue; let n = 0; for (const k of MC[x].keys.keys()) if (MC[y].keys.has(k)) n++; if (n) fail(`${x} overlaps ${y} (${n})`);
  }
  for (const w of m.wheels) {   // smallest gap between tyre cells and body cells (cells), arch clearance
    const wk = [...MC[w.part].keys.keys()].map(k => k.split(",").map(Number));
    let gap = 1e9;
    for (const k of body.keys.keys()) {
      const [x, y, z] = k.split(",").map(Number);
      if (Math.abs(z * 0.05 - w.pos[2]) > 0.75 || Math.abs(x * 0.05 - w.pos[0]) > 0.4) continue;
      for (const q of wk) { const d = Math.max(Math.abs(q[0] - x), Math.abs(q[1] - y), Math.abs(q[2] - z)) - 1; if (d < gap) gap = d; }
    }
    console.log(`  ${w.part}: pos ${f3(w.pos)} r ${w.radius}${w.flat ? " FLAT" : ""}${w.steer ? " steer" : ""}  min air gap to the body ${gap} cells (${(gap * 0.05).toFixed(2)} m)`);
    if (gap < 1) fail(w.part + ": no visible gap to the body");
    const minY = MC[w.part].mn[1]; if (Math.abs(minY) > 1e-6) fail(`${w.part}: tyre bottom at ${minY.toFixed(3)} m, not on the ground`);
  }
  // dims
  const d = m.dims;
  console.log(`  dims ${JSON.stringify(d)}`);
  if (!(d.L >= 4.3 && d.L <= 4.9)) fail("dims.L " + d.L); if (!(d.W >= 2.0 && d.W <= 2.4)) fail("dims.W " + d.W); if (!(d.H >= 1.7 && d.H <= 2.0)) fail("dims.H " + d.H);
  const bL = body.mx[2] - body.mn[2], bH = body.mx[1];
  if (Math.abs(bL - d.L) > 0.051) fail(`body length ${bL} != dims.L`); if (fit[1] - fit[0] > 2.4 + 1e-6) fail("overall width " + (fit[1] - fit[0]));
  console.log(`  measured: body L ${bL.toFixed(2)} m, overall W ${(fit[1] - fit[0]).toFixed(2)} m (closed doors), body top ${bH.toFixed(2)} m, overall top ${all[4].toFixed(2)} m, lowest body cell ${body.mn[1].toFixed(2)} m (ground clearance)`);
  // seats
  for (const s of m.seats) {
    const inside = s.pos.every((v, i) => v > body.mn[i] && v < body.mx[i]);
    console.log(`  seat ${s.name.padEnd(6)} pos ${f3(s.pos)} yaw ${s.yaw} door ${s.door} pose ${s.pose}${inside ? "" : "  <-- OUTSIDE"}`);
    if (!inside) fail("seat outside the body bounds: " + s.name);
  }
  if (m.seats.length !== 4) fail("expected 4 door seats");   // owner: transport only, capacity 6 (all inside, hidden)
  if (m.capacity !== 6) fail("expected capacity 6");
  // doors
  for (const dr of m.doors) {
    const e = dr.entry, inFoot = e[0] > body.mn[0] && e[0] < body.mx[0] && e[2] > body.mn[2] && e[2] < body.mx[2];
    console.log(`  door ${dr.part} side ${dr.side} openAngle ${dr.openAngle.toFixed(2)} entry ${f3(e)} seat ${dr.seat} hinge ${f3(dr.hinge)}${dr.missing ? " MISSING" : ""}${dr.jammed ? " JAMMED (hangs open, baked)" : ""}`);
    if (inFoot) fail("door entry inside the body footprint: " + dr.part);
    if (e[1] !== 0) fail("door entry not on the ground: " + dr.part);
    if (!dr.missing && !dr.jammed) {   // opening must swing the door's rear edge outward
      const p = m.parts.find(q => q.name === dr.part), th = dr.openAngle, rear = [0, 0, -0.75];
      const x = rear[0] * Math.cos(th) + rear[2] * Math.sin(th);
      if (Math.sign(x) !== dr.side) fail(dr.part + ": openAngle swings inward");
      if (!p) fail("door part missing: " + dr.part);
    }
  }
  console.log(`  chuteRig ${m.chuteRig.map(f3).join(" ")}`);
  for (const r of m.chuteRig) if (!body.keys.has(r.map((v, i) => Math.floor(v / 0.05 - (i === 1 ? 0.5 : 0))).join(","))) fail("chute rig point not on a body cell: " + f3(r));
  console.log(`  hatch ${JSON.stringify(m.hatch)} turretRing ${JSON.stringify(m.turretRing)}`);
}

// chutes
console.log("\n=== buildHumveeChutes() ===");
const ch = L.buildHumveeChutes();
if (ch.length !== 4) fail("expected 4 chutes");
const centres = [];
for (const c of ch) {
  const info = c.parts.map(p => { const mc = modelCells(p); return `${p.name} ${p.set.map.size} cells (unit ${p.unitM}) bbox ${f3(mc.mn)}..${f3(mc.mx)}`; }).join(" | ");
  console.log(`  chute ${c.rig} rig ${f3(c.rigPoint)} tilt ${f3(c.tilt)}: ${info}`);
  const can = c.parts.find(p => p.name === "canopy"), lin = c.parts.find(p => p.name === "lines");
  if (!can || !lin) fail("chute parts must be canopy + lines");
  // lines end at the riser point = pivot
  const lb = modelCells(lin); if (Math.abs(lb.mn[1]) > 1e-6) fail("lines do not end at the pivot");
  // canopy centre after the suggested tilt (Euler XYZ, small angles: R = Rx * Ry * Rz applied to (0, h, 0))
  const h = 6.0 + 1.2, [rx, , rz] = c.tilt, v = [-Math.sin(rz) * h, Math.cos(rz) * h, 0];
  const v2 = [v[0], v[1] * Math.cos(rx) - v[2] * Math.sin(rx), v[1] * Math.sin(rx) + v[2] * Math.cos(rx)];
  centres.push(c.rigPoint.map((p, i) => p + v2[i]));
}
let minSep = 1e9; for (let i = 0; i < 4; i++) for (let j = i + 1; j < 4; j++) minSep = Math.min(minSep, Math.hypot(centres[i][0] - centres[j][0], centres[i][2] - centres[j][2]));
console.log(`  canopy centres with the suggested tilt: ${centres.map(f3).join(" ")}; min horizontal separation ${minSep.toFixed(2)} m (2R = 6.4 m)`);
if (minSep < 6.4) fail("suggested tilt lets canopies overlap");

console.log(fails ? `\n${fails} FAILURE(S)` : "\nALL CHECKS PASSED");
process.exit(fails ? 1 : 0);
