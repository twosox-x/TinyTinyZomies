# Giant irradiated zombies (APPROVED by the owner 2026-11-29: "let's implement them in the game")

Preview (approved, v2): https://claude.ai/artifact/5AkPuEAyVArXfN1dcUovhv · local: docs/previews/giants/giant_lab.html ·
sources: tools/giant_lab/ (branch sessionE/giants). Session E (UI / design). Numbers marked **(open)** are proposals the owner
has not confirmed; everything else is the approved look and behaviour.

## 1. Story and the three giants

Zombies caught in a nuclear-plant explosion: the virus plus the radiation grew them into giants. Uranium **sacs** bulge all over
their bodies, glow, drip and burst. Three tiers, each its own design and movement (owner v2: "not one design upscaled"):

| | Hulk | Behemoth | Colossus |
|---|---|---|---|
| Height | 5.25 m (3x a 1.75 m zombie) | 10.5 m (6x), on all fours | 21 m (12x) |
| Design | hunched brute (the v1 sculpt the owner called perfect), swollen club arm, yellow hazmat shorts (the plant worker it was), bone-free | knuckle-walker: huge forearms, short hind legs, low tusked head, bone spines + a ridge of sacs along the back, dark mottled skin | bloated walking reactor: chest burst open over a glowing uranium **core** behind its ribs, 3 eyes, a withered left arm + an extra arm from its flank, pillar legs, jaundiced skin, glowing veins |
| Sacs | 7 | 12 | 19 |
| Movement | heavy biped stride (1.7 s cycle), leg IK | 4-beat lateral gait (LH, LF, RH, RF; 2.6 s), hind legs + arms both IK, elbows back | swaying shuffle (4.6 s): hips shift over the stance foot, torso rolls, feet barely lift, extra arm twitches |
| Speed (open) | 1.3 m/s | 1.0 m/s | 0.8 m/s (walker 1.6, soldier walk 1.3) |
| HP (open) | 400 | 1500 | 6000 (walker = 1, rifle round 0.6) |
| Attack | double-fist slam (2.2 s, impact 56 %) | rears up on its hind legs, both fists overhead, slams them down in front (3.2 s, impact 60 %) | sumo stomp: weight left, right knee high, stomps (4.2 s, impact 58 %) + green radiation pulse ring |
| Attack splash (open) | 3 m: units 100 / structures 400 | 5 m: 150 / 1000 | 9 m: 250 / 2400 |
| Death | kneels, falls on its face; no fall damage (owner: "the Hulk is okay") | rears in pain, front buckles, rolls forward onto its side: **fall crush** | staggers, sinks to its knees, the **core bursts**, then falls on its face: **fall crush** |

Splash damage: full at the centre, half at the edge (all targets in radius: soldiers, structures / wall pieces, cars).
Reference: reinforced wall 1800 hp, cheap wall 600, car 300 (open). Only a Colossus attack breaks a reinforced wall in one hit.

## 2. Sacs, drips, bursts, falls

- **Drips:** every intact sac drips glowing uranium (more on foot strikes and attacks); drops fall and leave glowing splats on the
  ground that fade (7 to 11 s). Visual only **(open: do pools hurt soldiers standing in them?)**.
- **Jiggle:** sacs pulse slowly and bounce on every foot strike.
- **Sac burst:** sacs burst one by one as the giant is shot down (sac k pops when health < 1 - (k + 1) / (n + 1), in a fixed
  shuffled order), and all remaining ones (staggered 0.09 s) when it dies. A burst = the sac swells 0.22 s, vanishes (its raw bed
  stays on the body), sprays glowing ichor, flashes a green ring, leaves a glowing pool, and deals area damage **(open)**:
  Hulk 2 m (units 40 / structures 100), Behemoth 3.5 m (60 / 250), Colossus 5.5 m (90 / 500). **(open: can players target sacs,
  e.g. snipers?)**
- **Fall crush** (Behemoth, Colossus): when the body lands, everything under it is crushed: units 999, structures 3000, cars
  wrecked. Area = a circle on the ground under the landed body: Behemoth r = 0.45 S (5.5 m), Colossus r = 0.4 S (9.8 m)
  (S = height / 0.86).
- **Core burst** (Colossus, at 52 % of the death clip, before the fall): a big green explosion, r = 0.5 S (12 m): units 200 /
  structures 1500, flash, shake.
