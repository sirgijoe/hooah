#!/bin/sh
# Group 17 (Dec 2026): (1) an in-place call (`.add`, `.pop`, `.remove_at`; set `.add`/`.remove`; map `.remove`) on a value that
# is not a named list, map or set (a property or call result: `xs.reversed`, `xs.sorted(.k)`, `m.keys`, `f(x)`) is a check
# error that names the method, the line and the fix (it compiled and then faulted R809 "not a record" at run time);
# (2) `fm --topic collections` / `collection` prints lists, maps and sets (was core_notes, maps and sets); core_notes and
# `fm --brief` stay byte-identical.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; HS="$ROOT/hua.sh"; D=compiler/tests/temp17; T=$(mktemp -d "${TMPDIR:-/tmp}/temp17.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL temp17: $1"; fail=1; }
# T1 each fixture is rejected at check time with the method, the line, what the value is and the fix
chk() {   # file line method label newname
  sh "$HS" check "$D/$1" >"$T/o" 2>&1 && { bad "T1 $1 is accepted"; return; }
  grep -Fq "line $2: \`.$3(..)\` changes a" "$T/o" && grep -Fq "bind it first (\`$5 = $4\`), then call \`$5.$3(..)\`" "$T/o" \
    || bad "T1 $1: $(tr '\n' '|' <"$T/o" | head -c 300)"
}
chk rev_remove_at.hua 4 remove_at xs.reversed ys
chk rev_pop.hua 4 pop xs.reversed ys
chk rev_add.hua 4 add xs.reversed ys
chk sorted_add.hua 4 add xs.sorted ys
chk keys_add.hua 5 add m.keys ys
chk toset_add.hua 4 add xs.to_set s2
chk sortkey_add.hua 8 add 'ps.sorted(..)' ys
chk item_of_temp.hua 8 add ... ys
# T2 every derived list, set or map (property, call, slice) x every in-place method: a check error, never a run-time fault
cat >"$T/pre" <<'HUA'
data P
    k Int
end

rule dbl(x Int) Int
    x * 2
end

rule pos(x Int) Bool
    x > 0
end

rule f(xs [Int]) [Int]
    xs
end

rule g() {Text: Int}
    {"a": 1}
end

rule main(sys)
    xs = [3, 1, 2]
    ps = [P(k: 2), P(k: 1)]
    m = {"a": 1}
    s = {1, 2}
    t = "a,b c"
HUA
n=0
for e in xs.reversed xs.sorted 'xs.sorted(desc)' xs.unique 'xs.concat(xs)' 'xs[0..2]' 'xs.map(dbl)' 'xs.keep(pos)' 'f(xs)' 'ps.sorted(.k)' 'ps.reversed' \
         m.keys m.values s.to_list s.sorted 't.split(",")' t.words t.lines; do
  for c in 'add(1)' 'pop()' 'remove_at(0)'; do
    case "$e" in m.keys|t.*) c=$(echo "$c" | sed 's/add(1)/add("z")/') ;; ps.*) c=$(echo "$c" | sed 's/add(1)/add(P(k: 3))/') ;; esac
    n=$((n + 1)); { cat "$T/pre"; printf '    %s.%s\nend\n' "$e" "$c"; } >"$T/m$n.hua"
    sh "$HS" check "$T/m$n.hua" >"$T/o" 2>&1 && { bad "T2 \`$e.$c\` is accepted"; continue; }
    grep -Fq 'changes a list in place, but this is not a variable' "$T/o" && grep -Fq 'bind it first' "$T/o" || bad "T2 \`$e.$c\`: $(tr '\n' '|' <"$T/o" | head -c 200)"
  done
done
for e in xs.to_set 's.union(s)' 's.minus(s)' 's.intersect(s)'; do
  for c in 'add(5)' 'remove(1)'; do
    n=$((n + 1)); { cat "$T/pre"; printf '    %s.%s\nend\n' "$e" "$c"; } >"$T/m$n.hua"
    sh "$HS" check "$T/m$n.hua" >"$T/o" 2>&1 && { bad "T2 \`$e.$c\` is accepted"; continue; }
    grep -Fq 'changes a set in place, but this is not a variable' "$T/o" && grep -Fq 'bind it first' "$T/o" || bad "T2 \`$e.$c\`: $(tr '\n' '|' <"$T/o" | head -c 200)"
  done
done
n=$((n + 1)); { cat "$T/pre"; printf '    g().remove("a")\nend\n'; } >"$T/m$n.hua"
sh "$HS" check "$T/m$n.hua" >"$T/o" 2>&1 && bad "T2 \`g().remove(..)\` is accepted"
grep -Fq 'changes a map in place, but this is not a variable; `g(..)` makes a new value' "$T/o" || bad "T2 g().remove: $(tr '\n' '|' <"$T/o" | head -c 200)"
# T3 named lists, fields, items and map values still change in place, and `x = p.pop()` uses the popped value
sh "$HS" test "$D/ok.hua" >"$T/o" 2>&1 || bad "T3 ok.hua: $(tr '\n' '|' <"$T/o" | head -c 300)"
sh "$HS" run "$D/ok.hua" >"$T/o" 2>&1; [ "$(tr '\n' '|' <"$T/o")" = 'a,b|2|1|[[1, 9]]|{"k": [5]}|5|' ] || bad "T3 ok.hua output: $(tr '\n' '|' <"$T/o" | head -c 200)"
# C1 the alias `collections` (and `collection`, `fm --for collections`) prints lists, maps and sets, at most 3,200 bytes, not core_notes
"$H" fm --topic collections >"$T/c" 2>&1; rc=$?; "$H" fm --topic lists,maps,sets >"$T/c2" 2>&1; sz=$(wc -c <"$T/c")
[ $rc -eq 0 ] && cmp -s "$T/c" "$T/c2" && [ "$sz" -le 3200 ] || bad "C1 fm --topic collections (rc $rc, $sz bytes): $(head -c 100 "$T/c")"
grep -Fq 'Core Details & Edge Rules' "$T/c" && bad "C1 collections still prints core_notes"
"$H" fm --topic collection >"$T/a" 2>&1; cmp -s "$T/a" "$T/c" || bad "C1 fm --topic collection differs from collections"
"$H" fm --for collections >"$T/a" 2>&1; cmp -s "$T/a" "$T/c" || bad "C1 fm --for collections differs from collections"
# C2 core_notes and fm --brief are byte-identical to group 16 (group 19: re-pinned for the module-root core line, Joseph Option A; re-pinned at 85904f9 after later FM.md additions; L6 re-pinned it for nested patterns)
h=$("$H" fm --topic core_notes 2>&1 | sha256sum | cut -c1-64)
[ "$h" = dd263ee8397dbf71fb32d7cd82664f89442b075dc9121e7db6a89a16abeecfbc ] || bad "C2 core_notes changed ($h)"
"$H" fm --brief >"$T/b" 2>&1; h=$(sha256sum <"$T/b" | cut -c1-64)
[ "$h" = b196284db1f5d63ca79828f359eea7fd59ed7e4c11deae113f4fca8a11a981d4 ] && [ "$(wc -c <"$T/b")" -eq 2373 ] || bad "C2 fm --brief changed ($(wc -c <"$T/b") bytes, $h)"
echo "temp17: $n derived-value cases"; [ $fail -eq 0 ] && echo "PASS temp17"
exit $fail
