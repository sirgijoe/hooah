#!/bin/sh
# Group 15c (Dec 2026): the group 14 by-value parameter warning now also covers rules that return a value. A list/map/set/record parameter
# changed in place (`p.remove(k)`, `p.add(x)`, `p.pop()`, `p.f = v`, ...) and not read after the change (not returned, passed on, indexed,
# iterated, or read again in the same loop) is one error each (a warning until B28/B114). P1 the agent-run pattern (`updated = plan` returned,
# `plan.remove(name)` on the parameter) names the returned copy; P2 other mutators; P3 code that must stay silent; P4 group 14 unchanged.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/paramcopy15; T=$(mktemp -d "${TMPDIR:-/tmp}/paramcopy15.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL paramcopy15: $1"; fail=1; }
one() {  # one <file> <count> <text>: check fails with exactly <count> error lines, one of them holding <text>
  sh "$HS" check "$1" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*: ' "$T/o")" = "$2" ] && grep -Fq -- "$3" "$T/o" || bad "$1 (rc $rc, want $2 error(s) with $3): $(tr '\n' '|' <"$T/o" | head -c 400)"
}
# P1
one "$D/plan.hua" 1 'plan.hua: line 7: `plan` is a copy here, the caller'"'"'s map is unchanged and `plan` is not read again, so this change is lost; make the change on `updated`, the value this rule returns'
# P2
one "$D/plan_more.hua" 4 'line 9: `xs` is a copy here, the caller'"'"'s list is unchanged and `xs` is not read again, so this change is lost; make the change on the value this rule returns, or return `xs`'
grep -Fq 'line 16: `xs` is a copy here' "$T/o" && grep -Fq 'line 23: `seen` is a copy here, the caller'"'"'s map is unchanged' "$T/o" && grep -Fq 'line 30: `b` is a copy here, the caller'"'"'s record is unchanged' "$T/o" || bad "P2 messages: $(tr '\n' '|' <"$T/o" | head -c 600)"
# P3 no error; the changed-and-only-read ones (head_after, sum_after, new_count, drain) warn, the returned, passed-on and local ones do not
sh "$HS" check "$D/plan_ok.hua" >"$T/o" 2>&1; rc=$?
w=$(sed -n 's/.*: line \([0-9]*\): warning: .*is a copy here.*/\1/p' "$T/o" | tr '\n' ' ')
[ $rc -eq 0 ] && [ "$w" = "23 29 43 53 " ] && [ "$(grep -c 'warning: ' "$T/o")" = 4 ] || bad "P3 plan_ok.hua (rc $rc, want warnings on lines 23 29 43 53 only): $(tr '\n' '|' <"$T/o" | head -c 400)"
sh "$HS" test "$D/plan_ok.hua" >"$T/o" 2>&1 || bad "P3 plan_ok.hua test: $(tr '\n' '|' <"$T/o" | head -c 300)"
# P4 the group 14 message for a rule that returns Nothing
sh "$HS" check compiler/tests/silent14/param_copy.hua >"$T/o" 2>&1
grep -Fq 'line 3: `m` is a copy here, the caller'"'"'s map is unchanged, so this change is lost; return the new value (`rule fill(m ...) {Text: Int}` ending with `m`) and assign it at the call' "$T/o" || bad "P4 group 14 message changed: $(tr '\n' '|' <"$T/o" | head -c 300)"
# P5 recursive pass-back in a Nothing rule is still found
one "$D/recursive_list.hua" 1 'line 8: `out` is a copy here, the caller'"'"'s list is unchanged'
[ $fail -eq 0 ] && echo "PASS paramcopy15"
exit $fail
