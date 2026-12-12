#!/bin/sh
# Regression test for hua.sh launcher behaviour: unknown verb, work-directory cleanup, exit-code and -- forwarding.
ROOT=$(cd "$(dirname "$0")/.." && pwd); H="$ROOT/hua.sh"; F="$ROOT/compiler/tests/hello_basic.hua"
T=$(mktemp -d); export TMPDIR=$T; fail=0
chk() { [ "$2" = "$3" ] || { echo "FAIL $1: got '$2' want '$3'"; fail=1; }; }
"$H" frobnicate "$F" >/dev/null 2>&1; chk "unknown verb exit" $? 2
[ -z "$(ls -A "$T")" ] || { echo "FAIL unknown verb left files"; fail=1; }
"$H" >/dev/null 2>&1; chk "no args exit" $? 2
"$H" check "$ROOT/compiler/tests/miscompile-tests/unknown_methods.hua" >/dev/null 2>&1; [ $? -ne 0 ] || { echo "FAIL reject passed"; fail=1; }
"$H" run "$F" >/dev/null 2>&1; chk "run exit" $? 0
"$H" build "$F" -o "$T/out.bin" >/dev/null 2>&1; chk "build exit" $? 0
[ -x "$T/out.bin" ] || { echo "FAIL build did not publish -o"; fail=1; }
"$H" build "$ROOT/compiler/tests/miscompile-tests/unknown_methods.hua" -o "$T/none" >/dev/null 2>&1
[ ! -e "$T/none" ] || { echo "FAIL failed build published output"; fail=1; }
left=$(ls "$T" | grep -v '^out.bin$'); [ -z "$left" ] || { echo "FAIL work dirs left: $left"; fail=1; }
out=$("$H" run "$ROOT/compiler/tests/deep_recursion.hua" -- 50000 2>/dev/null | tail -n 1); chk "deep recursion through hua.sh run" "$out" 50000
rm -rf "$T"; [ $fail -eq 0 ] && echo "test_hua_sh: ok"; exit $fail
