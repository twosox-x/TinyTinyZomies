// R20 #2 Runner zombies (PREVIEW ONLY, PENDING OWNER REVIEW): the runner variant beside the approved walker and a rifleman.
for (const m of RUNNER_MODELS) ALL[m.name] = m;
const RUNNER_CLIPS = buildRunnerClips(RUNNER_MODEL, ZOMBIES.walker);
const RUNNER_HEAR = 3.0;   // preview ring radius (m) for the walker; the runner's ring is RUNNER_SPEC.hearingMul x this
R20.scene({ id: "runner", label: "Runner zombies",
  controls: [
    { type: "seg", key: "runClip", label: "Runner clip", value: "sprint", options: [["sprint", "Sprint"], ["attack", "Attack"], ["death", "Death"], ["idle_twitch", "Idle"]] },
    { type: "seg", key: "runVariant", label: "Runner variant", value: "cycle", options: [...RUNNER_VARIANTS.map((v, i) => [i, v.label.split(" ").pop()]), ["cycle", "Cycle"]] },
    { type: "check", key: "runLineup", label: "Variants", text: "Show lineup of the 4 skin variants", value: true },
    { type: "check", key: "runCompare", label: "Speed", text: "Compare walker (run along the street)", value: false },
    { type: "check", key: "runRings", label: "Hearing radius", text: "Show rings (walker 1x / runner " + RUNNER_SPEC.hearingMul + "x)", value: true },
  ],
  enter() {
    streetSlab(8, 80);
    this.mains = RUNNER_MODELS.map(m => ownActor(makeActor(m.name, 0, 0, 0))); this.runner = this.mains[0];
    this.lineup = RUNNER_MODELS.map((m, i) => ownActor(makeActor(m.name, -0.75 + i * 1.5, -3.2, 0)));
    this.lineTags = RUNNER_VARIANTS.map(v => { const e = document.createElement("div"); e.className = "tag"; e.textContent = v.label + " " + v.skin; $("labels").appendChild(e); return e; });
    this.walker = ownActor(makeActor("zombie_walker", -1.3, 0, 0));
    this.soldier = ownActor(makeActor("rifleman_a", 1.3, 0, 0));
    this.rings = {};
    for (const [k, r, col] of [["walker", RUNNER_HEAR, "#9dff7a"], ["runner", RUNNER_HEAR * RUNNER_SPEC.hearingMul, "#ff5a3a"]]) {
      const m = new THREE.Mesh(new THREE.RingGeometry(r - 0.06, r + 0.06, 96), new THREE.MeshBasicMaterial({ color: new THREE.Color(col), transparent: true, opacity: 0.85, depthWrite: false }));
      m.rotation.x = -PI / 2; m.position.y = 0.03; m.renderOrder = 5; own(m);
      const tag = document.createElement("div"); tag.className = "tag"; tag.textContent = (k === "walker" ? "Walker hearing " : "Runner hearing ") + r.toFixed(1) + " m (preview)"; tag.style.borderColor = col; $("labels").appendChild(tag);
      this.rings[k] = { m, r, tag };
    }
    this.restart(); frameOn(this.runner.outer, 3.2); controls.target.y = 0.8;
  },
  restart() { this.t = 0; for (const a of this.mains) a.clip = null; },
  onChange(k) { if (k === "runCompare" && !R20.opt.runCompare) frameOn(this.runner.outer, 3.2), controls.target.y = 0.8; this.restart(); },
  update(dt) {
    this.t += dt; const t = this.t, C = RUNNER_CLIPS, o = R20.opt, W = this.walker, S = this.soldier;
    const vi = o.runVariant === "cycle" ? Math.floor(t / 3.6) % 4 : +o.runVariant, R = this.runner = this.mains[vi];
    this.mains.forEach((a, i) => { a.outer.visible = i === vi; });
    const lineOn = !!o.runLineup && !o.runCompare, st0 = $("stage"), v0 = new THREE.Vector3();
    this.lineup.forEach((a, i) => { a.outer.visible = lineOn; poseActor(a, C.idle_twitch, t + i * 0.7, dt);
      const e = this.lineTags[i]; e.style.display = lineOn ? "" : "none"; if (!lineOn) return;
      v0.set(a.outer.position.x, 1.95, a.outer.position.z).project(camera); e.style.display = v0.z > 1 ? "none" : "";
      e.style.left = ((v0.x + 1) / 2 * st0.clientWidth) + "px"; e.style.top = ((1 - v0.y) / 2 * st0.clientHeight - 22) + "px"; });
    const idle = CLIP["rifleman/idle"];
    if (o.runCompare) {   // both start together at z = -12; the runner covers 24 m while the walker covers 8 m, loop
      const per = 24 / RUNNER_SPEC.sprint, u = t % per;
      R.outer.position.set(0.9, 0, -12 + RUNNER_SPEC.sprint * u); R.outer.rotation.y = 0; poseActor(R, C.sprint, t, dt);
      W.outer.position.set(-0.9, 0, -12 + RUNNER_SPEC.walker * u); W.outer.rotation.y = 0; poseActor(W, C.walker_shamble, t, dt);
      S.outer.position.set(3.2, 0, 0); S.outer.rotation.y = -PI / 2; poseActor(S, idle, t, dt);
      const mid = (R.outer.position.z + W.outer.position.z) / 2;
      controls.target.set(0, 0.5, mid - 3); camera.position.set(-20, 16, mid - 3);   // side-on, content right of the panel
      say("compare: runner " + RUNNER_SPEC.sprint + " m/s vs walker " + RUNNER_SPEC.walker + " m/s (" + (RUNNER_SPEC.sprint / RUNNER_SPEC.walker).toFixed(1) + "x)");
    } else {
      const clip = C[o.runClip] || C.sprint;
      W.outer.position.set(-1.5, 0, -1.2); W.outer.rotation.y = 0; poseActor(W, C.walker_shamble, 0, dt);   // walker standing for scale (shamble frame 0)
      if (o.runClip === "attack") {   // runner lunges at the rifleman standing in front of it; replays every 2.2 s
        const tt = t % 2.2; R.outer.position.set(0, 0, -1.0); R.outer.rotation.y = 0; poseActor(R, clip, tt, dt);
        S.outer.position.set(0, 0, 0.75); S.outer.rotation.y = PI; poseActor(S, idle, t, dt);
      } else if (o.runClip === "death") {   // 2 sprint strides (travelling), then the death clip with its root motion; replays every 3.6 s
        const tt = t % 3.6, lead = 2 * C.sprint.duration;
        R.outer.rotation.y = 0;
        if (tt < lead) { R.outer.position.set(0, 0, -6.5 + RUNNER_SPEC.sprint * tt); poseActor(R, C.sprint, tt, dt); }
        else { R.outer.position.set(0, 0, -6.5 + RUNNER_SPEC.sprint * lead); poseActor(R, clip, tt - lead, dt); }
        S.outer.position.set(1.6, 0, 0); S.outer.rotation.y = -PI / 2; poseActor(S, idle, t, dt);
      } else {   // sprint / idle in place
        R.outer.position.set(0, 0, 0); R.outer.rotation.y = 0; poseActor(R, clip, t, dt);
        S.outer.position.set(1.5, 0, -1.2); S.outer.rotation.y = 0; poseActor(S, idle, t, dt);
      }
      say("runner " + RUNNER_VARIANTS[vi].label + " · " + o.runClip + " · " + clip.duration.toFixed(2) + " s " + (clip.loop ? "loop" : "one-shot"));
      if (R20.spin) { const c = controls.target, a = dt * 0.35, dx = camera.position.x - c.x, dz = camera.position.z - c.z; camera.position.x = c.x + dx * Math.cos(a) - dz * Math.sin(a); camera.position.z = c.z + dx * Math.sin(a) + dz * Math.cos(a); }
    }
    // hearing rings follow their zombie; HTML tags at the ring's near edge
    const st = $("stage"), w = st.clientWidth, h = st.clientHeight, v = new THREE.Vector3();
    for (const [k, a] of [["walker", W], ["runner", R]]) {
      const g = this.rings[k], on = !!o.runRings; g.m.visible = on; g.tag.style.display = on ? "" : "none"; if (!on) continue;
      g.m.position.x = a.outer.position.x; g.m.position.z = a.outer.position.z;
      v.set(a.outer.position.x + g.r * 0.71, 0.05, a.outer.position.z + g.r * 0.71).project(camera);
      if (v.z > 1) { g.tag.style.display = "none"; continue; }
      g.tag.style.left = ((v.x + 1) / 2 * w) + "px"; g.tag.style.top = ((1 - v.y) / 2 * h) + "px";
    }
  },
  info() {
    const vox = a => a && a.root.userData.info.voxels, C = RUNNER_CLIPS;
    return [["Speed", RUNNER_SPEC.sprint + " m/s sprint vs walker " + RUNNER_SPEC.walker + " m/s (" + (RUNNER_SPEC.sprint / RUNNER_SPEC.walker).toFixed(1) + "x, proposal)"],
      ["Hearing radius", RUNNER_SPEC.hearingMul + "x the walker's (proposal; rings are preview scale)"],
      ["Voxels", (vox(this.runner) || "-") + " (walker " + (vox(this.walker) || "-") + "), same 18 V body template, " + (V_M * 100).toFixed(1) + " cm voxels"],
      ["Variants", RUNNER_VARIANTS.map(v => v.label + " " + v.skin).join(" · ") + " (equal mix, proposal)"],
      ["Rarity", "1 in " + RUNNER_SPEC.rarity + " zombies (proposal)"],
      ["Clips", ["sprint", "attack", "death", "idle_twitch"].map(k => k + " " + C[k].duration.toFixed(2) + " s" + (C[k].loop ? " loop" : "")).join(" · ")],
      ["Walker clip", "shamble stand-in (the lab has no approved zombie clip), 1.10 s loop"]];
  },
  notes: [["Variant mix", "4 washed-out grey-brown skins (ash, clay, taupe, light grey), spawned in equal shares. Keep all 4, drop any, or weight them (e.g. mostly ash / taupe)?"],
          ["Variants", RUNNER_VARIANTS.map(v => v.label + " " + v.skin).join(" · ") + " (equal mix, proposal)"],
      ["Rarity", "Proposal 1 in 40 zombies (more at night?). Too rare / too common?"],
          ["Scream", "Should a runner scream when it spots you (alerting nearby walkers), so you hear it before you see it?"],
          ["Speed", "4.8 m/s is faster than a soldier's run (3.8 m/s): runners always catch a fleeing soldier. Keep that, or make them just slower than a running soldier?"]],
});
window.__runner = { seek(t) { const S = R20.cur; R20.paused = true; S.t = t; for (const a of [...S.mains, ...S.lineup, S.walker, S.soldier]) { a.prev = null; a.blend = 1; } S.update(0); }, cam(x, y, z, tx, ty, tz) { R20.spin = false; controls.target.set(tx, ty, tz); camera.position.set(x, y, z); }, set(k, v) { R20.opt[k] = v; R20.cur && R20.cur.onChange && R20.cur.onChange(k, v); } };
