# Round 20 content: APPROVED preview (owner, 2026-11-29)

The owner approved the R20 Lab preview ("Okay, amazing"). Next step: in-game implementation, planned by the main session.

- Preview: https://claude.ai/artifact/NMQiJeMgnQgYoXQHYUydiH (version 3). Local copy: `docs/previews/r20/r20_lab.html`.
- Sources: `tools/r20_lab/` on branch `sessionE/r20-preview` (approved at 889e93f). The page is built with
  `node tools/r20_lab/build_page.mjs` from the approved military library + renderer and the approved vehicle library, both
  copied verbatim, plus the R20 modules below.
- Spec: `docs/R20_CONTENT_SPEC.md`.
- Owner review history (v1 → v3):
  - **Gun Humvee:** the gunner is the approved MG soldier model, not an invented figure; one gunner, not two.
  - **Runners:** naked, with washed-out grey-brown skin variants.
  - **Bomber:** at unit scale, with a faceted hull, a real cockpit and technical engines.
  - **Explosions and fire:** must look like the game's own, so they are ports of the engine FX.

Numbers marked *proposal* were shown in the preview's "Questions for you" panel. The owner approved the preview without
changing them, so they are the starting values, still tunable in `config/balance.json`.

## 1. Gun Humvee
Library: `tools/r20_lab/gun_humvee_model.js`, `buildGunHumvee({ damage })`. Scene: `gun_humvee_scene.js`.

### Model
- The approved Humvee is reused unchanged (`buildHumvee`): body, doors, wheels, arms, damage 0 / 1 / 2.
- The roof hatch part is removed.
- Two parts are added:
  - **`turret`** (parent `body`): pivot at the ring centre on the roof (cells `[0, ROOF+1, HATCH.z]`, 5 cm prop
    voxels). It holds:
    - the ring (same style as the approved ring)
    - a 3-sided tan armour shield with a vision block and a gun slot
    - an ammo can
    - a gunner platform inside the cab
    - Traverse: rotate Y, 360°.
  - **`gun`** (parent `turret`): pivot at the trunnion (model space), a heavy MG with M2-style proportions (receiver,
    perforated jacket, barrel, spade grips). Elevation: rotate X, −0.35 … +0.18 rad (negative = up).
- **Sockets / metadata** (`model.turret`):
  - `muzzle`: in the gun frame
  - `gunnerFeet`: in the turret frame, `[0, −0.55, −0.2]` m from the ring centre
  - `ringCentre`, `trunnion`
- **Damage:** the wreck variant scorches the turret and shield and removes chunks of them.

### Crew (no passengers)
- `capacity = 2`.
- `crew = [{ role: "driver", cls: "engineer", seat: "driver" }, { role: "gunner", cls: "mg", seat: "turret" }]`.
- **Gunner:** the approved MG soldier model (`mg_a`), parented to the turret at `gunnerFeet`, holding the `mg/aim` pose.
  His own weapon is hidden (`G.weapon.visible = false`) and he turns with the turret. The turret MG does the firing.
- **Driver:** the engineer. He is hidden while aboard, like the approved Humvee's occupants.

### Behaviour shown
- **Turret targeting:**
  - It tracks the nearest zombie, rate-limited to about 2.2 rad/s (proposal: "~125°/s").
  - It fires only when on target (within 0.08 rad).
  - It also fires while the Humvee drives (approved suspension sim).
- **Fire:** about 500 rpm (proposal) in bursts of 6–8.
  - every round: a muzzle flash and a short point-light flash
  - every 4th round: a tracer
  - recoil: the barrel kicks back 4 cm
- **Driver jobs:** the engineer driver gets out through the front-left door and repairs the vehicle at the front wheel
  with `engineer/build_hammer`, with sparks (damaged → clean, about 6 s in the preview; in game, the engineer repair rate).
  He then gets back in. The gunner stays in the turret and keeps watch.
  - In game he should also do the usual vehicle jobs: clear cars, etc.
- **Destroyed:**
  - The vehicle switches to the wreck variant and burns (smoke and flames).
  - The turret is dead.
  - The surviving crew bail out: the gunner becomes the normal MG soldier with his own weapon, plus the engineer.
  - They form a **hybrid squad (1 MG + 1 engineer)** about 5 m from the wreck and keep fighting.
- **Open question from the panel, not answered:** may the hybrid squad board a new Humvee?

## 2. Runner zombies
Library: `tools/r20_lab/runner_model.js`. Scene: `runner_scene.js`. The approved zombies are untouched.

