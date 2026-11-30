#!/usr/bin/env node
/*
 * Tiny Tiny Zombies — military asset converter (Phase 7 Stage A).
 *
 *   node tools/convert_military.mjs [path/to/military_lab.html]
 *
 * Source of truth: tools/military_lab/military_lab_v1.html. Like tools/convert_characters.mjs this does NOT
 * re-type the design: it cuts the renderer-free library out of the Lab (between the markers
 * "MILITARY LIBRARY BEGIN" / "MILITARY LIBRARY END"), runs it in a Node vm sandbox and meshes its models with the
 * Lab's own face / AO / greedy code. Format: docs/MILITARY_ASSETS.md.
 *
 * Checks (abort on failure):
 *   - greedy mesh == culled mesh, unit face by unit face (position, direction, material, AO)
 *   - every vertex lies on the part's half-cell lattice and inside the 10-bit range
 *   - no floating parts: rest-pose voxels form connected pieces that each touch the ground (or the model's anchor)
 *   - no coplanar overlaps: no two parts expose a face on the same plane, in the same direction, over the same area
 *
 * Outputs (deterministic, byte-identical for the same input):
 *   assets/military/infantry.ttzm + infantry.json
 *   assets/military/props.ttzm    + props.json
 *   assets/military/anims.bin     + anims.json    (clips, docs/MILITARY_ANIMS.md)
 *   assets/military/specialists.ttzm      + specialists.json       (Phase 7b: engineers, flamethrowers, tools, site props)
 *   assets/military/specialist_anims.bin  + specialist_anims.json  (Phase 7b clips; same TTZA format + tool / stow flags)
 *   assets/military/structures.ttzm       + structures.json        (Phase 7b: towers, generator, floodlight, fuel; palette = specialists + PAL_SPEC_COUNT..)
 *   assets/military/vehicles.ttzm         + vehicles.json          (Humvee variants + 4 airdrop canopies from tools/vehicle_lab/humvee_model.js, evaluated last; palette = full + vehicle colours; json adds a "vehicles" block)
 * The v1 files (infantry, props, anims) are written exactly as before (v1 palette only: PAL_V1_COUNT entries), so they
 * stay byte-identical to the approved assets; the specialists live in their own files.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const ARGS = process.argv.slice(2), GIANTS_ONLY = ARGS.includes("--giants-only");   // [GIANT ASSETS] --giants-only: iterate on giants.* only
const SRC = ARGS.find(a => !a.startsWith("--")) || path.join(ROOT, "tools/military_lab/military_lab_v1.html");
const FORMAT_VERSION = 1;

const html = fs.readFileSync(SRC, "utf8");
const A = "/* === MILITARY LIBRARY BEGIN === */", Bm = "/* === MILITARY LIBRARY END === */";
const a = html.indexOf(A), b = html.indexOf(Bm);
if (a < 0 || b < 0) throw new Error("Military Lab source layout not recognised (library markers missing)");
const sandbox = { console, Math };
vm.createContext(sandbox);
const lib = vm.runInContext(html.slice(a, b) + `
;({ buildAll, buildAnims, PALETTE, PAL, partFaces, quadsCulled, quadsGreedy, rigidGroup, DIRS, CORN, V_M, PROP_M, SLOTS, PIVOT, HAND, MIL_VERSION,
     ANIM_VERSION, ANIM_HZ, BODY_STRIDE, CANOPY_STRIDE, CRATE_STRIDE, HAND_ITEM, ANIM_CLASSES,
     WEAPON_STRIDE, FLAG_DROPPED, posedBodyCells, posedMinY, weaponCells, fk, eulerMat, mvec, vadd, mmul,
     PAL_V1_COUNT, PAL_SPEC_COUNT, buildStructures, buildSpecialists, buildSpecialistAnims, FLAG_STOWED, TOOL_SHIFT, TOOL_ID, SPEC_CLASSES, stowPlacement, toolCells, limbIntrusion, LIMB_TOL })`, sandbox, { filename: "military_lab_v1.html" });

const t0 = Date.now();
const { infantry, props } = lib.buildAll();
const DIRS = lib.DIRS;
const r6 = x => Math.round(x * 1e6) / 1e6;
const vr = v => v.map(r6);

// ------------------------------------------------------------------ lossless check (greedy vs culled)
function unitFaces(quads, s) {
  const out = new Map();
  for (const q of quads) {
    const d = DIRS[q.di];
    const dot = (p, ax) => p[0] * ax[0] + p[1] * ax[1] + p[2] * ax[2];
    const us = q.corners.map(p => dot(p, d.u)), vs = q.corners.map(p => dot(p, d.v));
    const u0 = Math.min(...us), u1 = Math.max(...us), v0 = Math.min(...vs), v1 = Math.max(...vs), pl = dot(q.corners[0], d.n);
    const uniform = q.ao.every(x => x === q.ao[0]);
    if (!uniform && (q.w !== 1 || q.h !== 1)) throw new Error("merged quad with non-uniform AO");
    for (let u = u0 + s / 2; u < u1; u += s) for (let v = v0 + s / 2; v < v1; v += s) {
      const k = q.di + "|" + Math.round(pl * 8) + "|" + Math.round(u * 8) + "|" + Math.round(v * 8);
      if (out.has(k)) throw new Error("overlapping faces in a mesh");
      out.set(k, q.m + ":" + (uniform ? [q.ao[0], q.ao[0], q.ao[0], q.ao[0]] : q.ao).join(""));
    }
  }
  return out;
}
function verify(culled, greedy, s, label) {
  const A1 = unitFaces(culled, s), A2 = unitFaces(greedy, s);
  if (A1.size !== A2.size) throw new Error(`${label}: greedy face count ${A2.size} != culled ${A1.size}`);
  for (const [k, v] of A1) if (A2.get(k) !== v) throw new Error(`${label}: face ${k} differs`);
}

// ------------------------------------------------------------------ packing
function emit(out, q, origin, s) {
  const order = (q.ao[0] + q.ao[2] < q.ao[1] + q.ao[3]) ? [1, 2, 3, 1, 3, 0] : [0, 1, 2, 0, 2, 3];
  for (const i of order) {
    const c = q.corners[i];
    const h = [0, 1, 2].map(k => (c[k] - origin[k]) / (s / 2));
    for (const x of h) { if (Math.abs(x - Math.round(x)) > 1e-6) throw new Error("vertex off the half-cell lattice"); if (Math.abs(x) > 511) throw new Error("vertex out of 10-bit range"); }
    const [x, y, z] = h.map(v => Math.round(v) + 512);
    out.push((x | (y << 10) | (z << 20)) >>> 0, (q.di | (q.ao[i] << 3) | (q.m << 5)) >>> 0);
  }
}

// ------------------------------------------------------------------ rest-pose checks (floating parts, coplanar overlaps)
// parts are rasterised into a common sub-grid of `sub` metres
function partModelCells(model, p) {
  // cell centres (metres, model space, rest pose) and cell edge (metres)
  const off = p.weaponSpace ? lib.HAND.R : [0, 0, 0];
  return [...p.set.map.values()].map(c => [(c.x + off[0]) * p.unitM, (c.y + off[1]) * p.unitM, (c.z + off[2]) * p.unitM]);
}
function checkModel(model, sub, anchor) {
  // --- connectivity
  const cells = new Map();
  const key = (i, j, k) => i + "," + j + "," + k;
  let minJ = Infinity;
  for (const p of model.parts) {
    const e = p.set.size * p.unitM, n = Math.round(e / sub);
    for (const c of partModelCells(model, p)) {
      const i0 = Math.round((c[0] - e / 2) / sub), j0 = Math.round((c[1] - e / 2) / sub), k0 = Math.round((c[2] - e / 2) / sub);
      for (let i = 0; i < n; i++) for (let j = 0; j < n; j++) for (let k = 0; k < n; k++) { cells.set(key(i0 + i, j0 + j, k0 + k), [i0 + i, j0 + j, k0 + k]); minJ = Math.min(minJ, j0 + j); }
    }
  }
  const seen = new Set(), comps = [];
  for (const [k0, c0] of cells) {
    if (seen.has(k0)) continue;
    const stack = [c0]; seen.add(k0); let lowest = Infinity, n = 0, at = null;
    while (stack.length) {
      const [i, j, k] = stack.pop(); n++; if (j < lowest) { lowest = j; at = [i, j, k]; }
      for (let di = -1; di <= 1; di++) for (let dj = -1; dj <= 1; dj++) for (let dk = -1; dk <= 1; dk++) {
        const kk = key(i + di, j + dj, k + dk);
        if (!seen.has(kk) && cells.has(kk)) { seen.add(kk); stack.push([i + di, j + dj, k + dk]); }
      }
    }
    comps.push({ n, lowest, at });
  }
  const problems = [];
  if (anchor === "ground") { for (const c of comps) if (c.lowest !== 0) (c.n <= (model.floatTol || 0) ? (model.warnings = model.warnings || []) : problems).push(`floating piece of ${c.n} sub-cells (lowest ${c.lowest}, at ${c.at.map(v => (v * sub).toFixed(3))} m)`); }
  else if (comps.length !== 1) {
    const big = Math.max(...comps.map(c => c.n)), small = comps.filter(c => c.n !== big);
    if (model.floatTol && comps.filter(c => c.n === big).length === 1 && small.every(c => c.n <= model.floatTol))   // tolerated, reported
      (model.warnings = model.warnings || []).push(...small.map(c => `separate piece of ${c.n} sub-cells at ${c.at.map(v => (v * sub).toFixed(3))} m`));
    else problems.push(`${comps.length} separate pieces (sizes ${comps.map(c => c.n).join(", ")})`);
  }
  // --- coplanar same-direction faces from different parts
  const faceOwner = new Map();
  let coplanar = 0; const coplanarAt = [];
  for (const p of model.parts) {
    const s = p.set.size, e = s * p.unitM, n = Math.round(e / sub), off = p.weaponSpace ? lib.HAND.R : [0, 0, 0];
    const faces = lib.partFaces(p.set, lib.rigidGroup(model, p));
    for (const f of faces) {
      const d = DIRS[f.di];
      const c = [f.c.x + off[0], f.c.y + off[1], f.c.z + off[2]].map(v => v * p.unitM);
      const fc = [0, 1, 2].map(k => c[k] + d.n[k] * e / 2);
      for (let i = 0; i < n; i++) for (let j = 0; j < n; j++) {
        const pt = [0, 1, 2].map(k => fc[k] + d.u[k] * (-e / 2 + (i + 0.5) * sub) + d.v[k] * (-e / 2 + (j + 0.5) * sub));
        const kk = f.di + "|" + pt.map(v => Math.round(v / sub * 2)).join(",");
        const o = faceOwner.get(kk);
        if (o !== undefined && o !== p.name) { coplanar++; if (coplanarAt.length < 4) coplanarAt.push(`${o}/${p.name} dir ${f.di} at ${pt.map(v => v.toFixed(3))}`); }
        else faceOwner.set(kk, p.name);
      }
    }
  }
  if (coplanar && coplanar <= (model.coplanarTol || 0)) console.warn(`${model.name}: WARNING (tolerated, <= ${model.coplanarTol} sub-faces): ${coplanar} coplanar overlapping sub-faces (${coplanarAt.join("; ")})`);
  else if (coplanar) problems.push(`${coplanar} coplanar overlapping sub-faces (${coplanarAt.join("; ")})`);
  return problems;
}

