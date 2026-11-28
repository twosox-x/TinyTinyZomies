// Vehicle Lab: Humvee preview scenes (viewer, airdrop, drive demo, boarding). Uses the approved military lab renderer
// (instantiate / makeActor / poseActor / makeCanopy / deformCanopy / setLight) unchanged.
const VL = { scene: "show", mode: "fast", doors: "closed", count: 5, damage: 0, light: "neutral", spin: true, refs: true, slow: false, paused: false, t: 0 };
const PI = Math.PI;
const $ = id => document.getElementById(id);
const statusEl = $("status");
const say = s => { statusEl.textContent = s; };

// ---------------------------------------------------------------- models
const HUMVEE = [0, 1, 2].map(d => { const m = buildHumvee({ damage: d }); m.kind = m.kind || "vehicle"; m.label = ["Humvee", "Humvee (damaged)", "Humvee (wreck)"][d]; m.sockets = m.sockets || []; return m; });
// The vehicle library stores part sets relative to their pivot (cells) with pivots in metres (docs/MILITARY_ASSETS.md
// transform convention). The lab's instantiate() takes pivots in cells and subtracts them from model-space sets, so:
// pivot -> cells, and weaponSpace = true (the lab's existing "set already relative to the pivot" path).
HUMVEE.forEach((m, d) => {
  const parts = m.parts.map(p => Object.assign({}, p, { pivot: p.pivot.map(v => v / p.unitM), weaponSpace: true }));
  ALL["humvee_" + d] = Object.assign({}, m, { name: "humvee_" + d, parts });
});
const CHUTES = humveeChuteModels();
const GEO = HUMVEE[0];
const partOf = (m, n) => m.parts.find(p => p.name === n);

// the four airdrop canopies as lab props (each its own model so makeCanopy can dissolve it)
function humveeChuteModels() {
  const raw = buildHumveeChutes();
  const list = Array.isArray(raw) ? raw : [raw];
  const out = [];
  if (list.length && list[0].parts) list.forEach((c, i) => { const name = "humvee_chute" + i; ALL[name] = { name, label: "Humvee canopy " + i, kind: "prop", cat: "drop", unitM: PROP_M, parts: c.parts, sockets: [] }; out.push({ name, rig: c.rigPoint || null }); });
  else {   // flat list of parts canopy0..3 / lines0..3
    for (let i = 0; i < 4; i++) {
      const parts = list.filter(p => p.name === "canopy" + i || p.name === "lines" + i).map(p => Object.assign({}, p, { name: p.name.replace(/\d$/, "") }));
      if (!parts.length) continue;
      const name = "humvee_chute" + i; ALL[name] = { name, label: "Humvee canopy " + i, kind: "prop", cat: "drop", unitM: PROP_M, parts, sockets: [] }; out.push({ name, rig: null });
    }
  }
  return out;
}

// ---------------------------------------------------------------- vehicle instance with a body rig
// outer (world position + yaw) -> bodyRig (heave / pitch / roll about the centre of mass) -> body, doors, hatch, turret
//                                -> wheels (stay on the outer: they follow the road, the body moves on its springs)
const CG_Y = 0.85;
function makeVehicle(damage) {
  const outer = new THREE.Group(), r = inst("humvee_" + damage);
  const G = r.userData.groups, rig = new THREE.Group();
  rig.position.set(0, CG_Y, 0); outer.add(rig); outer.add(r);
  r.userData.markers.forEach(m => m.visible = false);
  const wheelNames = Object.keys(G).filter(n => /^wheel/.test(n));
  for (const [n, g] of Object.entries(G)) {   // re-parent every top-level non-wheel part under the rig (children follow)
    if (g.parent !== r || wheelNames.includes(n)) continue;
    const p = g.position.clone(); rig.add(g); g.position.set(p.x, p.y - CG_Y, p.z);
  }
  const wheels = wheelNames.map(n => ({ n, g: G[n], base: G[n].position.clone() }));
  const doorDefs = (ALL["humvee_" + damage].doors || []).map(d => Object.assign({ cur: 0, target: 0, t: 1, from: 0 }, d));
  scene.add(outer);
  return { outer, root: r, rig, G, wheels, doors: doorDefs, damage, model: ALL["humvee_" + damage] };
}
let V = null;
function setVehicle(damage) {
  const keep = V ? { p: V.outer.position.clone(), r: V.outer.rotation.y, doors: V.doors.map(d => d.target) } : null;
  if (V) scene.remove(V.outer);
  V = makeVehicle(damage);
  if (keep) { V.outer.position.copy(keep.p); V.outer.rotation.y = keep.r; V.doors.forEach((d, i) => { d.target = d.cur = keep.doors[i] || 0; d.t = 1; }); }
  for (const s of seated) attachSeated(s);
  updateInfo();
}
function setBody(heave, pitch, roll) { V.rig.position.y = CG_Y + heave; V.rig.rotation.set(-pitch, 0, roll, "YXZ"); }

