#!/bin/sh
# Group 21 (project walk limits): `hua patch` and `hua diagnose` on a project the walk could not read whole. A patch that changes a rule's signature
# must not pass because the only file that uses the rule lies beyond the file cap: it is refused like `rename` and `patch --delete`, and the file is
# left untouched. `diagnose` names the skipped files on its first line (INCOMPLETE) and exits 3. The projects are generated here (no fixture files).
# Run alone: sh compiler/tests/limits21/run.sh. Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; H="$ROOT/bin/hua"; T=$(mktemp -d "${TMPDIR:-/tmp}/limits21.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL limits21: $1"; fail=1; }
one() { tr '\n' '|' <"$1" | head -c 400; }
CAP=5000   # impact.MAX_FILES
lib() { printf 'rule special(x Int) Int\n    x + 1\nend\n' >"$1/lib.hua"; }
user() { printf 'use lib\n\nrule twice() Int\n    lib.special(1) + 1\nend\n' >"$1/$2"; }
printf 'rule special(x Int) Text\n    "x"\nend\n' >"$T/break.txt"
printf 'rule special(x Int) Int\n    x + 2\nend\n' >"$T/safe.txt"
# a project of CAP+3 files: lib.hua, CAP+1 filler modules, and zz_user.hua, the only user of lib.special, which sorts after every filler (beyond the cut)
mkdir "$T/big"; lib "$T/big"; n=0
while [ $n -le $CAP ]; do printf 'rule r%s() Int\n    1\nend\n' $n >"$T/big/f$n.hua"; n=$((n + 1)); done
user "$T/big" zz_user.hua; cp "$T/big/lib.hua" "$T/lib.orig"
# P1 a breaking patch on an incomplete project is refused, says how many files were skipped and what to do, and leaves lib.hua as it was
"$H" patch "$T/big/lib.hua" special --body-file "$T/break.txt" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'patch refused: the project is incomplete (INCOMPLETE: ' "$T/o" && grep -Fq 'file(s) skipped' "$T/o" && grep -Fq 'narrower folder' "$T/o" || bad "P1 breaking patch on a cut project (rc $rc): $(one "$T/o")"
cmp -s "$T/big/lib.hua" "$T/lib.orig" || bad "P1 lib.hua was written: $(one "$T/big/lib.hua")"
# P2 a safe patch on the same project is refused as well (its users cannot all be checked), lib.hua untouched
"$H" patch "$T/big/lib.hua" special --body-file "$T/safe.txt" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'the project is incomplete' "$T/o" && cmp -s "$T/big/lib.hua" "$T/lib.orig" || bad "P2 safe patch on a cut project (rc $rc): $(one "$T/o")"
# P3 a small project still refuses a breaking patch (the importer check) and accepts a safe one
mkdir "$T/small"; lib "$T/small"; user "$T/small" user.hua; cp "$T/small/lib.hua" "$T/small.orig"
"$H" patch "$T/small/lib.hua" special --body-file "$T/break.txt" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'patch refused: `' "$T/o" && grep -Fq 'user.hua` uses `special`' "$T/o" && cmp -s "$T/small/lib.hua" "$T/small.orig" || bad "P3 breaking patch on a small project (rc $rc): $(one "$T/o")"
"$H" patch "$T/small/lib.hua" special --body-file "$T/safe.txt" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'OK: patched special' "$T/o" && grep -Fq 'x + 2' "$T/small/lib.hua" && ! grep -q INCOMPLETE "$T/o" || bad "P3 safe patch on a small project (rc $rc): $(one "$T/o")"
# P4 the launcher (hua.sh, which stages the patch and runs the tests) refuses the same way
sh "$HS" patch "$T/big/lib.hua" special --body-file "$T/break.txt" >"$T/o" 2>&1; rc=$?
[ $rc -ne 0 ] && grep -Fq 'the project is incomplete' "$T/o" && cmp -s "$T/big/lib.hua" "$T/lib.orig" || bad "P4 hua.sh patch on a cut project (rc $rc): $(one "$T/o")"
# P5 a file that does not parse is no cap: the safe patch goes through, with a note that names it
printf 'rule broken(\n' >"$T/small/b_bad.hua"; printf 'rule special(x Int) Int\n    x + 3\nend\n' >"$T/safe3.txt"
"$H" patch "$T/small/lib.hua" special --body-file "$T/safe3.txt" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'note: INCOMPLETE: 1 file(s) skipped (b_bad.hua); those files are not checked' "$T/o" && grep -Fq 'x + 3' "$T/small/lib.hua" || bad "P5 safe patch beside a broken file (rc $rc): $(one "$T/o")"
rm "$T/small/b_bad.hua"
# D1 diagnose on an incomplete project: the first line is INCOMPLETE, exit 3, the failure is still grouped
printf '>> special(1) == 3\nrule special(x Int) Int\n    x + 1\nend\n' >"$T/big/lib.hua"
HUA_TEST_HINT=0 "$H" diagnose "$T/big/lib.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 3 ] && [ "$(sed -n 1p "$T/o" | cut -c1-12)" = "INCOMPLETE: " ] && grep -Fq 'special' "$T/o" || bad "D1 diagnose on a cut project (rc $rc): $(one "$T/o")"
# D2 diagnose on a small project: no INCOMPLETE line, exit as test (1 = a failing example)
printf '>> special(1) == 3\nrule special(x Int) Int\n    x + 1\nend\n' >"$T/small/lib.hua"
HUA_TEST_HINT=0 "$H" diagnose "$T/small/lib.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && ! grep -q INCOMPLETE "$T/o" || bad "D2 diagnose on a small project (rc $rc): $(one "$T/o")"
# D3 diagnose on an incomplete project whose target examples all pass: prints INCOMPLETE, exits 0
printf '>> special(1) == 2\nrule special(x Int) Int\n    x + 1\nend\n' >"$T/big/lib.hua"
HUA_TEST_HINT=0 "$H" diagnose "$T/big/lib.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(sed -n 1p "$T/o" | cut -c1-12)" = "INCOMPLETE: " ] && grep -Fq 'all 1 examples pass' "$T/o" || bad "D3 diagnose passing on a cut project (rc $rc): $(one "$T/o")"
if [ $fail -eq 0 ]; then echo "limits21: all checks passed"; else echo "limits21: FAILED"; fi
exit $fail
