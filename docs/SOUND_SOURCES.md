# Sound sources

Every recording used by the Tiny Tiny Zombies sound pipeline. **All sources are CC0 1.0** (public-domain dedication) from
OpenGameArt.org, so no attribution is legally required; authors are credited here anyway. No CC-BY, NC, ND or unclear licences are used.
No sounds were recorded, voice-generated or synthesised by us: the pipeline only edits these recordings. The only generated
signal is the small-room reverb impulse response (a decaying noise burst used as a processor).
R20 note: `bomb_whistle` is a recorded steam whistle (bart, CC0) whose falling pitch is imposed by processing: it is played
back with a falling speed curve (varispeed x2.1 -> x1.15 over 1.6 s, like a slowing tape). No CC0 recording of a falling
bomb whistle was found on OpenGameArt (searched 2026-11-29: bomb, falling, whistle, incoming, artillery, mortar, missile).
Also searched and rejected: "Gunshot sounds" (tabasco) ships a CC-BY 3.0 notice inside its zip despite the CC0 tag (unclear
licence, not used). The doppler of the bomber flyover is applied live by the engine (src/audio/Audio.cpp, playMoving).
Giants note (sessionD/giants-audio, 2026-11-29): 18 new CC0 packs (giant_* sounds), each pack page checked (CC0 only, single
licence) and every downloaded zip / 7z searched for licence or readme files: "Bear Growls" ships a README stating CC0 (US
Fish & Wildlife Service recording); the others ship none. Rejected: "40 wet towel club/pound/hit/attack sounds" (qubodup)
ships an info file inside its 7z that licenses it MIT / zlib / BSD / Z Works instead of CC0 (unclear, not used). NOTE for
review: the already-used "12 wet towel hitting/falling/punching floor sounds" (runner_step, R20) ships the same kind of
info file (MIT / zlib / BSD / Z Works) inside its 7z while its page says CC0; it was not changed here.

Machine-readable version: `assets/audio/sources.json` (per pack: URL, author, licence, download URLs, which files fed which sound).
Reproduce: `python3 tools/audio/fetch_sources.py /tmp/ttz_raw` then `TTZ_AUDIO_RAW=/tmp/ttz_raw python3 tools/audio/build.py /tmp/ttz_preview --repo .`
Raw downloads are not committed (about 400 MB). Processing for every sound is in `tools/audio/recipes.py` (function per sound id).

## Source packs

