#!/bin/sh
# Parser and checker fuzz (finish plan E3, X6): N mutants of the manifest's pass and probe fixtures, each run through `hua.sh check`.
# Usage: sh tools/proof/fuzz_parse.sh [N] [SEED]   (default N=2000, SEED=1; the same pair gives the same mutants)
# Mutations: byte flips, line deletes, truncation, token swaps (1 to 3 per mutant). Exit 0 or 1 is normal; a signal, another exit code or no exit within 10 s fails.
# Failing inputs are kept in build/fuzz-crashes/. Prints one summary line; the log is build/proof/fuzz.log.
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
cd "$ROOT" || exit 1
N=${1:-2000}; SEED=${2:-1}
case $N in ''|*[!0-9]*) echo "fuzz_parse: N must be a number" >&2; exit 2 ;; esac
case $SEED in ''|*[!0-9]*) echo "fuzz_parse: SEED must be a number" >&2; exit 2 ;; esac
D=build/proof; W=build/fuzz-work; CR=build/fuzz-crashes; LOG=$D/fuzz.log
rm -rf "$W"; mkdir -p "$W" "$CR" || exit 1; : >"$LOG"

grep -E '^(pass|probe)[[:space:]]' compiler/tests/MANIFEST.txt | tr -d '\r' | awk '{print $2}' |
  while read -r f; do [ -f "$f" ] && echo "$f"; done >"$W/sources.txt"
NSRC=$(wc -l <"$W/sources.txt" | tr -d ' ')
[ "$NSRC" -gt 0 ] || { echo "fuzz_parse: FAIL no fixtures to mutate"; exit 1; }
TO=$(command -v timeout 2>/dev/null)

# The mutator: picks a source file and writes one mutant to out; prints the source path. Only bytes 1 to 255 are written.
MUT=$(cat <<'AWK'
BEGIN {
  srand(seed * 100003 + i)
  ns = 0
  while ((getline f < list) > 0) S[++ns] = f
  close(list)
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
      T = substr(T, 1, p - 1) sprintf("%c", 1 + int(rand() * 255)) substr(T, p + 1)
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
  printf "%s\n", T > out
  close(out)
  print src
}
AWK
)

acc=0; rej=0; bad=0; hang=0; i=1
keep() { n=$CR/seed$SEED-$1-$(basename "$2"); cp "$W/case.hua" "$n" && cp "$W/err.txt" "$n.err.txt"; echo "exit $3 on mutant $1 of $2 -> $n" >>"$LOG"; }
export HUA_PLUGIN_ROOT="$W/no-plugins"
while [ "$i" -le "$N" ]; do
  src=$(awk -v seed="$SEED" -v i="$i" -v list="$W/sources.txt" -v out="$W/case.hua" "$MUT") ||
    { echo "fuzz_parse: FAIL could not make mutant $i"; exit 1; }
  if [ -n "$TO" ]; then "$TO" 10 sh hua.sh check "$W/case.hua" >/dev/null 2>"$W/err.txt" </dev/null; rc=$?
  else sh hua.sh check "$W/case.hua" >/dev/null 2>"$W/err.txt" </dev/null; rc=$?; fi
  case $rc in
    0) acc=$((acc + 1)) ;;
    1) rej=$((rej + 1)) ;;
    124) hang=$((hang + 1)); keep "$i" "$src" "$rc" ;;
    *) bad=$((bad + 1)); keep "$i" "$src" "$rc" ;;
  esac
  i=$((i + 1))
done

if [ "$((acc + rej))" -gt 0 ] && [ "$bad" -eq 0 ] && [ "$hang" -eq 0 ]; then st=PASS; else st=FAIL; fi
warn=""; [ -n "$TO" ] || warn=" (no timeout command: hangs not detected)"
where=""; [ "$st" = PASS ] || where="; saved in $CR/"
echo "fuzz_parse: $st N=$N seed=$SEED over $NSRC fixtures: $acc exit 0, $rej normal errors, $bad crashes, $hang hangs$warn$where"
[ "$st" = PASS ]
