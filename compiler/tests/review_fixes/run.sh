#!/bin/sh
# Linux and macOS: the runtime fixes from the Dec 2026 cold reviews.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/review.XXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT
cp "$ROOT/compiler/tests/review_fixes/real.hua" "$W/" && cd "$W" || exit 1
sh "$ROOT/hua.sh" run real.hua </dev/null > out || { echo "FAIL review_fixes: exit $?"; cat out; exit 1; }
for want in 'shrink 72000000' 'remove Absent Hold(1) 2 1' 'child child-only 7' 'parent Absent'; do
    grep -qxF "$want" out || { echo "FAIL review_fixes: missing $want"; cat out; exit 1; }
done
sh "$ROOT/hua.sh" run real.hua -- blowup </dev/null > out 2>&1 && { echo "FAIL review_fixes: a runaway replace ran"; exit 1; }
grep -q 'R809' out || { echo "FAIL review_fixes: no R809"; cat out; exit 1; }
echo "PASS review_fixes"
