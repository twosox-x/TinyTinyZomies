// R20 Lab: GUN HUMVEE scene (preview, pending owner review). The approved Humvee + roof MG turret (gun_humvee_model.js).
// Crew: driver = engineer (gets out, repairs, clears cars), gunner = MG soldier standing in the turret (traverses with it).
// Modes: Viewer (turntable, turret sweep + bursts), Drive & fire (approved suspension sim on the demo street, the turret
// tracks zombies and fires on the move), Crew (driver gets out, repairs the damaged Humvee: damaged -> clean, gets back in),
// Destroyed (wreck burns, the crew bails out and forms a hybrid squad: 1 MG + 1 engineer).
[0, 1, 2].forEach(d => registerVehicleModel("gun_humvee_" + d, buildGunHumvee({ damage: d })));
const GHS = { v: null, gunner: null, driver: null, zombies: [], tracers: [], flashes: [], sim: null, driveT: 0, fireT: 0, burst: 0, aim: 0, aimPitch: 0, crewT: 0, repair: 0, damage: 0, wreckT: 0, smoke: [], hud: null };
const GH_MODES = [["view", "Viewer"], ["drive", "Drive & fire"], ["crew", "Driver: repair"], ["wreck", "Destroyed"]];
const ghTracerMat = new THREE.MeshBasicMaterial({ color: 0xffd27a });
const ghFlashMat = new THREE.MeshBasicMaterial({ color: 0xffe2a0, transparent: true, opacity: 0.95 });
const ghSmokeMat = new THREE.MeshStandardMaterial({ color: 0x2b2a28, roughness: 1, transparent: true, opacity: 0.55, flatShading: true });
const ghFireMat = new THREE.MeshBasicMaterial({ color: 0xff7a1e });
const ghSparkMat = new THREE.MeshBasicMaterial({ color: 0xfff0b0 });
let ghLight = null;