// doors: eased swing with a small cartoon overshoot (humveeDoorAngle from the motion library when present)
function doorTo(d, open) { if (d.target === (open ? 1 : 0)) return; d.from = d.cur; d.target = open ? 1 : 0; d.t = 0; }
function updateDoors(dt) {
  for (const d of V.doors) {
    d.t = Math.min(1, d.t + dt / 0.55);
    const k = typeof doorAngle === "function" ? doorAngle(d.t * 0.55, d.target === 1, 1) : easeBack(d.t);
    d.cur = d.target === 1 ? (typeof doorAngle === "function" ? k : d.from + (1 - d.from) * k) : (typeof doorAngle === "function" ? k : d.from * (1 - k));
    const g = V.G[d.part]; if (g) g.rotation.y = d.cur * d.openAngle;
  }
}
function easeBack(t) { const c = 1.9; t = Math.min(1, Math.max(0, t)); return 1 + (c + 1) * Math.pow(t - 1, 3) + c * Math.pow(t - 1, 2); }

// ---------------------------------------------------------------- scale references: soldiers + a parked city car
let refs = [];
function clearRefs() { for (const o of refs) scene.remove(o); refs = []; for (const a of refActors) { scene.remove(a.outer); actors.splice(actors.indexOf(a), 1); } refActors = []; }
let refActors = [];
const SEDAN = { L: 4.75, W: 1.85, H: 1.45 };   // city_lab traffickit DIMS.sedan (metres)
function cityCarStandIn() {   // stand-in at the city's sedan dimensions, 12.5 cm voxels like the city fallback cars
  const g = new THREE.Group(), VS = 0.125;
  const paint = new THREE.MeshStandardMaterial({ color: new THREE.Color("#8a9aa8").convertSRGBToLinear(), roughness: 0.6, flatShading: true });
  const dark = new THREE.MeshStandardMaterial({ color: new THREE.Color("#1d1f22").convertSRGBToLinear(), roughness: 0.9 });
  const glass = new THREE.MeshStandardMaterial({ color: new THREE.Color("#27333d").convertSRGBToLinear(), roughness: 0.2, metalness: 0.3 });
  const box = (x, y, z, sx, sy, sz, m) => { const b = new THREE.Mesh(cubeGeo, m); b.scale.set(sx, sy, sz); b.position.set(x, y, z); b.castShadow = b.receiveShadow = true; g.add(b); };
  const q = v => Math.round(v / VS) * VS;
  box(0, q(0.55), 0, q(SEDAN.W), q(0.5), q(SEDAN.L), paint);                       // lower body
  box(0, q(1.05), q(-0.15), q(SEDAN.W - 0.15), q(0.45), q(2.4), glass);              // cabin glass
  box(0, q(1.3), q(-0.2), q(SEDAN.W - 0.25), q(0.12), q(1.9), paint);                // roof
  for (const x of [-1, 1]) for (const z of [-1, 1]) box(x * q(SEDAN.W / 2 - 0.12), 0.33, z * q(1.45), 0.25, 0.625, 0.625, dark);
  return g;
}
function buildRefs(where) {
  clearRefs();
  if (!VL.refs) return;
  const car = cityCarStandIn(); car.position.set(where.carX, 0, where.carZ); car.rotation.y = where.carYaw || 0; scene.add(car); refs.push(car);
  for (const [name, x, z, h] of where.soldiers) {
    const a = makeActor(name, x, z, h); refActors.push(a);
    const clip = CLIP[a.model.cls + "/idle"] || CLIP["rifleman/idle"]; a.refClip = clip; a.refT = Math.random() * 3;
  }
}

