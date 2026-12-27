#!/bin/sh
# Reply headers, the final address, a stream's status, no_redirects and with_max_bytes are the same on Windows, Linux and macOS.
# http_reply.hua is its own server; every system must print http_reply.expected. Run alone:
# sh compiler/tests/http_reply/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
unset http_proxy HTTP_PROXY all_proxy ALL_PROXY
D="$ROOT/compiler/tests/http_reply"; T=$(mktemp -d "${TMPDIR:-/tmp}/http_reply.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
sh "$ROOT/hua.sh" build "$D/http_reply.hua" -o "$T/http_reply" >"$T/build.out" 2>&1 || { echo "FAIL http_reply: does not build: $(head -c 500 "$T/build.out")"; exit 1; }
timeout 100 "$T/http_reply" "$T/http_reply" >"$T/out" 2>&1
while IFS= read -r want; do
  n=$((n+1)); grep -Fxq -- "$want" "$T/out" || { echo "FAIL http_reply: wanted [$want], got [$(grep -F -- "${want%%:*}:" "$T/out" | head -n 1)]"; fail=1; }
done <"$D/http_reply.expected"
[ "$(wc -l <"$T/out")" -eq "$n" ] || { echo "FAIL http_reply: $(wc -l <"$T/out") lines, wanted $n"; fail=1; }
[ $fail -eq 0 ] && echo "http_reply: $n checks, 0 failed"
exit $fail
