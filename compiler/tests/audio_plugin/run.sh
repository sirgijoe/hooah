#!/bin/sh
# The audio plugin end to end (finish plan G4): real files on a real disk, the object cache and the cold build time, HUA_CC=cc, the bundled
# compiler, ASan/UBSan/LSan on Linux (the unit tests, the real-disk program and a direct fuzz of the C: every prefix and many damaged copies of
# every fixture), the symbol audit, and a compile-only check for the Windows, macOS and Linux targets with the bundled zig cc (see tools/toolchain.sh).
# Unit tests: plugins/audio/tests/all.hua (run by run_manifest). AUDIO_FUZZ=<n> sets the damaged copies per file (default 4000; 150000 for a long run).
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/audio_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
SRC=plugins/audio/tests/real_disk.hua
FUZZC=compiler/tests/audio_plugin/fuzz.c
FIX=plugins/audio/tests/fixtures.hua
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL audio_plugin: $1"; fail=1; }
command -v base64 >/dev/null 2>&1 || { echo "note audio_plugin: base64 not installed; skipped"; exit 0; }
# the fixtures as real files (fixtures.hua holds them as base64 constants: NAME = "....")
mkdir "$T/fx"
sed -n 's/^\([A-Z0-9_]*\) = "\(.*\)"$/\1 \2/p' "$FIX" | while read -r name b64; do
  low=$(printf '%s' "$name" | tr 'A-Z' 'a-z'); printf '%s' "$b64" | base64 -d > "$T/fx/$low.bin"
done
[ -s "$T/fx/ogg_stereo.bin" ] && [ -s "$T/fx/mp3_stereo.bin" ] || { bad "could not extract the fixtures from $FIX"; exit 1; }
mk_disk() {   # mk_disk <folder>: the files real_disk.hua reads
  mkdir -p "$1"; F="$T/fx"
  cp "$F/wav_stereo16.bin" "$1/stereo.wav"; cp "$F/flac_stereo.bin" "$1/stereo.flac"; cp "$F/ogg_stereo.bin" "$1/stereo.ogg"
  cp "$F/mp3_stereo.bin" "$1/stereo.mp3"; cp "$F/mp3_id3.bin" "$1/id3.mp3"; cp "$F/ogg_opus.bin" "$1/opus.ogg"
  head -c 100 "$F/wav_mono16.bin" > "$1/cut.wav"; echo "just some notes" > "$1/notes.txt"; : > "$1/empty.bin"
}
cat > "$T/want" <<'WANT'
stereo wav: 2 22050 64 wav
stereo flac: 2 44100 400 flac
stereo ogg: 2 44100 800 ogg
stereo mp3: 2 24000 2880 mp3
mono mp3 with ID3: 1 22050 5760 mp3
not audio: Unsupported unknown
empty file: BadData unknown
missing file: cannot read
a folder: cannot read
opus in ogg: Unsupported ogg
wav cut short: BadData wav
wrote out.wav: 136 bytes, read back 1 16000 46, same samples: true
duration 0.0029
flac to wav and back identical: true
limit 799 frames: TooBig
done
WANT
same() {   # same <output file> <label>
  grep -v "^compiled " "$1" > "$1.f"; cmp -s "$T/want" "$1.f" || { bad "$2 printed:"; cat "$1"; }
}
newdir() { d="$T/d$$.$1"; rm -rf "$d"; mk_disk "$d"; echo "$d"; }
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.before"

# 1 the default compiler (the bundled zig cc when it is installed, else cc); this also compiles the decoders for the first time unless they are cached
D=$(newdir 1); s0=$(date +%s)
./hua.sh run "$SRC" -- "$D" 2>/dev/null > "$T/out1"; same "$T/out1" "default compiler"
echo "note audio_plugin: default compiler, build and run of real_disk: $(( $(date +%s) - s0 )) s (about the cold compile of the four decoders when they were not cached)"
# 2 HUA_CC=cc works too
if CCB=$(command -v cc || command -v gcc || command -v clang); then
  D=$(newdir 2); HUA_CC="$CCB" ./hua.sh run "$SRC" -- "$D" 2>/dev/null > "$T/out2"; same "$T/out2" "HUA_CC=$CCB"
else echo "note audio_plugin: no installed cc; HUA_CC check skipped"; CCB=""; fi
# 3 the object cache: the plugin's C (shim and decoders) is compiled once, the second build compiles none of it
if [ -n "$CCB" ]; then
  printf '#!/bin/sh\necho "$*" >> "%s/cclog"\nexec "%s" "$@"\n' "$T" "$CCB" > "$T/wrap"; chmod +x "$T/wrap"; : > "$T/cclog"
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b1" >/dev/null 2>&1 || bad "build with a logging compiler failed"
  n1=$(grep -c 'native/shim.c' "$T/cclog")
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b2" >/dev/null 2>&1 || bad "second build failed"
  n2=$(grep -c 'native/shim.c' "$T/cclog")
  [ "$n1" -le 1 ] || bad "the first build compiled the audio C $n1 times (want at most 1)"
  [ "$n2" = "$n1" ] || bad "the second build compiled the audio C again (cache miss: $n2 compiles in all)"
  grep 'native/shim.c' "$T/cclog" | grep -q -- '-DSTB_VORBIS_NO_STDIO=1' || [ "$n1" = 0 ] || bad "the audio C was compiled without STB_VORBIS_NO_STDIO"
  grep 'native/shim.c' "$T/cclog" | grep -q -- '-DNDEBUG=1' || [ "$n1" = 0 ] || bad "the audio C was compiled without NDEBUG"
  D=$(newdir 3); "$T/b2" "$D" > "$T/out3" 2>/dev/null; same "$T/out3" "the cached build"
  echo "note audio_plugin: the program built with the four decoders is $(wc -c < "$T/b2" | tr -d ' ') bytes"
