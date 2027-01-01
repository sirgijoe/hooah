#!/bin/sh
# A list, map or set inside a record that goes through a rule (`out = b`, change `out`, return it) is changed in place: copies are
# counted (HUA_COPY_STATS=1), not timed. Run alone: sh compiler/tests/inplace/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/inplace.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
for ty in 1 0; do
  HUA_TYPED=$ty sh hua.sh build compiler/tests/inplace/copies.hua -o "$T/c$ty" >"$T/b" 2>&1 || { echo "FAIL inplace: copies.hua does not build: $(head -c 500 "$T/b")"; exit 1; }
  for m in rule:500 fails:500 reread:500 map:1000 nested:500 list:500 concat:500 concat_rule:500 concat_field:500 choice:500 second:500 sibling:500 held:500 held_sibling:500 own_field:500 result:1000; do
    n=$((n+1)); got=$(HUA_COPY_STATS=1 "$T/c$ty" "${m%%:*}" 2>&1 | tr '\n' ' ')
    [ "$got" = "${m##*:} copies: lists=0 items=0 maps=0 entries=0 records=0 " ] || { echo "FAIL inplace ${m%%:*} (HUA_TYPED=$ty): $got"; fail=1; }
  done
  # a second holder that is still read: here every pass must copy
  for m in shared concat_held held_read; do
    n=$((n+1)); got=$(HUA_COPY_STATS=1 "$T/c$ty" $m 2>&1 | tr '\n' ' ')
    case "$got" in "500 copies: lists=500 "*) ;; *) echo "FAIL inplace $m (HUA_TYPED=$ty): $got"; fail=1;; esac
  done
done
[ $fail -eq 0 ] && echo "inplace: ok ($n checks)"
exit $fail
