#!/bin/sh
# Group 22 (Dec 2026, docs/SILENT-PROBE-RESULTS.md NEW-1..3 and class D): `.print` on a value, a dropped `Pass`/`Fail`/`Hold`, bare values
# on their own line, a value inside type brackets, an extra or lost `end` reported once at the right line, and `hua rename` capping its
# file list. Each reject fixture must give exactly ONE error line (no cascade) holding the text; the fixtures are also in MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; H="$ROOT/bin/hua"; D=compiler/tests/silent22; T=$(mktemp -d "${TMPDIR:-/tmp}/silent22.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent22: $1"; fail=1; }
rej() {  # rej <file> <text>: check fails with exactly one error line, and it holds <text>
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*: ' "$T/o")" = 1 ] && grep -Fq -- "$2" "$T/o" || bad "$1 (rc $rc, want one error with $2): $(tr '\n' '|' <"$T/o" | head -c 400)"
}
quiet() {  # quiet <file>: check passes with no warning
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" || bad "$1 should check quietly (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
}
# S1 `.print`/`.warn` on a value (NEW-1); the printing receivers stay accepted
rej print_recv_text.hua '`Text` has no method `.print(..)`; write `sys.print(x)` inside `rule main(sys)`'
rej print_recv_int.hua '`Int` has no method `.warn(..)`; write `sys.warn(x)`'
quiet print_ok.hua
# S2 `Pass`/`Fail`/`Hold` alone on a line that is not the result (NEW-2): an error that names `return`; results stay accepted
rej fail_dropped.hua 'line 5: `Fail(..)` alone on this line is dropped and the rule goes on; write `return Fail(..)`'
rej fail_dropped_loop.hua 'line 6: `Pass(..)` alone on this line is dropped'
rej hold_dropped.hua 'line 6: `Hold(..)` alone on this line is dropped'
quiet result_tail_ok.hua
sh "$HS" test "$D/result_tail_ok.hua" >"$T/o" 2>&1 || bad "S2 result_tail_ok test: $(tr '\n' '|' <"$T/o" | head -c 300)"
# S3 bare values (NEW-2 warnings): exactly 5 warnings, check still exit 0; the arm placeholder, capability calls and results stay quiet
sh "$HS" check "$D/bare_values.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 5 ] && grep -Fq 'line 19: warning: this value on its own line does nothing' "$T/o" \
  && grep -Fq 'line 21: warning: `P(..)` builds a value and discards it here' "$T/o" && grep -Fq 'line 22: warning: `Box(..)` builds a value' "$T/o" \
  && grep -Fq 'line 23: warning: `n` alone on a line does nothing' "$T/o" && grep -Fq 'line 24: warning: the result of `total(..)` is discarded here' "$T/o" \
  || bad "S3 bare_values (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 600)"
quiet bare_values_ok.hua
# S4 type brackets hold a type (NEW-3)
rej list_type_literal.hua 'the brackets of `[T]()` / `{K: V}()` need a type, not a value'
rej map_type_literal.hua 'the brackets of `[T]()` / `{K: V}()` need a type, not a value'
rej list_type_module.hua '`zzz` in this type is not a module this file uses'
quiet list_type_ok.hua
# S5 an extra or lost `end`: one error at the right line (was "unexpected `else`: reserved word, rename it" or one "unexpected `>>`" per example)
rej extra_end_header.hua 'line 6: `else` with no open `if`: the `end` on line 4 already closed the `if` from line 4; remove the extra `end`'
rej extra_end_line.hua 'line 7: `else` with no open `if`: the `end` on line 6 already closed the `if` from line 4'
rej while_lost_end.hua 'line 7: `else` inside the `while` from line 5; that block needs its `end` before this line'
rej lost_end_example.hua 'line 3: expected `end` for `rule clamp` before line 11, where the next `>>` example starts; add `end` there'
rej extra_end_rule.hua 'line 9: unexpected `n` outside any rule: `rule clamp` (line 4) was closed by the `end` on line 8; an extra `end` between them closed it early'
rej unfinished_value.hua 'line 5: the value on this line is not finished; close its `(` or `[`, or write the value'
quiet bracket_lines_ok.hua
sh "$HS" test "$D/bracket_lines_ok.hua" >"$T/o" 2>&1 || bad "S5 bracket_lines_ok test: $(tr '\n' '|' <"$T/o" | head -c 300)"
# S6 `hua rename` names the first five files, then `+N more` (was every file on one line)
mkdir -p "$T/rn"
printf '>> helper(2) == 3\nrule helper(n Int) Int\n    n + 1\nend\n' >"$T/rn/util.hua"
for i in 1 2 3 4 5 6 7; do printf 'use util\n\n>> f%s(1) == 2\nrule f%s(n Int) Int\n    util.helper(n)\nend\n' $i $i >"$T/rn/a$i.hua"; done
"$H" rename "$T/rn/util.hua" helper bump >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -q '^renamed helper -> bump: 9 lines in 8 files (util.hua, a[0-9].hua, a[0-9].hua, a[0-9].hua, a[0-9].hua, +3 more)$' "$T/o" || bad "S6 rename list (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
grep -q 'util.bump(n)' "$T/rn/a7.hua" || bad "S6 rename did not reach a7.hua"
[ $fail -eq 0 ] && echo "PASS silent22"
