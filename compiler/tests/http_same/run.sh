#!/bin/sh
# The http client keeps the same rules on Windows, Linux and macOS: no header added by a header, no credentials to another host, no cut-off
# body taken for a whole one. http_same.hua is its own server; every system must print http_same.expected. Run alone:
# sh compiler/tests/http_same/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
unset http_proxy HTTP_PROXY all_proxy ALL_PROXY
D="$ROOT/compiler/tests/http_same"; T=$(mktemp -d "${TMPDIR:-/tmp}/http_same.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
sh "$ROOT/hua.sh" build "$D/http_same.hua" -o "$T/http_same" >"$T/build.out" 2>&1 || { echo "FAIL http_same: does not build: $(head -c 500 "$T/build.out")"; exit 1; }
timeout 100 "$T/http_same" "$T/http_same" >"$T/out" 2>&1
while IFS= read -r want; do
  n=$((n+1)); grep -Fxq -- "$want" "$T/out" || { echo "FAIL http_same: wanted [$want], got [$(grep -F -- "${want%%:*}:" "$T/out" | head -n 1)]"; fail=1; }
done <"$D/http_same.expected"
[ "$(wc -l <"$T/out")" -eq "$n" ] || { echo "FAIL http_same: $(wc -l <"$T/out") lines, wanted $n"; fail=1; }
[ $fail -eq 0 ] && echo "http_same: $n checks, 0 failed"
exit $fail
