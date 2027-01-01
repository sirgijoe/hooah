#!/bin/sh
# A file with many examples compiles fast at every optimisation level. Each example has a setjmp; hundreds of them in one C function took Visual
# Studio's /O2 many minutes (540 examples: 12). So no C function of a test program may hold more than one, and main holds none.
# Run alone: sh compiler/tests/big_tests/run.sh. Windows twin: run.ps1 (it compiles with cl /O2).
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/big_tests; T=$(mktemp -d "${TMPDIR:-/tmp}/big_tests.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
unset HUA_VERIFY HUA_TYPED HUA_SPLIT
bad() { echo "FAIL big_tests: $1"; fail=1; }
ok() { n=$((n+1)); }
# most: the largest number of setjmp calls in one C function of the files (a function ends at a `}` in column 1), then the number of them all
most() { awk '/setjmp\(/ { c++; all++ } /^}/ { if (c > m) m = c; c = 0 } END { print m + 0, all + 0 }' "$@"; }

{ i=0; while [ $i -lt 500 ]; do echo ">> add($i, 1) == $((i + 1))"; i=$((i+1)); done; printf 'rule add(a Int, b Int) Int\n    a + b\nend\n'; } >"$T/many.hua"
for v in typed boxed checked; do
  ok; case $v in typed) set -- ;; boxed) set -- HUA_TYPED=0 ;; *) set -- HUA_VERIFY=1 ;; esac
  env "$@" bin/hua test "$T/many.hua" "$T/$v.c" >/dev/null 2>&1 || bad "$v: many.hua does not build"
  r=$(most "$T/$v.c"); [ "$r" = "1 500" ] || bad "$v: setjmp calls in one C function, and in all: $r, want 1 500"
done
ok; bin/hua test "$T/many.hua" "$T/split.c" --split >/dev/null 2>&1; r=$(most "$T"/split.c*)
[ "$r" = "1 500" ] || bad "one C file per module: setjmp calls in one C function, and in all: $r, want 1 500"

ok; if timeout 180 ${CC:-cc} -w -O2 -I compiler/runtime -c -o "$T/many.o" "$T/typed.c" >"$T/o" 2>&1; then :; else bad "500 examples do not compile at -O2 in 180 s: $(head -c 300 "$T/o")"; fi

# failures and faults are reported as before, in order, one C file or one per module
for s in 1 0; do
  ok; HUA_SPLIT=$s sh "$HS" test $D/few.hua >"$T/o" 2>&1; rc=$?
  [ $rc -eq 1 ] && grep -q '6 examples: 4 passed, 2 failed' "$T/o" || bad "few.hua, HUA_SPLIT=$s (exit $rc): $(tr '\n' '|' <"$T/o" | head -c 400)"
  [ "$(grep '^FAIL ' "$T/o" | sed 's/.* line \([0-9]*\).*/\1/' | tr '\n' ' ')" = "9 10 " ] || bad "few.hua, HUA_SPLIT=$s: want FAIL at line 9, then 10: $(grep '^FAIL ' "$T/o" | tr '\n' '|')"
done
[ $fail -eq 0 ] && echo "big_tests: ok ($n checks)"
exit $fail
