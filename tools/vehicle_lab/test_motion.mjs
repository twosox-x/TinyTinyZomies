#!/usr/bin/env node
/*
 * Self-test for tools/vehicle_lab/humvee_motion.js (Humvee motion preview, GAME_DESIGN.md §14f).
 *   node tools/vehicle_lab/test_motion.mjs
 * Loads the military library from the lab HTML (between the MILITARY LIBRARY markers, like tools/convert_military.mjs),
 * evaluates humvee_motion.js after it in the same vm context, then checks the suspension sim, the demo track, the airdrop
 * sequence, the doors and the boarding clips. Prints numbers; exits 1 on any failure.
 */
import fs from "node:fs";
import path from "node:path";
import vm from "node:vm";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, "../..");
const html = fs.readFileSync(path.join(ROOT, "tools/military_lab/military_lab_v1.html"), "utf8");
const A = "/* === MILITARY LIBRARY BEGIN === */", B = "/* === MILITARY LIBRARY END === */";
const a = html.indexOf(A), b = html.indexOf(B);
if (a < 0 || b < 0) throw new Error("military library markers missing");
const motion = fs.readFileSync(path.join(HERE, "humvee_motion.js"), "utf8");
const sandbox = { console, Math };
vm.createContext(sandbox);
const M = vm.runInContext(html.slice(a, b) + "\n" + motion + `
;({ buildAll, posedMinY, V_M, makeHumveeSim, humveeDemoTrack, humveeAirdrop, doorAngle, authorHumveeClips, humveeBoardPose, HUMVEE_MOTION, bakeClipList, initPostures, ANIM_HZ })`, sandbox, { filename: "humvee_motion.js" });

const DEG = 180 / Math.PI;
let fails = 0;
const check = (ok, label, val) => { console.log(`${ok ? "  ok  " : "  FAIL"} ${label}${val !== undefined ? ": " + val : ""}`); if (!ok) fails++; };
const f2 = x => (+x).toFixed(2), f3 = x => (+x).toFixed(3);
const GEO = { wheelBase: 3.3, track: 1.82, wheelRadius: 0.45, mass: 2400, cgHeight: 0.9 };
const flat = () => 0;
const finite = sim => [sim.pos[0], sim.pos[1], sim.pos[2], sim.yaw, sim.speed, sim.body.heave, sim.body.pitch, sim.body.roll,
  ...sim.wheels.flatMap(w => [w.compression, w.spin, w.steer, w.contactY])].every(Number.isFinite);

