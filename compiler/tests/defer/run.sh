#!/bin/sh
# L1 (Dec 2026): `defer` and the leak warning. The `>>` examples are in MANIFEST.txt; this checks what the manifest cannot: the exact warnings
# (warn.golden, kinds_leak.hua), silence under --strict, handles left open by faulting examples and fuzz cases, that a fault and sys.exit run
# no deferred call, and the tools on `defer`.
# Run alone: sh compiler/tests/defer/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/defer; T=$(mktemp -d "${TMPDIR:-/tmp}/defer.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL defer: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }

# the warnings, word for word
sh "$HS" check --strict $D/warn.hua >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 1 ] || bad "warn.hua --strict: exit $rc, want 1"
grep ': warning: ' "$T/o" >"$T/w"; n=$((n+1)); cmp -s "$T/w" $D/warn.golden || bad "warn.hua differs from warn.golden: $(diff "$T/w" $D/warn.golden | head -4 | tr '\n' '|')"
sh "$HS" check --strict $D/kinds_leak.hua >"$T/o" 2>&1
n=$((n+1)); [ "$(grep -c 'is still open when' "$T/o")" = 8 ] || bad "kinds_leak.hua: want 8 leak warnings, got $(grep -c 'is still open when' "$T/o")"
sh "$HS" check --strict $D/fail_warn.hua >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 1 ] || bad "fail_warn.hua --strict: exit $rc, want 1"
grep ': warning: ' "$T/o" >"$T/w"; n=$((n+1)); cmp -s "$T/w" $D/fail_warn.golden || bad "fail_warn.hua differs from fail_warn.golden: $(diff "$T/w" $D/fail_warn.golden | head -4 | tr '\n' '|')"
for f in quiet kinds edges fail_ok; do
  sh "$HS" check --strict $D/$f.hua >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] && ! grep -q warning "$T/o" || bad "$f.hua --strict (exit $rc): $(tr '\n' '|' <"$T/o" | head -c 400)"
done

# 200 examples that open one handle and fault, then one that opens many: the test harness closed what each fault left open
harness() {  # harness <name> <param> <open> <make> <last example's rule body> <want>
  { printf 'rule bad(h %s, i Int) Int\n    id = %s\n    xs = [1]\n    xs[i] + id\nend\n\n' "$2" "$3"
    i=0; while [ $i -lt 200 ]; do printf '>> bad(%s, 5) == 0\n' "$4"; i=$((i+1)); done
    printf 'rule many(h %s) Int\n%s\nend\n\n>> many(%s) == %s\nrule done() Bool\n    true\nend\n' "$2" "$5" "$4" "$6"; } >"$T/$1.hua"
  sh "$HS" test "$T/$1.hua" >"$T/o" 2>&1
  has "$T/o" "201 examples: 1 passed, 200 failed" "faulting examples ($1)"
}
loop() { printf '    good = 0\n    each i from 0..%s\n        id = %s\n        if id > 0\n            good += 1\n        end\n    end\n    good' "$1" "$2"; }
# the place of an id in its table: it goes on from where the faulting examples left it when they leave handles open
top() { printf '    top = 0\n    each i from 0..%s\n        id = %s\n        top = id %% 1048576\n    end\n    top' "$1" "$2"; }
harness reader fs.Files 'h.open("f").or(0)' 'fs.fake({"f": "x"})' '    top = 0
    each i from 0..30
        id = h.open("f").or(0)
        top = id % 1048576
    end
    top' 30
harness writer fs.Files 'h.open_write("f").or(0)' 'fs.fake({})' '    top = 0
    each i from 0..30
        id = h.open_write("f").or(0)
        top = id % 1048576
    end
    top' 30
harness socket net.Net 'h.listen("127.0.0.1:0").or(0)' 'net.fake()' "$(top 30 'h.listen("127.0.0.1:0").or(0)')" 30
harness program proc.Runner 'h.start("x", [], "")' 'proc.fake({"x": "y"})' "$(top 30 'h.start("x", [], "")')" 30
harness job jobs.Runner 'h.copy("a", "b")' 'jobs.fake({"a": ["x"]})' "$(top 30 'h.copy("a", "b")')" 30
harness window ui.Ui 'h.win_open("w", 10, 10)' 'ui.fake([0, 0, 800, 600])' "$(loop 8 'h.win_open("w", 10, 10)')" 8
harness stream http.Client 'h.stream("GET", "http://x/a", "", {})' 'http.fake({"http://x/a": "b"})' "$(top 30 'h.stream("GET", "http://x/a", "", {})')" 30

# the same for fuzz cases: 20 faulting cases, fewer than 17 places in use at a time, so a leak shows up as the endless loop (R815)
{ for k in a b; do printf 'rule many_%s(i Int) Int\n    r = proc.fake({"x": "y"})\n    id = r.start("x", [], "")\n    if id %% 1048576 > 16\n        while true\n            _ = i + 1\n        end\n    end\n    xs = [1]\n    xs[i] + 0 * id\nend\n\n>> many_%s(0) == 1\n' $k $k; done; printf 'rule done() Bool\n    true\nend\n'; } >"$T/fuzz.hua"
sh "$HS" test --fuzz "$T/fuzz.hua" >"$T/o" 2>&1
has "$T/o" "fault[R803]" "faulting fuzz cases"; hasnt "$T/o" "R815" "faulting fuzz cases"

