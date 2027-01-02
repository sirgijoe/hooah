#!/bin/sh
# The key table on Linux and macOS: ui_px_logic.c (the naming rules, any system) and, on Linux, keys.hua in a real window
# on a private X server (Xvfb) with real key presses (x_keys.c, XTEST) on the us, de, pl and ru keyboards.
# usage: sh compiler/tests/ui_keys/run.sh      Prints "SKIP ui_keys: <why>" when Xvfb, setxkbmap or the X11 headers are missing.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); D="$ROOT/compiler/tests/ui_keys"
CC=${CC:-cc}; command -v "$CC" >/dev/null 2>&1 || CC=gcc
T=$(mktemp -d "${TMPDIR:-/tmp}/ui_keys.XXXXXX") || exit 1
XPID=""
cleanup() { [ -n "$XPID" ] && kill "$XPID" 2>/dev/null; rm -rf "$T"; }
trap cleanup EXIT; trap 'exit 130' INT; trap 'exit 143' TERM
bad=0
fail() { echo "FAIL ui_keys: $1"; bad=1; : >"$T/bad"; }      # play runs in a pipe, so its failures are kept in a file
libs="-lm"; [ "$(uname)" = Linux ] && libs="-lm -ldl -lpthread"
"$CC" -std=gnu11 -O1 -w -DHUA_PX_TEST -I "$ROOT/compiler/runtime" "$ROOT/compiler/tests/ui_px_logic.c" "$ROOT/compiler/runtime/hua_rt.c" $libs -o "$T/logic" && "$T/logic" || fail "ui_px_logic"
[ "$(uname)" = Linux ] || { [ $bad -eq 0 ] && echo "ok   ui_keys (rules only: the real window needs a person, see BY-HAND.txt)"; exit $bad; }
for p in Xvfb setxkbmap xkbcomp; do command -v $p >/dev/null 2>&1 || { echo "SKIP ui_keys: $p is not installed"; exit $bad; }; done
"$CC" -O1 "$D/x_keys.c" -o "$T/x_keys" -lX11 -ldl >"$T/cc.out" 2>&1 || { echo "SKIP ui_keys: cannot build x_keys.c: $(head -1 "$T/cc.out")"; exit $bad; }
if [ -d /tmp/.X11-unix ] && [ ! -w /tmp/.X11-unix ]; then echo "SKIP ui_keys: Xvfb would not start: /tmp/.X11-unix is read-only, as under WSLg"; exit $bad; fi
N=""; for i in 81 82 83 84 85 86 87 88 89 90 91 92 93 94 95 96 97 98 99; do
  [ -e "/tmp/.X$i-lock" ] || [ -e "/tmp/.X11-unix/X$i" ] && continue
  # -noreset: else the keyboard goes back to us when setxkbmap, the only client, ends
  Xvfb ":$i" -screen 0 1024x768x24 -nolisten tcp -noreset >"$T/xvfb.log" 2>&1 &
  XPID=$!
  n=0; while [ $n -lt 300 ] && [ ! -e "/tmp/.X11-unix/X$i" ] && kill -0 "$XPID" 2>/dev/null; do sleep 0.1; n=$((n+1)); done
  if [ -e "/tmp/.X11-unix/X$i" ] && kill -0 "$XPID" 2>/dev/null; then N=$i; break; fi
  kill "$XPID" 2>/dev/null; XPID=""
done
[ -n "$N" ] || { echo "SKIP ui_keys: Xvfb would not start"; exit $bad; }
export DISPLAY=":$N"
"$ROOT/hua.sh" build "$D/keys.hua" -o "$T/keys" >"$T/build.out" 2>&1 || { fail "keys.hua did not build: $(cat "$T/build.out")"; exit 1; }
# play <name> <layouts> <steps..>: the expected lines come on stdin
play() {
  name=$1; setxkbmap -layout "$2" >"$T/map" 2>&1 || { fail "$name: setxkbmap $2: $(cat "$T/map")"; return; }
  shift 2; cat >"$T/want"
  timeout 100 "$T/keys" >"$T/got" 2>"$T/err" & a=$!
  timeout 90 "$T/x_keys" @main "$@" close >"$T/play" 2>&1; rc=$?
  [ $rc = 77 ] && { kill $a; wait $a 2>/dev/null; echo "SKIP ui_keys: no libXtst.so.6"; exit $bad; }
  wait $a; arc=$?
  [ $rc = 0 ] && [ $arc = 0 ] || fail "$name: x_keys ended with $rc, keys with $arc: $(cat "$T/play" "$T/err")"
  sed -i '/^bye$/d' "$T/got"
  [ "$name" = "held key" ] && return
  cmp -s "$T/got" "$T/want" || { fail "$name (diff: expected < > got)"; diff "$T/want" "$T/got" | head -30; }
}
tap() { for k in "$@"; do printf 'key:%s\nkeyup:%s\n' "$k" "$k"; done; }          # a key that types nothing
typ() { for k in "$@"; do printf 'key:%s\ntext:%s\nkeyup:%s\n' "$k" "$k" "$k"; done; }

