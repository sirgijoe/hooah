#!/bin/sh
# Group 13 (Dec 2026): exact receiver checks. Every illegitimate receiver/operation pair in neg.txt must be rejected by `hua check`
# with the receiver's type named; ok.hua (legitimate pairs) must pass `hua test`; the runtime faults cleanly on a wrong-tag value.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="${HUA_BIN:-$ROOT/bin/hua}"; D=compiler/tests/recv13; T=$(mktemp -d "${TMPDIR:-/tmp}/recv13.XXXXXX"); trap '[ -n "$KEEP" ] || rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL recv13: $1"; fail=1; }
grep -v '^#' "$D/neg.txt" | grep -v '^$' >"$T/cases"
while IFS='|' read -r id want body; do
  n=$((n + 1))
  {
    printf 'rule dbl(n Int) Int\n    n * 2\nend\n\nrule is_one(n Int) Bool\n    n == 1\nend\n\nrule stamp() Int\n    "".now_ms\nend\n\n'
    printf 'rule main(sys)\n    groups = {Text: [Int]}()\n    groups["a"] = [1, 2]\n    g = groups.get("a")\n    sys.print(g.is_hold)\n'
    printf '%s\n' "$body" | sed 's/;;/\n/g' | sed 's/^/    /'
    printf 'end\n'
  } >"$T/$id.hua"
  [ "$id" = a_now_pure ] || sed -i 's/^    "".now_ms$/    0/' "$T/$id.hua"
  "$H" test "$T/$id.hua" "$T/$id.c" >"$T/$id.out" 2>&1; rc=$?
  [ $rc -ne 0 ] && grep -Fq -- "$want" "$T/$id.out" || bad "$id accepted or message lacks $want (rc $rc): $(grep -m1 'line' "$T/$id.out" | head -c 240)"
done <"$T/cases"
# positive half: the legitimate receiver/operation pairs still compile and run
sh "$ROOT/hua.sh" test "$D/ok.hua" >"$T/ok.out" 2>&1 || bad "ok.hua: $(grep -m2 'line\|FAIL' "$T/ok.out" | tr '\n' '|' | head -c 300)"
# runtime guard: list operations handed an Option or a Result stop with fault[R813] (exit 1), not a crash or a silent empty answer
HUA_TOOLS="$ROOT/tools"; . "$ROOT/tools/cc.sh"
if hua_cc_select >/dev/null 2>&1 && hua_cc -std=gnu11 -O1 -w -I"$ROOT/compiler/runtime" "$D/rtguard.c" "$ROOT/compiler/runtime/hua_rt.c" -lm -o "$T/rtguard" >"$T/cc.out" 2>&1; then
  for op in pop slice len add sum first contains anylen count get set; do
    "$T/rtguard" "$op" >"$T/rg.out" 2>&1; rc=$?
    [ $rc -eq 1 ] && grep -q 'fault\[R813\]' "$T/rg.out" || bad "runtime $op: rc $rc $(head -c 120 "$T/rg.out")"
  done
else
  bad "rtguard.c did not build: $(head -c 200 "$T/cc.out")"
fi
[ $fail -eq 0 ] && echo "PASS recv13 ($n negative cases, ok.hua, 11 runtime guards)"
exit $fail
