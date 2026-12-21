#!/bin/sh
# Group 18 (Dec 2026): checks that are not one fixture: `hua patch` FAIL lines name the file (was `FAIL entry:`); runaway recursion
# in a `>>` example is a FAIL line for that example and the summary still prints (was: R815 stopped the run); `hua test` stopped
# by its time limit says so (was: exit 124 and no message); 100,000-deep brackets and a 100,000-step `.name` chain are errors, not R815.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/g18_misc; T=$(mktemp -d "${TMPDIR:-/tmp}/g18misc.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL g18_misc: $1"; fail=1; }
# P1 a patch whose example fails names the file, not `entry`
cp "$D/patchme.hua" "$T/patchme.hua"
printf 'rule dbl(n Int) Int\n    n * 3\nend\n' | sh "$HS" patch "$T/patchme.hua" dbl --stdin >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && grep -Fq 'FAIL patchme.hua: line 1: got 6, expected 4' "$T/o" && ! grep -Fq 'FAIL entry' "$T/o" && cmp -s "$D/patchme.hua" "$T/patchme.hua" || bad "P1 patch label (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
# R1 runaway recursion (nested, and a rule that ends by calling itself) inside examples: a FAIL line each, the summary, exit 1
HUA_TEST_HINT=0 sh "$HS" test "$D/deeprec.hua" >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && grep -Fq 'FAIL deeprec.hua: line 1: down(3) == 0: fault[R815]: recursion too deep' "$T/o" && grep -Fq 'FAIL deeprec.hua: line 2: loop(3) == 0: fault[R815]: recursion too deep' "$T/o" && grep -Fq 'never reaches its base case' "$T/o" && grep -Fq '3 examples: 1 passed, 2 failed' "$T/o" || bad "R1 R815 in examples (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 400)"
# W1 the test time limit names itself
HUA_TEST_TIMEOUT=2 HUA_TEST_HINT=0 sh "$HS" test "$D/spin.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 124 ] && grep -Fq 'hua: example at spin.hua:1 did not finish in 2s' "$T/o" && grep -Fq 'HUA_TEST_TIMEOUT' "$T/o" || bad "W1 time limit (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
# N1 100,000-deep brackets: the lexer's error, no R815
awk 'BEGIN { n = 100000; s = ""; for (i = 0; i < n; i++) s = s "("; s = s "1"; for (i = 0; i < n; i++) s = s ")"; printf "rule main(sys)\n    x = %s\n    sys.print(Text(x))\nend\n", s }' >"$T/deep.hua"
sh "$HS" check "$T/deep.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'brackets nested more than 200 deep' "$T/o" && ! grep -q 'R815' "$T/o" || bad "N1 deep brackets (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
# N2 a 100,000-step `.trim` chain
awk 'BEGIN { s = ""; for (i = 0; i < 100000; i++) s = s ".trim"; printf "rule main(sys)\n    x = \"a\"%s\n    sys.print(x)\nend\n", s }' >"$T/chain.hua"
sh "$HS" check "$T/chain.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'more than 200 `.name`, call, index or `?` steps in one chain' "$T/o" && ! grep -q 'R815' "$T/o" || bad "N2 long chain (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
[ $fail -eq 0 ] && echo "g18_misc: all checks pass"
exit $fail
