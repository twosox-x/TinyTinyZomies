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
if command -v create-dmg > /dev/null; then
  mv "$BG" "$ROOT/dist/.dmg_bg.tiff"; BG="$ROOT/dist/.dmg_bg.tiff"
  create-dmg --volname "$VOL" --volicon packaging/icons/ttz.icns --background "$BG" \
    --window-pos 200 120 --window-size 640 400 --icon-size 112 --text-size 12 \
    --icon "TinyTinyZombies.app" 160 200 --hide-extension "TinyTinyZombies.app" --app-drop-link 480 200 \
    --icon "README.txt" 560 62 --icon "EULA.txt" 80 62 --no-internet-enable "$OUT" "$SRC"
  rm -f "$BG"
else
  echo "create-dmg not found (brew install create-dmg): plain layout"
  rm -f "$BG"
  ln -s /Applications "$SRC/Applications"
  cp packaging/icons/ttz.icns "$SRC/.VolumeIcon.icns"
  command -v SetFile > /dev/null && SetFile -a C "$SRC" || true
  hdiutil create -volname "$VOL" -srcfolder "$SRC" -ov -format UDZO -imagekey zlib-level=9 "$OUT"
fi
rm -rf "$SRC"
hdiutil verify "$OUT"
echo "dmg: $OUT ($(du -h "$OUT" | cut -f1)) - shasum -a 256: $(shasum -a 256 "$OUT" | cut -d' ' -f1)"