### Model
- Built on the same Zombie Lab v3 18-voxel body template (V_M = 9.4 cm), so it has the same family and voxel size.
- **Naked, non-explicit:** a plain mannequin-style body with no anatomical detail.
- **Lean and ragged:** rib bands, a spine line, hollow flanks, a narrow waist, thin shins.
- **Wounds and feet:** bruises, red wounds, torn skin patches; bare feet with dirty toes and soles.
- **Head:** glowing red eyes (they glow at night), open jaw, ragged hair with a bald patch.
- 182 voxels (the walker has 218).

### Four skin variants (`RUNNER_VARIANTS`, models `zombie_runner_a` … `_d`)
Washed-out light grey-brown, equal mix (proposal):

| Variant | Skin | Shade | Bruise |
|---|---|---|---|
| Ash grey-brown | #b3a999 | #8f8576 | #7d6a68 |
| Pale clay | #c2b6a4 | #9d907d | #8a6f69 |
| Dusty taupe | #a39684 | #807361 | #6f5c5a |
| Light grey | #bdb7ae | #96908a | #7c6f72 |

### Clips
All in the lab's 44-channel, 30 Hz frame format (`bakeRunnerClip`), so `poseActor` plays them. They need converting with
the zombie clip pipeline.

| Clip | Length | Description |
|---|---|---|
| `runner/sprint` | 0.54 s, loop | 4.8 m/s, 2.6 m stride, ~35° forward lean, uneven arm pumping, head thrust forward |
| `runner/attack` | 1.0 s, one-shot | crouch, 0.45 m lunge, both claws rake down, bite at 0.5 s (hit event) |
| `runner/death` | 1.4 s, one-shot | from a sprint stride: pitches forward, lands at 0.55 s, slides ~1.8–2.2 m, ends face down |
| `runner/idle_twitch` | 2.4 s, loop | hunched, with sharp head and shoulder jerks |

### Gameplay numbers (`RUNNER_SPEC`, proposal)
- Sprint 4.8 m/s, against the walker's 1.6 m/s and a soldier's run of 3.8 m/s.
- Hearing radius ×1.8 the walker's.
- Rarity 1 in 40 zombies.

### Open questions from the panel (not answered)
- Does it scream when it spots you?
- Is 4.8 m/s too fast?

## 3. Abilities: Bombardment and Flame bombardment
Library: `tools/r20_lab/bomber_model.js` (`buildBomber()`, `buildBomb("he" | "incendiary")`). Scene: `bomber_scene.js`.

### Bomber model
- A generic flying wing in the B-2 style, with no insignia.
- **Size:** 40 m span × 17.75 m long (0.76× the real 52.4 m, so it fits over one city block). Unit scale: people fit
  inside.
