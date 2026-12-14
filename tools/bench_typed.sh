#!/bin/sh
# H3 benchmark: best-of-N wall time of each perf program, boxed (HUA_TYPED unset or 0) and typed (HUA_TYPED=1).
# Usage: sh tools/bench_typed.sh [RUNS]     (default 3). Run from anywhere; prints one table, exit 0 when every output matches its .expected file.
# Times only the built program (compile is excluded). The C compiler defaults to gcc (`cc`), the one section 0 of H3-DESIGN.md was measured with; set HUA_CC to change it.
# HUA_TYPED=1 does not exist yet: until compiler/src/main.hua reads it, the typed column re-runs the default mode and says so.
ROOT=$(cd "$(dirname "$0")/.." && pwd) || exit 2
cd "$ROOT" || exit 2
RUNS=${1:-3}
PROGS="calls fib loops flt fails lists"
W=build/bench; mkdir -p "$W" || exit 2
export HUA_CC=${HUA_CC:-cc}
if grep -q 'HUA_TYPED' compiler/src/main.hua; then TYPED_NOTE=""; else TYPED_NOTE="(typed column = default mode: HUA_TYPED not built yet)"; fi

now_ms() { s=$(date +%s%N); echo $((s / 1000000)); }

# best_ms <exe> <runs>: prints the smallest wall time in ms; the output of the last run goes to $W/<name>.out
best_ms() {
  best=""
  r=0
  while [ "$r" -lt "$2" ]; do
    t0=$(now_ms); "$1" >"$W/last.out" 2>"$W/last.err"; rc=$?; t1=$(now_ms)
    [ "$rc" -eq 0 ] || { echo "FAIL"; return 1; }
    t=$((t1 - t0))
    if [ -z "$best" ] || [ "$t" -lt "$best" ]; then best=$t; fi
    r=$((r + 1))
  done
  cp "$W/last.out" "$3"
  echo "$best"
}

build() {  # build <prog> <mode: boxed|typed> -> prints exe path
  exe="$W/$1.$2.exe"
  if [ "$2" = typed ]; then HUA_TYPED=1 sh hua.sh build "compiler/tests/perf/$1.hua" -o "$exe" >"$W/build.$1.$2.log" 2>&1
  else env -u HUA_TYPED sh hua.sh build "compiler/tests/perf/$1.hua" -o "$exe" >"$W/build.$1.$2.log" 2>&1
  fi || { echo "build failed: $1 $2 (see $W/build.$1.$2.log)" >&2; return 1; }
  echo "$exe"
}

printf '%-8s %12s %12s %10s  %s\n' program boxed_ms typed_ms match note
bad=0
for p in $PROGS; do
  bexe=$(build "$p" boxed) || { bad=1; continue; }
  if [ -n "$TYPED_NOTE" ]; then texe="$bexe"; else texe=$(build "$p" typed) || { bad=1; continue; }; fi
  bms=$(best_ms "$bexe" "$RUNS" "$W/$p.boxed.out"); [ "$bms" = FAIL ] && { bad=1; bms=-; }
  tms=$(best_ms "$texe" "$RUNS" "$W/$p.typed.out"); [ "$tms" = FAIL ] && { bad=1; tms=-; }
  if cmp -s "$W/$p.boxed.out" "compiler/tests/perf/$p.expected" && cmp -s "$W/$p.typed.out" "compiler/tests/perf/$p.expected"; then m=yes; else m=NO; bad=1; fi
  printf '%-8s %12s %12s %10s  %s\n' "$p" "$bms" "$tms" "$m" "$TYPED_NOTE"
done
[ "$bad" -eq 0 ] && { echo "bench: PASS (best of $RUNS, $(uname -m), $(nproc) cores, CC=$HUA_CC)"; exit 0; }
echo "bench: FAIL"; exit 1
