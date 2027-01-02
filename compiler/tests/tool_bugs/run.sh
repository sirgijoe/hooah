#!/bin/sh
# Developer tools under hostile input: hua fmt, patch, rename, impact, mcp, lsp and the hua.sh launcher. Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; T=$(mktemp -d "${TMPDIR:-/tmp}/toolbugs.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL tool_bugs: $1"; fail=1; }
has() { n=$((n + 1)); case "$2" in *"$3"*) ;; *) bad "$1: expected [$3] in: $(printf '%s' "$2" | head -c 300)" ;; esac; }
hasnt() { n=$((n + 1)); case "$2" in *"$3"*) bad "$1: unexpected [$3] in: $(printf '%s' "$2" | head -c 300)" ;; esac; }
same() { n=$((n + 1)); [ "$2" = "$3" ] || bad "$1: got [$2] want [$3]"; }
bom() { printf '\357\273\277'; }
first3() { head -c 3 "$1" | od -An -tx1 | tr -d ' \n'; }

# ---- hua fmt ----
d="$T/fmt"; mkdir "$d"; cd "$d" || exit 1
for src in 'rule f() Int\n    1\nend' 'X = 1' 'use a' 'X = [1,\n2]' 'rule f() Int\r\n    1\r\nend'; do
  printf "$src" > a.hua; o=$("$H" fmt a.hua 2>&1); same "fmt without a final newline ($src)" $? 0; hasnt "fmt without a final newline ($src)" "$o" "a bug in hua fmt"
done
{ bom; printf 'rule f() Int\n  1\nend\n'; } > b.hua; "$H" fmt b.hua >/dev/null 2>&1; same "fmt keeps the BOM" "$(first3 b.hua)" efbbbf
has "fmt really formatted" "$(cat b.hua)" "    1"
o=$("$H" fmt 2>&1); same "fmt without a file: exit 2" $? 2; has "fmt without a file" "$o" "usage: hua fmt"
"$H" fmt a.hua b.hua >/dev/null 2>&1; same "fmt with two files: exit 2" $? 2
"$H" fmt --check >/dev/null 2>&1; same "fmt with only a flag: exit 2" $? 2

# ---- hua patch: the tests of another rule stay ----
d="$T/del"; mkdir "$d"; cd "$d" || exit 1
two() { printf '>> g(1) == 2\n>> f(1) == 2\nrule f(x Int) Int\n    x * 2\nend\n\nrule g(x Int) Int\n    x + 1\nend\n'; }
two > a.hua; "$H" patch a.hua --delete f >/dev/null 2>&1; has "patch --delete keeps another rule's test" "$(cat a.hua)" ">> g(1) == 2"; hasnt "patch --delete drops its own test" "$(cat a.hua)" ">> f(1)"
two > a.hua; "$H" patch a.hua tests:f --remove --no-test >/dev/null 2>&1; has "tests:f --remove keeps another rule's test" "$(cat a.hua)" ">> g(1) == 2"; hasnt "tests:f --remove" "$(cat a.hua)" ">> f(1)"
two > a.hua; printf '>> f(2) == 4\n' > n; "$H" patch a.hua tests:f --body-file n --no-test >/dev/null 2>&1; has "tests:f replace keeps another rule's test" "$(cat a.hua)" ">> g(1) == 2"
printf '// what f does\n>> g(1) == 2\n// more\n>> (1) == 2\nrule f(x Int) Int\n    x * 2\nend\n\nrule g(x Int) Int\n    x + 1\nend\n' > a.hua
"$H" patch a.hua --delete f >/dev/null 2>&1; has "patch --delete, short form and comments" "$(cat a.hua)" ">> g(1) == 2"; hasnt "patch --delete drops the short test" "$(cat a.hua)" ">> (1)"

