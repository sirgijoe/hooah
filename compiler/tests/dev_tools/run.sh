#!/bin/sh
# Finish plan 4c tools: hua fmt (expected output, idempotence and unchanged meaning over the repo's .hua files), hua outline, hua fm,
# tools/fm_audit and tools/ship_plugins. Run by tools/gate; prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; T=$(mktemp -d "${TMPDIR:-/tmp}/devtools.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL dev_tools: $1"; fail=1; }
D=compiler/tests/fmt
# 1 expected output, and the messy file means the same as its formatted form
"$H" fmt $D/messy.hua --stdout >"$T/m.out" 2>&1 || bad "fmt messy.hua failed: $(cat "$T/m.out")"
cmp -s "$T/m.out" $D/messy.expected || bad "fmt messy.hua differs from messy.expected"
cp $D/messy.hua "$T/m.hua"; "$H" fmt "$T/m.hua" >/dev/null 2>&1 || bad "fmt in place failed"
cmp -s "$T/m.hua" "$T/m.out" 2>/dev/null; [ "$(cat "$T/m.hua")" = "$(cat $D/messy.expected)" ] || bad "in-place fmt differs from expected"
"$H" fmt "$T/m.hua" --check >/dev/null 2>&1 || bad "--check fails on a formatted file"
"$H" fmt $D/messy.hua --check >/dev/null 2>&1 && bad "--check passes on an unformatted file"
"$ROOT/hua.sh" run $D/messy.hua 2>&1 | grep -v '^compiled' >"$T/a.txt"; "$ROOT/hua.sh" run "$T/m.hua" 2>&1 | grep -v '^compiled' >"$T/b.txt"
cmp -s "$T/a.txt" "$T/b.txt" && grep -q 'info' "$T/a.txt" || bad "formatted messy.hua runs differently"
# 1b an arm whose body is a `when` that opens on the arm's own line keeps its arms one level deeper (the formatter used to dedent them and add a stray `end`)
"$H" fmt $D/nested_when.hua --check >/dev/null 2>&1 || bad "fmt moves the arms of a nested `when` on an arm line"
# 2 CRLF files stay CRLF; a file that does not lex is refused and left alone
printf 'rule main(sys)\r\n  sys.print("x")  \r\n\r\n\r\n\r\nend\r\n' >"$T/c.hua"; "$H" fmt "$T/c.hua" >/dev/null 2>&1
[ "$(od -c "$T/c.hua" | grep -c '\\r')" -ge 1 ] && [ "$(wc -l <"$T/c.hua")" -eq 4 ] || bad "CRLF file not kept as CRLF"
printf 'rule main(sys)\n   # no\nend\n' >"$T/bad.hua"; cp "$T/bad.hua" "$T/bad0.hua"; "$H" fmt "$T/bad.hua" >/dev/null 2>"$T/e.txt" && bad "fmt accepted a file that does not lex"
cmp -s "$T/bad.hua" "$T/bad0.hua" || bad "fmt changed a file it refused"; grep -q 'cannot format' "$T/e.txt" || bad "no refusal message"
# 3 idempotence and meaning over the repo's own .hua files (the token check runs inside fmt; here: stable, and equal C when no line moved)
n=0; i=0
for f in $(find compiler/src plugins tools compiler/tests -name '*.hua' | sort); do
  n=$((n + 1)); "$H" fmt "$f" --stdout >"$T/o1.txt" 2>"$T/e.txt"; rc=$?
  [ $rc -ge 126 ] && { bad "fmt crashed on $f"; continue; }
  [ $rc -ne 0 ] && { grep -Eq 'cannot format|cannot read' "$T/e.txt" || bad "fmt failed on $f without a message"; continue; }
  { cat "$T/o1.txt"; echo; } >"$T/o1.hua"; "$H" fmt "$T/o1.hua" --stdout >"$T/o2.txt" 2>&1
  cmp -s "$T/o1.txt" "$T/o2.txt" || bad "fmt is not idempotent on $f"
  i=$((i + 1))
  case "$f" in compiler/tests/*) [ $((i % 6)) -eq 0 ] || continue ;; *) continue ;; esac
  [ "$(wc -l <"$f")" -eq "$(wc -l <"$T/o1.hua")" ] || continue
  d=$(dirname "$f"); cp "$T/o1.hua" "$d/.fmt_probe_$$.hua"
  HUA_PLUGIN_ROOT="$d/shipped" "$H" build "$f" "$T/c1.c" >/dev/null 2>&1; r1=$?
  HUA_PLUGIN_ROOT="$d/shipped" "$H" build "$d/.fmt_probe_$$.hua" "$T/c2.c" >/dev/null 2>&1; r2=$?
  rm -f "$d/.fmt_probe_$$.hua"
  [ $r1 -eq $r2 ] || bad "formatting changed whether $f builds"
  # formatting may collapse a run of blank lines, which moves the rule line numbers named in the C (`entry.main (line 40)`): compare without them
  LINES_OUT='s/(line [0-9][0-9]*)/(line N)/g; s/hua_at([0-9][0-9]*)/hua_at(N)/g'
  sed "$LINES_OUT" "$T/c1.c" >"$T/c1n.c" 2>/dev/null; sed "$LINES_OUT" "$T/c2.c" >"$T/c2n.c" 2>/dev/null
  [ $r1 -ne 0 ] || cmp -s "$T/c1n.c" "$T/c2n.c" || bad "formatting changed the C code of $f"
done
[ $n -gt 500 ] || bad "found only $n files to format"
# 4 outline and fm
"$H" outline $D/messy.hua >"$T/ol.txt" 2>&1; grep -q '^rule total(xs \[Item\]) Int' "$T/ol.txt" && grep -q '^choice Status: Info | Blocked(why Text)' "$T/ol.txt" && grep -q '^data Item(name Text, qty Int)' "$T/ol.txt" || bad "outline output wrong: $(cat "$T/ol.txt")"
printf 'rule main(sys)\n    sys.print("hi")\nend\n' >"$T/min.hua"; "$H" fm "$T/min.hua" >"$T/fm.txt" 2>&1
grep -q '^## FM Core' "$T/fm.txt" && ! grep -q '^## FM Capabilities' "$T/fm.txt" || bad "fm of a tiny program should be Core only"
"$H" fm $D/messy.hua >"$T/fm2.txt" 2>&1; grep -q '^## FM Data & Choice' "$T/fm2.txt" && grep -q '^## FM Containers' "$T/fm2.txt" || bad "fm of messy.hua lacks its volumes"
printf 'use url\nrule main(sys)\n    sys.print(url.encode("a b"))\nend\n' >"$T/u.hua"; HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm "$T/u.hua" 2>&1 | grep -q '^# FM-url' || bad "fm does not print the FM file of a used plugin"
# 5 fm_audit passes on the repo and fails on a bad example
sh tools/fm_audit >"$T/fa.txt" 2>&1 || bad "fm_audit failed: $(tail -n 3 "$T/fa.txt")"
printf '```\nrule main(sys)\n    sys.print(1 +)\nend\n```\n' >"$T/bad.md"; FM_AUDIT_FILES="$T/bad.md" sh tools/fm_audit >/dev/null 2>&1 && bad "fm_audit accepted a broken example"
# 6 ship_plugins reproduces plugins/CHECKED.json in a copy
mkdir "$T/copy" && cp -r bin plugins hua.sh tools compiler "$T/copy/" 2>/dev/null && sh "$T/copy/tools/ship_plugins.sh" "$T/copy" >"$T/sp.txt" 2>&1
cmp -s "$T/copy/plugins/CHECKED.json" plugins/CHECKED.json || bad "ship_plugins did not reproduce CHECKED.json: $(tail -n 2 "$T/sp.txt")"
# 7 editor files: the VS Code copy of the grammar equals the TextMate one; every JSON file parses (when python3 is there)
cmp -s editors/hooah.tmLanguage.json editors/vscode-hooah/syntaxes/hooah.tmLanguage.json || bad "the two grammar copies differ"
if command -v python3 >/dev/null 2>&1; then for j in editors/hooah.tmLanguage.json editors/vscode-hooah/package.json editors/vscode-hooah/language-configuration.json; do python3 -m json.tool "$j" >/dev/null 2>&1 || bad "$j is not valid JSON"; done; fi
grep -q '"scopeName": "source.hooah"' editors/hooah.tmLanguage.json && grep -q './syntaxes/hooah.tmLanguage.json' editors/vscode-hooah/package.json || bad "editor files do not point at each other"
# 8 (B12) outline lists signatures; it does not check the program, so nothing in its output or its descriptions calls it "compiler-verified"
printf 'rule f(x Int) Int\n    x + "a"\nend\n' >"$T/broken.hua"; "$H" outline "$T/broken.hua" --project >"$T/ob.txt" 2>&1; rc=$?
{ [ $rc -eq 0 ] && grep -q '^rule f(x Int) Int' "$T/ob.txt" && ! grep -qi 'verified' "$T/ob.txt"; } || bad "outline of a file that fails check: exit $rc, $(head -n 2 "$T/ob.txt" | tr '\n' '|')"
grep -qi 'compiler-verified' docs/AGENT-WORKFLOW.md compiler/src/mcp.hua && bad "docs/AGENT-WORKFLOW.md or compiler/src/mcp.hua still calls outline compiler-verified"
# 9 (agent bake-off, Dec 2026) `outline --project` takes a folder (its main.hua, or its only .hua file); more than one .hua and no main.hua is a clear error
mkdir -p "$T/proj1" "$T/proj2"; printf 'rule double(x Int) Int\n    x * 2\nend\n\nrule main(sys)\n    sys.print(double(2))\nend\n' >"$T/proj1/main.hua"
cp "$T/proj1/main.hua" "$T/proj2/a.hua"; cp "$T/proj1/main.hua" "$T/proj2/b.hua"
"$H" outline "$T/proj1" --project >"$T/of.txt" 2>&1 || bad "outline --project of a folder with main.hua failed: $(head -n 2 "$T/of.txt" | tr '\n' '|')"
grep -q '^rule double(x Int) Int' "$T/of.txt" || bad "outline --project of a folder lacks the rule signature"
"$H" outline "$T/proj2" --project >"$T/of2.txt" 2>&1 && bad "outline --project accepted a folder with two .hua files and no main.hua"
grep -Fq 'several entry files (a.hua, b.hua); name one' "$T/of2.txt" || bad "outline --project folder error does not list the entry files: $(head -n 1 "$T/of2.txt")"
mkdir -p "$T/proj3"; printf 'rule helper(x Int) Int\n    x + 1\nend\n' >"$T/proj3/util.hua"; cp "$T/proj1/main.hua" "$T/proj3/app.hua"
"$H" outline "$T/proj3" --project >"$T/of3.txt" 2>&1 || bad "outline --project of a folder with one rule main( file and no main.hua failed: $(head -n 2 "$T/of3.txt" | tr '\n' '|')"
grep -q '^rule double(x Int) Int' "$T/of3.txt" || bad "outline --project folder did not use the file with rule main("
# 10 a program with no examples says so; a rule patched with no examples does not print a bare "0 examples" line
printf 'rule double(x Int) Int\n    x * 2\nend\n\nrule main(sys)\n    sys.print(double(2))\nend\n' >"$T/noex.hua"
"$ROOT/hua.sh" test "$T/noex.hua" >"$T/ne.txt" 2>&1; grep -q 'checked nothing here' "$T/ne.txt" || bad "hua test with no examples does not say nothing was checked"
# 11 `check` prints only the OK line (no "compiled ..." chatter)
printf 'rule main(sys)\n    sys.print("hi")\nend\n' >"$T/ck.hua"
[ "$("$ROOT/hua.sh" check "$T/ck.hua" 2>&1)" = "OK: $T/ck.hua checked cleanly" ] || bad "check prints more than its OK line"
# 12 a patch that changes behavior says so plainly (not "N of N ... changed", which read like a failure)
printf '>> (1) == 2\nrule inc(x Int) Int\n    x + 1\nend\n' >"$T/inc.hua"
printf 'rule inc(x Int) Int\n    x + 2\nend\n' | "$ROOT/hua.sh" patch "$T/inc.hua" inc --stdin --no-test >/dev/null 2>&1
printf '>> (1) == 3\nrule inc(x Int) Int\n    x + 1\nend\n' | "$ROOT/hua.sh" patch "$T/inc.hua" inc --stdin >"$T/pd.txt" 2>&1
grep -q '^diff inc: [0-9]* of [0-9]* sampled inputs now give a different result' "$T/pd.txt" || bad "patch diff line wording: $(grep '^diff' "$T/pd.txt")"
# 13 context <file> <CONST> [--key k]: one map entry; unknown key lists keys; a long const line is cut at 300 chars
printf 'FEES = {"north": [1, 2, 3], "south": [4, 5, 6]}\nBIG = {\n    "a:b": {"x": 2}, // c\n    "b": {"z": 1}\n}\n\nrule fee(k Text) Int\n    FEES.get(k).or([0])[0]\nend\n' >"$T/cf.hua"
[ "$("$H" context "$T/cf.hua" FEES --key south 2>&1)" = 'FEES["south"] = [4, 5, 6]  // cf.hua:1' ] || bad "context --key south: $("$H" context "$T/cf.hua" FEES --key south 2>&1 | head -c 200)"
[ "$("$H" context "$T/cf.hua" BIG --key b 2>&1)" = 'BIG["b"] = {"z": 1}  // cf.hua:2' ] || bad "context --key on a multi-line map: $("$H" context "$T/cf.hua" BIG --key b 2>&1 | head -c 200)"
"$H" context "$T/cf.hua" FEES --key west >"$T/ck1" 2>&1; rc=$?; [ $rc -eq 1 ] && grep -Fq '"north", "south"' "$T/ck1" || bad "context unknown key (rc $rc): $(head -c 200 "$T/ck1")"
"$H" context "$T/cf.hua" FEES >"$T/ck2" 2>&1 && grep -Fq 'FEES = {"north"' "$T/ck2" || bad "context of a const: $(head -c 200 "$T/ck2")"
mkdir -p "$T/cl"; awk 'BEGIN { printf "LONG = {"; for (i = 0; i < 200; i++) printf "%s\"k%d\": %d", (i ? ", " : ""), i, i; print "}"; print ""; print "rule f() Int"; print "    LONG.get(\"k1\").or(0)"; print "end" }' >"$T/cl/cl.hua"
"$H" context "$T/cl/cl.hua" f --no-core >"$T/ck3" 2>&1; grep -q '^const LONG = .*\.\.\. (+[0-9]* chars; use --key <k> for one entry)' "$T/ck3" && [ "$(wc -c <"$T/ck3")" -lt 700 ] || bad "context does not cut a long const line: $(wc -c <"$T/ck3") bytes"
[ "$("$H" context "$T/cl/cl.hua" LONG --key k199 2>&1)" = 'LONG["k199"] = 199  // cl.hua:1' ] || bad "context --key k199"
# 14 outline --project on a folder with no entry file lists the .hua files
mkdir -p "$T/nomain"; printf 'rule one() Int\n    1\nend\n' >"$T/nomain/x.hua"; cp "$T/nomain/x.hua" "$T/nomain/y.hua"
# 14 (group 2) outline --project on a folder with no entry file outlines every .hua file, `=== name ===` before each, sorted; capped near 60,000 chars
"$H" outline "$T/nomain" --project >"$T/om" 2>&1 || bad "outline --project with no main failed: $(head -c 200 "$T/om")"
[ "$(grep -c '^rule one() Int' "$T/om")" -eq 2 ] && [ "$(grep -n '^=== ' "$T/om" | tr '\n' '|')" = "1:=== x.hua ===|4:=== y.hua ===|" ] || bad "outline --project with no main: $(head -c 200 "$T/om" | tr '\n' '|')"
mkdir -p "$T/big"; awk 'BEGIN { for (f = 10; f < 40; f++) { fn = sprintf("'"$T"'/big/rules_%d.hua", f); for (i = 0; i < 60; i++) printf "rule a_rule_with_a_rather_long_name_%d_%d(x Int) Int\n    x\nend\n\n", f, i > fn; close(fn) } }'
"$H" outline "$T/big" --project >"$T/ob2" 2>&1 || bad "outline --project of a big folder failed"
[ "$(wc -c <"$T/ob2")" -lt 62000 ] && grep -Eq '^\(\+[0-9]+ files not shown\)$' "$T/ob2" || bad "outline --project of a big folder is not capped: $(wc -c <"$T/ob2") bytes, $(tail -n 1 "$T/ob2")"
# 15 (group 2) a failing example names its file; `m.get(k, 0)` is one error; past 5 errors the summary says how many were shown
printf '>> (1) == 3\nrule inc(x Int) Int\n    x + 1\nend\n' >"$T/lab.hua"; "$ROOT/hua.sh" test "$T/lab.hua" >"$T/lab.txt" 2>&1
grep -q '^FAIL lab.hua: ' "$T/lab.txt" || bad "a failing example does not name its file: $(grep FAIL "$T/lab.txt" | head -n 1)"
"$ROOT/hua.sh" check compiler/tests/py_hints/map_get_default.hua >"$T/mg.txt" 2>&1; [ "$(tail -n 1 "$T/mg.txt")" = "1 error(s)" ] || bad "m.get(k, 0) is not one error: $(tr '\n' '|' <"$T/mg.txt" | head -c 300)"
"$ROOT/hua.sh" check compiler/tests/py_hints/errors_capped.hua >"$T/ec.txt" 2>&1; [ "$(grep -c 'unknown name' "$T/ec.txt")" -eq 5 ] && grep -q '^7 error(s), 5 shown$' "$T/ec.txt" || bad "errors not capped at 5: $(tr '\n' '|' <"$T/ec.txt" | head -c 300)"
# 16 `hua lsp` answers initialize and reports a type error for an opened file
lsp_send() { printf 'Content-Length: %d\r\n\r\n%s' "${#1}" "$1"; }
{ lsp_send '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{}}'
  lsp_send '{"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///x.hua","text":"rule main(sys)\n    sys.print(1 + true)\nend\n"}}}'
  lsp_send '{"jsonrpc":"2.0","id":2,"method":"shutdown"}'; lsp_send '{"jsonrpc":"2.0","method":"exit"}'; } | "$H" lsp >"$T/lsp.out" 2>&1
grep -aq '"capabilities"' "$T/lsp.out" || bad "lsp initialize: $(head -c 300 "$T/lsp.out")"
grep -aq 'publishDiagnostics' "$T/lsp.out" && grep -aq 'needs Int or Float' "$T/lsp.out" || bad "lsp diagnostics: $(head -c 600 "$T/lsp.out")"
[ $fail -eq 0 ] && echo "dev_tools: ok ($n files formatted)"
exit $fail
