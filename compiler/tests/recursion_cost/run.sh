#!/bin/sh
# The recursion limit comes from the source, not from the frames the C compiler makes: the same C built with -O0, -O1 and -O2 stops at the
# same call. Run alone: sh compiler/tests/recursion_cost/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
D=compiler/tests/recursion_cost; RT=compiler/runtime; CC=${HUA_CC:-cc}
T=$(mktemp -d "${TMPDIR:-/tmp}/rec_cost.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL recursion_cost: $1"; fail=1; }
case "$(uname)" in Darwin) L="-lm -Wl,-stack_size,0x10000000" ;; *) L="-lm -lpthread" ;; esac
for ty in 1 0; do
  HUA_TYPED=$ty bin/hua build $D/deep.hua "$T/d.c" >"$T/o" 2>&1 || { echo "FAIL recursion_cost: deep.hua does not build: $(head -c 300 "$T/o")"; exit 1; }
  for o in 0 1 2; do $CC -std=gnu11 -O$o -w -I$RT "$T/d.c" $RT/hua_rt.c $L -o "$T/d$o" 2>"$T/o" || bad "-O$o does not compile: $(head -c 300 "$T/o")"; done
  for m in small large mixed text; do
    for o in 0 1 2; do n=$((n+1)); "$T/d$o" $m >"$T/$m.$o" 2>&1; grep -q '^fault\[R815\]: recursion too deep' "$T/$m.$o" || bad "$m, HUA_TYPED=$ty, -O$o: no R815: $(head -c 200 "$T/$m.$o")"; done
    cmp -s "$T/$m.0" "$T/$m.2" && cmp -s "$T/$m.1" "$T/$m.2" || bad "$m, HUA_TYPED=$ty: -O0, -O1 and -O2 stop at different calls: $(grep -h 'called\|more calls' "$T/$m.0" "$T/$m.1" "$T/$m.2" | tr '\n' ' ')"
  done
  n=$((n+1)); HUA_TYPED=$ty sh hua.sh test $D/after.hua >"$T/o" 2>&1
  grep -q 'FAIL.*R815' "$T/o" && grep -q '^5 examples: 4 passed, 1 failed' "$T/o" || bad "after.hua, HUA_TYPED=$ty: $(head -c 400 "$T/o")"
done
# the compiler is made of large rules too: source as deep as it accepts still compiles
chain() { awk -v n="$1" -v s="$2" 'BEGIN { for (i = 0; i < n; i++) printf "%s", s }'; }
{ printf 'rule f(t Text) Text\n    t'; chain 1499 ' + t'; printf '\nend\n\nrule g(n Int) Int\n    n + 1\nend\n\nrule h(a Int) Int\n    '; chain 190 'g(1 + '; printf a; chain 190 ')'; printf '\nend\n\n>> f("x").len == 1500\n>> h(0) == 380\n'; } >"$T/nest.hua"
for ty in 1 0; do n=$((n+1)); HUA_TYPED=$ty sh hua.sh test "$T/nest.hua" >"$T/o" 2>&1; grep -q '^2 examples: 2 passed, 0 failed' "$T/o" || bad "deep source, HUA_TYPED=$ty: $(head -c 300 "$T/o")"; done
[ $fail -eq 0 ] && echo "recursion_cost: ok ($n checks)"
exit $fail
