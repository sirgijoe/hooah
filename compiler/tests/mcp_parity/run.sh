#!/bin/sh
# MCP parity & refusal suite (POSIX, 100% Hooah driver): verifies initialize, tools/list (14 tools), all 14 tool calls,
# CLI content parity, workspace confinement (outside, .., absolute, symlink, nested non-existent symlink write),
# self-patch guard, unknown tool, malformed JSON, and live stale-cache invalidation.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); H="$ROOT/bin/hua"; DRV="$ROOT/compiler/tests/mcp_parity/driver.hua"
TD="${TMPDIR:-/tmp}"; TD="${TD%/}"
T=$(mktemp -d "$TD/mcp_parity.XXXXXX") || exit 1
OUT=$(mktemp -d "$TD/mcp_out.XXXXXX") || exit 1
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

sh "$ROOT/hua.sh" run "$DRV" -- check-batch "$ROOT/compiler/tests/mcp_parity/golden.json" "$T/out.jsonl" "$T" || exit 1

# B121: with `no_test` the patch ran twice, so an `add` wrote the rule and then answered "already exists" (one rule, and a batch)
N="$T/no_test_proj"; mkdir -p "$N"
printf 'rule one() Int\n    1\nend\n\n>> one() == 1\n' > "$N/app.hua"
{
  printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","name":"two","body":"rule two() Int\n    2\nend","add":true,"no_test":true}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","edits":[{"name":"three","body":"rule three() Int\n    3\nend","add":true}],"no_test":true}}}'
  printf '%s\n' '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"app.hua","name":"two","body":"rule two() Int\n    2\nend","add":true,"no_test":true}}}'
} | "$H" mcp --root "$N" > "$T/nt.jsonl" 2>&1
[ "$(grep -c '"isError":false' "$T/nt.jsonl")" = 2 ] && grep '"id":3' "$T/nt.jsonl" | grep -q 'already exists.*"isError":true' && [ "$(grep -c '^rule t' "$N/app.hua")" = 2 ] || { echo "FAIL mcp_parity: hua_patch add with no_test:"; cat "$T/nt.jsonl" "$N/app.hua"; exit 1; }

C="$T/cache_proj"; mkdir -p "$C"
printf 'rule cmp1(x Int) Bool\n    x > 1\nend\n\n>> cmp1(2)\nrule main(sys)\n    sys.print(Text(cmp1(2)))\nend\n' > "$C/app.hua"
sh "$ROOT/hua.sh" run "$DRV" -- check-cache "$H" "$C" || exit 1
echo "PASS mcp_parity"
