#!/bin/sh
# Group 3 agent commands (Dec 2026): impact lists the rules that use a rule (A3), patch runs the test files that use the patched module (B2),
# patch --line edits one line of a rule (B3), test <folder> runs every test file in it (B6). Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; HS="$ROOT/hua.sh"; T=$(mktemp -d "${TMPDIR:-/tmp}/agentcmds.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL agent_cmds: $1"; fail=1; }
mk() {
  rm -rf "$T/p"; mkdir -p "$T/p"
  printf '>> (2) == 4\nrule dbl(x Int) Int\n    x * 2\nend\n\nrule quad(x Int) Int\n    dbl(dbl(x))\nend\n' >"$T/p/calc.hua"
  printf 'use calc\n\n>> run() == 6\nrule run() Int\n    calc.dbl(3)\nend\n' >"$T/p/app.hua"
  printf 'use calc\n\n>> check() == 4\nrule check() Int\n    calc.quad(1)\nend\n' >"$T/p/calc_test.hua"
  printf 'rule note() Int\n    1\nend\n' >"$T/p/notes.hua"
}
mk
# A3 impact ends its report with one comment line naming the rules that use the target (not its tests), capped at 8 names
"$H" impact "$T/p/calc.hua" dbl >"$T/a.txt" 2>&1
[ "$(tail -n 1 "$T/a.txt")" = "// used by 2 rules: quad, app.run" ] || bad "A3 impact used-by line: $(tail -n 1 "$T/a.txt")"
awk 'BEGIN { print "rule t() Int\n    1\nend\n"; for (i = 0; i < 12; i++) printf "rule c%02d() Int\n    t()\nend\n\n", i }' >"$T/many.hua"
"$H" impact "$T/many.hua" t >"$T/a.txt" 2>&1
[ "$(tail -n 1 "$T/a.txt")" = "// used by 12 rules: c00, c01, c02, c03, c04, c05, c06, c07 (+4 more)" ] || bad "A3 impact used-by cap: $(tail -n 1 "$T/a.txt")"
"$H" impact "$T/p/calc.hua" run 2>&1 | grep -q '^// used by' && bad "A3 a rule nobody calls should print no used-by line"
# B3 patch --line replaces one line of the named rule (whole-line match keeps the indent; else a unique substring); 0 or 2+ matches refuse
"$HS" patch "$T/p/calc.hua" dbl --line "x * 2" "x + x" >"$T/b.txt" 2>&1 || bad "B3 patch --line failed: $(head -c 300 "$T/b.txt")"
grep -qx '    x + x' "$T/p/calc.hua" && ! grep -q 'x \* 2' "$T/p/calc.hua" || bad "B3 patch --line did not replace the line: $(tr '\n' '|' <"$T/p/calc.hua")"
grep -q '^OK: patched dbl' "$T/b.txt" || bad "B3 patch --line output: $(head -c 300 "$T/b.txt")"
"$HS" patch "$T/p/calc.hua" quad --line "dbl(x)" "dbl(x + 0)" >"$T/b.txt" 2>&1 || bad "B3 patch --line substring failed: $(head -c 300 "$T/b.txt")"
grep -qx '    dbl(dbl(x + 0))' "$T/p/calc.hua" || bad "B3 substring edit: $(tr '\n' '|' <"$T/p/calc.hua")"
cp "$T/p/calc.hua" "$T/keep.hua"
"$HS" patch "$T/p/calc.hua" dbl --line "nothing here" "x" >"$T/b.txt" 2>&1 && bad "B3 a line that is not there should refuse"
grep -q 'not found in rule `dbl`' "$T/b.txt" || bad "B3 not-found message: $(head -c 300 "$T/b.txt")"
printf 'rule two(x Int) Int\n    y = x\n    y = x\n    y\nend\n' >"$T/two.hua"
"$HS" patch "$T/two.hua" two --line "y = x" "y = 1" >"$T/b.txt" 2>&1 && bad "B3 a line matched twice should refuse"
grep -q 'matches 2 lines of rule `two` (lines 2, 3)' "$T/b.txt" || bad "B3 ambiguous message: $(head -c 300 "$T/b.txt")"
cmp -s "$T/p/calc.hua" "$T/keep.hua" || bad "B3 a refused --line patch changed the file"
"$H" patch "$T/p/calc.hua" dbl --line "x" >"$T/b.txt" 2>&1; [ $? -eq 2 ] || bad "B3 --line with one text should be a usage error"
# B2 patch runs the test files of the project that use the patched module and reports them in one line
mk
"$HS" patch "$T/p/calc.hua" dbl --line "x * 2" "x + x" >"$T/c.txt" 2>&1
[ "$(grep -c '^users:' "$T/c.txt")" = 1 ] && grep -qx 'users: 2 test files pass' "$T/c.txt" || bad "B2 users line (pass): $(tr '\n' '|' <"$T/c.txt" | head -c 400)"
"$HS" patch "$T/p/calc.hua" dbl --line "x + x" "x + 2" >"$T/c.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -qx 'users: 2 of 2 test files FAIL (app.hua, calc_test.hua)' "$T/c.txt" || bad "B2 users line (fail, rc $rc): $(tr '\n' '|' <"$T/c.txt" | head -c 400)"
"$HS" patch "$T/p/notes.hua" note --line "1" "2" >"$T/c.txt" 2>&1; grep -q '^users:' "$T/c.txt" && bad "B2 a module nobody uses should print no users line"
# B6 test <folder>: every .hua file with >> examples, one summary line, failures listed before it
mk
"$HS" test "$T/p" >"$T/d.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/d.txt")" = "test $T/p: 3 files pass (1 without examples)" ] || bad "B6 test folder (pass, rc $rc): $(tr '\n' '|' <"$T/d.txt" | head -c 400)"
printf '>> (1) == 3\nrule inc(x Int) Int\n    x + 1\nend\n' >"$T/p/inc.hua"
"$HS" test "$T/p" >"$T/d.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -qx 'FAIL inc.hua: inc line 1: got 2, expected 3' "$T/d.txt" && [ "$(sed '$d' "$T/d.txt" | tail -n 1)" = "test $T/p: 4 files, 1 FAIL (inc.hua) (1 without examples)" ] && [ "$(tail -n 1 "$T/d.txt")" = "hint: run hua diagnose $T/p/inc.hua to group failures by rule" ] || bad "B6 test folder (fail, rc $rc): $(tr '\n' '|' <"$T/d.txt" | head -c 400)"
mkdir -p "$T/empty"; "$HS" test "$T/empty" >"$T/d.txt" 2>&1; rc=$?; [ $rc -eq 1 ] && grep -q 'no .hua files with examples' "$T/d.txt" || bad "B6 empty folder (rc $rc): $(head -c 200 "$T/d.txt")"
# ---- Group 4 (Dec 2026): fm --topic core_notes, did-you-mean (1.9), failing-example snippet (1.8), unused-local warning (C10), hua search (1.3)
# G4.1 a topic that exists prints its text (core_notes printed nothing); an unknown topic is one line naming the valid topics
"$H" fm --topic core_notes >"$T/g.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -q 'Core Details & Edge Rules' "$T/g.txt" || bad "G4.1 fm --topic core_notes (rc $rc): $(head -c 200 "$T/g.txt")"
"$H" fm --topic core_brief >"$T/g.txt" 2>&1; grep -q 'Syntax & Blocks' "$T/g.txt" || bad "G4.1 fm --topic core_brief: $(head -c 200 "$T/g.txt")"
"$H" fm --topic nosuch >"$T/g.txt" 2>&1; rc=$?
[ $rc -ne 0 ] && [ "$(wc -l <"$T/g.txt")" -eq 1 ] && grep -q 'unknown topic `nosuch`; valid topics: core_brief, core_notes, ' "$T/g.txt" || bad "G4.1 unknown topic (rc $rc): $(head -c 300 "$T/g.txt")"
# G4.2 1.9: a mistyped command, flag or rule name prints one `did you mean` line
mk
dym() { # <expected hint> <command...>
  want=$1; shift; "$@" >"$T/h.txt" 2>&1
  [ "$(grep -c '^did you mean' "$T/h.txt")" = 1 ] && grep -qx "did you mean \`$want\`?" "$T/h.txt" || bad "G4.2 $*: $(tr '\n' '|' <"$T/h.txt" | head -c 300)"
}
dym search "$HS" serch x
dym outline "$H" outlin "$T/p/calc.hua"
dym --project "$H" outline "$T/p/calc.hua" --projct
dym --no-core "$H" context "$T/p/calc.hua" dbl --no-cor
dym --brief "$H" fm --brif
dym quad "$H" context "$T/p/calc.hua" qaud
dym quad "$H" impact "$T/p/calc.hua" qaud
dym dbl "$HS" patch "$T/p/calc.hua" dbll --line "x * 2" "x + x"
"$H" context "$T/p/calc.hua" zzzzzz 2>&1 | grep -q 'did you mean' && bad "G4.2 a name close to nothing should print no hint"
"$H" fm --topic core_note 2>&1 | grep -q 'unknown topic `core_note` (did you mean `core_notes`?); valid topics:' || bad "G4.2 topic hint"
# G4.3 1.8: a failing `>>` example prints the first body line of its rule under the FAIL line; PASS lines stay one line
printf '>> (2) == 4\nrule dbl(x Int) Int\n    // doubles\n    x * 2\nend\n\n>> (1) == 3\nrule inc(x Int) Int\n    x + 1\nend\n' >"$T/s.hua"
"$HS" test "$T/s.hua" >"$T/s.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(cat "$T/s.txt")" = "$(printf 'FAIL s.hua: inc line 7: got 2, expected 3\n  rule inc: x + 1\n2 examples: 1 passed, 1 failed\nhint: run hua diagnose %s to group failures by rule' "$T/s.hua")" ] || bad "G4.3 snippet (rc $rc): $(tr '\n' '|' <"$T/s.txt")"
"$HS" test -v "$T/s.hua" 2>&1 | grep -qx 'PASS s.hua: dbl line 1' || bad "G4.3 PASS line changed"
awk 'BEGIN { printf ">> (1) == 3\nrule long(x Int) Int\n    x + 1 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0\nend\n" }' >"$T/l.hua"
"$HS" test "$T/l.hua" 2>&1 | grep -qx '  rule long: x + 1 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0 + 0...' || bad "G4.3 snippet cap: $("$HS" test "$T/l.hua" 2>&1 | tr '\n' '|')"
# G4.4 C10: a local assigned but never read gets one warning line; check still passes; `_`-names, read locals and params do not warn
printf 'rule f(x Int) Int\n    totl = 5\n    totl = 6\n    _skip = 1\n    y = x + 1\n    x = 2\n    y\nend\n\nrule main(sys)\n    sys.print(Text(f(1)))\nend\n' >"$T/u.hua"
"$HS" check "$T/u.hua" >"$T/u.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(grep -c ': warning: ' "$T/u.txt")" = 1 ] && grep -qx 'u.hua: line 2: warning: `totl` is assigned but never read' "$T/u.txt" || bad "G4.4 unused local (rc $rc): $(tr '\n' '|' <"$T/u.txt")"
"$HS" check "$T/p/app.hua" 2>&1 | grep -q warning && bad "G4.4 a clean file should not warn"
# G4.5 1.3: hua search <word> [folder]: file:line rule per whole-word match, capped at 20, exit 1 when nothing matches
mk
(cd "$T/p" && "$H" search dbl) >"$T/f.txt" 2>&1
[ "$(cat "$T/f.txt")" = "$(printf 'app.hua:5 run\ncalc.hua:2 dbl\ncalc.hua:7 quad')" ] || bad "G4.5 search: $(tr '\n' '|' <"$T/f.txt")"
"$HS" search quad "$T/p" >"$T/f.txt" 2>&1; [ "$(cat "$T/f.txt")" = "$(printf '%s\n%s' "$T/p/calc.hua:6 quad" "$T/p/calc_test.hua:5 check")" ] || bad "G4.5 search folder: $(tr '\n' '|' <"$T/f.txt")"
awk 'BEGIN { for (i = 0; i < 25; i++) printf "rule r%02d() Int\n    1\nend\n", i }' >"$T/p/many.hua"
"$H" search Int "$T/p" >"$T/f.txt" 2>&1; [ "$(wc -l <"$T/f.txt")" -eq 21 ] && [ "$(tail -n 1 "$T/f.txt")" = "(+10 more)" ] || bad "G4.5 search cap: $(tail -n 2 "$T/f.txt" | tr '\n' '|')"
"$H" search nothing_here "$T/p" >"$T/f.txt" 2>&1; rc=$?; [ $rc -eq 1 ] && grep -qx "no matches for \`nothing_here\` in $T/p" "$T/f.txt" || bad "G4.5 no match (rc $rc): $(head -c 200 "$T/f.txt")"
# ---- Group 5 (Dec 2026): hua deps (1.5), multi-rule slice (1.4), hua rename (1.6), check/test --timings (F1)
# G5.1 1.5: deps prints one line per used module, `name (N lines): names used` (sorted, capped at 8), `(std)` for a standard module
mk
[ "$("$H" deps "$T/p/app.hua" 2>&1)" = "calc (8 lines): dbl" ] || bad "G5.1 deps: $("$H" deps "$T/p/app.hua" 2>&1 | tr '\n' '|')"
[ "$("$HS" deps "$T/p/notes.hua" 2>&1)" = "notes.hua uses no modules" ] || bad "G5.1 deps no uses: $("$HS" deps "$T/p/notes.hua" 2>&1)"
printf 'use calc\nuse json\n\nrule f() Text\n    json.emit(calc.quad(calc.dbl(1)))\nend\n' >"$T/p/j.hua"
[ "$("$HS" deps "$T/p/j.hua" 2>&1)" = "$(printf 'calc (8 lines): dbl, quad\njson (std): emit')" ] || bad "G5.1 deps std: $("$HS" deps "$T/p/j.hua" 2>&1 | tr '\n' '|')"
awk 'BEGIN { for (i = 0; i < 10; i++) printf "rule r%02d() Int\n    1\nend\n", i }' >"$T/p/mm.hua"
awk 'BEGIN { printf "use mm\n\nrule all() Int\n    mm.r00()"; for (i = 1; i < 10; i++) printf " + mm.r%02d()", i; printf "\nend\n" }' >"$T/p/k.hua"
[ "$("$H" deps "$T/p/k.hua" 2>&1)" = "mm (30 lines): r00, r01, r02, r03, r04, r05, r06, r07 (+2 more)" ] || bad "G5.1 deps cap: $("$H" deps "$T/p/k.hua" 2>&1)"
"$H" deps >/dev/null 2>&1; [ $? -eq 2 ] || bad "G5.1 deps without a file should be a usage error"
# G5.2 1.4: slice <file> a b (or a,b): each rule once with its >> lines, then the shared types and callees once; no callers, no FM
printf 'RATE = 3\n\ndata Item\n    n Int\nend\n\nrule _h(x Int) Int\n    x * RATE\nend\n\n>> a(Item(1)) == 3\nrule a(it Item) Int\n    _h(it.n)\nend\n\nrule b(it Item) Int\n    _h(it.n) + 1\nend\n\n>> b(Item(1)) == 4\n' >"$T/s2.hua"
"$H" slice "$T/s2.hua" a b >"$T/sl.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/sl.txt")" = "$(printf '%s\n' '=== rule a (lines 11..14) ===' '>> a(Item(1)) == 3' 'rule a(it Item) Int' '    _h(it.n)' 'end' '' '=== rule b (lines 16..18) ===' 'rule b(it Item) Int' '    _h(it.n) + 1' 'end' '>> b(Item(1)) == 4  // line 20' '' '=== types & consts ===' 'data Item  // s2.hua:3' '    n Int' 'end' '' '=== callees ===' 'rule _h(x Int) Int  // s2.hua:7')" ] || bad "G5.2 slice (rc $rc): $(tr '\n' '|' <"$T/sl.txt")"
"$HS" slice "$T/s2.hua" a,b | cmp -s - "$T/sl.txt" || bad "G5.2 slice a,b differs from slice a b"
"$H" slice "$T/s2.hua" a zz >"$T/sl.txt" 2>&1; rc=$?; [ $rc -eq 1 ] && grep -q 'rule `zz` not found' "$T/sl.txt" || bad "G5.2 unknown rule (rc $rc): $(head -c 200 "$T/sl.txt")"
"$H" slice "$T/s2.hua" >/dev/null 2>&1; [ $? -eq 2 ] || bad "G5.2 slice without rules should be a usage error"
# G5.3 1.6: rename <file> old new renames the definition, its >> lines and qualified uses in the project (not a parameter of the same name in
# another file, not comments), keeps file modes, refuses a clash, exit 3 for an unknown name, and the swapped command undoes it
mkdir -p "$T/r"; rm -f "$T/r"/*
printf '>> dbl(2) == 4\nrule dbl(x Int) Int\n    x * 2\nend\n\n// quad uses dbl\nrule quad(x Int) Int\n    dbl(dbl(x))\nend\n' >"$T/r/calc.hua"
printf 'use calc\n\n>> run() == 7\nrule run() Int\n    other(calc.dbl(3))\nend\n\nrule other(dbl Int) Int\n    dbl + 1\nend\n' >"$T/r/app.hua"
chmod 644 "$T/r/calc.hua" "$T/r/app.hua"; cp "$T/r/calc.hua" "$T/calc.orig"; cp "$T/r/app.hua" "$T/app.orig"
"$HS" rename "$T/r/calc.hua" dbl twice >"$T/rn.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/rn.txt")" = "renamed dbl -> twice: 4 lines in 2 files (calc.hua, app.hua)" ] || bad "G5.3 rename (rc $rc): $(tr '\n' '|' <"$T/rn.txt")"
grep -qx '>> twice(2) == 4' "$T/r/calc.hua" && grep -qx 'rule twice(x Int) Int' "$T/r/calc.hua" && grep -qx '    twice(twice(x))' "$T/r/calc.hua" && grep -qx '// quad uses dbl' "$T/r/calc.hua" || bad "G5.3 calc.hua: $(tr '\n' '|' <"$T/r/calc.hua")"
grep -qx '    other(calc.twice(3))' "$T/r/app.hua" && grep -qx '    dbl + 1' "$T/r/app.hua" || bad "G5.3 app.hua: $(tr '\n' '|' <"$T/r/app.hua")"
[ "$(stat -c %a "$T/r/calc.hua" 2>/dev/null || stat -f %Lp "$T/r/calc.hua")" = 644 ] || bad "G5.3 rename changed the file mode"
"$HS" test "$T/r/app.hua" >/dev/null 2>&1 || bad "G5.3 renamed project does not pass its tests"
cp "$T/r/calc.hua" "$T/keep.hua"
"$H" rename "$T/r/calc.hua" twice quad >"$T/rn.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q 'refused, `quad` is already used in calc.hua line 7' "$T/rn.txt" && cmp -s "$T/r/calc.hua" "$T/keep.hua" || bad "G5.3 clash (rc $rc): $(tr '\n' '|' <"$T/rn.txt")"
"$H" rename "$T/r/calc.hua" twic x >"$T/rn.txt" 2>&1; rc=$?
[ $rc -eq 3 ] && grep -qx 'did you mean `twice`?' "$T/rn.txt" || bad "G5.3 unknown name (rc $rc): $(tr '\n' '|' <"$T/rn.txt")"
"$H" rename "$T/r/calc.hua" twice 2x >/dev/null 2>&1; [ $? -eq 1 ] || bad "G5.3 a bad new name should refuse"
"$HS" rename "$T/r/calc.hua" twice dbl >/dev/null 2>&1 && cmp -s "$T/r/calc.hua" "$T/calc.orig" && cmp -s "$T/r/app.hua" "$T/app.orig" || bad "G5.3 the swapped rename did not undo it"
# G5.4 F1: check|test --timings add one last line of phase times in ms; without the flag there is none
mk
"$HS" check --timings "$T/p/app.hua" >"$T/t.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(wc -l <"$T/t.txt")" -eq 2 ] && tail -n 1 "$T/t.txt" | grep -Eqx 'timings: parse [0-9]+ check [0-9]+ codegen [0-9]+ ms' || bad "G5.4 check --timings (rc $rc): $(tr '\n' '|' <"$T/t.txt")"
"$HS" test "$T/p/app.hua" --timings >"$T/t.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -qx '2 examples: 2 passed, 0 failed' "$T/t.txt" && tail -n 1 "$T/t.txt" | grep -Eqx 'timings: parse [0-9]+ check [0-9]+ codegen [0-9]+ cc [0-9]+ run [0-9]+ ms' || bad "G5.4 test --timings (rc $rc): $(tr '\n' '|' <"$T/t.txt")"
"$HS" test "$T/p/app.hua" 2>&1 | grep -q '^timings:' && bad "G5.4 timings printed without --timings"
# ---- Group 6 (Dec 2026): hua status (A10), hua new (E2), patch --delete (B5), fm --for (E1), [unused] private rules in outline (1.11)
# G6.1 A10: status <folder> (default .): a summary line, the file names, then the `test <folder>` result as `tests:`; exit 1 only when a test fails
mk
nb=$(cat "$T/p"/*.hua | wc -c | tr -d ' ')
"$HS" status "$T/p" >"$T/st.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/st.txt")" = "$(printf '%s\n' "status $T/p: 4 files, $nb bytes, 5 rules, 3 examples, entry: none" 'files: app.hua, calc.hua, calc_test.hua, notes.hua' 'tests: 3 files pass (1 without examples)')" ] || bad "G6.1 status (rc $rc): $(tr '\n' '|' <"$T/st.txt")"
(cd "$T/p" && "$HS" status) 2>&1 | head -n 1 | grep -q '^status \.: 4 files, ' || bad "G6.1 status with no folder"
printf '>> (1) == 3\nrule inc(x Int) Int\n    x + 1\nend\n' >"$T/p/inc.hua"
printf 'rule main(sys)\n    sys.print("hi")\nend\n' >"$T/p/main.hua"
"$HS" status "$T/p" >"$T/st.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && head -n 1 "$T/st.txt" | grep -q ', entry: main.hua$' && grep -qx 'FAIL inc.hua: inc line 1: got 2, expected 3' "$T/st.txt" && [ "$(tail -n 1 "$T/st.txt")" = "tests: 4 files, 1 FAIL (inc.hua) (2 without examples)" ] || bad "G6.1 status fail (rc $rc): $(tr '\n' '|' <"$T/st.txt")"
printf 'rule broken(\n' >"$T/p/zz.hua"
"$H" status "$T/p" 2>&1 | grep -q '^does not parse: zz.hua (line ' || bad "G6.1 status parse error: $("$H" status "$T/p" 2>&1 | tr '\n' '|')"
"$H" status "$T/nofolder" >/dev/null 2>&1; [ $? -eq 1 ] || bad "G6.1 status on a missing folder should fail"
# G6.2 E2: new <name> [folder] writes <name>.hua (a plain rule and a `fails` rule, with >> examples) and <name>_test.hua; both pass; never overwrites
"$HS" new shop "$T/n" >"$T/nw.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/nw.txt")" = "created $T/n/shop.hua, $T/n/shop_test.hua; next: hua test $T/n" ] || bad "G6.2 new (rc $rc): $(tr '\n' '|' <"$T/nw.txt")"
[ "$("$HS" test "$T/n" 2>&1)" = "test $T/n: 2 files pass" ] || bad "G6.2 skeleton tests: $("$HS" test "$T/n" 2>&1 | tr '\n' '|')"
grep -q 'fails Text' "$T/n/shop.hua" && grep -qx 'use shop' "$T/n/shop_test.hua" || bad "G6.2 skeleton shape: $(tr '\n' '|' <"$T/n/shop.hua")"
cp "$T/n/shop.hua" "$T/keep.hua"; echo "// mine" >>"$T/n/shop.hua"; cp "$T/n/shop.hua" "$T/keep.hua"
"$H" new shop "$T/n" >"$T/nw.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -q "refused, $T/n/shop.hua already exists" "$T/nw.txt" && cmp -s "$T/n/shop.hua" "$T/keep.hua" || bad "G6.2 new over a file (rc $rc): $(tr '\n' '|' <"$T/nw.txt")"
(cd "$T/n" && "$HS" new cart >/dev/null 2>&1) && [ -f "$T/n/cart.hua" ] && [ -f "$T/n/cart_test.hua" ] || bad "G6.2 new in the current folder"
"$H" new json "$T/n" >"$T/nw.txt" 2>&1; rc=$?; [ $rc -eq 1 ] && grep -q '`json` is a standard module' "$T/nw.txt" || bad "G6.2 std name (rc $rc): $(head -c 200 "$T/nw.txt")"
"$H" new 2x "$T/n" >/dev/null 2>&1; [ $? -eq 1 ] || bad "G6.2 a bad name should refuse"
"$H" new >/dev/null 2>&1; [ $? -eq 2 ] || bad "G6.2 new without a name should be a usage error"
# G6.3 B5: patch <file> --delete <rule> removes the rule with its comment and >> lines; refused while any rule or example of the project uses it
mk
cp "$T/p/calc.hua" "$T/keep.hua"
"$HS" patch "$T/p/calc.hua" --delete dbl >"$T/dl.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && [ "$(cat "$T/dl.txt")" = 'hua patch --delete: refused, `dbl` is still used by quad, app.run' ] && cmp -s "$T/p/calc.hua" "$T/keep.hua" || bad "G6.3 refuse (rc $rc): $(tr '\n' '|' <"$T/dl.txt")"
printf '>> keep(1) == 2\nrule keep(x Int) Int\n    x + 1\nend\n\n// old helper\n>> old(1) == 1\nrule old(x Int) Int\n    if x > 9\n        return old(x - 1)\n    end\n    x\nend\n\n>> old(2) == 2\n\nrule last() Int\n    1\nend\n' >"$T/d.hua"; chmod 644 "$T/d.hua"
"$HS" patch "$T/d.hua" --delete old >"$T/dl.txt" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(cat "$T/dl.txt")" = "OK: deleted old from d.hua (11 lines)" ] || bad "G6.3 delete (rc $rc): $(tr '\n' '|' <"$T/dl.txt")"
[ "$(cat "$T/d.hua")" = "$(printf '>> keep(1) == 2\nrule keep(x Int) Int\n    x + 1\nend\n\nrule last() Int\n    1\nend')" ] || bad "G6.3 file after delete: $(tr '\n' '|' <"$T/d.hua")"
[ "$(stat -c %a "$T/d.hua" 2>/dev/null || stat -f %Lp "$T/d.hua")" = 644 ] || bad "G6.3 delete changed the file mode"
printf '>> keep(old(1)) == 2\nrule keep(x Int) Int\n    x + 1\nend\n\nrule old(x Int) Int\n    x\nend\n' >"$T/d2.hua"
"$HS" patch "$T/d2.hua" --delete old >"$T/dl.txt" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -qx 'hua patch --delete: refused, `old` is still used by d2.hua line 1' "$T/dl.txt" || bad "G6.3 used by an example (rc $rc): $(tr '\n' '|' <"$T/dl.txt")"
"$H" new shop "$T/d3" >/dev/null 2>&1; "$H" patch "$T/d3/shop.hua" --delete double 2>&1 | grep -qx 'hua patch --delete: refused, `double` is still used by shop_test.check' || bad "G6.3 used by a test-file rule: $("$H" patch "$T/d3/shop.hua" --delete double 2>&1)"
"$H" patch "$T/d2.hua" --delete olf >"$T/dl.txt" 2>&1; rc=$?; [ $rc -eq 3 ] && grep -qx 'did you mean `old`?' "$T/dl.txt" || bad "G6.3 unknown rule (rc $rc): $(tr '\n' '|' <"$T/dl.txt")"
# G6.4 E1: fm --for "<task words>" adds the manual topics the words name (with or without a file); words that name nothing are ignored
"$H" fm --for "sort the rows, then parse json" >"$T/f1.txt" 2>&1; "$H" fm --topic sorting,json >"$T/f2.txt" 2>&1
cmp -s "$T/f1.txt" "$T/f2.txt" || bad "G6.4 fm --for differs from --topic sorting,json: $(head -c 200 "$T/f1.txt")"
printf 'use calc\n\n>> check() == 4\nrule check() Int\n    calc.quad(1)\nend\n' >"$T/visible.hua"
"$H" fm "$T/visible.hua" --brief >"$T/f1.txt" 2>&1; "$H" fm "$T/visible.hua" --brief --for "read a csv file" >"$T/f2.txt" 2>&1
! grep -q '`csv`' "$T/f1.txt" && grep -q '`csv`' "$T/f2.txt" && grep -q '`fs`' "$T/f2.txt" || bad "G6.4 fm <file> --for csv: $(grep -c . "$T/f2.txt") lines"
# (cold review 2, A4: nothing matched is exit 3 and says so; the short manual still comes first)
"$H" fm --for "nothing useful here" >"$T/f1.txt" 2>"$T/f2.txt"; rc=$?; [ $rc -eq 3 ] && [ "$(cat "$T/f1.txt")" = "$("$H" fm --brief)" ] && grep -q 'no topic matched' "$T/f2.txt" || bad "G6.4 no topic matched (rc $rc): $(tail -n 1 "$T/f2.txt")"
# G6.5 1.11: outline marks a private rule that nothing in its file uses (calls, rule values, f-string holes) with [unused]; public rules are not marked
printf 'rule _dead() Int\n    1\nend\n\nrule _live() Int\n    2\nend\n\nrule _inhole() Int\n    3\nend\n\nrule pub() Text\n    f"{_inhole()} {_live() + 1}"\nend\n\nrule other() Int\n    9\nend\n' >"$T/o.hua"
[ "$("$H" outline "$T/o.hua" 2>&1)" = "$(printf 'rule _dead() Int  // line 1 [unused]\nrule _live() Int  // line 5\nrule _inhole() Int  // line 9\nrule pub() Text  // line 13\nrule other() Int  // line 17')" ] || bad "G6.5 outline unused: $("$H" outline "$T/o.hua" 2>&1 | tr '\n' '|')"
[ $fail -eq 0 ] && echo "agent_cmds: ok"
exit $fail
