#!/bin/sh
# Group 24 (Dec 2026, docs/AUDIT-silent-ignore.md "Group 24"): `hua check --strict` and the check wording with warnings (D4), a block header,
# field, variant or constant with more text on its line (D6, audit F11-F13), and `V()` for a variant that holds values (audit F24).
# Reject fixtures give exactly ONE error line holding the text; the fixtures are also in MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/silent24; T=$(mktemp -d "${TMPDIR:-/tmp}/silent24.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent24: $1"; fail=1; }
rej() {  # rej <file> <text>: check fails with exactly one error line, and it holds <text>
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*: ' "$T/o")" = 1 ] && grep -Fq -- "$2" "$T/o" || bad "$1 (rc $rc, want one error with $2): $(tr '\n' '|' <"$T/o" | head -c 400)"
}
quiet() {  # quiet <file>: check passes with no warning, and its examples pass
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" && grep -Fqx "OK: $D/$1 checked cleanly" "$T/o" || bad "$1 should check quietly (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
  sh "$HS" test "$D/$1" >"$T/o" 2>&1 || bad "$1 test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
ck() {  # ck <want rc> <want last stdout line> <check args...>: exit code and the OK/FAIL line (stdout); stderr kept apart
  want=$1; line=$2; shift 2
  sh "$HS" check "$@" >"$T/o" 2>"$T/e"; rc=$?
  [ $rc -eq "$want" ] && [ "$(tail -n 1 "$T/o")" = "$line" ] || bad "check $* (rc $rc, want $want and: $line): out $(tr '\n' '|' <"$T/o") err $(tr '\n' '|' <"$T/e" | head -c 300)"
}
# S1 D4: plain check keeps exit 0 but no longer says "cleanly" after warnings; --strict (any position before `--`) makes a warning exit 1
ck 0 "OK: $D/warn_two.hua checked, with 2 warnings" "$D/warn_two.hua"
ck 1 "FAIL: $D/warn_two.hua checked, with 2 warnings (--strict: warnings fail)" "$D/warn_two.hua" --strict
ck 1 "FAIL: $D/warn_two.hua checked, with 2 warnings (--strict: warnings fail)" --strict "$D/warn_two.hua"
ck 0 "OK: $D/strict_ok.hua checked cleanly" --strict "$D/strict_ok.hua"
ck 0 "OK: $D/warn_seven.hua checked, with 7 warnings" "$D/warn_seven.hua"   # five shown, then (+2 more warnings); the count is all seven
grep -Fqx '(+2 more warnings)' "$T/e" && [ "$(grep -c ': warning: ' "$T/e")" = 5 ] || bad "warn_seven: want 5 warning lines and (+2 more warnings) on stderr: $(tr '\n' '|' <"$T/e" | head -c 300)"
sh "$HS" check "$D/warn_two.hua" --strict --timings >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q '^timings: ' "$T/o" || bad "check --strict --timings (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
sh "$HS" check "$D/strict_ok.hua" --strct >"$T/o" 2>&1; rc=$?   # a misspelt flag is still exit 2, and the usage line names --strict
[ $rc -eq 2 ] && grep -Fq 'unknown flag `--strct`' "$T/o" && grep -Fq -- '--strict' "$T/o" || bad "check --strct (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
sh "$HS" test "$D/strict_ok.hua" --strict >"$T/o" 2>&1; rc=$?   # --strict is a check flag only
[ $rc -eq 2 ] && grep -Fq 'hua test: unknown flag `--strict`' "$T/o" || bad "test --strict (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
for f in warn_two warn_seven strict_ok; do sh "$HS" test "$D/$f.hua" >"$T/o" 2>&1 || bad "$f test: $(tr '\n' '|' <"$T/o" | head -c 300)"; done
# S2 D6 / F11: a block header ends at its line (the text after it used to become the first body statement)
rej header_if.hua 'line 4: the `if` line ends after its condition; put `return` and the rest of the body on the next line'
rej header_else_if.hua 'line 6: the `else if` line ends after its condition; put `return` and the rest of the body on the next line'
rej header_else.hua 'line 7: the `else` line ends after `else`; put `t` and the rest of the body on the next line'
rej header_while.hua 'line 5: the `while` line ends after its condition; put `x` and the rest of the body on the next line'
rej header_each.hua 'line 5: the `each` line ends after what it walks; put `s` and the rest of the body on the next line'
rej header_rule.hua 'line 3: the `rule g24_ident` line ends after its header; put `x` and the rest of the body on the next line'
# S3 D6 / F12: one statement per line in a `when` arm too (multi-line and one-line arms)
rej arm_two_stmts.hua 'line 7: one statement per line; put `y` on a new line'
rej arm_one_line.hua 'line 6: one statement per line; put `y` on a new line'
# S4 D6 / F13: one field, variant or constant per line; a variant's fields need their `)`; nothing after a `data` name
rej two_fields.hua 'line 3: one field per line in `data Person`; put `age` on the next line'
rej two_variants.hua 'line 3: one variant per line in `choice Light`; put `Green` on the next line'
rej variant_paren.hua 'line 4: expected `)` to close the fields of variant `Blocked`'
rej two_consts.hua 'line 2: one constant per line; put `MAX` on the next line'
rej data_header.hua 'line 2: the `data Person` line ends after the name; put `name` on the next line'
quiet lines_ok.hua
# S5 F24: `Bad()` for `Bad(why Text)` named nothing and checked clean; `Bad`, `Bad(_)` and `Bad(why)` stay
rej variant_empty_parens.hua 'line 11: `Bad()` names none of the 1 value(s) of `Bad`; write `Bad` (no parentheses) to match it whatever it holds, or name its values: `Bad(_)`'
quiet variant_parens_ok.hua
[ $fail -eq 0 ] && echo "PASS silent24"
