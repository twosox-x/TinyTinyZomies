# Giant Lab (irradiated giant zombies: PREVIEW ONLY, pending owner review)

Preview: https://claude.ai/artifact/5AkPuEAyVArXfN1dcUovhv · local copy: docs/previews/giants/giant_lab.html

Owner brief: giant zombies mutated by a nuclear-plant explosion + the virus; 3 height tiers (3x / 6x / 12x a 1.75 m zombie:
Hulk 5.25 m, Behemoth 10.5 m, Colossus 21 m); slower the bigger; slam splash damage to units and structures; need a lot of
firepower; uranium sacs all over the body dripping as they walk.

Built like the R20 Lab: `node tools/giant_lab/build_page.mjs [--tiers 1,2,3]` assembles the page from the APPROVED military
library + renderer (verbatim), the R20 Lab core / page / style and:
- `giant_model.js` (renderer-free): one signed-distance sculpt, voxelized at the units' 9.4 cm voxel (V_M) per tier; mutations
  grow with the tier (sacs 7 / 13 / 20, club arm, bone spurs, raw patches); 13-part rig (pelvis > torso > head / arms, legs with
  feet). The build script bakes the voxels in node and embeds them (`GIANT_BAKED`), so the page loads fast.
- `giant_scene.js`: "Giants" (tiers, lineup with a rifleman / walker / car, walk / slam / death / idle clips with leg IK,
  uranium drips + glowing splats, shockwave, death burst) and "Assault" (a giant walks into a reinforced wall line under fire:
  HP bar, dps per firepower preset from balance.json weapons, slam splash vs soldiers and wall pieces).
Stats in GIANT_TIERS are proposals (UNAPPROVED).
