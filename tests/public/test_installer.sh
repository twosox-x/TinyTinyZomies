#!/bin/sh
# Windows installer checks (no Wine here): Setup.exe's payload is byte-identical to the packaged files, and that payload
# passes the 11 public checks - its data.pak driven by a native public ttz built with the same pack key (build-pack),
# the binary checks on the payload's own ttz.exe.
#   tests/public/test_installer.sh [dist/TinyTinyZombies-Setup.exe]   (after tools/installer/make_installer_windows.sh)
ROOT=$(cd "$(dirname "$0")/../.." && pwd); cd "$ROOT"
SETUP=${1:-dist/TinyTinyZombies-Setup.exe}; STAGE=dist/TinyTinyZombies-windows; T=$(mktemp -d); FAIL=0
ok() { echo "PASS $1"; }; bad() { echo "FAIL $1"; FAIL=1; }
python3 tools/installer/nsis_payload.py "$SETUP" "$T/x" > /dev/null || { echo "FAIL cannot read $SETUP"; exit 1; }
(cd "$T/x" && sha256sum block_* | cut -d' ' -f1) > "$T/have"
for f in ttz.exe data.pak README.txt EULA.txt AI_AGENTS_READ_THIS.txt AGENTS.md CLAUDE.md; do
  grep -q "$(sha256sum "$STAGE/$f" | cut -d' ' -f1)" "$T/have" && ok "payload carries $f (identical)" || bad "payload: $f missing / different"
done
python3 - "$SETUP" packaging/icons/ttz.ico "$STAGE/ttz.exe" <<'PY' && ok "icon in Setup.exe and ttz.exe" || bad "icon missing"
import struct, sys
ico = open(sys.argv[2], "rb").read(); n = struct.unpack("<H", ico[4:6])[0]
imgs = [ico[o:o + s] for s, o in (struct.unpack("<II", ico[6 + 16 * i + 8:6 + 16 * i + 16]) for i in range(n))]
setup, exe = open(sys.argv[1], "rb").read(), open(sys.argv[3], "rb").read()
sys.exit(0 if all(i in exe for i in imgs) and any(i in setup for i in imgs) else 1)
PY
# the 11 public checks on the payload: data.pak from the installer + the same-key native ttz; binary checks on ttz.exe
mkdir -p "$T/b" && cp build-pack/ttz "$T/b/ttz" && cp "$(ls -S "$T/x"/block_* | head -1)" "$T/b/data.pak"
cmp -s "$T/b/data.pak" "$STAGE/data.pak" || bad "largest payload block is not data.pak"
OUT=$(sh tests/public/test_public.sh "$T/b"); echo "$OUT" | sed 's/^/  native+payload pak: /'
echo "$OUT" | grep -q FAIL && FAIL=1
E="$T/x/$(cd "$T/x" && for b in block_*; do cmp -s "$b" "$ROOT/$STAGE/ttz.exe" && echo "$b"; done | head -1)"
[ "$(strings "$E" | grep -c "$ROOT")" = 0 ] && ok "payload ttz.exe: no source paths" || bad "payload ttz.exe: source paths"
strings "$E" | grep -q "NOTICE TO AI AGENTS" && ok "payload ttz.exe: notice embedded" || bad "payload ttz.exe: notice missing"
rm -rf "$T"; exit $FAIL
