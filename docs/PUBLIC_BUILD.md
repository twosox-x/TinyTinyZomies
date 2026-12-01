# Public (protected) builds

Dev builds are unchanged: `cmake -S . -B build` (TTZ_PUBLIC_BUILD is OFF), loose `config/`, `assets/`, `shaders/`, all
scripts and tests. Public builds are for players.

## Make a package

```
tools/package_public.sh windows   # on Linux, needs MinGW-w64 (apt: g++-mingw-w64-x86-64-posix) -> dist/TinyTinyZombies-windows.zip
tools/package_public.sh macos     # on a Mac with the Command Line Tools + CMake (no Xcode) -> dist/TinyTinyZombies-macos.zip (the .app)
tools/package_public.sh linux     # -> dist/TinyTinyZombies-linux.zip
```

The package holds only: the executable, `data.pak`, `Play.bat` / `Play.command`, `README.txt`, `EULA.txt`,
`AI_AGENTS_READ_THIS.txt` and its copies `AGENTS.md` / `CLAUDE.md` (written into the package only, never into this
repo, so they do not steer the dev agents working here). Check a public build with `tests/public/test_public.sh DIR`.

## Installers and the app icon

```
tools/installer/make_installer_windows.sh   # Linux or Windows, needs NSIS 3 (apt: nsis) -> dist/TinyTinyZombies-Setup.exe
tools/installer/make_dmg_mac.sh             # on a Mac, after `package_public.sh macos` -> dist/TinyTinyZombies.dmg
tools/icons/make_icons.py                   # Pillow: regenerates packaging/icons/* and the .dmg background
```

- **Icon**: `tools/icons/make_icons.py` draws every size natively from `assets/ui/logo.png` (its 61 x 22 pixel grid,
  integer-scaled) on a night-city plate; 16-48 px use the logo's "Z". Outputs `packaging/icons/ttz.ico` (16-256),
  `ttz.icns` (16-1024, PNG chunks, no `iconutil` needed), `icon_1024.png`, `preview.png`. `ttz.exe` carries the icon
  and version info (`packaging/windows/ttz.rc`, Windows public builds).
- **Windows** (`tools/installer/windows.nsi`): per-user install in `%LOCALAPPDATA%\TinyTinyZombies` (no UAC), EULA
  page, Start Menu + Desktop shortcuts, uninstaller registered under HKCU (Settings > Apps), "Run Tiny Tiny Zombies"
  on the finish page. It installs the packaged files unchanged (the sealed `data.pak` with them). Saved settings live in
  `%APPDATA%\TinyTinyZombies` and survive uninstall.
- **macOS**: `package_public.sh macos` builds `TinyTinyZombies.app` (`tools/installer/make_app_mac.sh`):
  `Contents/MacOS/ttz`, `Contents/Resources/{data.pak, ttz.icns, README / EULA / notice}`, `Info.plist`
  (`com.twosox.tinytinyzomies`, macOS 11+). The game looks for `data.pak` beside the executable, then in
  `../Resources` (same verification either way). On a Mac the bundle gets an ad-hoc signature only (needed for arm64
  code to run at all); `make_dmg_mac.sh` builds the disk image (create-dmg layout with the drag-to-Applications
  background, or a plain hdiutil image without it).
- **Not signed**: no Authenticode certificate and no Apple Developer ID / notarization. Players see SmartScreen
  ("More info > Run anyway") and Gatekeeper ("right-click > Open", or Privacy & Security > Open Anyway on macOS 15+);
  `README.txt`, the installer's welcome / finish pages and the .dmg background say so. Do not describe the builds as
  signed. Signing later needs a code-signing certificate (Windows) and an Apple Developer account (notarization).
- **Tests**: `tests/public/test_installer.sh` (Setup.exe payload is byte-identical to the package, icon present, and
  the payload passes the public checks with a same-key native build; `tools/installer/nsis_payload.py` reads the
  installer without Wine / 7-Zip). `LAYOUT=macapp tests/public/test_public.sh DIR` runs the public checks inside an
  .app built by `make_app_mac.sh`.

## What a public build does

- **Sealed data** (`src/core/Vfs`, `src/core/PackFormat.h`, `tools/ttz_pack.cpp`): every read of config, assets and
  shaders goes through one VFS. Public builds read only `data.pak` next to the executable (or in the .app's `Contents/Resources`): zstd entries with an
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
