#!/bin/sh
# Linux/macOS launcher, same commands as hua.cmd:  ./hua.sh <check|build|test|run> file.hua [-o out] [-- args]
# Run ./bootstrap.sh once first. The Windows-only 'ui' module is not available here.
set -e
ROOT=$(cd "$(dirname "$0")" && pwd)
HUA="$ROOT/bin/hua"; RT="$ROOT/compiler/runtime"; WORK="$ROOT/build/cli"; CC=${CC:-cc}
[ -x "$HUA" ] || { echo "Missing bin/hua. Run ./bootstrap.sh first." >&2; exit 1; }
[ $# -ge 2 ] || { echo "usage: $0 <check|build|test|run> file.hua [-o out] [-- args]" >&2; exit 2; }
CMD=$1; ENTRY=$2; shift 2
OUT=""
if [ "$1" = "-o" ]; then OUT=$2; shift 2; fi
[ "$1" = "--" ] && shift
mkdir -p "$WORK"
STEM=$(basename "$ENTRY" .hua)
MODE=build; [ "$CMD" = "test" ] && MODE=test
"$HUA" "$MODE" "$ENTRY" "$WORK/$STEM.gen.c"
[ "$CMD" = "check" ] && { echo "OK: $ENTRY checked cleanly"; exit 0; }
grep -q '^[[:space:]]*use[[:space:]][[:space:]]*ui\b' "$ENTRY" && { echo "This program uses the Windows-only 'ui' module." >&2; exit 1; }
[ -n "$OUT" ] || OUT="$WORK/$STEM"; [ "$CMD" = "test" ] && OUT="$WORK/${STEM}_test"
EXTRA=""; [ "$(uname)" = "Darwin" ] && EXTRA="-Wl,-stack_size,0x1000000"
"$CC" -std=gnu11 -O2 -w -I"$RT" "$WORK/$STEM.gen.c" "$RT/hua_rt.c" -lm $EXTRA -o "$OUT"
[ "$CMD" = "build" ] && { echo "Built: $OUT"; exit 0; }
ulimit -s 16384 2>/dev/null || true
exec "$OUT" "$@"
