#!/bin/sh
# Group 26 (Dec 2026, docs/AUDIT-silent-ignore.md "Group 26"): a stray `:` `then` `do` `{` `,` `;` `|` `->` `=` after a header, field or variant
# line gives ONE plain error; an arm on the `when` line is an error; a missing `)` gives one error; one plain word after `//` is no error;
# a warning in a multi-pattern arm prints once; `check --strict` prints every warning; a negative map key written twice is an error.
# Reject fixtures give exactly the error lines listed; the fixtures are also in MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/silent26; T=$(mktemp -d "${TMPDIR:-/tmp}/silent26.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent26: $1"; fail=1; }
rej() {  # rej <file> <n> <text>...: check fails with exactly <n> error lines, holding every <text>
  f=$1; n=$2; shift 2
  sh "$HS" check "$D/$f" >"$T/o" 2>&1; rc=$?
  ok=1; [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*[:0-9]*: ' "$T/o")" = "$n" ] || ok=0
  for t in "$@"; do grep -Fq -- "$t" "$T/o" || ok=0; done
  [ $ok = 1 ] || bad "$f (rc $rc, want $n error line(s) with: $*): $(tr '\n' '|' <"$T/o" | head -c 500)"
}
warn1() {  # warn1 <file> <text>: check passes with exactly one warning, holding <text>, and the examples pass
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 1 ] && grep -Fq -- "$2" "$T/o" || bad "$1 (rc $rc, want one warning with $2): $(tr '\n' '|' <"$T/o" | head -c 400)"
  sh "$HS" test "$D/$1" >"$T/o" 2>&1 || bad "$1 test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
quiet() {  # quiet <file>: check passes with no warning, and its examples pass (a file with none: check only)
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" && grep -Fqx "OK: $D/$1 checked cleanly" "$T/o" || bad "$1 should check quietly (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
  grep -q '^>>' "$D/$1" || return 0
  sh "$HS" test "$D/$1" >"$T/o" 2>&1 || bad "$1 test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
# S1 item 1: one plain error for a stray token after a header, field or variant line (the rest of the line is skipped)
rej colon_if.hua 1 'colon_if.hua: line 3: the `if` line ends after its condition; Hooah has no `:` here; remove it'
rej colon_rule.hua 1 'colon_rule.hua: line 2: the `rule f` line ends after its header; Hooah has no `:` here; remove it'
rej data_commas.hua 1 'data_commas.hua: line 3: one field per line in `data P`, with no commas; put `age` on the next line'
rej choice_pipe_head.hua 1 'choice_pipe_head.hua: line 2: the `choice C` line ends after the name; list the variants on the lines below, one per line, with no `=` or `|`'
rej choice_pipe_body.hua 1 'choice_pipe_body.hua: line 3: one variant per line in `choice C`, with no `|`; put `B` on the next line'
rej arrow_rule.hua 1 'arrow_rule.hua: line 2: the `rule f` line ends after its header; Hooah has no `->`: write the return type right after the `)`, as in `rule f(x Int) Int`'
rej brace_rule.hua 1 'brace_rule.hua: line 2: the `rule f` line ends after its header; Hooah blocks have no `{`: remove `{` and `}` and close the block with `end`'
rej do_while.hua 1 'do_while.hua: line 3: the `while` line ends after its condition; Hooah has no `do` here; remove it'
rej semicolon.hua 1 'semicolon.hua: line 3:10: Hooah has no `;`: a statement ends at the end of its line; remove it'
# S2 item 3: an arm on the `when` line; item 8: a header with no `)`
rej when_head.hua 1 'when_head.hua: line 3: the `when` line ends after the value it matches; put `1` and the arms on the next lines'
rej paren_missing.hua 1 'paren_missing.hua: line 2: expected `)` after parameters'
# S3 item 4: one word after `//`: no error; the group 25 warning rule decides
quiet slash_word_ok.hua
warn1 slash_word_warn.hua 'slash_word_warn.hua: line 4: warning: `//` starts a comment here, so `step_size` is ignored'
# S4 item 2: a warning in a multi-pattern arm prints and counts once
warn1 warn_dedup.hua 'warn_dedup.hua: line 6: warning: `n + 1` is computed and discarded here'
sh "$HS" check "$D/warn_dedup.hua" 2>&1 | grep -Fqx "OK: $D/warn_dedup.hua checked, with 1 warning" || bad "warn_dedup.hua: want 'checked, with 1 warning'"
# S5 item 5: plain check keeps the cap of 5; --strict prints every warning (and still fails)
sh "$HS" check "$D/strict_all.hua" >"$T/o" 2>&1; rc=$?
{ [ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 5 ] && grep -Fqx '(+2 more warnings)' "$T/o" && grep -Fqx "OK: $D/strict_all.hua checked, with 7 warnings" "$T/o"; } || bad "strict_all.hua plain check (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 500)"
sh "$HS" check "$D/strict_all.hua" --strict >"$T/o" 2>&1; rc=$?
{ [ $rc -eq 1 ] && [ "$(grep -c ': warning: ' "$T/o")" = 7 ] && ! grep -q 'more warnings' "$T/o" && grep -Fq "line 10: warning: \`h\` is assigned but never read" "$T/o" && grep -Fqx "FAIL: $D/strict_all.hua checked, with 7 warnings (--strict: warnings fail)" "$T/o"; } || bad "strict_all.hua --strict (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 700)"
sh "$HS" test "$D/strict_all.hua" >"$T/o" 2>&1 || bad "strict_all.hua test: $(tr '\n' '|' <"$T/o" | head -c 300)"
# S6 item 6: unused `use` with an alias and of a plugin with `>>` examples; `V()` coverage; a negative key written twice
warn1 unused_alias.hua 'unused_alias.hua: line 2: warning: `use u26_helper as hh` is not used: nothing in this file names `hh`; remove the line'
quiet u26_helper.hua
HUA_PLUGIN_ROOT="$ROOT/compiler/tests/plugins/shipped_ok/shipped" sh "$HS" check "$D/unused_plugin.hua" >"$T/o" 2>&1; rc=$?
{ [ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 1 ] && grep -Fq 'unused_plugin.hua: line 3: warning: `use demo` is not used' "$T/o"; } || bad "unused_plugin.hua (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 400)"
rej hold_paren.hua 1 'hold_paren.hua: line 4: `Hold()` names none of the 1 value(s) of `Hold`'
rej pass_paren.hua 1 'pass_paren.hua: line 11: `Pass()` names none of the 1 value(s) of `Pass`'
rej mod_paren.hua 1 'mod_paren.hua: line 6: `u26_shapes.Circle()` names none of the 1 value(s) of `u26_shapes.Circle`'
rej multi_paren.hua 1 'multi_paren.hua: line 10: `Bad()` names none of the 1 value(s) of `Bad`'
quiet good_paren_ok.hua
quiet u26_shapes.hua
rej map_neg_key.hua 1 'map_neg_key.hua: line 3: `-1` is in this map twice'
[ $fail -eq 0 ] && echo "PASS silent26"
[ $fail -eq 0 ]
