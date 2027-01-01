#!/bin/sh
# Checks tools/run_suites.sh on stand-in suites, and tools/suites.txt against the suites that exist.
# Run: sh tools/test_run_suites.sh     Prints `PASS run_suites` or one FAIL line per broken check; exit 1 when any failed.
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/run_suites.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
# on GitHub this is set, and the stand-in suites' failures would print as annotations; case 1c sets it itself
unset GITHUB_ACTIONS HUA_STRICT_SKIPS HUA_SKIPS_FILE
fail=0
bad() { echo "FAIL run_suites: $1"; fail=1; }
mk() { mkdir -p "$T/s/$1"; printf '%s\n' "$2" >"$T/s/$1/run.sh"; }
mk first    'echo "PASS first"'
mk broken   'echo "boom: the reason"; exit 3'
mk failline 'echo "FAIL failline: one check"; exit 0'
mk skips    'echo "SKIP skips: no such program"; exit 0'
mk last     'echo "PASS last"'
cat >"$T/list" <<'END'
# a comment, then a blank line

a    -          first      runs first
a    -          broken     exits 3
a    -          failline   prints FAIL and exits 0
a    -          skips      a skip that is allowed
a    -          last       runs after the failures
b    must       skips      a skip that is not allowed
c    -          first      a group that passes
d    -          nosuch     has no run.sh
END
run() { HUA_SUITES_FILE="$T/list" HUA_SUITES_DIR="$T/s" sh tools/run_suites.sh "$@" >"$T/o" 2>&1; rc=$?; }
# 1. a failing suite does not stop the ones after it, and its output is shown
run a
[ $rc -eq 1 ] || bad "group a: exit $rc, want 1"
grep -Eq '^last +[0-9]+s +ok' "$T/o" || bad "group a: \`last\` did not run after the failures: $(tr '\n' '|' <"$T/o")"
grep -Eq '^broken +[0-9]+s +FAILED \(exit 3\)' "$T/o" || bad "group a: no FAILED line for \`broken\`"
grep -Fq '    boom: the reason' "$T/o" || bad "group a: the output of the failing suite is not shown"
grep -Eq '^failline +[0-9]+s +FAILED \(exit 0, but 1 FAIL line' "$T/o" || bad "group a: a FAIL line with exit 0 passed"
grep -Eq '^skips +[0-9]+s +ok, but 1 SKIP line\(s\): SKIP skips: no such program' "$T/o" || bad "group a: the SKIP line is not shown"
grep -Fxq 'SUITES: FAIL (5 run, 2 failed: broken failline)' "$T/o" || bad "group a: summary is \`$(tail -n 1 "$T/o")\`"
# 1b. -j runs suites side by side and reports them in list order; one marked `alone` runs after the others have finished
mk slowa 'sleep 2; echo "PASS slowa"; : >"$MARK.done"'
mk solo  '[ -f "$MARK.done" ] || { echo "FAIL solo: started before the pool finished"; exit 1; }'
printf '%s\n' 'p - slowa x' 'p alone solo x' 'p - broken x' 'p - first x' >"$T/list2"
MARK="$T/mark" HUA_SUITES_FILE="$T/list2" HUA_SUITES_DIR="$T/s" sh tools/run_suites.sh -j 4 p >"$T/o" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fxq 'SUITES: FAIL (4 run, 1 failed: broken)' "$T/o" || bad "-j 4: exit $rc: $(tr '\n' '|' <"$T/o")"
[ "$(awk '/^(slowa|solo|broken|first) /{printf "%s ", $1}' "$T/o")" = "slowa solo broken first " ] || bad "-j 4: lines out of list order: $(tr '\n' '|' <"$T/o")"
run -j 0 a; [ $rc -eq 2 ] || bad "-j 0: exit $rc, want 2"
# 1c. on GitHub a failing suite is also an error annotation, which its public API shows without a sign-in
GITHUB_ACTIONS=true HUA_SUITES_FILE="$T/list" HUA_SUITES_DIR="$T/s" sh tools/run_suites.sh -q a >"$T/o" 2>&1
grep -Fq '::error title=failline::FAIL failline: one check' "$T/o" || bad "no error annotation for a FAIL line: $(tr '\n' '|' <"$T/o")"
# 2. -q hides the output of a failing suite, --log keeps it
run -q --log "$T/log" a
grep -Fq 'boom: the reason' "$T/o" && bad "-q still prints suite output"
grep -Fq 'boom: the reason' "$T/log" || bad "--log lacks the suite output"
# the gate lists what was skipped by reading the log for `SKIP` lines: each reason must be in it once, not again in a header
run -q --log "$T/log2" a
n=$(grep -cE '^SKIP|: SKIP' "$T/log2"); [ "$n" -eq 1 ] || bad "--log names one skip $n times: $(grep -E '^SKIP|: SKIP' "$T/log2" | tr '\n' '|')"
# 3. a `must` suite that skips fails; --allow-skip reports it and passes
run b
[ $rc -eq 1 ] && grep -Eq '^skips +[0-9]+s +FAILED \(it skipped: SKIP skips: no such program\)' "$T/o" || bad "group b: a skipped \`must\` suite passed (exit $rc): $(tr '\n' '|' <"$T/o")"
run --allow-skip b
[ $rc -eq 0 ] && grep -Eq '^skips +[0-9]+s +SKIPPED' "$T/o" && grep -Fxq 'SUITES: PASS (1 run, 0 failed; 1 skipped: skips)' "$T/o" || bad "group b --allow-skip (exit $rc): $(tr '\n' '|' <"$T/o")"
# 3b. with HUA_STRICT_SKIPS a part left out fails, unless skips.txt allows it on this system; so does a program GitHub has and this system lacks
mk quiet 'echo "note quiet: thing is not installed; that check is skipped"; echo "PASS quiet"'
mk plain 'echo "note plain: the picture takes 5 KiB"; echo "PASS plain"'
printf '%s\n' 'q - quiet x' 'n - plain x' >"$T/list3"
case "$(uname -s)" in Darwin) me=macos; other=linux ;; Linux) me=linux; other=macos ;; *) me=windows; other=linux ;; esac
strict() { printf '%s\n' "$1" >"$T/skips"; HUA_STRICT_SKIPS=1 HUA_SKIPS_FILE="$T/skips" HUA_SUITES_FILE="$T/list3" HUA_SUITES_DIR="$T/s" sh tools/run_suites.sh --allow-skip $2 >"$T/o" 2>&1; rc=$?; }
strict "need $me sh" q;                       [ $rc -eq 1 ] && grep -Eq '^quiet .*FAILED \(left out here' "$T/o" || bad "strict: a note about a part left out passed (exit $rc): $(tr '\n' '|' <"$T/o")"
strict "allow $other quiet not installed" q;  [ $rc -eq 1 ] || bad "strict: a line for another system allowed it"
strict "allow $me plain not installed" q;     [ $rc -eq 1 ] || bad "strict: a line for another suite allowed it"
strict "allow $me quiet thing is not installed" q; [ $rc -eq 0 ] || bad "strict: an allowed note failed: $(tr '\n' '|' <"$T/o")"
strict "allow all * not installed" q;         [ $rc -eq 0 ] || bad "strict: \`all *\` did not allow it: $(tr '\n' '|' <"$T/o")"
strict "gap $me quiet thing is not installed" q; [ $rc -eq 0 ] && grep -q 'SKIP quiet: tested on GitHub only: note quiet' "$T/o" || bad "strict: a known gap is not named: $(tr '\n' '|' <"$T/o")"
strict "need $me sh" n;                       [ $rc -eq 0 ] || bad "strict: a note that skips nothing failed: $(tr '\n' '|' <"$T/o")"
strict "need $me no-such-program" n;          [ $rc -eq 1 ] && grep -q 'does not: no-such-program' "$T/o" || bad "strict: a missing program passed: $(tr '\n' '|' <"$T/o")"
printf '%s\n' "allow $me quiet x" >"$T/skips"; HUA_STRICT_SKIPS=1 HUA_SKIPS_FILE="$T/skips" run --allow-skip b
[ $rc -eq 1 ] || bad "strict: --allow-skip let a \`must\` suite skip"
# 4. a passing group exits 0; an unknown group, a suite with no run.sh and an unknown flag are usage errors
run c;        [ $rc -eq 0 ] && grep -Fxq 'SUITES: PASS (1 run, 0 failed)' "$T/o" || bad "group c (exit $rc): $(tr '\n' '|' <"$T/o")"
run nogroup;  [ $rc -eq 2 ] || bad "an unknown group: exit $rc, want 2"
run d;        [ $rc -eq 2 ] || bad "a listed suite with no run.sh: exit $rc, want 2"
run --what a; [ $rc -eq 2 ] || bad "an unknown flag: exit $rc, want 2"
# 5. the real list: every line is well formed and names a suite once, and every suite that exists is listed or named as left out
L=tools/suites.txt
awk '!/^#/ && NF > 0 && (NF < 3 || $2 !~ /^(-|((linux|must|alone),)*(linux|must|alone))$/) { print "FAIL run_suites: bad line in tools/suites.txt: " $0; b = 1 } END { exit b }' "$L" || fail=1
d=$(awk '!/^#/ && NF >= 3 { print $3 }' "$L" | sort | uniq -d | tr '\n' ' '); [ -z "$d" ] || bad "listed twice in $L: $d"
for f in compiler/tests/*/run.sh; do
  s=$(basename "$(dirname "$f")")
  awk -v s="$s" '!/^#/ && $3 == s { f = 1 } END { exit f ? 0 : 1 }' "$L" && continue
  grep -Eq "^# Not listed.*[ ,:(]$s([ ,.)]|\$)" "$L" || bad "compiler/tests/$s/run.sh is in no group of $L and not named on a \`# Not listed\` line"
done
# 6. Windows: every run.ps1 is named in tools/run_winsuites.ps1, or on its `# Not listed` line
for f in compiler/tests/*/run.ps1; do
  s=$(basename "$(dirname "$f")")
  grep -Eq "\"$s\"|^# Not listed.*[ ,:(]$s([ ,.)]|\$)" tools/run_winsuites.ps1 || bad "compiler/tests/$s/run.ps1 is not run by tools/run_winsuites.ps1"
