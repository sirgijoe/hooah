#!/bin/sh
# Sanitizer proof for the compiler itself (X5): builds the compiler from the committed C seed with ASan, UBSan and -DHUA_LEAK_CHECK,
# checks that it compiles its own source to the same C as bin/hua, then runs the manifest and the patch suites with it installed as bin/hua.
# Usage: sh tools/proof/san_compiler.sh [-j N] [MANIFEST]   (default: every core, compiler/tests/MANIFEST.txt). Run after ./bootstrap.sh.
# bin/hua is put back on exit. Prints one summary line; the full log is build/proof/san_compiler.log. Exit 0 only when everything passes
# and no sanitizer report (AddressSanitizer, LeakSanitizer, `runtime error:`) appears in the log.
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
cd "$ROOT" || exit 1
J=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 2); MAN=compiler/tests/MANIFEST.txt
if [ "$1" = "-j" ]; then J=$2; shift 2; fi
[ -n "$1" ] && MAN=$1
D=build/proof; LOG=$D/san_compiler.log; RT=compiler/runtime
mkdir -p "$D" || exit 1; : >"$LOG"
[ -x bin/hua ] || { echo "san_compiler: FAIL no bin/hua (run ./bootstrap.sh first)"; exit 1; }
BASE=""
for c in "${CC:-cc}" gcc clang; do
  if p=$(command -v "$c" 2>/dev/null); then BASE=$p; break; fi
done
[ -n "$BASE" ] || { echo "san_compiler: FAIL no cc, gcc or clang on this machine"; exit 1; }
if ! "$BASE" -std=gnu11 -O1 -ffp-contract=off -w -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHUA_LEAK_CHECK \
    -I"$RT" compiler/bootstrap/hua.c "$RT/hua_rt.c" -lm -o "$D/hua_san" >>"$LOG" 2>&1; then
  echo "san_compiler: FAIL the seed does not build with -fsanitize=address,undefined (see $LOG)"; exit 1
fi
ASAN_OPTIONS=detect_leaks=1; UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1; export ASAN_OPTIONS UBSAN_OPTIONS
if ! "$D/hua_san" build compiler/src/main.hua "$D/san_gen.c" >>"$LOG" 2>&1 || ! bin/hua build compiler/src/main.hua "$D/plain_gen.c" >>"$LOG" 2>&1 \
    || ! cmp -s "$D/san_gen.c" "$D/plain_gen.c"; then
  echo "san_compiler: FAIL the sanitized compiler does not reproduce bin/hua's C for compiler/src/main.hua (see $LOG)"; exit 1
fi
cp bin/hua "$D/hua_plain" || exit 1
trap 'cp "$ROOT/$D/hua_plain" "$ROOT/bin/hua"' EXIT
cp "$D/hua_san" bin/hua || exit 1
bad=0
sh tools/run_manifest.sh -j "$J" "$MAN" >"$D/san_compiler-run.txt" 2>&1 || bad=1
cat "$D/san_compiler-run.txt" >>"$LOG"; LAST=$(tail -n 1 "$D/san_compiler-run.txt")
suites=""
for s in patch_strict patch_compact mcp_parity; do
  if sh "compiler/tests/$s/run.sh" >>"$LOG" 2>&1; then suites="$suites $s ok,"; else suites="$suites $s FAIL,"; bad=1; fi
done
REP=$(grep -c -E 'ERROR: AddressSanitizer|ERROR: LeakSanitizer|runtime error:' "$LOG")
[ "$REP" -eq 0 ] || bad=1
if [ $bad -eq 0 ]; then ST=PASS; else ST=FAIL; fi
echo "san_compiler: $ST compiler built with ASan+UBSan+leak check, self-compile identical; $LAST;$suites $REP sanitizer report(s)"
exit $bad