// ---------------------------------------------------------------- test street (drive demo)
const TRACK = humveeDemoTrack();
let streetObjs = [];
function buildStreet() {
  for (const o of streetObjs) scene.remove(o); streetObjs = [];
  const mat = c => new THREE.MeshStandardMaterial({ color: new THREE.Color(c).convertSRGBToLinear(), roughness: 1 });
  const add = (o) => { o.receiveShadow = true; o.castShadow = true; scene.add(o); streetObjs.push(o); return o; };
  for (const s of TRACK.segments || []) {
    if (s.kind === "road") { const m = add(new THREE.Mesh(cubeGeo, mat("#4a4a46"))); m.scale.set(s.w || 8, 0.02, s.len || 70); m.position.set(s.x || 0, 0.01, (s.z0 !== undefined ? s.z0 + (s.len || 70) / 2 : s.z || 0)); m.castShadow = false; }
    else if (s.kind === "kerb") { const m = add(new THREE.Mesh(cubeGeo, mat("#9a978d"))); m.scale.set(s.w || 3, s.h || 0.15, s.d || 2); m.position.set(s.x || 0, (s.h || 0.15) / 2, s.z || 0); }
    else if (s.kind === "bump") { const m = add(new THREE.Mesh(new THREE.CylinderGeometry(1, 1, 1, 24, 1, false, 0, PI), mat("#c9a930"))); m.rotation.set(0, 0, PI / 2); m.rotation.order = "ZYX"; m.scale.set(s.h || 0.12, s.w || 8, (s.d || 0.9) / 2); m.position.set(s.x || 0, 0, s.z || 0); m.rotation.set(PI / 2, 0, PI / 2); }
    else if (s.kind === "cone") { const m = add(new THREE.Mesh(new THREE.ConeGeometry(0.18, 0.55, 10), mat("#d8682a"))); m.position.set(s.x, 0.275, s.z); }
  }
}

// ---------------------------------------------------------------- scenes
let sim = null, chutes = [], seated = [], boarders = [], dropT = 0;
function clearScene() {
  for (const c of chutes) V.outer.parent && scene.remove(c.holder); chutes = [];
  for (const o of streetObjs) scene.remove(o); streetObjs = [];
  for (const b of boarders) { scene.remove(b.a.outer); actors.splice(actors.indexOf(b.a), 1); } boarders = [];
  sim = null; dropT = 0;
}
function startScene() {
  clearScene();
  VL.t = 0;
  V.outer.position.set(0, 0, 0); V.outer.rotation.y = 0; setBody(0, 0, 0);
  for (const w of V.wheels) { w.g.position.copy(w.base); w.g.rotation.set(0, 0, 0); }
  if (VL.scene === "show") {
    buildRefs({ carX: -3.6, carZ: 0.3, carYaw: 0, soldiers: [["rifleman_a", 1.9, 1.2, 0.3], ["mg_a", 2.4, -0.6, -0.4]] });
    frameOn(V.outer, 1.15); say("Turntable: drag to look around; toggle doors, boarding and condition.");
  } else if (VL.scene === "drop") {
    buildRefs({ carX: -6, carZ: 4, carYaw: 0.4, soldiers: [["rifleman_a", 4.5, 3, -0.6]] });
    seatClearAll();
    chutes = CHUTES.map((c, i) => { const holder = new THREE.Group(); scene.add(holder); const can = makeCanopy(c.name, holder); return { holder, can, i }; });
    camera.position.set(14, 9, 18); controls.target.set(0, 6, 0);
    say("Airdrop: four canopies, touchdown, canopies collapse and dissolve.");
  } else if (VL.scene === "drive") {
    seatKeep();
    buildStreet();
    sim = makeHumveeSim({ wheelBase: GEO.dims.wheelBase, track: GEO.dims.track, wheelRadius: (GEO.wheels[0] || {}).radius || 0.45 });
    sim.reset([0, 0, 0], 0);
    buildRefs({ carX: 5.5, carZ: 18, carYaw: 0.15, soldiers: [["rifleman_a", -5, 10, 1.2], ["sniper_a", 5.2, 30, -1.4]] });
    say("Drive demo: hard launch, speed bump, kerb, slalom, braking, settle.");
  } else if (VL.scene === "board") {
    buildRefs({ carX: -4.2, carZ: -4, carYaw: 0.2, soldiers: [] });
    frameOn(V.outer, 1.4);
    say("Boarding: pick 1–5 soldiers, then Get in / Get out.");
  }
}
function frameOn(obj, mul) { const b = new THREE.Box3().setFromObject(obj); const c = b.getCenter(new THREE.Vector3()), r = b.getSize(new THREE.Vector3()).length() * mul; controls.target.copy(c); camera.position.set(c.x + r * 0.9, c.y + r * 0.55, c.z + r * 0.95); }

