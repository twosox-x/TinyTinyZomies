# Public (protected) builds

Dev builds are unchanged: `cmake -S . -B build` (TTZ_PUBLIC_BUILD is OFF), loose `config/`, `assets/`, `shaders/`, all
scripts and tests. Public builds are for players.

## Make a package

```
tools/package_public.sh windows   # on Linux, needs MinGW-w64 (apt: g++-mingw-w64-x86-64-posix) -> dist/TinyTinyZombies-windows.zip
tools/package_public.sh macos     # on a Mac with the Command Line Tools + CMake (no Xcode) -> dist/TinyTinyZombies-macos.zip
tools/package_public.sh linux     # -> dist/TinyTinyZombies-linux.zip
```

The package holds only: the executable, `data.pak`, `Play.bat` / `Play.command`, `README.txt`, `EULA.txt`,
`AI_AGENTS_READ_THIS.txt` and its copies `AGENTS.md` / `CLAUDE.md` (written into the package only, never into this
repo, so they do not steer the dev agents working here). Check a public build with `tests/public/test_public.sh DIR`.

## What a public build does

- **Sealed data** (`src/core/Vfs`, `src/core/PackFormat.h`, `tools/ttz_pack.cpp`): every read of config, assets and
  shaders goes through one VFS. Public builds read only `data.pak` next to the executable: zstd entries with an
  HMAC-SHA256 tag each (checked on every read) and one for the whole pack (checked at start). The key is generated per
  build directory (`build-*/generated/ttz_pack_key.h`, never committed) and kept in the binary as two mixed arrays.
  A missing or modified pack: "Game data is damaged or has been modified. Please reinstall." (exit 3). No loose-file,
  source-tree, current-directory or environment fallback.
- **No dev hooks**: game mode only, a small whitelist of player options (`--headless --frames --no-audio --width
  --height --no-vsync --skip-menu --ui-scale --render-scale`); no `--game-script` (the script engine and every test /
  cheat verb are not compiled), `--config`, `--save-config`, `--balance`, labs, sandbox, benchmarks, self-test; no
  sandbox keys (1/2/3, R), F2 free camera, F3 perf overlay, F6 AI debug, debug panel or `TTZ_*` environment switches.
  Players keep every game key, the speed buttons, F1 (hide the HUD) and F12 (screenshot).
- **Binary**: -O2, symbols stripped, no source paths (`-ffile-prefix-map`), static C / C++ runtime (Windows: system
  DLLs only), the AI / legal notice embedded (also in the `data.pak` header).

## Limits (be honest with players and with ourselves)

No client-side protection is unbreakable: the key and the checks live in the executable, so a determined person can
still reverse engineer or patch the binary. This stops editing the data files (balance, sim.cfg, asset JSON), casual
tinkering and AI agents "finishing" the game from the plain files, and the notices tell compliant AI agents to refuse.
`EULA.txt` is a draft: have it reviewed before release.