// ------------------------------------------------------------------ bake one file
function bake(models, file, isInfAll, palette, extraManifest) {
  const verts = [];
  const outModels = [];
  const stats = [];
  const allProblems = [];
  for (const m of models) {
    const isInf = isInfAll === "auto" ? m.kind === "infantry" : isInfAll;
    const parts = [];
    let tri = 0, culledTri = 0;
    for (const p of m.parts) {
      const faces = lib.partFaces(p.set, lib.rigidGroup(m, p));
      const culled = lib.quadsCulled(p.set, faces), greedy = lib.quadsGreedy(p.set, faces);
      verify(culled, greedy, p.set.size, `${m.name}/${p.name}`);
      const origin = p.weaponSpace ? [0, 0, 0] : p.pivot;
      const first = verts.length / 2;
      for (const q of greedy) emit(verts, q, origin, p.set.size);
      const count = verts.length / 2 - first;
      tri += count / 3; culledTri += culled.length * 2;
      parts.push({ name: p.name, parent: p.parent ? m.parts.findIndex(q => q.name === p.parent) : -1, slot: p.slot || null,
                   pivot: vr(p.pivot.map(v => v * p.unitM)), unit: r6(p.set.size * p.unitM), first, count, rigid: p.rigid !== false,
                   voxels: p.set.map.size, ...(p.note ? { note: p.note } : {}) });
    }
    // bounds in rest pose (metres)
    const mn = [Infinity, Infinity, Infinity], mx = [-Infinity, -Infinity, -Infinity];
    for (const p of m.parts) { const e = p.set.size * p.unitM / 2; for (const c of partModelCells(m, p)) for (let k = 0; k < 3; k++) { mn[k] = Math.min(mn[k], c[k] - e); mx[k] = Math.max(mx[k], c[k] + e); } }
    const anchor = isInf ? "ground" : (m.anchor || "ground");
    const sub = isInf ? lib.V_M / 4 : (m.checkSub || lib.PROP_M);
    const problems = m.noCheck ? [] : checkModel(m, sub, anchor);   // noCheck: derived LODs (the full model is checked)
    if (problems.length) allProblems.push(`${m.name}: ${problems.join("; ")}`);
    if (m.warnings) console.warn(`${m.name}: WARNING (tolerated, <= ${m.floatTol} sub-cells): ${m.warnings.join("; ")}`);
    const entry = { name: m.name, label: m.label, class: m.cls || m.cat, bounds: { min: vr(mn), max: vr(mx) }, parts,
                    sockets: (m.sockets || []).map(s => {
                      const pi = s.part ? m.parts.findIndex(q => q.name === s.part) : 0;
                      const pos = isInf ? s.pos.map(v => v * lib.V_M) : s.pos;
                      return { name: s.name, part: pi, pos: vr(pos), dir: s.dir };
                    }), triangles: tri };
    if (!isInf) { entry.footprint = vr([mx[0] - mn[0], mx[2] - mn[2]]); entry.height = r6(mx[1] - mn[1]); entry.anchor = anchor; }
    if (isInf) {
      const w = m.weapon;
      entry.weapon = { kind: w.kind, grip: [0, 0, 0], support: vr(w.support.map(v => v * lib.V_M)), muzzle: vr(w.muzzle.map(v => v * lib.V_M)),
                       sling: vr(w.sling.map(v => v * lib.V_M)), length: r6((Math.max(...[...m.parts.find(p => p.name === "weapon").set.map.values()].map(c => c.z)) -
                       Math.min(...[...m.parts.find(p => p.name === "weapon").set.map.values()].map(c => c.z)) + 0.5) * lib.V_M),
                       handOffsetFromElbow: vr([0, -3.5 * lib.V_M, 0]) };
      const pose = P => ({ rot: Object.fromEntries(Object.entries(P.rot).map(([k, v]) => [k, vr(v)])), weaponMount: vr(P.weaponMount), supportError: P.supportError === null ? null : r6(P.supportError) });
      entry.poses = { rest: pose(m.poses.rest), carry: pose(m.poses.carry) };
      entry.look = m.look;
    }
    if (m.extra) Object.assign(entry, m.extra);
    outModels.push(entry);
    stats.push(`${m.name.padEnd(28)} ${String(m.parts.length).padStart(2)} parts ${String(tri).padStart(6)} tris (culled ${culledTri})`);
  }
  if (allProblems.length) { console.error(allProblems.join("\n")); throw new Error(`${file}: ${allProblems.length} model(s) failed the rest-pose checks`); }
  // palette: only real entries (the Lab registers its reference-zombie colours outside the library); the v1 files
  // carry the v1 palette (PAL_V1_COUNT entries), the specialists file the full library palette
  const head = new Uint32Array(8); head[0] = 0x4D5A5454; head[1] = FORMAT_VERSION; head[2] = palette.length; head[3] = verts.length / 2;
  const pal = new Uint32Array(palette.length * 2);
  palette.forEach((p, i) => {
    const n = parseInt(p.rgb.slice(1), 16);
    pal[i * 2] = (((n >> 16) & 255) | (((n >> 8) & 255) << 8) | ((n & 255) << 16) | (255 << 24)) >>> 0;
    pal[i * 2 + 1] = (p.flags | (Math.round(p.noise * 255) << 8)) >>> 0;
  });
  const vb = Uint32Array.from(verts);
  const outDir = path.join(ROOT, "assets/military");
  fs.mkdirSync(outDir, { recursive: true });
  const buf = Buffer.concat([head, pal, vb].map(x => Buffer.from(x.buffer, x.byteOffset, x.byteLength)));
  fs.writeFileSync(path.join(outDir, file + ".ttzm"), buf);
  const manifest = { format: "TTZM", version: FORMAT_VERSION, source: path.relative(ROOT, SRC), labVersion: lib.MIL_VERSION,
    note: "positions in metres, model space, rest pose; Y up, front +Z, left +X. See docs/MILITARY_ASSETS.md",
    palette: palette.map(p => ({ name: p.name, rgb: p.rgb, flags: p.flags, noise: p.noise })), vertexCount: verts.length / 2, models: outModels };
  if (extraManifest) Object.assign(manifest, extraManifest);
  fs.writeFileSync(path.join(outDir, file + ".json"), JSON.stringify(manifest, null, 1) + "\n");
  console.log(`\n${file}: ${outModels.length} models, ${verts.length / 6} triangles, ${buf.length} bytes`);
  for (const s of stats) console.log("  " + s);
}