// airdrop: humveeAirdrop(t) drives the vehicle height / attitude and the four canopies (deformCanopy frames, the lab's
// canopy track layout: [x, y, z, rx, ry, rz, radiusScale, heightScale, groundClamp, visible, shearX, shearZ])
const RIG = GEO.chuteRig || [[0.9, 1.9, 1.6], [-0.9, 1.9, 1.6], [0.9, 1.9, -1.6], [-0.9, 1.9, -1.6]];
function updateDrop(dt) {
  dropT += dt;
  const s = humveeAirdrop(dropT, {});
  V.outer.position.set(s.bodyPos[0], s.bodyPos[1], s.bodyPos[2]);
  setBody(s.bodyHeave || 0, s.bodyPitch || 0, s.bodyRoll || 0);
  const ground = () => 0;
  s.chutes.forEach((c, i) => {
    const ch = chutes[i]; if (!ch) return;
    const rp = RIG[i % RIG.length], off = c.offset || [0, 0, 0];
    const top = [s.bodyPos[0] + rp[0] + off[0], s.bodyPos[1] + rp[1] + off[1], s.bodyPos[2] + rp[2] + off[2]];
    const inflate = c.inflate !== undefined ? c.inflate : 1, col = c.collapse || 0;
    const rad = 0.25 + 0.75 * inflate + 0.25 * col, hs = Math.max(0.06, inflate * (1 - 0.94 * col));
    const tilt = c.tilt || 0, ang = (i % 2 ? 1 : -1) * (0.18 + 1.2 * col) + tilt;
    const fr = [top[0], top[1] - (col > 0 ? 3.5 * col : 0), top[2], (i < 2 ? -1 : 1) * 0.12 * (1 - col), 0, ang, rad, hs, col > 0.05 ? 1 : 0, (c.deploy === undefined || c.deploy > 0) ? 1 : 0, 0, 0];
    deformCanopy(ch.can, fr, ground);
    setDissolve(ch.can, c.dissolve || 0);
  });
  say("Airdrop: " + (s.phase || "") + "  t = " + dropT.toFixed(1) + " s");
  if (s.phase === "done" && dropT > 3) { if (!VL.dropHold) VL.dropHold = dropT; if (dropT - VL.dropHold > 2.5) { VL.dropHold = 0; startScene(); } }
  controls.target.lerp(new THREE.Vector3(s.bodyPos[0], Math.max(1.2, s.bodyPos[1] + 1), s.bodyPos[2]), 0.08);
}

// drive: the motion library's sim + scripted demo input
function updateDrive(dt) {
  const n = Math.max(1, Math.round(dt / (1 / 120)));
  for (let k = 0; k < n; k++) { const input = TRACK.script(VL.t + k * dt / n, sim); sim.step(dt / n, input, VL.mode, TRACK.groundHeight); }
  V.outer.position.set(sim.pos[0], sim.pos[1] || 0, sim.pos[2]); V.outer.rotation.y = sim.yaw;
  setBody(sim.body.heave, sim.body.pitch, sim.body.roll);
  sim.wheels.forEach((w, i) => { const W = V.wheels[i]; if (!W) return; W.g.position.y = W.base.y + (w.offset !== undefined ? w.offset : -w.compression * 0 + (w.contactY !== undefined ? w.contactY - (sim.pos[1] || 0) : 0)); W.g.rotation.set(w.spin, w.steer || 0, 0, "YXZ"); });
  const p = V.outer.position, back = new THREE.Vector3(Math.sin(sim.yaw), 0, Math.cos(sim.yaw));
  const want = new THREE.Vector3(p.x - back.x * 9 + back.z * 6, 4.5, p.z - back.z * 9 - back.x * 6);
  camera.position.lerp(want, 0.06); controls.target.lerp(new THREE.Vector3(p.x, 1, p.z), 0.12);
  say((VL.mode === "fast" ? "Fast" : "Quiet") + " · " + (Math.abs(sim.speed) * 3.6).toFixed(0) + " km/h · pitch " + (sim.body.pitch * 180 / PI).toFixed(1) + "° · roll " + (sim.body.roll * 180 / PI).toFixed(1) + "°");
}

