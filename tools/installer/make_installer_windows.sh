#!/bin/sh
# dist/TinyTinyZombies-Setup.exe from the packaged Windows build (tools/package_public.sh windows), with makensis
# (NSIS 3; on Linux: apt install nsis). Packages first when dist/TinyTinyZombies-windows is missing.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
cd "$ROOT"
STAGE="$ROOT/dist/TinyTinyZombies-windows"
[ -f "$STAGE/ttz.exe" ] && [ -f "$STAGE/data.pak" ] || sh tools/package_public.sh windows
VERSION=$(sed -n 's/^project(TinyTinyZombies VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
OUT="$ROOT/dist/TinyTinyZombies-Setup.exe"
makensis -V2 -DSTAGE="$STAGE" -DICON="$ROOT/packaging/icons/ttz.ico" -DOUTFILE="$OUT" -DVERSION="$VERSION" tools/installer/windows.nsi
echo "installer: $OUT ($(du -h "$OUT" | cut -f1))"