// ---------------------------------------------------------------- (a) suspension
console.log("(a) suspension sim");
function brakeTest(mode, vTarget, dt) {
  const sim = M.makeHumveeSim(GEO); sim.reset([0, 0, 0], 0);
  let squat = 0, t = 0;
  while (sim.speed < vTarget && t < 20) { sim.step(dt, { throttle: 1 }, mode, flat); squat = Math.max(squat, sim.body.pitch); t += dt; }
  const tAccel = t;
  let dive = 0, tStop = null, settle = null; t = 0;
  for (; t < 8; t += dt) {
    sim.step(dt, { brake: 1 }, mode, flat);
    dive = Math.min(dive, sim.body.pitch);
    if (tStop === null && sim.speed <= 0) tStop = t;
    if (tStop !== null) {
      const big = Math.abs(sim.body.pitch) * DEG > 0.3 || Math.abs(sim.body.roll) * DEG > 0.3;
      if (big) settle = null; else if (settle === null) settle = t - tStop;
    }
  }
  // settle: last time after the stop the body was outside +-0.3 deg
  return { squat: squat * DEG, dive: -dive * DEG, tAccel, settle, ok: finite(sim) };
}
function rollTest(mode, v, steerRad, dt) {
  const sim = M.makeHumveeSim(GEO); sim.reset([0, 0, 0], 0);
  let t = 0;
  while (sim.speed < v && t < 20) { sim.step(dt, { throttle: 1 }, mode, flat); t += dt; }
  let roll = 0;
  for (let k = 0; k < 2.5 / dt; k++) {
    const e = v - sim.speed;
    sim.step(dt, { throttle: e > 0 ? Math.min(1, e) : 0, brake: e < 0 ? Math.min(1, -e * 0.3) : 0, steer: steerRad / M.HUMVEE_MOTION.MAX_STEER }, mode, flat);
    roll = Math.max(roll, Math.abs(sim.body.roll));
  }
  return { roll: roll * DEG, speed: sim.speed, ok: finite(sim) };
}
for (const dt of [1 / 60, 1 / 30]) {
  const tag = dt < 0.02 ? "dt 1/60" : "dt 1/30";
  const fb = brakeTest("fast", 15, dt);
  console.log(`  [${tag}] fast: 0->15 m/s in ${f2(fb.tAccel)} s, squat ${f2(fb.squat)} deg, dive ${f2(fb.dive)} deg, settle (<0.3 deg) ${fb.settle === null ? "never" : f2(fb.settle) + " s"} after stop`);
  check(fb.dive > 3, `${tag} fast braking from 15 m/s nose-down > 3 deg`, f2(fb.dive));
  check(fb.squat > 2, `${tag} fast hard-acceleration squat > 2 deg`, f2(fb.squat));
  check(fb.settle !== null && fb.settle < 3, `${tag} settles < 0.3 deg within 3 s of the stop`, fb.settle === null ? "never" : f2(fb.settle));
  const fr = rollTest("fast", 10, 0.25, dt);
  check(fr.roll > 4, `${tag} fast 0.25 rad steer at 10 m/s roll > 4 deg`, f2(fr.roll));
  check(fr.roll <= 11.01, `${tag} fast roll clamped <= 11 deg`, f2(fr.roll));
  const qb = brakeTest("quiet", 5.5, dt), qr = rollTest("quiet", 5.5, 0.25, dt);
  console.log(`  [${tag}] quiet: 0->5.5 m/s in ${f2(qb.tAccel)} s, squat ${f2(qb.squat)} deg, dive ${f2(qb.dive)} deg, roll ${f2(qr.roll)} deg (fast at 5.5 m/s: ${f2(rollTest("fast", 5.5, 0.25, dt).roll)} deg)`);
  check(qb.dive < fb.dive * 0.6 && qb.squat < fb.squat * 0.6 && qr.roll < fr.roll * 0.6, `${tag} quiet angles clearly smaller (dive/squat/roll < 60 % of fast)`);
  check(fb.ok && fr.ok && qb.ok && qr.ok, `${tag} no NaN in the maneuvers`);
}

