#!/bin/sh
# Cold review 2, discovery commands (A4, A5, B3, B5). Usage: sh compiler/tests/cold2/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="sh $ROOT/hua.sh"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL cold2: $1"; fail=1; }
has() { grep -Fq -- "$2" "$T/o" || bad "$1: no \`$2\` in: $(head -c 200 "$T/o" | tr '\n' '|')"; }
rc() { _want=$1; _l=$2; shift 2; $H "$@" >"$T/o" 2>&1; _rc=$?; [ $_rc -eq $_want ] || bad "$_l: exit $_rc, want $_want"; }
rc 0 "A4 fm --for methods" fm --for "split words trim"; has "A4 text chunk" 'Text helpers:'
rc 3 "A4 fm --for no match" fm --for "qqqq zzzz"; has "A4 says so" 'no topic matched'
rc 0 "A5 builtins" fm --builtins; has "A5 overload" '`proc.fake(routes, codes)`'
printf 'use http\n\n>> f(http.fake({"u": "x"})) == 1\nrule f(c http.Client) Int\n    1\nend\n\nrule g(e http.Error) Int\n    2\nend\n' >"$T/d.hua"
rc 0 "A5 deps" deps "$T/d.hua"; has "A5 deps types" 'Client, Error, fake'
printf 'data Order\n    customer Text\nend\n\nrule main(sys)\n    o = Order("a")\n    sys.print(o.customer)\nend\n' >"$T/i.hua"
rc 3 "B3 bare field" impact "$T/i.hua" customer; cp "$T/o" "$T/bare"
rc 3 "B3 qualified field" impact "$T/i.hua" Order.customer; cmp -s "$T/o" "$T/bare" || bad "B3 qualified differs: $(tr '\n' '|' <"$T/o")"
printf 'rule main(sys)\n    sys.print("ok")\nend\n' >"$T/ok.hua"
rc 2 "B5 check typo" check "$T/ok.hua" --strcit; has "B5 check hint" 'did you mean `--strict`?'
rc 2 "B5 test typo" test "$T/ok.hua" --fuz; has "B5 test hint" 'did you mean `--fuzz`?'
rc 2 "B5 bare fm" fm; has "B5 fm usage" '--for'; has "B5 fm usage" '--builtins'; has "B5 fm usage" '--with-core'
"$ROOT/bin/hua" build compiler/tests/cold2/label.hua "$T/label.c" >"$T/o" 2>&1 || bad "B7 build: $(tr '\n' '|' <"$T/o")"
[ "$(grep -c '^  _tco_top:;' "$T/label.c")" = 0 ] || bad "B7 a label with no goto in generated C"
sh "$(dirname "$0")/../cold2_patch/run.sh" || fail=1
[ $fail -eq 0 ] && echo "PASS cold2"
exit $fail
