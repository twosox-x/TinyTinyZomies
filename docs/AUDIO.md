# Audio (Phase 2, sessionD/sound)

Approved sound set: docs/SOUND_APPROVALS.md. Sources: docs/SOUND_SOURCES.md. Pipeline: tools/audio/.

## Code
- `src/audio/Audio.{h,cpp}`: SDL3 audio stream (48 kHz stereo float), software mixer, stb_vorbis decoding of
  `assets/audio/sfx/<category>/<id>_<n>.ogg` (all variations loaded at start), buses sfx / voice / ambience / ui / music.
- `src/audio/GameAudioBridge.{h,cpp}`: the only adapter. Reads `TickEvents` (shots, kills, fx, cues) and the sim stats
  (live zombies, roof-edge falls, reanimations) at the end of `GameWorld::tick` and calls `audio::emit`.
- `GameEvents.h`: `AudioCue` / `AudioCueKind` + `TickEvents::cues` for events with no other source. The bridge consumes
  and clears them. Producers can push cues from their own modules; a missing cue is silent.
- Hooks, all marked `// [SOUND HOOK]`: main.cpp (`--no-audio`), App.h (`noAudio`), App.cpp (init, car blasts,
  per-frame listener, shutdown), GameWorld.cpp (one `bridgeTick` call), HudBar.cpp (card / selection / digit-key
  clicks, refused, tab switch), CMakeLists (two sources).

## Mix
- Positional: pan + distance falloff around the camera target; the audible radius grows with camera height.
- Camera height crossfade: individual voices / steps / impacts fade and lowpass as the camera rises (weapons less);
  aggregated loops (horde small / medium / swarm, squad march) take over.
- Horde aggregation: three layered loops driven by the live zombie count and camera height, never one voice per zombie.
  Footsteps are aggregated into the squad-march loop by step rate.
- Explosions: 3 blasts within 2 s -> chain reaction sound (deep layer) + debris; otherwise car explosion + fire whoosh.
- Voice limit 48, priority stealing, per-event rate limits and instance caps, variation without immediate repeats,
  master peak limiter.

## Test
Headless (dummy driver): `./build/ttz --city <synthetic city> --game --headless --count 1 --game-sync --game-script tests/game/b1_combat_loop.txt`
prints `audio: driver dummy, device open, ...` at start and `audio: stats ...` / `audio: events ...` counters at exit.

## Music now (owner 2026-11-28, later the same day): playlist mode
The adaptive switching did not work for the owner. `music.json` "mode": "playlist": The Infection plays in full from
the start, fades out over its last 8 s, then 15 minutes (gapSeconds 900) without music, then plays again. First song 5 s
after start. Battle intensity no longer changes the music. More songs: add their ids to playlist.order. The adaptive
mode below is kept in the code ("mode": "adaptive") for later, not used.

## Adaptive music (first version, now disabled)
- Tracks: the owner's "The Infection" (default, tier 0) and "The Last Stand" (high intensity, tier 1), used as supplied
  (transcoded Opus -> Ogg Vorbis only; no pitch / speed / level edits). `assets/audio/music/music.json` holds every value:
  tracks, tiers, bar grid, entry / loop points, intensity weights, thresholds, holds, cooldown, crossfade bars, ducking.
  A new composition = a new entry with the next tier; no code change.
- `src/audio/Music.{h,cpp}` (MusicDirector). Intensity = weighted, normalised rates of what the game already reports to
  audio: shots, zombie kills, explosions, live zombies (only while there is shooting), soldier casualties (soldier pool
  alive -> dead in the bridge), breaches / territory lost (bad territory notices -> AlertBreach cue). Smoothed (rise 3 s,
  fall 12 s). Music is its own bus, never a NoiseEvent: it cannot attract zombies.
- Escalate: intensity (smoothed and live) > 0.55 for 12 s; de-escalate: < 0.28 for 25 s; at least 30 s on a track.
  Switches wait for the next bar line (both tracks 92.3 BPM, bar 2.6 s) and crossfade over 4 bars (up) / 8 bars (down).
  Each track keeps its playhead (resumes where it was, snapped to its bar grid); The Last Stand enters at 18.8 s (after its
  quiet intro). Loops: Infection 27.35-120.49 s, Last Stand 71.29-154.37 s (bar-aligned, most similar 2-bar context found
  by chroma / MFCC analysis), 1-bar crossfade at the seam. The track endings are not heard in endless play.
