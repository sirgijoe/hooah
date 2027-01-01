#!/bin/sh
# Builds the Hooah compiler (bin/hua) on Linux or macOS from the committed C seed, then
# checks the compiler reproduces its own C output byte for byte. Needs a C compiler: the bundled one (hua toolchain), HUA_CC, or an installed cc/gcc/clang.
set -e
ROOT=$(cd "$(dirname "$0")" && pwd)
RT="$ROOT/compiler/runtime"
SEED_C="$ROOT/compiler/bootstrap/hua.c"
OUT="$ROOT/build/bootstrap"
HUA_TOOLS="$ROOT/tools"
. "$HUA_TOOLS/cc.sh"; hua_cc_select || exit 1   # HUA_CC, else bundled zig cc, else cc/gcc/clang
mkdir -p "$OUT" "$ROOT/bin"
EXTRA=""
[ "$(uname)" = "Darwin" ] && EXTRA="-Wl,-stack_size,0x10000000"

build() { hua_cc -std=gnu11 -O2 -ffp-contract=off -w -I"$RT" "$1" "$RT/hua_rt.c" -lm $EXTRA -o "$2"; }

echo "Building compiler from the C seed..."
build "$SEED_C" "$OUT/hua_seed"
"$OUT/hua_seed" build "$ROOT/compiler/src/main.hua" "$OUT/gen1.c"
# When gen1.c is the seed byte for byte, compiling it again would build the compiler just built from the seed: copy that one.
# (rm first: macOS may kill a program whose file was overwritten in place.)
rm -f "$OUT/hua_gen1"
if cmp -s "$OUT/gen1.c" "$SEED_C"; then
  echo "gen1.c is identical to the C seed: reusing the compiler built from it"
  cp "$OUT/hua_seed" "$OUT/hua_gen1"
else
  echo "gen1.c differs from the C seed: compiling it"
  build "$OUT/gen1.c" "$OUT/hua_gen1"
fi
"$OUT/hua_gen1" build "$ROOT/compiler/src/main.hua" "$OUT/gen2.c"
if cmp -s "$OUT/gen1.c" "$OUT/gen2.c"; then
  echo "OK: the compiler reproduces its own output (self-hosting verified)"
else
  echo "Self-hosting mismatch: the compiler did not reproduce its own output" >&2; exit 1
fi
cp "$OUT/hua_gen1" "$ROOT/bin/hua"
echo "Installed bin/hua"
