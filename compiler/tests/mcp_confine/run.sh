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
echo "PASS mcp_confine"
