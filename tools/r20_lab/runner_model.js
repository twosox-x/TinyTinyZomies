/* ---- R20 #2 Runner zombie (PREVIEW ONLY, PENDING OWNER REVIEW): model variants + clips. Renderer-free library code,
   evaluated in the military library scope (PAL, pal, makeSet, SLOTS, PIVOT, PARENT, SIDE, armCol, legRows, shoe, fk,
   solveLeg, gaitFoot, pelvisFor, posedMinY, ANIM_HZ, BODY_STRIDE, V_M). Same Zombie Lab v3 body template and voxel size as
   the approved drone / walker (which stay untouched). Owner R20 feedback: naked (plain mannequin-like voxel body, no
   anatomical detail), washed-out light grey-brown skin in 4 variants; lean and ragged: thin shins, rib / spine shading,
   bruises, wounds, torn skin, bare feet, glowing red eyes, open jaw, ragged hair. Clips use the lab's 44-float body frame. */
const RUNNER_SPEC = { sprint: 4.8, walker: 1.6, hearingMul: 1.8, rarity: 40 };   // m/s (walker = SimParams baseSpeed 1.6), proposal
const RUNNER_VARIANTS = [   // skin, shade (ribs / spine / soles), bruise, label
  { id: "a", label: "Ash grey-brown", skin: "#b3a999", shade: "#8f8576", bruise: "#7d6a68" },
  { id: "b", label: "Pale clay", skin: "#c2b6a4", shade: "#9d907d", bruise: "#8a6f69" },
  { id: "c", label: "Dusty taupe", skin: "#a39684", shade: "#807361", bruise: "#6f5c5a" },
  { id: "d", label: "Light grey", skin: "#bdb7ae", shade: "#96908a", bruise: "#7c6f72" },
];
function runnerSets(V) {
  const reg = (k, hex) => { const n = "z_runner_" + V.id + "_" + k; if (!(n in PAL)) pal(n, hex, 0); return n; };
  const t = { skin: reg("skin", V.skin), shade: reg("shade", V.shade), bruise: reg("bruise", V.bruise), wound: reg("wound", "#6e221e"), torn: reg("torn", "#94504a"),
              hair: reg("hair", "#2a241f"), mouth: reg("mouth", "#1a0c0e"), eye: reg("eye", "#ff3a26") };   // *_eye: emissive
  const Z = {};
  for (const slot of SLOTS) {
    const v = makeSet(1), s = SIDE[slot];
    if (slot === "head") {
      v.set(0, 14.5, 0, t.skin); v.box(-1, 1, 15.5, 17.5, -1, 1, t.skin);
      v.set(-1, 16.5, 1, t.eye); v.set(1, 16.5, 1, t.eye); v.set(0, 15.5, 1, t.mouth); v.set(0, 14.5, 1, t.mouth);   // gaping jaw
      v.box(-1, 1, 17.5, 17.5, -1, 0, t.hair); v.box(-1, 1, 17.5, 17.5, 1, 1, t.shade);                            // ragged hair, bare brow
      v.set(-1, 16.5, -1, t.hair); v.set(1, 16.5, -1, t.hair); v.set(1, 15.5, -1, t.hair); v.del(1, 17.5, -1);      // torn patch
      v.set(1, 15.5, 1, t.bruise);
    } else if (slot === "torso") {
      v.box(-2, 2, 10.5, 13.5, -1, 1, t.skin); v.box(-1, 1, 9.5, 9.5, -1, 1, t.skin); v.box(-2, 2, 8.5, 8.5, -1, 1, t.skin);   // narrow waist
      for (const y of [10.5, 12.5]) for (const x of [-2, -1, 1, 2]) v.set(x, y, 1, t.shade);                               // rib shading
      for (const y of [9.5, 10.5, 11.5, 12.5]) v.set(0, y, -1, t.shade);                                                    // spine
      v.set(1, 11.5, 1, t.torn); v.set(2, 11.5, 1, t.wound); v.set(-2, 13.5, 1, t.bruise); v.set(-1, 11.5, -1, t.torn); v.set(2, 12.5, -1, t.bruise);   // wounds, torn skin
      v.del(2, 10.5, -1); v.del(-2, 10.5, -1);                                                                               // gaunt flanks
    } else if (slot.startsWith("upperArm")) armCol(v, s, 13.5, [t.skin, t.skin, s > 0 ? t.wound : t.bruise, t.shade]);
    else if (slot.startsWith("forearm")) armCol(v, s, 9.5, [t.skin, s > 0 ? t.torn : t.skin, t.shade, t.skin]);
    else if (slot.startsWith("thigh")) legRows(v, s, 7.5, [t.skin, t.skin, s > 0 ? t.bruise : t.skin, t.shade]);
    else {   // thin shins (2 x 1 voxels) and bare feet with dirty soles / toes
      for (const [y, m] of [[3.5, t.skin], [2.5, s > 0 ? t.skin : t.torn], [1.5, t.skin]]) for (const x of [s, 2 * s]) v.set(x, y, 0, m);
      shoe(v, s, t.skin); v.set(s, 0.5, 1.5, t.shade); v.set(2 * s, 0.5, 1.5, t.shade); v.set(s, 0.5, -0.5, t.shade);
    }
    Z[slot] = v;
  }
  return { name: "zombie_runner_" + V.id, label: "Zombie: Runner " + V.label + " (R20 proposal)", kind: "infantry", cls: "zombie", unitM: V_M, variant: V,
           parts: SLOTS.map(s => ({ name: s, slot: s, parent: PARENT[s], set: Z[s], pivot: PIVOT[s], unitM: V_M, rigid: true })), sockets: [], poses: { rest: { rot: {} }, carry: { rot: {} } } };
}
// ---- clip authoring: S = { torso, head, pelvis (V, clip space), rootRot, legs: { L: { foot } | { thigh, shin } }, arms: { L: [upper, fore], R }, footL, footR, ground }
function runnerFrame(model, S) {
  const rot = { torso: S.torso.slice(), head: (S.head || [0, 0, 0]).slice() };
  const rootPos = (S.pelvis || [0, 0, 0]).slice(), rootRot = (S.rootRot || [0, 0, 0]).slice();
  const RT = mT(eulerMat(rootRot)), toBody = p => mvec(RT, vsub(p, rootPos));
  for (const side of ["L", "R"]) { const L = S.legs[side]; if (L.foot) solveLeg(rot, side, toBody(L.foot)); else { rot["thigh" + side] = L.thigh.slice(); rot["shin" + side] = L.shin.slice(); } }
  for (const side of ["L", "R"]) { const A = S.arms[side]; rot["upperArm" + side] = A[0].slice(); rot["forearm" + side] = A[1].slice(); }
  if (S.ground !== undefined) { const mn = posedMinY(model, rot, rootRot, rootPos, null, [0, 0, 0], false); rootPos[1] += S.ground >= 1 ? -mn : Math.max(0, -mn); }
  const out = new Array(BODY_STRIDE).fill(0);
  SLOTS.forEach((s, i) => { const r = rot[s] || [0, 0, 0]; out[i * 3] = r[0]; out[i * 3 + 1] = r[1]; out[i * 3 + 2] = r[2]; });
  out[30] = rootPos[0] * V_M; out[31] = rootPos[1] * V_M; out[32] = rootPos[2] * V_M; out[33] = rootRot[0]; out[34] = rootRot[1]; out[35] = rootRot[2];
  out[43] = (S.footL ? FLAG_FOOT_L : 0) | (S.footR ? FLAG_FOOT_R : 0);
  return out;
}
function bakeRunnerClip(model, c) {
  const n = c.loop ? Math.round(c.duration * ANIM_HZ) : Math.round(c.duration * ANIM_HZ) + 1;
  c.frames = n; c.body = [];
  for (let f = 0; f < n; f++) c.body.push(runnerFrame(model, c.gen(f / ANIM_HZ)));
  return c;
}
// arm helper: [upper, fore] for side s (+1 = L): swing (rad, - = forward), elbow bend (rad, - = forward), splay
const rArm = (s, swing, bend, splay) => [[swing, 0, s * (splay || 0.12)], [bend, 0, 0]];
function locoGen(o) {   // in-place gait (agent travels at o.speed along +Z), shared by the runner sprint and the walker shamble
  const half = o.speed * o.cycle * o.duty / 2 / V_M;
  const foot = u => gaitFoot(u, o.duty, half, o.lift, 0, 0.15);
  return t => {
    const u = t / o.cycle, fL = gaitFoot(u, o.duty, half, o.lift, 1.5, 0.15), fR = gaitFoot(u + 0.5, o.duty, half, o.lift, -1.5, 0.15);
    let py = 0; const K = 4;
    for (let k = -K; k <= K; k++) { const uu = u + k * 0.012; py += pelvisFor([gaitFoot(uu, o.duty, half, o.lift, 1.5, 0.15), gaitFoot(uu + 0.5, o.duty, half, o.lift, -1.5, 0.15)], o.hipMax); }
    py /= 2 * K + 1; void foot;
    const sw = Math.sin(u * Math.PI * 2), b = Math.cos(u * Math.PI * 4);
    return Object.assign({ pelvis: [0.3 * sw * o.sway, py, o.pelvisZ || 0], legs: { L: { foot: fL.p }, R: { foot: fR.p } }, footL: fL.planted, footR: fR.planted }, o.upper(u, sw, b));
  };
}
function buildRunnerClips(model, walkerModel) {
  const C = {};
  // sprint: 4.8 m/s, 0.54 s cycle (2 steps, stride 2.6 m), deep forward lean, wild asymmetric arm pump, head thrust forward
  C.sprint = bakeRunnerClip(model, { name: "runner/sprint", action: "sprint", duration: 0.54, loop: true, speed: RUNNER_SPEC.sprint,
    events: [{ t: 0, type: "footstep", foot: "L" }, { t: 0.27, type: "footstep", foot: "R" }],
    gen: locoGen({ speed: RUNNER_SPEC.sprint, cycle: 0.54, duty: 0.3, lift: 4.6, hipMax: 7.1, sway: 0.6, pelvisZ: 0.6,
      upper: (u, sw, b) => ({ torso: [0.62 + 0.05 * b, -0.16 * sw, 0.06 * sw], head: [-0.5 + 0.06 * b, 0.12 * sw, -0.05 * sw],
        arms: { L: rArm(1, 1.05 * sw - 0.15, -1.25 - 0.35 * Math.max(0, -sw), 0.22), R: rArm(-1, -1.25 * sw - 0.25, -1.0 - 0.5 * Math.max(0, sw), 0.3) } }) }) });
  // attack (1.0 s): crouch wind-up, lunge 0.45 m forward with both claws raking down, head bite at 0.5 s, recover low
  C.attack = bakeRunnerClip(model, { name: "runner/attack", action: "attack", duration: 1.0, loop: false, rootMotion: [0, 0, 0.45],
    events: [{ t: 0.5, type: "hit", note: "claw + bite connect (damage frame)" }],
    gen: t => {
      const wind = smooth(t / 0.25), lunge = smooth((t - 0.25) / 0.25), rec = smooth((t - 0.62) / 0.38);
      const z = 4.8 * lunge, dip = -0.8 * wind - 1.0 * lunge + 0.7 * rec;
      const rake = smooth((t - 0.4) / 0.2);
      const up = lerp(lerp(-0.4, 0.7, wind), lerp(-2.6, -1.0, rake), lunge), fore = lerp(-1.6, lerp(-0.4, -1.3, rake), lunge);
      return { pelvis: [0, dip, z], torso: [lerp(0.45, 0.25, wind) + 0.55 * lunge * (1 - 0.4 * rec), 0.12 * Math.sin(t * 9) * lunge, 0], head: [-0.55 + 0.45 * smooth((t - 0.45) / 0.08) * (1 - rec), 0, 0],
        legs: { L: { foot: [1.5, 1.6 * Math.sin(Math.PI * clamp01((t - 0.25) / 0.25)), 0.5 + 8.0 * lunge] }, R: { foot: [-1.5, 1.2 * Math.sin(Math.PI * rec), -1.0 + 1.5 * lunge + 2.5 * rec] } },
        footL: t < 0.25 || t > 0.5, footR: t < 0.62 || t > 0.99,
        arms: { L: rArm(1, up, fore, 0.35), R: rArm(-1, up - 0.25 * (1 - rake), fore, 0.35) } };
    } });
  // death (1.4 s): from a sprint stride the legs give out, pitches forward, hits the ground at 0.55 s, slides 1.6 m, ends face down
  C.death = bakeRunnerClip(model, { name: "runner/death", action: "death", duration: 1.4, loop: false, rootMotion: [0, 0, 2.2],
    events: [{ t: 0.55, type: "body_fall" }],
    gen: t => {
      const fall = smooth(t / 0.6), land = smooth((t - 0.5) / 0.25), settle = smooth((t - 0.85) / 0.5);
      const z = (RUNNER_SPEC.sprint * 0.55 * (1 - Math.exp(-t * 2.6)) / 0.55 / 2.6 * 1.0) / V_M;   // momentum decays (~1.75 m)
      const pitch = lerp(0.62, Math.PI / 2, fall) + 0.12 * Math.sin(Math.PI * clamp01((t - 0.55) / 0.3)) * (1 - settle);
      return { pelvis: [0, 0, z], rootRot: [pitch - 0.62 * (1 - fall), 0, 0.25 * land * (1 - 0.6 * settle)], torso: [0.62 * (1 - fall), 0, 0], ground: 1,
        head: [lerp(-0.5, -0.2, land), lerp(0, 1.1, settle), 0],
        legs: { L: { thigh: [lerp(-0.9, 0.15, fall), 0, 0.08], shin: [lerp(0.6, 1.6, land) - 1.1 * settle, 0, 0] }, R: { thigh: [lerp(0.7, 0.05, fall), 0, -0.12], shin: [lerp(1.4, 0.4, land) - 0.2 * settle, 0, 0] } },
        arms: { L: rArm(1, lerp(-0.6, -2.7, fall) + 0.4 * settle, lerp(-1.2, -0.2, land), lerp(0.2, 0.5, settle)), R: rArm(-1, lerp(-1.4, -2.9, fall) + 0.9 * settle, lerp(-1.0, -0.6, land), lerp(0.3, 0.2, settle)) } };
    } });
  // idle_twitch (2.4 s loop): hunched, weight rocking, sharp head / shoulder jerks (sniffing for prey)
  C.idle_twitch = bakeRunnerClip(model, { name: "runner/idle_twitch", action: "idle_twitch", duration: 2.4, loop: true,
    gen: t => {
      const w = Math.sin(t / 2.4 * Math.PI * 2), jerk = k => Math.exp(-Math.pow(((t - k) * 14), 2));
      const j1 = jerk(0.6), j2 = jerk(1.55), j3 = jerk(2.0);
      return { pelvis: [0.2 * w, -0.5, 0], torso: [0.5 + 0.03 * w + 0.12 * j2, 0.1 * w - 0.2 * j1, 0.08 * j3], head: [-0.45 - 0.25 * j2, 0.7 * j1 - 0.5 * j3, 0.35 * j1], ground: 1,
        legs: { L: { foot: [1.6, 0, 1.2] }, R: { foot: [-1.6, 0, -1.0] } }, footL: true, footR: true,
        arms: { L: rArm(1, -0.55 + 0.4 * j2, -0.7 - 0.5 * j1, 0.2), R: rArm(-1, -0.35 - 0.3 * j3, -0.9 + 0.4 * j2, 0.2) } };
    } });
  // comparison stand-in for the approved walker (the military lab carries no zombie clip): shamble at SimParams baseSpeed 1.6 m/s
  C.walker_shamble = bakeRunnerClip(walkerModel || model, { name: "walker/shamble (stand-in)", action: "shamble", duration: 1.1, loop: true, speed: RUNNER_SPEC.walker,
    gen: locoGen({ speed: RUNNER_SPEC.walker, cycle: 1.1, duty: 0.64, lift: 1.3, hipMax: 7.7, sway: 1.2,
      upper: (u, sw, b) => ({ torso: [0.14 + 0.02 * b, 0.1 * sw, 0.09 * sw], head: [0.05, -0.08 * sw, 0.18 + 0.05 * sw],
        arms: { L: rArm(1, -1.25 + 0.08 * sw, -0.2, 0.1), R: rArm(-1, -1.05 - 0.08 * sw, -0.35, 0.14) } }) }) });
  return C;
}
const RUNNER_MODELS = RUNNER_VARIANTS.map(runnerSets), RUNNER_MODEL = RUNNER_MODELS[0];
