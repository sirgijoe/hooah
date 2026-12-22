#!/bin/sh
# Regression test for hua.sh launcher behaviour: unknown verb, work-directory cleanup, exit-code and -- forwarding.
ROOT=$(cd "$(dirname "$0")/.." && pwd); H="$ROOT/hua.sh"; F="$ROOT/compiler/tests/hello_basic.hua"
T=$(mktemp -d); export TMPDIR=$T; fail=0
chk() { [ "$2" = "$3" ] || { echo "FAIL $1: got '$2' want '$3'"; fail=1; }; }
"$H" frobnicate "$F" >/dev/null 2>&1; chk "unknown verb exit" $? 2
[ -z "$(ls -A "$T")" ] || { echo "FAIL unknown verb left files"; fail=1; }
"$H" >/dev/null 2>&1; chk "no args exit" $? 2
"$H" check "$ROOT/compiler/tests/miscompile-tests/unknown_methods.hua" >/dev/null 2>&1; [ $? -ne 0 ] || { echo "FAIL reject passed"; fail=1; }
"$H" run "$F" >/dev/null 2>&1; chk "run exit" $? 0
"$H" build "$F" -o "$T/out.bin" >/dev/null 2>&1; chk "build exit" $? 0
[ -x "$T/out.bin" ] || { echo "FAIL build did not publish -o"; fail=1; }
"$H" build "$ROOT/compiler/tests/miscompile-tests/unknown_methods.hua" -o "$T/none" >/dev/null 2>&1
[ ! -e "$T/none" ] || { echo "FAIL failed build published output"; fail=1; }
left=$(ls "$T" | grep -v '^out.bin$'); [ -z "$left" ] || { echo "FAIL work dirs left: $left"; fail=1; }
out=$("$H" run "$ROOT/compiler/tests/deep_recursion.hua" -- 50000 2>/dev/null | tail -n 1); chk "deep recursion through hua.sh run" "$out" 50000
# (B7) hua test: failures and one summary line; -v adds a PASS line per example (the build line goes to stderr, only with -v)
out=$("$H" test "$F" 2>&1); chk "quiet test: one line" "$(printf '%s\n' "$out" | wc -l | tr -d ' ')" 1
chk "quiet test: the summary" "$out" "9 examples: 9 passed, 0 failed"
"$H" test "$F" -v >"$T/v.out" 2>"$T/v.err"; chk "test -v exit" $? 0
chk "test -v: PASS lines" "$(grep -c '^PASS ' "$T/v.out")" 9
chk "test -v: build line on stderr only" "$(grep -c '^compiled ' "$T/v.err")$(grep -c '^compiled ' "$T/v.out")" 10
printf 'rule f() Int\n    1\nend\n\n>> f() == 1\n>> f() == 2\n' >"$T/bad.hua"
HUA_TEST_HINT=0 "$H" test "$T/bad.hua" >"$T/b.out" 2>&1; chk "failing test exit" $? 1
chk "failing test: FAIL line and summary only" "$(cat "$T/b.out" | wc -l | tr -d ' ')$(grep -c '^FAIL ' "$T/b.out")$(grep -c '^PASS ' "$T/b.out")" 210
# (B4) hua run: stdout is the program's output only; the build line is on stderr and only with -v
"$H" run "$F" >"$T/r.out" 2>"$T/r.err"; chk "run exit" $? 0
chk "run stdout has no build line" "$(grep -c '^compiled ' "$T/r.out")" 0
chk "run stderr is quiet" "$(wc -c <"$T/r.err" | tr -d ' ')" 0
chk "run stdout first line" "$(sed -n 1p "$T/r.out")" "mug: 3.0"
"$H" run "$F" -v >"$T/r.out" 2>"$T/r.err"; chk "run -v stdout has no build line" "$(grep -c '^compiled ' "$T/r.out")" 0
chk "run -v: build line on stderr" "$(grep -c '^compiled ' "$T/r.err")" 1
# (B3) exit codes: 0 ok, 1 failed or refused, 2 usage, 3 ambiguous / unknown symbol / incomplete; run passes the program's code
printf 'rule main(sys)\n    sys.exit(7)\nend\n' >"$T/exit7.hua"; "$H" run "$T/exit7.hua" >/dev/null 2>&1; chk "run passes the program's exit code" $? 7
"$H" run "$T/no_such.hua" >/dev/null 2>&1; chk "run of a missing file" $? 1
"$H" check "$T/no_such.hua" >/dev/null 2>&1; chk "check of a missing file" $? 1
"$H" build "$ROOT/compiler/tests/miscompile-tests/unknown_methods.hua" -o "$T/none" >/dev/null 2>&1; chk "build of a rejected file" $? 1
"$H" test >/dev/null 2>&1; chk "test with no file (usage)" $? 2
"$H" run >/dev/null 2>&1; chk "run with no file (usage)" $? 2
"$H" impact >/dev/null 2>&1; chk "impact usage" $? 2
"$H" fm --nope >/dev/null 2>&1; chk "fm unknown flag" $? 2
"$H" fm --topic nosuch >/dev/null 2>&1; chk "fm unknown topic" $? 3
"$H" impact "$F" no_such_name >/dev/null 2>&1; chk "impact unknown symbol" $? 3
mkdir "$T/imp"; cp "$F" "$T/imp/hb.hua"; "$H" impact "$T/imp/hb.hua" line_total >/dev/null 2>&1; chk "impact known symbol" $? 0
# -v / --verbose in any position (before or after the file name, before or after --fuzz); a flag in the wrong place was once rejected as a file name
for pos in "-v $F" "--verbose $F" "$F --verbose"; do
  "$H" test $pos >"$T/p.out" 2>"$T/p.err"; chk "test [$pos] exit" $? 0
  chk "test [$pos]: PASS lines" "$(grep -c '^PASS ' "$T/p.out")" 9