{ tap TAB ENTER ESC BACKSPACE DELETE INSERT UP DOWN LEFT RIGHT HOME END PGUP PGDN F1 F4 F5 F6 F7 F8 F9 F10 F11 F12
  printf 'key:SPACE\ntext: \nkeyup:SPACE\n'
  typ a z 1 0 - = '[' ']' \; "'" '`' '\' , . /; } |
play "named and character keys" us Tab Return Escape BackSpace Delete Insert Up Down Left Right Home End Prior Next F1 F4 F5 F6 F7 F8 F9 F10 F11 F12 \
  space 38 52 10 19 20 21 34 35 47 48 49 51 59 60 61 Caps_Lock Caps_Lock Num_Lock Num_Lock Super_L Menu Scroll_Lock Scroll_Lock

{ tap LEFT UP HOME INSERT DELETE ENTER; typ '*' - + /; typ 4 8 7 0 . 5; tap ENTER; } |
play "number pad, NumLock off then on" us 83 80 79 84 90 91 104 63 82 86 106 Num_Lock 83 80 79 90 91 84 104 Num_Lock

cat <<'W' | play "modifiers" us +50 +62 38 21 Tab Return -50 -62 +37 39 54 10 21 65 Left Return +39 -37 -39 +64 41 113 +37 28 -64 -37
key:SHIFT +shift
key:a +shift
text:A +shift
keyup:a +shift
key:= +shift
text:+ +shift
keyup:= +shift
key:SHIFT_TAB +shift
keyup:TAB +shift
key:SHIFT_ENTER +shift
keyup:ENTER +shift
keyup:SHIFT
key:CTRL +ctrl
key:CTRL_S +ctrl
keyup:s +ctrl
key:CTRL_C +ctrl
keyup:c +ctrl
key:CTRL_1 +ctrl
keyup:1 +ctrl
key:CTRL_= +ctrl
keyup:= +ctrl
key:SPACE +ctrl
keyup:SPACE +ctrl
key:LEFT +ctrl
keyup:LEFT +ctrl
key:CTRL_ENTER +ctrl
keyup:ENTER +ctrl
key:CTRL_S +ctrl
keyup:CTRL
keyup:s
key:ALT +alt
key:ALT_F +alt
keyup:f +alt
key:LEFT +alt
keyup:LEFT +alt
key:CTRL +ctrl +alt
key:CTRL_ALT_T +ctrl +alt
keyup:t +ctrl +alt
keyup:ALT +ctrl
keyup:CTRL
W

cat <<'W' | play "focus loss, second window, paste" us +50 +25 @none hold:100 -25 -50 @main "clip:é b" F2 @second 38 +37 55 39 -37 +40 @main -40 F3
key:SHIFT +shift
key:w +shift
text:W +shift
keyup:w +shift
keyup:SHIFT
key:F2
keyup:F2
w1:key:a
w1:text:a
w1:keyup:a
w1:key:CTRL +ctrl
w1:key:CTRL_V +ctrl
w1:paste:é b +ctrl
w1:keyup:v +ctrl
w1:key:CTRL_S +ctrl
w1:keyup:s +ctrl
w1:keyup:CTRL
w1:key:d
w1:text:d
w1:keyup:d
key:F3
keyup:F3
W

# a held key repeats key: and text:, with one keyup: at the end (detectable auto-repeat); the number of repeats varies
play "held key" us +25 hold:1200 -25 </dev/null >"$T/held"
grep -q 'ended with' "$T/held" && cat "$T/held"
n=$(grep -c '^key:w$' "$T/got"); m=$(grep -c '^keyup:w$' "$T/got")
[ "$n" -gt 3 ] && [ "$m" = 1 ] && [ "$(tail -n 1 "$T/got")" = keyup:w ] || fail "held key: $n key:w and $m keyup:w"

# German: dead keys and umlauts have no name, the top row is by position, y and z are swapped
{ typ - + '#' y '<'; printf 'text:ö\n'; printf 'key:SHIFT +shift\nkey:7 +shift\ntext:/ +shift\nkeyup:7 +shift\nkeyup:SHIFT\n'; printf 'key:q\ntext:@\nkeyup:q\n'; } |
play "de" de 61 35 51 52 94 47 49 +50 16 -50 +108 24 -108
# Polish: AltGr+a types a-ogonek
printf 'key:a\ntext:ą\nkeyup:a\nkey:z\ntext:ż\nkeyup:z\n' | play "pl" pl +108 38 52 -108
# French: the top row needs Shift for digits and is still 0 to 9
printf 'key:1\ntext:&\nkeyup:1\nkey:2\ntext:é\nkeyup:2\nkey:0\ntext:à\nkeyup:0\n' | play "fr" fr 10 11 19
# Russian with a Latin group beside it: letters are named by it; alone: text only
printf 'key:f\ntext:а\nkeyup:f\ntext:б\nkey:CTRL +ctrl\nkey:CTRL_F +ctrl\nkeyup:f +ctrl\nkeyup:CTRL\nkey:1\ntext:1\nkeyup:1\n' | play "ru,us" ru,us 41 59 +37 41 -37 10
printf 'text:а\ntext:я\n' | play "ru" ru 41 52
[ -e "$T/bad" ] && bad=1
[ $bad -eq 0 ] && echo "ok   ui_keys"
exit $bad
