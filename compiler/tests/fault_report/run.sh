#!/bin/sh
# A fault leaves a report (message, call stack, time) in the file the user set (HUA_FAULT_FILE) or the program chose
# (files.fault_report), and in no file the program's capability does not reach.
# Run alone: sh compiler/tests/fault_report/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/fault_report; T=$(mktemp -d "${TMPDIR:-/tmp}/fault_report.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
unset HUA_FAULT_FILE
bad() { echo "FAIL fault_report: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" 2>/dev/null || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" 2>/dev/null | head -c 500)"; }
none() { n=$((n+1)); [ ! -e "$1" ] || bad "$2: $1 was made"; }
exits() { n=$((n+1)); [ "$1" -eq "$2" ] || bad "$3: exit $1, want $2: $(tr '\n' '|' <"$T/o" | head -c 500)"; }

for f in env prog deep tail refused quiet; do
  sh "$HS" build $D/$f.hua -o "$T/$f" >"$T/o" 2>&1 || bad "build $f: $(tr '\n' '|' <"$T/o" | head -c 500)"
done

# nothing set: stderr only
"$T/env" >"$T/o" 2>&1; exits $? 1 "no setting"; has "$T/o" "fault[R803]" "no setting"

# the user's setting, appended to on each fault
HUA_FAULT_FILE="$T/user.txt" "$T/env" >"$T/o" 2>&1; exits $? 1 "HUA_FAULT_FILE"
has "$T/o" "fault[R803]" "stderr keeps the fault"
has "$T/user.txt" "fault[R803]: " "user file: message"
has "$T/user.txt" "in pick (line " "user file: call stack"
n=$((n+1)); grep -Eq '^time: 20[0-9][0-9]-[01][0-9]-[0-3][0-9]T[0-2][0-9]:[0-5][0-9]:[0-6][0-9]Z$' "$T/user.txt" || bad "user file: time: $(tr '\n' '|' <"$T/user.txt")"
HUA_FAULT_FILE="$T/user.txt" "$T/env" >"$T/o" 2>&1
n=$((n+1)); [ "$(grep -c '^hooah fault report$' "$T/user.txt")" = 2 ] || bad "user file: two reports, got: $(tr '\n' '|' <"$T/user.txt")"
HUA_FAULT_FILE="$T/no/such/folder.txt" "$T/env" >"$T/o" 2>&1; exits $? 1 "unwritable setting"; has "$T/o" "fault[R803]" "unwritable setting"

# the program's choice
mkdir "$T/d"; "$T/prog" "$T/d" >"$T/o" 2>&1; exits $? 1 "program's file"
has "$T/d/crash.txt" "fault[R803]: " "program's file: message"
has "$T/d/crash.txt" "in pick (line " "program's file: call stack"
has "$T/d/crash.txt" "time: 20" "program's file: time"
mkdir "$T/b"; HUA_FAULT_FILE="$T/both.txt" "$T/prog" "$T/b" >"$T/o" 2>&1
has "$T/both.txt" "fault[R803]" "both: the user's"; has "$T/b/crash.txt" "fault[R803]" "both: the program's"

# recursion faults
for f in deep tail; do
  "$T/$f" "$T/$f.txt" >"$T/o" 2>&1; exits $? 1 "$f"
  has "$T/$f.txt" "fault[R815]: recursion too deep" "$f: message"
  has "$T/$f.txt" "  in " "$f: call stack"
done

# refused: outside the folder, through a link (a read-only fs.Read has no such method)
mkdir "$T/r"; ln -s "$T/target.txt" "$T/r/link.txt"
"$T/refused" "$T/r" >"$T/o" 2>&1; exits $? 1 "refused"
n=$((n+1)); [ "$(grep -c '^refused$' "$T/o")" = 2 ] || bad "refused: want 2 refusals: $(tr '\n' '|' <"$T/o")"
none "$T/outside.txt" "outside the folder"; none "$T/target.txt" "through a link"

# a link put in place after the call is checked again at the fault
cat >"$T/swap.hua" <<'HUA'
rule main(sys) fails fs.Error
    dir = sys.files.within(sys.args[0])
    dir.fault_report("crash.txt")?
    sys.print("ready")
    _ = sys.read_line()
    xs = [1]
    sys.print(Text(xs[5]))
    Pass(Nothing)
end
HUA
sh "$HS" build "$T/swap.hua" -o "$T/swap" >"$T/o" 2>&1 || bad "build swap: $(cat "$T/o")"
mkdir "$T/s"; mkfifo "$T/in"
"$T/swap" "$T/s" <"$T/in" >"$T/o" 2>&1 & pid=$!
exec 3>"$T/in"
i=0; while [ $i -lt 100 ] && ! grep -q ready "$T/o"; do sleep 0.1; i=$((i+1)); done
rm -f "$T/s/crash.txt"; ln -s "$T/swapped.txt" "$T/s/crash.txt"
echo go >&3; exec 3>&-; wait $pid; exits $? 1 "swapped link"
has "$T/o" "fault[R803]" "swapped link"; none "$T/swapped.txt" "a link swapped in"

# no fault: the file is there and empty; a fault under `hua test` writes no report
"$T/quiet" "$T/quiet.txt" >"$T/o" 2>&1; exits $? 0 "no fault"
n=$((n+1)); [ -f "$T/quiet.txt" ] && [ ! -s "$T/quiet.txt" ] || bad "no fault: want an empty file"
HUA_FAULT_FILE="$T/test.txt" sh "$HS" test $D/quiet.hua >"$T/o" 2>&1; has "$T/o" "2 examples: 1 passed, 1 failed" "hua test"; none "$T/test.txt" "a fault under hua test"

[ $fail -eq 0 ] && echo "fault_report: $n checks passed"
exit $fail
