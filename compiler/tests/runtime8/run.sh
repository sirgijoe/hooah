#!/bin/sh
# Group 8 runtime speed (Dec 2026): `s = s + piece` appends in place (4.3), Int/Float/Bool list items are read in place in typed
# rules, a rule that ends by calling itself runs as a loop (4.8). Behaviour must not change; each check below failed on the group-7 build.
# The same files are listed in compiler/tests/MANIFEST.txt.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/runtime8; T=$(mktemp -d "${TMPDIR:-/tmp}/runtime8.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL runtime8: $1"; fail=1; }
for f in concat list_read tail_deep; do
  sh "$HS" test "$D/$f.hua" >"$T/o.txt" 2>&1 || bad "$f.hua examples: $(tr '\n' '|' <"$T/o.txt" | head -c 400)"
done
# 4.3: one million appends finish in linear time (quadratic took about 35 s)
sh "$HS" build "$D/big_concat.hua" -o "$T/bc" >"$T/o.txt" 2>&1 || bad "big_concat.hua build: $(head -c 300 "$T/o.txt")"
out=$(timeout 60 "$T/bc" 2>&1); [ "$out" = 2000000 ] || bad "big_concat: expected 2000000 within 60 s, got [$out]"
"$ROOT/bin/hua" build "$D/concat.hua" "$T/concat.c" >/dev/null 2>&1 || bad "concat.hua: no C"
grep -q 'hua_text_append(&v_s, hua_text_lit("ab"))' "$T/concat.c" || bad "concat.hua: \`s = s + \"ab\"\` is not an in-place append"
# list items: read in place, no boxed index call in the loop
"$ROOT/bin/hua" build "$D/list_read.hua" "$T/list.c" >/dev/null 2>&1 || bad "list_read.hua: no C"
sed -n '/ruleT_idx_sum(HuaVal v_xs) {/,/^}/p' "$T/list.c" >"$T/idx.c"
grep -q 'huaT_list_elem(v_xs, r_i)' "$T/idx.c" && ! grep -q 'hua_index_get' "$T/idx.c" || bad "list_read.hua: idx_sum does not read the item in place"
sh "$HS" run "$D/list_oob.hua" >"$T/o.txt" 2>&1 && bad "list_oob.hua should fault"
grep -q 'fault\[R803\]' "$T/o.txt" || bad "list_oob.hua: expected R803, got $(head -c 200 "$T/o.txt")"
# 4.8: ten million self tail calls, overflow still R801, an endless tail call still stops with R815
out=$(timeout 60 sh "$HS" run "$D/tail_deep.hua" 2>&1); [ "$out" = 50000005000000 ] || bad "tail_deep: expected 50000005000000, got [$(printf '%s' "$out" | head -c 200)]"
sh "$HS" run "$D/tail_ovf.hua" >"$T/o.txt" 2>&1 && bad "tail_ovf.hua should fault"
grep -q 'fault\[R801\]' "$T/o.txt" || bad "tail_ovf.hua: expected R801, got $(head -c 200 "$T/o.txt")"
timeout 60 sh "$HS" test "$D/tail_forever.hua" >"$T/o.txt" 2>&1; rc=$?
[ $rc -ne 0 ] && [ $rc -ne 124 ] && grep -q 'fault\[R815\]' "$T/o.txt" || bad "tail_forever.hua: expected an R815 stop (exit $rc): $(head -c 200 "$T/o.txt")"
[ $fail -eq 0 ] && echo "runtime8: all checks passed"
exit $fail
