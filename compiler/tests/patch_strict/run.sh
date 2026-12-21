#!/bin/sh
# `hua patch --strict` has the meaning `hua check --strict` has: nothing with a warning passes. A patch with --strict is rejected when the
# checker reports any warning in the patched program (old or new, counted as `check --strict` counts them): `PATCH REJECTED`, every warning
# line and `FAIL: <file> checked, with N warning(s) (--strict: warnings fail)` on stderr, `<file> untouched`, exit 1, the file unchanged.
# A fuzz fault still FAILs with --strict; without --strict patch is as before (warnings are not printed). Covers --body-file, --stdin, --line,
# --add, --no-test and --batch. The fixtures are written to a temporary folder here (no MANIFEST rows). run.ps1 is the hua.ps1 version.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; T=$(mktemp -d "${TMPDIR:-/tmp}/patch_strict.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL patch_strict: $1"; fail=1; }
show() { tr '\n' '|' <"$1" | head -c 600; }
cat >"$T/clean.hua" <<'HUA'
>> (2) == 4
rule double(n Int) Int
    n * 2
end

>> (20) == 2
rule tenth(n Int) Int
    n div 10
end
HUA
{ printf 'use json\n\n'; cat "$T/clean.hua"; } >"$T/warned.hua"
printf 'rule double(n Int) Int\n    n + n\nend\n' >"$T/good.txt"
printf 'rule double(n Int) Int\n    spare = 3\n    n + n\nend\n' >"$T/newwarn.txt"
printf 'rule tenth(n Int) Int\n    n div 10 + 0 div n\nend\n' >"$T/fuzz.txt"
printf '>> (3) == 4\nrule inc(n Int) Int\n    n + 1\nend\n' >"$T/add.txt"
printf '{"edits": [{"target": "double", "body": "rule double(n Int) Int\\n    n + n\\nend\\n"}]}\n' >"$T/plan.json"
fresh() { cp "$T/$1.hua" "$T/calc.hua"; cp "$T/$1.hua" "$T/orig.hua"; }
run() { (cd "$T" && sh "$HS" patch "$@") >"$T/o" 2>"$T/e"; rc=$?; cat "$T/o" "$T/e" >"$T/all"; }
same() { cmp -s "$T/orig.hua" "$T/calc.hua"; }
WL='calc.hua: line 1: warning: `use json` is not used'
rejected() {   # $1 = case name, $2 = warning count text
  [ $rc -eq 1 ] && [ "$(head -n 1 "$T/e")" = "PATCH REJECTED" ] && grep -qx "FAIL: calc.hua checked, with $2 (--strict: warnings fail)" "$T/e" \
    && grep -qx 'calc.hua untouched' "$T/e" && ! grep -q '^OK: ' "$T/all" && same || bad "$1 (rc $rc): $(show "$T/all")"
}
# S1 a warning already in the file + a good patch + --strict: rejected, the warning printed, the file unchanged
fresh warned; run calc.hua double --body-file good.txt --strict
rejected S1 "1 warning"; grep -q "^$WL" "$T/e" || bad "S1 warning line missing: $(show "$T/all")"
# S2 a clean file + a patch that adds a warning (a local never read) + --strict: rejected, the new warning printed
fresh clean; run calc.hua double --body-file newwarn.txt --strict
rejected S2 "1 warning"; grep -q '^calc.hua: line 3: .*`spare`' "$T/e" || bad "S2 warning line missing: $(show "$T/all")"
# S3 both: every warning is printed and counted
fresh warned; run calc.hua double --body-file newwarn.txt --strict
rejected S3 "2 warnings"; [ "$(grep -c '^calc.hua: line [0-9]*: ' "$T/e")" = 2 ] || bad "S3 want 2 warning lines: $(show "$T/all")"
# S4 a clean file + a clean patch + --strict: patched, exit 0
fresh clean; run calc.hua double --body-file good.txt --strict
[ $rc -eq 0 ] && grep -qx 'OK: patched double in calc.hua (lines 2..4)' "$T/o" && grep -qx '    n + n' "$T/calc.hua" && ! grep -q 'REJECTED\|warning' "$T/all" || bad "S4 clean strict patch (rc $rc): $(show "$T/all")"
# S5 no --strict: a file with a warning patches as before (exit 0, no warning, no rejection)
fresh warned; run calc.hua double --body-file good.txt
[ $rc -eq 0 ] && grep -qx 'OK: patched double in calc.hua (lines 4..6)' "$T/o" && grep -qx '    n + n' "$T/calc.hua" && ! grep -q 'REJECTED\|warning\|--strict' "$T/all" || bad "S5 no strict (rc $rc): $(show "$T/all")"
fresh clean; run calc.hua double --body-file newwarn.txt
[ $rc -eq 0 ] && grep -q '^OK: patched double' "$T/o" && ! grep -q 'REJECTED\|--strict' "$T/all" || bad "S5b no strict, new warning (rc $rc): $(show "$T/all")"
# S6 --strict still turns a fuzz fault into a FAIL (clean file, no checker warning)
fresh clean; run calc.hua tenth --body-file fuzz.txt --strict
[ $rc -eq 1 ] && grep -q '^FAIL fuzz tenth(0): ' "$T/o" && ! grep -q 'checked, with' "$T/all" && same || bad "S6 strict fuzz fault (rc $rc): $(show "$T/all")"
fresh clean; run calc.hua tenth --body-file fuzz.txt
[ $rc -eq 0 ] && grep -q '^WARN fuzz tenth(0): ' "$T/o" || bad "S6b fuzz fault without strict stays WARN (rc $rc): $(show "$T/all")"
# S7 the other forms: --stdin, --line, --add, --no-test, --batch
fresh warned; (cd "$T" && sh "$HS" patch calc.hua double --stdin --strict <good.txt) >"$T/o" 2>"$T/e"; rc=$?; cat "$T/o" "$T/e" >"$T/all"
rejected "S7 --stdin" "1 warning"
fresh warned; run calc.hua double --line "n * 2" "n + n" --strict
rejected "S7 --line" "1 warning"
fresh warned; run calc.hua inc --body-file add.txt --add --strict
rejected "S7 --add" "1 warning"
fresh warned; run calc.hua double --body-file good.txt --no-test --strict
rejected "S7 --no-test" "1 warning"
fresh warned; run --batch plan.json calc.hua --strict
[ $rc -eq 1 ] && [ "$(head -n 1 "$T/e")" = "PATCH REJECTED" ] && grep -qx 'FAIL: calc.hua checked, with 1 warning (--strict: warnings fail)' "$T/e" && grep -qx 'no files changed' "$T/e" && same || bad "S7 --batch (rc $rc): $(show "$T/all")"
fresh clean; run calc.hua inc --body-file add.txt --add --strict
[ $rc -eq 0 ] && grep -q '^OK: patched inc' "$T/o" || bad "S7 clean --add --strict (rc $rc): $(show "$T/all")"
fresh clean; run --batch plan.json calc.hua --strict
[ $rc -eq 0 ] && grep -q '^OK: patched batch (1 edit' "$T/o" || bad "S7 clean --batch --strict (rc $rc): $(show "$T/all")"
[ $fail -eq 0 ] && echo "PASS patch_strict"
exit $fail
