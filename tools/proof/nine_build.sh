#!/bin/sh
# H3 nine-build runner (H3-DESIGN.md section 5, S6). One program is built and run in every build below; stdout, stderr and exit code
# must be equal in all of them (the first build, boxed gcc -O0, is the reference):
#   boxed (HUA_TYPED=0): gcc -O0, gcc -O2, clang -O2, bundled zig cc -O2
#   typed (default, HUA_TYPED unset): gcc -O0, gcc -O2, clang -O2, bundled zig cc -O2, gcc -O2 -DHUA_NO_BUILTIN_OVF, gcc -O2 UBSan (no recover)
# A compiler that is not installed is skipped and named on stderr (the bundled zig: `sh tools/toolchain.sh path`).
# Usage: sh tools/proof/nine_build.sh [COUNT] [SEED0] [-j N]     defaults 2000, 1, -j 2
#        sh tools/proof/nine_build.sh --one FILE.hua            build and run one program (worker; prints one result line)
# Programs come from tools/proof/gen_typed.hua. Each line of the result: ok <seed>, okfault <seed>, okreject <seed>, or DIFF <seed> <builds that differ>.
# A DIFF leaves the program and every build's outputs in build/nine-build/<seed>/. Exit 0 when nothing differs.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../.." && pwd) || exit 2
cd "$ROOT" || exit 2
RT="$ROOT/compiler/runtime"
BASE="-std=gnu11 -ffp-contract=off -w"
UBSAN="-fsanitize=undefined,float-cast-overflow,float-divide-by-zero -fno-sanitize-recover=all"
ZIG=$(sh "$ROOT/tools/toolchain.sh" path 2>/dev/null) || ZIG=""
export ZIG_GLOBAL_CACHE_DIR="${XDG_CACHE_HOME:-$HOME/.cache}/hua/toolchain/zig-cache"

# variant table: name, mode (0 = boxed, HUA_TYPED=0; 1 = typed, the default), compiler, optimisation and extra flags
variants() {
  printf '%s\n' "boxed-gcc-O0 0 gcc -O0" "boxed-gcc-O2 0 gcc -O2" "boxed-clang-O2 0 clang -O2"
  printf '%s\n' "typed-gcc-O0 1 gcc -O0" "typed-gcc-O2 1 gcc -O2" "typed-clang-O2 1 clang -O2"
  printf '%s\n' "typed-gcc-O2-nobuiltin 1 gcc -O2 -DHUA_NO_BUILTIN_OVF" "typed-gcc-O2-ubsan 1 gcc -O2 $UBSAN"
  if [ -n "$ZIG" ]; then
    printf '%s\n' "boxed-zig-O2 0 zig -O2" "typed-zig-O2 1 zig -O2"
  else echo "nine_build: bundled zig not installed (sh tools/toolchain.sh path failed): zig builds skipped" >&2; fi
}

# runs one variant: compile gen.c with the runtime object (cached per compiler and flags) and run the program
# $1 variant name, $2 compiler, $3 optimisation and extra flags (as given in the table), $4 work directory, $5 generated C
build_variant() {
  name=$1; cc=$2; flags=$3; W=$4; gc=$5
  if [ "$cc" = zig ]; then CMD="$ZIG cc"; else CMD=$cc; fi
  CFLAGS="$BASE $flags"
  KEY=$(printf '%s %s' "$CMD" "$CFLAGS" | cksum | tr ' ' '_')
  RTD="$ROOT/build/nine-build/rt/$KEY"
  if [ ! -f "$RTD/hua_rt.o" ]; then
    mkdir -p "$RTD" || return 1
    T=$(mktemp "$RTD/rt.XXXXXX") || return 1
    # shellcheck disable=SC2086
    $CMD $CFLAGS -I"$RT" -c "$RT/hua_rt.c" -o "$T" && mv -f "$T" "$RTD/hua_rt.o" || { rm -f "$T"; return 1; }
  fi
  # shellcheck disable=SC2086
  $CMD $CFLAGS -I"$RT" "$gc" "$RTD/hua_rt.o" -lm -ldl -o "$W/$name.exe" 2>"$W/$name.cc" || return 1
  timeout 120 "$W/$name.exe" >"$W/$name.out" 2>"$W/$name.err" </dev/null; echo $? >"$W/$name.rc"
  return 0
}

