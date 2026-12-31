#!/bin/sh
# POSIX twin for M3 trust & plugin safety tests.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
sh "$ROOT/hua.sh" test "$ROOT/compiler/tests/m3_pinning_win/m3_trust_safety.hua"
