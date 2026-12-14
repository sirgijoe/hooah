#!/bin/sh
# The image plugin end to end (finish plan G3): real files on a real disk through the encoders, a second decoder (Pillow, when python3 has it) reading what the
# plugin wrote, the fuzz at scale (every prefix and 1600 changed-byte inputs of each of 66 files), the object cache and the cold build time, HUA_CC=cc, the
# bundled compiler, ASan/UBSan/LSan on Linux over the unit tests and the real-disk program, the symbol audit, and a compile-only check for the Windows,
# macOS and Linux targets (x86_64 and aarch64) with the bundled zig cc (see tools/toolchain.sh). Unit tests: plugins/image/tests/all.hua (run by run_manifest).
# The test files are compiler/tests/image_plugin/data (made by gen_fixtures.py, committed). Run from the repo root after ./bootstrap.sh:
#   sh compiler/tests/image_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
SRC=plugins/image/tests/real_disk.hua
DATA=compiler/tests/image_plugin/data
WANT=compiler/tests/image_plugin/real_disk.want
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL image_plugin: $1"; fail=1; }
same() {   # same <output file> <label>
  grep -v "^compiled " "$1" > "$1.f"; cmp -s "$WANT" "$1.f" || { bad "$2 printed a different list than $WANT:"; diff "$WANT" "$1.f" | head -8; }
}
newdir() { d="$T/d$$.$1"; rm -rf "$d"; mkdir -p "$d"; echo "$d"; }
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.before"

# 1 the default compiler (the bundled zig cc when it is installed, else cc); this also compiles stb for the first time unless it is cached
D=$(newdir 1); s0=$(date +%s)
./hua.sh run "$SRC" -- "$DATA" "$D" 2>/dev/null > "$T/out1"; same "$T/out1" "default compiler"
echo "note image_plugin: default compiler, build and run of real_disk (with the fuzz): $(( $(date +%s) - s0 )) s (includes the cold compile of the plugin when it was not cached)"
# 1b a second decoder reads what the plugin wrote
if command -v python3 >/dev/null 2>&1; then
  python3 -I compiler/tests/image_plugin/pillow_check.py "$DATA" "$D" > "$T/pil" 2>&1 || bad "$(cat "$T/pil")"
  tail -n 1 "$T/pil" | sed 's/^/note image_plugin: /'
else echo "note image_plugin: python3 not installed; the Pillow cross-check skipped"; fi
# 2 HUA_CC=cc works too
if CCB=$(command -v cc || command -v gcc || command -v clang); then
  D=$(newdir 2); HUA_CC="$CCB" ./hua.sh run "$SRC" -- "$DATA" "$D" 2>/dev/null > "$T/out2"; same "$T/out2" "HUA_CC=$CCB"
else echo "note image_plugin: no installed cc; HUA_CC check skipped"; CCB=""; fi
# 3 the object cache: the plugin's C (stb) is compiled once, the second build compiles none of it
if [ -n "$CCB" ]; then
  printf '#!/bin/sh\necho "$*" >> "%s/cclog"\nexec "%s" "$@"\n' "$T" "$CCB" > "$T/wrap"; chmod +x "$T/wrap"; : > "$T/cclog"
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b1" >/dev/null 2>&1 || bad "build with a logging compiler failed"
  n1=$(grep -c 'native/shim.c' "$T/cclog")
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b2" >/dev/null 2>&1 || bad "second build failed"
  n2=$(grep -c 'native/shim.c' "$T/cclog")
  [ "$n1" -le 1 ] || bad "the first build compiled the image plugin $n1 times (want at most 1)"
  [ "$n2" = "$n1" ] || bad "the second build compiled the image plugin again (cache miss: $n2 compiles in all)"
  D=$(newdir 3); "$T/b2" "$DATA" "$D" > "$T/out3" 2>/dev/null; same "$T/out3" "the cached build"
  true
  printf 'rule main(sys)\n    sys.print("hi")\nend\n' > "$T/plain.hua"
  HUA_CC="$CCB" ./hua.sh build "$T/plain.hua" -o "$T/plain" >/dev/null 2>&1 && echo "note image_plugin: a program with no plugin, same compiler, is $(wc -c < "$T/plain" | tr -d ' ') bytes"
  HUA_CC="$CCB" ./hua.sh build "$SRC" -o "$T/withimg" >/dev/null 2>&1 && echo "note image_plugin: the real_disk program, same compiler, is $(wc -c < "$T/withimg" | tr -d ' ') bytes"
fi
# 4 sanitizers: the unit tests and the real-disk program (Linux, needs an installed cc with the sanitizers). stb itself has two known harmless signed
# overflows on corrupt input (the JPEG IDCT multiplies up values from a hostile file, stb_image.h line 2501; the JPEG writer shifts a positive int into
# the sign bit, stb_image_write.h line 1263): clang is used when it is installed with an ignore list that lets exactly those two checks skip the
# vendored headers, so the shim's own arithmetic stays checked; with gcc (no ignore lists) those two checks are off for the whole file.
SANCC=""; printf 'int main(void){return 0;}' > "$T/s.c"
for cand in "$(command -v clang)" "$CCB"; do
  [ -n "$cand" ] && "$cand" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null && { SANCC=$cand; break; }
