#!/bin/sh
# H3 runtime differential (H3-DESIGN.md G2): every pass fixture under `hua.sh test`, every probe fixture that has a `rule main(` under `hua.sh run`,
# built boxed (HUA_TYPED=0) and typed (the default, HUA_TYPED unset); stdout, stderr and exit code must be equal.
# Usage: sh tools/proof/typed_run_diff.sh [-j N] [-s SKIPFILE]     default -j 2; the skip list defaults to tools/proof/typed_run_skip.txt
# (one path per line, # comments: fixtures that touch clocks, the real network, windows or real random). Details of each difference: build/typed_run/<key>.{boxed,typed}.{out,err,rc}
# HUA_CC (default `cc`) picks the C compiler. Exit 0 when nothing differs.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 2
cd "$ROOT" || exit 2
if [ "$1" = "--one" ]; then   # worker: --one <class> <path>
  cls=$2; f=$3; W=build/typed_run; k=$(echo "$f" | sed 's|/|__|g'); fdir=$(dirname "$f")
  case "$fdir" in plugins/*|examples/*) PR="$ROOT/plugins" ;; */shipped/*) PR="$ROOT/${fdir%%/shipped/*}/shipped" ;; *) PR="$ROOT/$fdir/shipped" ;; esac
  case "$f" in compiler/tests/native_plugin/*.hua|compiler/tests/sqlite_plugin/*.hua|compiler/tests/rv_faults/native_*.hua) PR="$ROOT/plugins" ;; esac
  sub=test; [ "$cls" = probe ] && sub=run
  for m in boxed typed; do
    if [ $m = typed ]; then TE="env -u HUA_TYPED"; else TE="env HUA_TYPED=0"; fi
    timeout 300 $TE HUA_PLUGIN_ROOT="$PR" ./hua.sh $sub "$f" >"$W/$k.$m.out" 2>"$W/$k.$m.err" </dev/null; echo $? >"$W/$k.$m.rc"
  done
  for m in boxed typed; do grep -v '^compiled ' "$W/$k.$m.out" >"$W/$k.$m.o2"; done   # that line names a work directory
  if cmp -s "$W/$k.boxed.o2" "$W/$k.typed.o2" && cmp -s "$W/$k.boxed.err" "$W/$k.typed.err" && cmp -s "$W/$k.boxed.rc" "$W/$k.typed.rc"; then
    echo "ok   $f"; rm -f "$W/$k".*
  else echo "DIFF $f"; fi
  exit 0
fi
JOBS=2; SKIP=tools/proof/typed_run_skip.txt
while [ $# -gt 0 ]; do case "$1" in -j) JOBS=$2; shift 2 ;; -s) SKIP=$2; shift 2 ;; *) echo "usage: sh tools/proof/typed_run_diff.sh [-j N] [-s SKIPFILE]" >&2; exit 2 ;; esac; done
export HUA_CC=${HUA_CC:-cc}
[ -x bin/hua ] || { echo "typed_run_diff: missing bin/hua" >&2; exit 2; }
mkdir -p build/typed_run || exit 2; rm -f build/typed_run/*
T=$(mktemp -d "${TMPDIR:-/tmp}/trd.XXXXXX"); trap 'rm -rf "$T"' EXIT
tr -d '\r' <compiler/tests/MANIFEST.txt | sed 's/^[[:space:]]*//' | grep -E '^(pass|probe)[[:space:]]' | awk '{print $1, $2}' >"$T/all"
[ -f "$SKIP" ] && grep -v '^[[:space:]]*\(#\|$\)' "$SKIP" | tr -d '\r' >"$T/skip" || : >"$T/skip"
: >"$T/list"
while read -r cls f; do
  grep -qxF "$f" "$T/skip" && continue
  if [ "$cls" = probe ] && ! grep -q '^rule main(' "$f"; then continue; fi
  echo "$cls $f" >>"$T/list"
done <"$T/all"
tr '\n' '\0' <"$T/list" | xargs -0 -n 1 -P "$JOBS" sh -c 'set -- $0; exec sh tools/proof/typed_run_diff.sh --one "$1" "$2"' >"$T/out"
n=$(wc -l <"$T/list" | tr -d ' '); d=$(grep -c '^DIFF' "$T/out"); g=$(grep -c '^ok' "$T/out")
grep '^DIFF' "$T/out" | sort
[ "$((d + g))" -eq "$n" ] || { echo "typed_run_diff: $((n - d - g)) fixture(s) produced no result"; d=$((d + n - d - g)); }
[ "$n" -gt 0 ] && [ "$d" -eq 0 ] && st=PASS || st=FAIL
echo "typed_run_diff: $st: $g of $n fixtures give identical stdout, stderr and exit code boxed and typed, $d differ, $(wc -l <"$T/skip" | tr -d ' ') skipped by list"
[ "$st" = PASS ]