done
"$H" test -v "$F" -o "$T/ignored" >/dev/null 2>&1; chk "test -v file -o x (group 20: -o is for build only, usage error)" $? 2
"$H" test --fuzz "$F" >"$T/f0.out" 2>&1; chk "test --fuzz exit" $? 0
for pos in "--fuzz $F -v" "--fuzz -v $F" "-v --fuzz $F" "$F --fuzz -v" "$F -v --fuzz" "-v $F --fuzz"; do
  "$H" test $pos >"$T/f1.out" 2>&1; chk "test [$pos] exit" $? 0
  grep -Eq 'FAIL|no such file|usage' "$T/f1.out" && { echo "FAIL test [$pos]: $(head -n 3 "$T/f1.out")"; fail=1; }
done
"$H" run -v "$F" >"$T/r.out" 2>"$T/r.err"; chk "run -v file exit" $? 0
chk "run -v file: build line on stderr only" "$(grep -c '^compiled ' "$T/r.err")$(grep -c '^compiled ' "$T/r.out")" 10
chk "run -v file: stdout first line" "$(sed -n 1p "$T/r.out")" "mug: 3.0"
"$H" run "$F" -v -- 1 >"$T/r.out" 2>"$T/r.err"; chk "run file -v -- args exit" $? 0
chk "run file -v -- args: build line on stderr" "$(grep -c '^compiled ' "$T/r.err")" 1
# portable timeout fallback (stock macOS has no GNU timeout): hide timeout/gtimeout from PATH to force the POSIX watcher tier
printf 'rule spin() Int\n    x = 1\n    while x > 0\n        x = 1\n    end\n    0\nend\n>> spin() == 0\n' >"$T/hang.hua"
mkdir -p "$T/notimeout"
OLD_IFS=$IFS; IFS=:
for d in $PATH; do
  [ -d "$d" ] || continue
  for b in "$d"/*; do
    [ -x "$b" ] && [ ! -d "$b" ] || continue
    bn=${b##*/}
    case "$bn" in timeout|gtimeout) continue ;; esac
    [ ! -e "$T/notimeout/$bn" ] && ln -s "$b" "$T/notimeout/$bn" 2>/dev/null || true
  done