- Mix: music volume -9 dB by default, `audio::setMusicVolume()`, ducked up to -5 dB under loud sfx / voices.
  Manual intensity for testing: `audio::setMusicIntensity(v)` (v < 0 = automatic).
- Test: `tests/audio/music_director_test.cpp` (build line in the file) now checks playlist mode: start delay, full song,
  900 s break, song again, no adaptive switching. (The adaptive-mode test passed before it was disabled.)

## Horde mix (owner feedback 2026-11-28)
Zoomed out, the horde now gets quieter and muffled (swarm layer max 0.5 x a height falloff, lowpass down to ~1 kHz at the
top camera height) instead of louder.

## AudioCue producers (sessionD/sound2, owner order "no silent sounds")
All marked `// [SOUND HOOK]`, one line each:
- Zombie aggro / attacks on soldiers: GameAudioBridge reads the horde's soldier contacts (8 m ring newly occupied -> aggro;
  attackers in reach -> attack, throttled). Walls: Fortify.cpp pressure loop -> ZombieAttackWood (cheap), Sandbag
  (reinforced), Metal (gate).
- Reanimation.cpp: dead soldier starts to rise -> ZombieReanimate. Zombie corpses rising and roof-edge falls come from the
  sim counters (reactivated, fallSplats) in the bridge.
- Structures.cpp: generator start / stop transitions, out of fuel, tower collapse, tower climb start, tower creak under
  pressure (audio rate-limits).
- Deploy.cpp: squad drop -> PlaneFlyover + ChuteDeploy; roof jump -> ChuteDeploy. Logistics.cpp: airdrop crate and
  container -> PlaneFlyover + ChuteDeploy; container touchdown -> ContainerLand.
- Day / night sting: the bridge detects 18:00 / 06:00 crossings of the time of day.
- "Ammo!": no CC0 recording exists (OpenGameArt searched again 2026-11-28). CalloutAmmo plays a short radio squelch with
  the miniaturised "Reloading!" / "Call for backup!" lines. Reload, EmptyClick, SoldierHurt and callouts are produced by
  session C in its own files.

## How to test on a Mac
Build (once): `cmake -S . -B build -G Xcode` then `cmake --build build --config Release`. Sound uses CoreAudio through
SDL3; nothing else to install. Assets load from `assets/audio/sfx` (102 sounds) and `assets/audio/music` relative to the
repo, so start the game from the repo root.

- Play with sound: `./build/Release/ttz --map city --game`
- Without sound: add `--no-audio` (every audio call becomes a no-op; gameplay is identical, see the counters below).
- Hear a night base / day-night sting quickly: `--tod 17.9 --tod-speed 10` (crosses 18:00 within seconds).
- Music: The Infection starts 5 s after launch, plays once (3:15), fades out, then 15 min without music (tune in
  `assets/audio/music/music.json`: `playlist.gapSeconds`, `fadeOutSeconds`, `startDelaySeconds`, `musicVolumeDb`).
- Volume: there are no volume hotkeys. The pause menu's settings have a Music slider; Master / Sfx / Voice / Ambience /
  UI sliders come with session E's settings menu (API: `audio::setBusVolume`, `audio::setMasterVolume`). Use the macOS
  volume keys for the overall level.
- What to listen for: zoom in on a squad (individual squeaky voices, shots, footsteps), zoom out over a horde (the
  swarm gets quieter and muffled), blow up cars (single pop vs. chain reaction with the deep layer), drop a supply
  crate / container (plane, parachute, landing), build a generator + floodlight at night, let zombies hit a wall.
- Headless check (no speakers needed): add `--headless --count 1 --game-sync --game-script tests/game/b1_combat_loop.txt`;
  at exit the log prints `audio: stats ...` (voices, rate limits, stolen / dropped) and `audio: events ...` (one counter
  per sound event). `tests/game/audio_horde_stress.txt` runs ~2000 zombies against three squads.
- Unit tests (build lines inside the files): `tests/audio/music_director_test.cpp` (playlist timing) and
  `tests/audio/voice_limit_test.cpp` (48-voice saturation: explosions / UI / alerts are never stolen or dropped).