// demo loop
function runDemo(mode, dt) {
  const tr = M.humveeDemoTrack(), sim = M.makeHumveeSim(GEO);
  sim.reset(tr.start.pos, tr.start.yaw, tr.groundHeight); tr.reset();
  const st = { maxPitch: 0, maxRoll: 0, nan: false, kerbHeave: 0, baseHeave: 0, bumpHeave: 0, stopT: null, endZ: 0, maxSpeed: 0, minConeDist: 99, settleEnd: 0 };
  const kerb = tr.segments.find(s => s.kind === "kerb"), bump = tr.segments.find(s => s.kind === "bump"), cones = tr.segments.filter(s => s.kind === "cone");
  for (let t = 0; t < tr.loopLength; t += dt) {
    const inp = tr.script(t, sim);
    sim.step(dt, inp, mode, tr.groundHeight);
    if (!finite(sim)) { st.nan = true; break; }
    const z = sim.pos[2];
    st.maxSpeed = Math.max(st.maxSpeed, sim.speed);
    if (z > 1 && z < kerb.z0 - 4) st.maxPitch = Math.max(st.maxPitch, Math.abs(sim.body.pitch));
    st.maxPitch = Math.max(st.maxPitch, Math.abs(sim.body.pitch)); st.maxRoll = Math.max(st.maxRoll, Math.abs(sim.body.roll));
    const near = (zz, w) => Math.abs(z - zz) < w;
    if (near(kerb.z0, 3) || near(kerb.z1, 3)) st.kerbHeave = Math.max(st.kerbHeave, Math.abs(sim.body.heave));
    if (near(bump.z, 3)) st.bumpHeave = Math.max(st.bumpHeave, Math.abs(sim.body.heave));
    if (z > 4 && z < bump.z - 4) st.baseHeave = Math.max(st.baseHeave, Math.abs(sim.body.heave));
    for (const c of cones) st.minConeDist = Math.min(st.minConeDist, Math.hypot(sim.pos[0] - c.x, z - c.z));
    if (st.stopT === null && z > 50 && sim.speed <= 0) st.stopT = t;
    if (st.stopT !== null) st.settleEnd = Math.max(Math.abs(sim.body.pitch), Math.abs(sim.body.roll));
    st.endZ = z;
  }
  return st;
}
const demo = {};
for (const mode of ["fast", "quiet"]) for (const dt of [1 / 60, 1 / 30]) {
  const tag = `${mode} dt 1/${Math.round(1 / dt)}`, d = runDemo(mode, dt); demo[tag] = d;
  console.log(`  demo [${tag}]: max pitch ${f2(d.maxPitch * DEG)} deg, max roll ${f2(d.maxRoll * DEG)} deg, top ${f2(d.maxSpeed)} m/s, bump heave ${f3(d.bumpHeave)} m, kerb heave ${f3(d.kerbHeave)} m (cruise ${f3(d.baseHeave)} m), min cone dist ${f2(d.minConeDist)} m, stop at t=${d.stopT === null ? "-" : f2(d.stopT)} s z=${f2(d.endZ)}, final angle ${f3(d.settleEnd * DEG)} deg`);
  check(!d.nan, `demo ${tag}: no NaN over the full loop`);
  check(d.stopT !== null && d.stopT < 22 - 2.5, `demo ${tag}: stops with >= 2.5 s of idle before the loop end`, d.stopT === null ? "-" : f2(d.stopT));
  check(d.minConeDist > 1.35, `demo ${tag}: slalom misses the cones (vehicle half width 1.1 m + cone)`, f2(d.minConeDist));
  if (mode === "fast") {
    check(d.kerbHeave > 0.03 && d.kerbHeave > 3 * d.baseHeave, `demo ${tag}: kerb heave spike (> 3 cm and > 3x cruise)`, `${f3(d.kerbHeave)} vs ${f3(d.baseHeave)}`);
    check(d.bumpHeave > 0.03, `demo ${tag}: speed bump heave > 3 cm`, f3(d.bumpHeave));
  }
}
const dq = demo["quiet dt 1/60"], df = demo["fast dt 1/60"];
check(dq.maxPitch < df.maxPitch * 0.7 && dq.maxRoll < df.maxRoll * 0.7, "demo: quiet max angles clearly smaller than fast", `pitch ${f2(dq.maxPitch * DEG)} vs ${f2(df.maxPitch * DEG)}, roll ${f2(dq.maxRoll * DEG)} vs ${f2(df.maxRoll * DEG)}`);
check(df.maxPitch * DEG <= 9.01 && df.maxRoll * DEG <= 11.01, "demo fast: pitch <= 9 deg, roll <= 11 deg (owner: a bit more exaggerated)");