- **Voxels:** 10 cm, a hollow shell, about 105k voxels. The bombs use 5 cm voxels.
- **Hull:**
  - faceted, with a few flat planes: wing front and rear facets; a centre body with nose, top, side and rear facets
  - straight 33° leading edges
  - double-W sawtooth trailing edge
  - two grey-blue tones in large panels (#3b4048 / #2f343b family), with few panel lines
- **Cockpit:**
  - 4 framed panes on the nose facet, at 1.42–1.98 m above the floor
  - a separate glass part: dark blue tint, slightly reflective, see-through
  - floor and seats raised (seat top 0.8 m), so the 2 seated pilots (soldier model, weapon hidden) have their heads and
    shoulders right behind the glass
  - a console with lit screens
- **Engines:**
  - raised intake humps with a light lip, a centre splitter and a serrated mouth
  - deep dark ducts with a compressor-face hint
  - flat exhaust nozzle slots
  - a light grey-tan tiled heat-shield aft deck behind each nozzle
  - access panels and vents
- **Small details:** 2 pitot probes, blade antennas on top and underneath, a refuelling-receptacle outline, gear-door
  outlines.
- **Bomb bays:** 2 bays, each with outer and inner doors (4 door parts, hinged on their long edges, open about ±100°).
- **Bombs:**
  - HE: 2.4 × 0.4 m, olive, yellow band, cross fins
  - Incendiary: 2.0 m, grey, red bands, box-ring fin

### Flight path: integration note
The plane accounts for the city: it flies over buildings, never through them, and only on a line where it fits.
- **Corridor:** span + 2 m wide (42 m), along the whole level run.
- **Altitude:** the belly clears the tallest building in the corridor by 3.5 m. On the preview avenue that is 22.3 m at
  the wing centre.
- **Refused run:** if the required altitude is above the ceiling (30 m), the run is refused. The corridor and the
  blocking building turn red and the banner reads "No clear run on this heading".
- **In game:** choose the approach heading (wheel turns the run) and altitude from the city height grid. Refuse the run,
  or let the player turn it, when no heading fits.
- **Profile:**
  - a glide in from far out (z −150 m), a level run over the strip, then a climb out
  - 32 m/s; pitch follows the path slope
  - the bomber's shadow crosses the street
- **Stick:**
  - 10 bombs over a 36 m aim line, alternating bays
  - release points are computed from the drop physics (gravity plus horizontal drag), so the bombs land evenly on the line
  - bay doors open 1.2 s before the first release and close 0.8 s after the last

### FX: ports of the engine's own
- **Explosions:** `shaders/include/fx_volume.glsl` / `fx_volume_frag.glsl`, ported to JS:
  - same hash, value noise and fbm
  - `blastShape` (fireball, rise, mushroom flattening, stem, dust ring)
  - `blastThreshold` erosion over `fxLife`, temperature
  - `firePalette` and the smoke / dust / soot albedos
  - `wreckDensity` (kind 1, burning cars)
  - `poolDensity` (kind 3, the flamer's puddles) and the flamer's `flameRamp`
  - drawn as surface voxels on the world 0.25 m grid
- **In game these already exist:** spawn engine blast volumes (scale s ≈ 1.6 per HE bomb, life ≈ 8.7 s) and fire pools.
  The preview only mirrors them.
- **HE bombardment:**
  - per bomb: a blast volume, scorch, about 160 gore and debris specks, sparks, body parts, flash and fireball lights
  - zombies within about 3.6 m are blown apart, those within about 8 m are knocked down
  - cars within about 6 m become burning wrecks
- **Flame bombardment:**
  - per bomb: a smaller, redder incendiary blast (s ≈ 0.8) plus a fire pool (radius 3.4 m) that spreads and burns down
    over about 15 s, leaving scorch
  - zombies burn, fall and char; corpses burn to ash (it gets rid of bodies quickly)
  - fire does not spread beyond the strip (open question)

### HUD: the Abilities tab
- A new **Abilities** tab in the dock, after Units / Structures / Supplies / Engineering / Vehicles, in HUD v2 style.
- **Two ability tokens:**
  - Bombardment: $600, cooldown 120 s, hotkey 1
  - Flame bombardment: $750, cooldown 150 s, hotkey 2
  - Prices and cooldowns are proposals.
- Each token has a cooldown ring and a countdown badge. Its tooltip card shows the description, strip, bombs and
  cooldown.
- **Targeting:**
  - Ground marker: a translucent gold ellipse over the strip, a direction arrow for the run heading, a dashed run line,
    and aim-point marks.
  - Banner: "LMB: mark the target · wheel: turn the run · Esc: cancel", then "Bomber inbound · impact in X s", then the
    cooldown. A refusal shows the red "No clear run on this heading".
  - Rotation uses the wheel, like every other placement (owner R18).
- **Open questions from the panel (not answered):** a refused run, or auto-pick the next clear heading? The sound design
  (D).

## Decisions on the open questions (Session A, owner said not to wait on verdicts; all changeable)
- The hybrid squad (MG + engineer) CAN crew a new gun Humvee: select the squad and click an empty gun Humvee → it becomes its crew again.
- Runners scream: one short shriek when they first spot a target (CC0, miniature-world processed, at most one shriek per 4 s nearby, so it isn't spammy).
- A blocked run auto-picks the nearest clear heading (shown in the preview colour); refused only when no heading within ±90° fits.
- No fire spread beyond the strip for now (pools only, as previewed).

## In-game implementation split
- D: gun Humvee (vehicle variant, turret AI and firing, crew, driver jobs, wreck → hybrid squad, re-crewing) + ALL R20 sounds (turret MG, runner shriek and sprint, bomber flyover, bomb whistle and blasts, incendiary).
- B: runner zombies (GPU horde variant, 4 skins, clips converted via the zombie clip pipeline, speed 4.8 m/s, hearing ×1.8, rarity 1/40, red eyes).
- C: abilities gameplay (bomber model converted, flight planning on the city height grid, run, bomb physics, real blast volumes / fire pools, HE and flame effects on zombies/cars/corpses, cost and cooldown, economy ledger).
- E: HUD (Abilities tab, targeting UI with the wheel turning the run, banners, gun Humvee panel / turret status, runner notices).