// ---------------------------------------------------------------- boarding
const SEAT_ORDER = ["driver", "front", "rearL", "rearR", "turret"];
function seatFor(i) { const n = SEAT_ORDER[i]; return (GEO.seats || []).find(s => s.name === n) || GEO.seats[i]; }
function doorFor(seat) { return V.doors.find(d => d.part === seat.door || d.seat === seat.name) || V.doors[0]; }
function updateBoardInfo() { $("boardInfo").textContent = seated.length + " / 5 aboard"; }
function seatClearAll() { for (const s of seated) { scene.remove(s.a.outer); actors.splice(actors.indexOf(s.a), 1); } seated = []; updateBoardInfo(); }
function seatKeep() { for (const s of seated) attachSeated(s); }
function attachSeated(s) { V.rig.add(s.a.outer); const p = s.seat.pos; s.a.outer.position.set(p[0], p[1] - CG_Y - (s.hip || 0), p[2]); s.a.outer.rotation.set(0, s.seat.yaw || 0, 0); }
function boardClip(kind) { return CLIP["rifleman/" + kind] || null; }
function getIn() {
  if (VL.scene !== "board") setScene("board");
  const want = VL.count;
  for (let i = 0; i < 5 && seated.length + boarders.filter(b => b.dir > 0).length < want; i++) {
    if (seated.some(s => s.idx === i) || boarders.some(b => b.idx === i)) continue;
    const seat = seatFor(i), door = seat.door ? doorFor(seat) : V.doors[1] || V.doors[0];
    const a = makeActor(i === 4 ? "mg_a" : i === 0 ? "rifleman_a" : ["rifleman_a", "sniper_a", "engineer_a", "rifleman_a"][i % 4], 0, 0, 0);
    boarders.push({ a, idx: i, seat, door, dir: 1, t: -0.25 * boarders.length });
  }
  say("Get in: doors open, soldiers climb in to their seats.");
}
function getOut() {
  if (VL.scene !== "board") setScene("board");
  let k = 0;
  for (const s of seated.slice()) {
    seated.splice(seated.indexOf(s), 1);
    scene.add(s.a.outer);
    boarders.push({ a: s.a, idx: s.idx, seat: s.seat, door: doorFor(s.seat), dir: -1, t: -0.3 * k++ });
  }
  updateBoardInfo();
  say("Get out: doors open, soldiers hop down.");
}
function updateBoard(dt) {
  const busyDoors = new Set();
  for (const b of boarders.slice()) {
    b.t += dt;
    const dur = 1.9;
    if (b.door) busyDoors.add(b.door.part);
    if (b.t < 0) { b.a.outer.visible = b.dir < 0; if (b.dir < 0) poseSeated(b); else placeAtEntry(b, 0); continue; }
    b.a.outer.visible = true;
    const u = Math.min(1, b.t / dur);
    poseBoarding(b, b.dir > 0 ? u : 1 - u);
    if (b.t >= dur + 0.15) {
      boarders.splice(boarders.indexOf(b), 1);
      if (b.dir > 0) { seated.push({ a: b.a, idx: b.idx, seat: b.seat }); attachSeated(seated[seated.length - 1]); }
      else { scene.remove(b.a.outer); actors.splice(actors.indexOf(b.a), 1); }
      updateBoardInfo();
    }
  }
  if (VL.doors === "closed") for (const d of V.doors) doorTo(d, busyDoors.has(d.part));
  for (const s of seated) poseSeated(s);
}
// boarding pose: the motion library's humveeBoardPose (rig rotations + root) or its baked clips
function poseBoarding(b, u) {
  const kind = b.dir > 0 ? "get_in_seat" : "get_out_seat", tt = (b.dir > 0 ? u : 1 - u) * 1.9;
  const clip = boardClip(kind);
  if (clip) { placeAtEntry(b, 0); poseActor(b.a, clip, b.dir > 0 ? u * clip.duration : (1 - u) * clip.duration, 0); return; }
  if (typeof humveeBoardPose === "function") { applyBoardPose(b.a, humveeBoardPose("get_in", u, worldDoor(b.door), b.seat)); return; }
}
function poseSeated(s) {
  if (s.a.outer.parent !== V.rig) attachSeated(s);
  const kind = s.seat.pose === "stand" ? "turret_stand" : "seated_idle", clip = boardClip(kind);
  if (clip) { s.a.outer.position.set(s.seat.pos[0], s.seat.pos[1] - CG_Y - (clip.hip || 0), s.seat.pos[2]); poseActor(s.a, clip, VL.t, 0); return; }
  if (typeof humveeBoardPose === "function") { const P = humveeBoardPose(s.seat.pose === "stand" ? "turret_stand" : "seated_idle", 1, worldDoor(doorFor(s.seat)), s.seat); applyBoardPose(s.a, P, true); }
}
function placeAtEntry(b, u) { const e = b.door.entry; b.a.outer.position.set(e[0], 0, e[2]); b.a.outer.rotation.y = 0; }
function worldDoor(d) { return { hinge: d.hinge || [0, 0, 0], entry: d.entry, side: d.side, part: d.part }; }
function applyBoardPose(a, P, inVehicle) {
  const G = a.G;
  SLOTS.forEach(s => { const r = (P.rot && P.rot[s]) || [0, 0, 0]; G[s].rotation.set(r[0], r[1], r[2], "XYZ"); });
  if (inVehicle) { if (a.outer.parent !== V.rig) V.rig.add(a.outer); a.outer.position.set(P.rootPos[0], P.rootPos[1] - CG_Y, P.rootPos[2]); }
  else { if (a.outer.parent !== scene) scene.add(a.outer); a.outer.position.set(P.rootPos[0], P.rootPos[1], P.rootPos[2]); }
  a.outer.rotation.set(0, P.rootYaw || 0, 0);
  a.root.position.set(0, 0, 0); a.root.rotation.set(0, 0, 0);
  if (G.weapon && P.weaponMount) G.weapon.rotation.set(P.weaponMount[0], P.weaponMount[1], P.weaponMount[2], "XYZ");
}