function ghVehicle(dmg) {
  if (GHS.v) { GHS.v.outer.parent && GHS.v.outer.parent.remove(GHS.v.outer); }
  GHS.damage = dmg;
  const v = makeVehicleInst("gun_humvee_" + dmg); GHS.v = v;
  if (v.G.crew) v.G.crew.visible = !GHS.gunner || GHS.gunner.inTurret !== false;
  return v;
}
function ghSeatGunner() {   // owner R20: aboard, the gunner is the turret's own crew figure (no soldier actor, no second weapon)
  const a = GHS.gunner;
  if (a && a.outer.parent) a.outer.parent.remove(a.outer);
  if (a) a.inTurret = true;
  if (GHS.v && GHS.v.G.crew) GHS.v.G.crew.visible = true;
}
function ghUnseat(a, x, z, h) {
  if (a.outer.parent) a.outer.parent.remove(a.outer); scene.add(a.outer); a.outer.position.set(x, 0, z); a.outer.rotation.set(0, h || 0, 0);
  if (a === GHS.gunner) { a.inTurret = false; if (GHS.v && GHS.v.G.crew) GHS.v.G.crew.visible = false; }
}
function ghZombies(spots) {
  for (const z of GHS.zombies) { if (z.a.outer.parent) z.a.outer.parent.remove(z.a.outer); const i = actors.indexOf(z.a); if (i >= 0) actors.splice(i, 1); }
  GHS.zombies = spots.map(([x, z, h], k) => { const a = ownActor(makeActor(k % 2 ? "zombie_drone" : "zombie_walker", x, z, h)); return { a, x, z, hp: 3, dead: 0, fall: 0 }; });
}
function ghMuzzleWorld(out) { const m = GHS.v.model.turret.muzzle; out.set(m[0], m[1], m[2]); GHS.v.G.gun.localToWorld(out); return out; }
const ghV1 = new THREE.Vector3(), ghV2 = new THREE.Vector3(), ghV3 = new THREE.Vector3();
function ghAimAt(target, dt) {   // turret yaw + gun pitch toward a world point (rate limited, like a hand-traversed ring)
  const T = GHS.v.G.turret; T.parent.updateWorldMatrix(true, false);
  ghV1.copy(target); T.parent.worldToLocal(ghV1); const p = T.position;
  const want = Math.atan2(ghV1.x - p.x, ghV1.z - p.z), dist = Math.hypot(ghV1.x - p.x, ghV1.z - p.z);
  let d = want - GHS.aim; while (d > PI) d -= 2 * PI; while (d < -PI) d += 2 * PI;
  GHS.aim += Math.max(-dt * 2.2, Math.min(dt * 2.2, d));
  const wantP = -Math.atan2(ghV1.y - (p.y + 0.45), Math.max(1, dist));
  GHS.aimPitch += (Math.max(-0.35, Math.min(0.18, wantP)) - GHS.aimPitch) * Math.min(1, dt * 6);
  return Math.abs(d) < 0.08;
}
function ghApplyAim(recoil) {
  const G = GHS.v.G; G.turret.rotation.y = GHS.aim; G.gun.rotation.x = GHS.aimPitch; G.gun.position.z = G.gun.userData.z0 === undefined ? (G.gun.userData.z0 = G.gun.position.z) : G.gun.userData.z0 - recoil * 0.04;
}
function ghFire(dt, target) {   // bursts of 6-8 rounds at ~500 rpm; every 4th round a tracer; muzzle flash + light
  GHS.fireT -= dt;
  if (GHS.fireT > 0) return 0;
  if (GHS.burst <= 0) { GHS.burst = 6 + Math.floor(Math.random() * 3); GHS.fireT = 0; }
  GHS.burst--; GHS.fireT = GHS.burst > 0 ? 60 / 500 : 0.7 + Math.random() * 0.5;
  ghMuzzleWorld(ghV2);
  const f = new THREE.Mesh(cubeGeo, ghFlashMat); f.scale.set(0.22, 0.22, 0.34); f.position.copy(ghV2); scene.add(f); GHS.flashes.push({ m: f, t: 0 });
  if (ghLight) { ghLight.position.copy(ghV2); ghLight.intensity = 3.5; }
  if (target) {
    const tr = new THREE.Mesh(cubeGeo, ghTracerMat); tr.scale.set(0.05, 0.05, 1.4); scene.add(tr);
    const to = ghV3.copy(target).add(new THREE.Vector3((Math.random() - 0.5) * 0.5, (Math.random() - 0.3) * 0.5, (Math.random() - 0.5) * 0.5));
    GHS.tracers.push({ m: tr, a: ghV2.clone(), b: to.clone(), t: 0, len: ghV2.distanceTo(to) });
  }
  return 1;
}
function ghUpdateFx(dt) {
  for (const f of GHS.flashes.slice()) { f.t += dt; f.m.scale.multiplyScalar(0.8); if (f.t > 0.05) { scene.remove(f.m); GHS.flashes.splice(GHS.flashes.indexOf(f), 1); } }
  if (ghLight) ghLight.intensity = Math.max(0, ghLight.intensity - dt * 40);
  for (const t of GHS.tracers.slice()) {
    t.t += dt; const k = Math.min(1, t.t * 260 / Math.max(1, t.len));
    t.m.position.lerpVectors(t.a, t.b, k); t.m.lookAt(t.b);
    if (k >= 1) { scene.remove(t.m); GHS.tracers.splice(GHS.tracers.indexOf(t), 1); }
  }
  for (const s of GHS.smoke.slice()) {
    s.t += dt; s.m.position.y += dt * s.vy; s.m.position.x += dt * s.vx; s.m.scale.multiplyScalar(1 + dt * 0.5);
    if (s.t > s.life) { scene.remove(s.m); GHS.smoke.splice(GHS.smoke.indexOf(s), 1); }
  }
}
function ghPuff(p, mat, size, vy, life) { const m = new THREE.Mesh(cubeGeo, mat); m.scale.setScalar(size); m.position.copy(p); m.rotation.set(Math.random(), Math.random(), Math.random()); scene.add(m); GHS.smoke.push({ m, t: 0, vy, vx: (Math.random() - 0.5) * 0.4, life }); }
function ghZombieHit(z) {
  z.hp--; if (z.hp > 0 || z.dead) return;
  z.dead = 1;
  ghV1.set(z.a.outer.position.x, 1, z.a.outer.position.z);
  for (let k = 0; k < 4; k++) ghPuff(ghV1, new THREE.MeshBasicMaterial({ color: 0x5a1712 }), 0.12, 0.6, 0.4);
}
function ghUpdateZombies(dt, chase) {
  for (const z of GHS.zombies) {
    if (z.dead) { z.fall = Math.min(1, z.fall + dt * 3); z.a.outer.rotation.x = -z.fall * PI / 2; z.a.outer.position.y = z.fall * 0.15; continue; }
    if (chase) { const p = z.a.outer.position, q = GHS.v.outer.position, dx = q.x - p.x, dz = q.z - p.z, d = Math.hypot(dx, dz);
      if (d > 4) { p.x += dx / d * dt * 1.1; p.z += dz / d * dt * 1.1; } z.a.outer.rotation.y = Math.atan2(dx, dz); }
    z.a.outer.rotation.z = Math.sin(R20.t * 3 + z.x) * 0.06;
  }
}
function ghNearestZombie(maxD) {
  let best = null, bd = maxD;
  for (const z of GHS.zombies) { if (z.dead) continue; const d = z.a.outer.position.distanceTo(GHS.v.outer.position); if (d < bd) { bd = d; best = z; } }
  return best;
}
// ---------------------------------------------------------------- scene
function ghEnter() {
  const mode = R20.opt.ghMode;
  ghLight = own(new THREE.PointLight(0xffc070, 0, 9, 2));
  GHS.zombies = []; GHS.tracers = []; GHS.flashes = []; GHS.smoke = []; GHS.aim = 0; GHS.aimPitch = 0; GHS.repair = 0; GHS.crewT = 0; GHS.wreckT = 0; GHS.burst = 0; GHS.fireT = 0.5;
  GHS.v = null; GHS.gunner = null; GHS.driver = null;
  const dmg = mode === "crew" ? 1 : mode === "wreck" ? 0 : 0;
  const v = ghVehicle(dmg);
  GHS.gunner = ownActor(makeActor("mg_a", 0, 0, 0)); ghSeatGunner();
  GHS.driver = ownActor(makeActor("engineer_a", 0, 0, 0)); GHS.driver.outer.visible = false;   // aboard: hidden (as the approved Humvee)
  GHS.driver.aboard = true;
  if (mode === "view") {
    streetSlab(9, 24);
    const car = own(cityCarStandIn()); car.position.set(-3.8, 0, 1);
    ghZombies([[3, 9, PI], [-2, 11, PI], [5, -8, 0]]);
    frameOn(v.outer, 1.7); controls.target.y += 0.6;
    say("Gun Humvee: the approved Humvee + roof turret with a heavy MG. Crew of two, no passengers. The turret sweeps and fires bursts.");
  } else if (mode === "drive") {
    const track = humveeDemoTrack(); GHS.track = track;
    streetSlab(10, 140).position.z = 40;
    GHS.sim = makeHumveeSim({ wheelBase: v.model.dims.wheelBase, track: v.model.dims.track, wheelRadius: v.model.dims.wheelRadius || 0.45 });
    GHS.driveT = undefined;
    const sp = []; for (let k = 0; k < 14; k++) sp.push([(k % 2 ? 6 : -6) + Math.sin(k) * 1.5, 8 + k * 6, PI]); ghZombies(sp);
    camera.position.set(9, 6, -9); controls.target.set(0, 1, 0);
    say("Drive & fire: the gunner tracks the nearest zombie and fires bursts while the Humvee drives (approved suspension sim).");
  } else if (mode === "crew") {
    streetSlab(9, 24);
    frameOn(v.outer, 1.5);
    say("Driver (engineer): gets out, repairs the damaged Humvee with the hammer (damaged -> clean), climbs back in. The gunner stays in the turret.");
  } else if (mode === "wreck") {
    streetSlab(9, 24);
    ghZombies([[6, 7, -2.3], [-5, 8, 2.4], [7, -6, -1]]);
    frameOn(v.outer, 1.6);
    say("Destroyed: the Humvee is knocked out, the turret jams, the crew bails out and fights on as a hybrid squad (1 MG + 1 engineer).");
  }
}
function ghExit() { for (const t of GHS.tracers) scene.remove(t.m); for (const f of GHS.flashes) scene.remove(f.m); for (const s of GHS.smoke) scene.remove(s.m); GHS.tracers = []; GHS.flashes = []; GHS.smoke = []; if (GHS.v) GHS.v.outer.parent && GHS.v.outer.parent.remove(GHS.v.outer); GHS.v = null; $("labels").innerHTML = ""; }
function ghPoseGunner(dt, firing) {
  const a = GHS.gunner; if (!a) return;
  const clip = null;   // in the turret the crew figure is part of the model; out of it, the scene poses the soldier
  if (clip) poseActor(a, clip, R20.t, dt);
}
function ghUpdate(dt) {
  const mode = R20.opt.ghMode, v = GHS.v; if (!v) return;
  v.update(dt);
  let firing = false, target = null;
  if (mode === "view") {
    if (R20.spin) v.outer.rotation.y += dt * 0.25;
    if (R20.opt.ghTurret === "sweep") { GHS.aim = Math.sin(R20.t * 0.6) * 1.6; GHS.aimPitch = -0.08 + Math.sin(R20.t * 0.9) * 0.08; }
    else { const z = ghNearestZombie(40); if (z) { target = ghV1.set(z.a.outer.position.x, 1.1, z.a.outer.position.z).clone(); ghAimAt(target, dt); } }
    if (R20.opt.ghFire) { ghMuzzleWorld(ghV2); const fwd = new THREE.Vector3(0, 0, 30); v.G.gun.localToWorld(fwd); firing = ghFire(dt, target || fwd) > 0 || GHS.burst > 0; }
    ghUpdateZombies(dt, false);
  } else if (mode === "drive") {
    const sim = GHS.sim, track = GHS.track;
    if (GHS.driveT === undefined || GHS.driveT > (track.loopLength || 22)) { GHS.driveT = 0; track.reset && track.reset(); sim.reset(track.start ? track.start.pos : [0, 0, 0], track.start ? track.start.yaw : 0, track.groundHeight);
      for (const z of GHS.zombies) { z.dead = 0; z.hp = 3; z.fall = 0; z.a.outer.rotation.set(0, PI, 0); z.a.outer.position.y = 0; } }
    GHS.driveT += dt;
    sim.step(dt, track.script(GHS.driveT, sim), "fast", track.groundHeight);
    v.outer.position.set(sim.pos[0], sim.pos[1], sim.pos[2]); v.outer.rotation.y = sim.yaw; v.setBody(sim.body.heave, sim.body.pitch, sim.body.roll);
    sim.wheels.forEach((w, i) => { const W = v.wheels[i]; if (!W) return; W.g.position.y = w.centerY - sim.pos[1]; W.g.rotation.set(w.spin, w.steer || 0, 0, "YXZ"); });
    const z = ghNearestZombie(26);
    if (z) { target = new THREE.Vector3(z.a.outer.position.x, 1.1, z.a.outer.position.z); const onTarget = ghAimAt(target, dt);
      if (onTarget && R20.opt.ghFire) { const shot = ghFire(dt, target); firing = true; if (shot && Math.random() < 0.45) ghZombieHit(z); } }
    ghUpdateZombies(dt, false);
    const p = v.outer.position, fwd = new THREE.Vector3(Math.sin(sim.yaw), 0, Math.cos(sim.yaw));
    camera.position.lerp(new THREE.Vector3(p.x - fwd.x * 9 + 6, 5, p.z - fwd.z * 9 + 3), 0.05); controls.target.lerp(new THREE.Vector3(p.x, 1.4, p.z), 0.15);
  } else if (mode === "crew") {
    GHS.crewT += dt; const T = GHS.crewT, d = GHS.driver, door = v.doors.find(x => x.part === "doorFL");
    GHS.aim = Math.sin(R20.t * 0.4) * 1.2;   // the gunner keeps watch while the driver works
    if (T < 0.6) { v.door("doorFL", true); }
    else if (T < 2.2) { if (d.aboard) { ghUnseat(d, door.entry[0], door.entry[2], PI / 2); d.aboard = false; d.outer.visible = true; } const k = (T - 0.6) / 1.6; d.outer.position.set(door.entry[0] + k * 0.6, 0, door.entry[2] + k * 2.0); d.outer.rotation.y = 0.3; poseActor(d, CLIP["engineer/walk"], T, dt); if (T > 1.2) v.door("doorFL", false); }
    else if (T < 8.5) { d.outer.position.set(1.65, 0, 2.6); d.outer.rotation.y = -PI * 0.75; poseActor(d, CLIP["engineer/build_hammer"], T - 2.2, dt); GHS.repair = Math.min(1, (T - 2.2) / 6);
      if (Math.random() < dt * 6) { ghV1.set(1.1 + Math.random() * 0.4, 0.8 + Math.random() * 0.4, 2.2 + Math.random() * 0.3); v.outer.localToWorld(ghV1); ghPuff(ghV1, ghSparkMat, 0.04, 1.2, 0.25); }
      if (GHS.repair >= 1 && GHS.damage !== 0) { const keep = { aim: GHS.aim }; ghVehicle(0); GHS.aim = keep.aim; ghSeatGunner(); } }
    else if (T < 10.2) { const k = (T - 8.5) / 1.7; d.outer.position.set(1.65 - k * 0.0 + (door.entry[0] - 1.65) * k, 0, 2.6 + (door.entry[2] - 2.6) * k); d.outer.rotation.y = PI * (1 - k * 0.5); poseActor(d, CLIP["engineer/walk"], T, dt); v.door("doorFL", true); }
    else if (T < 11) { d.outer.visible = false; d.aboard = true; v.door("doorFL", false); }
    else if (T > 12.5) { GHS.crewT = 0; GHS.repair = 0; ghVehicle(1); ghSeatGunner(); }
    ghLabels([[d, d.aboard ? "" : "Driver (engineer) · " + (GHS.repair < 1 ? "repairing " + Math.round(GHS.repair * 100) + "%" : "done")]]);
  } else if (mode === "wreck") {
    GHS.wreckT += dt; const T = GHS.wreckT;
    if (T > 0.4 && GHS.damage !== 2) { ghVehicle(2); ghSeatGunner(); ghV1.set(0, 1.2, 0.5); v.outer.localToWorld(ghV1); for (let k = 0; k < 14; k++) ghPuff(ghV1, k % 2 ? ghFireMat : ghSmokeMat, 0.5 + Math.random() * 0.5, 2 + Math.random() * 2, 0.8); }
    const W = GHS.v;
    if (GHS.damage === 2) {   // burning wreck: smoke column + licking flames
      if (Math.random() < dt * 8) { ghV1.set((Math.random() - 0.5) * 1.2, 1.9, (Math.random() - 0.5) * 2.5); W.outer.localToWorld(ghV1); ghPuff(ghV1, ghSmokeMat, 0.4 + Math.random() * 0.4, 1.6, 3.5); }
      if (Math.random() < dt * 10) { ghV1.set((Math.random() - 0.5) * 1.4, 1.2, 1.4 + Math.random()); W.outer.localToWorld(ghV1); ghPuff(ghV1, ghFireMat, 0.18 + Math.random() * 0.15, 1.4, 0.4); }
      if (ghLight) { ghLight.position.set(W.outer.position.x, 2, W.outer.position.z + 1); ghLight.intensity = 2.2 + Math.sin(R20.t * 23) * 0.6; ghLight.distance = 10; }
    }
    const g = GHS.gunner, d = GHS.driver;
    if (T > 1.2 && g.inTurret) { ghUnseat(g, -0.6, -0.6, PI); }
    if (T > 1.2 && d.aboard) { ghUnseat(d, 1.6, 0.3, PI / 2); d.aboard = false; d.outer.visible = true; }
    if (T > 1.2) {   // bail out, then form up 5 m from the wreck and face the zombies
      const k = Math.min(1, (T - 1.2) / 2.4);
      g.outer.position.set(-0.6 - k * 4.4, 0, -0.6 + k * 3.2); d.outer.position.set(1.6 + k * 1.2, 0, 0.3 + k * 4.0);
      g.outer.rotation.y = k < 1 ? -0.9 : 0.1; d.outer.rotation.y = k < 1 ? 0.3 : -0.2;
      poseActor(g, k < 1 ? CLIP["mg/run"] : (Math.sin(T * 1.3) > 0 ? CLIP["mg/fire"] : CLIP["mg/aim"]), T, dt);
      poseActor(d, k < 1 ? CLIP["engineer/run"] : CLIP["engineer/aim"], T, dt);
      ghLabels(k >= 1 ? [[g, "Hybrid squad · 1 MG + 1 engineer"]] : []);
    }
    if (T > 14) { R20.t = 0; ghExit(); ghEnter(); }
    ghUpdateZombies(dt, T > 1.5);
  }
  ghApplyAim(firing && GHS.fireT > 0.08 ? 1 : 0);
  ghPoseGunner(dt, firing);
  ghUpdateFx(dt);
}
// HTML labels above actors (screen-projected each frame)
function ghLabels(list) {
  const box = $("labels"); if (!box) return;
  box.innerHTML = "";
  for (const [a, text] of list) {
    if (!text) continue;
    a.outer.updateWorldMatrix(true, false); ghV3.set(0, 2.3, 0); a.outer.localToWorld(ghV3); ghV3.project(camera);
    const el = document.createElement("div"); el.className = "lbl"; el.textContent = text;
    el.style.cssText = "position:absolute;transform:translate(-50%,-100%);left:" + ((ghV3.x * 0.5 + 0.5) * stageEl.clientWidth) + "px;top:" + ((-ghV3.y * 0.5 + 0.5) * stageEl.clientHeight) + "px;font:600 12px Archivo,sans-serif;color:#f1ead8;text-shadow:0 1px 2px #000;white-space:nowrap;pointer-events:none";
    box.appendChild(el);
  }
}
R20.scene({
  id: "gun", label: "Gun Humvee",
  controls: [
    { type: "seg", key: "ghMode", label: "Scene", options: GH_MODES, value: "view" },
    { type: "seg", key: "ghTurret", label: "Turret (viewer)", options: [["track", "Track zombies"], ["sweep", "Sweep"]], value: "track" },
    { type: "check", key: "ghFire", text: "Fire (bursts, tracers every 4th round)", value: true },
  ],
  onChange(k) { if (k === "ghMode") { ghExit(); clearOwned(); clearActors(); R20.t = 0; ghEnter(); } },
  enter: ghEnter, exit: ghExit, update: ghUpdate, liveInfo: true,
  info() {
    const m = GHS.v ? GHS.v.model : null; let vox = 0; if (m) for (const p of m.parts) vox += p.set.map.size;
    return [["Base", "approved Humvee (unchanged)"], ["Added", "turret ring + 3-sided shield + heavy MG"], ["Crew", "2: driver (engineer) + gunner (MG)"], ["Passengers", "none"],
            ["Turret traverse", "360°, ~125°/s"], ["MG elevation", "−10° … +20°"], ["Rate of fire", "~500 rpm, bursts of 6–8"], ["Height (turret)", m ? m.dims.Hturret.toFixed(2) + " m" : "–"], ["Voxels (5 cm)", vox.toLocaleString()]];
  },
  notes: [
    ["Shield", "3-sided tan armour shield with a vision block, ammo can on the left. Keep it, or a lower open ring mount?"],
    ["Gunner", "In the turret the gunner is part of the vehicle model (soldier voxel size, hands on the MG grips), not the full soldier with his own weapon; he becomes the MG soldier again when the crew bails out."],
    ["Repair", "The driver (engineer) repairs with the hammer clip at the front wheel; damaged → clean after ~6 s here (in game: the repair rate)."],
    ["Destroyed", "The wreck burns, the crew bails out as a 2-man hybrid squad (MG + engineer) and keeps fighting. Should the hybrid squad be able to board a new Humvee?"],
  ],
});
