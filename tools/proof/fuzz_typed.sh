#!/bin/sh
# H3 typed-vs-boxed fuzz check (H3-DESIGN.md section 5; budget per step 500, S6 gate 2000).
# Usage: sh tools/proof/fuzz_typed.sh [COUNT] [SEED0] [-j N] [--fails-weight W]      defaults 500, 1, -j 2, weight 1 (W makes the `fails` and `tryr` templates W times as likely; also env GEN_FAILS_WEIGHT)
# tools/proof/gen_typed.hua writes COUNT programs (each a function of its seed); each runs boxed (HUA_TYPED=0) and typed (the default, HUA_TYPED unset) (hua.sh run, C compiler HUA_CC, default `cc`);
# stdout, stderr and exit code must be equal. Also reports how many programs ended in a fault. A disagreement leaves its program and outputs in build/fuzz-typed/<seed>/.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 2
cd "$ROOT" || exit 2
if [ "$1" = "--one" ]; then   # worker: --one <program>
  f=$2; s=$(basename "$f" .hua); W=$(dirname "$f")/w_$s; mkdir -p "$W"
  timeout 120 env HUA_TYPED=0 ./hua.sh run "$f" >"$W/b.out" 2>"$W/b.err" </dev/null; echo $? >"$W/b.rc"
  timeout 120 env -u HUA_TYPED ./hua.sh run "$f" >"$W/t.out" 2>"$W/t.err" </dev/null; echo $? >"$W/t.rc"
  # the compile line names a work directory: drop it before comparing
  for x in b t; do grep -v '^compiled ' "$W/$x.out" >"$W/$x.o2"; done
  if cmp -s "$W/b.o2" "$W/t.o2" && cmp -s "$W/b.err" "$W/t.err" && cmp -s "$W/b.rc" "$W/t.rc"; then
    if [ "$(cat "$W/b.rc")" = 0 ]; then echo "ok $s"; else
      case "$(head -c 300 "$W/b.err")" in *fault\[*) echo "okfault $s" ;; *) echo "okreject $s" ;; esac
    fi
    rm -rf "$W"
  else echo "DIFF $s"; D=build/fuzz-typed/$s; rm -rf "$D"; mkdir -p "$D"; cp "$f" "$W"/* "$D"/; [ -f "$(dirname "$f")/mx${s#p}.hua" ] && cp "$(dirname "$f")/mx${s#p}.hua" "$D"/; rm -rf "$W"; fi
  exit 0
fi
COUNT=500; SEED0=1; JOBS=2
n=0
while [ $# -gt 0 ]; do
  case "$1" in -j) JOBS=$2; shift 2 ;; --fails-weight) GEN_FAILS_WEIGHT=$2; export GEN_FAILS_WEIGHT; shift 2 ;; *) if [ $n -eq 0 ]; then COUNT=$1; elif [ $n -eq 1 ]; then SEED0=$1; fi; n=$((n + 1)); shift ;; esac
done
export HUA_CC=${HUA_CC:-cc}
[ -x bin/hua ] || { echo "fuzz_typed: missing bin/hua" >&2; exit 2; }
T=$(mktemp -d "${TMPDIR:-/tmp}/fzt.XXXXXX"); trap 'rm -rf "$T"' EXIT
sh hua.sh run tools/proof/gen_typed.hua -- "$T" "$COUNT" "$SEED0" || exit 2
ls "$T"/p*.hua | tr '\n' '\0' | xargs -0 -n 1 -P "$JOBS" sh tools/proof/fuzz_typed.sh --one >"$T/out"
ok=$(grep -c '^ok ' "$T/out"); fl=$(grep -c '^okfault' "$T/out"); rj=$(grep -c '^okreject' "$T/out"); d=$(grep -c '^DIFF' "$T/out")
grep '^DIFF' "$T/out" | sort
tot=$((ok + fl + rj + d))
[ "$tot" -eq "$COUNT" ] || { echo "fuzz_typed: $((COUNT - tot)) program(s) produced no result"; d=$((d + COUNT - tot)); }
[ "$tot" -gt 0 ] && [ "$tot" -eq "$COUNT" ] && [ "$d" -eq 0 ] && st=PASS || st=FAIL
echo "fuzz_typed: $st: $COUNT programs (seeds $SEED0..$((SEED0 + COUNT - 1))), $d disagree; $fl ended in a fault, $ok ran clean, $rj rejected by the checker (same in both modes)"
[ "$d" -eq 0 ]
