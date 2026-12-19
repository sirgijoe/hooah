#!/bin/sh
# Group 15c (Dec 2026): when `hua test` ends with at least one failing example, its LAST line is exactly
# `hint: run hua diagnose <file> to group failures by rule` (stdout, after the summary and after a --timings line). Nothing extra when every
# example passes, for a compile error, or for check, run and status; `hua test <folder>` prints it once, naming the first failing file.
# The exit code is unchanged (H1: same as with the hint turned off by HUA_TEST_HINT=0, the knob status and the folder loop use).
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/testhint15; T=$(mktemp -d "${TMPDIR:-/tmp}/testhint15.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL testhint15: $1"; fail=1; }
show() { tr '\n' '|' <"$1" | head -c 400; }
# H1 one failing example: the hint is the last line, once, right after the summary; exit code 1 as without the hint
sh "$HS" test "$D/fail.hua" >"$T/o" 2>"$T/e"; rc=$?
HUA_TEST_HINT=0 sh "$HS" test "$D/fail.hua" >"$T/o0" 2>&1; rc0=$?
[ $rc -eq 1 ] && [ $rc0 -eq 1 ] || bad "H1 exit code $rc (without hint $rc0), want 1"
[ "$(tail -n 1 "$T/o")" = "hint: run hua diagnose $D/fail.hua to group failures by rule" ] || bad "H1 last line: $(show "$T/o")"
[ "$(sed -n '$=' "$T/o")" -ge 2 ] && [ "$(sed '$d' "$T/o" | tail -n 1)" = "2 examples: 1 passed, 1 failed" ] || bad "H1 summary not before the hint: $(show "$T/o")"
[ "$(grep -c '^hint: ' "$T/o")" = 1 ] && ! grep -q 'hint: run hua diagnose' "$T/e" || bad "H1 hint count/stream: $(show "$T/o")"
sed '$d' "$T/o" | cmp -s - "$T/o0" || bad "H1 output other than the hint changed: $(show "$T/o") vs $(show "$T/o0")"
# H2 every example passes: no hint, exit 0
sh "$HS" test "$D/pass.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -q '^hint: ' "$T/o" && [ "$(tail -n 1 "$T/o")" = "1 examples: 1 passed, 0 failed" ] || bad "H2 pass (rc $rc): $(show "$T/o")"
# H3 folder: one hint, the last line, naming the first failing file; the summary line just above it; exit 1
sh "$HS" test "$D/dir" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(grep -c '^hint: ' "$T/o")" = 1 ] && [ "$(tail -n 1 "$T/o")" = "hint: run hua diagnose $D/dir/a.hua to group failures by rule" ] && [ "$(sed '$d' "$T/o" | tail -n 1)" = "test $D/dir: 3 files, 2 FAIL (a.hua, b.hua)" ] || bad "H3 folder (rc $rc): $(show "$T/o")"
# H4 no hint from check, run or status
sh "$HS" check "$D/fail.hua" >"$T/o" 2>&1; grep -q 'hint: run hua diagnose' "$T/o" && bad "H4 check printed the hint"
sh "$HS" run "$D/fail.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/o")" = "6" ] || bad "H4 run (rc $rc): $(show "$T/o")"
sh "$HS" status "$D/dir" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && ! grep -q 'hint: run hua diagnose' "$T/o" && [ "$(tail -n 1 "$T/o")" = "tests: 3 files, 2 FAIL (a.hua, b.hua)" ] || bad "H4 status (rc $rc): $(show "$T/o")"
# H5 a compile error runs no example: no hint
sh "$HS" test compiler/tests/diagnose15/bad.hua >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && ! grep -q 'hint: run hua diagnose' "$T/o" || bad "H5 compile error (rc $rc): $(show "$T/o")"
# H6 with --timings and -v the hint is still the last line
sh "$HS" test "$D/fail.hua" --timings -v >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(tail -n 1 "$T/o")" = "hint: run hua diagnose $D/fail.hua to group failures by rule" ] && grep -q '^timings: ' "$T/o" && grep -q '^PASS ' "$T/o" || bad "H6 --timings -v (rc $rc): $(show "$T/o")"
[ $fail -eq 0 ] && echo "PASS testhint15"
exit $fail