# a fault and sys.exit run no deferred call
printf 'rule boom(xs [Int], i Int) Int\n    xs[i]\nend\n\nrule main(sys)\n    defer sys.print("deferred")\n    sys.print("start")\n    if sys.args.len > 0\n        sys.exit(3)\n    end\n    sys.print(boom([1], 4))\nend\n' >"$T/stop.hua"
sh "$HS" run "$T/stop.hua" >"$T/o" 2>&1; rc=$?
has "$T/o" "R803" "a fault"; hasnt "$T/o" "deferred" "a fault"; n=$((n+1)); [ $rc -ne 0 ] || bad "a fault: exit 0"
sh "$HS" run "$T/stop.hua" x >"$T/o" 2>&1; rc=$?
has "$T/o" "start" "sys.exit"; hasnt "$T/o" "deferred" "sys.exit"; n=$((n+1)); [ $rc -eq 3 ] || bad "sys.exit(3): exit $rc"

# the tools
mkdir "$T/p"; cp $D/names.hua $D/exits.hua $D/fail_ok.hua $D/fail_lib.hua "$T/p/"; : >"$T/p/hua.toml"
sh "$HS" impact "$T/p/names.hua" defer >"$T/o" 2>&1; has "$T/o" "IMPACT defer: 4 sites" "impact"; hasnt "$T/o" "names.hua:29" "impact counts the word defer"
sh "$HS" impact "$T/p/exits.hua" boom >"$T/o" 2>&1; has "$T/o" "call in rule failing" "impact in a deferred call"
sh "$HS" slice "$T/p/exits.hua" last_first >"$T/o" 2>&1; has "$T/o" 'defer say(files, "c")' "slice"; has "$T/o" "rule say(files fs.Files, word Text)" "slice lists the deferred callee"
sh "$HS" outline "$T/p/exits.hua" >"$T/o" 2>&1; has "$T/o" "rule last_first(files fs.Files)" "outline"
sh "$HS" rename "$T/p/names.hua" defer later >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 0 ] || bad "rename defer: $(tr '\n' '|' <"$T/o" | head -c 300)"
has "$T/p/names.hua" '    defer _ = files.remove("a")' "rename keeps the word"; has "$T/p/names.hua" "    later(6)" "rename changes the rule"
sh "$HS" rename "$T/p/exits.hua" say tell >"$T/o" 2>&1; has "$T/p/exits.hua" '    defer tell(files, "c")' "rename inside a deferred call"
sh "$HS" impact "$T/p/fail_ok.hua" risky >"$T/o" 2>&1; has "$T/o" "call in rule order" "impact in defer _ ="
sh "$HS" slice "$T/p/fail_ok.hua" leaves >"$T/o" 2>&1; has "$T/o" 'defer _ = risky(files, "bye")' "slice of defer _ ="; has "$T/o" "rule risky(files fs.Files, word Text) Int fails Text" "slice lists the callee of defer _ ="
sh "$HS" outline "$T/p/fail_ok.hua" >"$T/o" 2>&1; has "$T/o" "rule leaves(files fs.Files, n Int) Int fails Text" "outline with defer _ ="
sh "$HS" rename "$T/p/fail_ok.hua" risky shaky >"$T/o" 2>&1; has "$T/p/fail_ok.hua" '    defer _ = shaky(files, "bye")' "rename inside defer _ ="; has "$T/p/fail_ok.hua" 'v = fail_lib.risky(n)?' "rename leaves the other module's rule"
sh "$HS" test "$T/p/fail_ok.hua" >"$T/o" 2>&1; has "$T/o" "7 examples: 7 passed" "fail_ok.hua after rename"
printf 'rule leaves(files fs.Files, n Int) Int fails Text\n    defer _ = shaky(files, "bye")\n    v = fail_lib.risky(n)?\n    Pass(v + v)\nend\n' >"$T/new2.txt"
sh "$HS" patch "$T/p/fail_ok.hua" leaves --body-file "$T/new2.txt" --no-fuzz >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 0 ] && grep -Fq 'Pass(v + v)' "$T/p/fail_ok.hua" || bad "patch a rule with defer _ =: $(tr '\n' '|' <"$T/o" | head -c 400)"
sh "$HS" test "$T/p/exits.hua" >"$T/o" 2>&1; has "$T/o" "14 examples: 14 passed" "exits.hua after rename"
printf 'rule last_first(files fs.Files)\n    defer tell(files, "a")\n    defer tell(files, "b")\n    defer tell(files, "c")\n    tell(files, "end")\nend\n' >"$T/new.txt"
sh "$HS" patch "$T/p/exits.hua" last_first --body-file "$T/new.txt" --no-fuzz >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 0 ] || bad "patch a rule with defer: $(tr '\n' '|' <"$T/o" | head -c 400)"
printf 'rule  f(files fs.Files)\n  if true\n      defer files.close(1)\n  end\nend\n' >"$T/p/f.hua"
sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; has "$T/p/f.hua" "        defer files.close(1)" "fmt"
printf 'rule  g(files fs.Files)\n  if true\n      defer _ = files.remove("a")\n      files.close(1)\n  end\nend\n' >"$T/p/g.hua"
sh "$HS" fmt "$T/p/g.hua" >"$T/o" 2>&1; has "$T/p/g.hua" '        defer _ = files.remove("a")' "fmt of defer _ ="
sh "$HS" fm --topic defer >"$T/o" 2>&1; has "$T/o" "last-first" "fm --topic defer"

[ $fail -eq 0 ] && echo "PASS defer ($n checks)"
exit $fail
