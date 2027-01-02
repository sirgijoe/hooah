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
sh "$HS" run $D/sleep_time.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '^sleep_time ok' "$T/o" || bad "sleep_time: $(cat "$T/o")"
if [ "$(uname)" = Linux ]; then   # a niced program: Linux may end its poll late by 0.5 % of the time limit (10 ms of 2000)
  nice -n 5 sh "$HS" run $D/sleep_time.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '^sleep_time ok' "$T/o" || bad "sleep_time, niced: $(cat "$T/o")"
fi

# -DHUA_EV_TRACE writes a line for each time the system wait comes back; the sanitizers watch the memory of what waits
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"
printf '#!/bin/sh\nexec cc -DHUA_EV_TRACE -fsanitize=address,undefined -fno-omit-frame-pointer -g "$@"\n' >"$T/cc"; chmod +x "$T/cc"
HUA_CC="$T/cc" sh "$HS" build $D/live.hua -o "$T/live" >"$T/o" 2>&1 || { echo "FAIL events: live.hua does not build: $(tail -5 "$T/o")"; exit 1; }
export ASAN_OPTIONS="$OPTS"
timeout 60 "$T/live" mixed live >"$T/o" 2>&1; oks "$T/o" 23 "a socket, a child and a timer in one wait"
timeout 60 "$T/live" many live >"$T/o" 2>&1; oks "$T/o" 1 "40 connections and 12 children"
timeout 90 "$T/live" idle live $((SECS * 1000)) >"$T/o" 2>&1; oks "$T/o" 4 "idle"
w=$(sed '1,/^idle from here/d' "$T/o" | grep -c '^ev: wake'); n=$((n+1)); [ "$w" -eq 1 ] || bad "idle for $SECS s: the wait came back $w times, not once"
for sig in INT TERM; do
  : >"$T/o"; "$T/live" stop live >"$T/o" 2>&1 & P=$!   # emptied here: the job may do it late, and the "ready" of the round before would count
  i=0; while ! grep -q '^ready' "$T/o" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
  sleep 0.2; kill -$sig $P; wait $P; oks "$T/o" 1 "SIG$sig"; n=$((n+1)); grep -Fq "(SIG$sig)" "$T/o" || bad "SIG$sig: $(cat "$T/o")"
done
HUA_CC="$T/cc" sh "$HS" test $D/loop_fake.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '16 passed, 0 failed' "$T/o" && ! grep -q Sanitizer "$T/o" || bad "loop_fake.hua under the sanitizers: $(tail -5 "$T/o" | tr '\n' '|')"
sh "$HS" build $D/faults.hua -o "$T/faults" >/dev/null 2>&1
i=0; for want in "would wait for ever" "would wait for ever" "cannot watch a fake network" "cannot watch a real network" "1 millisecond to 366 days" "needs a fake clock" "fake_source is a test call" "fake_post is a test call" "fake_post_in is a test call" "at least 1 thing" "no fake_source of this loop gave this id" "must be 0 ms or more" "only the ids that its own fake_source gave" "0 milliseconds to 366 days" "no timer of this loop has this id" "no timer of this loop has this id" "would wait for ever"; do
  "$T/faults" $i >"$T/o" 2>&1; n=$((n+1)); grep -Fq "fault[R814]" "$T/o" && grep -Fq "$want" "$T/o" || bad "faults $i: $(cat "$T/o")"; i=$((i+1))
done

# a million timers that fire once leave nothing behind (without the sanitizers, which keep freed memory)
sh "$HS" build $D/live.hua -o "$T/plain" >/dev/null 2>&1
if [ "$(uname)" = Darwin ]; then /usr/bin/time -l "$T/plain" gone x >"$T/o" 2>&1; kb=$(awk '/maximum resident/ {print int($1/1024)}' "$T/o")
else "$T/plain" gone x >"$T/o" 2>&1; kb=$(awk '/VmHWM/ {print $2}' "$T/o"); fi
oks "$T/o" 1 "a million timers that fire once"; n=$((n+1)); [ "${kb:-99999}" -lt 20000 ] || bad "a million timers that fire once take $kb KB"
HUA_CC="$T/cc" sh "$HS" test $D/cancel.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '9 passed, 0 failed' "$T/o" && ! grep -q Sanitizer "$T/o" || bad "cancel.hua under the sanitizers: $(tail -5 "$T/o" | tr '\n' '|')"

# what the window thread of Windows shares with the program, under the thread sanitizer
if [ "$(uname)" = Linux ] && printf 'int main(void){return 0;}' >"$T/t.c" && cc -fsanitize=thread "$T/t.c" -o "$T/t" 2>/dev/null && "$T/t" 2>/dev/null; then
  cc -std=gnu11 -O1 -g -w -fsanitize=thread -DHUA_PX_THREAD_TEST -I compiler/runtime $D/ring_race.c -o "$T/ring" -lm -ldl -lpthread >"$T/o" 2>&1 && timeout 120 "$T/ring" >"$T/o" 2>&1
  rc=$?; n=$((n+1)); [ $rc -eq 0 ] && ! grep -q Sanitizer "$T/o" || bad "ring_race (status $rc): $(head -c 900 "$T/o")"
