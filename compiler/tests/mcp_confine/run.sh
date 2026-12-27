#!/bin/sh
# `hua mcp --root`: every tool keeps what it reads, prints and writes inside the root, project-wide ones too (S6, Dec 2026). See driver.hua.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); DRV="$ROOT/compiler/tests/mcp_confine/driver.hua"
W=$(mktemp -d "${TMPDIR:-/tmp}/mcp_confine.XXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT
sh "$ROOT/hua.sh" run "$DRV" -- make "$W" || { echo "FAIL mcp_confine: make"; exit 1; }
ln -s ../outside "$W/b/root/out"
ln -s ../outside/vault.hua "$W/b/root/vault.hua"
ln -s ../../outside/vault.hua "$W/b/root/many/link.hua"
ln -s ../../outside/made.hua "$W/b/root/dang/made.hua"
ln -s ../root/many/one.hua "$W/b/outside/back.hua"
sh "$ROOT/hua.sh" run "$DRV" -- check "${HUA_BIN:-$ROOT/bin/hua}" "$W" yes || exit 1
# the temporary file of a patch is never written through a link left at a name another user could guess (Dec 2026)
mkdir "$W/t" && printf 'keep\n' > "$W/victim" && ln -s ../victim "$W/t/hua_mcp_body_1.hua"
printf 'rule one() Int\n    return 1\nend\n' > "$W/b/root/tmpcase.hua"
printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"tmpcase.hua","name":"one","body":"rule one() Int\n    return 2\nend\n"}}}' \
    | TEMP="$W/t" TMPDIR="$W/t" "${HUA_BIN:-$ROOT/bin/hua}" mcp --root "$W/b/root" > "$W/reply"
[ "$(cat "$W/victim")" = keep ] || { echo "FAIL mcp_confine: the temporary file was written through a link"; exit 1; }
grep -q "return 2" "$W/b/root/tmpcase.hua" || { echo "FAIL mcp_confine: the patch did not apply"; cat "$W/reply"; exit 1; }
[ "$(ls "$W/t" | wc -l)" -eq 1 ] || { echo "FAIL mcp_confine: a temporary file was left behind"; ls "$W/t"; exit 1; }
echo "PASS mcp_confine"