if [ "$1" = "--one" ]; then   # worker: --one <program>
  f=$2; s=$(basename "$f" .hua); s=${s#p}
  W=$(mktemp -d "${TMPDIR:-/tmp}/nb.XXXXXX") || { echo "DIFF $s no-work-dir"; exit 0; }
  for m in 0 1; do
    if [ "$m" = 0 ]; then HUA_TYPED=0 ./bin/hua build "$f" "$W/gen$m.c" >"$W/gen$m.log" 2>&1; echo $? >"$W/gen$m.rc"
    else env -u HUA_TYPED ./bin/hua build "$f" "$W/gen$m.c" >"$W/gen$m.log" 2>&1; echo $? >"$W/gen$m.rc"; fi
    grep -v '^compiled ' "$W/gen$m.log" >"$W/gen$m.log2"
  done
  if [ "$(cat "$W/gen0.rc")" != 0 ] || [ "$(cat "$W/gen1.rc")" != 0 ]; then
    if [ "$(cat "$W/gen0.rc")" = "$(cat "$W/gen1.rc")" ] && cmp -s "$W/gen0.log2" "$W/gen1.log2"; then echo "okreject $s"; rm -rf "$W"
    else echo "DIFF $s checker"; fi
    exit 0
  fi
  variants | while read -r name mode cc flags; do
    gc="$W/gen$mode.c"
    if ! build_variant "$name" "$cc" "$flags" "$W" "$gc"; then echo "BUILD $name" >>"$W/builds.txt"; fi
  done
  ref=boxed-gcc-O0; bad=""
  for v in $(variants | cut -d' ' -f1); do
    [ -f "$W/$v.rc" ] || { bad="$bad $v(nobuild)"; continue; }
    if [ "$v" != "$ref" ]; then
      cmp -s "$W/$ref.out" "$W/$v.out" && cmp -s "$W/$ref.err" "$W/$v.err" && cmp -s "$W/$ref.rc" "$W/$v.rc" || bad="$bad $v"
    fi
  done
  [ -f "$W/builds.txt" ] && bad="$bad $(tr '\n' ' ' <"$W/builds.txt")"
  if [ -z "$bad" ]; then
    if [ "$(cat "$W/$ref.rc")" = 0 ]; then echo "ok $s"; else
      case "$(head -c 300 "$W/$ref.err")" in *fault\[*) echo "okfault $s" ;; *) echo "okrun $s" ;; esac
    fi
    rm -rf "$W"
  else
    D="$ROOT/build/nine-build/$s"; rm -rf "$D"; mkdir -p "$D"; cp "$f" "$W"/* "$D"/ 2>/dev/null; [ -f "$(dirname "$f")/mx$s.hua" ] && cp "$(dirname "$f")/mx$s.hua" "$D"/; rm -rf "$W"
    echo "DIFF $s$bad"
  fi
  exit 0
fi

COUNT=2000; SEED0=1; JOBS=2; n=0
while [ $# -gt 0 ]; do
  case "$1" in -j) JOBS=$2; shift 2 ;; --fails-weight) GEN_FAILS_WEIGHT=$2; export GEN_FAILS_WEIGHT; shift 2 ;; *) if [ $n -eq 0 ]; then COUNT=$1; elif [ $n -eq 1 ]; then SEED0=$1; fi; n=$((n + 1)); shift ;; esac
done
[ -x bin/hua ] || { echo "nine_build: missing bin/hua" >&2; exit 2; }
command -v gcc >/dev/null && command -v clang >/dev/null || { echo "nine_build: needs gcc and clang on PATH" >&2; exit 2; }
T=$(mktemp -d "${TMPDIR:-/tmp}/nbg.XXXXXX"); trap 'rm -rf "$T"' EXIT
sh hua.sh run tools/proof/gen_typed.hua -- "$T" "$COUNT" "$SEED0" || exit 2
ls "$T"/p*.hua | tr '\n' '\0' | xargs -0 -n 1 -P "$JOBS" sh "$0" --one >"$T/out"
ok=$(grep -c '^ok ' "$T/out"); fl=$(grep -c '^okfault' "$T/out"); rj=$(grep -c '^okreject' "$T/out"); rn=$(grep -c '^okrun' "$T/out"); d=$(grep -c '^DIFF' "$T/out")
grep '^DIFF' "$T/out" | sort
tot=$((ok + fl + rj + rn + d))
[ "$tot" -eq "$COUNT" ] || { echo "nine_build: $((COUNT - tot)) program(s) produced no result"; d=$((d + COUNT - tot)); }
share=$(( (fl * 100 + COUNT / 2) / COUNT ))
[ "$tot" -gt 0 ] && [ "$tot" -eq "$COUNT" ] && [ "$d" -eq 0 ] && st=PASS || st=FAIL
echo "nine_build: $st: $COUNT programs (seeds $SEED0..$((SEED0 + COUNT - 1))), $d disagree; $fl ended in a fault ($share%), $ok ran clean, $rn ran clean with a non-zero exit, $rj rejected by the checker (same in every build)"
[ "$d" -eq 0 ]