- **Cars (owner addition, approved):** the Behemoth and Colossus set a car off (car explosion) **15 %** of the time when they hit
  one (attack / fall / burst damage on a car). All giants **shove cars out of their way as they walk: cars get kicked aside**
  (an impulse away from the giant's path, spinning), not just pushed.
- **Firepower (balance target, open):** a rifle squad (8 dps) kills a Hulk before it reaches the line; a Behemoth needs an MG
  team too (18.8 dps); a Colossus walks through a platoon (28 dps) and needs the bombardment or several squads.

## 3. Look rules

- Same 9.4 cm voxel (V_M = 1.7 / 18) as every unit. The Behemoth / Colossus shapes sit on a **2x / 3x block lattice (head 3x /
  4x)** so they are as blocky as the Hulk (owner: "all the organics need a similar blocky shape"); colours stay per 9.4 cm voxel.
- Palette: zombie olive family (Hulk #8d9a58 fresh; Behemoth #5f6944 dark; Colossus #8b8a4a jaundiced), purple-grey bruises,
  raw red patches, bone #d3caaf, hazmat yellow #c39d2a with a reflective strip. **Emissive:** sacs #d0f53c / #f4ff9a (hot spots),
  veins #9ad62c, eyes #eaff6a, core #e9ff7a. Each giant carries a green point light (stronger at night; flashes on bursts).
- **Owner addition:** everything must look right between city buildings (camera, scale, collisions with facades: the Colossus is
  as tall as a 6-storey building; the Behemoth is long on four limbs: check street fit), and the stomp / death / sac-burst /
  damage FX must be in **our voxel art style, like our fire and explosions** (the lab's FX are placeholders for the look: dust
  burst, shockwave ring, debris, glowing splats; use the game's explosion / fire / smoke systems and voxel particles).

## 4. Model library (renderer-free, like R20)

`tools/giant_lab/giant_model.js` (evaluated in the military library scope: pal, makeSet, V_M):
- `GIANT_TIERS` (stats above), `GIANT_DESIGNS[1..3]()` -> `{ R (rig dims, design units), P (parts: pivot, parent, SDF prims),
  sacs, skin, mouthY, q / qHead (block lattice) }`; `buildGiant(T)` voxelizes (SDF -> 9.4 cm cells, one-voxel shell, block
  lattice for the big two) -> `{ parts[{ name, set, pivot (cells, model space), parent, sac? }], rig, drips, sacCount }`.
- Parts: `pelvis` (root) > `torso` > `head`, `upperArmL/R` > `forearmL/R`; `pelvis` > `thighL/R` > `shinL/R` > `footL/R`;
  Colossus also `upperArmX` > `forearmX`; every sac is its own part `sac0..N` (parent = the host part, pivot = its centre) so it
  can jiggle, swell and be hidden after the burst. Sets are relative to their pivot (vehicle-library convention).
- `rig`: metres; legs hang straight down from the hip pivots (IK assumes it), Behemoth arms straight down from the shoulders to
  the knuckles (`sh`, `A1`, `A2`, `wrist`). `drips[]`: per sac, its host part, local drip point (metres), radius.
- `giantBake / giantUnbake`: the build script bakes all tiers in node (8 s) and embeds them; voxel counts Hulk 17k, Behemoth 79k,
  Colossus 427k (greedy-meshed in the lab).
- Clips (`giant_scene.js`, procedural, ready to bake at ANIM_HZ): per tier `walk`, `idle`, `slam` (attack), `death`. Each pose
  returns pelvis position + part rotations (XYZ), plus `feet` contact flags (foot-strike FX), `impact` + `impactAt` (part-local
  impact points), `tilt` (death fall: angle X / pivot Z / angle Z / pivot X), `landed` + `crushAt` (part-local centre, radius),
  `coreBurst` + `coreAt`, `pulse`. Two-bone IK helpers `g_ik2`, `g_legs`, `g_arms` (sagittal + lateral roll).

## 5. FX list (lab placeholders -> game voxel FX)

Foot strike: dust puff, camera shake (Behemoth 0.06, Colossus 0.18), sacs bounce + drip. Attack impact: dust burst, ground
shockwave ring over the splash radius, debris from hit structures, shake (0.12 / 0.3 / 0.6); Colossus adds a green radiation
pulse ring (1.3x splash). Sac burst: swell, ichor spray (40 glowing voxels), green ring, glowing pool. Death: remaining sacs pop,
landing dust + shake; Colossus core burst (220 glowing voxels, big ring, flash). Hits from soldiers: blood / green ichor puffs.
Cars: wrecked = flattened, tipped, scorched, debris; 15 % car explosions (game car-explosion FX). Glowing splats fade.

## 6. HUD (session E)

Big health bar over a giant (name, HP, sacs left), "Giant approaching" threat alert with an off-screen arrow, and a boss-style bar
at the top of the screen while a giant is near your units.

## 7. Open numbers (owner to confirm)

Speeds, HP, attack splash radii / damage, sac-burst radius / damage, fall-crush and core-burst numbers, car HP 300, spawn rules
(proposal: Hulk from night 3, Behemoth from night 8, Colossus a rare night-15+ event), names (Hulk / Behemoth / Colossus),
radiation-pool damage, targetable sacs, stomp damage on every footstep (not in the lab).
