#!/bin/sh
# Calls that gave a wrong answer with no error (Dec 2026), one part per bug. Run alone: sh compiler/tests/silent_wrong/run.sh. Windows twin: run.ps1.
# B2 a child's error output was mixed into `.stdout`; B94 a program that cannot be started answered Pass with exit code 127; B78 a /proc file
# read as empty (Linux); B118 a zone built by hand gave a made-up offset. (B28, B100 and B114 are check errors: the manifest has them.)
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/silent_wrong"; T=$(mktemp -d "${TMPDIR:-/tmp}/silent_wrong.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL silent_wrong: $1"; fail=1; }
has() { n=$((n+1)); grep -Fxq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 900)"; }
has_sub() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 900)"; }
build() { sh "$HS" build "$D/$1.hua" -o "$T/$1" >"$T/build.out" 2>&1 || { bad "$1.hua does not build: $(head -c 500 "$T/build.out")"; return 1; }; }

if build child_streams; then
  cd "$T" || exit 1
  ./child_streams "$T/child_streams" >"$T/o" 2>&1
  has_sub "$T/o" 'binary: code 0, stdout [' "B2 binary output (prefix)"
  has_sub "$T/o" 'stderr [frame 1 + frame 2], bytes 4' "B2 binary output (stderr+bytes)"
  has "$T/o" 'fail: code 3, stdout [], stderr [no such codec], bytes 0' "B2 a failing child"
  has "$T/o" 'much: 3000 lines out, 3000 lines err, mixed false' "B2 much on both"
  has "$T/o" 'missing: Fail: proc: failed to start program: `no-such-program-here` is not found' "B94 no such program"
  has "$T/o" 'fake: code 0, stdout [hi], stderr [], bytes 2' "B2 a fake"
  # our own input, output or error closed: the ends of the pipes are 0, 1 or 2 then
  ./child_streams "$T/child_streams" >"$T/o" 2>&1 <&-
  has "$T/o" 'fail: code 3, stdout [], stderr [no such codec], bytes 0' "B2 with our input closed"
  ./child_streams "$T/child_streams" 2>&- <&- >"$T/o"
  has_sub "$T/o" 'binary: code 0, stdout [' "B2 with our input and error output closed (prefix)"
  has_sub "$T/o" 'stderr [frame 1 + frame 2], bytes 4' "B2 with our input and error output closed (stderr+bytes)"
  cd "$ROOT" || exit 1
fi
if build not_a_program; then
  cd "$T" || exit 1
  ./not_a_program >"$T/o" 2>&1
  has "$T/o" 'written: Fail: proc: failed to start program: `./made.sh` is not marked as a program (no execute permission; `chmod +x` sets it)' "B94 a written program"
  has "$T/o" 'after chmod: code 0: ran' "B94 the same with the permission"
  has "$T/o" 'no interpreter: Fail: proc: failed to start program: `./odd.sh` needs a program that is not found (the one its first line, `#!`, names?)' "B94 no interpreter"
  has "$T/o" 'a folder: Fail: proc: failed to start program: `/` may not be run (permission denied)' "B94 a folder"
  has "$T/o" 'own 127: code 127: ' "B94 a program that ends with 127 itself"
  has "$T/o" 'closed output: Fail: proc: timed out' "the time limit of a program that closed its output"
  cd "$ROOT" || exit 1
fi
if [ -r /proc/meminfo ] && build proc_read; then
  cd "$T" || exit 1
  ./proc_read >"$T/o" 2>&1
  has "$T/o" 'read: true true, bytes: true' "B78 /proc/meminfo"
  has "$T/o" 'maps: true true' "B78 a longer /proc file"
  has "$T/o" 'sys: true' "B78 a /sys file"
  has "$T/o" 'null: 0' "B78 /dev/null"
  has "$T/o" 'files: 0 4' "B78 ordinary files"
  cd "$ROOT" || exit 1
fi
sh "$HS" run plugins/zones/tests/unknown_name.hua >"$T/o" 2>&1 && bad "B118 a zone that is none did not fault"
has "$T/o" 'fault[R804]: key is not in the map' "B118 a zone that is none"
grep -Fq 'in _no_zone_with_this_name (zones.hua' "$T/o" || bad "B118 the fault names no zone rule: $(tr '\n' '|' <"$T/o" | head -c 400)"
has "$T/o" '0' "B118 UTC built by hand"
if build list_denied; then
  mkdir "$T/locked"; chmod 000 "$T/locked"
  if ! ls "$T/locked" >/dev/null 2>&1; then   # root may list anything
    "$T/list_denied" "$T/locked" >"$T/o" 2>&1
    has "$T/o" 'denied' "B15 a folder that may not be listed"
  fi
  chmod 755 "$T/locked"
  "$T/list_denied" "$T/no-such-folder" >"$T/o" 2>&1
  has "$T/o" 'not found' "B15 a folder that is not there"
fi
# bin/hua only writes C: `-o x -Gui` wrote the C to a file called "-o" and said "compiled"
( cd "$T" && "$ROOT/bin/hua" build "$D/list_denied.hua" -o out -Gui ) >"$T/o" 2>&1; rc=$?; n=$((n+1))
{ [ $rc -eq 2 ] && [ ! -e "$T/-o" ] && grep -q 'hua.sh' "$T/o"; } || bad "raw build with -o: code $rc: $(head -c 300 "$T/o")"
( cd "$T" && "$ROOT/bin/hua" build "$D/list_denied.hua" out.c -Gui ) >"$T/o" 2>&1; rc=$?; n=$((n+1))
[ $rc -eq 2 ] || bad "raw build with -Gui: code $rc: $(head -c 300 "$T/o")"
[ $fail -eq 0 ] && echo "PASS silent_wrong ($n checks)"
exit $fail
