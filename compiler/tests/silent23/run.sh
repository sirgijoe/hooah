#!/bin/sh
# Group 23 (Dec 2026, docs/AUDIT-silent-ignore.md "Group 23"): a repeated `use`, a repeated literal map key, a line after `return`/`break`/
# `continue`, an `else if` that repeats an earlier condition, a value thrown away by a rule with no result type, an unused `use`, and
# `hua test` on a file with no examples. Reject fixtures give exactly ONE error line holding the text; the fixtures are also in MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/silent23; T=$(mktemp -d "${TMPDIR:-/tmp}/silent23.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent23: $1"; fail=1; }
rej() {  # rej <file> <text>: check fails with exactly one error line, and it holds <text>
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*: ' "$T/o")" = 1 ] && grep -Fq -- "$2" "$T/o" || bad "$1 (rc $rc, want one error with $2): $(tr '\n' '|' <"$T/o" | head -c 400)"
}
quiet() {  # quiet <file>: check passes with no warning, and its examples pass
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" || bad "$1 should check quietly (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
  sh "$HS" test "$D/$1" >"$T/o" 2>&1 || bad "$1 test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
warns() {  # warns <file> <count> <text>...: check exit 0 with exactly <count> warnings holding each <text>; the examples still pass
  f=$1; n=$2; shift 2
  sh "$HS" check "$D/$f" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = "$n" ] || { bad "$f (rc $rc, want $n warnings): $(tr '\n' '|' <"$T/o" | head -c 500)"; return; }
  for w in "$@"; do grep -Fq -- "$w" "$T/o" || bad "$f lacks: $w"; done
  sh "$HS" test "$D/$f" >"$T/o" 2>&1 || bad "$f test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
# S1 the same module twice (was accepted; the second line did nothing)
rej dup_use.hua 'line 3: `use json` is already on line 2; remove this line'
# S2 a literal map key twice (audit F9: the later value won with no message)
rej dup_map_key.hua 'line 3: `"tea"` is in this map twice; the later value replaces the earlier one, so keep one'
rej dup_map_key_int.hua '`10` is in this map twice'
quiet map_keys_ok.hua
# S3 a line after `return`, `break`, `continue` (audit F8): one warning per block
warns unreachable.hua 4 'line 7: warning: this line never runs: the `return` on line 6 leaves the block first' \
  'line 20: warning: this line never runs: the `break` on line 19' 'line 23: warning: this line never runs: the `continue` on line 22' \
  'line 31: warning: this line never runs: the `return` on line 30'
quiet reachable_ok.hua
# S4 an unused `use` (audit F10); a module named only in a type counts as used
warns unused_use.hua 1 'line 3: warning: `use csv` is not used: nothing in this file names `csv`; remove the line'
quiet used_use_ok.hua
# S5 `hua test` with no examples (audit F15): the note on stderr, not stdout; exit stays 0 (decision D5, exit 1, is held: see the audit doc)
sh "$HS" test "$D/zero_examples.hua" >"$T/o" 2>"$T/e"; rc=$?
[ $rc -eq 0 ] && grep -Fq 'checked nothing here' "$T/e" && ! grep -q 'checked nothing' "$T/o" || bad "S5 zero_examples (rc $rc): out $(tr '\n' '|' <"$T/o") err $(tr '\n' '|' <"$T/e" | head -c 300)"
sh "$HS" check "$D/zero_examples.hua" >"$T/o" 2>&1 || bad "S5 zero_examples check: $(tr '\n' '|' <"$T/o" | head -c 300)"
# S6 probe UNCERTAIN items: a repeated `else if` condition, a deleted result type with a longer last value
warns else_if_same.hua 1 'line 9: warning: this `else if` repeats the condition on line 5, so its branch never runs'
quiet else_if_ok.hua
warns lost_result_type.hua 1 'line 3: warning: rule `alive` returns Nothing (no result type in its header), so this last value is thrown away; if it is the result, write `rule alive(..) Bool`'
[ $fail -eq 0 ] && echo "PASS silent23"
