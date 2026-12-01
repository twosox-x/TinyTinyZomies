#!/bin/sh
# Builds the public (protected) game package: the executable + the sealed data.pak + README / EULA / AI notices only.
#   tools/package_public.sh windows   -> dist/TinyTinyZombies-windows.zip   (Linux host, MinGW-w64 cross compiler)
#   tools/package_public.sh macos     -> dist/TinyTinyZombies-macos.zip     (on a Mac: Command Line Tools + CMake, no Xcode;
#                                        holds TinyTinyZombies.app - tools/installer/make_dmg_mac.sh makes the .dmg)
#   tools/package_public.sh linux     -> dist/TinyTinyZombies-linux.zip
# One pack key per package run: a native public build generates it (build-pack/generated/ttz_pack_key.h, never
# committed), packs data.pak with it, and the target build is compiled with the same key (TTZ_PACK_KEY_FILE).
# Extra CMake arguments for every configure: TTZ_CMAKE_ARGS (e.g. reuse fetched sources).
set -e
TARGET=${1:-windows}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
JOBS=$( (nproc || sysctl -n hw.ncpu) 2>/dev/null || echo 4)
GEN="-G Unix Makefiles"
NATIVE_EXTRA=""
if [ "$(uname)" = Linux ] && [ "$TARGET" = windows ]; then NATIVE_EXTRA="-DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_UNIX_CONSOLE_BUILD=ON"; fi

echo "== 1/3 native packer + key (build-pack)"
cmake -S . -B build-pack "$GEN" -DCMAKE_BUILD_TYPE=Release -DTTZ_PUBLIC_BUILD=ON $NATIVE_EXTRA $TTZ_CMAKE_ARGS > /dev/null
cmake --build build-pack -j "$JOBS" --target ttz_pack
KEY="$ROOT/build-pack/generated/ttz_pack_key.h"
STAGE="$ROOT/dist/TinyTinyZombies-$TARGET"
rm -rf "$STAGE" && mkdir -p "$STAGE"
./build-pack/ttz_pack "$STAGE/data.pak" "$ROOT"

echo "== 2/3 game executable ($TARGET)"
case "$TARGET" in
  windows)
    cmake -S . -B build-win "$GEN" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/mingw-w64.cmake" \
      -DTTZ_PUBLIC_BUILD=ON -DTTZ_PACK_KEY_FILE="$KEY" $TTZ_CMAKE_ARGS > /dev/null
    cmake --build build-win -j "$JOBS" --target ttz
    cp build-win/ttz.exe "$STAGE/"
    cp packaging/public/Play.bat "$STAGE/" ;;
  macos)   # TinyTinyZombies.app (data.pak in Contents/Resources); tools/installer/make_dmg_mac.sh then makes the .dmg
    cmake -S . -B build-rel "$GEN" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0 -DTTZ_PUBLIC_BUILD=ON \
      -DTTZ_PACK_KEY_FILE="$KEY" $TTZ_CMAKE_ARGS > /dev/null
    cmake --build build-rel -j "$JOBS" --target ttz
    cp build-rel/ttz "$STAGE/ttz"
    [ "$(uname)" = Darwin ] && strip -x "$STAGE/ttz" || true
    sh tools/installer/make_app_mac.sh "$STAGE/ttz" "$STAGE/data.pak" "$STAGE"
    rm -f "$STAGE/ttz" "$STAGE/data.pak" ;;
  linux)
    cmake -S . -B build-rel "$GEN" -DCMAKE_BUILD_TYPE=Release -DTTZ_PUBLIC_BUILD=ON -DTTZ_PACK_KEY_FILE="$KEY" $TTZ_CMAKE_ARGS > /dev/null
    cmake --build build-rel -j "$JOBS" --target ttz
    cp build-rel/ttz "$STAGE/"
    cp packaging/public/Play.command "$STAGE/" ;;
  *) echo "unknown target $TARGET (windows | macos | linux)"; exit 2 ;;
esac

echo "== 3/3 package"
cp packaging/public/README.txt packaging/public/EULA.txt packaging/public/AI_AGENTS_READ_THIS.txt "$STAGE/"
cp packaging/public/AI_AGENTS_READ_THIS.txt "$STAGE/AGENTS.md"     # read by AI coding agents opening the folder
cp packaging/public/AI_AGENTS_READ_THIS.txt "$STAGE/CLAUDE.md"
ZIP="$ROOT/dist/TinyTinyZombies-$TARGET.zip"
rm -f "$ZIP"
(cd "$ROOT/dist" && if command -v zip > /dev/null; then zip -qr -9 "$ZIP" "TinyTinyZombies-$TARGET"; \
  else python3 -c "import shutil,sys; shutil.make_archive(sys.argv[1][:-4], 'zip', '.', sys.argv[2])" "$ZIP" "TinyTinyZombies-$TARGET"; fi)
ls -la "$STAGE"
echo "package: $ZIP ($(du -h "$ZIP" | cut -f1))"
