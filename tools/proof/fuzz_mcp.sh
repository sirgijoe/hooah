#!/bin/sh
# Fuzz the in-process `hua mcp` read/check tools with N mutated inputs in one long-lived session.
# Usage: sh tools/proof/fuzz_mcp.sh [N] [SEED]   (default N=2000, SEED=1)
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
cd "$ROOT" || exit 1
N=${1:-2000}; SEED=${2:-1}
H=${HUA_BIN:-$ROOT/bin/hua}
[ -x "$H" ] || { echo "fuzz_mcp: missing $H (run bootstrap.sh first)"; exit 1; }
W="$ROOT/build/fuzz-mcp-work"
rm -rf "$W" && mkdir -p "$W" || exit 1
trap 'rm -rf "$W"' EXIT

grep -E '^(pass|probe)[[:space:]]' compiler/tests/MANIFEST.txt | tr -d '\r' | awk '{print $2}' |
  while read -r f; do [ -f "$f" ] && echo "$f"; done >"$W/sources.txt"
NSRC=$(wc -l <"$W/sources.txt" | tr -d ' ')
[ "$NSRC" -gt 0 ] || { echo "fuzz_mcp: FAIL no fixtures to mutate"; exit 1; }

awk -v n="$N" -v seed="$SEED" -v list="$W/sources.txt" -v wdir="$W" '
BEGIN {
  srand(seed * 100003 + 7)
  ns = 0
  while ((getline f < list) > 0) S[++ns] = f
  close(list)
  id = 0
  for (i = 1; i <= n; i++) {
    src = S[int(rand() * ns) + 1]
    nl = 0
    while ((getline ln < src) > 0) L[++nl] = ln
    close(src)
    T = ""
    for (k = 1; k <= nl; k++) T = (k == 1) ? L[k] : T "\n" L[k]
    ops = 1 + int(rand() * 3)
    for (o = 0; o < ops && length(T) > 0; o++) {
      op = int(rand() * 4)
      len = length(T)
      if (op == 0) {
        p = 1 + int(rand() * len)
        T = substr(T, 1, p - 1) sprintf("%c", 32 + int(rand() * 95)) substr(T, p + 1)
      } else if (op == 1) {
        m = split(T, A, "\n"); r = 1 + int(rand() * m); T = ""; first = 1
        for (k = 1; k <= m; k++) if (k != r) { T = first ? A[k] : T "\n" A[k]; first = 0 }
      } else if (op == 2) {
        T = substr(T, 1, 1 + int(rand() * len))
      } else {
        m = split(T, A, "\n"); r = 1 + int(rand() * m)
        w = split(A[r], X, " ")
        if (w >= 2) {
          a = 1 + int(rand() * w); b = 1 + int(rand() * w)
          t = X[a]; X[a] = X[b]; X[b] = t
          s = X[1]; for (k = 2; k <= w; k++) s = s " " X[k]
          A[r] = s
        }
        T = A[1]; for (k = 2; k <= m; k++) T = T "\n" A[k]
      }
    }
    sdir = sprintf("d%d", i)
    system("mkdir -p \"" wdir "/" sdir "\"")
    fn = sdir "/m.hua"
    out = wdir "/" fn
    printf "%s\n", T > out
    close(out)
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_outline\",\"arguments\":{\"file\":\"%s\"}}}\n", ++id, fn
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_deps\",\"arguments\":{\"file\":\"%s\"}}}\n", ++id, fn
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_context\",\"arguments\":{\"file\":\"%s\",\"name\":\"main\"}}}\n", ++id, fn
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_impact\",\"arguments\":{\"entry\":\"%s\",\"name\":\"main\"}}}\n", ++id, fn
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_slice\",\"arguments\":{\"file\":\"%s\",\"rules\":[\"main\"]}}}\n", ++id, fn
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_search\",\"arguments\":{\"word\":\"rule\",\"folder\":\"%s\"}}}\n", ++id, sdir
    printf "{\"jsonrpc\":\"2.0\",\"id\":%d,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_check\",\"arguments\":{\"file\":\"%s\"}}}\n", ++id, fn
  }
}' >"$W/in.jsonl"

WANT=$(wc -l <"$W/in.jsonl" | tr -d ' ')
[ "$WANT" -gt 0 ] || { echo "fuzz_mcp: FAIL no requests generated"; exit 1; }
"$H" mcp --root "$W" <"$W/in.jsonl" >"$W/out.jsonl" 2>"$W/err.log"
RC=$?
GOT=$(wc -l <"$W/out.jsonl" | tr -d ' ')
ERRB=$(wc -c <"$W/err.log" | tr -d ' ')
if [ "$RC" -ne 0 ] || [ "$GOT" -ne "$WANT" ] || [ "$ERRB" -ne 0 ]; then
  echo "fuzz_mcp: FAIL rc=$RC got=$GOT want=$WANT err_bytes=$ERRB"
  head -n 20 "$W/err.log"
  exit 1
fi
echo "fuzz_mcp: PASS $N mutants ($GOT calls, 0 faults)"
