#!/bin/sh
# Group 15b (Dec 2026): `fm --topic` names agents typed and got nothing for (capabilities, fail, collections) now resolve; every alias
# in FM_TOPIC_ALIASES prints its chunks; an unknown topic names the close topics; a `when` with value arms inside an `if` that is not
# the rule's result warns; the Text methods the `text` topic names all compile and run.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; HS="$ROOT/hua.sh"; D=compiler/tests/lookup15; T=$(mktemp -d "${TMPDIR:-/tmp}/lookup15.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL lookup15: $1"; fail=1; }
# L1 every alias of the alias table prints the same text as the chunk(s) it names, and `fm --list` gives it a size > 0
keys=$(grep '^FM_TOPIC_ALIASES' compiler/src/devtools.hua | grep -o '"[a-z_]*": "[a-z_,]*"' | tr -d '"' | tr -d ' ')
[ -n "$keys" ] || bad "L1 cannot read FM_TOPIC_ALIASES"
"$H" fm --list >"$T/ls" 2>&1
for kv in $keys; do
  k=${kv%%:*}; v=${kv#*:}
  "$H" fm --topic "$k" >"$T/a1" 2>&1; rc=$?; "$H" fm --topic "$v" >"$T/a2" 2>&1
  [ $rc -eq 0 ] && [ -s "$T/a1" ] && cmp -s "$T/a1" "$T/a2" || bad "L1 fm --topic $k (rc $rc) is not $v: $(head -c 100 "$T/a1")"
  grep -Eq "^$k [1-9][0-9]* = " "$T/ls" || bad "L1 fm --list has no size for $k"
done
# L2 the three failed lookups seen in agent runs
"$H" fm --topic capabilities >"$T/c" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq '`io`: `sys.out`' "$T/c" && grep -Fq '`sys.vars` -> `env.Env`' "$T/c" || bad "L2 capabilities (rc $rc): $(head -c 200 "$T/c")"
"$H" fm --topic fail >"$T/c" 2>&1; rc=$?; "$H" fm --topic result >"$T/r" 2>&1
[ $rc -eq 0 ] && [ -s "$T/c" ] && cmp -s "$T/c" "$T/r" || bad "L2 fail is not result (rc $rc): $(head -c 200 "$T/c")"
"$H" fm --topic collections >"$T/c" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'copy on assignment' "$T/c" && grep -Fq 'Maps `{K: V}`' "$T/c" && grep -Fq 'Sets `{T}`' "$T/c" || bad "L2 collections (rc $rc): $(head -c 200 "$T/c")"
"$H" fm --for "collections" >"$T/c" 2>&1; grep -Fq 'Sets `{T}`' "$T/c" || bad "L2 fm --for collections lacks sets"
# L3 an unknown topic: exit 1, one line, the close topic names (several when several are close), still the valid list
"$H" fm --topic colection >"$T/u" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(wc -l <"$T/u")" -eq 1 ] && grep -Fq 'unknown topic `colection` (did you mean `collection` or `collections`?); valid topics: ' "$T/u" || bad "L3 close names (rc $rc): $(head -c 200 "$T/u")"
"$H" fm --topic fil >"$T/u" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq '(did you mean `fail`, `file`, `fails` or `files`?)' "$T/u" || bad "L3 fil (rc $rc): $(head -c 200 "$T/u")"
"$H" fm --topic nosuch >"$T/u" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'unknown topic `nosuch`; valid topics: ' "$T/u" || bad "L3 nosuch (rc $rc): $(head -c 200 "$T/u")"
# W1 a `when` with value arms inside an `if`, not the rule's result: one warning per `when`, check still exits 0, no per-arm noise
sh "$HS" check "$D/whenif.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/o")" = 2 ] && grep -Fq 'whenif.hua: line 5: warning: the `when` arms are values and are discarded here' "$T/o" && grep -Fq 'line 16: warning: the `when` arms are values' "$T/o" && grep -Fq 'add `return` to each arm, or make the `when` the last expression' "$T/o" || bad "W1 whenif.hua (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 400)"
# W2 the right patterns stay silent: `when` as the result, arms that return, an `if`/`else` result, arms that change a local or print
sh "$HS" check "$D/whenif_ok.hua" >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -q 'warning' "$T/o" || bad "W2 whenif_ok.hua warned (rc $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
# T1 every Text method the `text` topic names compiles and runs; the topic names Text slices and `.index_of` -> `Int?`
sh "$HS" test "$D/textmethods.hua" >"$T/o" 2>&1 || bad "T1 textmethods.hua: $(tr '\n' '|' <"$T/o" | head -c 300)"
"$H" fm --topic text >"$T/t" 2>&1
grep -Fq '`s[a..b]`' "$T/t" && grep -Fq '`.index_of(p)` -> `Int?`' "$T/t" && grep -Fq '`.codes`' "$T/t" || bad "T1 text topic lacks the slice / index_of / codes line"
[ $fail -eq 0 ] && echo "PASS lookup15"
exit $fail
