#!/bin/sh
# Assembles TinyTinyZombies.app from a macOS public build (runs on any host; ad-hoc signs only on a Mac):
#   tools/installer/make_app_mac.sh TTZ_BINARY DATA_PAK OUT_DIR   -> OUT_DIR/TinyTinyZombies.app
#     Contents/Info.plist, Contents/MacOS/ttz, Contents/Resources/{data.pak, ttz.icns, EULA.txt, README.txt, notices}
# The game finds data.pak in Contents/Resources (src/core/Vfs.cpp looks beside the executable, then ../Resources).
# NOT a Developer ID signature / notarization: on a Mac the bundle gets an ad-hoc signature only (Apple Silicon will
# not run unsigned arm64 code at all); Gatekeeper still asks the player to allow it once (README.txt).
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
BIN=$1; PAK=$2; OUT=$3
[ -f "$BIN" ] && [ -f "$PAK" ] && [ -n "$OUT" ] || { echo "usage: make_app_mac.sh TTZ_BINARY DATA_PAK OUT_DIR"; exit 2; }
VERSION=$(sed -n 's/^project(TinyTinyZombies VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")
APP="$OUT/TinyTinyZombies.app"
rm -rf "$APP"; mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
sed "s/@VERSION@/$VERSION/g" "$ROOT/packaging/macos/Info.plist" > "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"
cp "$BIN" "$APP/Contents/MacOS/ttz"; chmod 755 "$APP/Contents/MacOS/ttz"
cp "$PAK" "$APP/Contents/Resources/data.pak"
cp "$ROOT/packaging/icons/ttz.icns" "$APP/Contents/Resources/ttz.icns"
for f in EULA.txt README.txt AI_AGENTS_READ_THIS.txt; do cp "$ROOT/packaging/public/$f" "$APP/Contents/Resources/"; done
if [ "$(uname)" = Darwin ]; then
  codesign --force --deep --sign - "$APP"
  codesign --verify --verbose "$APP"
fi
echo "app: $APP"
