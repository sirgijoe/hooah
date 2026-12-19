#!/bin/sh
# Group 11 (Dec 2026): a name assigned only inside `if` branches and used after the block says to assign it before the block;
# `fm --brief` carries the `.pop()` -> `T?` fact.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; HS="$ROOT/hua.sh"; D=compiler/tests/hints11; T=$(mktemp -d "${TMPDIR:-/tmp}/hints11.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL hints11: $1"; fail=1; }
sh "$HS" check "$D/ifassign.hua" >"$T/o" 2>&1
grep -Fq 'unknown name `label`' "$T/o" && grep -Fq 'assign it before the block' "$T/o" || bad "H1 if-branch hint: $(head -c 200 "$T/o")"
"$H" fm --brief >"$T/b" 2>&1
grep -Fq '.pop()` gives `T?`' "$T/b" || bad "H2 brief lacks .pop() -> T?"
[ "$(wc -c <"$T/b")" -le 2250 ] || bad "H2 brief over 2250 bytes"
# H3 topic names agents typed and got "unknown topic" for
for pair in files:fs file:fs process:proc list:lists strings:text records:data sort:sorting; do
  a=${pair%%:*}; t=${pair##*:}
  "$H" fm --topic "$a" >"$T/a1" 2>&1; "$H" fm --topic "$t" >"$T/a2" 2>&1
  [ -s "$T/a2" ] && cmp -s "$T/a1" "$T/a2" || bad "H3 fm --topic $a is not $t: $(head -c 100 "$T/a1")"
done
# H4 manual lines agents asked for; each fact is run in facts.hua
sh "$HS" test "$D/facts.hua" >"$T/f" 2>&1 || bad "H4 facts.hua: $(head -c 200 "$T/f")"
"$H" fm --topic result 2>&1 | grep -Fq 'no `.err` accessor' || bad "H4 result topic lacks the Fail(e) line"
"$H" fm --topic core_notes 2>&1 | grep -Fq 'copy on assignment' || bad "H4 core_notes lacks the copy line"
"$H" fm --topic text 2>&1 | grep -Fq '`.words` with no argument' || bad "H4 text topic lacks the .words line"
# H5 the same hint for names assigned only inside an `each`, a `while` or a `when` arm
for f in loopassign whenassign; do
  sh "$HS" check "$D/$f.hua" >"$T/o" 2>&1
  grep -Fq 'assign it before the block' "$T/o" || bad "H5 $f hint: $(head -c 200 "$T/o")"
done
# H6 two range arms that leave one value unmatched (`0..9` then `10..19`) get a warning; check still passes; adjacent ranges and a lone range do not
sh "$HS" check "$D/rangegap.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 1 ] && grep -Fq 'write `0..10`' "$T/o" || bad "H6 range gap (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
# H7 (group 13a, Dec 2026) `fm --for` resolves topic aliases like `--topic` (it printed nothing for `lists`), also mixed with other words and with a file
for pair in lists:lists list:lists fails:result optional:result files:fs; do
  a=${pair%%:*}; t=${pair##*:}
  "$H" fm --for "$a" >"$T/a1" 2>&1; "$H" fm --topic "$t" >"$T/a2" 2>&1
  [ -s "$T/a1" ] && cmp -s "$T/a1" "$T/a2" || bad "H7 fm --for $a lacks the $t chunk: $(head -c 100 "$T/a1")"
done
"$H" fm --for "sort lists" >"$T/a1" 2>&1
grep -Fq 'Sorting:' "$T/a1" && grep -Fq 'copy on assignment' "$T/a1" || bad "H7 mixed --for 'sort lists' lacks sorting or lists: $(head -c 100 "$T/a1")"
"$H" fm "$D/facts.hua" --for "lists" >"$T/a1" 2>&1
grep -Fq 'copy on assignment' "$T/a1" || bad "H7 file + --for lists lacks the lists note: $(head -c 100 "$T/a1")"
[ $fail -eq 0 ] && echo "PASS hints11"
exit $fail
