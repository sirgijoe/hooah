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
  sed 's/(line [0-9][0-9]*)/(line N)/g' "$T/c1.c" >"$T/c1n.c" 2>/dev/null; sed 's/(line [0-9][0-9]*)/(line N)/g' "$T/c2.c" >"$T/c2n.c" 2>/dev/null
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
grep -qi 'compiler-verified' docs/AGENT-WORKFLOW.md tools/hua_mcp/server.py && bad "docs/AGENT-WORKFLOW.md or tools/hua_mcp/server.py still calls outline compiler-verified"
[ $fail -eq 0 ] && echo "dev_tools: ok ($n files formatted)"
exit $fail
