#!/bin/sh
# L2 (Dec 2026): rules as values. The examples and the refused programs are in MANIFEST.txt; this checks what the manifest cannot: the generated
# programs under ASan, UBSan and LSan and under the runtime's own leak check, and the tools on rule types and on rules used as values.
# Run alone: sh compiler/tests/rulevalues/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/rulevalues; T=$(mktemp -d "${TMPDIR:-/tmp}/rulevalues.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL rulevalues: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }

# rule values in a record, a list, a map and a choice, passed, returned, deferred and called: no report and nothing left (macOS has no LSan)
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"
k=0
for how in "-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g" "-DHUA_LEAK_CHECK"; do
  k=$((k+1)); W="$T/cc$k"   # its own path: the runtime cache is keyed by it
  printf '#!/bin/sh\nexec cc %s "$@"\n' "$how" >"$W"; chmod +x "$W"
  for f in values edges order names tools/app; do
    HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" test $D/$f.hua >"$T/o" 2>&1; rc=$?
    n=$((n+1)); [ $rc -eq 0 ] || bad "$f.hua with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
    hasnt "$T/o" "Sanitizer" "$f.hua with $how"; hasnt "$T/o" "LEAK CHECK FAILED" "$f.hua with $how"; hasnt "$T/o" "runtime error" "$f.hua with $how"
  done
  HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" run $D/values.hua >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] && [ "$(tail -1 "$T/o")" = '8 Button(label: "go", on_press: rule(Int) Int)' ] || bad "run values.hua with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
done

# the tools show a rule type as it is written
mkdir "$T/p"; cp $D/tools/*.hua "$T/p/"; : >"$T/p/hua.toml"; A="$T/p/app.hua"
sh "$HS" outline "$A" >"$T/o" 2>&1; has "$T/o" "data Button(label Text, on_press rule(Box, Int) Box, spare (rule(Text) Int fails Text)?)" "outline"
has "$T/o" "rule pick(big Bool) rule(Box, Int) Box" "outline"; has "$T/o" "choice Step: Change(run rule(Box) Int, n Int) | Stop" "outline"
has "$T/o" "rule spread(f rule(Int) Int, g rule(Int, rule(Int) Int) Int) Int" "outline"; hasnt "$T/o" "rule(=" "outline"
sh "$HS" context "$A" press >"$T/o" 2>&1; has "$T/o" "    on_press rule(Box, Int) Box" "context"; has "$T/o" "data Box  //" "context lists the types inside a rule type"; hasnt "$T/o" "rule(=" "context"
sh "$HS" slice "$A" pick >"$T/o" 2>&1; has "$T/o" "rule grow(b Box, n Int) Box" "slice lists a rule used as a value"
sh "$HS" impact "$A" grow >"$T/o" 2>&1; has "$T/o" "IMPACT grow: 5 sites" "impact of a rule used as a value"; has "$T/o" "in rule pick" "impact"
sh "$HS" impact "$A" Box >"$T/o" 2>&1; has "$T/o" "type in data Button" "impact of a type"; has "$T/o" "type in rule pick" "impact of a type"; has "$T/o" "type in choice Step" "impact of a type"
sh "$HS" rename "$A" area surface >"$T/o" 2>&1; sh "$HS" rename "$A" Box Rect >>"$T/o" 2>&1; sh "$HS" rename "$A" Button.on_press act >>"$T/o" 2>&1
has "$A" "    act rule(Rect, Int) Rect" "rename a field"; has "$A" "    f(b.act(Rect(1, 1), 2))" "rename a field that is called"; has "$A" "[Rect(1, 2)].map(surface)" "rename a rule"
hasnt "$A" "Box" "rename a type"; hasnt "$A" "area" "rename a rule"
sh "$HS" test "$A" >"$T/o" 2>&1; has "$T/o" "4 examples: 4 passed, 0 failed" "after the renames"
printf 'rule press(b Button, f rule(Rect) Int) Int\n    f(b.act(Rect(1, 1), 3))\nend\n' >"$T/new.txt"
sh "$HS" patch "$A" press --body-file "$T/new.txt" >"$T/o" 2>&1; rc=$?; n=$((n+1)); [ $rc -ne 0 ] || bad "patch: a changed result passed"
has "$T/o" "press(Button(" "patch runs the examples"; hasnt "$T/o" "rule(=" "patch"
printf 'rule press(b Button, f rule(Rect) Int) Int\n    v = b.act(Rect(1, 1), 2)\n    f(v)\nend\n' >"$T/new.txt"
sh "$HS" patch "$A" press --body-file "$T/new.txt" >"$T/o" 2>&1; rc=$?; n=$((n+1)); [ $rc -eq 0 ] || bad "patch: $(tr '\n' '|' <"$T/o" | head -c 400)"
printf 'rule half(n Int) Int fails Text\n    Pass(n)\nend\n\nrule twice(f rule(Int) Int fails Text, n Int) Int\n    f(n).or(0)\nend\n>> twice(half, 3) == 3\n' >"$T/p/fz.hua"
sh "$HS" test --fuzz "$T/p/fz.hua" >"$T/o" 2>&1; hasnt "$T/o" "rule(=" "fuzz"
cp $D/tools/app.hua "$T/p/f.hua"; sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; n=$((n+1)); cmp -s "$T/p/f.hua" $D/tools/app.hua || bad "fmt changed app.hua: $(diff "$T/p/f.hua" $D/tools/app.hua | head -6 | tr '\n' '|')"
sh "$HS" fm --topic callback >"$T/o" 2>&1; has "$T/o" "(rule() Text)?" "fm --topic"

[ $fail -eq 0 ] && echo "PASS rulevalues ($n checks)"
exit $fail
