#!/bin/sh
# Compact `hua patch` output (pre-freeze, Dec 2026). By default a patch prints no PASS line per example: a passing patch shows the counts,
# fuzz, warning and diff lines and `OK: patched ...`; a rejected one starts with `PATCH REJECTED`, keeps every FAIL line with `  file:line: >> call`
# under it, the counts, fuzz, WARN and diff lines, and `... untouched` on stderr, with the same exit codes. `--verbose` gives the full old output.
# The fixtures are written to a temporary folder here (no fixture files, so no MANIFEST rows). run.ps1 is the hua.ps1 version.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; T=$(mktemp -d "${TMPDIR:-/tmp}/patch_compact.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL patch_compact: $1"; fail=1; }
show() { tr '\n' '|' <"$1" | head -c 600; }
cat >"$T/orig.hua" <<'HUA'
>> (2) == 4
>> (5) == 10
rule double(n Int) Int
    n * 2
end

>> (3) == 4
rule inc(n Int) Int
    n + 1
end

>> (20) == 2
rule tenth(n Int) Int
    n div 10
end
HUA
printf 'rule double(n Int) Int\n    n + n\nend\n' >"$T/good.txt"
printf 'rule double(n Int) Int\n    n * 3\nend\n' >"$T/bad.txt"
printf 'rule tenth(n Int) Int\n    n div 10 + 0 div n\nend\n' >"$T/warn.txt"
printf 'rule tenth(n Int) Int\n    20 div n\nend\n' >"$T/warnbad.txt"
fresh() { cp "$T/orig.hua" "$T/calc.hua"; }
run() { (cd "$T" && sh "$HS" patch "$@") >"$T/o" 2>"$T/e"; rc=$?; cat "$T/o" "$T/e" >"$T/all"; }
# P1 a passing patch: no PASS line, one summary line, the fuzz and diff lines, the result line, the file changed
fresh; run calc.hua double --body-file good.txt
[ $rc -eq 0 ] || bad "P1 rc $rc: $(show "$T/all")"
[ "$(grep -c '^PASS ' "$T/all")" = 0 ] || bad "P1 PASS lines printed: $(show "$T/all")"
[ "$(grep -c ' examples: ' "$T/o")" = 1 ] && grep -qx '4 examples: 4 passed, 0 failed' "$T/o" || bad "P1 want one summary line: $(show "$T/all")"
grep -q '^fuzz: ' "$T/o" && grep -q '^diff double: no change' "$T/o" && grep -qx 'OK: patched double in calc.hua (lines 3..5)' "$T/o" || bad "P1 fuzz, diff or OK line missing: $(show "$T/all")"
grep -qx '    n + n' "$T/calc.hua" || bad "P1 file not patched"
grep -q 'PATCH REJECTED' "$T/all" && bad "P1 says PATCH REJECTED"
# P2 the same with --verbose (also before the file name): the PASS lines come back, nothing else changes
fresh; run calc.hua double --body-file good.txt --verbose
[ $rc -eq 0 ] && [ "$(grep -c '^PASS calc.hua: ' "$T/o")" = 4 ] && grep -qx '4 examples: 4 passed, 0 failed' "$T/o" && grep -q '^OK: patched double' "$T/o" || bad "P2 --verbose (rc $rc): $(show "$T/all")"
fresh; run --verbose calc.hua double --body-file good.txt
[ $rc -eq 0 ] && [ "$(grep -c '^PASS calc.hua: ' "$T/o")" = 4 ] || bad "P2 --verbose first (rc $rc): $(show "$T/all")"
# P3 a rejected patch: PATCH REJECTED first, the counts, each FAIL with its call, the diff lines, untouched on stderr, exit 1, file unchanged
fresh; run calc.hua double --body-file bad.txt
[ $rc -eq 1 ] || bad "P3 rc $rc (want 1): $(show "$T/all")"
[ "$(head -n 1 "$T/o")" = "PATCH REJECTED" ] || bad "P3 first line is not PATCH REJECTED: $(show "$T/all")"
grep -qx '4 examples: 2 passed, 2 failed' "$T/o" || bad "P3 counts missing: $(show "$T/all")"
grep -qx 'FAIL calc.hua: double line 1: got 6, expected 4' "$T/o" && grep -qx '  calc.hua:1: >> double(2) == 4' "$T/o" || bad "P3 first failure or its call missing: $(show "$T/all")"
grep -qx 'FAIL calc.hua: double line 2: got 15, expected 10' "$T/o" && grep -qx '  calc.hua:2: >> double(5) == 10' "$T/o" || bad "P3 second failure or its call missing: $(show "$T/all")"
[ "$(grep -c '^PASS ' "$T/all")" = 0 ] || bad "P3 PASS lines printed: $(show "$T/all")"
grep -q '^diff double: 10 of 11 sampled inputs now give a different result' "$T/o" && grep -q '^  changed double(2): 4 -> 6' "$T/o" || bad "P3 diff lines missing: $(show "$T/all")"
grep -qx 'patch tests/fuzz failed; calc.hua untouched' "$T/e" || bad "P3 untouched line missing from stderr: $(show "$T/e")"
cmp -s "$T/orig.hua" "$T/calc.hua" || bad "P3 the file changed"
# P4 rejected with --verbose: the full old output (PASS lines, no PATCH REJECTED, no call lines), exit 1, file unchanged
fresh; run calc.hua double --body-file bad.txt --verbose
[ $rc -eq 1 ] && grep -qx 'PASS calc.hua: inc line 7' "$T/o" && grep -qx 'FAIL calc.hua: double line 1: got 6, expected 4' "$T/o" && ! grep -q 'PATCH REJECTED' "$T/all" && ! grep -q ' >> ' "$T/o" && grep -qx 'patch tests/fuzz failed; calc.hua untouched' "$T/e" && cmp -s "$T/orig.hua" "$T/calc.hua" || bad "P4 --verbose rejection (rc $rc): $(show "$T/all")"
# P5 fuzz warnings stay in the compact output (a fuzz fault while patching is a WARN): the WARN line and the warning count
fresh; run calc.hua tenth --body-file warn.txt
[ $rc -eq 0 ] && grep -q '^WARN fuzz tenth(' "$T/o" && grep -q '^fuzz: [0-9]* cases, 0 failed, [1-9][0-9]* warnings$' "$T/o" && [ "$(grep -c '^PASS ' "$T/all")" = 0 ] || bad "P5 fuzz warnings (rc $rc): $(show "$T/all")"
# P5b a rejected patch keeps its fuzz WARN line, the warning count and the call of the failing example
fresh; run calc.hua tenth --body-file warnbad.txt
[ $rc -eq 1 ] && [ "$(head -n 1 "$T/o")" = "PATCH REJECTED" ] && grep -qx '  calc.hua:12: >> tenth(20) == 2' "$T/o" && grep -q '^WARN fuzz tenth(0): ' "$T/o" && grep -q '^fuzz: [0-9]* cases, 0 failed, 1 warnings$' "$T/o" && grep -q '^diff tenth: ' "$T/o" && cmp -s "$T/orig.hua" "$T/calc.hua" || bad "P5b rejected with a warning (rc $rc): $(show "$T/all")"
# P6 --verbose with --no-test is taken out too (bin/hua has no such flag); exit codes unchanged
fresh; run calc.hua double --body-file good.txt --no-test --verbose
[ $rc -eq 0 ] && grep -qx '    n + n' "$T/calc.hua" || bad "P6 --no-test --verbose (rc $rc): $(show "$T/all")"
# P7 -v is still not a patch flag (exit 2, as before)
fresh; run calc.hua double --body-file good.txt -v
[ $rc -eq 2 ] && cmp -s "$T/orig.hua" "$T/calc.hua" || bad "P7 -v should stay a usage error (rc $rc): $(show "$T/all")"
[ $fail -eq 0 ] && echo "PASS patch_compact"
exit $fail
