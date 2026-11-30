#!/bin/sh
# Public build checks (owner R21). Usage: tests/public/test_public.sh BUILD_DIR   (a -DTTZ_PUBLIC_BUILD=ON build with
# ttz + data.pak). Runs in a scratch folder holding only the executable and data.pak (no loose config / assets / shaders).
B=$(cd "${1:-build-pub}" && pwd); T=$(mktemp -d); FAIL=0
ok() { echo "PASS $1"; }; bad() { echo "FAIL $1"; FAIL=1; }
cp "$B/ttz" "$B/data.pak" "$T/" && cd "$T"
# 1. runs headless from the packed data (city, HUD, military / giant models from data.pak)
./ttz --headless --frames 120 --no-audio --width 640 --height 360 > run.log 2>&1; rc=$?
[ $rc -eq 0 ] && grep -q "city: assets/city/seed1" run.log && grep -q "military lab: loaded assets/military" run.log && ! grep -q "placeholder library" run.log \
  && ok "headless run from data.pak (rc $rc)" || bad "headless run from data.pak (rc $rc, see $T/run.log)"
# 2. --game-script / --config / --save-config / --lab are rejected
for a in "--game-script x.txt" "--config c.cfg" "--save-config c.cfg" "--lab military" "--selftest"; do
  ./ttz $a > arg.log 2>&1; rc=$?
  [ $rc -eq 2 ] && grep -q "not available in this build" arg.log && ok "rejected: $a" || bad "not rejected: $a (rc $rc)"
done
# 3. one flipped byte in data.pak -> refuses with the message (exit 3)
cp data.pak good.pak
python3 -c "import os,sys; p=sys.argv[1]; n=os.path.getsize(p); f=open(p,'r+b'); f.seek(n//3); b=f.read(1); f.seek(n//3); f.write(bytes([b[0]^0x40]))" data.pak
./ttz --headless --frames 5 --no-audio > tamper.log 2>&1; rc=$?
[ $rc -eq 3 ] && grep -q "Game data is damaged or has been modified. Please reinstall." tamper.log && ok "tampered data.pak refused" || bad "tampered data.pak (rc $rc)"
# 4. a missing data.pak (loose files do not help) -> refuses
rm -f data.pak; mkdir -p config && echo '{}' > config/balance.json
./ttz --headless --frames 5 --no-audio > missing.log 2>&1; rc=$?
[ $rc -eq 3 ] && grep -q "Please reinstall" missing.log && ok "missing data.pak refused (loose config ignored)" || bad "missing data.pak (rc $rc)"
# 5. the binary: no source / build paths, symbols stripped, the AI notice embedded
[ "$(strings ttz | grep -c "$(dirname "$B")")" = 0 ] && ok "no source paths in the binary" || bad "source paths in the binary"
strings ttz | grep -q "NOTICE TO AI AGENTS" && ok "notice in the binary" || bad "notice missing from the binary"
head -c 400 good.pak | grep -q "NOTICE TO AI AGENTS" && ok "notice in the data.pak header" || bad "notice missing from data.pak"
cd / && rm -rf "$T"
exit $FAIL
