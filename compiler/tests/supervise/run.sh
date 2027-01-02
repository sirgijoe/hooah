#!/bin/sh
# plugins/supervise with real processes (Linux and macOS): a fault restarts the worker, the listening port stays with the parent (a
# client that connects while the worker is down is served by the next one), SIGTERM and SIGINT are passed on, a deaf worker is killed.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/supervise/run.sh    The client is worker.hua in mode "ask".
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
D=compiler/tests/supervise
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d "${TMPDIR:-/tmp}/supervise.XXXXXX"); PP=""; fail=0
cleanup() { [ -n "$PP" ] && kill -9 "$PP" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT
bad() { echo "FAIL supervise: $1"; fail=1; }
ok() { echo "ok   $1"; }
for n in worker parent; do sh hua.sh build "$D/$n.hua" -o "$T/$n" >"$T/build.out" 2>&1 || { bad "$n does not build: $(tail -n 5 "$T/build.out")"; exit 1; }; done
waitfor() { i=0; while [ "$(grep -c "$2" "$1" 2>/dev/null)" -lt "$3" ] && [ $i -lt 200 ]; do sleep 0.05; i=$((i+1)); done; [ "$(grep -c "$2" "$1" 2>/dev/null)" -ge "$3" ]; }
gone() { i=0; while kill -0 "$1" 2>/dev/null && [ $i -lt 200 ]; do sleep 0.05; i=$((i+1)); done; ! kill -0 "$1" 2>/dev/null; }
ask() { "$T/worker" ask "$PORT" "$1" 2>&1; }

for sig in TERM INT; do
  : > "$T/log"; : > "$T/out"
  "$T/parent" serve "$T/worker" "$T" >"$T/out" 2>&1 & PP=$!
  waitfor "$T/log" '^up' 1 || { bad "the worker did not start: $(cat "$T/out")"; exit 1; }
  waitfor "$T/out" '^port ' 1 || bad "no port line"
  PORT=$(sed -n 's/^port //p' "$T/out")
  [ "$(ask one)" = "served one" ] && ok "the worker serves the parent's port" || bad "first request: $(cat "$T/out")"
  ask die >/dev/null
  r=$(ask two)   # connects while no worker runs
  [ "$r" = "served two" ] && ok "a client that comes while the worker is down is served by the next one" || bad "after a fault: $r; $(cat "$T/out")"
  waitfor "$T/log" '^up' 2 && ok "the worker was started again" || bad "no restart"
  # waited for: what a program prints to a file is handed over about ten times a second
  waitfor "$T/out" 'R803' 1 && ok "the worker's output comes through the parent" || bad "output: $(cat "$T/out")"
  grep -q 'supervise: restart in 200' "$T/out" && ok "the restart is reported" || bad "no restart line: $(cat "$T/out")"
  kill -$sig "$PP"
  gone "$PP" && ok "the parent ends after SIG$sig" || { bad "the parent did not end: $(cat "$T/out")"; kill -9 "$PP"; }
  wait "$PP"; c=$?; PP=""
  [ $c = 0 ] && ok "exit code 0" || bad "exit code $c"
  grep -q "^asked SIG$sig" "$T/log" && ok "SIG$sig reached the worker" || bad "the worker was not asked: $(cat "$T/log")"
done

: > "$T/log"; : > "$T/out"
"$T/parent" deaf "$T/worker" "$T" >"$T/out" 2>&1 & PP=$!
waitfor "$T/log" '^deaf up' 1 || { bad "the deaf worker did not start: $(cat "$T/out")"; exit 1; }
kill -TERM "$PP"
gone "$PP" && ok "a worker that does not stop is killed after the grace time" || bad "the parent still runs: $(cat "$T/out")"
PP=""
grep -q 'killed' "$T/out" && ok "the kill is reported" || bad "no kill line: $(cat "$T/out")"
[ $fail -eq 0 ] && echo "supervise: all checks passed"
exit $fail
