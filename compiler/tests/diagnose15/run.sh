#!/bin/sh
# Group 15a (Dec 2026, prototype): `hua diagnose <file>` runs the `>>` examples and prints the failures grouped by rule, likeliest culprit first.
# D1 all pass: one line, exit 0. D2 a wrong callee fails its own and its caller's examples: the callee's block comes first, the shared callee is named,
# expected/actual, the caller (also failing) and the callees whose examples all pass are shown. D3 a faulting example shows the fault and where.
# D4 the output is bounded (about 3,000 bytes) and ends with the `--rule` hint; `--rule` prints one block, `--all` every block.
# D5 exit codes (0 pass, 1 fail or compile error, 2 usage, 3 unknown rule) and the file is never changed.
# D7 (group 15c) a callee whose own examples pass gets evidence wording (never "rule it out"); one that 2+ failing rules reach gets a `suspect:` line.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/diagnose15; T=$(mktemp -d "${TMPDIR:-/tmp}/diag15.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL diagnose15: $1"; fail=1; }
show() { tr '\n' '|' <"$1" | head -c 400; }
# D1
sh "$HS" diagnose "$D/ok.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/o")" = "diagnose: all 3 examples pass" ] || bad "D1 all pass (rc $rc): $(show "$T/o")"
# D2
cp "$D/shop/pricing.hua" "$T/pricing.before"
sh "$HS" diagnose "$D/shop/shop.hua" >"$T/o" 2>&1; rc=$?
first=$(grep '^== ' "$T/o" | head -n 1); second=$(grep '^== ' "$T/o" | sed -n 2p)
[ $rc -eq 1 ] || bad "D2 exit code $rc, want 1"
printf '%s' "$first" | grep -Fq 'rule pricing.discount: 2 of 3 examples fail' || bad "D2 first block is not pricing.discount: $first"
printf '%s' "$second" | grep -Fq 'rule shop.total: 2 of 3 examples fail' || bad "D2 second block is not shop.total: $second"
grep -Fq '2 failing rules share callee: pricing.discount' "$T/o" || bad "D2 no shared-callee line: $(show "$T/o")"
grep -Fq 'line 2: discount(100, 10)' "$T/o" && grep -Fq 'expected: 90' "$T/o" && grep -Fq 'actual:   0' "$T/o" || bad "D2 call/expected/actual: $(show "$T/o")"
grep -Fq 'callers: shop.total; also failing: shop.total' "$T/o" || bad "D2 caller note: $(show "$T/o")"
grep -F 'pricing.base' "$T/o" | grep -Fq 'local examples: 2/2 pass (other inputs untested)' || bad "D2 passing callee evidence line: $(show "$T/o")"
grep -q '^suspect:' "$T/o" && bad "D2 suspect line for a callee only one failing rule reaches"
grep -Fq '6|     price - price * pct div 10' "$T/o" || bad "D2 source line missing: $(show "$T/o")"
grep -q 'shop.label' "$T/o" && bad "D2 a passing rule got a block"
cmp -s "$T/pricing.before" "$D/shop/pricing.hua" || bad "D2 diagnose changed pricing.hua"
# D3
sh "$HS" diagnose "$D/fault.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'rule fault.pick: 1 of 2 examples fail' "$T/o" && grep -Fq 'actual:   fault[R803]: list index out of range' "$T/o" && grep -Fq 'where:    in pick (line 4)' "$T/o" && grep -Fq 'expected: 0' "$T/o" || bad "D3 fault (rc $rc): $(show "$T/o")"
# D4
sh "$HS" diagnose "$D/many/many.hua" >"$T/o" 2>&1; rc=$?
n=$(grep -c '^== ' "$T/o")
[ $rc -eq 1 ] && [ "$(wc -c <"$T/o")" -le 3000 ] && [ "$n" -ge 2 ] && [ "$n" -le 5 ] || bad "D4 bound (rc $rc, $(wc -c <"$T/o") bytes, $n blocks): $(show "$T/o")"
grep -Fq "($((8 - n)) more failing rules; run hua diagnose $D/many/many.hua --rule <name>)" "$T/o" || bad "D4 no more-rules line: $(tail -n 2 "$T/o" | tr '\n' '|')"
sh "$HS" diagnose "$D/many/many.hua" --rule step8 >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(grep -c '^== ' "$T/o")" = 1 ] && grep -Fq 'rule many.step8: 1 of 2 examples fail' "$T/o" && ! grep -q 'diagnose many' "$T/o" || bad "D4 --rule (rc $rc): $(show "$T/o")"
sh "$HS" diagnose "$D/many/many.hua" --all >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(grep -c '^== ' "$T/o")" = 8 ] && ! grep -q 'more failing rules' "$T/o" || bad "D4 --all (rc $rc): $(grep -c '^== ' "$T/o") blocks"
# D5
sh "$HS" diagnose "$D/bad.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'bad.hua: line 4: cannot join Int and Text' "$T/o" || bad "D5 compile error (rc $rc): $(show "$T/o")"
sh "$HS" diagnose >"$T/o" 2>&1; rc=$?
[ $rc -eq 2 ] && grep -Fq 'usage: hua diagnose' "$T/o" || bad "D5 no file (rc $rc): $(show "$T/o")"
sh "$HS" diagnose "$D/ok.hua" --bogus >"$T/o" 2>&1; rc=$?
[ $rc -eq 2 ] || bad "D5 unknown flag (rc $rc): $(show "$T/o")"
sh "$HS" diagnose "$D/shop/shop.hua" --rule nosuch >"$T/o" 2>&1; rc=$?
[ $rc -eq 3 ] && grep -Fq 'no rule `nosuch`' "$T/o" || bad "D5 unknown rule (rc $rc): $(show "$T/o")"
sh "$HS" diagnose "$D/shop/shop.hua" --rule label >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'rule shop.label: all 1 examples pass' "$T/o" || bad "D5 passing --rule (rc $rc): $(show "$T/o")"
# D7 (group 15c) a rule whose own examples pass is evidence, not proof: no "rule it out"; a callee that 2+ failing rules reach is listed as a suspect
sh "$HS" diagnose "$D/hidden/order.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] || bad "D7 exit code $rc, want 1"
grep -Fq 'suspect: texts.items (texts.hua:4), called by 2 failing rules (order.last, order.has); local examples: 2/2 pass (other inputs untested)' "$T/o" || bad "D7 no suspect line: $(show "$T/o")"
[ "$(grep -n '^suspect:' "$T/o" | head -n 1 | cut -d: -f1)" -lt "$(grep -n '^== ' "$T/o" | head -n 1 | cut -d: -f1)" ] 2>/dev/null || bad "D7 the suspect line is not above the blocks"
grep -F 'texts.items(s Text) [Text]' "$T/o" | grep -Fq '// local examples: 2/2 pass (other inputs untested)' || bad "D7 callee evidence line: $(show "$T/o")"
[ "$(wc -c <"$T/o")" -le 3000 ] || bad "D7 over the bound: $(wc -c <"$T/o") bytes"
for f in ok.hua shop/shop.hua fault.hua many/many.hua hidden/order.hua; do
  sh "$HS" diagnose "$D/$f" --all 2>&1 | grep -q 'rule it out' && bad "D7 $f still says rule it out"
done
# D6 listed by `hua help` and `fm --tools`
"$ROOT/bin/hua" help 2>&1 | grep -Fq 'hua diagnose <file> [--rule <name>] [--all]' || bad "D6 hua help lacks diagnose"
"$ROOT/bin/hua" fm --tools 2>&1 | grep -Fq 'hua diagnose' || bad "D6 fm --tools lacks diagnose"
[ $fail -eq 0 ] && echo "PASS diagnose15"
exit $fail
