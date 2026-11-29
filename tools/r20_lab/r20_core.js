// R20 Lab core (preview only, PENDING OWNER REVIEW): shared state, helpers and the scene registry. Evaluated after the
// approved military library + renderer and the approved vehicle library (same scope: scene, camera, controls, inst,
// makeActor, poseActor, actors, CLIP, setLight, cubeGeo, buildHumvee, makeHumveeSim, humveeDemoTrack, ...).
// A content module registers a scene: R20.scene({ id, label, controls, enter(), exit(), update(dt), info(), notes }).
//   controls: [{ type: "seg", key, label, options: [[value, text], ...], value }, { type: "buttons", label, buttons: [[id, text, fn]] },
//              { type: "check", key, label, value }]  -> values land in R20.opt[key]; onChange(key, value) is called.
const R20 = { scenes: [], cur: null, opt: {}, light: "neutral", slow: false, paused: false, spin: true, t: 0 };
const PI = Math.PI;
const $ = id => document.getElementById(id);
const say = s => { const e = $("status"); if (e) e.textContent = s; };
R20.scene = def => { R20.scenes.push(def); for (const c of def.controls || []) if (c.key !== undefined && !(c.key in R20.opt)) R20.opt[c.key] = c.value; };
const tmpObjs = [];   // scene objects owned by the current content scene (cleared on scene change)
function own(o) { scene.add(o); tmpObjs.push(o); return o; }
function clearOwned() { for (const o of tmpObjs) if (o.parent) o.parent.remove(o); tmpObjs.length = 0; }
const ownedActors = [];
function ownActor(a) { ownedActors.push(a); return a; }
function clearActors() { for (const a of ownedActors) { if (a.outer.parent) a.outer.parent.remove(a.outer); const i = actors.indexOf(a); if (i >= 0) actors.splice(i, 1); } ownedActors.length = 0; }
function frameOn(obj, mul) { const b = new THREE.Box3().setFromObject(obj); const c = b.getCenter(new THREE.Vector3()), r = b.getSize(new THREE.Vector3()).length() * mul; controls.target.copy(c); camera.position.set(c.x + r * 0.9, c.y + r * 0.55, c.z + r * 0.95); }
const matC = (c, rough) => new THREE.MeshStandardMaterial({ color: new THREE.Color(c).convertSRGBToLinear(), roughness: rough === undefined ? 1 : rough, flatShading: true });
function boxMesh(x, y, z, sx, sy, sz, m, parent) { const b = new THREE.Mesh(cubeGeo, m); b.scale.set(sx, sy, sz); b.position.set(x, y, z); b.castShadow = b.receiveShadow = true; (parent || scene).add(b); if (!parent) tmpObjs.push(b); return b; }
// street-level slab (asphalt + kerbs) like the game's city, 12.5 cm voxel steps
function streetSlab(w, l) { const g = new THREE.Group(); boxMesh(0, 0.005, 0, w, 0.02, l, matC("#4a4a46"), g); /* top 1.5 cm above the ground plane (no z-fighting) */ boxMesh(w / 2 + 1.5, 0.075, 0, 3, 0.15, l, matC("#9a978d"), g); boxMesh(-w / 2 - 1.5, 0.075, 0, 3, 0.15, l, matC("#9a978d"), g); return own(g); }
// parked city car stand-in (city sedan dimensions, 12.5 cm voxels), as in the approved Vehicle Lab
const SEDAN = { L: 4.75, W: 1.85, H: 1.45 };
function cityCarStandIn(col) {
  const g = new THREE.Group(), VS = 0.125, q = v => Math.round(v / VS) * VS;
  const paint = matC(col || "#8a9aa8", 0.6), dark = matC("#1d1f22", 0.9), glass = new THREE.MeshStandardMaterial({ color: new THREE.Color("#27333d").convertSRGBToLinear(), roughness: 0.2, metalness: 0.3 });
  boxMesh(0, q(0.55), 0, q(SEDAN.W), q(0.5), q(SEDAN.L), paint, g); boxMesh(0, q(1.05), q(-0.15), q(SEDAN.W - 0.15), q(0.45), q(2.4), glass, g);
  boxMesh(0, q(1.3), q(-0.2), q(SEDAN.W - 0.25), q(0.12), q(1.9), paint, g);
  for (const x of [-1, 1]) for (const z of [-1, 1]) boxMesh(x * q(SEDAN.W / 2 - 0.12), 0.33, z * q(1.45), 0.25, 0.625, 0.625, dark, g);
  return g;
}
// ---- vehicle instance with a body rig (copied from the approved Vehicle Lab page: same parts, same transforms)
const CG_Y = 0.85;
function registerVehicleModel(name, m) {   // library model (pivots in metres, sets relative to pivots) -> lab model
  const parts = m.parts.map(p => Object.assign({}, p, { pivot: p.pivot.map(v => v / p.unitM), weaponSpace: true }));
  ALL[name] = Object.assign({}, m, { name, parts, kind: m.kind || "vehicle", sockets: m.sockets || [] });
  return ALL[name];
}
function makeVehicleInst(name) {
  const outer = new THREE.Group(), r = inst(name);
  const G = r.userData.groups, rig = new THREE.Group();
  rig.position.set(0, CG_Y, 0); outer.add(rig); outer.add(r);
  r.userData.markers.forEach(m => m.visible = false);
  const wheelNames = Object.keys(G).filter(n => /^wheel/.test(n));
  for (const [n, g] of Object.entries(G)) {
    if (g.parent !== r || wheelNames.includes(n)) continue;
    const p = g.position.clone(); rig.add(g); g.position.set(p.x, p.y - CG_Y, p.z);
  }
  const wheels = wheelNames.map(n => ({ n, g: G[n], base: G[n].position.clone() }));
  const doors = (ALL[name].doors || []).map(d => Object.assign({ cur: 0, target: 0, since: 99 }, d));
  own(outer);
  return { outer, root: r, rig, G, wheels, doors, model: ALL[name],
    setBody(heave, pitch, roll) { rig.position.y = CG_Y + heave; rig.rotation.set(-pitch, 0, roll, "YXZ"); },
    door(part, open) { const d = doors.find(x => x.part === part); if (!d || d.jammed || d.missing) return; if (d.target !== (open ? 1 : 0)) { d.target = open ? 1 : 0; d.since = 0; } },
    update(dt) { for (const d of doors) { d.since += dt; const amp = Math.abs(d.openAngle || 0), a = amp ? doorAngle(d.since, d.target === 1, amp) : 0; const g = G[d.part]; if (g) g.rotation.y = Math.sign(d.openAngle || 0) * a; } } };
}
