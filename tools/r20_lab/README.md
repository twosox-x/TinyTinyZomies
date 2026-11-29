# R20 Lab (round 20 new content: PREVIEW ONLY, pending owner review)

Preview: https://claude.ai/artifact/NMQiJeMgnQgYoXQHYUydiH · local copy: docs/previews/r20/r20_lab.html · spec: docs/R20_CONTENT_SPEC.md

Built like the approved Vehicle Lab: `node tools/r20_lab/build_page.mjs` assembles the page from the APPROVED military
library + renderer (verbatim), the APPROVED vehicle library (verbatim) and the R20 modules:
- `gun_humvee_model.js` / `gun_humvee_scene.js`: approved Humvee + turret ring, 3-sided shield, heavy MG; gunner in the
  turret; viewer, drive & fire, driver repair, destroyed -> hybrid squad (1 MG + 1 engineer).
- `runner_model.js` / `runner_scene.js`: runner zombie variant (same voxel family) + sprint / attack / death / idle clips,
  walker comparison, hearing rings.
- `bomber_model.js` / `bomber_scene.js`: stealth flying-wing bomber + HE / incendiary bombs, street-canyon run check
  (refused headings), carpet bombing and flame sheet FX, Abilities tab + targeting mock-up.
- `r20_core.js` (scene registry, helpers), `r20_page.js` (panel, loop), `r20_panel.html`, `r20_style.css`.
`--only gun|runner|bomber --out FILE` builds one module alone (tests).
