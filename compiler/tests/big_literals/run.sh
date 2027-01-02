#!/bin/sh
# Written lists, sets and maps of up to 100,000 items: the C compiler gets many small functions, not one it needs minutes for or crashes on.
# The programs are written here (they are too large to keep). Run alone: sh compiler/tests/big_literals/run.sh. Windows twin: run.ps1.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/big_lit.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
unset HUA_VERIFY HUA_TYPED HUA_SPLIT
bad() { echo "FAIL big_literals: $1"; fail=1; }
# items <count> <awk text made of i>: the items, ten on a line
items() { awk -v n="$1" "BEGIN { for (i = 0; i < n; i++) { printf \"%s,%s\", $2, (i % 10 == 9 ? \"\\n\" : \" \") } }"; }
# longest: the most lines one C function has (a function ends at a `}` in column 1)
longest() { awk '{ c++ } /^}/ { if (c > m) m = c; c = 0 } END { print m + 0 }' "$1"; }

{ echo 'NUMS = ['; items 100000 'i'; printf ']\n\nrule main(sys)\n    sys.print(f"{NUMS.len} {NUMS.sum} {NUMS[77777]}")\nend\n'; } >"$T/const.hua"
{ printf 'rule table() {Text: Int}\n    {\n'; items 100000 '"\"k" i "\": " i'; printf '    }\nend\n\nrule main(sys)\n    t = table()\n    sys.print(f"{t.len} {t["k99999"]} {t["k0"]}")\nend\n'; } >"$T/map.hua"
{ printf 'rule rows() [[Int]]\n    [\n'; items 30000 '"[" i ", " i + 1 ", " i + 2 "]"'; printf '    ]\nend\n\nrule main(sys)\n    t = rows()\n    sys.print(f"{t.len} {t[29999]}")\nend\n'; } >"$T/nested.hua"
{ printf 'rule codes() {Int}\n    {\n'; items 30000 'i * 3'; printf '    }\nend\n\nrule main(sys)\n    c = codes()\n    sys.print(f"{c.len} {89997 in c} {4 in c}")\nend\n'; } >"$T/set.hua"
{ printf 'data Row\n    id Int\n    name Text\nend\n\nrule rows() [Row]\n    [\n'; items 100000 '"Row(" i ", \"r" i "\")"'; printf '    ]\nend\n\nrule main(sys)\n    t = rows()\n    sys.print(f"{t.len} {t[99999]}")\nend\n'; } >"$T/records.hua"
# every kind of literal in one row of the generated table: a negative Int, a Float, a Bool, a Text with a quote, a backslash and a line end
{ printf 'data Mix\n    n Int\n    x Float\n    on Bool\n    name Text\nend\n\nrule mix() [Mix]\n    [\n'; awk 'BEGIN { for (i = 0; i < 2000; i++) printf "Mix(-%d, %d.25, %s, \"q\\\"%d\\\\\\n\"),\n", i, i, (i % 2 ? "false" : "true"), i }'; printf '    ]\nend\n\nrule main(sys)\n    t = mix()\n    m = t[1999]\n    sys.print(f"{t.len} {m.n} {m.x} {m.on} {t[1998].on} {m.name.len} {m.name.trim}")\nend\n'; } >"$T/mixed.hua"
# the items read variables (an Int, a Float, a Text, a list), call rules, and one leaves the rule
cat >"$T/vars.hua" <<'EOF'
rule twice(n Int) Int
    n * 2
end

rule part(n Int) Int fails Text
    if n < 0
        return Fail("negative")
    end
    Pass(n)
end

rule texts(a Int, t Text, n Int) [Text] fails Text
    b = a * 2
    f = a / 4
    left = ["x", "y", "z"]
    out = [
        left[2], f"{left.len}", left[1], f"{left.len}",
EOF
items 3000 '"f\"{b + " i "}{t}\", t, f\"{twice(" i ") + b} {f} {left.len}\""' >>"$T/vars.hua"
cat >>"$T/vars.hua" <<'EOF'
        f"{part(n)?}", left[0], f"{left.len}"
    ]
    Pass(out)