done
if [ -n "$SANCC" ]; then
  RT="$ROOT/compiler/runtime"; PL="$ROOT/plugins/image"
  SANFLAGS="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
  printf '[signed-integer-overflow]\nsrc:*/plugins/image/vendor/stb_image.h\nsrc:*/plugins/image/vendor/stb_image_write.h\n[shift-base]\nsrc:*/plugins/image/vendor/stb_image.h\nsrc:*/plugins/image/vendor/stb_image_write.h\n' > "$T/ignore.txt"
  if "$SANCC" $SANFLAGS -fsanitize-ignorelist="$T/ignore.txt" "$T/s.c" -o "$T/s.out" 2>/dev/null; then SANFLAGS="$SANFLAGS -fsanitize-ignorelist=$T/ignore.txt"
  else SANFLAGS="$SANFLAGS -fno-sanitize=signed-integer-overflow,shift-base"; echo "note image_plugin: $SANCC has no sanitizer ignore lists: signed overflow and shift-base are not checked in the sanitizer run"; fi
  san() {   # san <mode: build|test> <hua file> <name> <args...>
    mode=$1; file=$2; name=$3; shift 3
    "$ROOT/bin/hua" "$mode" "$file" "$T/$name.c" >/dev/null 2>&1 || { bad "the compiler rejected $file"; return; }
    "$SANCC" -std=gnu11 -O1 -g -w $SANFLAGS -DHUA_LEAK_CHECK -I"$RT" -I"$PL/vendor" -include "$T/$name.c.image.gen.h" "$T/$name.c" "$RT/hua_rt.c" "$PL/native/shim.c" -lm -o "$T/$name.bin" 2>"$T/$name.cc.err" || { bad "sanitizer build of $file failed: $(head -3 "$T/$name.cc.err")"; return; }
    ASAN_OPTIONS=detect_leaks=1 "$T/$name.bin" "$@" > "$T/$name.out" 2> "$T/$name.err"; rc=$?
    [ $rc -eq 0 ] || bad "$file under the sanitizers: exit $rc: $(head -8 "$T/$name.err")"
  }
  D=$(newdir 4); san build "$SRC" real "$DATA" "$D"; same "$T/real.out" "real_disk under the sanitizers"
  san test plugins/image/tests/all.hua unit
  grep -q ' passed, 0 failed' "$T/unit.out" || bad "image tests under the sanitizers: $(tail -2 "$T/unit.out")"
else echo "note image_plugin: sanitizers not available here; skipped"; fi
# 5 nothing in the plugin can reach a file, the network or a process: its symbol audit is current and its `needs` is empty
sh tools/plugin_audit.sh plugins/image --check >"$T/aud" 2>&1 || bad "image's symbol audit: $(cat "$T/aud")"
grep -q '"needs": \[\]' plugins/image/plugin.json || bad "the image plugin asks for a capability (plugin.json needs is not empty)"
for s in fopen open socket system popen getenv fork; do
  grep -qx "$s" plugins/image/native/AUDIT.txt && bad "the image plugin's C calls $s"
done
# 6 stb, the shim and the generated glue compile for every desktop target (compile only: nothing is run; -O0 keeps it quick)
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  "$ROOT/bin/hua" build "$SRC" "$T/x.c" >/dev/null 2>&1 || bad "cannot generate C for the cross checks"
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-macos aarch64-macos x86_64-linux-musl aarch64-linux-musl; do
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" -I"$ROOT/plugins/image/vendor" -include "$T/x.c.image.gen.h" "$ROOT/plugins/image/native/shim.c" -o "$T/shim.o" >"$T/x.out" 2>&1 || bad "the shim (with stb) does not compile for $tg: $(head -3 "$T/x.out")"
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" "$T/x.c" -o "$T/x.o" >"$T/x.out" 2>&1 || bad "the generated C does not compile for $tg: $(head -3 "$T/x.out")"
  done
  # warnings are errors in the shim (stb is quiet under -w only because it is third party; the shim must be clean without it)
  if [ -n "$CCB" ]; then
    "$CCB" -std=gnu11 -O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -I"$ROOT/compiler/runtime" -I"$ROOT/plugins/image/vendor" -include "$T/x.c.image.gen.h" -fsyntax-only "$ROOT/plugins/image/native/shim.c" >"$T/w.out" 2>&1
    grep -E 'shim\.c:[0-9]+:[0-9]+: (warning|error)' "$T/w.out" > "$T/w.lines" && bad "the shim has warnings: $(head -3 "$T/w.lines")"
  fi
else echo "note image_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
# the work this script made in the shared cache goes away again
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.after"
comm -13 "$T/plug.before" "$T/plug.after" | while read -r d; do rm -rf "$ROOT/build/plug/$d"; done
[ $fail -eq 0 ] && echo "ok   image_plugin"; exit $fail
