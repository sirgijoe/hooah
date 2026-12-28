#!/bin/sh
# The crypto plugin beyond its unit tests (plugins/crypto/tests/all.hua): the RFC 7914 vectors of the parts of scrypt (kat.c), fresh keys and
# signatures from openssl with every byte changed (live.hua), a program with `tls` and `crypto`, the time of the default password hash, all
# of it under the sanitizers, the symbol audit, and the C for the other targets (compile only). Windows twin: run.ps1.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/crypto_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
D=compiler/tests/crypto_plugin; PL=plugins/crypto; RT=compiler/runtime
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); fail=0; trap 'rm -rf "$T"' EXIT
bad() { echo "FAIL crypto_plugin: $1"; fail=1; }

# 1 a program with both plugins, and the default hash (five runs, the middle one)
o=$(./hua.sh test $D/both.hua 2>&1) || bad "tls and crypto in one program: $(echo "$o" | tail -5)"
o=$(./hua.sh run $D/speed.hua 2>&1) || bad "speed.hua: $o"
ms=$(echo "$o" | sort -n | sed -n 3p); case "$ms" in ''|*[!0-9]*) bad "speed.hua printed: $o"; ms=0 ;; esac
[ "$ms" -ge 20 ] && [ "$ms" -le 3000 ] || bad "the default password hash takes $ms ms"
echo "note crypto_plugin: the default password hash takes $ms ms"

# 2 fresh keys
LIVE=""
if command -v openssl >/dev/null 2>&1; then
  if sh $D/gen_fixtures.sh "$T/fx" >"$T/gen" 2>&1; then
    LIVE=1
    ./hua.sh build $D/live.hua -o "$T/live" >"$T/build" 2>&1 || bad "live.hua does not build: $(tail -5 "$T/build")"
    o=$("$T/live" "$T/fx" 2>&1) || bad "live.hua: $(echo "$o" | tail -3)"
    case "$o" in "ok 25 "*) echo "note crypto_plugin: fresh openssl signatures: $o" ;; *) bad "fresh openssl signatures: $(echo "$o" | head -5)" ;; esac
  else echo "note crypto_plugin: this openssl cannot make the fixtures; fresh keys skipped: $(tail -2 "$T/gen")"; fi
else echo "note crypto_plugin: openssl is not installed; fresh keys skipped"; fi

# 3 the parts of scrypt
CCB=$(command -v cc || command -v gcc || command -v clang)
if [ -n "$CCB" ]; then
  "$CCB" -std=gnu11 -O2 -Wall -Wextra -Werror -I$RT -I$PL/vendor/monocypher $D/kat.c -o "$T/kat" 2>"$T/e" || bad "kat.c: $(head -5 "$T/e")"
  o=$("$T/kat"); [ "$o" = "3 vectors" ] || bad "the parts of scrypt: $o"
fi

# 4 the sanitizers (Linux)
SANCC=""; printf 'int main(void){return 0;}' > "$T/s.c"
[ "$(uname)" = Linux ] && for cand in "$(command -v clang)" "$CCB"; do
  [ -n "$cand" ] && "$cand" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null && { SANCC=$cand; break; }
done
if [ -n "$SANCC" ]; then
  SANFLAGS="-std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined"
  list() { tr -d '\n ' < "plugins/$1/plugin.json" | sed -n "s/.*\"$2\":\[\([^]]*\)\].*/\1/p" | tr -d '"' | tr ',' ' '; }
  mkdir "$T/o"
  san() {   # san <build|test> <hua file> <name>
    bin/hua "$1" "$2" "$T/$3.c" >/dev/null 2>&1 || { bad "the compiler rejected $2"; return 1; }
    if [ ! -f "$T/o/done" ]; then
      for p in tls crypto; do
        incs="-I$RT"; for i in $(list $p include); do incs="$incs -Iplugins/$p/$i"; done
        for s in $(list $p sources); do echo "$SANCC $SANFLAGS $incs -include $T/$3.c.$p.gen.h -c plugins/$p/$s -o $T/o/$p.$(echo "$s" | tr '/' '_').o"; done
      done > "$T/jobs"
      xargs -P 4 -I{} sh -c '{}' < "$T/jobs" 2>"$T/e" || { bad "sanitizer build: $(head -3 "$T/e")"; return 1; }
      : > "$T/o/done"
    fi
    "$SANCC" $SANFLAGS -DHUA_LEAK_CHECK -I$RT "$T/$3.c" $RT/hua_rt.c "$T"/o/*.o -lm -ldl -o "$T/$3.bin" 2>"$T/e" || { bad "sanitizer link of $2: $(head -3 "$T/e")"; return 1; }
  }
  ASAN_OPTIONS=$(sh tools/san_opts.sh "$T/s.out" "exitcode=86"); export ASAN_OPTIONS UBSAN_OPTIONS=halt_on_error=1:exitcode=87:print_stacktrace=1
  if san test $PL/tests/all.hua unit; then
    "$T/unit.bin" >"$T/out" 2>"$T/e"; rc=$?
    [ $rc -eq 0 ] && grep -q ' passed, 0 failed' "$T/out" || bad "unit tests under the sanitizers: exit $rc: $(tail -2 "$T/out"; head -8 "$T/e")"
  fi
  if [ -n "$LIVE" ] && san build $D/live.hua lsan; then
    o=$("$T/lsan.bin" "$T/fx" 2>"$T/e") || bad "live.hua under the sanitizers: $(head -8 "$T/e")"
    case "$o" in "ok 25 "*) ;; *) bad "live.hua under the sanitizers: $(echo "$o" | head -5)" ;; esac
  fi
else echo "note crypto_plugin: sanitizers not available here; skipped"; fi

# 5 the symbol audit, and that the C asks the system for nothing
sh tools/plugin_audit.sh $PL --check >"$T/aud" 2>&1 || bad "symbol audit: $(cat "$T/aud")"

# 6 the C for the other targets (compile only; tls's own sources are covered by tls_plugin, checksig.c included)
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  bin/hua build $D/speed.hua "$T/x.c" >/dev/null 2>&1
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-macos aarch64-macos x86_64-linux-musl aarch64-linux-gnu; do
    for s in native/shim.c vendor/monocypher/monocypher.c vendor/monocypher/monocypher-ed25519.c; do
      "$RZ" cc -target $tg -std=gnu11 -O1 -Wall -c -I$RT -I$PL/vendor/monocypher -include "$T/x.c.crypto.gen.h" $PL/$s -o "$T/x.o" >"$T/e" 2>&1 || bad "$s does not compile for $tg: $(head -3 "$T/e")"
    done
  done
else echo "note crypto_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
[ $fail -eq 0 ] && echo "ok   crypto_plugin"; exit $fail
