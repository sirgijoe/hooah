#!/bin/sh
# Sanitizer proof (finish plan E3, X5): builds the C runtime and a sample of pass fixtures with ASan and UBSan, then runs them.
# Usage: sh tools/proof/sanitize.sh [SAMPLE]   (default 24 pass fixtures, spread evenly over the manifest; `all` runs every one)
# SAN_J=N runs N fixtures at once (default 2).
# A wrapper compiler in build/proof/ is passed as HUA_CC, so hua.sh and tools/run_manifest.sh run unchanged.
# Prints one summary line; the full log is build/proof/sanitize.log. Exit 0 only when everything passes.
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 1
cd "$ROOT" || exit 1
N=${1:-24}; D=build/proof; LOG=$D/sanitize.log; MAN=compiler/tests/MANIFEST.txt
case $N in all) ;; ''|*[!0-9]*|0) echo "sanitize: SAMPLE must be a positive number or \`all\`" >&2; exit 2 ;; esac
mkdir -p "$D" || exit 1; : >"$LOG"

BASE=""
for c in "${CC:-cc}" gcc clang; do
  if p=$(command -v "$c" 2>/dev/null); then BASE=$p; break; fi
done
[ -n "$BASE" ] || { echo "sanitize: FAIL no cc, gcc or clang on this machine"; exit 1; }
WRAP=$ROOT/$D/san-cc
printf '#!/bin/sh\nexec %s -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g "$@"\n' "$BASE" >"$WRAP" && chmod +x "$WRAP" || exit 1

RT=compiler/runtime
if ! "$WRAP" -std=gnu11 -O2 -w -I"$RT" -c "$RT/hua_rt.c" -o "$D/hua_rt.san.o" >>"$LOG" 2>&1; then
  echo "sanitize: FAIL runtime does not build with -fsanitize=address,undefined (see $LOG)"; exit 1
fi

# A sample of N pass fixtures: line i is kept when floor((i-1)*N/T) < floor(i*N/T), which picks exactly N evenly spread lines.
grep -E '^pass[[:space:]]' "$MAN" | tr -d '\r' >"$D/pass.all"
TOTAL=$(wc -l <"$D/pass.all" | tr -d ' ')
[ "$TOTAL" -gt 0 ] || { echo "sanitize: FAIL no pass fixtures in $MAN"; exit 1; }
[ "$N" = all ] && N=$TOTAL
# The sample manifest sits in its own folder: run_manifest.sh checks every .hua file under the manifest's folder.
SD=build/sanitize-sample; mkdir -p "$SD" || exit 1; SAMPLE=$SD/sample.txt
awk -v n="$N" -v t="$TOTAL" 'int((NR-1)*n/t) < int(NR*n/t)' "$D/pass.all" >"$SAMPLE"
# Always run, whatever the sample: the fixtures for values moved out of a live record (a mistake there is a memory error).
FORCE='compiler/tests/move_target/'
grep -F "$FORCE" "$D/pass.all" | while IFS= read -r line; do grep -Fqx -- "$line" "$SAMPLE" || printf '%s\n' "$line" >>"$SAMPLE"; done
echo "sanitize: always included:" $(grep -F "$FORCE" "$SAMPLE" | awk '{print $2}') | tee -a "$LOG"

ASAN_OPT="detect_leaks=1"
[ "$(uname -s)" = "Darwin" ] && ASAN_OPT=""
HUA_CC=$WRAP ASAN_OPTIONS=$ASAN_OPT UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  sh tools/run_manifest.sh -j "${SAN_J:-2}" "$SAMPLE" >"$D/sanitize-run.txt" 2>&1
RC=$?
cat "$D/sanitize-run.txt" >>"$LOG"
LAST=$(tail -n 1 "$D/sanitize-run.txt")
if [ $RC -eq 0 ]; then ST=PASS; else ST=FAIL; fi
echo "sanitize: $ST runtime built with ASan+UBSan; sampled $(wc -l <"$SAMPLE" | tr -d ' ') of $TOTAL pass fixtures: $LAST"
exit $RC
