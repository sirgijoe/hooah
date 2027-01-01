#!/bin/sh
# Built-in calls without effect or fault are not read into temporaries ahead of the statement; everything else still is.
# Run alone: sh compiler/tests/call_order_skip/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
D=compiler/tests/call_order_skip; T=$(mktemp -d "${TMPDIR:-/tmp}/order_skip.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
for ty in 1 0; do
  for f in quiet kept; do
    n=$((n+1)); HUA_TYPED=$ty sh hua.sh test $D/$f.hua >"$T/o" 2>&1 && grep -q ' 0 failed' "$T/o" || { echo "FAIL call_order_skip $f (HUA_TYPED=$ty): $(head -c 300 "$T/o")"; fail=1; }
    HUA_TYPED=$ty bin/hua test $D/$f.hua "$T/$f.c" >/dev/null 2>&1
  done
  n=$((n+2)); grep -q '_ordr*_[0-9]* =' "$T/quiet.c" && { echo "FAIL call_order_skip (HUA_TYPED=$ty): a quiet call is read ahead: $(grep -m1 '_ordr*_[0-9]* =' "$T/quiet.c")"; fail=1; }
  grep -q '_ordr*_[0-9]* =' "$T/kept.c" || { echo "FAIL call_order_skip (HUA_TYPED=$ty): kept.hua has nothing read ahead"; fail=1; }
done
[ $fail -eq 0 ] && echo "call_order_skip: ok ($n checks)"
exit $fail