Results 2026-11-28 (lavapipe, headless): b1_combat_loop peakVoices 9, rateLimited ~200, stolen 0. audio_horde_stress (~2000
zombies, 3 squads, synthetic city): 960 rifle + 586 MG shots, 588 kills, peakVoices 11 / 48, rateLimited 1047, stolen 0,
dropped 0, stolenImportant 0, droppedImportant 0. voice_limit_test (worst case, 48 voices pinned): stolenImportant 0,
droppedImportant 0. Baked city: b6_roof_fall ZombieFall 123 (4/4), b2_gate ZombieAttackMetal 44 + Sandbag 15 (10/10),
b4_gate_car 16/16.

## Round 16 fixes (owner Mac play test, 2026-11-28)
- #8 glitchy music / #5 audio lag: mixing moved from the game thread to SDL's audio-thread callback. The game thread
  only queues commands and updates a small control block under a mutex (microseconds); frame hitches (zooming, loading)
  can no longer starve the stream. Work per callback: commands + 256-frame sub-blocks, O(voices).
- #11 horde: the horde loops follow the zombies in view (renderer readback `visibleAgents`) or within 8 m of soldiers,
  not the whole simulated population; none -> silence. Horde gains follow the camera within ~0.25 s.
- #12 / #17 constant voices: callouts now have global spacing (contact 8 s, kill 6 s, orders 4 s, ammo 20 s, hurt 3 s,
  panic 25 s). Panic uses male yells only (the pleading lines read as a screaming girl). The day ambience no longer
  contains the distant scream or the car alarm. The squad-march loop needs a crowd (>= 6 steps / s).
- #18 alerts: under-attack and breach alerts are soft two-note plucks; every alert kind at most once per 25 s and any
  alert at most once per 10 s; the breach alert only for real breaches (not "income paused"); the radio squelch no
  longer plays with the ammo callout (and at most once per 30 s).
- #15 sirens: `audio::setSirens(positions)` each frame; the nearest 4 get positional `siren_loop` voices.

## Humvee (GAME_DESIGN 14f, increment 2b)

- Engine: `audio::setEngines()` (GameWorld, every tick) gets every Ready Humvee with crew aboard; the nearest three play
  `veh_engine` as a 3D loop. Load = speed / 16 m/s (+0.15 while driving): pitch 0.82x idle .. 1.37x flat out (resampled
  voice, `Voice::rate`), level rises with it; smoothed over ~0.4 s. No crew: no engine.
- Cues (`AudioCueKind::Vehicle*`, Vehicles.cpp): engine start (first soldier in) / stop (last one out), door open / close
  at each door (on every door state change), ram (heavy metal crunch + the impact), run-over (gore splat per kill),
  zombies pounding the hull (`ZombieAttackMetal`, every 0.45 s while any press on it).
- Sources: ggbotnet "Car Sound Effects Pack (Low Quality)", CC0 (docs/SOUND_SOURCES.md). Recipes `veh_*` in
  tools/audio/recipes.py. Not yet heard by the owner: levels are first guesses.

## Lights / power (owner R19 #8, third report)

- Generators / floodlights switching on or off (forced, out of fuel, dusk / dawn) play only `power_click` (soft relay
  click, -4 dB, positional); the generator hum loop fades in / out (~0.3 s). The old gen_start / gen_stop /
  gen_out_of_fuel sounds are no longer used.
