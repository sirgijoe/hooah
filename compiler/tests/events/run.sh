#!/bin/sh
# One event loop (Dec 2026): sys.events with real sockets, children, timers and a stop signal. The fakes are in MANIFEST.txt (loop_fake.hua).
# Run alone: sh compiler/tests/events/run.sh [seconds of idling, default 3]. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; D=compiler/tests/events; T=$(mktemp -d "${TMPDIR:-/tmp}/events.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
SECS=${1:-3}
bad() { echo "FAIL events: $1"; fail=1; }
oks() { n=$((n+1)); [ "$(grep -c '^ok ' "$1")" -eq "$2" ] && ! grep -Eq '^FAIL|Sanitizer|runtime error|fault\[' "$1" || bad "$3: $(grep -Ev '^ok |^ev: ' "$1" | tr '\n' '|' | head -c 600)"; }

sh "$HS" run $D/clock_us.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '^clock_us ok' "$T/o" || bad "clock_us: $(cat "$T/o")"

# -DHUA_EV_TRACE writes a line for each time the system wait comes back; the sanitizers watch the memory of what waits
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"
printf '#!/bin/sh\nexec cc -DHUA_EV_TRACE -fsanitize=address,undefined -fno-omit-frame-pointer -g "$@"\n' >"$T/cc"; chmod +x "$T/cc"
HUA_CC="$T/cc" sh "$HS" build $D/live.hua -o "$T/live" >"$T/o" 2>&1 || { echo "FAIL events: live.hua does not build: $(tail -5 "$T/o")"; exit 1; }
export ASAN_OPTIONS="$OPTS"
timeout 60 "$T/live" mixed live >"$T/o" 2>&1; oks "$T/o" 23 "a socket, a child and a timer in one wait"
timeout 60 "$T/live" many live >"$T/o" 2>&1; oks "$T/o" 1 "40 connections and 12 children"
timeout 90 "$T/live" idle live $((SECS * 1000)) >"$T/o" 2>&1; oks "$T/o" 1 "idle"
w=$(sed '1,/^idle from here/d' "$T/o" | grep -c '^ev: wake'); n=$((n+1)); [ "$w" -eq 1 ] || bad "idle for $SECS s: the wait came back $w times, not once"
for sig in INT TERM; do
  "$T/live" stop live >"$T/o" 2>&1 & P=$!
  i=0; while ! grep -q '^ready' "$T/o" 2>/dev/null && [ $i -lt 100 ]; do sleep 0.1; i=$((i+1)); done
  sleep 0.2; kill -$sig $P; wait $P; oks "$T/o" 1 "SIG$sig"; n=$((n+1)); grep -Fq "(SIG$sig)" "$T/o" || bad "SIG$sig: $(cat "$T/o")"
done
HUA_CC="$T/cc" sh "$HS" test $D/loop_fake.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '14 passed, 0 failed' "$T/o" && ! grep -q Sanitizer "$T/o" || bad "loop_fake.hua under the sanitizers: $(tail -5 "$T/o" | tr '\n' '|')"
sh "$HS" build $D/faults.hua -o "$T/faults" >/dev/null 2>&1
i=0; for want in "would wait for ever" "would wait for ever" "cannot watch a fake network" "cannot watch a real network" "1 millisecond to 366 days" "needs a fake clock"; do
  "$T/faults" $i >"$T/o" 2>&1; n=$((n+1)); grep -Fq "fault[R814]" "$T/o" && grep -Fq "$want" "$T/o" || bad "faults $i: $(cat "$T/o")"; i=$((i+1))
done

[ $fail -eq 0 ] && echo "PASS events ($n checks)"
exit $fail
