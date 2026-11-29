#!/usr/bin/env bash
# ASan+UBSan sweep over tests/game/*.txt (or the scripts given as arguments) with a sanitizer build (build-asan).
#   tools/asan_sweep.sh [LOGDIR] [tests/game/X.txt ...]     env: TTZ=build-asan/ttz JOBS=2 TIMEOUT=5400
# Each script runs with the extra args documented in its header comment; one log per script; summary at the end.
set -u
cd "$(dirname "$0")/.."
LOGDIR=${1:-asan_logs}; shift || true
TTZ=${TTZ:-build-asan/ttz}; JOBS=${JOBS:-2}; TIMEOUT=${TIMEOUT:-5400}
mkdir -p "$LOGDIR"
export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=1:abort_on_error=0:halt_on_error=0}
export UBSAN_OPTIONS=${UBSAN_OPTIONS:-print_stacktrace=1:halt_on_error=0}
export LSAN_OPTIONS=${LSAN_OPTIONS:-suppressions=$PWD/tools/lsan.supp:print_suppressions=1}
scripts=("$@"); [ ${#scripts[@]} -eq 0 ] && scripts=(tests/game/*.txt)
run_one() {
  f=$1; n=$(basename "$f" .txt)
  extra=$(grep -m1 -E '^#\s+\./build[^ ]*/ttz' "$f" | grep -oE -- '--(time|width|height|ui-scale) [0-9.]+|--tod-paused' | tr '\n' ' ')
  start=$(date +%s)
  timeout "$TIMEOUT" "$TTZ" --map city --game --headless --count 1 --game-sync $extra --game-script "$f" > "$LOGDIR/$n.log" 2>&1
  echo "exit=$? secs=$(( $(date +%s) - start )) extra=[$extra]" >> "$LOGDIR/$n.log"
  echo "done $n"
}
export -f run_one; export TTZ TIMEOUT LOGDIR
printf '%s\n' "${scripts[@]}" | xargs -P "$JOBS" -I{} bash -c 'run_one {}'
echo "== summary"
for f in "${scripts[@]}"; do n=$(basename "$f" .txt); L="$LOGDIR/$n.log"
  res=$(grep -m1 -oE 'game script: [0-9]+ passed, [0-9]+ failed' "$L" || echo "no end line: $(grep -c '\[PASS\]' "$L") passed, $(grep -c '\[FAIL\]' "$L") failed")
  asan=$(grep -c 'ERROR: AddressSanitizer' "$L"); lsan=$(grep -c 'ERROR: LeakSanitizer' "$L"); ub=$(grep -c 'runtime error:' "$L")
  printf '%-28s %-36s asan=%s lsan=%s ubsan=%s %s\n' "$n" "$res" "$asan" "$lsan" "$ub" "$(tail -1 "$L")"
done
