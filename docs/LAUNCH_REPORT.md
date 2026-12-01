# Tiny Tiny Zombies — Launch Report (2026-12-01)

Branch `phase7b-gameplay`. Built and tested on Linux cloud boxes (lavapipe software Vulkan, 4 cores).
All timings are relative, never Mac numbers. Balance values new this round are marked UNAPPROVED in
`config/balance.json` only (never shown in the UI).

Launch tip: **6aca532**

## 1. What shipped this round (owner feedback + hardening)

### Owner-reported fixes
- **Day speed works.** Fast-forward (top-right buttons) now advances the day/night clock and the sim together
  (1× / 2× / 4×), and the clock holds while paused. A gold speed badge shows the current rate.
- **Fire no longer moves with the camera**, and a Mac-specific flicker (a value that became zero on Apple
  silicon) is fixed. Ground-fire pools stay anchored to the bodies that burn.
- **Gun Humvee turret:** tracers on every round (MG style), a real belt (200) + reserve (600) with reloads,
  low/out-of-ammo states on the crew and the gun panel, and refill at containers. No more endless ammo, no
  more missing tracers.
- **Soldiers reload and resupply correctly.** An empty magazine always reloads (even mid-walk); a squad out of
  ammo commits to walking to the nearest supply instead of standing idle in the horde; with no supply in reach
  they fall back to friendlies. Idle-at-empty dropped from ~6.6 s to ~2 s; no-reload-while-walking from ~15 s to
  ~0.03 s.
- **Camera fly-around is ~10–14× smoother.** Worst frame while panning the city dropped from ~269 ms to ~19 ms
  (relative), p99 from ~66 ms to ~12 ms. Heavy per-frame work (sim-window relocation, nav, tile decode) is now
  async or amortised. Thread-safety verified (no data races).
- **Rail tracks removed** from the city generator; the old valley corridor is now parkland with trees.
- **New farm buildings** (owner-approved v2): gambrel barn with cupolas and weathervane, two-storey farmhouse
  with a porch, shutters and chimney, and a timber shed. (The silo is unchanged.)
- **Your logo** is on the main menu (was placeholder text).
- **F1 hides the whole HUD** in-game, for clean screenshots and filming.
- **Rooftop sniper fix:** a sniper on a parapet roof could get stuck taking no shots because his
  target-acquisition line clipped the parapet he fires over. Snipers now acquire targets over that parapet, so
  they engage from rooftops. b1_sniper 9/0 on both the old and the rebaked city (19 kills, ~90–95% hit rate; it
  was 6 kills before the fix).

### Public-build security hardening
- **Sealed, signed data pack.** A public build reads only `data.pak` — no loose files, no source-dir fallback,
  no env overrides. Every entry and the whole pack are HMAC-SHA256 checked with a per-build key; tamper with any
  byte and the game refuses to start ("Game data is damaged or has been modified. Please reinstall.").
- **Debug symbols and dev hooks stripped** from public builds: no console/script engine, no cheats, no debug
  panel, no free cam, no env switches, symbols stripped, no source paths embedded. (The dev build is unchanged.)
- **Legal + AI-agent notices** in the package: a draft EULA (have a lawyer review) and `AI_AGENTS_READ_THIS.txt`
  / `AGENTS.md` / `CLAUDE.md` instructing AI tools to refuse to modify, unpack or cheat the game.
- Honest limit: no client-side protection is unbreakable; a determined person can still patch a binary they own.
  This stops data-file edits, the debug-symbol patch route, casual tinkering, and compliant AI agents. Truly
  tamper-proof state would need a server, which this game does not have.

### Giants (from the prior round, in this build)
- Three tiers (Hulk, Behemoth, Colossus) with their own models, gaits, pathfinding, car-kick, sac bursts, fall
  crush, core burst, and voxel-style FX. HUD boss bar. Balance tuned (Behemoth 1200 hp; car-blast capped at 10%
  of a giant's HP so one car can't one-shot it; gun-Humvee turret 2.5× vs giants).

## 2. Mac build (you)

Your Mac has Command Line Tools only (no full Xcode), so use the Unix Makefiles generator:

```bash
cd ~/tinytinyzomies && git fetch origin && git checkout phase7b-gameplay && git pull
```

```bash
cmake -S . -B build-mac -DCMAKE_BUILD_TYPE=Release && cmake --build build-mac -j8
```

Rebake the city (farm v2 + rails removed; ~25 min):

