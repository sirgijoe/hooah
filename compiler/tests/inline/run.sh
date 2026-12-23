#!/bin/sh
# L3 (Dec 2026): inline rules, capture by copy, `action(..)` and `.fold`. The examples and the refused programs are in MANIFEST.txt; this checks
# what the manifest cannot: the generated programs under ASan, UBSan and LSan and under the runtime's own leak check, the split and the untyped
# build, a fault inside an inline rule, and the tools. Run alone: sh compiler/tests/inline/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/inline; T=$(mktemp -d "${TMPDIR:-/tmp}/inline.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL inline: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }

# captured values in records, lists, maps, choices and other inline rules, passed, returned, deferred and called: no report and nothing left
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"   # macOS has no LSan
k=0
for how in "-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g" "-DHUA_LEAK_CHECK"; do
  k=$((k+1)); W="$T/cc$k"   # its own path: the runtime cache is keyed by it
  printf '#!/bin/sh\nexec cc %s "$@"\n' "$how" >"$W"; chmod +x "$W"
  for f in values arms actions more tools/app; do for ty in 1 0; do
    HUA_TYPED=$ty HUA_SPLIT=$ty HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" test $D/$f.hua >"$T/o" 2>&1; rc=$?
    n=$((n+1)); [ $rc -eq 0 ] || bad "$f.hua (typed and split $ty) with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
    hasnt "$T/o" "Sanitizer" "$f.hua with $how"; hasnt "$T/o" "LEAK CHECK FAILED" "$f.hua with $how"; hasnt "$T/o" "runtime error" "$f.hua with $how"
  done; done
  HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" run $D/actions.hua >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] && [ "$(tail -1 "$T/o")" = 'Button(label: "go", on_press: action(Int))' ] || bad "run actions.hua with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
done

# a fault inside one names the line of the inline rule and the rule that called it
printf 'rule go(xs [Int], ys [Int]) [Int]\n    xs.map(i => ys[i])\nend\n\nrule main(sys System)\n    sys.out.print(f"{go([0, 5], [1])}")\nend\n' >"$T/flt.hua"
sh "$HS" run "$T/flt.hua" >"$T/o" 2>&1; has "$T/o" "R803" "a fault inside an inline rule"; has "$T/o" "(line 2) <- go" "the trace of a fault inside an inline rule"
# one that captures nothing costs what a named rule costs: no closure is made
printf 'rule go(xs [Int]) [Int]\n    xs.map(i => i + 1).keep(i => i > 1)\nend\n>> go([1]) == [2]\n' >"$T/none.hua"
"$ROOT/bin/hua" test "$T/none.hua" "$T/none.c" >/dev/null 2>&1; hasnt "$T/none.c" "hua_closure(" "no capture"; has "$T/none.c" "hua_list_map_fn(" "no capture"

# the tools: a parameter of an inline rule is its own name, a rule called in one is a use
mkdir "$T/p"; cp $D/tools/*.hua "$T/p/"; : >"$T/p/hua.toml"; A="$T/p/app.hua"
sh "$HS" outline "$A" >"$T/o" 2>&1; has "$T/o" "data Button(label Text, on_press action(Item))" "outline"; hasnt "$T/o" "rule(=" "outline"
sh "$HS" impact "$A" total >"$T/o" 2>&1; has "$T/o" "IMPACT total: 2 sites" "impact of a rule named like a parameter of an inline rule"
sh "$HS" impact "$A" rate >"$T/o" 2>&1; has "$T/o" "IMPACT rate: 5 sites" "impact"; has "$T/o" "used by 3 rules: picked, adder, button" "impact"
sh "$HS" slice "$A" adder >"$T/o" 2>&1; has "$T/o" "rule rate(n Int) Int" "slice lists a rule called in an inline rule"
{ sh "$HS" rename "$A" rate speed; sh "$HS" rename "$A" total grand; sh "$HS" rename "$A" Item.count num; sh "$HS" rename "$A" Item Thing; sh "$HS" rename "$A" Button.on_press act; } >"$T/o" 2>&1
has "$A" "    items.fold(0, (total, it) => total + cost(it))" "rename leaves a parameter of an inline rule alone"
has "$A" "            big = items.keep((it Thing) => cost(it) > lim and speed(it.num) > 0)" "rename on a line with \`=>\`"
has "$A" ".map(x => speed(x) + speed(lim))" "rename on a line with \`=>\`"; has "$A" "    x => speed(x) + k" "rename in a returned inline rule"
has "$A" "{[1].map(n => speed(n))}" "rename in an inline rule in an f-string"; has "$A" "By(it => it.num == 1)" "rename in an example"
hasnt "$A" "Item" "rename a type"; hasnt "$A" "on_press" "rename a field"
sh "$HS" test "$A" >"$T/o" 2>&1; has "$T/o" "5 examples: 5 passed, 0 failed" "after the renames"
for f in tools/app arms values; do cp $D/$f.hua "$T/p/f.hua"; sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; n=$((n+1)); cmp -s "$T/p/f.hua" $D/$f.hua || bad "fmt changed $f.hua: $(diff "$T/p/f.hua" $D/$f.hua | head -6 | tr '\n' '|')"; done
# fmt puts the lines of an arm back in place when each holds an inline rule
sed 's/^  *//' $D/arms.hua >"$T/p/f.hua"; sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; n=$((n+1)); cmp -s "$T/p/f.hua" $D/arms.hua || bad "fmt of arms.hua without indents: $(diff "$T/p/f.hua" $D/arms.hua | head -6 | tr '\n' '|')"
sh "$HS" fm --topic lambda >"$T/o" 2>&1; has "$T/o" "(a, b) => a + b" "fm --topic lambda"; sh "$HS" fm --topic fold >"$T/o" 2>&1; has "$T/o" "xs.fold(start, rule)" "fm --topic fold"
sh "$HS" fm $D/tools/app.hua >"$T/o" 2>&1; has "$T/o" "action(Int) Text" "fm of a file with inline rules"
sh "$HS" fm compiler/tests/rulevalues/order.hua >"$T/o" 2>&1; hasnt "$T/o" "action(Int) Text" "fm of a file without one"

[ $fail -eq 0 ] && echo "PASS inline ($n checks)"
exit $fail
