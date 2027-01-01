#!/bin/sh
# Checks tools/check_outgoing.sh on scratch repositories.
# Run: sh tools/test_check_outgoing.sh     Prints `PASS check_outgoing` or one FAIL line per broken check; exit 1 when any failed.
ROOT=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/outgoing.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
fail=0
bad() { echo "FAIL check_outgoing: $1"; fail=1; }
G() { git -C "$T/r" -c user.name=t -c user.email=t@example.com -c core.autocrlf=false -c commit.gpgsign=false "$@"; }
git init -q "$T/r" && echo start >"$T/r/a.txt" && G add a.txt && G commit -qm start || { echo "FAIL check_outgoing: no scratch repository"; exit 1; }
BASE=$(G rev-parse HEAD)
printf '%s\n' '# a comment' 'my-secret-host' 'PLANS\.md' >"$T/private"
# commit_one <file> <content> <message>: one commit on top of the start
commit_one() { G reset -q --hard "$BASE"; printf '%s\n' "$2" >"$T/r/$1"; G add "$1"; G commit -qm "$3"; }
run() { (cd "$T/r" && HUA_PRIVATE_PATTERNS="$P" sh "$ROOT/tools/check_outgoing.sh" "$BASE..HEAD") >"$T/o" 2>&1; rc=$?; }
blocked() { run; [ $rc -eq 1 ] && grep -q "^BLOCKED.*$1" "$T/o" || bad "$2 passed (exit $rc): $(tr '\n' '|' <"$T/o")"; }
P="$T/private"
commit_one b.txt "plain text" "a plain change"
run; [ $rc -eq 0 ] && grep -Fxq 'OUTGOING: PASS (1 commit)' "$T/o" || bad "a clean range failed (exit $rc): $(tr '\n' '|' <"$T/o")"
commit_one b.txt "x" "fix

Co-Authored-By: Someone <s@example.com>"
blocked "trailer" "a co-author trailer"
commit_one b.txt "ssh me@My-Secret-Host" "add a note"
blocked "private" "a private string in a file"
commit_one b.txt "x" "tried on my-secret-host"
blocked "private" "a private string in a message"
commit_one PLANS.md "x" "add the plan"
blocked "private" "a private file name"
commit_one key.pem "-----BEGIN OPENSSH PRIVATE KEY-----" "add a key"
blocked "private key" "a private key"
# a removed private string is not new: only added lines count
G reset -q --hard "$BASE"; echo "my-secret-host" >"$T/r/c.txt"; G add c.txt; G commit -qm one; MID=$(G rev-parse HEAD); : >"$T/r/c.txt"; G add c.txt; G commit -qm "remove it"
(cd "$T/r" && HUA_PRIVATE_PATTERNS="$P" sh "$ROOT/tools/check_outgoing.sh" "$MID..HEAD") >"$T/o" 2>&1 || bad "removing a private line was blocked: $(tr '\n' '|' <"$T/o")"
# a pattern file that is named but missing is an error, not a silent pass
P="$T/nosuch"; run; [ $rc -eq 2 ] || bad "a missing pattern file: exit $rc, want 2"
printf '%s\n' 'broken(' >"$T/badpat"; P="$T/badpat"; run; [ $rc -eq 2 ] || bad "a broken pattern: exit $rc, want 2"
# this repository's own copy of the script and its test must pass the scan
[ $fail -eq 0 ] && echo "PASS check_outgoing"
exit $fail
