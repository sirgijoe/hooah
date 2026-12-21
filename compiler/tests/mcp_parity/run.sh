#!/bin/sh
# MCP parity & refusal suite (POSIX): verifies initialize, tools/list (14 tools), all 14 tool calls,
# workspace confinement (outside, .., absolute, symlink), self-patch guard, unknown tool, and malformed JSON.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); H="$ROOT/bin/hua"
T=$(mktemp -d "${TMPDIR:-/tmp}/mcp_parity.XXXXXX") || exit 1
OUT=$(mktemp -d "${TMPDIR:-/tmp}/mcp_out.XXXXXX") || exit 1
trap 'rm -rf "$T" "$OUT"' EXIT

printf 'rule add1(x Int) Int\n    x + 1\nend\n\n>> add1(2) == 3\nrule main(sys)\n    sys.print(Text(add1(2)))\nend\n' > "$T/app.hua"
printf 'rule ext() Int\n    1\nend\n' > "$OUT/ext.hua"
ln -s "$OUT" "$T/escape_link"

"$H" outline "$T/app.hua" > "$T/c0.txt" 2>&1
"$H" context "$T/app.hua" add1 > "$T/c1.txt" 2>&1
"$H" impact "$T/app.hua" add1 > "$T/c2.txt" 2>&1
"$H" fm --for json > "$T/c3.txt" 2>&1
"$H" deps "$T/app.hua" > "$T/c4.txt" 2>&1
"$H" slice "$T/app.hua" add1 > "$T/c5.txt" 2>&1
"$H" search add1 "$T" > "$T/c6.txt" 2>&1
sh "$ROOT/hua.sh" check "$T/app.hua" > "$T/c7.txt" 2>&1

{
  printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
  printf '%s\n' '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"app.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"hua_context","arguments":{"file":"app.hua","name":"add1"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"hua_impact","arguments":{"entry":"app.hua","name":"add1"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"hua_fm","arguments":{"for":"json"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":7,"method":"tools/call","params":{"name":"hua_deps","arguments":{"file":"app.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":8,"method":"tools/call","params":{"name":"hua_slice","arguments":{"file":"app.hua","rules":["add1"]}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"hua_search","arguments":{"word":"add1"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"hua_check","arguments":{"file":"app.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"hua_test","arguments":{"file":"app.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":12,"method":"tools/call","params":{"name":"hua_diagnose","arguments":{"file":"app.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":13,"method":"tools/call","params":{"name":"hua_status","arguments":{}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":14,"method":"tools/call","params":{"name":"hua_new","arguments":{"name":"sub"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":15,"method":"tools/call","params":{"name":"hua_rename","arguments":{"file":"app.hua","old":"add1","new":"inc1"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","name":"inc1","body":"rule inc1(x Int) Int\n    x + 2\nend\n\n>> inc1(2) == 4","no_test":true}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":17,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"../outside.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":18,"method":"tools/call","params":{"name":"hua_rename","arguments":{"file":"../../etc/x.hua","old":"a","new":"b"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":19,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"/etc/passwd"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":20,"method":"tools/call","params":{"name":"no_such_tool","arguments":{}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"escape_link/ext.hua"}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":22,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"escape_link/newsub/new.hua","name":"f","add":true,"body":"rule f() Int\n    1\nend","no_test":true}}}'
  printf '%s\n' '{bad json'
} | "$H" mcp --root "$T" > "$T/out.jsonl" 2>&1 || { echo "FAIL mcp_parity: exit $?"; cat "$T/out.jsonl"; exit 1; }

python3 - "$ROOT/compiler/tests/mcp_parity/golden.json" "$T/out.jsonl" "$T" <<'PY' || exit 1
import json, sys
g = json.load(open(sys.argv[1]))
lines = [json.loads(l) for l in open(sys.argv[2]).read().splitlines() if l.strip()]
tdir = sys.argv[3]
assert len(lines) == 23, len(lines)
assert lines[0]["result"]["protocolVersion"] == g["protocolVersion"]
assert [t["name"] for t in lines[1]["result"]["tools"]] == g["tools"]
for i, want in enumerate(g["isError"]):
    got = lines[i + 2]["result"]["isError"]
    assert got == want, f"req {i+3}: got {got}, want {want}: {lines[i+2]}"
for i in range(8):
    got_txt = lines[i + 2]["result"]["content"][0]["text"].strip()
    want_txt = open(f"{tdir}/c{i}.txt").read().strip()
    assert got_txt == want_txt, f"req {i+3} text mismatch:\ngot={got_txt!r}\nwant={want_txt!r}"
assert lines[20]["result"]["isError"] is True and "outside workspace root" in lines[20]["result"]["content"][0]["text"]
assert lines[21]["result"]["isError"] is True and "outside workspace root" in lines[21]["result"]["content"][0]["text"]
assert lines[22]["error"]["code"] == g["bad_json_error_code"]
print("PASS mcp_parity")
PY
