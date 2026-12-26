#!/bin/sh
# Group 20 (Dec 2026, docs/AUDIT-silent-ignore.md steps 1-3): input that used to be accepted and then ignored.
# N1-N4 named arguments on rule and method calls are an error (constructors keep them); V1-V3 a variant with a message text is checked like any other and warned about.
# L1-L9 launcher (hua.sh; run.ps1 has the same checks for hua.ps1): an unknown flag or an extra file is exit 2 with the usage line,
#   `check a.hua b.hua` is refused (it said OK without opening b.hua), build takes -o and -OutExe the same way, pin/trust take one folder,
#   `run` hands every word after the file to the program.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/silent20; T=$(mktemp -d "${TMPDIR:-/tmp}/silent20.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent20: $1"; fail=1; }
usage2() {  # usage2 <label> <text> <args...>: exit 2, stderr holds <text> and a `usage: hua` line, nothing on stdout
  _l=$1; _t=$2; shift 2
  sh "$HS" "$@" >"$T/o" 2>"$T/e"; rc=$?
  [ $rc -eq 2 ] && [ ! -s "$T/o" ] && grep -Fq -- "$_t" "$T/e" && grep -q '^usage: hua ' "$T/e" || bad "$_l (rc $rc): $(cat "$T/o" "$T/e" | tr '\n' '|' | head -c 300)"
}
printf 'rule add(a Int, b Int) Int\n    return a + b\nend\n>> add(1, 2) == 3\n\nrule main(sys)\n    sys.print(add(1, 2))\nend\n' >"$T/ok.hua"
printf 'rule main(sys)\n    sys.print(nope)\nend\n' >"$T/bad.hua"
printf 'rule main(sys)\n    sys.print(sys.args.join(","))\nend\n' >"$T/args.hua"
mkdir "$T/plug"
# L1 a second file: refused, and the first file is not reported OK
usage2 "L1 check a b" '`'"$T/bad.hua"'` is an extra argument' check "$T/ok.hua" "$T/bad.hua"
usage2 "L1 test a b" 'is an extra argument' test "$T/ok.hua" "$T/bad.hua"
usage2 "L1 build a b" 'is an extra argument' build "$T/ok.hua" "$T/bad.hua"
usage2 "L1 check a -- b" 'is an extra argument' check "$T/ok.hua" -- "$T/bad.hua"
# L2 unknown flags (misspelt, another command's, Python front-end ones)
usage2 "L2 check --strict --json" 'hua check: unknown flag `--json`' check "$T/ok.hua" --strict --json   # group 24: `--strict` is a check flag now (D4)
usage2 "L2 test --fuz" 'hua test: unknown flag `--fuz`' test "$T/ok.hua" --fuz
usage2 "L2 check -o" 'hua check: unknown flag `-o`' check "$T/ok.hua" -o "$T/zzz"
usage2 "L2 build --o" 'hua build: unknown flag `--o`' build "$T/ok.hua" --o "$T/zzz"
usage2 "L2 build --timings" 'hua build: unknown flag `--timings`' build "$T/ok.hua" --timings
usage2 "L2 test -o" 'hua test: unknown flag `-o`' test "$T/ok.hua" -o "$T/zzz"
# L3 flags that belong to another form
usage2 "L3 check --allow-slow" '`--allow-slow` is only for `test --fuzz` and `patch`' check "$T/ok.hua" --allow-slow
usage2 "L3 test --allow-slow without --fuzz" '`--allow-slow` is only for' test "$T/ok.hua" --allow-slow
usage2 "L3 test <folder> --fuzz" '`--fuzz` takes a file, not a folder' test "$T" --fuzz
usage2 "L3 test file --recursive" '`--recursive` is for a folder' test "$T/ok.hua" --recursive
usage2 "L3 build -o without a name" 'hua build: -o needs a file name' build "$T/ok.hua" -o
# L4 pin / trust take exactly one folder
usage2 "L4 pin extra" '`extra` is an extra argument' pin "$T/plug" extra
usage2 "L4 trust extra" '`extra` is an extra argument' trust "$T/plug" extra
# L5 the documented forms still work, flags in any order
sh "$HS" check -v "$T/ok.hua" --timings >"$T/o" 2>&1 && grep -Fq 'checked cleanly' "$T/o" && grep -q '^timings: ' "$T/o" || bad "L5 check -v file --timings: $(tr '\n' '|' <"$T/o")"
sh "$HS" check "$T/ok.hua" -- >"$T/o" 2>&1 || bad "L5 check file -- (nothing after): $(tr '\n' '|' <"$T/o")"
sh "$HS" test "$T/ok.hua" --fuzz -v >"$T/o" 2>&1 && grep -q '^PASS ' "$T/o" && grep -q '^fuzz: ' "$T/o" || bad "L5 test file --fuzz -v: $(tr '\n' '|' <"$T/o" | head -c 300)"
sh "$HS" test --fuzz "$T/ok.hua" --allow-slow >"$T/o" 2>&1 && grep -q '^fuzz: ' "$T/o" || bad "L5 test --fuzz file --allow-slow: $(tr '\n' '|' <"$T/o" | head -c 300)"
sh "$HS" test -r "$T" >"$T/o" 2>&1; [ $? -ne 0 ] && grep -Fq '1 FAIL (bad.hua)' "$T/o" || bad "L5 test -r <folder>: $(tr '\n' '|' <"$T/o" | head -c 300)"
# L6 build: -OutExe and -o name the output the same way (any order, -Gui accepted); hua.sh knew only -o and wrote build/cli/<stem>
sh "$HS" build "$T/ok.hua" -OutExe "$T/b1" >/dev/null 2>&1 && [ -x "$T/b1" ] && [ "$("$T/b1")" = 3 ] || bad "L6 build -OutExe did not write $T/b1"
sh "$HS" build -v "$T/ok.hua" -Gui -o "$T/b2" >/dev/null 2>&1 && [ -x "$T/b2" ] || bad "L6 build -v file -Gui -o did not write $T/b2"
sh "$HS" build "$T/ok.hua" -outexe "$T/b3" >/dev/null 2>&1 && [ -x "$T/b3" ] || bad "L6 build -outexe (letter case) did not write $T/b3"
# L7 run: every word after the file goes to the program (`-o x` used to be eaten), -v before them is the launcher's
[ "$(sh "$HS" run "$T/args.hua" -o x -v 2>/dev/null)" = "-o,x,-v" ] || bad "L7 run file -o x -v: $(sh "$HS" run "$T/args.hua" -o x -v 2>&1 | tr '\n' '|')"
[ "$(sh "$HS" run "$T/args.hua" -v -- a --strict 2>/dev/null)" = "a,--strict" ] || bad "L7 run file -v -- a --strict"
# L8 pin with one folder still reaches bin/hua (no plugin.json here, so bin/hua refuses it with exit 1, not a usage error)
sh "$HS" pin "$T/plug" >"$T/o" 2>&1; rc=$?; [ $rc -eq 1 ] || bad "L8 pin <folder> (rc $rc): $(tr '\n' '|' <"$T/o")"
# L9 a bad file is still a check error (exit 1), not a usage error
sh "$HS" check "$T/bad.hua" >/dev/null 2>&1; rc=$?; [ $rc -eq 1 ] || bad "L9 check bad.hua (rc $rc)"
# N1-N4 named arguments (F1, decision D1): a rule call, a module rule call and a method call are errors that show the positional form; constructors keep them
one_err() {  # one_err <label> <file> <text>: check exits 1 and its error holds <text>
  sh "$HS" check "$2" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 1 ] && grep -Fq -- "$3" "$T/o" || bad "$1 (rc $rc): $(tr "\n" "|" <"$T/o" | head -c 300)"
}
one_err N1 "$D/named_arg_rule.hua" "line 7: named arguments are only for \`data\` and variant constructors, so \`b:\` cannot be used here; write the arguments in order without names: \`add(a, b)\`"
one_err N2 "$D/named_arg_method.hua" "so \`sep:\` cannot be used here; write \`.join(..)\` with the arguments in order and no names"
mkdir "$T/m"; printf "rule sub(a Int, b Int) Int\n    return a - b\nend\n" >"$T/m/calc.hua"
printf "use calc\n\nrule main(sys)\n    sys.print(calc.sub(b: 1, a: 10))\nend\n" >"$T/m/main.hua"
one_err N3 "$T/m/main.hua" "write the arguments in order without names: \`calc.sub(a, b)\`"
sh "$HS" test "$D/named_arg_ctor.hua" >"$T/o" 2>&1 && grep -Fq "4 examples: 4 passed, 0 failed" "$T/o" || bad "N4 constructors with names: $(tr "\n" "|" <"$T/o" | head -c 300)"
# V1-V3 a variant with a message text (F3, decision D3): checked like any constructor, and `hua check` says the text is not used yet
one_err V1 "$D/variant_msg_arity.hua" "line 8: variant \`Ready\` takes 0 value(s), found 3"
one_err V2 "$D/variant_msg_type.hua" "field \`path\` of \`ReadFailed\` is Text, found Int"
sh "$HS" check "$D/variant_msg_ok.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(grep -c "warning: the message text after variant" "$T/o")" = 2 ] && grep -Fq "line 4: warning: the message text after variant \`Blocked\` is not used yet" "$T/o" || bad "V3 message warning (rc $rc): $(tr "\n" "|" <"$T/o" | head -c 400)"
[ "$(sh "$HS" run "$D/variant_msg_ok.hua" 2>/dev/null)" = late ] || bad "V3 variant_msg_ok.hua does not run"
[ $fail -eq 0 ] && echo "PASS silent20"
exit $fail
