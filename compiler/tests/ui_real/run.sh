#!/bin/sh
# Real-window test of ui on Linux: starts a virtual X server (Xvfb), runs app.hua in a real window, plays keys, mouse,
# clipboard, resize, file drops and close at it (xinject.c) and reads the pixels back. Also checks the two ways ui can be missing:
# no display, and no libX11; and u.screens() with two monitors (Xinerama), with one, and without libXinerama. Prints "SKIP ui_real: <why>" (exit 0) when Xvfb, a C compiler or the X11 headers are not there.
# Run from anywhere after ./bootstrap.sh:  sh compiler/tests/ui_real/run.sh
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
D="$ROOT/compiler/tests/ui_real"
[ "$(uname)" = "Linux" ] || { echo "SKIP ui_real: Linux only"; exit 0; }
command -v Xvfb >/dev/null 2>&1 || { echo "SKIP ui_real: Xvfb is not installed (package xvfb)"; exit 0; }
CC=${CC:-cc}; command -v "$CC" >/dev/null 2>&1 || CC=gcc
command -v "$CC" >/dev/null 2>&1 || { echo "SKIP ui_real: no C compiler for the test's event injector"; exit 0; }
T=$(mktemp -d "${TMPDIR:-/tmp}/ui_real.XXXXXX") || exit 1
XPID=""; SPID=""
cleanup() { [ -n "$XPID" ] && kill "$XPID" 2>/dev/null; [ -n "$SPID" ] && kill "$SPID" 2>/dev/null; rm -rf "$T"; }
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
# more windows than the 8 there once was room for, and the clipboard of a server where nothing was copied yet
if "$ROOT/hua.sh" build "$D/many_windows.hua" -o "$T/many" >"$T/build.out" 2>&1; then
  timeout 60 env DISPLAY=":$N" "$T/many" clip >"$T/many.txt" 2>&1
  printf 'opened 12\nids 12, chosen 12\nclosed false, last true\nagain true\nclip true true true\n' >"$T/many.want"
  cmp -s "$T/many.txt" "$T/many.want" || fail "many_windows.hua: $(cat "$T/many.txt")"
else fail "many_windows.hua does not build: $(cat "$T/build.out")"; fi
# a refused close, the scale, cursor, grab, relative motion, pictures and files (controls.c drives controls.hua)
if "$CC" -O1 "$D/controls.c" -o "$T/controls_c" -lX11 >"$T/cc.out" 2>&1 && "$ROOT/hua.sh" build "$D/controls.hua" -o "$T/controls" >"$T/build.out" 2>&1; then
  timeout 100 env DISPLAY=":$N" "$T/controls" >"$T/controls.txt" 2>&1 & APID=$!
  timeout 90 env DISPLAY=":$N" "$T/controls_c" "$T/controls.txt" >"$T/controls.res" 2>&1 || fail "$(cat "$T/controls.res")"
  kill "$APID" 2>/dev/null; wait "$APID" 2>/dev/null
else fail "controls does not build: $(cat "$T/cc.out" "$T/build.out")"; fi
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
w1:drop:/tmp/second
w1:close
drop:/tmp/one.txt
drop:/tmp/a
drop:/tmp/b
drop:/tmp/c
drop:/tmp/my dir/héllo ☃#%.txt
drop:/tmp/ün/100%
drop:/tmp/many
key:t
text:t
tick
quit
bye 50,60,500,400,0
EOW
# the big drops, after /tmp/many
awk '{ print } $0 == "drop:/tmp/many" { for (i = 0; i < 3000; i++) print "drop:/tmp/all/f" i ".txt"; s = "drop:/tmp/long"; for (i = 0; i < 40; i++) s = s sprintf("/%0100d", i); print s }' "$T/want.txt" >"$T/want2.txt" && mv "$T/want2.txt" "$T/want.txt"
if ! cmp -s "$T/out.txt" "$T/want.txt"; then fail "the program's events differ from what was sent (diff: expected < > got)"; diff "$T/want.txt" "$T/out.txt" | head -30; fi
# place and geometry act on the targeted window
if "$CC" -O1 "$D/place_check.c" -o "$T/place_c" -lX11 >"$T/cc.out" 2>&1 && "$ROOT/hua.sh" build "$D/place_target.hua" -o "$T/place" >"$T/build.out" 2>&1; then
  timeout 90 env DISPLAY=":$N" "$T/place" >"$T/place.out" 2>&1 & APID=$!
  timeout 60 env DISPLAY=":$N" "$T/place_c" >"$T/place.chk" 2>&1 || fail "$(cat "$T/place.chk")"
  wait $APID || fail "place_target.hua did not end by itself"
  cat >"$T/place.want" <<'EOW'
pop true 50,60,500,400,0
main untouched true
main true 200,150,420,330,0
pop still 50,60,500,400,0
pop max true 20,30,600,450,0
user closed true false
program closed false
main after 200,150,420,330,0
done
EOW
  cmp -s "$T/place.out" "$T/place.want" || { fail "place_target.hua printed (diff: expected < > got)"; diff "$T/place.want" "$T/place.out"; }
