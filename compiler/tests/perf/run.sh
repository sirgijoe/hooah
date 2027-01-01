#!/bin/sh
# Builds field_index.hua (typed, the default) and fails when a field loop is more than 5 times its local loop or gives another result.
# Run: sh compiler/tests/perf/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/field_index.XXXXXX") || exit 1; trap 'rm -rf "$T"' EXIT
env -u HUA_TYPED sh hua.sh build compiler/tests/perf/field_index.hua -o "$T/p.exe" >"$T/build.log" 2>&1 || { cat "$T/build.log"; echo "FAIL field_index: build"; exit 1; }
"$T/p.exe" >"$T/out" 2>&1; rc=$?
cat "$T/out"
[ "$rc" -eq 0 ] && [ "$(grep -c '^ok ' "$T/out")" -eq 7 ] || { echo "FAIL field_index: exit $rc"; exit 1; }
echo "field_index: PASS"
