#!/bin/sh
# client.read_bytes and runner.read_bytes for real (C22). Run alone: sh compiler/tests/read_bytes/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
D=compiler/tests/read_bytes; T=$(mktemp -d "${TMPDIR:-/tmp}/read_bytes.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
printf '#!/bin/sh\nexec cc -fsanitize=address,undefined -g "$@"\n' >"$T/cc_san"; chmod +x "$T/cc_san"
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"
for how in plain san; do
  CCN=${HUA_CC:-cc}; [ $how = san ] && CCN="$T/cc_san"
  HUA_CC="$CCN" sh hua.sh build $D/live.hua -o "$T/$how" >"$T/o" 2>&1 || { echo "FAIL read_bytes: live.hua does not build ($how): $(tail -5 "$T/o")"; exit 1; }
  timeout 60 env ASAN_OPTIONS="$OPTS" "$T/$how" $how >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && [ "$(grep -c '^ok ' "$T/o")" -eq 6 ] && ! grep -Eq '^FAIL|Sanitizer|runtime error' "$T/o" || { echo "FAIL read_bytes ($how, status $rc): $(tr '\n' '|' <"$T/o" | head -c 900)"; fail=1; }
done
[ $fail = 0 ] && echo "PASS read_bytes"
exit $fail