else echo "SKIP events: ring_race (no thread sanitizer here)"; fi

# with a real window, on a private X server
macwindow() {   # needs somebody logged in at the screen; no key can be sent, so what is not the window wakes the wait
  HUA_CC="$T/cc" sh "$HS" build $D/live_ui.hua -o "$T/live_ui" >"$T/o" 2>&1 || { bad "live_ui.hua does not build: $(tail -5 "$T/o")"; return; }
  sh "$HS" build $D/live_ui.hua -o "$T/live_ui2" >/dev/null 2>&1
  timeout 60 "$T/live_ui" wake live_ui >"$T/o" 2>&1
  grep -q 'the window did not open' "$T/o" && { echo "SKIP events: the window part (no screen to open a window on)"; return; }
  oks "$T/o" 3 "a socket, a child and a timer with a window open"
  timeout 60 "$T/live_ui2" step x x >"$T/o" 2>&1; oks "$T/o" 5 "u.step"
  timeout 90 "$T/live_ui" idle x x $((SECS * 1000)) >"$T/o" 2>&1; oks "$T/o" 1 "idle with a window"
  w=$(sed '1,/^idle from here/d' "$T/o" | grep -c '^ev: wake'); n=$((n+1)); [ "$w" -le 3 ] || bad "idle with a window for $SECS s: the wait came back $w times"   # AppKit may have news of its own
}
window() {
  [ "$(uname)" = Darwin ] && { macwindow; return; }
  [ "$(uname)" = Linux ] || { echo "SKIP events: the window part (Linux only)"; return; }
  command -v Xvfb >/dev/null 2>&1 || { echo "SKIP events: the window part (Xvfb is not installed)"; return; }
  cc -O1 $D/send.c -o "$T/send" -lX11 >"$T/o" 2>&1 || { echo "SKIP events: the window part (no X11 headers)"; return; }
  XPID=""; N=""
  if [ -d /tmp/.X11-unix ] && [ ! -w /tmp/.X11-unix ]; then echo "SKIP events: the window part (Xvfb would not start): /tmp/.X11-unix is read-only, as under WSLg"; return; fi
  for i in 41 42 43 44 45 46 47 48 49 50 51 52 53 54 55 56 57 58 59; do
    [ -e "/tmp/.X$i-lock" ] || [ -e "/tmp/.X11-unix/X$i" ] && continue
    Xvfb ":$i" -screen 0 640x480x24 -nolisten tcp -noreset >"$T/xvfb.log" 2>&1 & XPID=$!
    k=0; while [ $k -lt 300 ] && [ ! -e "/tmp/.X11-unix/X$i" ] && kill -0 $XPID 2>/dev/null; do sleep 0.1; k=$((k+1)); done
    [ -e "/tmp/.X11-unix/X$i" ] && kill -0 $XPID 2>/dev/null && { N=$i; break; }
    kill $XPID 2>/dev/null; XPID=""
  done
  [ -n "$N" ] || { echo "SKIP events: the window part (Xvfb would not start)"; return; }
  trap 'kill $XPID 2>/dev/null; rm -rf "$T"' EXIT
  HUA_CC="$T/cc" sh "$HS" build $D/live_ui.hua -o "$T/live_ui" >"$T/o" 2>&1 || { bad "live_ui.hua does not build: $(tail -5 "$T/o")"; return; }
  sh "$HS" build $D/live_ui.hua -o "$T/live_ui2" >/dev/null 2>&1
  timeout 60 env DISPLAY=:$N ASAN_OPTIONS="detect_leaks=0" "$T/live_ui" mixed live_ui send >"$T/o" 2>&1; oks "$T/o" 7 "a key, a socket, a child and a timer in one wait"
  timeout 60 env DISPLAY=:$N "$T/live_ui2" step x x >"$T/o" 2>&1; oks "$T/o" 5 "u.step"
  timeout 90 env DISPLAY=:$N ASAN_OPTIONS="detect_leaks=0" "$T/live_ui" idle x x $((SECS * 1000)) >"$T/o" 2>&1; oks "$T/o" 1 "idle with a window"
  w=$(sed '1,/^idle from here/d' "$T/o" | grep -c '^ev: wake'); n=$((n+1)); [ "$w" -eq 1 ] || bad "idle with a window for $SECS s: the wait came back $w times, not once"
}
window

[ $fail -eq 0 ] && echo "PASS events ($n checks)"
exit $fail
