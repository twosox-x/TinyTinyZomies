#!/bin/sh
# dist/TinyTinyZombies.dmg - run on a Mac after `tools/package_public.sh macos` (which builds TinyTinyZombies.app).
# The disk image window: the app on the left, an Applications link on the right, the "drag to Applications" background
# (packaging/macos/dmg_background*.png, from tools/icons/make_icons.py), README.txt / EULA.txt, the game icon as the
# volume icon. Uses create-dmg (brew install create-dmg) for the window layout; without it, a plain hdiutil image
# (same contents and volume icon, default Finder layout).
# Not signed with a Developer ID and not notarized: the player allows the app once (README.txt explains how).
set -e
[ "$(uname)" = Darwin ] || { echo "make_dmg_mac.sh runs on macOS (hdiutil)"; exit 2; }
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
APP="$ROOT/dist/TinyTinyZombies-macos/TinyTinyZombies.app"
[ -d "$APP" ] || sh tools/package_public.sh macos
OUT="$ROOT/dist/TinyTinyZombies.dmg"; VOL="Tiny Tiny Zombies"
SRC=$(mktemp -d); rm -f "$OUT"
cp -R "$APP" "$SRC/"
cp packaging/public/README.txt packaging/public/EULA.txt "$SRC/"
BG="$SRC/.bg.tiff"   # 1x + 2x in one TIFF (sharp on Retina)
tiffutil -cathidpicheck packaging/macos/dmg_background.png "packaging/macos/dmg_background@2x.png" -out "$BG"
made=0
if command -v create-dmg > /dev/null; then
  mv "$BG" "$ROOT/dist/.dmg_bg.tiff"; BG="$ROOT/dist/.dmg_bg.tiff"
  # create-dmg's final AppleScript (Finder window styling) can fail on some macOS / Automation-permission
  # setups (e.g. "-10006 / can't set file .background"); don't let that abort the build - fall back to a plain,
  # reliable hdiutil image below. Temporarily relax set -e for the attempt.
  set +e
  create-dmg --volname "$VOL" --volicon packaging/icons/ttz.icns --background "$BG" \
    --window-pos 200 120 --window-size 640 400 --icon-size 112 --text-size 12 \
    --icon "TinyTinyZombies.app" 160 200 --hide-extension "TinyTinyZombies.app" --app-drop-link 480 200 \
    --icon "README.txt" 560 62 --icon "EULA.txt" 80 62 --no-internet-enable "$OUT" "$SRC"
  cdstatus=$?
  set -e
  rm -f "$BG"
  { [ $cdstatus -eq 0 ] && [ -f "$OUT" ]; } && made=1 || { echo "create-dmg failed (status $cdstatus) - falling back to a plain hdiutil image"; rm -f "$OUT"; }
else
  echo "create-dmg not found (brew install create-dmg): plain layout"
  rm -f "$BG"
fi
if [ "$made" != 1 ]; then
  # plain layout: the app + an Applications link + the game icon as the volume icon, default Finder window.
  ln -s /Applications "$SRC/Applications" 2> /dev/null || true
  cp packaging/icons/ttz.icns "$SRC/.VolumeIcon.icns"
  command -v SetFile > /dev/null && SetFile -a C "$SRC" || true
  hdiutil create -volname "$VOL" -srcfolder "$SRC" -ov -format UDZO -imagekey zlib-level=9 "$OUT"
fi
rm -rf "$SRC"
hdiutil verify "$OUT"
echo "dmg: $OUT ($(du -h "$OUT" | cut -f1)) - shasum -a 256: $(shasum -a 256 "$OUT" | cut -d' ' -f1)"
