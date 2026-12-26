#!/bin/sh
# B74: `hua test <folder>` checks every .hua file in the folder, also one without examples; its errors are printed and the exit code is 1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
D=compiler/tests/folder_test; fail=0
o=$(sh ./hua.sh test $D/only 2>&1); rc=$?
[ $rc -eq 1 ] && printf '%s\n' "$o" | grep -Fq 'broken.hua' && printf '%s\n' "$o" | grep -Fq '1 files, 1 FAIL (broken.hua) (1 without examples)' || { echo "FAIL folder_test only (rc $rc): $o"; fail=1; }
o=$(sh ./hua.sh test $D/mixed 2>&1); rc=$?
[ $rc -eq 1 ] && printf '%s\n' "$o" | grep -Fq '2 files, 1 FAIL (broken.hua) (1 without examples)' && printf '%s\n' "$o" | grep -Fq 'line 3' || { echo "FAIL folder_test mixed (rc $rc): $o"; fail=1; }
[ $fail -eq 0 ] && echo "PASS folder_test"
exit $fail