const PAL_V1 = lib.PALETTE.slice(0, lib.PAL_V1_COUNT);
if (!GIANTS_ONLY) {
bake(infantry, "infantry", true, PAL_V1);
bake(props, "props", false, PAL_V1);
bakeAnims(infantry);
const SPEC = lib.buildSpecialists();
bake([...SPEC.soldiers, ...SPEC.tools, ...SPEC.props], "specialists", "auto", lib.PALETTE.slice(0, lib.PAL_SPEC_COUNT));
// Phase 7b structures (towers, generator, floodlight, fuel; PENDING REVIEW): own file, full palette (specialists + structures)
bake(lib.buildStructures(), "structures", false, lib.PALETTE);
bakeSpecialistAnims(SPEC);
// Vehicles (Vehicle Lab Humvee, APPROVED 2026-11-28): evaluated AFTER every file above is written, because
// humvee_model.js appends its colours to the shared PALETTE (structures carry the full palette at bake time)
bakeVehicles();
// R20 abilities (bomber + bombs, tools/r20_lab/bomber_model.js, APPROVED 2026-11-29): evaluated after the vehicles (it
// appends its colours to the shared PALETTE too); own file assets/military/abilities.{ttzm,json}
bakeAbilities();
}
// [GIANT ASSETS] Giants (Giant Lab v2, APPROVED 2026-11-29, docs/GIANTS_APPROVED.md): evaluated LAST (giant_model.js appends
// its colours to the shared PALETTE); own files with their own compact palette: giants.ttzm / giants.json / giants_anims.bin
bakeGiants();

