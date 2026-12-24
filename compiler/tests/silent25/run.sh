#!/bin/sh
# Group 25 (Dec 2026, docs/AUDIT-silent-ignore.md "Group 25"): a `//` comment after a value that reads as code is an error (audit F2, B100), a lone text after it a warning,
# a `use ... as` error names the file and the `use` line (probe f10_alias), and a damaged block header gives one error, not a cascade.
# Reject fixtures give exactly the error lines listed; the fixtures are also in MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/silent25; T=$(mktemp -d "${TMPDIR:-/tmp}/silent25.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL silent25: $1"; fail=1; }
rej() {  # rej <file> <n> <text>...: check fails with exactly <n> error lines, holding every <text>
  f=$1; n=$2; shift 2
  sh "$HS" check "$D/$f" >"$T/o" 2>&1; rc=$?
  ok=1; [ $rc -ne 0 ] && [ "$(grep -c ': line [0-9]*: ' "$T/o")" = "$n" ] || ok=0
  for t in "$@"; do grep -Fq -- "$t" "$T/o" || ok=0; done
  [ $ok = 1 ] || bad "$f (rc $rc, want $n error line(s) with: $*): $(tr '\n' '|' <"$T/o" | head -c 500)"
}
warn1() {  # warn1 <file> <text>: check passes with exactly one warning, holding <text>, and the examples pass
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 1 ] && grep -Fq -- "$2" "$T/o" || bad "$1 (rc $rc, want one warning with $2): $(tr '\n' '|' <"$T/o" | head -c 400)"
  sh "$HS" test "$D/$1" >"$T/o" 2>&1 || bad "$1 test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
quiet() {  # quiet <file>: check passes with no warning, and its examples pass
  sh "$HS" check "$D/$1" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" && grep -Fqx "OK: $D/$1 checked cleanly" "$T/o" || bad "$1 should check quietly (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
  sh "$HS" test "$D/$1" >"$T/o" 2>&1 || bad "$1 test: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
# S1 audit F2: `//` after a value whose comment reads as the rest of an expression (a name of the file, a member, a bracket, a text)
rej f2_member.hua 1 'f2_member.hua: line 4: `//` starts a comment, so `k` is dropped; for integer division write `div`, to join text write `+`'
rej f2_paren.hua 1 'f2_paren.hua: line 4: `//` starts a comment, so `n` is dropped; for integer division write `div`, to join text write `+`'
warn1 f2_text.hua 'f2_text.hua: line 4: warning: `//` starts a comment here, so `"/catalog.json"` is ignored; for integer division write `div`; for text join use `+`'
quiet f2_words_ok.hua
# S2 probe f10_alias: the `use` line is named, for a standard module and for a user module the code still calls by its own name
rej alias_std.hua 1 'alias_std.hua: line 2: `use json as zq`: a standard module keeps its own name; write `use json`'
rej alias_user.hua 1 'alias_user.hua: line 2: `use g25_helper as hp` names the module `hp`, so `g25_helper` is unknown in this file; write `hp.` where the code says `g25_helper.`, or remove ` as hp`'
quiet g25_helper.hua
# S3 cascade: one error for a damaged header or a stray word, the body up to its `end` skipped; consecutive stray lines fold; a second root stays
rej cascade_header.hua 1 'cascade_header.hua: line 2: expected `(` after `rule Int` (skipped 5 lines of the body, up to the `end` on line 8)'
rej cascade_stray.hua 1 'cascade_stray.hua: line 2: unexpected top-level `rules` (skipped 4 lines of the body, up to the `end` on line 7)'
rej cascade_fold.hua 1 'cascade_fold.hua: line 6: unexpected top-level `print` (and the next 2 lines, to line 9)'
rej cascade_two_roots.hua 2 'cascade_two_roots.hua: line 2: expected `(` after `rule Int` (skipped 2 lines of the body, up to the `end` on line 5)' 'cascade_two_roots.hua: line 7: unexpected top-level `rules` (skipped 1 line of the body, up to the `end` on line 9)'
[ $fail -eq 0 ] && echo "PASS silent25"
