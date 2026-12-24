#!/bin/sh
# Group 14 (Dec 2026): silent no-ops get a warning (check still passes; a lost change of a parameter is an error since B28) and runtime faults name the rule and line.
# S1-S5 `hua check` warnings and the legitimate code that must stay silent; S6 a fault names `in <rule> (line N)`;
# S7 a faulting `>>` example is one FAIL, the later examples still run and the summary line is printed.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/silent14; T=$(mktemp -d "${TMPDIR:-/tmp}/silent14.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent14: $1"; fail=1; }
one() {  # one <file> <count> <text>: check exits 0 with exactly <count> warning lines, one of them holding <text>
  sh "$HS" check "$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = "$2" ] && grep -Fq -- "$3" "$T/o" || bad "$1 (rc $rc, want $2 warning(s) with $3): $(tr '\n' '|' <"$T/o" | head -c 300)"
}
rej() {  # rej <file> <text>: check fails with one error line, holding <text>
  sh "$HS" check "$1" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*: ' "$T/o")" = 1 ] && grep -Fq -- "$2" "$T/o" || bad "$1 (rc $rc, want one error with $2): $(tr '\n' '|' <"$T/o" | head -c 300)"
}
one "$D/noop.hua" 1 '`xs.sorted` returns a new list and discards it here; write `xs = xs.sorted`'
one "$D/noop_more.hua" 5 '`n + 1` is computed and discarded here'
grep -Fq '`s.trim` returns a new text' "$T/o" && grep -Fq '`xs.concat(..)` returns a new list' "$T/o" && grep -Fq 'string on its own line does nothing' "$T/o" || bad "S2 noop_more messages: $(tr '\n' '|' <"$T/o" | head -c 400)"
rej "$D/param_copy.hua" '`m` is a copy here, the caller'"'"'s map is unchanged'
printf 'rule grow(xs [Int])\n    xs.add(1)\nend\n\nrule main(sys)\n    xs = [1]\n    grow(xs)\n    sys.print(xs)\nend\n' >"$T/plist.hua"
rej "$T/plist.hua" '`xs` is a copy here, the caller'"'"'s list is unchanged'
printf 'rule drop(m {Text: Int}, k Text)\n    m.remove(k)\nend\n\nrule main(sys)\n    m = {"a": 1}\n    drop(m, "a")\n    sys.print(m)\nend\n' >"$T/premove.hua"
rej "$T/premove.hua" '`m` is a copy here'
one "$D/fstr.hua" 1 'this is not an f-string; write `f"total: {n}"`'
sh "$HS" check "$D/quiet.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" || bad "S5 quiet.hua warned (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
sh "$HS" test "$D/quiet.hua" >"$T/o" 2>&1 || bad "S5 quiet.hua test: $(tr '\n' '|' <"$T/o" | head -c 300)"
# S6 a runtime fault names the innermost rule and line and a short call chain (outermost last); exit code stays 1
sh "$HS" run "$D/fault.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'fault[R803]: list index out of range' "$T/o" && grep -Fq 'in pick (line 2) <- middle (line 6) <- main (line 10)' "$T/o" || bad "S6 fault location (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
# S7 a faulting example: FAIL for that example only, later examples run, the summary is printed, exit 1
sh "$HS" test "$D/faulttest.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq '3 examples: 2 passed, 1 failed' "$T/o" && grep -F 'FAIL faulttest.hua' "$T/o" | grep -F 'pick([1, 2, 3], 9)' | grep -Fq 'fault[R803]' && grep -Fq 'in pick (line 5)' "$T/o" || bad "S7 faulting example (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
[ $fail -eq 0 ] && echo "PASS silent14"
exit $fail