# ---- links stay links: patch, rename, patch --delete, hua.sh patch ----
d="$T/ln"; mkdir "$d" "$d/real"; cd "$d" || exit 1
src() { printf 'rule twice(x Int) Int\n    x * 2\nend\n\nrule unused() Int\n    1\nend\n'; }
reset() { src > real/m.txt; rm -f real/m.hua a.hua; src > real/m.hua; ln -s real/m.hua a.hua; }
reset; "$H" patch a.hua twice --line 'x * 2' 'x + x' --no-test >/dev/null 2>&1; [ -L a.hua ] || bad "patch replaced a link by a file"; has "patch writes through the link" "$(cat real/m.hua)" "x + x"
reset; "$H" patch a.hua --delete unused >/dev/null 2>&1; [ -L a.hua ] || bad "patch --delete replaced a link"; hasnt "patch --delete writes through the link" "$(cat real/m.hua)" "unused"
rm -rf real; mkdir real; reset; mv real/m.txt m.txt; rm a.hua; mv real/m.hua m.hua; ln -s m.hua a.hua; "$H" rename a.hua twice dbl >/dev/null 2>&1; [ -L a.hua ] || bad "rename replaced a link"
reset; sh "$ROOT/hua.sh" patch a.hua twice --line 'x * 2' 'x + x' >/dev/null 2>&1; [ -L a.hua ] || bad "hua.sh patch replaced a link"; has "hua.sh patch writes through the link" "$(cat real/m.hua)" "x + x"

# ---- hua.sh ----
d="$T/sh"; mkdir "$d"; cd "$d" || exit 1
{ bom; printf 'rule twice(x Int) Int\n    x * 2\nend\n'; } > a.hua; sh "$ROOT/hua.sh" patch a.hua twice --line 'x * 2' 'x + x' >/dev/null 2>&1; same "hua.sh patch keeps the BOM" "$(first3 a.hua)" efbbbf; has "hua.sh patch patched" "$(cat a.hua)" "x + x"
{ bom; printf 'rule twice(x Int) Int\n    x * 2\nend\n'; } > b.hua
printf '{"edits":[{"file":"b.hua","target":"twice","body":"rule twice(x Int) Int\\n    x + x\\nend"}]}' > plan.json; sh "$ROOT/hua.sh" patch --batch plan.json >/dev/null 2>&1; same "hua.sh batch patch keeps the BOM" "$(first3 b.hua)" efbbbf
ln -s "$ROOT/hua.sh" huaw; ln -s huaw huaw2
o=$(./huaw check a.hua 2>&1); has "hua.sh through a link" "$o" "checked cleanly"
o=$(./huaw2 check a.hua 2>&1); has "hua.sh through a link to a link" "$o" "checked cleanly"
o=$(cd "$ROOT/.." && CDPATH="$ROOT/.." sh "$(basename "$ROOT")/hua.sh" check "$d/a.hua" 2>&1); has "hua.sh with CDPATH set" "$o" "checked cleanly"

# ---- hua impact and rename ----
d="$T/rn"; mkdir "$d"; cd "$d" || exit 1
printf 'rule f() Int\n    1\nend\n' > a.hua
for s in . .. f. .f; do o=$("$H" impact a.hua "$s" 2>&1); hasnt "impact $s" "$o" "NOT TRACKED"; done
printf 'data P\n    size Int\n    n Int\nend\n\nrule size() Int\n    1\nend\n\nrule f() Int\n    p = P(size: size(), n: size())\n    q = P(n: 1,  size : 2)\n    p.size + q.size + size()\nend\n' > s.hua
o=$("$H" rename s.hua size len2 2>&1); same "rename a rule that shares a field name" $? 0; has "rename keeps field labels" "$(cat s.hua)" "P(size: len2(), n: len2())"; has "rename keeps field labels" "$(cat s.hua)" "p.size + q.size + len2()"

