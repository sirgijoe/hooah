#!/bin/sh
# H3 differential for typed code generation (H3-DESIGN.md, sections 4 and 5).
# Usage: sh tools/proof/typed_diff.sh save     write the flag-off C of every pass and probe fixture in the manifest to build/typed_ref/
#        sh tools/proof/typed_diff.sh [check]  regenerate the flag-off C and compare with the saved reference; exit 0 when every file is unchanged
# "Flag-off" (boxed) C is the C with HUA_TYPED=0 (since S11 typed code generation is the default). When HUA_TYPED support exists (compiler/src/main.hua names HUA_TYPED), check also generates the default (typed) C:
# it must generate (a failure is a FAIL). The typed C is expected to differ from the boxed C (raw operators); the count is reported, not judged.
# The runtime half of the differential (identical stdout, stderr and exit code) is tools/proof/typed_run_diff.sh. Output: one summary line; details in build/typed_ref/log.txt. Exit 2 when the setup is missing.
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 2
cd "$ROOT" || exit 2
MODE=${1:-check}
MAN=compiler/tests/MANIFEST.txt
REF=build/typed_ref; GEN=build/typed_gen; LOG=$REF/log.txt
case "$MODE" in save|check) ;; *) echo "usage: sh tools/proof/typed_diff.sh [save|check]" >&2; exit 2 ;; esac
[ -f "$MAN" ] || { echo "typed_diff: no manifest at $MAN" >&2; exit 2; }
[ -x bin/hua ] || { echo "typed_diff: missing bin/hua (run ./bootstrap.sh first)" >&2; exit 2; }
mkdir -p "$REF" "$GEN" || exit 2
: > "$LOG"

# The manifest's pass and probe lines (same parsing as tools/run_manifest.sh: class, then the path).
tr -d '\r' <"$MAN" | sed 's/^[[:space:]]*//' | grep -E '^(pass|probe)[[:space:]]' | awk '{print $2}' >"$GEN/fixtures.txt"
n=$(wc -l <"$GEN/fixtures.txt" | tr -d ' ')
[ "$n" -gt 0 ] || { echo "typed_diff: no pass or probe fixtures in $MAN" >&2; exit 2; }

# gen <fixture> <out.c> [HUA_TYPED value]: the C that hua.sh would generate (hua.sh runs `bin/hua test <entry> <out.c>`); with no value HUA_TYPED is unset (the default, typed).
gen() {
  f=$1; out=$2; dir=$(dirname "$f")
  case "$dir" in plugins/*|examples/*) PR="$ROOT/plugins" ;; */shipped/*) PR="$ROOT/${dir%%/shipped/*}/shipped" ;; *) PR="$ROOT/$dir/shipped" ;; esac
  case "$f" in compiler/tests/native_plugin/*.hua|compiler/tests/sqlite_plugin/*.hua|compiler/tests/rv_faults/native_*.hua) PR="$ROOT/plugins" ;; esac
  if [ -n "$3" ]; then HUA_TYPED=$3 HUA_PLUGIN_ROOT="$PR" bin/hua test "$f" "$out" >/dev/null 2>&1 </dev/null
  else env -u HUA_TYPED HUA_PLUGIN_ROOT="$PR" bin/hua test "$f" "$out" >/dev/null 2>&1 </dev/null
  fi
}

# file name for a fixture: its path with "/" turned into "__"
key() { echo "$1" | sed 's|/|__|g'; }

fail=0; same=0; changed=0; missing=0; total=0
if [ "$MODE" = save ]; then
  while read -r f; do
    total=$((total + 1))
    [ -f "$f" ] || { echo "missing fixture $f" >>"$LOG"; missing=$((missing + 1)); continue; }
    if gen "$f" "$REF/$(key "$f").c" 0; then same=$((same + 1)); else echo "generation failed $f" >>"$LOG"; fail=$((fail + 1)); fi
  done <"$GEN/fixtures.txt"
  echo "typed_diff: saved $same flag-off references for $total fixtures ($fail failed, $missing missing) in $REF/"
  [ "$fail" -eq 0 ] && [ "$missing" -eq 0 ] && exit 0 || exit 1
fi

# check: flag-off C must equal the saved reference
[ -d "$REF" ] && [ -n "$(ls "$REF" 2>/dev/null | grep -v '^log.txt$')" ] || { echo "typed_diff: no reference in $REF (run: sh tools/proof/typed_diff.sh save)" >&2; exit 2; }
typed=0; grep -q 'HUA_TYPED' compiler/src/main.hua && typed=1
tdiff=0; tfail=0
while read -r f; do
  total=$((total + 1))
  k=$(key "$f")
  [ -f "$f" ] || { echo "missing fixture $f" >>"$LOG"; missing=$((missing + 1)); continue; }
  if ! gen "$f" "$GEN/$k.c" 0; then echo "generation failed $f" >>"$LOG"; fail=$((fail + 1)); continue; fi
  if [ -f "$REF/$k.c" ] && cmp -s "$REF/$k.c" "$GEN/$k.c"; then same=$((same + 1))
  else changed=$((changed + 1)); echo "flag-off C changed: $f" >>"$LOG"; fi
  if [ "$typed" -eq 1 ]; then
    if ! gen "$f" "$GEN/$k.typed.c"; then echo "typed generation failed $f" >>"$LOG"; tfail=$((tfail + 1))
    elif ! cmp -s "$GEN/$k.c" "$GEN/$k.typed.c"; then tdiff=$((tdiff + 1)); echo "typed C differs: $f" >>"$LOG"; fi
  fi
done <"$GEN/fixtures.txt"
[ "$typed" -eq 1 ] && extra=", typed C differs in $tdiff, typed generation failed $tfail" || extra=", typed mode not built yet"
ok=1
[ "$fail" -eq 0 ] && [ "$changed" -eq 0 ] && [ "$missing" -eq 0 ] || ok=0
[ "$tfail" -eq 0 ] || ok=0
[ "$ok" -eq 1 ] && st=PASS || st=FAIL
echo "typed_diff: $st: $same of $total flag-off C unchanged, $changed changed, $fail failed, $missing missing$extra (details $LOG)"
[ "$ok" -eq 1 ]
