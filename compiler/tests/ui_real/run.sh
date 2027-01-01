#!/bin/sh
# Real-window test of ui on Linux: starts a virtual X server (Xvfb), runs app.hua in a real window, plays keys, mouse,
# clipboard, resize and close at it (xinject.c) and reads the pixels back. Also checks the two ways ui can be missing:
# no display, and no libX11. Prints "SKIP ui_real: <why>" (exit 0) when Xvfb, a C compiler or the X11 headers are not there.
# Run from anywhere after ./bootstrap.sh:  sh compiler/tests/ui_real/run.sh
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
D="$ROOT/compiler/tests/ui_real"
[ "$(uname)" = "Linux" ] || { echo "SKIP ui_real: Linux only"; exit 0; }
command -v Xvfb >/dev/null 2>&1 || { echo "SKIP ui_real: Xvfb is not installed (package xvfb)"; exit 0; }
CC=${CC:-cc}; command -v "$CC" >/dev/null 2>&1 || CC=gcc
command -v "$CC" >/dev/null 2>&1 || { echo "SKIP ui_real: no C compiler for the test's event injector"; exit 0; }
T=$(mktemp -d "${TMPDIR:-/tmp}/ui_real.XXXXXX") || exit 1
XPID=""
cleanup() { [ -n "$XPID" ] && kill "$XPID" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT; trap 'exit 130' INT; trap 'exit 143' TERM
"$CC" -O1 "$D/xinject.c" -o "$T/xinject" -lX11 >"$T/cc.out" 2>&1 || { echo "SKIP ui_real: cannot build the injector (X11 headers or libX11 missing): $(head -1 "$T/cc.out")"; exit 0; }
bad=0
fail() { echo "FAIL ui_real: $1"; bad=1; }
# a free display number
if [ -d /tmp/.X11-unix ] && [ ! -w /tmp/.X11-unix ]; then echo "SKIP ui_real: Xvfb would not start: /tmp/.X11-unix is read-only, as under WSLg"; exit 0; fi
N=""; for i in 61 62 63 64 65 66 67 68 69 70 71 72 73 74 75 76 77 78 79 80; do
  [ -e "/tmp/.X$i-lock" ] || [ -e "/tmp/.X11-unix/X$i" ] && continue
  Xvfb ":$i" -screen 0 1024x768x24 -nolisten tcp >"$T/xvfb.log" 2>&1 &
  XPID=$!
  n=0; while [ $n -lt 300 ] && [ ! -e "/tmp/.X11-unix/X$i" ] && kill -0 "$XPID" 2>/dev/null; do sleep 0.1; n=$((n+1)); done
  if [ -e "/tmp/.X11-unix/X$i" ] && kill -0 "$XPID" 2>/dev/null; then N=$i; break; fi
  kill "$XPID" 2>/dev/null; XPID=""
done
[ -n "$N" ] || { echo "SKIP ui_real: Xvfb would not start"; exit 0; }
"$ROOT/hua.sh" build "$D/app.hua" -o "$T/app" >"$T/build.out" 2>&1 || { fail "app.hua did not build: $(cat "$T/build.out")"; exit 1; }
"$T/app" dump >"$T/expect.txt" 2>"$T/dump.err" || fail "the fake-window dump failed"
# every pixel of a real window is the fake window's
if "$CC" -O1 "$D/pixels.c" -o "$T/pixels_c" -lX11 >"$T/cc.out" 2>&1 && "$ROOT/hua.sh" build "$D/pixels.hua" -o "$T/pixels" >"$T/build.out" 2>&1; then
  "$T/pixels" dump >"$T/picture.txt" 2>&1
  timeout 60 env DISPLAY=":$N" "$T/pixels" show >"$T/show.txt" 2>&1 & APID=$!
  timeout 50 env DISPLAY=":$N" "$T/pixels_c" "$T/picture.txt" >"$T/pix.txt" 2>&1 || fail "$(cat "$T/pix.txt")"
  wait $APID || fail "pixels.hua did not end by itself"
  timeout 60 env DISPLAY=":$N" "$T/pixels" second >"$T/second.txt" 2>&1 & APID=$!
  timeout 50 env DISPLAY=":$N" "$T/pixels_c" "$T/picture.txt" >"$T/pix.txt" 2>&1 || fail "a second window: $(cat "$T/pix.txt")"
  wait $APID || fail "pixels.hua second did not end by itself: $(cat "$T/second.txt")"
  grep -q "^sizes 2" "$T/show.txt" || fail "pixels.hua: $(cat "$T/show.txt")"
else fail "pixels does not build: $(cat "$T/cc.out" "$T/build.out")"; fi
# the real window, driven from outside
timeout 120 env DISPLAY=":$N" "$T/app" >"$T/out.txt" 2>"$T/err.txt" &
APID=$!
timeout 100 env DISPLAY=":$N" "$T/xinject" "$T/expect.txt" >"$T/inject.txt" 2>&1; irc=$?
n=0; while kill -0 "$APID" 2>/dev/null && [ $n -lt 300 ]; do sleep 0.1; n=$((n+1)); done
kill -0 "$APID" 2>/dev/null && { kill "$APID" 2>/dev/null; fail "the program did not end after its window was closed"; }
wait "$APID" 2>/dev/null; arc=$?
[ "$arc" = 0 ] || [ "$arc" = 143 ] || fail "the program ended with status $arc: $(cat "$T/err.txt")"
[ "$arc" = 0 ] || fail "the program was stopped, not ended by its window closing"
if [ -n "$UI_REAL_VERBOSE" ]; then cat "$T/inject.txt"; else grep -v "^ok" "$T/inject.txt" | grep -v "all checks passed"; fi
[ "$irc" = 0 ] || fail "xinject found a problem (status $irc)"
cat >"$T/want.txt" <<'EOW'
open true
scale:100
key:a
text:a
key:a
text:A
key:TAB
key:SHIFT_TAB
key:ENTER
key:CTRL_ENTER
key:SHIFT_ENTER
key:ESC
key:LEFT
key:BACKSPACE
key:DELETE
key:UP
key:DOWN
key:HOME
key:END
key:PGUP
key:PGDN
key:SPACE
text: 
key:CTRL_C
key:CTRL_B
key:CTRL_Z
key:ALT_Q
key:5
text:5
move:30,40
click:30,40
drag:35,45
up:35,45
rclick:10,10
scroll:-1
scroll:1
leave
click:50,50
up:50,50
click:50,50
dclick:50,50
up:50,50
key:c
copied true
text:c
key:CTRL_V
paste:héllo wörld
key:x
clip:from outside ünï
text:x
key:CTRL_V
paste:from outside ünï
key:w
screens:0,0,1024,768
text:w
resize:400,300
key:g
geo:0,0,400,300,0
text:g
key:p
placed true geo:50,60,500,400,0
text:p
resize:500,400
key:2
win 1
text:2
w1:click:5,5
w1:up:5,5
w1:key:z
w1:text:z
w1:close
key:t
text:t
tick
quit
bye 50,60,500,400,0
EOW
if ! cmp -s "$T/out.txt" "$T/want.txt"; then fail "the program's events differ from what was sent (diff: expected < > got)"; diff "$T/want.txt" "$T/out.txt" | head -30; fi
# no display: ui.open answers false and says why on stderr
env -u DISPLAY "$T/app" >"$T/nd.out" 2>"$T/nd.err"
[ "$(cat "$T/nd.out")" = "open false" ] || fail "without DISPLAY the program printed: $(cat "$T/nd.out")"
grep -q "DISPLAY is not set" "$T/nd.err" || fail "without DISPLAY the reason is missing from stderr: $(cat "$T/nd.err")"
DISPLAY=":199" "$T/app" >"$T/nd2.out" 2>"$T/nd2.err"
grep -q 'cannot open the X display' "$T/nd2.err" || fail "an unreachable display gave no reason: $(cat "$T/nd2.err")"
# no libX11: a preloaded dlopen refuses it; ui.open answers false with the reason, nothing fails to start
cat >"$T/nox.c" <<'EOC'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <string.h>
void* dlopen(const char* f, int m) {
    static void* (*real)(const char*, int);
    if (!real) real = (void* (*)(const char*, int))dlsym(RTLD_NEXT, "dlopen");
    if (f && strstr(f, "libX11")) return NULL;
    return real(f, m);
}
EOC
if "$CC" -shared -fPIC -O1 "$T/nox.c" -o "$T/nox.so" 2>"$T/nox.err"; then
  DISPLAY=":$N" LD_PRELOAD="$T/nox.so" "$T/app" >"$T/nx.out" 2>"$T/nx.err"
  [ "$(cat "$T/nx.out")" = "open false" ] || fail "without libX11 the program printed: $(cat "$T/nx.out")"
  grep -q "libX11" "$T/nx.err" || fail "without libX11 the reason is missing from stderr: $(cat "$T/nx.err")"
else echo "note ui_real: the no-libX11 check was skipped (cannot build the dlopen shim)"; fi
[ $bad -eq 0 ] && echo "ok   ui_real"
exit $bad