// ---------------------------------------------------------------- panel
function setScene(s) { VL.scene = s; syncSeg("scene", s); startScene(); }
function syncSeg(group, v) { document.querySelectorAll('[data-group="' + group + '"] button').forEach(b => b.setAttribute("aria-pressed", String(b.dataset.v === String(v)))); }
document.querySelectorAll(".seg[data-group]").forEach(seg => seg.addEventListener("click", e => {
  const b = e.target.closest("button"); if (!b) return;
  const g = seg.dataset.group, v = b.dataset.v; syncSeg(g, v);
  if (g === "scene") { VL.scene = v; startScene(); }
  else if (g === "mode") { VL.mode = v; if (VL.scene !== "drive") setScene("drive"); }
  else if (g === "doors") { VL.doors = v; for (const d of V.doors) doorTo(d, v === "open"); renderDoorChips(); }
  else if (g === "count") VL.count = +v;
  else if (g === "damage") { VL.damage = +v; setVehicle(VL.damage); if (VL.scene !== "drive" && VL.scene !== "drop") startScene(); }
  else if (g === "light") { VL.light = v; setLight(v); }
}));
function renderDoorChips() {
  const el = $("doorChips"); el.innerHTML = "";
  for (const d of V.doors) { const c = document.createElement("button"); c.className = "chip"; c.textContent = { doorFL: "Front left", doorFR: "Front right", doorRL: "Rear left", doorRR: "Rear right" }[d.part] || d.part; c.setAttribute("aria-pressed", String(d.target === 1)); c.onclick = () => { doorTo(d, d.target !== 1); renderDoorChips(); }; el.appendChild(c); }
  if (V.G.hatch) { const c = document.createElement("button"); c.className = "chip"; c.textContent = "Roof hatch"; c.setAttribute("aria-pressed", String(!!VL.hatch)); c.onclick = () => { VL.hatch = !VL.hatch; renderDoorChips(); }; el.appendChild(c); }
}
$("restart").onclick = () => startScene();
$("pause").onclick = () => { VL.paused = !VL.paused; $("pause").textContent = VL.paused ? "Play" : "Pause"; };
$("getIn").onclick = getIn; $("getOut").onclick = getOut;
$("spin").onchange = e => { VL.spin = e.target.checked; };
$("refs").onchange = e => { VL.refs = e.target.checked; startScene(); };
$("slow").onchange = e => { VL.slow = e.target.checked; };
function updateInfo() {
  const m = V.model, d = m.dims || {};
  let vox = 0, tris = 0; V.root.traverse(o => { if (o.isMesh && o.geometry && o.geometry.attributes.position) tris += o.geometry.attributes.position.count / 3; });
  for (const p of m.parts) vox += p.set.map.size;
  const f = v => (v === undefined ? "–" : v.toFixed(2) + " m");
  $("info").innerHTML = [["Length", f(d.L)], ["Width", f(d.W)], ["Height", f(d.H)], ["Wheelbase", f(d.wheelBase)], ["Voxels (5 cm)", vox.toLocaleString()], ["Triangles", Math.round(tris).toLocaleString()], ["Seats", (m.seats || []).length + " (driver + 4)"], ["Parts", m.parts.length]]
    .map(([k, v]) => "<dt>" + k + "</dt><dd>" + v + "</dd>").join("");
}
const NOTES = [
  ["Colour", "Olive drab like the containers and canopies. Want a desert tan variant too?"],
  ["Turret", "The roof ring is empty and the 5th soldier stands in it. Should the gunner get a mounted MG (and fire from it later)?"],
  ["Seats", "Driver + front passenger + 2 rear + turret = 5, one full squad. OK, or should the driver be extra (6 aboard)?"],
  ["Suspension", "Fast mode is deliberately bouncy and cartoony. More, less, or about right?"],
  ["Airdrop", "Four canopies at the roof corners, dissolving 2.5 s after landing like the infantry ones. Same timing OK?"],
  ["Doors", "Front-hinged, swing out with a small overshoot. Should the rear be a tailgate instead of doors?"],
  ["Wreck", "Burnt shell with flat tyres and a missing door. Should wrecks stay as permanent obstacles in the street?"],
  ["Scale car", "The parked car is a stand-in box at the city sedan's exact size (4.75 × 1.85 × 1.45 m), not the city's voxel model."],
];
$("notes").innerHTML = NOTES.map(([k, v]) => "<li><b>" + k + ".</b> <span>" + v + "</span></li>").join("");