fi
# 4 sanitizers: the unit tests, the real-disk program, and a direct fuzz of the C (Linux, needs an installed cc with the sanitizers).
# Every UBSan check is on, signed overflow and shift-base included: dr_flac's 32-bit predictor (patch 3) and stb_vorbis (patches 4 and 5) were patched so a corrupt stream no longer overflows (see vendor/SOURCE.txt).
if [ -n "$CCB" ] && printf 'int main(void){return 0;}' > "$T/s.c" && "$CCB" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null; then
  ASAN_OPTS=$(sh "$ROOT/tools/san_opts.sh" "$T/s.out" "allocator_may_return_null=1")
  RT="$ROOT/compiler/runtime"; PL="$ROOT/plugins/audio"
  DEFS=$(sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "$PL/plugin.json" | tr -d '"' | tr ',' ' ')
  dargs=""; for d in $DEFS; do dargs="$dargs -D$d"; done
  SAN="-fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=undefined,float-cast-overflow -fno-omit-frame-pointer"
  san() {   # san <mode: build|test> <hua file> <name> <args...>
    mode=$1; file=$2; name=$3; shift 3
    "$ROOT/bin/hua" "$mode" "$file" "$T/$name.c" >/dev/null 2>&1 || { bad "the compiler rejected $file"; return; }
    "$CCB" -std=gnu11 -O1 -g -w $SAN -DHUA_LEAK_CHECK $dargs -I"$RT" -I"$PL/vendor" -include "$T/$name.c.audio.gen.h" "$T/$name.c" "$RT/hua_rt.c" "$PL/native/shim.c" -lm -o "$T/$name.bin" 2>"$T/$name.cc.err" || { bad "sanitizer build of $file failed: $(head -3 "$T/$name.cc.err")"; return; }
    ASAN_OPTIONS="$ASAN_OPTS" "$T/$name.bin" "$@" > "$T/$name.out" 2> "$T/$name.err"; rc=$?
    [ $rc -eq 0 ] || bad "$file under the sanitizers: exit $rc: $(head -8 "$T/$name.err")"
  }
  D=$(newdir 4); san build "$SRC" real "$D"; same "$T/real.out" "real_disk under the sanitizers"
  san test plugins/audio/tests/all.hua unit
  grep -q ' passed, 0 failed' "$T/unit.out" || bad "audio tests under the sanitizers: $(tail -2 "$T/unit.out")"
  # the C straight at damaged files: every prefix, then AUDIO_FUZZ random edits of each fixture
  "$CCB" -std=gnu11 -O1 -g -w $SAN $dargs -I"$RT" -I"$PL/vendor" "$FUZZC" "$PL/native/shim.c" -lm -o "$T/fuzz" 2>"$T/fuzz.cc.err" || bad "the fuzz program does not build: $(head -3 "$T/fuzz.cc.err")"
  if [ -x "$T/fuzz" ]; then
    FILES=""; for n in wav_mono16 wav_stereo16 wav_u8 wav_s24 wav_f32 wav_8ch flac_mono flac_stereo flac_s24 ogg_mono ogg_stereo ogg_opus ogg_flac mp3_mono mp3_stereo mp3_id3; do FILES="$FILES $T/fx/$n.bin"; done
    ASAN_OPTIONS="$ASAN_OPTS" "$T/fuzz" "${AUDIO_FUZZ:-4000}" 1 $FILES > "$T/fuzz.out" 2>&1 || bad "the fuzz run failed: $(tail -12 "$T/fuzz.out")"
    grep -q '^fuzz done' "$T/fuzz.out" || bad "the fuzz run did not finish"
    echo "note audio_plugin: $(tail -1 "$T/fuzz.out")"
  fi
else echo "note audio_plugin: sanitizers not available here; skipped"; fi
# 5 the symbol audit: audio's recorded audit is current (it needs nothing: no file, network, clock or process)
sh tools/plugin_audit.sh plugins/audio --check >"$T/aud" 2>&1 || bad "audio's symbol audit: $(cat "$T/aud")"
# 6 the shim (with the four decoders in it) and the generated glue compile for Windows, macOS and Linux (compile only: nothing is run; -O1 keeps it quick)
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  "$ROOT/bin/hua" build "$SRC" "$T/x.c" >/dev/null 2>&1 || bad "cannot generate C for the cross checks"
  DEFS=$(sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "$ROOT/plugins/audio/plugin.json" | tr -d '"' | tr ',' ' ')
  dargs=""; for d in $DEFS; do dargs="$dargs -D$d"; done
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-macos aarch64-macos x86_64-linux-gnu aarch64-linux-gnu x86_64-linux-musl aarch64-linux-musl; do
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c $dargs -I"$ROOT/compiler/runtime" -I"$ROOT/plugins/audio/vendor" -include "$T/x.c.audio.gen.h" "$ROOT/plugins/audio/native/shim.c" -o "$T/shim.o" >"$T/x.out" 2>&1 || bad "the audio C does not compile for $tg: $(head -3 "$T/x.out")"
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" "$T/x.c" -o "$T/x.o" >"$T/x.out" 2>&1 || bad "the generated C does not compile for $tg: $(head -3 "$T/x.out")"
  done
else echo "note audio_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
# the work this script made in the shared cache goes away again
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.after"
comm -13 "$T/plug.before" "$T/plug.after" | while read -r d; do rm -rf "$ROOT/build/plug/$d"; done
[ $fail -eq 0 ] && echo "ok   audio_plugin"; exit $fail
