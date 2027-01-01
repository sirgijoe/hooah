#!/bin/sh
# Batch 1 checks: piped output is live, a detached program outlives its parent, more than 32 readers, long paths.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/batch1/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
D=compiler/tests/batch1; B="$ROOT/build/batch1"; rm -rf "$B"; mkdir -p "$B"
bad=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1: $2"; bad=1; }
for n in pipe_live pipe_live_child detached; do sh ./hua.sh build "$D/$n.hua" -o "$B/$n" >"$B/$n.log" 2>&1 || no "build $n" "$(tail -n 3 "$B/$n.log")"; done
out=$("$B/pipe_live" "$B/pipe_live_child" 2>&1); [ "$out" = live ] && ok pipe_live || no pipe_live "$out"
out=$("$B/detached" "$B/detached" "$B/det.txt" 2>&1); early=$([ -e "$B/det.txt" ] && echo yes); i=0; while [ "$(cat "$B/det.txt" 2>/dev/null)" != alive ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
[ "$out" = started ] && [ -z "$early" ] && [ "$(cat "$B/det.txt" 2>/dev/null)" = alive ] && ok detached || no detached "$out early=$early"
out=$(sh ./hua.sh run "$D/many_readers.hua" 2>&1 | tail -n 1); [ "$out" = "100 open, sum 4950" ] && ok many_readers || no many_readers "$out"
rm -rf build/long_path_probe
out=$(sh ./hua.sh run "$D/long_path.hua" 2>&1 | tail -n 1); [ "$out" = "true long 1 true true" ] && ok long_path || no long_path "$out"
rm -rf build/long_path_probe build/many_readers_probe
exit $bad
