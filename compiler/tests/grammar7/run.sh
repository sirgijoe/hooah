#!/bin/sh
# Group 7 grammar (Dec 2026): several patterns per `when` arm (D1), `a..b` range arms (D2, end excluded), `_` digit separators (D5),
# line breaks and the end of the file named in words in diagnostics (C2). The same files are listed in compiler/tests/MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/grammar7; T=$(mktemp -d "${TMPDIR:-/tmp}/grammar7.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL grammar7: $1"; fail=1; }
for f in multi_pat range_pat digit_sep; do
  sh "$HS" test "$D/$f.hua" >"$T/o.txt" 2>&1 || bad "$f.hua should pass: $(tr '\n' '|' <"$T/o.txt" | head -c 400)"
done
rej() {
  sh "$HS" check "$D/$1.hua" >"$T/o.txt" 2>&1 && { bad "$1.hua was accepted"; return; }
  grep -Fq -- "$2" "$T/o.txt" || bad "$1.hua message lacks [$2]: $(tr '\n' '|' <"$T/o.txt" | head -c 400)"
}
rej multi_bind 'an arm with several patterns cannot bind names'
rej multi_wild '`_` must be an arm by itself'
rej range_empty 'range arm `5..5` matches nothing'
rej range_overlap 'overlaps an earlier arm'
rej range_overlap2 'overlaps an earlier arm'
rej range_text 'a range arm needs an Int value'
rej range_float 'a range arm takes Int literals'
rej sep_double 'digit separator `_`'
rej sep_trailing 'digit separator `_`'
rej c2_newline 'found the end of the line'
rej c2_eof 'unexpected end of file'
# C2: no diagnostic may hold a raw line break inside backticks
grep -q '^`$' "$T/o.txt" && bad "raw line break in a diagnostic"
sh "$HS" check "$D/c2_newline.hua" 2>&1 | grep -q '^`$' && bad "c2_newline: raw line break in a diagnostic"
[ $fail -eq 0 ] && echo "grammar7: all checks passed"
exit $fail