// ---------------------------------------------------------------- loop
function tick(dt) {
  if (VL.slow) dt *= 0.25;
  if (VL.paused) dt = 0;
  VL.t += dt;
  updateDoors(dt);
  if (V.G.hatch) V.G.hatch.rotation.x = (VL.hatch ? -1.9 : 0) * 1;   // hatch lid swings up
  if (VL.scene === "drop") updateDrop(dt);
  else if (VL.scene === "drive" && sim) updateDrive(dt);
  else if (VL.scene === "show" && VL.spin && !VL.paused) { V.outer.rotation.y += dt * 0.35; }
  if (VL.scene === "board" || VL.scene === "show") updateBoard(dt);
  else for (const s of seated) poseSeated(s);
  for (const a of refActors) { a.refT += dt; poseActor(a, a.refClip, a.refT, dt); }
}
function resize() { const w = stageEl.clientWidth, h = stageEl.clientHeight; renderer.setSize(w, h, false); camera.aspect = w / h; camera.updateProjectionMatrix(); }
window.addEventListener("resize", resize);
let lastFrameT = performance.now();
function loop() {
  const now = performance.now(), dt = Math.min(0.05, (now - lastFrameT) / 1000); lastFrameT = now;
  tick(dt);
  controls.update();
  const c = controls.target; key.position.set(c.x + 6, c.y + 10, c.z + 5); key.target.position.copy(c); fill.position.set(c.x - 6, c.y + 3, c.z - 5); lamp.position.set(c.x + 1.5, c.y + 2.5, c.z + 1.5);
  const span = Math.max(6, camera.position.distanceTo(c) * 0.7), sc = key.shadow.camera; sc.left = sc.bottom = -span; sc.right = sc.top = span; sc.near = 0.1; sc.far = 120; sc.updateProjectionMatrix();
  renderer.render(scene, camera);
  requestAnimationFrame(loop);
}
grid.visible = false;
resize(); setLight("neutral"); setVehicle(0); renderDoorChips(); startScene(); loop();
window.__veh = { VL, get V() { return V; }, setScene, getIn, getOut, tick, render: () => { controls.update(); renderer.render(scene, camera); }, ready: true };
