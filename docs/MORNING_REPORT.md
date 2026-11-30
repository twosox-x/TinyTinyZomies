# Morning report — 2026-11-30 (branch `phase7b-gameplay`)

All of this was built and tested overnight on Linux cloud boxes. They use software Vulkan (lavapipe) and have 4 cores each, so
any timing below is relative only. **Nothing here has run on a Mac yet.** Balance numbers new this round are marked
UNAPPROVED in `config/balance.json` only (never in the UI).

Final tip: **@@HASH@@**

## 1. Pull, build, rebake, play (Mac)

```bash
cd ~/tinytinyzomies
```

```bash
git fetch origin && git checkout phase7b-gameplay && git pull
```

```bash
cmake -S . -B build -G Xcode
```

```bash
cmake --build build --config Release
```

Rebake the city. The plazas, the building-seam fix and the giants' street fit all need the new bake (about 10–20 min):

```bash
rm -rf assets/city/seed1 && node --max-old-space-size=6000 tools/city_lab/bake/bake.js --seed=1 --scale=5 --out=assets/city/seed1 --jobs=2
```

```bash
node tools/city_lab/bake/verify.js assets/city/seed1
```

Optional self-test:

```bash
./build/Release/ttz_selftest
```

Play:

```bash
./build/Release/ttz --map city --game
```

To see the giants straight away, skip to their first nights (Hulk from day 4, Behemoth day 6, Colossus day 10) with the
**P** pace key. Or play normally: each tier is guaranteed to show up by the night after its first day.

## 2. What is new since your last build

### Giant irradiated zombies (your overnight request)
- **Three tiers**, each with its own model and gait, voxelized from the approved lab designs:
  - **Hulk:** 5.25 m, biped, double-fist slam.
  - **Behemoth:** 10.5 m knuckle-walker that rears up and slams.
  - **Colossus:** 21 m with a reactor core and a sumo stomp.
  - Leg and arm IK keeps feet planted on the city surface. Shots of each tier idle and walking between buildings at
    45 m are in `docs/review/giants/`.
- **Pathfinding:** giants use their own coarse nav built for their size. It routes around buildings and through streets the
  Colossus and Behemoth fit in, with a turn-rate limit so they don't spin.
  - Planning runs on a worker thread with bounded memory. It has had TSan and ASan passes.
  - A giant spawned before its tiles have loaded can't be targeted, damaged, drawn or alerted on until it is placed.
- **Cars:**
  - All giants kick cars out of their path as they walk; the cars spin and land wheels-down outside the footprint.
  - Behemoth and Colossus hits set a car off **15 %** of the time (measured 15.5–15.8 %).
  - Chained car fires are capped so one giant can't turn a whole street into a firestorm.
  - Trees, lamps and benches get knocked over.
- **FX in the game's voxel style:** foot-strike dust and shake, slam impact, sac drips and glowing pools, sac bursts (swell,
  ichor spray, green ring), Behemoth fall crush, Colossus core burst. They use the same voxel particle, explosion and fire
  systems as the rest of the game.
- **Combat:**
  - Sacs burst as a giant loses health, each one dealing area damage.
  - Snipers aim at sacs.
  - Soldiers keep a standoff ring and dodge wind-ups; engineers leave the aggro radius.
  - Flamers, incendiary pools and bombardment all hurt giants.
  - A giant's splash damages a crewed Humvee but spares its crew.
  - A car explosion takes at most 10 % of a giant's max HP (my decision, so a single car can't one-shot a Hulk).
  - Kill rewards: $600 / $2,000 / $6,000.
- **Spawning:** a director picks the first day per tier, the chance per night and the alive cap, keeping giants away from
  your soldiers when they appear. The HUD shows each giant's name and health with sac pips.
- **Sounds:** footsteps, roars, slams, bursts and deaths, from CC0 sources.

### Everything else since your last build
- **Boarding fix:** soldiers ordered into a Humvee or up a tower ladder keep moving while under fire and shoot on the move.
  They no longer stop to fight and abandon the order.
- **Hidden zombies:** zombies can no longer stand hidden inside buildings. Building parts that crossed a city-tile seam had
  baked as open ground; this is fixed both in the bake and at load time.
- **Performance:** fortify placement is about 3× cheaper, giant nav frame spikes are gone, and giant nav memory is bounded.
- **Release UI:** How-to-play, a New-game confirmation, a 90 s out-of-supply grace period with a tip, a colour-blind palette,
  a P key for pace, and naming fixes.
- **R18, R19 and R20:** all items in `docs/OWNER_FEEDBACK_R18.md`, `docs/OWNER_FEEDBACK_R19.md` and `docs/R20_APPROVED.md`.
  That includes the gun Humvee, runner zombies, the B-2-style Bombardment / Flame bombardment with a 160 m ceiling, and
  mouse-wheel rotation.
- Sound balance and licence audit (CC0 only).

## 3. Test results on the final tip

@@TESTS@@

## 4. Known issues / things to look at on the Mac

@@KNOWN@@

## 5. Balance values waiting for your OK (config only)
- **Giant HP:** Hulk 200 / Behemoth 900 / Colossus 3600.
  - Target: one rifle squad needs about 25 s for a Hulk; a Behemoth needs an MG team too; a Colossus needs bombardment or
    several squads.
- **Giant spawn days:** 4 / 6 / 10, with a night chance of 0.6 / 0.4 / 0.3 and an alive cap of 2 / 1 / 1.
- **Hulk kick:** 10 m/s.
- **Giant blast damage:** 200; the car-blast cap is 10 % of max HP.
- **Nav cache budget:** 16 MB.