done
# 7. GitHub's Mac has no `timeout`. A script that calls it defines a shell function of that name there, which works only where the
# shell itself starts the command: not after `env`, `exec`, `xargs`, `nohup` or a variable, not inside `sh -c "..."`, and after
# VAR=x the variable stays set. So: no_stand_in names a script that calls `timeout` without the function, bad_call the lines where
# `timeout` is not the first word of a command (write `timeout N env VAR=x program`).
CALL='timeout +(-[-a-zA-Z]|[0-9]+([^0-9>]|$)|"?\$)'
no_stand_in() { for f in "$@"; do grep -vE '^ *#|^command -v timeout ' "$f" | grep -qE "(^|[^A-Za-z0-9_])$CALL" && ! grep -qE '^command -v timeout .*\|\| timeout\(\)' "$f" && echo "$f"; done; }
bad_call() {   # what may stand before it is taken away first; any other call left over is wrong
  for f in "$@"; do
    sed -E -e '/^ *#/d' -e '/^command -v timeout /d' -e ':a' -e "s/(^|[;&|({\`]|(^|[ ;&|({])(then|do|else|if|elif|while|until|!) )( *)$CALL/\1 TIMEOUT \5/" -e 'ta' "$f" | grep -E "(^|[^A-Za-z0-9_])$CALL" | sed "s|^|$f: |"
  done
}
i=0
while IFS= read -r l; do   # each of these must be found
  i=$((i + 1)); printf '%s\n' "$l" >"$T/call$i"; [ -n "$(bad_call "$T/call$i")" ] || bad "the timeout check misses: $l"