else fail "place does not build: $(cat "$T/cc.out" "$T/build.out")"; fi
# u.min_size reaches the window manager's size hints (a fixed window keeps its own size)
if "$CC" -O1 "$D/minsize.c" -o "$T/minsize_c" -lX11 >"$T/cc.out" 2>&1 && "$ROOT/hua.sh" build "$D/minsize.hua" -o "$T/minsize" >"$T/build.out" 2>&1; then
  for want in "before main 420 260" "after main 333 222" "after second 333 222" "reset main 160 100" "fixed main 500 300"; do
    set -- $want
    timeout 40 env DISPLAY=":$N" "$T/minsize" "$1" >"$T/min.txt" 2>&1 & APID=$!
    timeout 30 env DISPLAY=":$N" "$T/minsize_c" "hua min $2" "$3" "$4" >"$T/minc.txt" 2>&1 || fail "min_size ($1): $(cat "$T/minc.txt" "$T/min.txt")"
    kill $APID 2>/dev/null; wait $APID 2>/dev/null
  done
else fail "minsize does not build: $(cat "$T/cc.out" "$T/build.out")"; fi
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
# two monitors: Xvfb with two screens joined by Xinerama. Xvfb puts both at 0,0; only their sizes differ.
# screens_server <Xvfb arguments>: (re)starts a second server on a free display $M
screens_server() {
  [ -n "$SPID" ] && { kill "$SPID" 2>/dev/null; wait "$SPID" 2>/dev/null; SPID=""; }
  for i in 81 82 83 84 85 86 87 88 89 90 91 92 93 94 95; do
    [ -e "/tmp/.X$i-lock" ] || [ -e "/tmp/.X11-unix/X$i" ] && continue
    Xvfb ":$i" "$@" -nolisten tcp -noreset >"$T/xvfb2.log" 2>&1 &
    SPID=$!
    n=0; while [ $n -lt 300 ] && [ ! -e "/tmp/.X11-unix/X$i" ] && kill -0 "$SPID" 2>/dev/null; do sleep 0.1; n=$((n+1)); done
    if [ -e "/tmp/.X11-unix/X$i" ] && kill -0 "$SPID" 2>/dev/null; then M=$i; return 0; fi
    kill "$SPID" 2>/dev/null; SPID=""
  done
  fail "Xvfb would not start with $*: $(tail -3 "$T/xvfb2.log")"; return 1
}
# screens_are <what> <wanted> [library to preload]
screens_are() {
  got=$(timeout 30 env DISPLAY=":$M" LD_PRELOAD="$3" "$T/app" screens 2>&1)
  [ "$got" = "$2" ] || fail "u.screens() $1: expected $2, got $got"
}
cat >"$T/noxin.c" <<'EOC'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <string.h>
void* dlopen(const char* f, int m) {
    static void* (*real)(const char*, int);
    if (!real) real = (void* (*)(const char*, int))dlsym(RTLD_NEXT, "dlopen");
    if (f && strstr(f, "libXinerama")) return NULL;
    return real(f, m);
}
EOC
cat >"$T/hasxin.c" <<'EOC'
#include <dlfcn.h>
int main(void) { return !dlopen("libXinerama.so.1", RTLD_NOW); }
EOC
# a desktop's work area (_NET_WORKAREA: 0,30 1024x700), set as a panel would
cat >"$T/workarea.c" <<'EOC'
#include <X11/Xlib.h>
#include <X11/Xatom.h>
int main(void) {
    Display* d = XOpenDisplay(0);
    long a[4] = { 0, 30, 1024, 700 };
    if (!d) return 1;
    XChangeProperty(d, DefaultRootWindow(d), XInternAtom(d, "_NET_WORKAREA", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char*)a, 4);
    XCloseDisplay(d);
    return 0;
}
EOC
two="-screen 0 1024x768x24 -screen 1 800x600x24 +xinerama"
if ! { "$CC" "$T/hasxin.c" -o "$T/hasxin" -ldl && "$T/hasxin"; } >/dev/null 2>&1; then
  echo "note ui_real: the two-monitor checks were skipped (libXinerama.so.1 is not installed, package libxinerama1)"
elif screens_server $two; then
  screens_are "with two monitors" "0,0,1024,768,0,0,800,600"
  if "$CC" -shared -fPIC -O1 "$T/noxin.c" -o "$T/noxin.so" -ldl 2>"$T/noxin.err"; then
    screens_are "without libXinerama" "0,0,1024,768" "$T/noxin.so"
  else fail "cannot build the libXinerama shim: $(cat "$T/noxin.err")"; fi
  if "$CC" -O1 "$T/workarea.c" -o "$T/workarea" -lX11 >"$T/cc.out" 2>&1 && DISPLAY=":$M" "$T/workarea"; then
    screens_are "with two monitors and a work area" "0,30,1024,700,0,30,800,570"
  else fail "cannot set the work area: $(cat "$T/cc.out")"; fi
  screens_server -screen 0 800x600x24 +xinerama && screens_are "with one Xinerama monitor" "0,0,800,600"
fi
[ $bad -eq 0 ] && echo "ok   ui_real"
exit $bad