# ---- hua mcp ----
d="$T/mcp"; mkdir -p "$d/bin" "$d/build"; cd "$d" || exit 1
mcp() { "$H" mcp --root "$d" 2>/dev/null; }
o=$(printf '{"jsonrpc":"2.0","id":1,"method":"ping"}\n' | mcp); has "mcp ping" "$o" '"id":1,"result":{}'
o=$(printf '{"jsonrpc":"2.0","id":2,"result":{}}\n{"jsonrpc":"2.0","id":3,"error":{"code":1,"message":"x"}}\n' | mcp); same "mcp: a response gets no answer" "$o" ""
o=$(printf '{"jsonrpc":"2.0","method":"tools/call","params":{"name":"hua_new","arguments":{"name":"zz"}}}\n{"jsonrpc":"2.0","method":"tools/list"}\n' | mcp); same "mcp: a notification gets no answer" "$o" ""; [ ! -e zz.hua ] || bad "mcp ran a tools/call notification"
for m in '[]' '1' 'null' '"x"'; do o=$(printf '%s\n' "$m" | mcp); has "mcp: $m is an invalid request" "$o" '"code":-32600'; done
printf 'use bin.m\n\nrule top() Int\n    m.one()\nend\n' > main.hua; printf 'rule one() Int\n    1\nend\n' > bin/m.hua
# the server answers from its cache only while no file the answer came from has changed
cache_case() { # label, tool call arguments, file to change, new content
  rm -f in out; mkfifo in; mcp < in > out & mp=$!; exec 3> in
  printf '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":%s}\n' "$2" >&3
  i=0; while [ "$(wc -l < out)" -lt 1 ] && [ $i -lt 100 ]; do sleep 0.2; i=$((i + 1)); done
  printf "$4" > "$3"
  printf '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":%s}\n' "$2" >&3
  exec 3>&-; wait $mp
  has "mcp cache: $1" "$(sed -n 2p out)" "$5"
}
cache_case "a module under bin/" '{"name":"hua_context","arguments":{"file":"main.hua","name":"top","no_core":true}}' bin/m.hua '// zzz\n// moved\nrule one() Int\n    1\nend\n' 'bin/m.hua:3'
printf 'data P\n    x Int\nend\n' > b.hua; printf 'use b\n\nrule top(p b.P) Int\n    p.x\nend\n' > s.hua
cache_case "slice after a used module changed" '{"name":"hua_slice","arguments":{"file":"s.hua","rules":["top"]}}' b.hua 'data P\n    x Int\n    zzz Int\nend\n' zzz

# ---- hua lsp ----
d="$T/lsp"; mkdir -p "$d/dir é (1)" "$d/proj/sub"; cd "$d" || exit 1
printf 'rule twice(x Int) Int\n    x * 2\nend\n' > "dir é (1)/helper.hua"; cp "dir é (1)/helper.hua" proj/helper.hua; : > proj/hua.toml
frame() { printf 'Content-Length: %s\r\n\r\n%s' "$(printf '%s' "$1" | wc -c | tr -d ' ')" "$1"; }
open() { frame "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{\"textDocument\":{\"uri\":\"$1\",\"text\":\"$2\"}}}"; }
ask() { frame "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"textDocument/$1\",\"params\":{\"textDocument\":{\"uri\":\"$2\"},\"position\":{\"line\":$3,\"character\":$4}}}"; }
main='use helper\n\nrule main(sys)\n    sys.print(helper.twice(2))\nend\n'
u="file://$d/dir%20%C3%A9%20%281%29/main.hua"
o=$({ open "$u" "$main"; ask definition "$u" 3 22; } | "$H" lsp); has "lsp: percent-encoded path" "$o" "dir%20%C3%A9%20%281%29/helper.hua"
u="file://$d/proj/sub/main.hua"
o=$({ open "$u" "$main"; ask definition "$u" 3 22; } | "$H" lsp); has "lsp: module root marked by hua.toml" "$o" "proj/helper.hua"
emo='rule twice(x Int) Int\n    x * 2\nend\n\nrule main(sys)\n    sys.print(f\"😀😀😀😀😀😀 {twice(2)}\")\nend\n'
o=$({ open "file:///tmp/e.hua" "$emo"; ask hover "file:///tmp/e.hua" 5 32; } | "$H" lsp); has "lsp: UTF-16 columns" "$o" "rule twice(x Int) Int"
o=$(frame '{"jsonrpc":"2.0","id":7,"result":{}}' | "$H" lsp); same "lsp: a response gets no answer" "$o" ""
o=$(printf 'Content-Length: 2\r\n\r\n\377\376' | "$H" lsp); has "lsp: a body that is not UTF-8" "$o" '"code":-32700'

[ $fail -eq 0 ] && echo "tool_bugs: $n checks ok"
exit $fail
