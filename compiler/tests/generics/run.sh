#!/bin/sh
# Monomorphized generic rules + regression tests (Fable findings 1-4): POSIX test suite.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd) || exit 1
cd "$ROOT" || exit 1
HUA="$ROOT/hua.sh"
D="$ROOT/compiler/tests/generics"
T=$(mktemp -d "${TMPDIR:-/tmp}/generics.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
fail=0; n=0
ok() {
  n=$((n + 1))
  if [ "$1" -ne 0 ]; then
    echo "FAIL generics (POSIX): $2"
    fail=1
  fi
}

out=$(sh "$HUA" test "$D/app.hua" 2>&1); rc=$?
[ "$rc" -eq 0 ] && printf '%s\n' "$out" | grep -Fq "21 examples: 21 passed, 0 failed"
ok $? "test app.hua"

out=$(sh "$HUA" run "$D/app.hua" 2>&1); rc=$?
last=$(printf '%s\n' "$out" | tail -n 1)
[ "$rc" -eq 0 ] && [ "$last" = "100 8 hi-hi 6 18" ]
ok $? "run app.hua (cross-module helper=6, private+transitive=18)"

out=$(sh "$HUA" outline "$D/app.hua" 2>&1); rc=$?
[ "$rc" -eq 0 ] && printf '%s\n' "$out" | grep -Fq "rule id<T>(x T) T"
ok $? "outline shows <T> on generic rule"

cp "$D/gutil.hua" "$D/gsub.hua" "$T/"
cat > "$T/no_helper.hua" <<'EOF'
use gutil
rule main(sys)
    sys.print(f"{gutil.wrap_helper(1, 3)} {gutil.wrap_private(1, 4)}")
end
EOF
out=$(sh "$HUA" run "$T/no_helper.hua" 2>&1); rc=$?
last=$(printf '%s\n' "$out" | tail -n 1)
[ "$rc" -eq 0 ] && [ "$last" = "6 18" ]
ok $? "cross-module generic (public + private + transitive use) without caller helper"

cat > "$T/less_than.hua" <<'EOF'
rule both(x Bool, y Bool) Bool
    x and y
end
rule main(sys)
    a = 1
    b = 2
    sys.print(f"{both(a < b, b > (a + 0))}")
end
EOF
out=$(sh "$HUA" run "$T/less_than.hua" 2>&1); rc=$?
last=$(printf '%s\n' "$out" | tail -n 1)
[ "$rc" -eq 0 ] && [ "$last" = "true" ]
ok $? "both(a < b, b > (a + 0)) compiles and runs"

cat > "$T/json_choice.hua" <<'EOF'
use json
choice Color
    Red
    Blu
    Grn
end
rule main(sys)
    r = json.parse<[Color]>("[\"Red\",\"Blu\",\"Grn\",\"Blu\"]")
    when r
        Pass(cs) => sys.print(Text(cs))
        Fail(e) => sys.print(Text(e))
    end
end
EOF
sh "$HUA" build "$T/json_choice.hua" -o "$T/json_choice" >/dev/null 2>&1
ok $? "build json_choice"
bad_runs=0
i=0
while [ "$i" -lt 60 ]; do
  res=$("$T/json_choice" 2>&1)
  [ "$res" = "[Red, Blu, Grn, Blu]" ] || bad_runs=$((bad_runs + 1))
  i=$((i + 1))
done
[ "$bad_runs" -eq 0 ]
ok $? "json choice 60/60 runs exact ($bad_runs bad)"

cat > "$T/bad_conflict.hua" <<'EOF'
rule same<T>(a T, b T) T
    a
end
rule main(sys)
    _ = same(1, "a")
end
EOF
out=$(sh "$HUA" check "$T/bad_conflict.hua" 2>&1); rc=$?
[ "$rc" -ne 0 ] && printf '%s\n' "$out" | grep -Fq "cannot be both"
ok $? "conflicting inferred type parameter"

cat > "$T/bad_body.hua" <<'EOF'
rule inc<T>(x T) T
    x + 1
end
rule main(sys)
    _ = inc("oops")
end
EOF
out=$(sh "$HUA" check "$T/bad_body.hua" 2>&1); rc=$?
[ "$rc" -ne 0 ] && printf '%s\n' "$out" | grep -Fq "generic instantiation"
ok $? "invalid op in instantiated generic body names instantiation"

cat > "$T/bad_shadow.hua" <<'EOF'
rule g<Int>(x Int) Int
    x
end
rule main(sys)
    _ = g(1)
end
EOF
out=$(sh "$HUA" check "$T/bad_shadow.hua" 2>&1); rc=$?
[ "$rc" -ne 0 ] && printf '%s\n' "$out" | grep -Fq "shadows an existing type"
ok $? "type parameter cannot shadow Int"

cat > "$T/bad_polyrec.hua" <<'EOF'
rule deep<T>(x T, n Int) Int
    if n <= 0
        return 0
    end
    deep([x], n - 1)
end
rule main(sys)
    _ = deep(1, 5)
end
EOF
out=$(sh "$HUA" check "$T/bad_polyrec.hua" 2>&1); rc=$?
[ "$rc" -ne 0 ] && printf '%s\n' "$out" | grep -Fq "maximum type nesting depth"
ok $? "polymorphic recursion errors fast instead of hanging"

out=$(sh "$HUA" fm --topic generics 2>&1); rc=$?
[ "$rc" -eq 0 ] && printf '%s\n' "$out" | grep -Fq "rule first<T>(xs [T]) T?"
ok $? "fm --topic generics"

# verify mode reads the shapes and types by name: a module's `Item` and the caller's `Item` are two
for f in generic_mods/clash generics/inline generic_data/type_positions; do
  out=$(HUA_VERIFY=1 sh "$HUA" test "$ROOT/compiler/tests/$f.hua" 2>&1); rc=$?
  [ "$rc" -eq 0 ] && ! printf '%s\n' "$out" | grep -Eq "unverified|R816"
  ok $? "HUA_VERIFY=1 test $f.hua"
done

# 100,000 nested types are an error, not a crash
{ printf 'data Box<T>\n    v T\nend\n\nrule f(x '; awk 'BEGIN { for (i = 0; i < 100000; i++) printf "Box<"; printf "Int"; for (i = 0; i < 100000; i++) printf ">" }'
  printf ') Int\n    1\nend\n'; } > "$T/deep.hua"
out=$(sh "$HUA" check "$T/deep.hua" 2>&1); rc=$?
[ "$rc" -eq 1 ] && printf '%s\n' "$out" | grep -Fq "types nested more than 200 deep"
ok $? "100000 nested Box< is a depth error"

[ "$fail" -eq 0 ] && echo "PASS generics ($n checks)"
exit "$fail"