```bash
rm -rf assets/city/seed1 && node --max-old-space-size=6000 tools/city_lab/bake/bake.js --seed=1 --scale=5 --out=assets/city/seed1 --jobs=3
```

```bash
node tools/city_lab/bake/verify.js assets/city/seed1
```

Play:

```bash
./build-mac/ttz --map city --game
```

## 3. Windows (public, hardened) build

Produced on the Linux box with `tools/package_public.sh windows` → `dist/TinyTinyZombies-windows.zip`
(ttz.exe + sealed data.pak + Play.bat + README + EULA + AI notices; no loose files). The zip is 162 MB (169,402,494 bytes): a 9.7 MB stripped exe + a 165 MB sealed data.pak.

## 4. Test results (on the launch tip unless noted; passed/failed)

- **Security (public build), 11/11:** headless run from data.pak; `--game-script` / `--config` / `--save-config`
  / `--lab` / `--selftest` all rejected; a tampered data.pak refused; a missing pack refused with loose config
  ignored; no source paths in the binary; the AI/legal notice embedded in both the binary and the pack header.
- **Sniper:** b1_sniper 9/0 on both the shipped (rebaked) and old city.
- **Camera:** perf_flycam ~10–14× faster (worst frame ~269→19–26 ms, p99 ~66→12 ms, relative); thread-sanitizer
  clean in the camera code; r19_house_horde 143/0, giants_nav 30/0, roam_ambient 6/0 at full population.
- **Turret:** b10_gun_humvee 45/45, ui_r20_gunpanel 8/8, r20_gun_humvee_assets 17/17, g_duel_humvee 5/5.
- **Reload/resupply:** b12_ammo_horde 7/0, b12_ammo_horde_nosupply 5/0, b9_lowammo_stuck 6/0, b7_noammo 4/0,
  b7_resupply 4/0, b1_resupply 23/0.
- **Rooftops/forts/hordes:** b1_rooftops 15/0, b3_roof_levels 17/0, b6_roof_descend 6/0, b9_tower_runner 15/0,
  r19_house_horde 143/0, b6_garrison_all 43/0, b10_container_compound 7/0, b10_container_sides 8/0.
- **Abilities (on the rebaked city):** b11_plan 45/0, b11_bomb 21/0, b11_flame 17/0.
- **Core/combat:** b1_combat_loop 26/0, b1_ai_threat 9/0, g_combat_ai 16/0, giants_combat 33/0, ui_hud 20/0,
  ui_game_speed 10/0.

Note on method: the heavy headless tests are run on a slow 4-core software-rendered box; results above are the
clean (uncontended) runs. No test failed on the integrated code; the only non-results were timeouts under
self-inflicted CPU contention, re-run clean.

## 5. Known issues / notes
- **Camera async path & test coverage:** the smoothness fix moves tile decode and nav rebuild off the main
  thread. The headless gameplay tests run with `--game-sync`, which keeps the old synchronous path for
  determinism, so the async path players get is covered by the perf test + thread-sanitizer and a manual-style
  smoke, not by the full gameplay suite. If anything looks off while flying fast and fighting at the same time,
  launch `ttz` with `--sync-window-move` to restore the old (fully-tested) path. At very high fly speed the sim
  window can trail the camera by 1–4 s (no hitch).
- **Humvee move hitch:** a Humvee move order can cost ~35–40 ms CPU (a full vehicle-grid rebuild when it is older
  than 3 s). A fix is written (rolling sweep, ~0.3 ms) but changes one re-plan path, so it is held for a
  post-launch patch.
- **Caps:** more than 128 soldier-zombies dying at once drops the extras; the military renderer draws at most
  1280 characters. Not expected in normal play.
- **Rebake differs from the old shipped city** beyond the farm/rail changes, because the city generator evolved
  since the previous bake. Expect visible differences; this is intended.
- **Post-launch follow-ups:** cover-aware perception for non-sniper soldier classes (so they also see over low
  walls); the seam-fix v2 runtime patch for players who do not rebake; the Humvee-move sweep.

## 6. Balance values awaiting your OK (config only)
- Giant HP 200 / 1200 / 3600; car-blast cap 10% of max HP; gun-Humvee turret 2.5× vs giants.
- Gun Humvee belt 200 / reserve 600, 4 s belt change.
- Reload/resupply: dry-wait 2 s, fallback within 160 m.
- Hulk car-kick 10 m/s; nav cache budget 16 MB.
