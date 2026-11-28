# Vehicle Lab (Humvee, GAME_DESIGN §14f step 1: preview only)

Preview: https://claude.ai/artifact/HKSrCcXk9TRYP7mmtKn4hJ (owner review). Nothing here is used by the game yet.

- `humvee_model.js`: voxel Humvee in the military-library style (5 cm prop voxels, approved palette + vehicle colours):
  body, 4 doors, hatch, turret ring, suspension arms, 4 wheels; damage 0 / 1 / 2; 5 seats; 4 airdrop canopies.
- `humvee_motion.js`: spring-damper suspension sim (fast / quiet), demo street, four-canopy airdrop timeline, door
  spring, boarding clips (get_in_seat, get_out_seat, seated_idle, turret_stand) authored on the approved infantry rig
  in the military clip format (bakeClipList).
- `vehicle_page.js`, `vehicle_panel.html`, `vehicle_style.css`: the preview scenes and panel.
- `build_page.mjs`: assembles `vehicle_lab_v1.html` from the approved military library + renderer (verbatim), the
  vehicle library (between VEHICLE LIBRARY markers, renderer-free, so a converter can cut it out later) and the page.
  `vehicle_lab_publish.html` is the same page without the document wrapper (artifact).
- Tests: `node tools/vehicle_lab/test_model.mjs`, `node tools/vehicle_lab/test_motion.mjs`.
