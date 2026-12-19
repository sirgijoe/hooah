#!/bin/sh
# Split C for `hua test` / `hua run` (hua.sh): every module is its own C unit, compiled once per text and cached; editing one
# module (a rule body or an example) rebuilds exactly that unit; a failing example in a module other than the entry still fails
# the run and names its module; HUA_SPLIT=0 (one C file) gives the same results and caches nothing.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); HUA="$ROOT/hua.sh"
T=$(mktemp -d "${TMPDIR:-/tmp}/split_units.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
cp "$ROOT"/compiler/tests/split_units/su_*.hua "$T/" || exit 1
HUA_UNIT_CACHE="$T/cache"; export HUA_UNIT_CACHE
fail() { echo "FAIL split_units: $*"; [ -f "$T/out" ] && sed 's/^/  | /' "$T/out"; exit 1; }
objs() { if [ -d "$T/cache" ]; then find "$T/cache" -name '*.o' | wc -l | tr -d ' '; else echo 0; fi; }
t() { sh "$HUA" test "$T/su_entry.hua" > "$T/out" 2>&1; }

t || fail "cold run"
grep -q "10 examples: 10 passed, 0 failed" "$T/out" || fail "cold run summary"
c1=$(objs); [ "$c1" -eq 4 ] || fail "cold run cached $c1 units, want 4 (main + 3 modules)"

t || fail "warm run"
[ "$(objs)" -eq "$c1" ] || fail "warm run with nothing changed compiled $(($(objs) - c1)) unit(s), want 0"

sed 's/b.w \* b.h/b.h * b.w/' "$T/su_shapes.hua" > "$T/x" && mv "$T/x" "$T/su_shapes.hua"
t || fail "run after editing a rule body"
[ "$(objs)" -eq $((c1 + 1)) ] || fail "editing one rule body compiled $(($(objs) - c1)) unit(s), want 1"

sed 's/^>> (4) == 8$/>> (5) == 10/' "$T/su_util.hua" > "$T/x" && mv "$T/x" "$T/su_util.hua"
t || fail "run after editing an example"
[ "$(objs)" -eq $((c1 + 2)) ] || fail "editing one example compiled $(($(objs) - c1 - 1)) unit(s), want 1"

sed 's/^>> (5) == 10$/>> (5) == 11/' "$T/su_util.hua" > "$T/x" && mv "$T/x" "$T/su_util.hua"
if t; then fail "a failing example in a helper module passed"; fi
grep -q "su_util" "$T/out" || fail "the failure does not name module su_util"
grep -q "10 examples: 9 passed, 1 failed" "$T/out" || fail "failing run summary"

r=$(sh "$HUA" run "$T/su_run.hua" 2>&1) || fail "hua run: $r"
[ "$r" = "hi 10 12" ] || fail "hua run printed '$r', want 'hi 10 12'"

rm -rf "$T/cache"
HUA_SPLIT=0 sh "$HUA" test "$T/su_entry.hua" > "$T/out" 2>&1 && fail "HUA_SPLIT=0 passed the failing example"
grep -q "10 examples: 9 passed, 1 failed" "$T/out" || fail "HUA_SPLIT=0 summary"
r=$(HUA_SPLIT=0 sh "$HUA" run "$T/su_run.hua" 2>&1) || fail "HUA_SPLIT=0 hua run: $r"
[ "$r" = "hi 10 12" ] || fail "HUA_SPLIT=0 hua run printed '$r'"
[ "$(objs)" -eq 0 ] || fail "HUA_SPLIT=0 cached $(objs) unit(s), want 0"
echo "PASS split_units"