| Pack | Author | Licence | Used for |
|---|---|---|---|
| [10 Slime/Water Monster/Water](https://opengameart.org/content/10-slimewater-monsterwater) | starninjas | CC0 | giant_sac_burst |
| [100 CC0 metal and wood SFX](https://opengameart.org/content/100-cc0-metal-and-wood-sfx) | rubberduck | CC0 | bomb_blast, chain_explosion, container_land, crate_thud, debris_rain, gabion_done, gear_rattle, giant_core_burst, giant_fall_behemoth, giant_fall_colossus, giant_slam_behemoth, giant_slam_colossus, sledgehammer, tower_climb, tower_collapse, tower_creak, ui_place_confirm, ui_squad_engineer, ui_squad_flame, zombie_reanimate |
| [8 wet squish, slurp impacts](https://opengameart.org/content/8-wet-squish-slurp-impacts) | qubodup | CC0 | runner_step |
| [15 vocal male strain/hurt/pain/jump sounds](https://opengameart.org/content/15-vocal-male-strainhurtpainjump-sounds) | qubodup | CC0 | vo_hurt |
| [202 More Sound Effects](https://opengameart.org/content/202-more-sound-effects) | owlishmedia | CC0 | alert_attack, chute_flutter, ui_order_attack, ui_order_garrison, ui_purchase, ui_select, ui_squad_mg, ui_upgrade_done |
| [25 CC0 mud sfx](https://opengameart.org/content/25-cc0-mud-sfx) | rubberduck | CC0 | giant_step_behemoth |
| [33 metal clang sounds from cast iron pans](https://opengameart.org/content/33-metal-clang-sounds-cast-iron-pans) | bart | CC0 | bomb_blast, chain_explosion, container_land, debris_rain, giant_core_burst, giant_fall_behemoth, giant_fall_colossus, giant_slam_behemoth, giant_slam_colossus, impact_metal, zattack_metal |
| [35 wooden cracks/hits/destructions](https://opengameart.org/content/35-wooden-crackshitsdestructions) | qubodup | CC0 | bomb_blast, chain_explosion, container_land, debris_rain, giant_core_burst, giant_fall_behemoth, giant_fall_colossus, giant_slam_behemoth, giant_slam_colossus, impact_wood, roof_fall, tower_collapse, zattack_wood |
| [37 hits/punches](https://opengameart.org/content/37-hitspunches) | qubodup | CC0 | giant_fall_behemoth, giant_fall_colossus, giant_fall_hulk, giant_hit, giant_slam_behemoth, giant_slam_colossus, giant_slam_hulk, giant_step_behemoth, giant_step_colossus, giant_step_hulk |
| [40 CC0 water / splash / slime SFX](https://opengameart.org/content/40-cc0-water-splash-slime-sfx) | rubberduck | CC0 | burning_puddle, fuel_siphon, gas_bubble, giant_core_burst, giant_pool, giant_sac_burst, zombie_reanimate |
| [50 RPG sound effects](https://opengameart.org/content/50-rpg-sound-effects) | kenney | CC0 | gear_rattle, sandbag_place, ui_purchase, ui_squad_rifle, zattack_sandbag |
| [51 UI sound effects (buttons, switches and clicks)](https://opengameart.org/content/51-ui-sound-effects-buttons-switches-and-clicks) | kenney | CC0 | power_click, ui_order_move, ui_pause_close, ui_pause_open, ui_squad_sniper, ui_tab |
| [68 Workshop Sounds](https://opengameart.org/content/68-workshop-sounds) | bart | CC0 | alert_breach, car_dismantle, gabion_done, gabion_place, pry_bar, sledgehammer, ui_order_garrison, ui_place_invalid, ui_place_valid, ui_rotate, ui_upgrade_done |
| [75 CC0 breaking / falling / hit sfx](https://opengameart.org/content/75-cc0-breaking-falling-hit-sfx) | rubberduck | CC0 | giant_fall_behemoth, giant_fall_colossus, giant_fall_hulk, giant_slam_behemoth, giant_slam_colossus, giant_slam_hulk, giant_step_behemoth, giant_step_colossus, giant_step_hulk |
| [8 wet squish, slurp impacts](https://opengameart.org/content/8-wet-squish-slurp-impacts) | qubodup | CC0 | giant_core_burst, giant_hit, giant_sac_burst, gore_splat, impact_flesh, roof_fall, zattack_flesh |
| [85 Short music jingles](https://opengameart.org/content/85-short-music-jingles) | kenney | CC0 | sting_daynight, sting_gameover |
| [Air whoosh](https://opengameart.org/content/air-whoosh) | pyranostudios | CC0 | bomb_whistle |
| [Battle at sea](https://opengameart.org/content/battle-at-sea) | thimras | CC0 | bomb_blast, chain_explosion, giant_core_burst |
| [Bear Growls](https://opengameart.org/content/bear-growls) | antumdeluge | CC0 | giant_roar_behemoth, giant_roar_colossus |
| [Big scary troll sounds](https://opengameart.org/content/big-scary-troll-sounds) | darsycho | CC0 | giant_roar_behemoth, giant_roar_colossus, giant_roar_hulk |
| [Bird,cricket,frog and mosquito sounds](https://opengameart.org/content/birdcricketfrog-and-mosquito-sounds) | aj-0 | CC0 | amb_night |
| [Bubble Sound Effects](https://opengameart.org/content/bubble-sound-effects) | bmaczero | CC0 | giant_pool |
| [Car engine start 01](https://opengameart.org/content/car-engine-start-01) | looneybits | CC0 | gen_start |
| [Car signal](https://opengameart.org/content/car-signal) | yaroslavnovikov | CC0 | amb_day, car_alarm |
| [Car Sound Effects Pack (Low Quality)](https://opengameart.org/content/car-sound-effects-pack-low-quality) | ggbotnet | CC0 | veh_door_close, veh_door_open, veh_engine, veh_engine_start, veh_engine_stop |
| [Catching fire](https://opengameart.org/content/catching-fire) | themightyglider | CC0 | flame_ignite |
| [CC0 Deep Monster Roar](https://opengameart.org/content/cc0-deep-monster-roar) | trazzz123 | CC0 | giant_roar_colossus |
| [Cheers](https://opengameart.org/content/cheers-0) | nocturnalvanguard | CC0 | vo_kill |
| [Chunky Explosion](https://opengameart.org/content/chunky-explosion) | joth | CC0 | giant_fall_behemoth, giant_fall_colossus, giant_slam_behemoth, giant_slam_colossus |
| [Come on, let's run!](https://opengameart.org/content/come-on-lets-run) | nocturnalvanguard | CC0 | vo_panic |
| [Compressed Gas Leak SFX](https://opengameart.org/content/compressed-gas-leak-sfx) | 0new4y | CC0 | cutting_torch, flame_pilot, flame_roar, flame_stop |
| [Crickets Ambient Noise - loopable](https://opengameart.org/content/crickets-ambient-noise-loopable) | wolfgang | CC0 | amb_night |
| [Different steps on wood, stone, leaves, gravel and mud](https://opengameart.org/content/different-steps-on-wood-stone-leaves-gravel-and-mud) | tinyworlds | CC0 | bomb_blast, chain_explosion, container_land, crate_thud, debris_rain, gabion_done, gabion_place, giant_core_burst, giant_fall_behemoth, giant_fall_colossus, giant_fall_hulk, giant_slam_behemoth, giant_slam_colossus, giant_slam_hulk, giant_step_behemoth, giant_step_colossus, giant_step_hulk, impact_concrete, shovel, squad_march, steps_grass, steps_gravel_roof, tower_climb |
| [Dull explosion](https://opengameart.org/content/dull-explosion) | qubodup | CC0 | giant_fall_behemoth, giant_fall_colossus, giant_fall_hulk, giant_slam_behemoth, giant_slam_colossus, giant_slam_hulk |
| [Earthquake and Open sesame](https://opengameart.org/content/earthquake-and-open-sesame) | mieki256 | CC0 | giant_fall_colossus, giant_slam_colossus, giant_step_colossus |
| [Electric Buzz](https://opengameart.org/content/electric-buzz) | themightyglider | CC0 | floodlight_hum |
| [Electricity Sound Effects](https://opengameart.org/content/electricity-sound-effects-0) | bmaczero | CC0 | cutting_torch |
| [Equipment Clicks II](https://opengameart.org/content/equipment-clicks-ii) | lfa | CC0 | empty_click |
| [equipment clicks III](https://opengameart.org/content/equipment-clicks-iii) | lfa | CC0 | sniper_suppressed |
| [Evil Screech 1](https://opengameart.org/content/evil-screech-1) | nocturnalvanguard | CC0 | runner_shriek |
| [Explosion](https://opengameart.org/content/explosion-0) | tinyworlds | CC0 | bomb_blast, car_explosion, chain_explosion, giant_core_burst, incendiary_whoosh |
| [Explosions](https://opengameart.org/content/explosions-4) | ezduzziteh | CC0 | bomb_blast, car_explosion, chain_explosion, incendiary_whoosh |
| [Fantozzi's Footsteps (Grass/Sand & Stone)](https://opengameart.org/content/fantozzis-footsteps-grasssand-stone) | qubodup | CC0 | runner_step, sandbag_place, squad_march, steps_asphalt_run, steps_asphalt_walk, steps_grass, zattack_sandbag |
| [Female Scream 1](https://opengameart.org/content/female-scream-1) | nocturnalvanguard | CC0 | amb_day, distant_scream |
| [Fire Crackling](https://opengameart.org/content/fire-crackling) | antumdeluge | CC0 | corpse_fire, fire_pool |
| [Fireball](https://opengameart.org/content/fireball-1) | diligentcircle | CC0 | incendiary_whoosh |
| [Fireplace Sound loop](https://opengameart.org/content/fireplace-sound-loop) | pagdev | CC0 | burning_puddle, corpse_fire, fire_pool, fire_whoosh, flame_pilot, flame_roar, flame_stop, giant_core_burst, incendiary_whoosh |
| [Flare ignition](https://opengameart.org/content/flare-ignition) | qubodup | CC0 | fire_whoosh, flame_ignite, incendiary_whoosh |
| [Fly Swatter Squish sound](https://opengameart.org/content/fly-swatter-squish-sound) | qubodup | CC0 | zombie_death |
| [Gastric Distress](https://opengameart.org/content/gastric-distress) | lfa | CC0 | gas_bubble |
| [Generator (loop)](https://opengameart.org/content/generator-loop) | ycbcr | CC0 | gen_out_of_fuel, gen_run, gen_start, gen_stop |
| [Glass Break](https://opengameart.org/content/glass-break) | tinyworlds | CC0 | car_explosion |
| [Gotcha!](https://opengameart.org/content/gotcha) | nocturnalvanguard | CC0 | vo_kill |
| [grunts of male death and pain](https://opengameart.org/content/grunts-male-death-and-pain) | thebardofblasphemy | CC0 | vo_death |
| [Gun reload sounds](https://opengameart.org/content/gun-reload-sounds) | springyspringo | CC0 | reload |
| [Hungry ghoul](https://opengameart.org/content/hungry-ghoul) | darsycho | CC0 | runner_shriek |
| [Impact](https://opengameart.org/content/impact) | qubodup | CC0 | impact_concrete, impact_flesh |
| [Interface Sounds](https://opengameart.org/content/interface-sounds) | kenney | CC0 | alert_ammo, alert_breach, alert_casualty, ui_hover, ui_pause_close, ui_pause_open, ui_place_invalid, ui_place_valid, ui_refused, ui_squad_engineer, ui_squad_flame, ui_squad_mg, ui_squad_rifle, ui_squad_sniper, ui_upgrade_done |
| [Jump Landing Sound](https://opengameart.org/content/jump-landing-sound) | qubodup | CC0 | giant_step_hulk |
| [Liquid Bottle Drink Set](https://opengameart.org/content/liquid-bottle-drink-set) | qubodup | CC0 | jerrycan_slosh |
| [Lo Fi Squelching noise](https://opengameart.org/content/lo-fi-squelching-noise) | some-weirdo | CC0 | giant_core_burst |
| [Machine shutting down](https://opengameart.org/content/machine-shutting-down) | cough-e | CC0 | gen_out_of_fuel, gen_stop |
| [Mech Stomp / Step Sound](https://opengameart.org/content/mech-stomp-step-sound) | hc | CC0 | giant_fall_behemoth, giant_fall_colossus, giant_fall_hulk, giant_slam_behemoth, giant_slam_colossus, giant_slam_hulk, giant_step_behemoth, giant_step_colossus, giant_step_hulk |
| [Monster or beast sounds](https://opengameart.org/content/monster-or-beast-sounds) | pauliuw | CC0 | giant_roar_behemoth |
| [Muffled Distant Explosion](https://opengameart.org/content/muffled-distant-explosion) | nenadsimic | CC0 | bomb_blast, container_land, giant_core_burst, giant_fall_colossus, giant_slam_colossus, giant_step_colossus |
| [oh alright!](https://opengameart.org/content/oh-alright) | nocturnalvanguard | CC0 | vo_kill |
| [Park ambiences](https://opengameart.org/content/park-ambiences) | thimras | CC0 | amb_day |
| [Please help somebody!](https://opengameart.org/content/please-help-somebody) | nocturnalvanguard | CC0 | vo_panic |
| [Ripping Into Meat](https://opengameart.org/content/ripping-into-meat) | eldritch-grim | CC0 | gore_splat |
| [Rocket launch](https://opengameart.org/content/rocket-launch) | qubodup | CC0 | bomber_flyover, fire_pool |
| [RPG Sound Pack](https://opengameart.org/content/rpg-sound-pack) | artisticdude | CC0 | chute_deploy, gear_rattle, sandbag_place, squad_march, steps_asphalt_run, ui_purchase, zattack_flesh |
| [Shovel Sound](https://opengameart.org/content/shovel-sound) | themightyglider | CC0 | shovel |
| [Silencers - By EmoPreben](https://opengameart.org/content/silencers-by-emopreben) | emopreben | CC0 | sniper_suppressed |
| [Simple Fuse Sound](https://opengameart.org/content/simple-fuse-sound) | themightyglider | CC0 | giant_core_burst, giant_drip, giant_pool, giant_roar_behemoth, giant_roar_colossus, giant_roar_hulk, giant_sac_burst |
| [Sirens and Alarm Noise](https://opengameart.org/content/sirens-and-alarm-noise) | aquinn | CC0 | alert_attack, car_alarm |
| [Static](https://opengameart.org/content/static) | xhunterko | CC0 | radio_chirp |
| [Steam release sounds](https://opengameart.org/content/steam-release-sounds) | bart | CC0 | flame_stop, gas_hiss, giant_core_burst, giant_drip, giant_pool, giant_roar_behemoth, giant_roar_colossus, giant_roar_hulk, giant_sac_burst |
| [Steam whistle](https://opengameart.org/content/steam-whistle) | bart | CC0 | bomb_whistle |
| [Swishes Sound Pack](https://opengameart.org/content/swishes-sound-pack) | artisticdude | CC0 | chute_deploy, fire_whoosh, incendiary_whoosh, roof_fall |
| [T-rex Calls](https://opengameart.org/content/t-rex-calls) | caveboytup | CC0 | giant_roar_colossus |
| [The Free Firearm Sound Library](https://opengameart.org/content/the-free-firearm-sound-library) | bart | CC0 | carbine_shot, mg_sustained, rifle_burst, rifle_shot, turret_mg |
| [Thruster](https://opengameart.org/content/thruster) | ezduzziteh | CC0 | bomber_flyover |
| [Thwack Sounds](https://opengameart.org/content/thwack-sounds) | antumdeluge | CC0 | alert_ammo, alert_attack, alert_breach, alert_casualty, crate_thud, roof_fall, sting_daynight, sting_gameover, ui_order_attack, ui_order_garrison, ui_order_move, ui_pause_close, ui_pause_open, ui_place_confirm, ui_place_invalid, ui_purchase, ui_refused, ui_select, ui_squad_engineer, ui_squad_flame, ui_squad_mg, ui_squad_rifle, ui_squad_sniper, ui_tab, ui_upgrade_done |
| [Tiny Naval Battle Sounds Set](https://opengameart.org/content/tiny-naval-battle-sounds-set) | qubodup | CC0 | turret_mg |
| [tree chop fall thud](https://opengameart.org/content/tree-chop-fall-thud) | kheetor | CC0 | crate_thud, giant_fall_hulk |
| [Tree Creaking](https://opengameart.org/content/tree-creaking) | antumdeluge | CC0 | tower_creak |
| [Undead Moans](https://opengameart.org/content/undead-moans) | antumdeluge | CC0 | zombie_idle |
| [underwater or space engine rumble](https://opengameart.org/content/underwater-or-space-engine-rumble) | gmason | CC0 | bomber_flyover |
| [Voiceover Pack (40+ lines)](https://opengameart.org/content/voiceover-pack-40-lines) | kenney | CC0 | vo_ammo, vo_contact, vo_kill, vo_orders |
| [War on Water: SNDFX](https://opengameart.org/content/war-on-water-sndfx) | yd | CC0 | alert_ammo, bomb_blast, car_explosion, chain_explosion, distant_scream, empty_click, giant_core_burst, plane_flyover, radio_chirp |
| [Water Drops](https://opengameart.org/content/water-drops) | ceoxblackj | CC0 | giant_drip |
| [What, no no that can't happen!](https://opengameart.org/content/what-no-no-that-cant-happen) | nocturnalvanguard | CC0 | vo_panic |
| [Wind](https://opengameart.org/content/wind) | ignasd | CC0 | amb_day, amb_night |
| [Wolf Monster Sound](https://opengameart.org/content/wolf-monster-sound) | caveboytup | CC0 | amb_night |
| [Zombie / Skeleton / Monster Voice Effects](https://opengameart.org/content/zombie-skeleton-monster-voice-effects) | arcadeparty | CC0 | horde_large, horde_medium, horde_small, roof_fall, vo_death, vo_panic, zombie_aggro, zombie_death |
| [Zombie Moans 01 - By EmoPreben](https://opengameart.org/content/zombie-moans-01-by-emopreben) | emopreben | CC0 | zombie_idle |
| [Zombies Sound Pack](https://opengameart.org/content/zombies-sound-pack) | artisticdude | CC0 | amb_night, giant_roar_hulk, horde_large, horde_medium, horde_small, zattack_flesh, zattack_metal, zattack_sandbag, zattack_wood, zombie_idle, zombie_reanimate |

## Sounds and processing

| Sound | Category | Variations | Processing |
|---|---|---|---|
| `rifle_shot` | Weapons | 4 | Single rifle shot: AR-15 / SKS / AK recordings, tape x1.7, tail cut, tabletop room. |
| `rifle_burst` | Weapons | 3 | 3-5 round burst (AK-47 short burst), tape x1.65. |
| `mg_sustained` | Weapons | 3 | Long bursts (PPSh, Carl Gustav M45), tape x1.5 - heavier than the rifle, small low layer. |
| `sniper_suppressed` | Weapons | 3 | Silenced shots (EmoPreben) x1.25 + tiny bolt cycle (equipment clicks). |
| `carbine_shot` | Weapons | 3 | Lighter carbine pop (Ruger Mk III .22 / Walther PPQ), tape x1.85. |
| `reload` | Weapons | 3 | Mag out / mag in / charge (gun reload recordings), tape x1.45. |
| `empty_click` | Weapons | 3 | Dry-fire click, tape x1.5. |
| `impact_flesh` | Weapons | 4 | Wet bullet hits (qubodup splats / meat), tape x1.6, 0.25 s. |
| `impact_metal` | Weapons | 3 | Cast-iron and sheet-metal pings, tape x1.7. |
| `impact_concrete` | Weapons | 3 | Stone hit / chip, tape x1.7. |
| `impact_wood` | Weapons | 3 | Wood impacts (35 wooden cracks/hits), tape x1.6. |
| `flame_ignite` | Flamethrower | 3 | Flare ignition + catching fire, tape x1.3. |
| `flame_roar` | Flamethrower | 2 | Pressurised gas jet x1.15 layered with fire roar x1.3; low-mid kept so it feels dangerous. |
| `flame_stop` | Flamethrower | 2 | Jet cut-off: roar tail + steam hiss puff. |
| `flame_pilot` | Flamethrower | 1 | Quiet gas hiss + small flicker. |
| `corpse_fire` | Flamethrower | 2 | Fireplace crackle x1.4 + crackling, small and spitty. |
| `burning_puddle` | Flamethrower | 1 | Low flame + bubbling fuel. |
| `car_explosion` | Explosions | 4 | Crack + body tape x1.45, tight room, controlled low layer (-12 dB) at original pitch. |
| `chain_explosion` | Explosions | 2 | 4-5 car blasts cascading + debris rain; the low layer is raised to -3 dB here - deep impact reserved for chains. |
| `fire_whoosh` | Explosions | 3 | Swish + flare + gas burst - the fireball after a car blows. |
| `debris_rain` | Explosions | 2 | Tiny metal / wood / gravel bits pattering down, tape x1.8. |
| `zombie_idle` | Zombies | 8 | Recorded zombie moans (artisticdude, darsycho, antumdeluge, EmoPreben), pitch x1.32 - squeaky but still gross. |
| `zombie_aggro` | Zombies | 4 | Snarling yells (arcadeparty) pitch x1.3. |
| `zattack_flesh` | Zombies | 3 | Bite + rip + grunt. |
| `zattack_wood` | Zombies | 3 | Fists on planks / doors. |
| `zattack_metal` | Zombies | 3 | Banging on car / container metal. |
| `zattack_sandbag` | Zombies | 3 | Dull thumps on sacks. |
| `horde_small` | Zombies | 1 | ~10 individual squeaky voices layered - what a street group sounds like close up. |
| `horde_medium` | Zombies | 1 | ~40 voices - individual growls start to merge. |
| `horde_large` | Zombies | 1 | ~150 voices + collective low roar (pitched-down lowpassed copy) - thousands from above. |
| `zombie_death` | Zombies | 4 | Death gurgles (arcadeparty) pitch x1.3 + small splat. |
| `zombie_reanimate` | Zombies | 3 | Wet slime squelch + a groan fading in - a corpse getting back up. |
| `roof_fall` | Zombies | 3 | Falling whoosh + short scream-groan + wet crunch landing. |
| `gore_splat` | Zombies | 4 | Wet squish impacts (qubodup / fly swatter), tape x1.4. |
| `steps_asphalt_walk` | Soldiers | 2 | Stone steps x1.75, quick tiny cadence. |
| `steps_asphalt_run` | Soldiers | 2 | Running + gear jingle. |
| `steps_grass` | Soldiers | 2 | Soft sand / leaf steps x1.7. |
| `steps_gravel_roof` | Soldiers | 2 | Gravel crunch x1.7. |
| `squad_march` | Soldiers | 1 | ~40 soldiers' steps + gear layered: the hectic miniature patter of a big squad push. |
| `gear_rattle` | Soldiers | 4 | Chainmail / belt / keys / buckle clicks x1.7 - webbing and kit. |
| `vo_contact` | Soldiers | 2 | "Target engaged!" / "Look out!" (Kenney voiceover, CC0) pitch x1.42, tempo x1.14. |
| `vo_orders` | Soldiers | 6 | "Go go go!", "Cover me!", "Suppressing fire!", "Get down!", "Hold!", "Fire in the hole!". |
| `vo_ammo` | Soldiers | 3 | "Reloading!" / "Call for backup!" - NOTE: no CC0 recording of the word "Ammo!" found yet. |
| `vo_kill` | Soldiers | 4 | "Target destroyed!", "Gotcha!", cheer, "Oh alright!". |
| `vo_panic` | Soldiers | 5 | "Please help somebody!", "Come on, let's run!", "No no no...", yells (nocturnalvanguard / arcadeparty). |
| `vo_hurt` | Soldiers | 4 | Pain grunts (qubodup strain/hurt) pitch x1.42. |
| `vo_death` | Soldiers | 3 | Death cries (arcadeparty humanDeath, grunts of male death). |
| `radio_chirp` | Soldiers | 3 | Radio squelch + static burst, band-limited 300 Hz-3 kHz. |
| `plane_flyover` | Supply | 2 | Prop-plane pass tape x1.35 (toy-like RC buzz) with pan sweep, low layer -12 dB keeps it big. |
| `chute_deploy` | Supply | 3 | Fabric snap: swish + heavy cloth x1.4. |
| `chute_flutter` | Supply | 1 | Cloth rustle looped with a 9 Hz flap tremolo. |
| `crate_thud` | Supply | 3 | Wooden crate thud x1.3 + small low layer (-8 dB). |
| `container_land` | Supply | 2 | Steel slam x1.2 + metal debris + strong low layer (-3 dB): the one supply sound with real weight. |
| `sledgehammer` | Engineering | 3 | Metal hammering hits (bart workshop / rubberduck) x1.5. |
| `shovel` | Engineering | 3 | Shovel dig + gravel scoop x1.5. |
| `cutting_torch` | Engineering | 1 | Gas jet x1.4 + continuous spark crackle. |
| `pry_bar` | Engineering | 3 | Metal scrape / drag (workshop) x1.5. |
| `sandbag_place` | Engineering | 3 | Heavy sack thump + sand shuffle. |
| `gabion_place` | Engineering | 2 | Wire mesh clatter + gravel pour. |
| `gabion_done` | Engineering | 1 | Final clank + settling gravel + a satisfied tap. |
| `car_dismantle` | Engineering | 3 | Ratchet + metal drops + short drill. |
| `fuel_siphon` | Engineering | 1 | Trickling liquid + glugging bubbles x1.3. |
| `jerrycan_slosh` | Engineering | 3 | Bottle shake recordings x1.2 - a little fuel can. |
| `tower_climb` | Structures | 2 | Ladder creaks + wood steps x1.6. |
| `tower_creak` | Structures | 3 | Tree creak + wood squeak x1.4 - strained timber. |
| `tower_collapse` | Structures | 2 | Breaking + cracking + falling timbers x1.4, low layer -6 dB. |
| `gen_start` | Structures | 2 | Engine crank (car engine start) x1.4 into the generator loop. |
| `gen_run` | Structures | 1 | Small petrol generator x1.35 - buzzy little engine. |
| `gen_stop` | Structures | 1 | Run + machine shutting down x1.35. |
| `gen_out_of_fuel` | Structures | 2 | Engine coughs and sputters (gated run), then dies. |
| `floodlight_hum` | Structures | 1 | Electric buzz looped, x1.1, with a faint 50 Hz-ish body. |
| `amb_day` | Environment | 1 | Wind x1.2 + birds x1.4 + far tiny car alarm + distant tiny scream - a quiet street. |
| `amb_night` | Environment | 1 | Crickets x1.3 + low wind + distant tiny howl and groan. |
| `car_alarm` | Environment | 2 | Car signal / siren x1.5 - a toy-sized alarm. |
| `distant_scream` | Environment | 3 | Screams pitched x1.42, lowpassed, roomy - far off in the city. |
| `gas_hiss` | Environment | 1 | Steam hiss x1.3, filtered. |
| `gas_bubble` | Environment | 1 | Gastric bubbling + bubble loop x1.3 - rot gas from corpses. |
| `ui_tab` | UI | 3 | Model-kit toggle switch x1.3 + small body. |
| `ui_hover` | UI | 3 | Tiny dry tick x1.4. |
| `ui_select` | UI | 3 | Small metal latch x1.4 + body. |
| `ui_purchase` | UI | 3 | Crisp latch ka-chunk with body, then a small cash tick (coin). |
| `ui_refused` | UI | 2 | Short muted double buzz (error buzz lowpassed) + dull thunk. |
| `ui_place_valid` | UI | 2 | Light toggle snick + tiny clink. |
| `ui_place_invalid` | UI | 2 | Dull low buzz + muffled clunk. |
| `ui_place_confirm` | UI | 3 | Wooden thud with real low body + latch tick. |
| `ui_rotate` | UI | 3 | Ratchet tooth x1.4. |
| `ui_squad_rifle` | UI | 2 | Per-class chirp: its own latch/click + a tiny pitched blip. |
| `ui_squad_mg` | UI | 2 | Per-class chirp: its own latch/click + a tiny pitched blip. |
| `ui_squad_sniper` | UI | 2 | Per-class chirp: its own latch/click + a tiny pitched blip. |
| `ui_squad_engineer` | UI | 2 | Per-class chirp: its own latch/click + a tiny pitched blip. |
| `ui_squad_flame` | UI | 2 | Per-class chirp: its own latch/click + a tiny pitched blip. |
| `ui_order_move` | UI | 2 | Quick switch double-tick. |
| `ui_order_attack` | UI | 2 | Sharp metal latch snap + body. |
| `ui_order_garrison` | UI | 2 | Little door latch closing + clink. |
| `ui_pause_open` | UI | 1 | Panel switch up + body. |
| `ui_pause_close` | UI | 1 | Panel switch down + body. |
| `alert_attack` | UI | 1 | Tiny alarm blip (siren x1.4) over a latch snap. |
| `alert_breach` | UI | 1 | Glitchy double warning + metal clunk. |
| `alert_ammo` | UI | 1 | Question blip + tiny dry-fire click. |
| `alert_casualty` | UI | 1 | Low bong with weight. |
| `ui_upgrade_done` | UI | 2 | Ratchet zip + latch + coin ping. |
| `sting_daynight` | UI | 2 | Short percussive jingle (Kenney jingles), dry, with body. |
| `sting_gameover` | UI | 1 | Descending steel-drum jingle (Kenney jingles STEEL07) slowed x0.9 (heavier), low body, short room. |
| `veh_engine` | Vehicles | 1 | Car engine loop x1.2 with a low layer; pitched by speed in game (idle .. fast). |
| `veh_engine_start` | Vehicles | 1 | Car engine start-up x1.25 into the engine loop. |
| `veh_engine_stop` | Vehicles | 1 | Car engine turning off x1.25. |
| `veh_door_open` | Vehicles | 2 | Car door open (latch + swing) x1.5, tiny room. |
| `veh_door_close` | Vehicles | 2 | Car door slam x1.5 (heavy, metallic), tiny room. |
| `power_click` | Structures | 2 | R19 #8: soft miniature relay click (Kenney switches x1.15 / x0.95, lowpassed 3 kHz, tiny body); the only sound when generators / lights switch. |
| `turret_mg` | Weapons | 4 | One round of the gun Humvee's M2-style heavy MG: full-power rifle shots (.30-06 / 7.62x54R) at tape x1.38 (heavier than the squad MG x1.5 and the rifle x1.7), chest boost, naval-gun thump (-7 dB re the shot, lowpassed) + low layer at original pitch (-9 dB re the shot), tail cut to 0.3 s so rounds at ~500 rpm stay distinct. |
| `runner_shriek` | Zombies | 5 | R20 runner spotting a target: human evil screeches (nocturnalvanguard) / a ghoul shriek (darsycho), rubberband pitch x1.38 (shriller than the walker's x1.3 aggro), cut to ~0.85 s. |
| `runner_step` | Zombies | 6 | One sprinting bare-foot footfall: wet squish impact slap (8 wet squish impacts, CC0) + stone heel step (Fantozzi, CC0), tape x1.7, hp 200, tiny room. Re-sourced for the release: the earlier "12 wet towel" pack ships an MIT/zlib/BSD licence file in its archive (its page says CC0); not used any more. |
| `bomber_flyover` | Abilities | 2 | R20 flying-wing jet pass, 16 s: rocket-launch roar x1.15 (qubodup) + thruster whine x1.2 (ezduzziteh) + engine rumble (gmason) + low layer -6 dB at original pitch. Steady core with 2.5 s fade-in / 4 s fade-out: the engine moves the voice along the run (distance falloff, pan, lowpass) and applies the doppler shift. |
| `bomb_whistle` | Abilities | 3 | R20 falling bomb, 1.6 s: a recorded steam whistle (bart, CC0) played back with a falling speed curve (varispeed x2.1 -> x1.15: the pitch drops about an octave as the bomb falls), air rush from a whoosh (pyranostudios) high-passed, swelling in as it nears. The glide is imposed by processing; the tone itself is the recording. |
| `bomb_blast` | Explosions | 3 | R20 HE bomb: bigger than the car blast - crack + body at tape x1.3 (car x1.45), ship-hit body (thimras), muffled-explosion sub thump and a low layer at original pitch -4 dB (car -12, chain -3), 2.4 s tail, debris rain. |
| `incendiary_whoosh` | Explosions | 3 | R20 incendiary impact: fireball whoosh (julien-matthey via diligentcircle) x1.2 + flare ignition + swish + a small pop (car-blast crack, low -12 dB) + the first second of fire roar. |
| `fire_pool` | Abilities | 1 | R20 burning pool (3.4 m): fireplace fire x1.15 + crackling x1.25 + a low roar (rocket-launch roar lowpassed 500 Hz) - bigger and deeper than the flamer's burning_puddle. |
| `giant_step_hulk` | Giants | 4 | Heavy bare-foot thud of a 5.25 m brute: mech stomp (hc) x0.95 + a low punch hit (qubodup) x0.9 + jump landing (qubodup), low layer at original pitch -8 dB, a pinch of tabletop gravel. |
| `giant_step_behemoth` | Giants | 4 | A 10.5 m knuckle-walker's step: the knuckles land (mud slap, rubberduck + low punch, qubodup, x0.9) then the foot thump 90 ms later (mech stomp x0.85 + low punch x0.8), low layer at original pitch -5 dB, gravel settling. |
| `giant_step_colossus` | Giants | 4 | A 21 m walking reactor's footfall: an earth-shaking boom - mech stomp x0.75 + low punch x0.72 + muffled distant explosion (nenadsimic) sub at original pitch, low layer -2 dB, a short ground shake (mieki256 earthquake) and a pebble / debris rattle (rubberduck, x1.7). |
| `giant_roar_hulk` | Giants | 4 | Troll roars (darsycho) at rubberband pitch x0.92 + a zombie growl (zombies sound pack) x0.85 underneath, faint irradiated crackle (steam hiss + fuse), ~1.3 s. Deeper than any small zombie (those are x1.3 up). |
| `giant_roar_behemoth` | Giants | 3 | Beast / demon growls (pauliuw) pitched down x0.78 (rubberband), a bear growl (antumdeluge, US FWS recording) x0.8 and a troll roar (darsycho) x0.72 layered, low layer at original pitch -6 dB, irradiated crackle, ~2.4 s. |
| `giant_roar_colossus` | Giants | 3 | The deep monster roar (trazzz123) / t-rex calls (caveboytup, made from CC0 alligator / lion / elk) pitched down x0.68 (rubberband), a troll roar x0.6 and a bear growl x0.65 layered, low layer at original pitch -3 dB, the hiss-crackle of the open reactor core, ~3.4 s. |
| `giant_slam_hulk` | Giants | 3 | The Hulk's double-fist ground slam: low punch hits + dull explosion (qubodup) + mech stomp at tape x0.9, low layer -6 dB at original pitch, rock breaking (rubberduck) x1.5 and tabletop pebbles. |
| `giant_slam_behemoth` | Giants | 3 | Both fists of a 10.5 m beast slam down: two slam cores 40 ms apart at tape x0.8, chunky explosion body (joth) x0.9, low layer -4 dB at original pitch, rock breaking + debris rain (x1.7) + pebbles. |
| `giant_slam_colossus` | Giants | 3 | The Colossus sumo stomp: slam core at tape x0.7, muffled explosion sub (original pitch), chunky explosion body x0.85, low layer -2 dB, earthquake shake tail (mieki256), debris rain + pebbles. |
| `giant_sac_burst` | Giants | 4 | A uranium sac pops: wet impact splat (qubodup) + slime squelches (rubberduck / starninjas) at tape x1.1, a splash of ichor (rubberduck) x1.2, then a sizzling hiss (steam release, bart) + crackle (fuse, themightyglider) fading over ~1 s; small low layer -12 dB. |
| `giant_drip` | Giants | 4 | A glowing drop lands and sizzles: a water drop (ceoxblackj) x1.3 + a tiny steam hiss / crackle puff (bart / themightyglider) x1.2, 0.4 s; very quiet in game. |
| `giant_hit` | Giants | 4 | A meaty thwack on giant flesh: punch hit (qubodup) x1.15 + wet splat (qubodup) x1.3, 0.3 s; quieter than the gun shot (impact_flesh is too small and wet for a 400-6000 hp body). |
| `giant_fall_hulk` | Giants | 2 | A 5.25 m body lands on its face: the knees (low punch x0.9), then the torso (slam core x0.85: punch + dull explosion + mech stomp) with the low layer at original pitch -6 dB, tree-fall thud (kheetor) and settling pebbles. |
| `giant_fall_behemoth` | Giants | 2 | A 10.5 m body buckles and rolls onto its side: front thump (slam core x0.85), then the big roll-over landing (slam core x0.75 + chunky explosion body x0.8), low layer -3 dB at original pitch, debris rain + pebbles. |
| `giant_fall_colossus` | Giants | 2 | A 21 m body crashes face down: slam core x0.65, chunky explosion body x0.8, muffled explosion sub at original pitch, low layer -1 dB, earthquake rumble tail (mieki256), the heaviest debris rain; the biggest landing in the game. |
| `giant_core_burst` | Giants | 2 | The Colossus' uranium core bursts: explosion crack x1.2 (tinyworlds / war-on-water) + ship-hit body (thimras) x1.1, a deep wet splash (rubberduck splash x0.8 + qubodup splat x0.85 + lo-fi squelch), muffled sub (+3 dB) + low layer at original pitch 0 dB (bigger than bomb_blast through the low end, not louder at peak), then a crackling radioactive hiss (steam release + fuse + fireplace crackle) fading over 2.5 s. |
| `giant_pool` | Giants | 1 | A glowing radiation pool sizzling and bubbling: bubble loop (bmaczero) x0.9 band-limited 160 Hz-3 kHz + small bubbles (rubberduck) x1.1 + a soft steam hiss / crackle (bart / themightyglider) with a slow tremolo; quiet. |
