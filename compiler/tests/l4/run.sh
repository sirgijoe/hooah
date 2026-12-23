#!/bin/sh
# Fixes for known bugs (Dec 2026): one part per bug. Run alone: sh compiler/tests/l4/run.sh. Windows twin: run.ps1.
# Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/l4"; T=$(mktemp -d "${TMPDIR:-/tmp}/l4.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL l4: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }
build() { sh "$HS" build "$D/$1.hua" -o "$T/$1" >"$T/build.out" 2>&1 || { bad "$1.hua does not build: $(head -c 500 "$T/build.out")"; return 1; }; }

# ---- files.zip takes regular files only
mkdir -p "$T/zf"
if build zip_folder; then
  P=""; if mkfifo "$T/zf/p" 2>/dev/null; then P=p; fi
  (cd "$T/zf" && timeout 30 "$T/zip_folder" $P) >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] || bad "zip of a folder: exit $rc"
  has "$T/o" "failed d: it is a folder, not a file" "zip of a folder"
  has "$T/o" "left a zip: false" "zip of a folder"
  [ -z "$P" ] || has "$T/o" "failed p: it is not a regular file" "zip of a named pipe"
fi

# ---- files.zip says why it refuses a name
sh "$HS" test "$D/zip_names.hua" >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 0 ] || bad "zip_names.hua examples: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"

# ---- httpd: a partly received request must not make step stop waiting
HUA_PLUGIN_ROOT="$ROOT/plugins" timeout 120 sh "$HS" run "$ROOT/plugins/httpd/tests/idle.hua" >"$T/o" 2>&1; rc=$?
if grep -q '^SKIP' "$T/o"; then echo "skip httpd idle (no sockets)"; else
  n=$((n+1)); [ $rc -eq 0 ] || bad "httpd idle.hua: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
  has "$T/o" "idle turns waited: true" "a partly received request"
  has "$T/o" "request completed: 1" "the rest of the request arrives"
fi

[ $fail -eq 0 ] && echo "l4: ok ($n checks)"
exit $fail