done
IFS=$OLD_IFS
PATH="$T/notimeout" command -v timeout >/dev/null 2>&1 && { echo "FAIL test setup: timeout still on PATH"; fail=1; }
PATH="$T/notimeout" HUA_TEST_TIMEOUT=2 "$H" test "$T/hang.hua" >/dev/null 2>&1; chk "POSIX watcher: hang exits 124" $? 124
t0=$(date +%s)
PATH="$T/notimeout" HUA_TEST_TIMEOUT=15 "$H" test "$F" >/dev/null 2>&1; chk "POSIX watcher: fast pass exits 0" $? 0
t1=$(date +%s)
[ $((t1 - t0)) -lt 10 ] || { echo "FAIL POSIX watcher did not clean up promptly on early exit ($((t1 - t0))s)"; fail=1; }
PATH="$T/notimeout" HUA_TEST_TIMEOUT=15 "$H" test "$T/bad.hua" >/dev/null 2>&1; chk "POSIX watcher: failing test exits 1" $? 1
PATH="$T/notimeout" HUA_TEST_TIMEOUT=0 "$H" test "$F" >/dev/null 2>&1; chk "POSIX watcher: timeout=0 (no limit) passes" $? 0
PATH="$T/notimeout" HUA_TEST_TIMEOUT=0.5 "$H" test "$F" >/dev/null 2>&1; chk "POSIX watcher: fractional timeout=0.5 fast pass" $? 0
PATH="$T/notimeout" HUA_TEST_TIMEOUT=0.5 "$H" test "$T/hang.hua" >/dev/null 2>&1; chk "POSIX watcher: fractional timeout=0.5 hang exits 124" $? 124
# Front-end flags (Dec 20 2026): the Python front end is not in the repository, so the launchers reject its flags and commands the same way
# on every platform, and no tracked launcher or manual routes to it or names it (compiler/tests/frontflags/run.ps1 is the hua.ps1 version).
printf 'rule g() Int\n    2\nend\n\n>> g() == 2\n' >"$T/ff.hua"
"$H" check "$T/ff.hua" --json >/dev/null 2>"$T/ff.err"; chk "check --json exit" $? 2
chk "check --json message" "$(grep -c 'unknown flag `--json`' "$T/ff.err")" 1
"$H" test "$T/ff.hua" --coverage >/dev/null 2>"$T/ff.err"; chk "test --coverage exit" $? 2
chk "test --coverage message" "$(grep -c 'unknown flag `--coverage`' "$T/ff.err")" 1
"$H" test "$T/ff.hua" --json >/dev/null 2>"$T/ff.err"; chk "test --json exit" $? 2
chk "test --json message" "$(grep -c 'unknown flag `--json`' "$T/ff.err")" 1
"$H" lint "$T/ff.hua" >/dev/null 2>"$T/ff.err"; chk "lint exit" $? 2
chk "lint message" "$(grep -c 'unknown command `lint`' "$T/ff.err")" 1
chk "hua.ps1 has no route to the Python front end" "$(grep -c -i 'astra\|python' "$ROOT/hua.ps1")" 0
chk "FM.md does not name the Python front end" "$(grep -c 'Python front end\|\./hua ' "$ROOT/docs/FM.md")" 0
chk "hua help does not name the Python front end" "$("$H" help 2>&1 | grep -c 'Python front end')" 0
chk "check --timings skips codegen" "$("$H" check "$T/ff.hua" --timings 2>&1 | grep -c 'codegen 0 ms')" 1
# A6: launcher vs bin/hua parity for version, unknown command, and spelling hints
"$H" version >"$T/ver.out" 2>"$T/ver.err"; chk "version exit" $? 0
chk "version output" "$(grep -c '^hua ' "$T/ver.out")" 1
"$H" chek >/dev/null 2>"$T/chek.err"; chk "chek exit" $? 2
chk "chek spelling hint" "$(grep -c 'did you mean' "$T/chek.err")" 1
"$H" no_such_command >/dev/null 2>"$T/nsc.err"; chk "no_such_command exit" $? 2
chk "no_such_command message" "$(grep -c 'unknown command' "$T/nsc.err")" 1
# A3: hua test <folder> with subfolders tests own files and prints subfolder note
mkdir -p "$T/dir_sub/sub"
printf 'rule f() Int\n    2\nend\n\n>> f() == 2\n' >"$T/dir_sub/ok.hua"
printf 'rule c() Int\n    3\nend\n\n>> c() == 3\n' >"$T/dir_sub/sub/child.hua"
"$H" test "$T/dir_sub" >"$T/ds.out" 2>"$T/ds.err"; chk "test folder with subfolders exit" $? 0
chk "test folder with subfolders summary" "$(cat "$T/ds.out" "$T/ds.err" | grep -c '1 files pass')" 1
chk "test folder with subfolders note" "$(cat "$T/ds.out" "$T/ds.err" | grep -c 'subfolders* with examples')" 1
"$H" run "$ROOT/compiler/tests/fs_error_conformance.hua" >"$T/fse.out" 2>&1; fse_rc=$?; chk "fs_error_conformance exit" $fse_rc 0
[ $fse_rc -eq 0 ] || cat "$T/fse.out"
chk "fs_error_conformance pass" "$(grep -c 'PASS fs_error_conformance' "$T/fse.out")" 1
"$H" check "$ROOT/compiler/tests/diag_flags_win/swap_warn.hua" >"$T/sw.out" 2>&1; chk "swap_warn check exit" $? 0
chk "swap_warn message" "$(grep -c 'User(first_name: last_name, last_name: first_name)' "$T/sw.out")" 1
"$H" check --strict "$ROOT/compiler/tests/diag_flags_win/swap_warn.hua" >/dev/null 2>&1; chk "swap_warn --strict exit" $? 1
"$H" check --strict "$ROOT/compiler/tests/ctor_swap_warn_ok.hua" >/dev/null 2>&1; chk "ctor_swap_warn_ok --strict exit" $? 0
rm -rf "$T"; [ $fail -eq 0 ] && echo "test_hua_sh: ok"; exit $fail
