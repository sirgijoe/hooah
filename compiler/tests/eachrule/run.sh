#!/bin/sh
# L4 (Dec 2026): `each x from f` over a rule value. The examples and the refused programs are in MANIFEST.txt; this checks what the manifest cannot:
# the generated programs under ASan, UBSan and LSan and under the runtime's own leak check, the split, the untyped and the checked build, the trace of a
# fault, and the tools. Run alone: sh compiler/tests/eachrule/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/eachrule; T=$(mktemp -d "${TMPDIR:-/tmp}/eachrule.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL eachrule: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }

OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"   # macOS has no LSan
k=0
for how in "-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g" "-DHUA_LEAK_CHECK"; do
  k=$((k+1)); W="$T/cc$k"   # its own path: the runtime cache is keyed by it
  printf '#!/bin/sh\nexec cc %s "$@"\n' "$how" >"$W"; chmod +x "$W"
  for ty in 1 0; do
    HUA_TYPED=$ty HUA_SPLIT=$ty HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" test $D/values.hua >"$T/o" 2>&1; rc=$?
    n=$((n+1)); [ $rc -eq 0 ] || bad "values.hua (typed and split $ty) with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
    hasnt "$T/o" "Sanitizer" "values.hua with $how"; hasnt "$T/o" "LEAK CHECK FAILED" "values.hua with $how"; hasnt "$T/o" "runtime error" "values.hua with $how"
  done
  HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" run $D/values.hua >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] && [ "$(tail -1 "$T/o")" = two ] || bad "run values.hua with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
done
HUA_VERIFY=1 sh "$HS" test $D/values.hua >"$T/o" 2>&1; has "$T/o" "18 examples: 18 passed, 0 failed" "the checked run mode"

sh "$HS" run $D/fault.hua >"$T/o" 2>&1; has "$T/o" "R803" "a fault in the loop"; has "$T/o" "walk (line 13)" "the trace of a fault in the loop"
sed 's/xs\[1\]/xs[7]/' $D/fault.hua >"$T/f2.hua"; sh "$HS" run "$T/f2.hua" >"$T/o" 2>&1; has "$T/o" "R803" "a fault in the source"; has "$T/o" "walk (line 9)" "the trace of a fault in the source"

# a rule named as the source is a use of it
mkdir "$T/p"; cp $D/values.hua $D/kit.hua "$T/p/"; : >"$T/p/hua.toml"; A="$T/p/values.hua"
sh "$HS" impact "$A" none >"$T/o" 2>&1; has "$T/o" "IMPACT none: 2 sites" "impact of a rule used as a source"
sh "$HS" rename "$A" none blank >"$T/o" 2>&1; sh "$HS" rename "$A" Reader.next_line more >>"$T/o" 2>&1
has "$A" "    each _ from blank" "rename a rule used as a source"; has "$A" "    each line from r.more?" "rename a field used as a source"
sh "$HS" test "$A" >"$T/o" 2>&1; has "$T/o" "18 examples: 18 passed, 0 failed" "after the renames"
cp $D/values.hua "$T/p/f.hua"; sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; n=$((n+1)); cmp -s "$T/p/f.hua" $D/values.hua || bad "fmt changed values.hua"
sh "$HS" fm --topic iterator >"$T/o" 2>&1; has "$T/o" "each x from f?" "fm --topic iterator"

[ $fail -eq 0 ] && echo "PASS eachrule ($n checks)"
exit $fail
