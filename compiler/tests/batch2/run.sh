#!/bin/sh
# Batch 2, "files and numbers" (Dec 2026): what the fixtures here cannot check on their own (they also run from compiler/tests/MANIFEST.txt).
# Run alone: sh compiler/tests/batch2/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/batch2; T=$(mktemp -d "${TMPDIR:-/tmp}/batch2.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL batch2: $1"; fail=1; }
ok() { n=$((n+1)); }
flat() { tr '\n' '|' <"$1" | head -c 500; }

# 1.7: two modules with a variant of the same name: the checked run mode tells their types apart, and a rename of one leaves the other
ok; HUA_VERIFY=1 HUA_VERIFY_REPORT="$T/rep" sh "$HS" test $D/same_name.hua >"$T/o" 2>&1 || bad "same_name.hua under HUA_VERIFY: $(flat "$T/o")"
if [ -f "$T/rep" ] && grep -q '^HOLE' "$T/rep"; then bad "same_name.hua reported: $(flat "$T/rep")"; fi
ok; cp -r $D/rename "$T/ren"
sh "$HS" impact "$T/ren/a_mod.hua" OutOfRange >"$T/o" 2>&1; grep -q '6 sites, 2 files' "$T/o" && ! grep -q 'b_mod' "$T/o" || bad "impact of a_mod's OutOfRange: $(flat "$T/o")"
sh "$HS" rename "$T/ren/a_mod.hua" OutOfRange Beyond >"$T/o" 2>&1 || bad "rename: $(flat "$T/o")"
cmp -s $D/rename/b_mod.hua "$T/ren/b_mod.hua" || bad "the rename changed b_mod.hua"
grep -q 'a_mod.Beyond(n)' "$T/ren/main.hua" && grep -q 'b_mod.OutOfRange(n)' "$T/ren/main.hua" || bad "the rename in main.hua: $(flat "$T/ren/main.hua")"
sh "$HS" test "$T/ren/main.hua" >"$T/o" 2>&1 || bad "the renamed project fails: $(flat "$T/o")"

# every fault, in the typed and in the untyped build
for ty in 1 0; do
  ok; HUA_TYPED=$ty sh "$HS" build $D/faults.hua -o "$T/faults$ty" >"$T/o" 2>&1 || bad "build faults.hua (typed $ty): $(flat "$T/o")"
  while IFS='	' read -r c want; do
    ok; (cd "$T" && "$T/faults$ty" "$c") </dev/null >"$T/o" 2>&1 && bad "fault $c (typed $ty): no fault"
    grep -qF "$want" "$T/o" || bad "fault $c (typed $ty): $(flat "$T/o")"
  done <$D/faults.expected
done

[ $fail -eq 0 ] && echo "batch2: ok ($n checks)"
exit $fail
