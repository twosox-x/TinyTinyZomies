# Owner feedback round 16 (2026-11-28, Mac play test)

Owner note: their screenshots show the pre-ui-p4 HUD (with "UNAPPROVED"), so they ran a build from before 98a582f.

| # | Owner item | Owner | Status |
|---|---|---|---|
| 1 | Sniper on a roof gets stuck; zombies on roofs get stuck | C | in progress: soldier side not reproduced yet (C retrying on stepped tower); zombie side: local agent |
| 2 | Garrison fortifications look bad and don't look safe | B | partial: continuous sandbag runs, door baffles, work light, ring removed; reads at 45 m by day, not yet at 110 m / night (B continuing); garrison draw crash being fixed (B) |
| 3 | Units don't go to resupply when out of ammo; flamethrowers feel like endless fuel | C | done: resupply radius 250 m, dry member self-fetches after 6 s, flamer tank 60+120 (b7_resupply 4/0) |
| 4 | Squad entering a tower: squad icon moves above the tower, ALL members enter, tower UI shows the squad | C (logic) + E (UI) | done: tower capacity 6, all members climb, squad pin on the tower, crew on the tower card (b7_tower 5/0) |
| 5 | Lag when zooming in, and audio lag | A (render/stream) + D (audio) | partial: CPU side clean at all zoom levels; city no-discard pipeline done; gas half-res in progress; audio moved to the SDL audio thread |
| 6 | Flamethrowers stand inside their own fire; they must be aware of nearby cars; fire triggers car explosions 25 % of the time (per car) | C | done: flamers step out of burning cells; flame touching a car = one 25 % roll per car (b7_cars 7/0) |
| 7 | Shots at zombies through cars explode the car 10 % of the time, per car (not per shot) | C | done: shots = one 10 % roll per car (b7_cars) |
| 8 | Music is glitchy | D | done: mixer on the SDL audio thread (no frame-dependent stalls) |
| 9 | No idea how to make money / raise income per minute: make the economy clear and intuitive | A (design) + E (UI) | done: territory 4000 $/ha/min (UNAPPROVED), kill rewards up, income breakdown tooltip, low-funds hint, first-play tip |
| 10 | Progression: after the first shot zombies grow 5 % each night and drift slowly toward where the player makes most noise; day 10 = hordes of hundreds, day 50 = thousands; at night zombies are more hostile and faster | A | done: director from first shot, +5 %/night, hordes drift to the noise heat map, night x1.25 speed / x1.4 alert / x1.3 damage (b7_progression 45/0); on-screen zombies are not drifted yet |
| 11 | Horde sound plays constantly regardless of zombie count / camera distance | D | done: horde loop follows visible / near zombies, silent when none |
| 12 | Garrisons and hospitals make sound all the time | D | done: no callouts from soldiers inside buildings, panic <= 1 per 20 s per squad |
| 13 | Half of the buildings hold a zombie horde (regenerates after clearing). On outside noise they leave in waves: a few from the entrance, then many to the roof (falling to their death), then many from all windows, then from everywhere; up to 1500 per building per event (residential), fewer for commercial by size | B | done (partial: window wave spawns under windows): ~50 % infested, up to 1500 / 600, 4 waves, regen (b7_building_horde 36/36) |
| 14 | Squad selected + click on an ammo box / container: reload to max even when half full | C | done: move onto a crate / container tops every member up to max (b7_topup 4/0) |
| 15 | 30 % of police cars / ambulances have working sirens and a crowd of ~1000 zombies around them. Right-click a car with any squad: shoot it to destroy, or take fuel (1 canister per squad, unloaded at the base stash) | A (sirens/crowds) + C (orders) + D (siren sound) | done: 30 % sirens + lights + 1000-zombie crowds + siren audio; any squad can Shoot / Take fuel (b7_car_orders 8/0); menu wiring by E |
| 16 | "No ammo" shown while the squad is shooting | C + E | done: Low ammo vs No ammo (whole squad dry) (b7_noammo 4/0) |
| 17 | A screaming-girl sound plays often and is annoying | D | done: scream and car alarm removed from the day loop |
| 18 | A frequent, unknown, terrible-sounding alert | D | done: pluck alerts, each kind at most once per 25 s, breach only on real breaches |
| 19 | Clean, fix, optimise everything; runs on low-end hardware; launch ready; fun, exciting, intuitive | all | ongoing |
