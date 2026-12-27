#!/bin/sh
# Linux and macOS: the names Windows refuses are ordinary files here (names.hua prints every case).
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/win_names.XXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT
cp "$ROOT/compiler/tests/win_names/names.hua" "$W/" && cd "$W" || exit 1
sh "$ROOT/hua.sh" run names.hua </dev/null > out || { echo "FAIL win_names: exit $?"; cat out; exit 1; }
grep -q BadPath out && { echo "FAIL win_names: a name was refused"; grep BadPath out | head -3; exit 1; }
for want in '[tr.] Pass(Nothing) Pass("x") true' '[con] Pass(Nothing) Pass("x") true' '[ab:c] Pass(Nothing) Pass("x") true'; do
    grep -qF "$want" out || { echo "FAIL win_names: missing $want"; cat out; exit 1; }
done
echo "PASS win_names"
