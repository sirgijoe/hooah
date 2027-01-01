#!/bin/sh
# Looks through the commits that are about to be pushed for things that must not become public.
# Usage: sh tools/check_outgoing.sh [<range>]        default range: origin/main..HEAD
# It blocks: co-author and session trailers in a message, private key blocks, and every pattern of the file HUA_PRIVATE_PATTERNS
# names (one extended regular expression a line, `#` starts a comment, upper and lower case alike). Keep that file outside the
# repository: it holds your host names, user names and the names of documents that stay private. Patterns are matched against
# commit messages, added lines and the names of added files.
# Exit 0: nothing found. 1: something found (one BLOCKED line each). 2: usage error.
RANGE=${1:-origin/main..HEAD}
git rev-list "$RANGE" >/dev/null 2>&1 || { echo "check_outgoing: not a commit range: $RANGE" >&2; exit 2; }
if [ -n "$HUA_PRIVATE_PATTERNS" ] && [ ! -f "$HUA_PRIVATE_PATTERNS" ]; then
  echo "check_outgoing: HUA_PRIVATE_PATTERNS names a missing file: $HUA_PRIVATE_PATTERNS" >&2; exit 2
fi
T=$(mktemp -d "${TMPDIR:-/tmp}/outgoing.XXXXXX") || exit 2
trap 'rm -rf "$T"' EXIT
: >"$T/patterns"
# both sides are lowercased instead of `grep -i`, which aborts on a pattern file in Git Bash
lower() { tr -d '\r' <"$1" | tr 'A-Z' 'a-z'; }
[ -n "$HUA_PRIVATE_PATTERNS" ] && lower "$HUA_PRIVATE_PATTERNS" | grep -v '^[[:space:]]*\(#\|$\)' >"$T/patterns"
found=0
block() { echo "BLOCKED $1"; found=1; }
n=0
for c in $(git rev-list --reverse "$RANGE"); do
  n=$((n + 1)); s=$(git rev-parse --short "$c")
  git log -1 --format=%B "$c" >"$T/msg"
  # each commit by itself, so a string added and removed again inside the range is still found: it would be pushed in the history
  git show --format= --no-color --no-ext-diff --unified=0 "$c" | grep '^+' | grep -v '^+++ ' >"$T/added"
  git show --format= --name-only --diff-filter=ACR "$c" >"$T/names"
  lower "$T/msg" | grep -qE '^(co-authored-by|claude-session):' && block "$s: a co-author or session trailer in the message"
  grep -qE -e '-----BEGIN [A-Z ]*PRIVATE KEY-----' "$T/added" && [ -z "$(grep -xF 'tools/test_check_outgoing.sh' "$T/names")" ] && block "$s: a private key in an added line"
  if [ -s "$T/patterns" ]; then
    for where in msg added names; do
      lower "$T/$where" >"$T/low"
      hit=$(grep -m 1 -E -f "$T/patterns" "$T/low"); rc=$?
      [ $rc -le 1 ] || { echo "check_outgoing: grep failed (exit $rc); nothing was checked. Is a pattern in HUA_PRIVATE_PATTERNS broken?" >&2; exit 2; }
      [ $rc -eq 0 ] && block "$s: a private pattern in the $where: $(printf '%s' "$hit" | cut -c1-120)"
    done
  fi
done
[ $found -eq 0 ] || { echo "OUTGOING: FAIL"; exit 1; }
[ $n -eq 1 ] && echo "OUTGOING: PASS (1 commit)" || echo "OUTGOING: PASS ($n commits)"