end

rule main(sys)
    t = texts(1, "!", 5).or([Text]())
    sys.print(f"{t.len} {t[0..7].join(",")} {t[9001..t.len].join(",")} {texts(1, "!", -1)}")
end
EOF
# the same with variables that have the name of the system handle, a module, a rule and a constant
{ printf 'LIM = 3\n\nrule twice(n Int) Int\n    n * 2\nend\n\nrule rows(LIM Int) [[Int]]\n    sys = 1\n    twice = 5\n    path = 7\n    [\n'; items 2000 '"[" i ", sys, twice, path, LIM, twice(twice)]"'; printf '    ]\nend\n\nrule main(sys)\n    t = rows(4)\n    sys.print(f"{t.len} {t[1999]} {LIM}")\nend\n'; } >"$T/names.hua"
want_const="100000 4999950000 77777"; want_map="100000 99999 0"; want_nested="30000 [29999, 30000, 30001]"; want_set="30000 true false"; want_records='100000 Row(id: 99999, name: "r99999")'
want_mixed='2000 -1999 1999.25 false true 8 q"1999\'
want_vars='9007 z,3,y,3,2!,!,2 0.25 3 3001!,!,6000 0.25 3,5,x,3 Fail("negative")'
want_names='2000 [1999, 1, 5, 7, 4, 10] 3'
for p in const map nested set records mixed vars names; do
  for v in typed boxed checked; do
    case $v in typed) set -- ;; boxed) set -- HUA_TYPED=0 ;; *) set -- HUA_VERIFY=1 ;; esac
    n=$((n+1)); env "$@" bin/hua build "$T/$p.hua" "$T/$p.c" >"$T/o" 2>&1 || bad "$p, $v: $(head -c 300 "$T/o")"
    l=$(longest "$T/$p.c"); [ "$l" -lt 4000 ] || bad "$p, $v: a C function of $l lines"
  done
  # items that differ only in their literals are rows of data, not a statement each
  if [ $p != vars ] && [ $p != names ]; then n=$((n+1)); bin/hua build "$T/$p.hua" "$T/$p.c" >/dev/null 2>&1; grep -q 'static const struct' "$T/$p.c" || bad "$p: no table of literals"; fi
  eval "want=\$want_$p"
  n=$((n+1)); timeout 300 sh hua.sh build "$T/$p.hua" -o "$T/$p" >"$T/o" 2>&1 || bad "$p does not build in 300 s: $(head -c 300 "$T/o")"
  got=$("$T/$p" 2>&1 | head -c 600); [ "$got" = "$want" ] || bad "$p: got $got, want $want"
done
# as `hua test` builds it (one C file for each module), and checked
printf '\n>> texts(1, "!", 5).or([Text]()).len == 9007\n>> texts(1, "!", -1).is_fail\n' >>"$T/vars.hua"
for v in HUA_TYPED=1 HUA_TYPED=0 HUA_VERIFY=1; do
  n=$((n+1)); timeout 300 env $v sh hua.sh test "$T/vars.hua" >"$T/o" 2>&1; grep -q '^2 examples: 2 passed, 0 failed' "$T/o" || bad "hua test, $v: $(head -c 300 "$T/o")"
done
# a list of ordinary size is written as before
{ printf 'rule xs() [Int]\n    [\n'; items 2000 'i'; printf '    ]\nend\n\nrule main(sys)\n    sys.print(f"{xs().len}")\nend\n'; } >"$T/small.hua"
n=$((n+1)); bin/hua build "$T/small.hua" "$T/small.c" >/dev/null 2>&1; grep -q HUA_PART "$T/small.c" && bad "a list of 2,000 numbers is cut up"
[ $fail -eq 0 ] && echo "big_literals: ok ($n checks)"
exit $fail
