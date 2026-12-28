#!/bin/sh
# L5 (Dec 2026): `Cell<T>`. The examples and the refused programs are in MANIFEST.txt; this checks what the manifest cannot: the generated programs
# under ASan, UBSan and LSan and under the runtime's own leak check, the split, the untyped and the checked build, and the tools.
# Run alone: sh compiler/tests/cell/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/cell; T=$(mktemp -d "${TMPDIR:-/tmp}/cell.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL cell: $1"; fail=1; }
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
  n=$((n+1)); [ $rc -eq 0 ] && [ "$(tail -1 "$T/o")" = "4999950000 200" ] || bad "run values.hua with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
done
HUA_VERIFY=1 sh "$HS" test $D/values.hua >"$T/o" 2>&1; has "$T/o" "15 examples: 15 passed, 0 failed" "the checked run mode"

mkdir "$T/p"; cp $D/values.hua $D/kit.hua "$T/p/"; : >"$T/p/hua.toml"; A="$T/p/values.hua"
sh "$HS" outline "$A" >"$T/o" 2>&1; has "$T/o" "rule next_line(lines [Text], at Cell<Int>, seen Cell<[Text]>) Text?" "outline shows the type as written"
sh "$HS" impact "$A" bump >"$T/o" 2>&1; has "$T/o" "IMPACT bump: 4 sites" "impact of a rule that takes a Cell"
sh "$HS" rename "$A" Reader.seen lines_read >"$T/o" 2>&1; has "$A" "    if r.lines_read.get != " "rename a field that holds a Cell"
sh "$HS" test "$A" >"$T/o" 2>&1; has "$T/o" "15 examples: 15 passed, 0 failed" "after the rename"
cp $D/values.hua "$T/p/f.hua"; sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; n=$((n+1)); cmp -s "$T/p/f.hua" $D/values.hua || bad "fmt changed values.hua"
sh "$HS" check $D/unused.hua >"$T/o" 2>&1; has "$T/o" "line 4: warning: \`c.get\` computes a value and discards it here" "a read on its own line"
has "$T/o" "line 5: warning: \`Cell(..)\` builds a value and discards it here" "a Cell on its own line"; hasnt "$T/o" "line 6" "a \`.set\` on its own line"
sh "$HS" fm --topic state >"$T/o" 2>&1; has "$T/o" "makes a \`Cell<T>\`" "fm --topic state"

[ $fail -eq 0 ] && echo "PASS cell ($n checks)"
exit $fail
