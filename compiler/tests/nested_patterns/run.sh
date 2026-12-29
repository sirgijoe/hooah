#!/bin/sh
# L6 (Dec 2026): nested patterns. The examples and the refused programs with their exact messages are in MANIFEST.txt; this checks what the manifest
# cannot: ok.hua under ASan, UBSan and LSan and under the runtime's own leak check, typed and untyped, in the checked run mode, the leak warning,
# and `hua rename` and `hua impact` of a variant used inside a pattern. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; H="$ROOT/bin/hua"; D=compiler/tests/nested_patterns; T=$(mktemp -d "${TMPDIR:-/tmp}/nested.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL nested_patterns: $1"; fail=1; }
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"   # macOS has no LSan
k=0
for how in "-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g" "-DHUA_LEAK_CHECK"; do
  k=$((k+1)); W="$T/cc$k"   # its own path: the runtime cache is keyed by it
  printf '#!/bin/sh\nexec cc %s "$@"\n' "$how" >"$W"; chmod +x "$W"
  for f in ok mods/app; do for ty in 1 0; do
    HUA_TYPED=$ty HUA_SPLIT=$ty HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" test $D/$f.hua >"$T/o" 2>&1; rc=$?; n=$((n+1))
    [ $rc -eq 0 ] && grep -q ' 0 failed' "$T/o" && ! grep -q 'Sanitizer\|LEAK CHECK FAILED\|runtime error' "$T/o" || bad "$f.hua (typed and split $ty) with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
  done; done
done
n=$((n+1)); HUA_VERIFY=1 sh "$HS" test $D/ok.hua >"$T/o" 2>&1 && grep -q ' 0 failed' "$T/o" || bad "ok.hua in the checked run mode: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
# `Fail(fs.NotFound(_))` holds no open file: only the rule that never closes its reader is warned about
n=$((n+1)); sh "$HS" check $D/leak.hua >"$T/o" 2>&1; [ "$(grep -c 'warning:' "$T/o")" = 1 ] && grep -Fq 'line 16: warning: the reader from `files.open`' "$T/o" || bad "leak.hua: $(tr '\n' '|' <"$T/o" | head -c 500)"
# a variant is found and renamed inside a pattern, in its own file and from another module; the names a pattern binds are not touched
cp $D/mods/*.hua "$T/"
n=$((n+1)); "$H" impact "$T/app.hua" Happy >"$T/o" 2>&1; grep -Fq 'app.hua:38 match in rule h' "$T/o" || bad "impact Happy: $(tr '\n' '|' <"$T/o" | head -c 500)"
n=$((n+1)); "$H" rename "$T/app.hua" Happy Glad >"$T/o" 2>&1 && grep -Fqx '        Pass(Glad) => "happy"' "$T/app.hua" || bad "rename Happy: $(tr '\n' '|' <"$T/o" | head -c 500)"
n=$((n+1)); "$H" rename "$T/lib.hua" Cold Icy >"$T/o" 2>&1 && grep -Fqx '        Pass(Hold(lib.Icy(2))) => "two"' "$T/app.hua" && grep -Fqx '        Hold(lib.Box(lib.Icy(k), m)) => k + m' "$T/app.hua" || bad "rename Cold: $(tr '\n' '|' <"$T/o" | head -c 500)"
n=$((n+1)); sh "$HS" test "$T/app.hua" >"$T/o" 2>&1 || bad "the renamed program: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
[ $fail -eq 0 ] && echo "nested_patterns: $n checks passed"
exit $fail