// ------------------------------------------------------------------ animations (docs/MILITARY_ANIMS.md)
function bakeAnims(infantry) {
  const A = lib.buildAnims(infantry);
  const floats = [];
  const f6 = x => Math.round(x * 1e6) / 1e6;
  const clips = A.clips.map(c => {
    const tracks = [];
    const push = (type, stride, frames) => { if (!frames) return; tracks.push({ type, offset: floats.length, stride, frames: frames.length }); for (const fr of frames) { if (fr.length !== stride) throw new Error(`${c.name}: ${type} stride`); for (const v of fr) { if (!Number.isFinite(v)) throw new Error(`${c.name}: non-finite value`); floats.push(v); } } };
    push("body", lib.BODY_STRIDE, c.gen ? c.body : null);
    push("canopy", lib.CANOPY_STRIDE, c.canopy);
    push("crate", lib.CRATE_STRIDE, c.crate);
    push("weapon", lib.WEAPON_STRIDE, c.weapon);
    if (c.weapon) checkDeath(c);
    const out = { name: c.name, class: c.cls, action: c.action, duration: c.duration, frames: c.frames, loop: !!c.loop, rootMotion: !!c.rootMotion };
    for (const k of ["speed", "stride", "descentSpeed", "rate", "stairs", "phase0"]) if (c[k] !== undefined) out[k] = c[k];
    if (c.delta) out.delta = c.delta;
    out.events = (c.events || []).map(e => Object.assign({}, e, { t: f6(e.t) })).sort((a, b) => a.t - b.t);
    out.tracks = tracks;
    out.check = c.stats;
    return out;
  });
  const head = new Uint32Array(8); head[0] = 0x415A5454; head[1] = lib.ANIM_VERSION; head[2] = floats.length; head[3] = clips.length; head[4] = lib.ANIM_HZ;
  const buf = Buffer.concat([Buffer.from(head.buffer), Buffer.from(Float32Array.from(floats).buffer)]);
  fs.writeFileSync(path.join(ROOT, "assets/military/anims.bin"), buf);
  const vrr = v => v.map(r6);
  const manifest = { format: "TTZA", version: lib.ANIM_VERSION, source: path.relative(ROOT, SRC), doc: "docs/MILITARY_ANIMS.md", sampleRate: lib.ANIM_HZ,
    strides: { body: lib.BODY_STRIDE, canopy: lib.CANOPY_STRIDE, crate: lib.CRATE_STRIDE, weapon: lib.WEAPON_STRIDE }, dataOffsetBytes: 32, floatCount: floats.length,
    slots: lib.SLOTS, handItems: lib.HAND_ITEM, classes: lib.ANIM_CLASSES,
    classModels: { rifleman: infantry.filter(m => m.cls === "rifleman").map(m => m.name), mg: infantry.filter(m => m.cls === "mg").map(m => m.name), sniper: infantry.filter(m => m.cls === "sniper").map(m => m.name), crate: ["crate_ammo_drop", "para_cargo"] },
    slungMount: Object.fromEntries(Object.entries(A.slung).map(([k, p]) => [k, { part: "torso", gripFromTorsoPivot: vrr(p.gripT.map(v => v * lib.V_M)), rot: vrr(matEulerJS(p.W)) }])),
    weaponPoints: Object.fromEntries(Object.entries(A.rigs).map(([k, r]) => [k, Object.fromEntries(Object.entries(r).filter(([n, v]) => Array.isArray(v)).map(([n, v]) => [n, vrr(v.map(x => x * lib.V_M))]))])),
    transitions: A.transitions, fx: A.fx, clips };
  fs.writeFileSync(path.join(ROOT, "assets/military/anims.json"), JSON.stringify(manifest, null, 1) + "\n");
  console.log(`\nanims: ${clips.length} clips, ${floats.length} floats, ${buf.length} bytes`);
  for (const c of clips) console.log(`  ${c.name.padEnd(28)} ${c.duration.toFixed(2).padStart(5)} s ${c.loop ? "loop" : "once"} ${String(c.frames).padStart(4)} fr  sup ${c.check.supportError} m  minY ${c.check.minY}${c.check.weaponGap !== undefined ? `  weapon gap ${c.check.weaponGap} m, weapon minY ${c.check.weaponMinY}, rest body minY ${c.check.restMinY}` : ""}`);
}
// Death clips with a dropped weapon (docs/MILITARY_ANIMS.md 2.5), checked on the exported frames:
//   - the body never below the ground at rest (full voxel set of the last frame, tolerance 1 cm)
//   - after weapon_drop no weapon voxel below the ground on any frame
//   - at rest the weapon lies flat (side down) BESIDE the body: >= 2 cm from every body voxel in the ground plane (so
//     never under the raised back / a limb, never through the body)
function checkDeath(c, models) {
  const model = (models || infantry).find(m => m.cls === c.cls), V = lib.V_M, n = c.body.length;
  const ev = (c.events || []).find(e => e.type === "weapon_drop");
  if (!ev) throw new Error(`${c.name}: weapon track without a weapon_drop event`);
  const WC = c.dropTool ? lib.toolCells(c.dropTool) : lib.weaponCells(model), bad = [];
  const pose = fr => { const rot = {}; lib.SLOTS.forEach((s, i) => rot[s] = [fr[i * 3], fr[i * 3 + 1], fr[i * 3 + 2]]); return { rot, rootPos: [fr[30] / V, fr[31] / V, fr[32] / V], rootRot: [fr[33], fr[34], fr[35]] }; };
  const wPlace = w => ({ pos: [w[0] / V, w[1] / V, w[2] / V], R: lib.eulerMat([w[3], w[4], w[5]]) });
  const cellsAt = P => WC.cells.map(q => lib.vadd(P.pos, lib.mvec(P.R, q)));
  let weaponMinY = Infinity;
  for (let f = Math.round(ev.t * lib.ANIM_HZ); f < n; f++) {
    if (!(c.body[f][43] & lib.FLAG_DROPPED)) bad.push(`frame ${f}: dropped flag missing`);
    const P = wPlace(c.weapon[f]), ext = WC.h * (Math.abs(P.R[3]) + Math.abs(P.R[4]) + Math.abs(P.R[5]));
    for (const q of cellsAt(P)) weaponMinY = Math.min(weaponMinY, (q[1] - ext) * V);
  }
  if (weaponMinY < -0.002) bad.push(`weapon below ground after the drop (${weaponMinY.toFixed(3)} m)`);
  const L = pose(c.body[n - 1]);
  const bodyMin = lib.posedMinY(model, L.rot, L.rootRot, L.rootPos, null, "dropped", true) * V;
  if (bodyMin < -0.01) bad.push(`body below ground at rest (${bodyMin.toFixed(3)} m)`);
  const body = lib.posedBodyCells(model, L.rot, L.rootRot, L.rootPos), P = wPlace(c.weapon[n - 1]);
  let gap = Infinity;
  for (const q of cellsAt(P)) for (const b of body) gap = Math.min(gap, (Math.hypot(q[0] - b.p[0], q[2] - b.p[2]) - WC.h * 1.2 - b.h * 1.2) * V);   // ground plane
  if (gap < 0.02) bad.push(`weapon at rest under / touching the body (ground-plane gap ${gap.toFixed(3)} m)`);
  if (c.dropUpright ? Math.abs(P.R[4] - 1) > 0.05 : Math.abs(Math.abs(P.R[3]) - 1) > 0.05) bad.push(`weapon at rest not flat (side axis y ${P.R[3].toFixed(2)})`);
  if (bad.length) throw new Error(`${c.name}: ${bad.join("; ")}`);
  c.stats.weaponMinY = +weaponMinY.toFixed(3); c.stats.weaponGap = +gap.toFixed(3); c.stats.restMinY = +bodyMin.toFixed(3);
}
// ------------------------------------------------------------------ specialist clips (docs/MILITARY_ANIMS.md §7)
function bakeSpecialistAnims(SPEC) {
  const soldiers = SPEC.soldiers;
  const A = lib.buildSpecialistAnims(soldiers);
  const floats = [];
  const f6 = x => Math.round(x * 1e6) / 1e6;
  const clips = A.clips.map(c => {
    const tracks = [];
    const push = (type, stride, frames) => { if (!frames) return; tracks.push({ type, offset: floats.length, stride, frames: frames.length }); for (const fr of frames) { if (fr.length !== stride) throw new Error(`${c.name}: ${type} stride`); for (const v of fr) { if (!Number.isFinite(v)) throw new Error(`${c.name}: non-finite value`); floats.push(v); } } };
    push("body", lib.BODY_STRIDE, c.body);
    push("canopy", lib.CANOPY_STRIDE, c.canopy);
    push("weapon", lib.WEAPON_STRIDE, c.weapon);
    if (c.weapon) checkDeath(c, soldiers);
    checkTools(c);
    if (c.avoid) checkLimbs(c, soldiers);
    const out = { name: c.name, class: c.cls, action: c.action, duration: c.duration, frames: c.frames, loop: !!c.loop, rootMotion: !!c.rootMotion };
    for (const k of ["speed", "stride", "descentSpeed", "rate", "stairs", "phase0", "stream", "work", "carry", "dropTool", "toolGround", "avoid"]) if (c[k] !== undefined) out[k] = c[k];
    if (c.delta) out.delta = c.delta;
    out.events = (c.events || []).map(e => Object.assign({}, e, { t: f6(e.t) })).sort((a, b) => a.t - b.t);
    out.tracks = tracks;
    out.check = c.stats;
    return out;
  });
  const head = new Uint32Array(8); head[0] = 0x415A5454; head[1] = lib.ANIM_VERSION; head[2] = floats.length; head[3] = clips.length; head[4] = lib.ANIM_HZ;
  const buf = Buffer.concat([Buffer.from(head.buffer), Buffer.from(Float32Array.from(floats).buffer)]);
  fs.writeFileSync(path.join(ROOT, "assets/military/specialist_anims.bin"), buf);
  const vrr = v => v.map(r6);
  const place = p => ({ part: "torso", gripFromTorsoPivot: vrr(p.gripT.map(v => v * lib.V_M)), rot: vrr(matEulerJS(p.W)) });
  const manifest = { format: "TTZA", version: lib.ANIM_VERSION, source: path.relative(ROOT, SRC), doc: "docs/MILITARY_ANIMS.md (section 7: specialists)", models: "assets/military/specialists.json", sampleRate: lib.ANIM_HZ,
    strides: { body: lib.BODY_STRIDE, canopy: lib.CANOPY_STRIDE, weapon: lib.WEAPON_STRIDE }, dataOffsetBytes: 32, floatCount: floats.length,
    slots: lib.SLOTS, handItems: lib.HAND_ITEM, flags: { stowed: lib.FLAG_STOWED, toolShift: lib.TOOL_SHIFT, toolMask: 15 }, tools: Object.fromEntries(Object.entries(lib.TOOL_ID).map(([k, v]) => [v, "tool_" + k])),
    classes: lib.SPEC_CLASSES, classModels: Object.fromEntries(lib.SPEC_CLASSES.map(k => [k, soldiers.filter(m => m.cls === k).map(m => m.name)])),
    slungMount: Object.fromEntries(Object.entries(A.slung).map(([k, p]) => [k, place(p)])),
    stowMount: Object.fromEntries(Object.entries(A.stow).map(([k, p]) => [k, place(p)])),
    weaponPoints: Object.fromEntries(Object.entries(A.rigs).map(([k, r]) => [k, Object.fromEntries(Object.entries(r).filter(([n, v]) => Array.isArray(v)).map(([n, v]) => [n, vrr(v.map(x => x * lib.V_M))]))])),
    transitions: A.transitions, fx: A.fx, clips };
  fs.writeFileSync(path.join(ROOT, "assets/military/specialist_anims.json"), JSON.stringify(manifest, null, 1) + "\n");
  console.log(`\nspecialist anims: ${clips.length} clips, ${floats.length} floats, ${buf.length} bytes`);
  for (const c of clips) console.log(`  ${c.name.padEnd(30)} ${c.duration.toFixed(2).padStart(5)} s ${c.loop ? "loop" : "once"} ${String(c.frames).padStart(4)} fr  sup ${c.check.supportError} m  minY ${c.check.minY}  slide ${c.check.footSlide}${c.check.toolMinY !== undefined ? `  toolMinY ${c.check.toolMinY}` : ""}${c.check.limbPen !== undefined ? `  limb ${c.check.limbPen} m` : ""}${c.check.weaponGap !== undefined ? `  drop gap ${c.check.weaponGap} m, drop minY ${c.check.weaponMinY}, rest body minY ${c.check.restMinY}` : ""}`);
}
// work / carry clips (field avoid): hands, forearms and the held tool never penetrate the head, helmet, torso or torso
// gear, on every frame. Voxel-pair inscribed-sphere test (limbIntrusion in the Lab library); tolerance: faces touching
// (1 cm) for head / helmet / torso, 3 cm grazing for soft torso gear (pouches, pack; Stage A clips graze up to 3.7 cm).
function checkLimbs(c, soldiers) {
  const byId = Object.fromEntries(Object.entries(lib.TOOL_ID).map(([k, v]) => [v, k])), V = lib.V_M;
  let raw = 0;
  for (const m of soldiers.filter(x => x.cls === c.cls)) c.body.forEach((fr, f) => {
    const id = (fr[43] >> lib.TOOL_SHIFT) & 15, r = lib.limbIntrusion(m, fr, id ? byId[id] : null);
    raw = Math.max(raw, r.raw);
    if (r.pen > 1e-3) throw new Error(`${c.name} (${m.name}) frame ${f}: ${r.at} interpenetration ${(r.pen * V).toFixed(3)} m beyond tolerance`);
  });
  c.stats.limbPen = +(raw * V).toFixed(3);
}
// tool clips: the tool id in the flags must be a known tool, the weapon must be stowed while a tool is held, and the held
// tool's lowest voxel is reported (toolMinY; only the shovel / sledgehammer touch the ground: digging / striking, >= -5 cm)
function checkTools(c) {
  const V = lib.V_M, ids = new Set(Object.values(lib.TOOL_ID)), byId = Object.fromEntries(Object.entries(lib.TOOL_ID).map(([k, v]) => [v, k]));
  let toolMin = Infinity, any = false;
  for (let f = 0; f < c.body.length; f++) {
    const fr = c.body[f], id = (fr[43] >> lib.TOOL_SHIFT) & 15;
    if (!id) continue; any = true;
    if (!ids.has(id)) throw new Error(`${c.name}: unknown tool id ${id}`);
    if (!(fr[43] & lib.FLAG_STOWED)) throw new Error(`${c.name}: tool held but the weapon is not stowed (frame ${f})`);
    if (fr[43] & lib.FLAG_DROPPED) continue;
    const rot = {}; lib.SLOTS.forEach((s, i) => rot[s] = [fr[i * 3], fr[i * 3 + 1], fr[i * 3 + 2]]);
    const F = lib.fk(rot), R0 = lib.eulerMat([fr[33], fr[34], fr[35]]), rp = [fr[30] / V, fr[31] / V, fr[32] / V];
    const hand = lib.vadd(F.forearmR.pos, lib.mvec(F.forearmR.R, [0, -3.5, 0])), Wt = lib.mmul(R0, lib.mmul(F.forearmR.R, lib.eulerMat([fr[36], fr[37], fr[38]])));
    const o = lib.vadd(rp, lib.mvec(R0, hand)), TC = lib.toolCells(byId[id]);
    for (const q of TC.cells) { const y = (o[1] + lib.mvec(Wt, q)[1] - TC.h) * V; if (y < toolMin) toolMin = y; }
  }
  if (any && toolMin !== Infinity) {
    c.stats.toolMinY = +toolMin.toFixed(3);
    if (toolMin < -(c.toolGround || 0.05)) throw new Error(`${c.name}: held tool ${toolMin.toFixed(3)} m below the ground`);
  }
}
// ------------------------------------------------------------------ vehicles (tools/vehicle_lab/humvee_model.js)
// The Vehicle Lab stores each part's set RELATIVE TO ITS PIVOT (cells) and the pivot in METRES; the library props (and
// bake()) use model-space cells with the pivot in cells. Convert: pivotC = pivot / unitM, cells shifted by +pivotC.
function bakeVehicles() {
  const VEH_SRC = path.join(ROOT, "tools/vehicle_lab/humvee_model.js");
  vm.runInContext(fs.readFileSync(VEH_SRC, "utf8"), sandbox, { filename: "humvee_model.js" });
  const V = vm.runInContext("({ buildHumvee, buildHumveeChutes, propSet, PAL_VEH_COUNT })", sandbox);
  const toModelSpace = p => {
    const pc = p.pivot.map(v => { const c = v / p.unitM, r = Math.round(c); if (Math.abs(c - r) > 1e-6) throw new Error(`vehicle part ${p.name}: pivot off the cell lattice`); return r; });
    const g = V.propSet(p.set.size);
    for (const c of p.set.map.values()) g.set(c.x + pc[0], c.y + pc[1], c.z + pc[2], c.m);
    return Object.assign({}, p, { set: g, pivot: pc });
  };
  const VARIANTS = ["humvee_clean", "humvee_damaged", "humvee_wreck"];
  const builds = [0, 1, 2].map(d => V.buildHumvee({ damage: d }));
  const models = builds.map((h, d) => ({ name: VARIANTS[d], label: h.label, cat: "vehicle", kind: "prop", anchor: "ground",
    parts: h.parts.map(toModelSpace), sockets: [], extra: { vehicle: "humvee", damage: d },
    floatTol: d === 2 ? 8 : 0 }));   // wreck: a few loose glass / debris voxels (<= 8 sub-cells each) are tolerated and reported
  const chutes = V.buildHumveeChutes();
  const CHUTES = chutes.map((c, i) => "humvee_chute" + i);
  chutes.forEach((c, i) => models.push({ name: CHUTES[i], label: `Humvee airdrop canopy ${i}`, cat: "drop", kind: "prop", anchor: "harness",
    parts: c.parts, sockets: [{ name: "load", pos: [0, 0, 0], dir: [0, -1, 0] }], extra: { rig: c.rig, rigPoint: vr(c.rigPoint), tilt: vr(c.tilt) } }));
  const h = builds[0], m3 = v => vr(v);
  const vehicles = { humvee: {
    label: h.label, unitM: h.unitM, dims: Object.fromEntries(Object.entries(h.dims).map(([k, v]) => [k, r6(v)])),
    seats: h.seats.map(s => ({ name: s.name, pos: m3(s.pos), yaw: s.yaw, door: s.door, pose: s.pose, ...(s.note ? { note: s.note } : {}) })),
    doors: h.doors.map(d => ({ part: d.part, side: d.side, openAngle: r6(d.openAngle), entry: m3(d.entry), seat: d.seat, hinge: m3(d.hinge) })),
    wheels: h.wheels.map(w => ({ part: w.part, pos: m3(w.pos), radius: r6(w.radius), steer: !!w.steer })),
    capacity: h.capacity !== undefined ? h.capacity : h.seats.length, hatch: h.hatch || null,
    turretRing: h.turretRing ? Object.assign({}, h.turretRing, { radius: r6(h.turretRing.radius) }) : null, lights: h.lights,
    chuteRig: h.chuteRig.map(m3), variants: VARIANTS, chutes: CHUTES, chuteTilt: chutes.map(c => vr(c.tilt)),
    variantInfo: Object.fromEntries(builds.map((b, d) => [VARIANTS[d], { damage: d,
      doors: b.doors.map(x => ({ part: x.part, openAngle: r6(x.openAngle), entry: m3(x.entry), jammed: !!x.jammed, missing: !!x.missing })),
      wheelsFlat: b.wheels.some(w => w.flat), wheelPos: b.wheels.map(w => m3(w.pos)), lights: b.lights }])),
  } };
  // ---- R20 gun Humvee (tools/r20_lab/gun_humvee_model.js, APPROVED 2026-11-29, docs/R20_APPROVED.md 1): the approved
  // Humvee (buildHumvee, untouched) minus the roof hatch, plus `turret` (parent body, pivot = ring centre, rotate Y) and
  // `gun` (parent turret, pivot = trunnion, rotate X = elevation, negative = up). Evaluated in the same sandbox after the
  // vehicle library (the order tools/r20_lab/build_page.mjs uses); its props are APPENDED after the plain Humvee + chutes
  // so the plain Humvee's vertices and manifest entries stay byte-identical. No new palette colours.
  const GUN_SRC = path.join(ROOT, "tools/r20_lab/gun_humvee_model.js");
  vm.runInContext(fs.readFileSync(GUN_SRC, "utf8"), sandbox, { filename: "gun_humvee_model.js" });
  const buildGunHumvee = vm.runInContext("buildGunHumvee", sandbox);
  const palBefore = lib.PALETTE.length;
  const GVARIANTS = ["humvee_gun_clean", "humvee_gun_damaged", "humvee_gun_wreck"];
  const gbuilds = [0, 1, 2].map(d => buildGunHumvee({ damage: d }));
  if (lib.PALETTE.length !== palBefore) throw new Error("gun_humvee_model.js added palette entries (the vehicles palette must not change)");
  gbuilds.forEach((gb, d) => models.push({ name: GVARIANTS[d], label: gb.label, cat: "vehicle", kind: "prop", anchor: "ground",
    parts: gb.parts.map(toModelSpace), sockets: [], extra: { vehicle: "humvee_gun", damage: d }, floatTol: d === 2 ? 8 : 0,
    // wreck: the MG top cover (gun frame y 2, z 3) sits one cell into the shield plate above the gun slot (turret y 11,
    // z 10); the clean / damaged plate hides it, the wreck removes the neighbouring plate cell -> 1 coplanar sub-face
    // (gun at rest elevation only). Tolerated and reported; the approved model is not edited here.
    coplanarTol: d === 2 ? 1 : 0 }));
  const g = gbuilds[0], T = g.turret;
  vehicles.humvee_gun = {
    label: g.label, unitM: g.unitM, dims: Object.fromEntries(Object.entries(g.dims).map(([k, v]) => [k, r6(v)])),
    seats: g.seats.map(s => ({ name: s.name, pos: m3(s.pos), yaw: s.yaw, door: s.door, pose: s.pose, ...(s.note ? { note: s.note } : {}) })),
    doors: g.doors.map(d => ({ part: d.part, side: d.side, openAngle: r6(d.openAngle), entry: m3(d.entry), seat: d.seat, hinge: m3(d.hinge) })),
    wheels: g.wheels.map(w => ({ part: w.part, pos: m3(w.pos), radius: r6(w.radius), steer: !!w.steer })),
    capacity: g.capacity, crew: g.crew, hatch: null, turretRing: null, lights: g.lights,
    chuteRig: g.chuteRig.map(m3), variants: GVARIANTS, chutes: CHUTES, chuteTilt: chutes.map(c => vr(c.tilt)),
    variantInfo: Object.fromEntries(gbuilds.map((b, d) => [GVARIANTS[d], { damage: d,
      doors: b.doors.map(x => ({ part: x.part, openAngle: r6(x.openAngle), entry: m3(x.entry), jammed: !!x.jammed, missing: !!x.missing })),
      wheelsFlat: b.wheels.some(w => w.flat), wheelPos: b.wheels.map(w => m3(w.pos)), lights: b.lights }])),
    // frames (m): ringCentre = turret pivot (model space, body rest pose); trunnion = gun pivot in the turret frame
    // (relative to ringCentre); muzzle in the gun frame (relative to the trunnion, +Z = bore); gunnerFeet in the turret frame
    turret: { part: T.part, gun: T.gun, traverse: vr(T.traverse), elevation: vr(T.elevation), elevationAxis: [1, 0, 0], upIsNegative: true, rpm: T.rpm,
      ringCentre: m3(T.ringCentre), trunnion: m3(T.trunnion), muzzle: m3(T.muzzle), gunnerFeet: m3(T.gunnerFeet) },
  };
  bake(models, "vehicles", false, lib.PALETTE, { vehicleSource: path.relative(ROOT, VEH_SRC), vehicleColoursFrom: V.PAL_VEH_COUNT,
    gunVehicleSource: path.relative(ROOT, GUN_SRC), vehicles });
}
// ------------------------------------------------------------------ [GIANT ASSETS] giants (tools/giant_lab/, docs/GIANTS_APPROVED.md)
// giant_model.js (buildGiant: 9.4 cm voxels, parts relative to their pivot, one part per uranium sac) and the clip pose
// functions of giant_scene.js (GIANT_CLIPS, procedural with leg / arm IK) are evaluated here, renderer-free:
//   giants.ttzm + giants.json : per tier a healthy prop "giant_tN" (body parts + sac parts) and a damaged prop
//                               "giant_tN_damaged" (body parts only: raw patches, scorch, missing chunks grown on the healthy
//                               voxels, deterministic); own compact palette (the giant colours); "giants" block: rig, parts
//                               (parent, pivot, sac index), drips, clips (length, loop, footfalls, impacts)
//   giants_anims.bin          : TTZA header + float frames: per frame root (quat xyzw, pos) + per body part LOCAL (quat, pos
//                               relative to the parent pivot; pelvis: relative to the model root), 30 Hz, linear
// Hidden interior faces (the voxel shells are hollow) are not meshed. Checks: greedy == culled (lossless), 10-bit range,
// per clip the lowest posed voxel (feet on the ground) is reported.
function bakeGiants() {
  const GM_SRC = path.join(ROOT, "tools/giant_lab/giant_model.js"), GS_SRC = path.join(ROOT, "tools/giant_lab/giant_scene.js");
  vm.runInContext(fs.readFileSync(GM_SRC, "utf8"), sandbox, { filename: "giant_model.js" });
  const GL = vm.runInContext("({ GIANT_TIERS, buildGiant })", sandbox);
  const sceneSrc = fs.readFileSync(GS_SRC, "utf8");
  const s0 = sceneSrc.indexOf("function legIK("), s1 = sceneSrc.indexOf("function applyGiant(");
  if (s0 < 0 || s1 < 0 || s1 < s0) throw new Error("giant_scene.js layout not recognised (legIK .. applyGiant)");
  const SC = vm.runInContext(`(function () { const PI = Math.PI, gSm = x => smooth(x), gL = lerp;\n${sceneSrc.slice(s0, s1)}\nreturn { GIANT_CLIPS, g_mix }; })()`,
    sandbox, { filename: "giant_scene.js" });
  const makeSetG = () => vm.runInContext("makeSet(1)", sandbox);
  const V = lib.V_M, HZ = 30, tg = Date.now();
  // ---- small math (quaternions x, y, z, w; Euler XYZ like three.js: R = Rx Ry Rz)
  const qmul = (a, b) => [a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                          a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]];
  const qax = (i, ang) => { const q = [0, 0, 0, Math.cos(ang / 2)]; q[i] = Math.sin(ang / 2); return q; };
  const qeul = e => qmul(qmul(qax(0, e[0]), qax(1, e[1])), qax(2, e[2]));
  const qrot = (q, v) => { const u = [q[0], q[1], q[2]], w = q[3];
    const t = [2 * (u[1] * v[2] - u[2] * v[1]), 2 * (u[2] * v[0] - u[0] * v[2]), 2 * (u[0] * v[1] - u[1] * v[0])];
    return [v[0] + w * t[0] + (u[1] * t[2] - u[2] * t[1]), v[1] + w * t[1] + (u[2] * t[0] - u[0] * t[2]), v[2] + w * t[2] + (u[0] * t[1] - u[1] * t[0])]; };
  const add = (a, b) => [a[0] + b[0], a[1] + b[1], a[2] + b[2]];
  const hashS = s => { let h = 2166136261; for (let i = 0; i < s.length; i++) { h ^= s.charCodeAt(i); h = Math.imul(h, 16777619); } return h >>> 0; };
  const hash3 = (a, b, c) => { let h = Math.imul(a | 0, 374761393) ^ Math.imul(b | 0, 668265263) ^ Math.imul(c | 0, 1274126177); h = Math.imul(h ^ (h >>> 13), 1103515245); return ((h ^ (h >>> 16)) >>> 0) / 4294967296; };
  const N6 = [[1, 0, 0], [-1, 0, 0], [0, 1, 0], [0, -1, 0], [0, 0, 1], [0, 0, -1]];
  // ---- voxel grid of a part (cells at integer + 0.5, relative to the pivot): filled, exterior (6-connected flood fill)
  function grid(set) {
    const mn = [1e9, 1e9, 1e9], mx = [-1e9, -1e9, -1e9];
    for (const c of set.map.values()) { const i = [c.x - 0.5, c.y - 0.5, c.z - 0.5]; for (let k = 0; k < 3; k++) { mn[k] = Math.min(mn[k], i[k]); mx[k] = Math.max(mx[k], i[k]); } }
    for (let k = 0; k < 3; k++) { mn[k] = Math.round(mn[k]) - 2; mx[k] = Math.round(mx[k]) + 2; }
    const D = [mx[0] - mn[0] + 1, mx[1] - mn[1] + 1, mx[2] - mn[2] + 1], N = D[0] * D[1] * D[2];
    const ix = (i, j, k) => { i = Math.round(i); j = Math.round(j); k = Math.round(k);
      return (i < mn[0] || j < mn[1] || k < mn[2] || i > mx[0] || j > mx[1] || k > mx[2]) ? -1 : ((j - mn[1]) * D[2] + (k - mn[2])) * D[0] + (i - mn[0]); };
    const filled = new Uint8Array(N), ext = new Uint8Array(N);
    for (const c of set.map.values()) filled[ix(c.x - 0.5, c.y - 0.5, c.z - 0.5)] = 1;
    const q = new Int32Array(N); let h = 0, t = 0; q[t++] = 0; ext[0] = 1;
    while (h < t) {
      const n = q[h++], i = n % D[0], r = (n - i) / D[0], k = r % D[2], j = (r - k) / D[2];
      for (const [di, dj, dk] of N6) {
        const a = i + di, b = j + dj, c = k + dk; if (a < 0 || b < 0 || c < 0 || a >= D[0] || b >= D[1] || c >= D[2]) continue;
        const m = (b * D[2] + c) * D[0] + a; if (!ext[m] && !filled[m]) { ext[m] = 1; q[t++] = m; }
      }
    }
    return { isExt: (i, j, k) => { const n = ix(i, j, k); return n < 0 || ext[n] === 1; } };
  }
  // ---- damaged variant (deterministic): wounds on the surface cells: 0 missing chunk (outer layer gone, raw floor),
  // 1 raw patch, 2 scorch; ~18 % of the surface. Eyes / core / sac membranes / mouth stay as they are.
  const KEEP = new Set(["gEye", "gCore", "gSacGlow", "gSacHot", "gMouth", "gTeeth"]);
  function damageSet(set, G, seed, Q) {
    const cells = new Map();
    for (const c of set.map.values()) { const i = Math.round(c.x - 0.5), j = Math.round(c.y - 0.5), k = Math.round(c.z - 0.5); cells.set(i + "," + j + "," + k, { i, j, k, m: c.m }); }
    const onSurf = c => N6.some(([a, b, d]) => G.isExt(c.i + a, c.j + b, c.k + d));
    const surf = [...cells.values()].filter(onSurf);
    const rBase = 1.5 + Q, area = Math.PI * Math.pow(rBase * 1.5, 2);
    const n = surf.length < 40 ? 0 : Math.max(1, Math.round(0.18 * surf.length / area));
    const removed = new Set();
    for (let w = 0; w < n; w++) {
      const c0 = surf[Math.floor(hash3(seed, w, 1) * surf.length)], kind = w % 3, r = rBase * (1 + hash3(seed, w, 2)), R = Math.ceil(r);
      for (let a = -R; a <= R; a++) for (let b = -R; b <= R; b++) for (let d = -R; d <= R; d++) {
        const key = (c0.i + a) + "," + (c0.j + b) + "," + (c0.k + d), c = cells.get(key);
        if (!c || KEEP.has(c.m) || removed.has(key)) continue;
        const dist = Math.hypot(a, b, d) + (hash3(seed + 7, c.i * 31 + c.k, c.j) - 0.5) * 0.9;   // ragged edge
        if (dist > r) continue;
        const s = onSurf(c), h = hash3(c.i, c.j, c.k + seed);
        if (kind === 0 && dist < 0.62 * r && s) { removed.add(key); continue; }
        if (!s) continue;
        if (kind === 0) c.m = dist > 0.85 * r ? "gInflamed" : h < 0.5 ? "gRaw" : "gRawDark";
        else if (kind === 1) c.m = dist > 0.8 * r ? (h < 0.6 ? "gInflamed" : "gRaw") : h < 0.6 ? "gRaw" : "gRawDark";
        else c.m = dist > 0.75 * r ? (h < 0.5 ? "gShade" : "gBurn") : h < 0.75 ? "gBurn" : "gMouth";
      }
    }
    const res = makeSetG();
    for (const [key, c] of cells) if (!removed.has(key)) res.set(c.i + 0.5, c.j + 0.5, c.k + 0.5, c.m);
    for (const key of removed) {   // the wound floor: the next layer turns raw; the hollow interior behind it is filled raw
      const c = cells.get(key);
      for (const [a, b, d] of N6) {
        const i = c.i + a, j = c.j + b, k = c.k + d, kk = i + "," + j + "," + k;
        if (removed.has(kk)) continue;
        if (cells.has(kk)) { if (!KEEP.has(cells.get(kk).m)) res.set(i + 0.5, j + 0.5, k + 0.5, hash3(i, j, k) < 0.55 ? "gRawDark" : "gRaw"); }
        else if (!G.isExt(i, j, k)) res.set(i + 0.5, j + 0.5, k + 0.5, "gRawDark");
      }
    }
    return { set: res, wounds: n, removed: removed.size };
  }
  // ---- meshing (local palette), hidden interior faces dropped
  const palIdx = new Map(), palette = [];
  const local = g => { if (!palIdx.has(g)) { palIdx.set(g, palette.length); palette.push(lib.PALETTE[g]); } return palIdx.get(g); };
  const verts = [];
  function meshPart(set, label) {
    const G = grid(set);
    const faces = lib.partFaces(set, []).filter(f => { const d = DIRS[f.di].n; return G.isExt(f.c.x - 0.5 + d[0], f.c.y - 0.5 + d[1], f.c.z - 0.5 + d[2]); })
      .map(f => Object.assign({}, f, { m: local(f.m) }));
    const culled = lib.quadsCulled(set, faces), greedy = lib.quadsGreedy(set, faces);
    verify(culled, greedy, set.size, label);
    const first = verts.length / 2;
    for (const q of greedy) emit(verts, q, [0, 0, 0], set.size);
    if (palette.length > 255) throw new Error("giants: palette over 255 entries");
    return { first, count: verts.length / 2 - first, tris: (verts.length / 2 - first) / 3 };
  }
  const floats = [], models = [], tiersOut = [], stats = [];
  const CLIPS = [["idle", "idle"], ["walk", "walk"], ["attack", "slam"], ["death", "death"]];
  const smooth01 = x => { x = Math.max(0, Math.min(1, x)); return x * x * (3 - 2 * x); };
  GL.GIANT_TIERS.forEach((T, ti) => {
    const tb = Date.now(), m = GL.buildGiant(T), tier = T.tier, Q = [1, 2, 3][ti];
    const P = m.parts, byName = Object.fromEntries(P.map((p, i) => [p.name, i]));
    const pivM = p => p.pivot.map(v => v * p.unitM);
    const body = P.filter(p => !p.sac), sacs = P.filter(p => p.sac);
    // ---- healthy prop + damaged prop
    const hp = [], dp = [];
    let tri = 0, dtri = 0, vox = 0, wounds = 0, holes = 0;
    for (const p of P) {
      const mp = meshPart(p.set, `giant_t${tier}/${p.name}`); tri += mp.tris; vox += p.set.map.size;
      hp.push({ name: p.name, parent: p.parent ? byName[p.parent] : -1, slot: null, pivot: vr(pivM(p)), unit: r6(p.set.size * p.unitM), first: mp.first, count: mp.count,
                rigid: true, voxels: p.set.map.size, ...(p.sac ? { sac: +p.name.slice(3) } : {}) });
    }
    for (const p of body) {
      const D = damageSet(p.set, grid(p.set), hashS(`giant${tier}/${p.name}`) % 100000, p.name === "head" && ti ? Q + 1 : Q);
      wounds += D.wounds; holes += D.removed;
      const mp = meshPart(D.set, `giant_t${tier}_damaged/${p.name}`); dtri += mp.tris;
      dp.push({ name: p.name, parent: p.parent ? body.findIndex(q => q.name === p.parent) : -1, slot: null, pivot: vr(pivM(p)), unit: r6(D.set.size * p.unitM),
                first: mp.first, count: mp.count, rigid: true, voxels: D.set.map.size });
    }
    models.push({ name: `giant_t${tier}`, label: `Giant ${T.name} (${T.h} m)`, class: "giant", parts: hp, sockets: [], triangles: tri, height: T.h, anchor: "ground" });
    models.push({ name: `giant_t${tier}_damaged`, label: `Giant ${T.name} (${T.h} m), damaged`, class: "giant", parts: dp, sockets: [], triangles: dtri, height: T.h, anchor: "ground" });
    // ---- forward kinematics of a pose { pel, rot, tilt } (the Lab's outer > tilt > root > part groups)
    const A = { rig: m.rig, T, m };
    const fk = Pz => {
      const tl = Pz.tilt || [0, 0, 0, 0], rq = qeul([tl[0], 0, tl[2] || 0]), piv = [tl[3] || 0, 0, tl[1]];
      const rt = add(piv, qrot(rq, [-piv[0], -piv[1], -piv[2]]));
      const W = {}, L = [];
      for (const p of body) {
        const q = qeul(Pz.rot[p.name] || [0, 0, 0]);
        let t;
        if (p.parent) { const a = pivM(p), b = pivM(P[byName[p.parent]]); t = [a[0] - b[0], a[1] - b[1], a[2] - b[2]]; } else t = Pz.pel.slice();
        L.push([q, t]);
        const par = p.parent ? W[p.parent] : [rq, rt];
        W[p.name] = [qmul(par[0], q), add(par[1], qrot(par[0], t))];
      }
      for (const p of sacs) { const h = W[p.parent], a = pivM(p), b = pivM(P[byName[p.parent]]); W[p.name] = [h[0], add(h[1], qrot(h[0], [a[0] - b[0], a[1] - b[1], a[2] - b[2]]))]; }
      return { root: [rq, rt], W, L };
    };
    const at3 = (F, part, at) => { const w = F.W[part]; return add(w[1], qrot(w[0], at)); };
    const cellsM = Object.fromEntries(P.map(p => [p.name, Float32Array.from([...p.set.map.values()].flatMap(c => [c.x * V, c.y * V, c.z * V]))]));
    const minY = (F, names) => {   // lowest posed voxel bottom (m)
      let y = 1e9;
      for (const n of names) {
        const w = F.W[n], c = cellsM[n], q = w[0];
        const r1 = [2 * (q[0] * q[1] + q[3] * q[2]), 1 - 2 * (q[0] * q[0] + q[2] * q[2]), 2 * (q[1] * q[2] - q[3] * q[0])];
        for (let i = 0; i < c.length; i += 3) { const v = w[1][1] + r1[0] * c[i] + r1[1] * c[i + 1] + r1[2] * c[i + 2]; if (v < y) y = v; }
      }
      return y - V / 2;
    };
    const allNames = P.map(p => p.name);
    const clipsOut = {};
    for (const [cname, src] of CLIPS) {
      const fn = SC.GIANT_CLIPS[src][ti];
      const loop = cname === "idle" || cname === "walk";
      const L = cname === "walk" ? T.cycle : cname === "idle" ? [2 * Math.PI / 0.9, 2 * Math.PI / 0.8, 2 * Math.PI / 0.6][ti]   // idle: the breathing period
              : cname === "attack" ? T.slam : T.slam * [1.7, 1.6, 1.8][ti];   // death durations of deathPose / death2 / death3
      const blendS = loop ? Math.min(1.0, 0.25 * L) : 0;   // loops: the last blendS seconds cross-fade into t = 0 (twitches, idle)
      const pose = t => {
        const Pz = fn(A, t);
        if (!loop || t < L - blendS) return Pz;
        return Object.assign(SC.g_mix(Pz, fn(A, t - L), smooth01((t - (L - blendS)) / blendS)), { tilt: Pz.tilt });
      };
      const N = Math.max(1, Math.round(L * HZ)), stride = 7 * (1 + body.length), offset = floats.length;
      let lo = 1e9, hiLow = -1e9;
      for (let f = 0; f <= N; f++) {
        const F = fk(pose(f * L / N));
        floats.push(...F.root[0], ...F.root[1]);
        for (const [q, tr] of F.L) floats.push(...q, ...tr);
        const y = minY(F, allNames); lo = Math.min(lo, y); hiLow = Math.max(hiLow, y);
      }
      // events (600 Hz on the raw pose functions; foot strikes = rising edges of the feet flags, like g_footFx)
      const dt = 1 / 600, footfalls = [], footParts = [], impacts = [];
      if (cname === "walk") {
        for (let s = 0; s < Math.round(L / dt); s++) {
          const t = s * dt, a = fn(A, t).feet || [], b = fn(A, t - dt < 0 ? t - dt + L : t - dt).feet || [];
          a.forEach((on, i) => {
            if (!on || b[i]) return;
            // the Behemoth's flags pair a hind foot and a hand: the striking limb is the one that just came down
            const side = i ? "R" : "L", cand = tier === 2 ? ["foot" + side, "forearm" + side] : ["foot" + side];
            const F = fk(fn(A, t)), F0 = fk(fn(A, t - 0.1 < 0 ? t - 0.1 + L : t - 0.1));
            let best = cand[0], by = -1e9; for (const c of cand) { const d = minY(F0, [c]) - minY(F, [c]); if (d > by) { by = d; best = c; } }
            footfalls.push(r6(t)); footParts.push(best);
          });
        }
      }
      const firstT = pred => { for (let s = 0; s * dt <= L + 1e-9; s++) if (pred(fn(A, s * dt))) return s * dt; throw new Error(`giant_t${tier} ${cname}: event never fires`); };
      const imp = (kind, t, at, r) => impacts.push(Object.assign({ t: r6(t), kind }, at ? { at: vr(at) } : {}, r ? { r: r6(r) } : {}));
      if (cname === "attack") {   // the slam / stomp impact: centre of the impact points on the ground, splash radius
        const t = firstT(Pz => Pz.impact), Pz = fn(A, t), F = fk(Pz);
        const pts = Pz.impactAt.map(s => at3(F, s.part, s.at)), c = pts.reduce(add, [0, 0, 0]).map(v => v / pts.length); c[1] = 0;
        imp("impact", t, c, T.splash);
      }
      if (cname === "death") {
        const kneel = [0.5, 0.48, 0.46][ti] * L;   // knees down / front buckled (deathPose kn, death2 bk, death3 kn reach 1)
        imp(tier === 2 ? "buckle" : "kneel", kneel, null, 0);
        if (tier === 3) { const t = firstT(Pz => Pz.coreBurst), Pz = fn(A, t), F = fk(Pz); imp("coreBurst", t, at3(F, Pz.coreAt.part, Pz.coreAt.at), Pz.coreAt.r); }
        const t = firstT(Pz => Pz.landed), Pz = fn(A, t), F = fk(Pz);
        if (Pz.crushAt) { const c = at3(F, Pz.crushAt.part, Pz.crushAt.at); c[1] = 0; imp("land", t, c, Pz.crushAt.r); }
        else { const c = F.W.torso[1].slice(); c[1] = 0; imp("land", t, c, 0); }
      }
      impacts.sort((a, b) => a.t - b.t);
      clipsOut[cname] = { length: r6(L), loop, frames: N + 1, offset, stride, ...(cname === "walk" ? { speed: T.speed } : {}),
        footfalls, footfallParts: footParts, impacts, check: { lowestMin: r6(lo), lowestMax: r6(hiLow) } };
      for (let i = offset; i < floats.length; i++) if (!Number.isFinite(floats[i])) throw new Error(`giant_t${tier} ${cname}: non-finite frame value`);
      stats.push(`giant_t${tier} ${cname.padEnd(6)} ${L.toFixed(3).padStart(6)} s ${loop ? "loop" : "once"} ${String(N + 1).padStart(4)} fr  lowest voxel ${lo.toFixed(3)}..${hiLow.toFixed(3)} m` +
        `  footfalls [${footfalls.map((t, i) => t.toFixed(3) + " " + footParts[i]).join(", ")}]  impacts [${impacts.map(e => e.kind + " " + e.t.toFixed(3)).join(", ")}]`);
    }
    const rig = Object.fromEntries(Object.entries(m.rig).map(([k, v]) => [k, v === null ? null : Array.isArray(v) ? vr(v) : typeof v === "object" ? Object.fromEntries(Object.entries(v).map(([a, b]) => [a, vr(b)])) : r6(v)]));
    tiersOut.push({ tier, name: T.name, height: T.h, S: r6(m.rig.S), prop: `giant_t${tier}`, damagedProp: `giant_t${tier}_damaged`, sacCount: m.sacCount,
      stats: { hp: T.hp, speed: T.speed, cycle: T.cycle, attack: T.slam, splash: T.splash, unitDmg: T.unitDmg, structDmg: T.structDmg, note: "proposal (UNAPPROVED numbers)" },
      parts: P.map(p => ({ name: p.name, parent: p.parent || null, pivot: vr(pivM(p)), sac: p.sac ? +p.name.slice(3) : -1, anim: p.sac ? -1 : body.indexOf(p) })),
      animParts: body.map(p => p.name),
      drips: m.drips.map(d => ({ sac: +d.sac.slice(3), part: d.part, at: vr(d.at), r: r6(d.r) })), rig, clips: clipsOut });
    console.log(`giant_t${tier} (${T.name}): ${P.length} parts (${sacs.length} sacs), ${vox} voxels, ${tri} tris; damaged ${dtri} tris (${wounds} wounds, ${holes} chunk voxels) in ${((Date.now() - tb) / 1000).toFixed(1)} s`);
  });
  // ---- write
  const outDir = path.join(ROOT, "assets/military");
  const head = new Uint32Array(8); head[0] = 0x4D5A5454; head[1] = FORMAT_VERSION; head[2] = palette.length; head[3] = verts.length / 2;
  const pal = new Uint32Array(palette.length * 2);
  palette.forEach((p, i) => {
    const n = parseInt(p.rgb.slice(1), 16);
    pal[i * 2] = (((n >> 16) & 255) | (((n >> 8) & 255) << 8) | ((n & 255) << 16) | (255 << 24)) >>> 0;
    pal[i * 2 + 1] = (p.flags | (Math.round(p.noise * 255) << 8)) >>> 0;
  });
  const vb = Uint32Array.from(verts), buf = Buffer.concat([head, pal, vb].map(x => Buffer.from(x.buffer, x.byteOffset, x.byteLength)));
  fs.writeFileSync(path.join(outDir, "giants.ttzm"), buf);
  const ahead = new Uint32Array(8); ahead[0] = 0x415A5454; ahead[1] = 1; ahead[2] = floats.length; ahead[3] = tiersOut.length * CLIPS.length; ahead[4] = HZ;
  const abuf = Buffer.concat([Buffer.from(ahead.buffer), Buffer.from(Float32Array.from(floats).buffer)]);
  fs.writeFileSync(path.join(outDir, "giants_anims.bin"), abuf);
  const manifest = { format: "TTZM", version: FORMAT_VERSION, source: path.relative(ROOT, GM_SRC), clipSource: path.relative(ROOT, GS_SRC), doc: "docs/GIANTS_APPROVED.md",
    note: "positions in metres, model space, rest pose; Y up, front +Z, left +X; each part's mesh is relative to its pivot. giant_tN = body parts + sac parts (sac = index); giant_tN_damaged = body parts only (the healthy sacs are drawn with it)",
    palette: palette.map(p => ({ name: p.name, rgb: p.rgb, flags: p.flags, noise: p.noise })), vertexCount: verts.length / 2, models,
    giants: { anims: "giants_anims.bin", sampleRate: HZ, dataOffsetBytes: 32, floatCount: floats.length,
      animFormat: "TTZA v1: 32-byte header (magic, version, floatCount, clipCount, sampleRate), float32 frames; clip frame k at t = k * length / (frames - 1); linear",
      frameLayout: "root quat xyzw + root pos (death tilt about its pivot), then per animParts entry: local quat xyzw + local pos (m, from the parent pivot; the root part from the model root); sacs ride their host part at (pivot - host pivot)",
      tiers: tiersOut } };
  fs.writeFileSync(path.join(outDir, "giants.json"), JSON.stringify(manifest, null, 1) + "\n");
  console.log(`\ngiants: ${models.length} models, ${verts.length / 6} triangles, ${buf.length} bytes (palette ${palette.length}); anims ${floats.length} floats, ${abuf.length} bytes; ${((Date.now() - tg) / 1000).toFixed(1)} s`);
  for (const s of stats) console.log("  " + s);
}
// ------------------------------------------------------------------ R20 abilities (tools/r20_lab/bomber_model.js)
// The bomber (10 cm cells, hollow shell; parts: body, glass, 4 bay doors hinged on their long edges) and the two bombs
// (5 cm). bomber_lod1: the same parts at 20 cm (2x2x2 cells merged, majority colour) for far zoom; the full model is
// checked, the LOD (a derivative) is not. The bomber flies: its anchor is "air" (one connected piece, no ground check).
function bakeAbilities() {
  const AB_SRC = path.join(ROOT, "tools/r20_lab/bomber_model.js");
  vm.runInContext(fs.readFileSync(AB_SRC, "utf8"), sandbox, { filename: "bomber_model.js" });
  const R = vm.runInContext("({ buildBomber, buildBomb, propSet, BOMBER })", sandbox);
  const shift = (set, pc, size) => { const g = R.propSet(size); for (const c of set.map.values()) g.set(c.x + pc[0], c.y + pc[1], c.z + pc[2], c.m); return g; };
  const coarse = set => {   // 2x2x2 merge (relative to the pivot), majority colour
    const acc = new Map();
    for (const c of set.map.values()) {
      const X = 2 * Math.floor(c.x / 2) + 1, Y = 2 * Math.floor(c.y / 2) + 1, Z = 2 * Math.floor(c.z / 2) + 1, k = X + "," + Y + "," + Z;
      let e = acc.get(k); if (!e) { e = { X, Y, Z, n: new Map() }; acc.set(k, e); }
      e.n.set(c.m, (e.n.get(c.m) || 0) + 1);
    }
    const g = R.propSet(2);
    for (const e of acc.values()) { let best = null, bn = -1; for (const [m, n] of e.n) if (n > bn) { bn = n; best = m; } g.set(e.X, e.Y, e.Z, best); }
    return g;
  };
  const toModel = (p, lod) => {
    const pc = p.pivot.map(v => { const c = v / p.unitM, r = Math.round(c); if (Math.abs(c - r) > 1e-6) throw new Error(`bomber part ${p.name}: pivot off the cell lattice`); return r; });
    const src = lod ? coarse(p.set) : p.set;
    return Object.assign({}, p, { set: shift(src, pc, lod ? 2 : 1), pivot: pc });
  };
  const bm = R.buildBomber();
  const models = [
    { name: "bomber", label: bm.label, cat: "aircraft", kind: "prop", anchor: "air", checkSub: bm.unitM, floatTol: 8, parts: bm.parts.map(p => toModel(p, false)), sockets: [] },
    { name: "bomber_lod1", label: bm.label + " (LOD 1, 20 cm)", cat: "aircraft", kind: "prop", anchor: "air", noCheck: true,
      parts: bm.parts.filter(p => p.name !== "glass").map(p => toModel(p, true)), sockets: [] },
  ];
  for (const k of ["he", "incendiary"]) { const b = R.buildBomb(k); models.push({ name: b.name, label: b.label, cat: "bomb", kind: "prop", anchor: "air", parts: b.parts.map(p => toModel(p, false)), sockets: [] }); }
  const m3 = v => vr(v);
  const abilities = { bomber: {
    label: bm.label, unitM: bm.unitM, dims: Object.fromEntries(Object.entries(bm.dims).map(([k, v]) => [k, r6(v)])),
    doors: bm.doors.map(d => ({ part: d.part, axis: d.axis, openAngle: r6(d.openAngle) })),
    drops: bm.sockets.map(s => ({ name: s.name, pos: m3(s.pos) })), seats: bm.seats.map(m3), lods: ["bomber", "bomber_lod1"],
    bombs: { he: "bomb_he", incendiary: "bomb_incendiary" } } };
  bake(models, "abilities", false, lib.PALETTE, { abilitySource: path.relative(ROOT, AB_SRC), abilities });
}
function matEulerJS(m) { const b = Math.asin(Math.max(-1, Math.min(1, m[2]))); let a, c; if (Math.abs(m[2]) < 0.9999999) { a = Math.atan2(-m[5], m[8]); c = Math.atan2(-m[1], m[0]); } else { a = Math.atan2(m[7], m[4]); c = 0; } return [a, b, c]; }
console.log(`\ndone in ${((Date.now() - t0) / 1000).toFixed(1)} s; all greedy meshes verified lossless; rest-pose float / coplanar checks passed`);
