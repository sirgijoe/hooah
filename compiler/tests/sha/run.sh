#!/bin/sh
# SHA-256 twice over the same digests: the processor's instructions, then the plain C rounds. Run: sh compiler/tests/sha/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
fail=0
for plain in 0 1; do
  out=$(HUA_SHA_PLAIN=$plain sh "$ROOT/hua.sh" test "$ROOT/compiler/tests/sha/sha.hua" 2>&1) && echo "$out" | grep -q '22 passed' \
    || { echo "FAIL sha (HUA_SHA_PLAIN=$plain): $(echo "$out" | tail -5 | tr '\n' '|')"; fail=1; }
done
[ $fail = 0 ] && echo "sha: 2 runs, 0 failed"
exit $fail
