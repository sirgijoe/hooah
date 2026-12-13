#!/bin/sh
# Differential proof (finish plan E3, X7): runs each pass fixture of the manifest with HUA_CC=cc and with the bundled zig cc, and compares output and exit code.
# Usage: sh tools/proof/differential.sh [MANIFEST]   (default compiler/tests/MANIFEST.txt). Needs the bundled zig: run `sh hua.sh toolchain` once.
# Without the bundled zig it prints SKIP and exits 2. Differing fixtures are saved as diffs in build/proof/differential/; log: build/proof/differential.log.
# Prints one summary line; exit 0 only when no fixture differs.
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
cd "$ROOT" || exit 1
MAN=${1:-compiler/tests/MANIFEST.txt}; D=build/proof; DD=$D/differential; LOG=$D/differential.log
mkdir -p "$DD" || exit 1; : >"$LOG"; rm -f "$DD"/*.diff
[ -f "$MAN" ] || { echo "differential: FAIL no manifest at $MAN"; exit 2; }
sh hua.sh toolchain status >>"$LOG" 2>&1 || { echo "differential: SKIP the bundled zig is not installed (run: sh hua.sh toolchain)"; exit 2; }
command -v cc >/dev/null 2>&1 || { echo "differential: FAIL no cc on this machine for the HUA_CC=cc run"; exit 1; }

grep -E '^pass[[:space:]]' "$MAN" | tr -d '\r' | awk '{print $2}' >"$DD/fixtures.txt"
same=0; differ=0; n=0
while read -r f; do
  n=$((n + 1))
  [ -f "$f" ] || { differ=$((differ + 1)); echo "missing fixture $f" >>"$LOG"; continue; }
  dir=$(dirname "$f")   # the same plugin folder rule as tools/run_manifest.sh
  case "$dir" in plugins/*) PR="$ROOT/plugins" ;; */shipped/*) PR="$ROOT/${dir%%/shipped/*}/shipped" ;; *) PR="$ROOT/$dir/shipped" ;; esac
  HUA_PLUGIN_ROOT=$PR HUA_CC=cc sh hua.sh test "$f" >"$DD/cc.out" 2>&1 </dev/null; r1=$?
  HUA_PLUGIN_ROOT=$PR env -u HUA_CC sh hua.sh test "$f" >"$DD/zig.out" 2>&1 </dev/null; r2=$?
  # the work folder names (hua.XXXXXX) differ per run; they are not program output
  sed 's/hua\.[A-Za-z0-9]\{6\}/hua.TMP/g' "$DD/cc.out" >"$DD/cc.norm"
  sed 's/hua\.[A-Za-z0-9]\{6\}/hua.TMP/g' "$DD/zig.out" >"$DD/zig.norm"
  if [ "$r1" = "$r2" ] && cmp -s "$DD/cc.norm" "$DD/zig.norm"; then
    same=$((same + 1))
  else
    differ=$((differ + 1))
    safe=$(echo "$f" | tr '/' '_')
    { echo "exit cc=$r1 zig=$r2"; diff -u "$DD/cc.norm" "$DD/zig.norm"; } >"$DD/$safe.diff" 2>&1
    echo "DIFF $f (saved $DD/$safe.diff)" >>"$LOG"
  fi
done <"$DD/fixtures.txt"

if [ "$n" -gt 0 ] && [ "$differ" -eq 0 ]; then st=PASS; else st=FAIL; fi
echo "differential: $st cc vs bundled zig over $n pass fixtures: $same same, $differ differ (diffs in $DD/)"
[ "$st" = PASS ]
