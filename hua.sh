#!/bin/sh
# Linux/macOS launcher, same commands as hua.cmd:  ./hua.sh <check|build|test|run> file.hua [-o out] [-- args]
# Run ./bootstrap.sh once first. The Windows-only 'ui' module is not available here.
# Each invocation works in its own temporary directory (removed on exit), so concurrent runs never share files.
ROOT=$(cd "$(dirname "$0")" && pwd)
HUA="$ROOT/bin/hua"; RT="$ROOT/compiler/runtime"; CC=${CC:-cc}
USAGE="usage: $0 <check|build|test|run> file.hua [-o out] [-- args]   or   $0 pin <plugin folder>"
[ $# -ge 1 ] || { echo "$USAGE" >&2; exit 2; }
CMD=$1
case "$CMD" in
  check|build|test|run|pin) ;;
  *) echo "hua.sh: unknown command '$CMD'" >&2; echo "$USAGE" >&2; exit 2 ;;
esac
[ $# -ge 2 ] || { echo "$USAGE" >&2; exit 2; }
[ -x "$HUA" ] || { echo "Missing bin/hua. Run ./bootstrap.sh first." >&2; exit 1; }
if [ "$CMD" = "pin" ]; then [ -d "$2" ] || { echo "hua.sh: no such plugin folder: $2" >&2; exit 1; }; exec "$HUA" pin "$2"; fi
ENTRY=$2; shift 2
OUT=""
if [ "$1" = "-o" ]; then
  [ $# -ge 2 ] || { echo "hua.sh: -o needs a file name" >&2; exit 2; }
  OUT=$2; shift 2
fi
[ "$1" = "--" ] && shift
[ -f "$ENTRY" ] || { echo "hua.sh: no such file: $ENTRY" >&2; exit 1; }
WORK=$(mktemp -d "${TMPDIR:-/tmp}/hua.XXXXXX") || { echo "hua.sh: cannot create a work directory" >&2; exit 1; }
trap 'rm -rf "$WORK"' EXIT
trap 'exit 130' INT; trap 'exit 143' TERM
STEM=$(basename "$ENTRY" .hua)
MODE=build; { [ "$CMD" = "test" ] || [ "$CMD" = "check" ]; } && MODE=test
"$HUA" "$MODE" "$ENTRY" "$WORK/$STEM.gen.c" || exit $?
[ "$CMD" = "check" ] && { echo "OK: $ENTRY checked cleanly"; exit 0; }
grep -Eq '^[[:space:]]*use[[:space:]]+ui([^[:alnum:]_]|$)' "$ENTRY" && { echo "This program uses the Windows-only 'ui' module." >&2; exit 1; }
EXTRA=""; [ "$(uname)" = "Darwin" ] && EXTRA="-Wl,-stack_size,0x10000000"
# The runtime object is compiled once per key (hash of the runtime sources + compiler + flags) and shared;
# it is built in this run's work directory and moved into place, so concurrent runs never write the same file.
CFLAGS="-std=gnu11 -O2 -w"
KEY=$(cat "$RT/hua_rt.c" "$RT/hua_rt.h" "$RT/hua_font_data.h" "$RT/stb_truetype.h" 2>/dev/null | cksum | tr ' ' '_')
KEY="$KEY-$(printf '%s %s' "$CC" "$CFLAGS" | cksum | tr ' ' '_')"
RTO="$ROOT/build/rt/$KEY/hua_rt.o"
if [ ! -f "$RTO" ]; then
  "$CC" $CFLAGS -I"$RT" -c "$RT/hua_rt.c" -o "$WORK/hua_rt.o" || exit $?
  mkdir -p "$ROOT/build/rt/$KEY" && mv -f "$WORK/hua_rt.o" "$RTO.$$" && mv -f "$RTO.$$" "$RTO" || exit 1
fi
"$CC" $CFLAGS -I"$RT" "$WORK/$STEM.gen.c" "$RTO" -lm $EXTRA -o "$WORK/$STEM.exe" || exit $?
if [ "$CMD" = "build" ]; then
  [ -n "$OUT" ] || { mkdir -p "$ROOT/build/cli"; OUT="$ROOT/build/cli/$STEM"; }
  cp "$WORK/$STEM.exe" "$OUT.tmp.$$" && mv -f "$OUT.tmp.$$" "$OUT" || { rm -f "$OUT.tmp.$$"; exit 1; }
  echo "Built: $OUT"; exit 0
fi
# No ulimit here: the runtime raises its own stack soft limit to 256 MiB, which a lowered hard limit would block.
"$WORK/$STEM.exe" "$@"
exit $?