- The day / night jingle (`sting_daynight`) is silent (the event still drives the ambience crossfade and the music
  director). All Alert* beeps stay silent (R18 #5).
- Verify: `TTZ_CUELOG=1 ./build/ttz ... --game-script tests/game/r19_power_cues.txt` logs every sound event
  ("audio-event <Ev> -> <sound>") and UI sound ("audio-ui <name>").

## Runner zombies (R20, Session B producer; sounds: Session D, docs/AUDIO.md "R20 sounds" on sessionD/r20-sounds)
- `AudioCueKind::RunnerShriek` (src/game/Runners.cpp RunnerSystem::tick): a runner first spots a target (its GPU
  awareness goes from not pursuing to pursuing an attractor), once per acquisition, pos = the runner, intensity 1. No
  game-side throttle: the audio engine rate-limits.
- `AudioCueKind::RunnerFootfall` (same function): every foot contact of the runner/sprint clip a runner plays (clip events
  0 s and 0.27 s of the 0.54 s cycle, clip time from the gait phase as char_pose.comp), pos = the runner.

## R20 sounds (gun Humvee, runners, bombardment)

Every R20 sound is a cue: push `game::AudioCue{kind, pos, intensity}` onto `TickEvents::cues` (`ctx.events->cues`) from
your own module, one line, marked `// [SOUND HOOK]`. `pos` is a world position (y = height). The bridge maps the kind to an
`audio::Ev` (`cueEv` in GameAudioBridge.cpp); the engine does all rate limiting, so fire the cue every time the thing
happens and never throttle on the game side. No alert beeps or UI stingers for any of these (R18 / R19 rules).
`AudioCue` gained two optional fields, `vel` (m/s) and `seconds`; only BomberFlyover / FirePool read them.

| Who | AudioCueKind | When / pos / intensity | Sound, engine behaviour |
|---|---|---|---|
| D (gun Humvee) | `TurretShot` | every round the turret MG fires; pos = muzzle; intensity 1 | `turret_mg` (one round, 0.3 s). Weapon class, -4 dB, min gap 0.1 s, at most 4 voices: ~500 rpm bursts of 6-8 come out round by round and stop exactly with the gun. Distinct from the squad MG (`mg_sustained`, one burst sample per 0.6 s). |
| B (runners) | `RunnerShriek` | when a runner first spots a target; pos = runner; intensity 1 | `runner_shriek` (voice bus). At most one per 4 s among shrieks the listener can hear (an out-of-earshot shriek does not use up the 4 s). |
| B (runners) | `RunnerFootfall` | every footfall of a sprinting runner (~3.7 / s per runner: 2.6 m stride at 4.8 m/s); pos = runner; intensity 1 | `runner_step` (one bare-foot slap). Min gap 0.06 s, at most 4 voices: ~16 slaps / s in total whatever the number of runners, so a pack never spams; fades with camera height like soldier steps. |
| C (bombardment) | `BomberFlyover` | once per run, when the bomber starts its approach (z -150 m); pos = bomber position now (with its altitude); `vel` = bomber velocity (32 m/s along the run heading); intensity 1 | `bomber_flyover` (16 s). The engine moves the voice at `vel` (distance falloff, pan, distance lowpass) and applies the doppler shift from the radial speed. Nothing to update per tick. |
| C | `BombWhistle` | per bomb, 1.6 s before its impact (or at release if the fall is shorter); pos = impact point | `bomb_whistle` (1.6 s, pitch falling an octave; the clip ends at the impact). Min gap 0.12 s, at most 3 at once. |
| C | `BombBlast` | per HE bomb, at impact; pos = impact point; intensity 1 (scale ~ blast scale / 1.6) | `bomb_blast` (bigger than `car_explosion`). 3+ bombs within 2.5 s add one `debris_rain`. Its own event: bomb sticks do not trigger the car chain-reaction sound; cars set on fire by the bombs keep using `Explosion` as before. |
| C | `IncendiaryBlast` | per incendiary bomb, at impact; pos = impact point | `incendiary_whoosh` (fireball whoosh + small pop + first second of fire). |
| C | `FirePool` | once when a fire pool starts; pos = pool centre; intensity = radius / 3.4 m; `seconds` = burn time (0 = 15 s) | `fire_pool` loop. The engine keeps the pool list: the nearest 3 burning pools play, 0.6 s rise, the last 5 s burn down to silence. |

Test: `TTZ_CUELOG=1 ./build/ttz --map city --game --headless --count 1 --game-sync --game-script tests/game/r20_sounds.txt`
fires every R20 cue through the TEST HOOK verb `cue KIND X Z [INTENSITY] [VX VZ] [SECONDS]` (GameScript.cpp; BomberFlyover
is placed 22 m above the ground) and logs `audio-event <Ev> -> <sound>`; at exit `audio: stats ... missing=0`.
Ear check: `python3 tools/audio/ear_check_r20.py` writes `docs/review/ws-d/r20_mix.wav` (30 s, each sound at its game
level, rifle shot / squad MG / car explosion as references; timeline in the script header).
Sources and processing: docs/SOUND_SOURCES.md (`bomb_whistle`'s falling pitch is imposed by varispeed processing of a
recorded steam whistle). Not yet heard by the owner: levels are first guesses from the measured mix.

## Giants (irradiated giant zombies; sounds: Session D, sessionD/giants-audio)

Spec: docs/GIANTS_APPROVED.md (session E), contract: src/game/Giants.h (`GiantFxEvent`). D's FX code calls ONE helper per
event: `audio::giantAudio(const game::GiantFxEvent& e, game::TickEvents& ev)` (src/audio/GiantAudio.{h,cpp}, game side
only, in TTZ_GAME_CORE). It pushes the cue(s) for that event onto `ev.cues`; GameAudioBridge plays them at the end of the
tick and the engine does all rate limiting, so never throttle on the game side. Tier selection: one `AudioCueKind` (and one
`audio::Ev`) per sound and tier, because kMap picks one sound per Ev (variations are random within it).

| GiantFxEvent | AudioCueKind (tier) -> sound | kMap dB / class | min gap / voices | Notes |
|---|---|---|---|---|
| `Footfall` | `GiantStepHulk` -> `giant_step_hulk` | -4, Weapon | 0.25 s / 3 | heavy bare-foot thud |
| | `GiantStepBehemoth` -> `giant_step_behemoth` | -3, Weapon | 0.3 s / 3 | knuckles + foot thump |
| | `GiantStepColossus` -> `giant_step_colossus` | -3, Big | 0.45 s / 2 | earth-shaking boom + pebble rattle |
| | (all footfalls) | | shared 0.1 s | across the three tiers: any group of giants is at most ~10 thuds / s |
| `Roar` | `GiantRoarHulk` / `Behemoth` / `Colossus` -> `giant_roar_*` | -1 / -2 / -1, voice bus | 2 / 2.5 / 3 s, 1 each | pitched down x0.92 / x0.78 / x0.68 |
| `Stomp` | `GiantSlamHulk` / `Behemoth` / `Colossus` -> `giant_slam_*` | -3 / -2 / -1, Big | 0.3 / 0.4 / 0.5 s, 2 | the attack impact: ground slam + debris |
| `DeathFall` | `GiantFallHulk` / `Behemoth` / `Colossus` -> `giant_fall_*` | -3 / -2 / -1, Big | 0.3 / 0.5 / 1 s, 2 / 2 / 1 | body lands: thump + debris (Colossus biggest) |
| `SacBurst` | `GiantSacBurst` -> `giant_sac_burst` + `GiantPool` | -2, Weapon | 0.07 s / 4 | wet pop + sizzle; death pops are staggered 0.09 s |
| `Drip` | `GiantDrip` -> `giant_drip` | -8, Individual | 0.6 s / 1 | very quiet; drips the listener cannot hear are dropped without using the gap |
| `Hit` | `GiantHit` -> `giant_hit` (intensity 0.7 + 0.5 x scale, 0.6..1.3) | -6, Individual | 0.08 s / 3 | meaty thwack below the rifle shot (impact_flesh is too small and wet for a giant) |
| `CoreBurst` | `GiantCoreBurst` -> `giant_core_burst` + `GiantPool` | -2, Big | 1 s / 2 | bigger than bomb_blast through the low end and length, not louder at peak |
| (pools) | `GiantPool` -> `giant_pool` loop | -4 x intensity | nearest 2 | radiation pool sizzle; intensity 0.8 / 1.0 / 1.2 (sac pool by tier), 1.5 (core); `seconds` 12 (GiantFx::Pool life); 0.4 s rise, last 3 s fade |

Priorities: slams / falls / core burst / Colossus roar are prio 4-5 (never stolen by small sounds). Colossus fall and the
core burst also feed the music director as explosions.
Sounds and sources: docs/SOUND_SOURCES.md (`giant_*`), recipes in tools/audio/recipes.py ("GIANTS"): the giants are not
miniaturised like small zombies; bodies are slowed / pitched down and every weight-bearing sound keeps a low layer at the
original pitch (Hulk -8 dB, Behemoth -5 dB, Colossus -2 dB), while gravel / debris / crackle stay tabletop-small.
Test: `TTZ_CUELOG=1 ./build/ttz --map city --game --headless --count 1 --game-sync --game-script tests/game/giants_sounds.txt`
fires every giant cue (`cue KIND X Z [INTENSITY] [VX VZ] [SECONDS]`) and every GiantFxEvent kind through the helper
(TEST HOOK verb `giantfx KIND TIER X Z [SCALE]`), logs `audio-event <Ev> -> <sound>`; at exit `audio: stats ... missing=0`.
Ear check: `python3 tools/audio/ear_check_giants.py` writes `docs/review/ws-d/giants_mix.wav` (41 s, each sound at its game
level, rifle shot and HE bomb blast as references; timeline in the script header). Not yet heard by anyone: levels are first
guesses from the measured mix.
