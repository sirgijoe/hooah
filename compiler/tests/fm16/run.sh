#!/bin/sh
# Group 16 (Dec 2026): a compact `lists` topic (`fm --topic lists`, alias `list`) replaces the old `lists` -> core_notes alias; `fm --list`
# gives every topic a short description (`<topic> <bytes> <description>`, from the `<!-- desc: name text -->` lines of docs/FM.md);
# core_notes and `fm --brief` stay byte-identical; every claim of the lists topic is run in lists.hua.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
H="$ROOT/bin/hua"; HS="$ROOT/hua.sh"; D=compiler/tests/fm16; T=$(mktemp -d "${TMPDIR:-/tmp}/fm16.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL fm16: $1"; fail=1; }
# L1 the lists topic exists, is 1..1600 bytes as printed, and is its own chunk (not core_notes)
"$H" fm --topic lists >"$T/l" 2>&1; rc=$?; sz=$(wc -c <"$T/l")
[ $rc -eq 0 ] && [ "$sz" -ge 1 ] && [ "$sz" -le 1600 ] || bad "L1 fm --topic lists: rc $rc, $sz bytes (limit 1600)"
grep -Fq 'the LAST sort is the primary key' "$T/l" && grep -Fq 'copy on assignment' "$T/l" && grep -Fq '`xs.index_of(x)` -> `Int?`' "$T/l" || bad "L1 lists topic lacks the sort / copy / index_of lines: $(head -c 120 "$T/l")"
grep -Fq 'Core Details & Edge Rules' "$T/l" && bad "L1 lists topic still prints core_notes"
# L2 the alias `list` and `fm --for lists` print the same text
"$H" fm --topic list >"$T/a" 2>&1; cmp -s "$T/a" "$T/l" || bad "L2 fm --topic list differs from lists"
"$H" fm --for lists >"$T/a" 2>&1; cmp -s "$T/a" "$T/l" || bad "L2 fm --for lists differs from lists"
# L3 core_notes and fm --brief are byte-identical to the group 15c build (group 19: re-pinned for the module-root core line and the folder-test sentence, Joseph Option A; re-pinned at 85904f9 after later FM.md additions; L6 re-pinned it for nested patterns in the line on complete `when`s)
h=$("$H" fm --topic core_notes 2>&1 | sha256sum | cut -c1-64)
[ "$h" = dd263ee8397dbf71fb32d7cd82664f89442b075dc9121e7db6a89a16abeecfbc ] || bad "L3 core_notes changed ($h)"
"$H" fm --brief >"$T/b" 2>&1; h=$(sha256sum <"$T/b" | cut -c1-64)
[ "$h" = 0c9b6e9ec094e89716426488e82293028d5bff040e7b7af1c8f689ff86b897c7 ] && [ "$(wc -c <"$T/b")" -eq 2509 ] || bad "L3 fm --brief changed ($(wc -c <"$T/b") bytes, $h)"
# L4 the alias `collections` prints lists, maps and sets (group 17; core_notes, maps and sets before)
"$H" fm --topic collections >"$T/c" 2>&1; rc=$?; "$H" fm --topic lists,maps,sets >"$T/c2" 2>&1
[ $rc -eq 0 ] && [ -s "$T/c" ] && cmp -s "$T/c" "$T/c2" || bad "L4 fm --topic collections (rc $rc): $(head -c 100 "$T/c")"
# D1 every `fm --list` line is `<topic> <bytes> <description>`, the description 1..50 characters; the whole list under 3,400 bytes
HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm --list >"$T/ls" 2>&1; rc=$?; tot=$(wc -c <"$T/ls")
[ $rc -eq 0 ] && [ "$tot" -lt 3600 ] || bad "D1 fm --list: rc $rc, $tot bytes (limit 3599)"
awk '{ d = $0; sub(/^[A-Za-z_0-9-]+ [0-9]+ /, "", d); if ($0 !~ /^[A-Za-z_0-9-]+ [0-9]+ [^ ]/ || length(d) > 50) { b++; if (b <= 3) print "FAIL fm16: D1 bad --list line: " $0 } } END { if (b > 3) print "FAIL fm16: D1 " b " bad --list lines in all"; exit b > 0 }' "$T/ls" || fail=1
grep -Eq '^lists [0-9]+ ' "$T/ls" && [ "$(grep -c '^lists ' "$T/ls")" -eq 1 ] || bad "D1 fm --list has no single lists line"
grep -Eq '^flags [0-9]+ ' "$T/ls" || bad "D1 fm --list lacks the plugin flags"
# D2 every chunk of docs/FM.md has one `<!-- desc: name text -->` line of 1..50 characters
for c in $(sed -n 's/^<!-- chunk: \(.*\) -->$/\1/p' docs/FM.md); do
  n=$(grep -c "^<!-- desc: $c [^ ]" docs/FM.md); [ "$n" -eq 1 ] || bad "D2 chunk $c has $n desc lines"
done
# C1 every claim of the topic runs (lists.hua); an index out of range or computed negative faults R803, a literal negative one is a check error; in place on a literal is an error
sh "$HS" test "$D/lists.hua" >"$T/o" 2>&1 || bad "C1 lists.hua: $(tr '\n' '|' <"$T/o" | head -c 300)"
for ix in 5 "0 - 1"; do
  printf 'rule main(sys)\n    xs = [1, 2]\n    i = %s\n    sys.print(xs[i])\nend\n' "$ix" >"$T/ix.hua"; sh "$HS" run "$T/ix.hua" >"$T/o" 2>&1
  grep -Fq 'fault[R803]' "$T/o" || bad "C1 xs[$ix] does not fault R803: $(head -c 100 "$T/o")"
done
printf 'rule main(sys)\n    xs = [1, 2]\n    sys.print(xs[-1])\nend\n' >"$T/neg.hua"; sh "$HS" check "$T/neg.hua" >"$T/o" 2>&1 && bad "C1 xs[-1] is accepted"
grep -Fq 'no counting from the end' "$T/o" || bad "C1 xs[-1] message: $(head -c 100 "$T/o")"
printf 'rule main(sys)\n    [1].add(2)\nend\n' >"$T/lit.hua"; sh "$HS" check "$T/lit.hua" >"$T/o" 2>&1 && bad "C1 [1].add(2) is accepted"
[ $fail -eq 0 ] && echo "PASS fm16"
exit $fail