// ---------------------------------------------------------------- (b) airdrop
console.log("(b) airdrop");
const a0 = M.humveeAirdrop(0);
const tTD = a0.touchdownT, dur = a0.duration;
let vMid = (M.humveeAirdrop(tTD - 4).bodyPos[1] - M.humveeAirdrop(tTD - 3).bodyPos[1]) / 1;
const atTD = M.humveeAirdrop(tTD + 1e-3), end = M.humveeAirdrop(dur + 0.1);
let nanA = false, minHeave = 0, phases = [];
for (let t = 0; t <= dur + 1; t += 1 / 30) {
  const s = M.humveeAirdrop(t);
  const nums = [...s.bodyPos, s.bodyPitch, s.bodyRoll, ...s.chutes.flatMap(c => [c.deploy, c.inflate, c.collapse, c.dissolve, ...c.offset, ...c.pos, c.tilt, ...c.canopy])];
  if (!nums.every(Number.isFinite)) nanA = true;
  minHeave = Math.min(minHeave, s.bodyHeave);
  if (phases[phases.length - 1] !== s.phase) phases.push(s.phase);
}
console.log(`  drop 62 m: canopies fully open at t=${f2([...Array(200)].map((_, i) => i / 20).find(t => M.humveeAirdrop(t).chutes.every(c => c.inflate >= 1)))} s, descent ${f2(vMid)} m/s, touchdown t=${f2(tTD)} s, canopy_ground t=${f2(a0.canopyGroundT)} s, done t=${f2(dur)} s`);
console.log(`  phases: ${phases.join(" -> ")}; touchdown heave min ${f3(minHeave)} m; body y at touchdown ${f3(atTD.bodyPos[1])}`);
check(Math.abs(vMid - 5) < 0.15, "airdrop steady descent ~5 m/s", f2(vMid));
check(tTD > 10 && tTD < 15, "airdrop touchdown time 10..15 s", f2(tTD));
check(dur > 17 && dur < 23, "airdrop total ~20 s", f2(dur));
check(end.chutes.every(c => c.dissolve >= 1) && end.phase === "done", "airdrop chutes dissolve to 1 by the end");
check(M.humveeAirdrop(tTD - 0.5).chutes.every(c => c.inflate >= 1 && c.dissolve === 0), "airdrop canopies fully open before touchdown");
check(minHeave < -0.12, "airdrop touchdown suspension compression > 12 cm", f3(minHeave));
check(!nanA, "airdrop no NaN");
check(phases.join(",") === "freefall,descent,touchdown,collapse,done", "airdrop phase order");

// ---------------------------------------------------------------- doors
console.log("doors");
let over = 0, closeMin = 9;
for (let t = 0; t < 1; t += 1 / 120) { over = Math.max(over, M.doorAngle(t, true, 1.2)); closeMin = Math.min(closeMin, M.doorAngle(t, false, 1.2)); }
console.log(`  open 1.2 rad: overshoot ${f3(over - 1.2)} rad, at 0.5 s ${f3(M.doorAngle(0.5, true, 1.2))}; close: at 0.5 s ${f3(M.doorAngle(0.5, false, 1.2))}, min ${f3(closeMin)}`);
check(over > 1.2 && over < 1.2 * 1.15 && Math.abs(M.doorAngle(0.5, true, 1.2) - 1.2) < 0.05, "door opens with a small overshoot, settled by 0.5 s");
check(closeMin >= 0 && M.doorAngle(0.5, false, 1.2) < 0.05, "door closes (never through the frame), settled by 0.5 s");

