#!/bin/sh
# Group 10 (Dec 2026): discoverability. `hua help` / `--help` / `fm --tools` print one list of every command with its flags (the `commands` chunk of
# docs/FM.md), checked against the dispatcher and the usage texts so it cannot drift; topic aliases (fails, errors, optional, option -> result);
# manual lines agents asked for (each fact is run in facts.hua); `patch <file> --delete <rule> --root <dir>` and the MCP delete path.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; H="$ROOT/bin/hua"; D=compiler/tests/discover10; T=$(mktemp -d "${TMPDIR:-/tmp}/discover10.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL discover10: $1"; fail=1; }
# T1 `fm --tools` prints the command list; `--topic tools` starts with the same list, then the tool details
"$H" fm --tools >"$T/tools" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'hua rename' "$T/tools" && ! grep -Fq 'Source tools' "$T/tools" || bad "T1 fm --tools (rc $rc): $(head -c 200 "$T/tools")"
"$H" fm --topic commands 2>&1 | sed 1d >"$T/cmds"; cmp -s "$T/tools" "$T/cmds" || bad "T1 fm --tools differs from fm --topic commands (without its section line)"
"$H" fm --topic tools 2>&1 | sed 1d >"$T/tt"; head -c "$(wc -c <"$T/cmds")" "$T/tt" | cmp -s - "$T/cmds" && grep -Fq 'Source tools' "$T/tt" || bad "T1 fm --topic tools should start with the command list"
# T2 drift: every command the dispatcher knows (HUA_COMMANDS) has a line `hua <cmd>`; every flag in a `usage: hua <cmd>` or unknown-flag list is on that command's line
cmds=$(sed -n 's/^HUA_COMMANDS = \[\(.*\)\]$/\1/p' compiler/src/main.hua | tr -d '", ' | tr ',' ' '); cmds=$(sed -n 's/^HUA_COMMANDS = \[\(.*\)\]$/\1/p' compiler/src/main.hua | tr -d '"' | tr ',' '\n' | tr -d ' ')
[ -n "$cmds" ] || bad "T2 cannot read HUA_COMMANDS"
for c in $cmds; do grep -Eq "hua $c([^a-z_]|\$)|hua [a-z|]*\\b$c\\b" "$T/tools" || bad "T2 command \`$c\` is missing from fm --tools"; done
grep -o '"usage: hua [a-z]*[^"]*"\|"hua [a-z]*: unknown flag[^]]*\]' compiler/src/main.hua | grep -v 'stage-' | while IFS= read -r ln; do
  c=$(printf '%s' "$ln" | sed 's/^"usage: hua \([a-z]*\).*/\1/; s/^"hua \([a-z]*\):.*/\1/')
  for fl in $(printf '%s' "$ln" | grep -o -- '--[a-z][a-z-]*' | sort -u); do
    grep -F "hua $c" "$T/tools" | grep -Fq -- "$fl" || echo "T2 flag $fl of \`hua $c\` is missing from fm --tools"
  done
done >"$T/drift"
[ -s "$T/drift" ] && bad "$(sort -u "$T/drift" | tr '\n' '|')"
# B5: the same for the flag table usage and hints are built from (rule _flags in main.hua)
sed -n '/^rule _flags(/,/^end/p' compiler/src/main.hua | grep '=> return \[' >"$T/table"
[ -s "$T/table" ] || bad "T2 cannot read the flag table"
while IFS= read -r ln; do
  lhs=${ln%%=>*}
  for c in $(printf '%s' "$lhs" | tr -d '",'); do
    for fl in $(printf '%s' "${ln#*=>}" | grep -o -- '--[a-z][a-z-]*' | sort -u); do
      grep -F "hua $c" "$T/tools" | grep -Fq -- "$fl" || echo "T2 table flag $fl of \`hua $c\` is missing from fm --tools"
    done
  done
done <"$T/table" >"$T/drift2"
[ -s "$T/drift2" ] && bad "$(sort -u "$T/drift2" | tr '\n' '|')"
for fl in --timings --allow-slow --fuzz '-o ' '-v' '-- args'; do grep -E 'hua (test|run|build|check)' "$T/tools" | grep -Fq -- "$fl" || bad "T2 hua.sh flag $fl missing from fm --tools"; done
# T3 `hua help`, `hua --help`, `hua -h` print the same list (bin/hua and hua.sh), exit 0; the hua.sh usage line names the source tools
for w in help --help -h; do
  "$H" $w >"$T/h1" 2>&1; r1=$?; sh "$HS" $w >"$T/h2" 2>&1; r2=$?
  [ $r1 -eq 0 ] && [ $r2 -eq 0 ] && cmp -s "$T/h1" "$T/tools" && cmp -s "$T/h2" "$T/tools" || bad "T3 hua $w (rc $r1/$r2): $(head -c 120 "$T/h1" | tr '\n' '|') / $(head -c 120 "$T/h2" | tr '\n' '|')"
