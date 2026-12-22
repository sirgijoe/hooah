#!/bin/sh
# Cold review 2, A8: patch says per signature what was fuzzed or why not, and shows the `>>` line under each failure.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="sh $ROOT/hua.sh"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL cold2 patch: $1: $(tr '\n' '|' <"$T/o" | head -c 300)"; fail=1; }
has() { grep -Fq -- "$2" "$T/o" || bad "$1: no \`$2\`"; }
src() { printf '>> up(double(2)) == 8\nrule up(x Int) Int\n    x * 2\nend\n\n>> double(1) == 2\nrule double(x Int) Int\n    x * 2\nend\n\n>> none() == 1\nrule none() Int\n    1\nend\n\n>> say(io.fake_out()) == 1\nrule say(o io.Out) Int\n    1\nend\n' >"$T/m.hua"; }
src; $H patch "$T/m.hua" double --line "x * 2" "x + x" >"$T/o" 2>&1; has "fuzzed counts" 'fuzz double(x Int): 11 cases'
src; $H patch "$T/m.hua" none --line "1" "2 - 1" >"$T/o" 2>&1; has "no params" 'fuzz none(): skipped (no parameters)'
src; $H patch "$T/m.hua" say --line "1" "2 - 1" >"$T/o" 2>&1; has "capability" 'fuzz say(o io.Out): skipped (`o io.Out` is a capability)'
src; $H patch "$T/m.hua" double --line "x * 2" "x + x" --no-fuzz >"$T/o" 2>&1; has "--no-fuzz" 'fuzz double(x Int): skipped (--no-fuzz)'
src; $H patch "$T/m.hua" double --line "x * 2" "x + x" --no-test >"$T/o" 2>&1; has "--no-test" 'fuzz double(x Int): skipped (--no-test)'
src; $H patch "$T/m.hua" double --line "x * 2" "x * 3" >"$T/o" 2>&1; has "rejected" 'PATCH REJECTED'; has "long form >> line" '>> up(double(2)) == 8'; has "second failure" '>> double(1) == 2'
[ $fail -eq 0 ] && echo "PASS cold2 patch"
exit $fail