// ---------------------------------------------------------------- (c) boarding
console.log("(c) boarding (rifleman)");
const FRAME_TOP = 1.55;
const RIFLEMAN = M.buildAll().infantry.find(m => m.cls === "rifleman");
const lowY = p => M.posedMinY(RIFLEMAN, p.rot, p.rootRot, p.rootPos.map(v => v / M.V_M), p.slung ? sandbox.slungPlacement("rifleman") : null, p.weaponMount) * M.V_M;   // lowest voxel (feet), metres
const DOORS = [
  { name: "driver (left, +X)", door: { hinge: [1.1, 1.0, 0.55], entry: [1.85, 0, 0.05], side: 1, top: FRAME_TOP, floorY: 0.5 }, seat: { pos: [0.48, 0.95, -0.05], yaw: 0, pose: "sit", wheel: [0.48, 1.22, 0.42] } },
  { name: "rear right (-X)", door: { hinge: [-1.1, 1.0, -0.45], entry: [-1.85, 0, -0.95], side: -1, top: FRAME_TOP, floorY: 0.5 }, seat: { pos: [-0.48, 0.95, -1.15], yaw: 0, pose: "sit" } },
];
for (const D of DOORS) {
  const P = (k, t) => M.humveeBoardPose(k, t, D.door, D.seat);
  const s0 = P("get_in_seat", 0), s1 = P("get_in_seat", 99);
  const footY0 = Math.abs(lowY(s0));
  const hipErr = Math.hypot(...s1.points.hip.map((v, i) => v - D.seat.pos[i]));
  let nan = false, headWorst = -9, headPass = 0, maxTop = 0;
  for (const k of ["get_in_seat", "get_out_seat"]) {
    const dd = M.HUMVEE_MOTION.CLIP_DEFS[k].duration;
    for (let t = 0; t <= dd + 1e-9; t += 1 / 60) {
      const p = P(k, t);
      if (!Object.values(p.rot).flat().concat(p.rootPos, p.weaponMount).every(Number.isFinite)) nan = true;
      const ht = p.points.headTop;
      if (Math.abs(ht[0] - D.door.hinge[0]) < 0.2) { headPass++; headWorst = Math.max(headWorst, ht[1]); }
    }
  }
  const o0 = P("get_out_seat", 0), o1 = P("get_out_seat", 99);
  const outHip0 = Math.hypot(...o0.points.hip.map((v, i) => v - D.seat.pos[i]));
  const outFeet = Math.abs(lowY(o1));
  const outEntry = Math.hypot(o1.rootPos[0] - D.door.entry[0], o1.rootPos[2] - D.door.entry[2]);
  // seated knee angle (shin X rotation)
  const knee = s1.rot.shinL[0] * DEG;
  // seated feet on the floor
  const seatFeet = Math.abs(lowY(s1) - D.door.floorY);
  console.log(`  ${D.name}: get_in t=0 lowest voxel y ${f3(footY0)} m; end hip err ${f3(hipErr)} m, knee ${f2(knee)} deg, lowest voxel - floor ${f3(seatFeet)} m; head top at the door plane max ${f3(headWorst)} m (${headPass} frames, frame ${FRAME_TOP}); get_out t=0 hip err ${f3(outHip0)}, end feet y ${f3(outFeet)}, end root-entry ${f3(outEntry)} m`);
  check(footY0 < 0.03, `${D.name}: feet on the ground at get_in t=0`, f3(footY0));
  check(hipErr < 0.03, `${D.name}: hips at the seat at get_in end`, f3(hipErr));
  check(knee > 70 && knee < 110, `${D.name}: seated knees bent ~90 deg`, f2(knee));
  check(seatFeet < 0.04, `${D.name}: seated feet on the floor`, f3(seatFeet));
  check(!nan, `${D.name}: no joint-angle NaN`);
  check(headPass > 0 && headWorst < FRAME_TOP, `${D.name}: head below the door frame (${FRAME_TOP} m) while passing it`, f3(headWorst));
  check(outHip0 < 0.03 && outFeet < 0.03 && outEntry < 0.12, `${D.name}: get_out starts seated, ends standing at the entry`);
  const ti = P("turret_stand", 1.0), si = P("seated_idle", 1.0);
  check([ti, si].every(p => Object.values(p.rot).flat().every(Number.isFinite)), `${D.name}: seated_idle / turret_stand finite`);
}
// bake through the library's own baker (format compatibility with the soldier clips)
const clips = [];
const add = (cls, action, def) => clips.push(Object.assign({ name: cls + "/" + action, cls, action }, def));
M.authorHumveeClips(add, DOORS[0].door, DOORS[0].seat, { classes: ["rifleman", "mg", "sniper"], standSeat: { pos: [0, 0.95, -0.9], yaw: 0, pose: "stand" } });
M.bakeClipList(clips, { rifleman: null, mg: null, sniper: null });
for (const c of clips.filter(c => c.cls === "rifleman")) console.log(`  baked ${c.name}: ${c.frames} frames @ ${M.ANIM_HZ} Hz, stride ${c.body[0].length}, delta [${c.delta}], footSlide ${c.stats.footSlide} m, supportErr ${c.stats.supportError} m`);
check(clips.length === 12 && clips.every(c => c.body.every(fr => fr.length === 44 && fr.every(Number.isFinite))), "authorHumveeClips bakes 4 clips x 3 classes with bakeClipList (44-float frames, finite)");
check(clips.every(c => c.stats.footSlide < 0.03), "baked clips: planted feet do not slide (< 3 cm)", Math.max(...clips.map(c => c.stats.footSlide)).toFixed(4));

console.log(fails ? `\n${fails} check(s) FAILED` : "\nall checks passed");
process.exit(fails ? 1 : 0);
