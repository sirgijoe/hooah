#!/bin/sh
# Builds the Hooah compiler (bin/hua) on Linux or macOS from the committed C seed, then
# checks the compiler reproduces its own C output byte for byte. Needs a C compiler (cc), nothing else.
set -e
ROOT=$(cd "$(dirname "$0")" && pwd)
RT="$ROOT/compiler/runtime"
SEED_C="$ROOT/compiler/bootstrap/hua.c"
OUT="$ROOT/build/bootstrap"
CC=${CC:-cc}
mkdir -p "$OUT" "$ROOT/bin"
EXTRA=""
[ "$(uname)" = "Darwin" ] && EXTRA="-Wl,-stack_size,0x1000000"
ulimit -s 16384 2>/dev/null || true

build() { "$CC" -std=gnu11 -O2 -w -I"$RT" "$1" "$RT/hua_rt.c" -lm $EXTRA -o "$2"; }

echo "Building compiler from the C seed..."
build "$SEED_C" "$OUT/hua_seed"
"$OUT/hua_seed" build "$ROOT/compiler/src/main.hua" "$OUT/gen1.c"
build "$OUT/gen1.c" "$OUT/hua_gen1"
"$OUT/hua_gen1" build "$ROOT/compiler/src/main.hua" "$OUT/gen2.c"
if cmp -s "$OUT/gen1.c" "$OUT/gen2.c"; then
  echo "OK: the compiler reproduces its own output (self-hosting verified)"
else
  echo "Self-hosting mismatch: the compiler did not reproduce its own output" >&2; exit 1
fi
cp "$OUT/hua_gen1" "$ROOT/bin/hua"
echo "Installed bin/hua"