done <<'END'
env $v timeout 300 sh x
  env -u XDG HOME="$T/home" timeout 60 "$T/p" draw
n=$((n+1)); env A=1 timeout "$S" p
A=1 timeout 5 p
out=$(A="b c" timeout 5 p)
exec timeout 5 p
nohup timeout 5 p &
ls | xargs -n 1 timeout 5 p
$TE R="$PR" timeout 300 ./hua.sh
sh -c "timeout 5 p"
sh -c 'cd x; exec timeout 5 p'
timeout 5 a; env timeout -s INT 5 b
END
while IFS= read -r l; do   # and none of these
  printf '%s\n' "$l" >"$T/call"; [ -z "$(bad_call "$T/call")" ] || bad "the timeout check refuses: $l"
done <<'END'
timeout 60 env A=1 "$T/p" x
  n=$((n+1)); timeout --preserve-status -s INT 1 "$T/p" >"$T/o" 2>&1
o=$(timeout 90 p); (cd x && timeout 30 "$T/p") | timeout 3 q
if timeout 180 cc x; then timeout 5 a; else ! timeout "$S" b; fi
run() { timeout 60 "$T/p" "$@"; }
has run_timeout timeout "x" timeout.out
TO=$(command -v timeout 2>/dev/null)
# env A=1 timeout 5 p
END
[ -n "$(no_stand_in "$T/call1")" ] || bad "a script without the stand-in is not found"
set -- $(ls compiler/tests/*/*.sh tools/*.sh tools/proof/*.sh | grep -v '^tools/test_run_suites.sh$')
e=$(no_stand_in "$@"); [ -z "$e" ] || bad "these call \`timeout\` and do not define it for a Mac without one: $e"
e=$(bad_call "$@"); [ -z "$e" ] || bad "a shell function cannot be called like this, so it fails on a Mac without \`timeout\`: $e"
sh tools/run_suites.sh --list >"$T/names" 2>"$T/e" || bad "--list on the real list: $(tr '\n' '|' <"$T/e")"
[ $fail -eq 0 ] && echo "PASS run_suites"
exit $fail