done
sh "$HS" >"$T/u" 2>&1; for w in rename search deps slice outline context impact fm help; do grep -Fq "$w" "$T/u" || bad "T3 hua.sh usage lacks $w"; done
# T4 topic aliases print the `result` topic and are listed by fm --list; the result topic explains Pass/Fail/Hold/Absent, ?, .or, .or_err, .ok_or
"$H" fm --topic result >"$T/res" 2>&1
for a in fails errors optional option; do
  "$H" fm --topic "$a" >"$T/al" 2>&1 && cmp -s "$T/al" "$T/res" || bad "T4 fm --topic $a is not the result topic: $(head -c 120 "$T/al")"
done
"$H" fm --list >"$T/ls" 2>&1; for a in fails errors optional option commands; do grep -Eq "^$a [0-9]+( |\$)" "$T/ls" || bad "T4 fm --list lacks $a"; done
for w in 'Pass(' 'Fail(' 'Hold(' 'Absent' '?' '.or(' '.or_err(' '.ok_or('; do grep -Fq -- "$w" "$T/res" || bad "T4 result topic lacks $w"; done
"$H" fm --topic fails,json >/dev/null 2>&1 || bad "T4 an alias inside a topic list"
# T5 manual lines (one short line each, facts run in facts.hua)
"$H" fm --topic core_notes >"$T/cn" 2>&1; "$H" fm --topic text >"$T/tx" 2>&1; "$H" fm --topic sorting >"$T/so" 2>&1; "$H" fm --topic when >"$T/wh" 2>&1
grep -Fq '`.pop()` -> `T?`' "$T/cn" || bad "T5 core_notes: .pop() -> T?"
grep -Fq 'on overflow' "$T/cn" || bad "T5 core_notes: Int(s) overflow"
grep -Fq '`== Pass(v)`' "$T/cn" || bad "T5 core_notes: short >> form of a fails rule"
grep -Fq 'escapes' "$T/tx" && grep -Fq 'drops empty pieces' "$T/tx" && grep -Fq 'no `pad_end`' "$T/tx" || bad "T5 text topic: escapes / words(seps) / pad"
grep -Fq 'two keys' "$T/so" || bad "T5 sorting topic: two keys"
grep -Fq 'return' "$T/wh" && grep -Fq 'multi-line arm' "$T/wh" || bad "T5 when topic: return in an arm / multi-line arm"
"$HS" test "$D/facts.hua" >"$T/f" 2>&1 || bad "T5 facts.hua: $(tr '\n' '|' <"$T/f")"
"$HS" check "$D/arm_no_arrow.hua" >"$T/f" 2>&1 && bad "T5 arm without => accepted"
# T6 the brief points at the command list and stays under the gate
"$H" fm --brief >"$T/b" 2>&1; sz=$(wc -c <"$T/b"); [ "$sz" -le 2400 ] && grep -Fq '`hua help`' "$T/b" || bad "T6 brief $sz bytes or no hua help pointer"
# T7 patch --delete takes --root: inside the root it deletes, outside it refuses and writes nothing
mkdir -p "$T/r/in" "$T/r/out"; printf '>> a(1) == 1\nrule a(x Int) Int\n    x\nend\n\n>> b(1) == 1\nrule b(x Int) Int\n    x\nend\n' >"$T/r/in/m.hua"; cp "$T/r/in/m.hua" "$T/r/out/m.hua"
"$H" patch "$T/r/in/m.hua" --delete b --root "$T/r/in" >"$T/o" 2>&1; rc=$?; [ $rc -eq 0 ] && ! grep -q 'rule b' "$T/r/in/m.hua" || bad "T7 delete with --root (rc $rc): $(cat "$T/o")"
"$H" patch "$T/r/out/m.hua" --delete b --root "$T/r/in" >"$T/o" 2>&1; rc=$?; [ $rc -eq 1 ] && grep -q 'outside allowed root' "$T/o" && grep -q 'rule b' "$T/r/out/m.hua" || bad "T7 delete outside --root (rc $rc): $(cat "$T/o")"
"$H" patch "$T/r/in/m.hua" --delete a --root >"$T/o" 2>&1; [ $? -eq 2 ] || bad "T7 --root without a folder should be a usage error"
grep -Fq '"--delete", del_name, "--root"' compiler/src/mcp.hua || bad "T7 the MCP delete path does not pass --root"
[ $fail -eq 0 ] && echo "discover10: all checks passed"
exit $fail
