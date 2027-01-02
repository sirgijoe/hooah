#!/bin/sh
# The tls plugin end to end (finish plan G1 / phase 8): real TCP and real TLS against `openssl s_server` with a throwaway CA made here
# (good certificates, wrong host name, expired, untrusted, a 3 MB transfer, a stalled peer, a refused port, a close without close_notify),
# the garbage fuzz of the record layer from a socket under ASan/UBSan/LSan (byte flips, cuts and random records on a live handshake),
# the unit tests under the sanitizers, the object cache and the cold build time, the symbol audit, and a compile-only check for the Windows,
# macOS and Linux targets (x86_64 and aarch64) with the bundled zig cc (see tools/toolchain.sh). Unit tests: plugins/tls/tests/all.hua
# (119 examples over net.fake(), run by run_manifest). Needs openssl; python3 (standard library) runs the helper servers: without it those
# checks are skipped with a note. Run from the repo root after ./bootstrap.sh:  sh compiler/tests/tls_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
SRC=plugins/tls/tests/real_net.hua
HERE=compiler/tests/tls_plugin
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); PIDS=""; fail=0
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null; done; rm -rf "$T"; }
trap cleanup EXIT
bad() { echo "FAIL tls_plugin: $1"; fail=1; }
command -v openssl >/dev/null 2>&1 || { echo "note tls_plugin: openssl is not installed; the real-socket checks are skipped"; exit 0; }
PY=$(command -v python3 || true)
BASE=$((20000 + $$ % 20000)); NP=0
nextport() { NP=$((NP + 1)); PORT=$((BASE + NP)); }
waitport() { i=0; while [ $i -lt 300 ]; do
    if command -v nc >/dev/null 2>&1; then nc -z 127.0.0.1 "$1" >/dev/null 2>&1 && return 0
    elif [ -n "$PY" ]; then "$PY" -I -c "import socket,sys;socket.create_connection(('127.0.0.1',int(sys.argv[1])),1)" "$1" >/dev/null 2>&1 && return 0
    else sleep 2; return 0; fi
    i=$((i + 1)); sleep 0.1; done; return 1; }

# the python helpers print `ready` once they are listening; wait for that (up to 30 s), and take another port if one dies
pyserve() {   # pyserve <mode> <args after the port>: starts tls_server.py, sets PORT
  mode=$1; shift; try=0
  while [ $try -lt 3 ]; do try=$((try + 1)); nextport; log="$T/py.$PORT.log"
    "$PY" -I "$HERE/tls_server.py" "$mode" "$PORT" "$@" >"$log" 2>&1 & pid=$!; PIDS="$PIDS $pid"
    i=0; while [ $i -lt 300 ] && kill -0 "$pid" 2>/dev/null; do grep -q '^ready' "$log" && return 0; i=$((i + 1)); sleep 0.1; done
  done
  bad "tls_server.py $mode did not start: $(tail -3 "$log")"; return 1
}

# 0 the throwaway CA and certificates; a 3 MB file to fetch
sh "$HERE/gen_fixtures.sh" "$T/fx" || { bad "gen_fixtures.sh failed"; exit 1; }
FX="$T/fx"; head -c 3000000 /dev/urandom > "$FX/big.bin"; printf 'small body' > "$FX/small.bin"; : > "$FX/empty.pem"

# 1 build the client with the default compiler (the bundled zig cc when installed); this compiles Mbed TLS for the first time unless it is cached
s0=$(date +%s)
./hua.sh build "$SRC" -o "$T/rn" >"$T/build.out" 2>&1 || { bad "building real_net failed: $(tail -3 "$T/build.out")"; exit 1; }
echo "note tls_plugin: default compiler, build of real_net: $(( $(date +%s) - s0 )) s (about the cold Mbed TLS compile when it was not cached)"
echo "note tls_plugin: the real_net program built with Mbed TLS is $(wc -c < "$T/rn" | tr -d ' ') bytes"
printf 'rule main(sys)\n    sys.print("hi")\nend\n' > "$T/plain.hua"
./hua.sh build "$T/plain.hua" -o "$T/plain" >/dev/null 2>&1 && echo "note tls_plugin: a program with no plugin is $(wc -c < "$T/plain" | tr -d ' ') bytes"

# 2 real servers (openssl s_server -WWW serves files from the current folder)
serve() {   # serve <name> <cert> <key>: starts a server, sets PORT_<name>
  nextport; p=$PORT; (cd "$FX" && exec openssl s_server -accept "$p" -cert "$2" -key "$3" -WWW -quiet >"$T/srv.$1.log" 2>&1) &
  PIDS="$PIDS $!"; waitport "$p" || bad "openssl s_server for $1 did not start"; eval "PORT_$1=$p"
}
serve ec ec.pem ec.key; serve rsa rsa.pem rsa.key; serve named named.pem named.key; serve expired expired.pem expired.key; serve rogue rogue.pem rogue.key; serve clientonly clientonly.pem clientonly.key
run() { timeout 60 "$T/rn" "$@" 2>&1; }   # run <scenario> <host> <port> <roots> [path]
expect() {  # expect <label> <wanted substring> <output>
  case "$3" in *"$2"*) ;; *) bad "$1: wanted \"$2\", got: $(echo "$3" | head -3)";; esac
}
# reference: what a second TLS client (openssl s_client) reads from the same server
ref() { printf 'GET %s HTTP/1.0\r\n\r\n' "$2" | openssl s_client -quiet -ign_eof -CAfile "$FX/ca.pem" -connect "127.0.0.1:$1" 2>/dev/null | sha256sum | cut -d' ' -f1; }

o=$(run get localhost "$PORT_ec" "$FX/ca.pem" /big.bin); expect "ec server, host localhost" "get ok" "$o"
want=$(ref "$PORT_ec" /big.bin); case "$o" in *"sha256 $want"*) ;; *) bad "the 3 MB transfer differs from openssl s_client's copy";; esac
case "$o" in *"read 30000"*) ;; *) bad "the 3 MB transfer read the wrong number of bytes: $(echo "$o" | head -1)";; esac
# LibreSSL's s_server -WWW (macOS /usr/bin/openssl) closes without sending close_notify, and the program must say so
if openssl version | grep -q LibreSSL; then expect "the server's close without close_notify is reported" "without close_notify" "$o"
else expect "clean end" "end clean" "$o"; fi
o=$(run get 127.0.0.1 "$PORT_ec" "$FX/ca.pem" /small.bin); expect "ec server by IP address" "get ok" "$o"
o=$(run get localhost "$PORT_rsa" "$FX/ca.pem" /big.bin); expect "rsa server" "get ok" "$o"
want=$(ref "$PORT_rsa" /big.bin); case "$o" in *"sha256 $want"*) ;; *) bad "the rsa 3 MB transfer differs";; esac
o=$(run get 127.0.0.1 "$PORT_named" "$FX/ca.pem"); expect "wrong host name" "BadCert" "$o"
case "$o" in *"get ok"*) bad "a wrong host name was accepted";; esac
o=$(run get localhost "$PORT_expired" "$FX/ca.pem"); expect "expired certificate" "BadCert" "$o"; expect "expired certificate says why" "expired" "$o"
o=$(run get localhost "$PORT_rogue" "$FX/ca.pem"); expect "untrusted certificate" "BadCert" "$o"
o=$(run get localhost "$PORT_clientonly" "$FX/ca.pem"); expect "a certificate for clients only" "BadCert" "$o"; expect "a certificate for clients only says why" "extendedKeyUsage" "$o"
o=$(run get localhost "$PORT_ec" "$FX/other.pem"); expect "right server, other CA trusted" "BadCert" "$o"
o=$(run get localhost "$PORT_ec" "$FX/empty.pem"); expect "no roots at all" "connect failed" "$o"
case "$o" in *"get ok"*) bad "an empty root list accepted a server";; esac
# a roots file with no certificate in it
o=$(timeout 60 "$T/rn" get localhost "$PORT_ec" /dev/null 2>&1); expect "an empty roots file" "connect failed: Io" "$o"
# a closed port
nextport; dead=$PORT; o=$(run get 127.0.0.1 "$dead" "$FX/ca.pem"); expect "refused port" "Connect" "$o"
# a name that does not exist (skipped when the sandbox answers every name)
o=$(run get no-such-host.invalid 443 "$FX/ca.pem"); case "$o" in *Resolve*|*Connect*) ;; *) bad "an unknown host name: $(echo "$o" | head -2)";; esac

# 3 helper servers: a stalled peer, a close without close_notify, a close with it
if [ -n "$PY" ]; then
  pyserve silent 30; p=$PORT
  s1=$(date +%s); o=$(run get 127.0.0.1 "$p" "$FX/ca.pem"); expect "a stalled peer" "Timeout" "$o"
  [ $(( $(date +%s) - s1 )) -lt 20 ] || bad "the stalled peer took too long to time out"
  pyserve trunc "$FX/ec.pem" "$FX/ec.key" 0; p=$PORT
  o=$(run get localhost "$p" "$FX/ca.pem"); expect "early close: the data" "read 31 bytes" "$o"; expect "early close is reported" "without close_notify" "$o"
  pyserve trunc "$FX/ec.pem" "$FX/ec.key" 1; p=$PORT
  o=$(run get localhost "$p" "$FX/ca.pem"); expect "clean close: the data" "read 31 bytes" "$o"; expect "clean close is clean" "end clean" "$o"
else echo "note tls_plugin: python3 not installed; the stalled-peer, early-close and fuzz checks are skipped"; fi

# 4 HUA_CC=cc works too, and the object cache: Mbed TLS is compiled once, the second build compiles none of it
if CCB=$(command -v cc || command -v gcc || command -v clang); then
  HUA_CC="$CCB" ./hua.sh build "$SRC" -o "$T/rn.cc" >/dev/null 2>&1 || bad "HUA_CC=$CCB build failed"
  o=$(timeout 60 "$T/rn.cc" get localhost "$PORT_ec" "$FX/ca.pem" /small.bin 2>&1); expect "HUA_CC=$CCB build works over a real socket" "get ok" "$o"
  printf '#!/bin/sh\necho "$*" >> "%s/cclog"\nexec "%s" "$@"\n' "$T" "$CCB" > "$T/wrap"; chmod +x "$T/wrap"; : > "$T/cclog"
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b1" >/dev/null 2>&1 || bad "build with a logging compiler failed"
  n1=$(grep -c 'ssl_tls.c' "$T/cclog")
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b2" >/dev/null 2>&1 || bad "second build failed"
  n2=$(grep -c 'ssl_tls.c' "$T/cclog")
  [ "$n1" -le 1 ] || bad "the first build compiled Mbed TLS $n1 times (want at most 1)"
  [ "$n2" = "$n1" ] || bad "the second build compiled Mbed TLS again (cache miss: $n2 compiles in all)"
else CCB=""; echo "note tls_plugin: no installed cc; the HUA_CC and cache checks are skipped"; fi

# 5 sanitizers: the unit tests, and the fuzz of the record layer from a socket (Linux, needs an installed cc with the sanitizers)
SANCC=""; printf 'int main(void){return 0;}' > "$T/s.c"
for cand in "$(command -v clang)" "$CCB"; do
  [ -n "$cand" ] && "$cand" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null && { SANCC=$cand; break; }
done
if [ -n "$SANCC" ]; then
  RT="$ROOT/compiler/runtime"; PL="$ROOT/plugins/tls"
  SANFLAGS="-fsanitize=address,undefined -fno-sanitize-recover=undefined"
  PSRCS=$(sed -n 's/.*"sources": *\[\([^]]*\)\].*/\1/p' "$PL/plugin.json" | tr -d '" ' | tr ',' ' ')
  [ -n "$PSRCS" ] || PSRCS=$(tr -d '\n ' < "$PL/plugin.json" | sed -n 's/.*"sources":\[\([^]]*\)\].*/\1/p' | tr -d '"' | tr ',' ' ')
  PINC_DIRS=$(tr -d '\n ' < "$PL/plugin.json" | sed -n 's/.*"include":\[\([^]]*\)\].*/\1/p' | tr -d '"' | tr ',' ' ')
  san() {   # san <mode: build|test> <hua file> <name>
    mode=$1; file=$2; name=$3
    "$ROOT/bin/hua" "$mode" "$file" "$T/$name.c" >/dev/null 2>&1 || { bad "the compiler rejected $file"; return 1; }
    objs=""; for s in $PSRCS; do
      o="$T/san.$(echo "$s" | tr '/' '_').o"
      if [ ! -f "$o" ]; then
        set -- -std=gnu11 -O1 -g -w $SANFLAGS -I"$RT"
        for d in $PINC_DIRS; do set -- "$@" "-I$PL/$d"; done
        "$SANCC" "$@" -include "$T/$name.c.tls.gen.h" -c "$PL/$s" -o "$o" 2>"$T/san.err" || { bad "sanitizer build of $s failed: $(head -3 "$T/san.err")"; return 1; }
      fi
      objs="$objs $o"; done
    "$SANCC" -std=gnu11 -O1 -g -w $SANFLAGS -DHUA_LEAK_CHECK -I"$RT" "$T/$name.c" "$RT/hua_rt.c" $objs -lm -ldl -o "$T/$name.bin" 2>"$T/$name.cc.err" || { bad "sanitizer link of $file failed: $(head -3 "$T/$name.cc.err")"; return 1; }
  }
  ASAN_OPTIONS=$(sh "$ROOT/tools/san_opts.sh" "$T/s.out" "exitcode=86")
  export ASAN_OPTIONS UBSAN_OPTIONS=halt_on_error=1:exitcode=87:print_stacktrace=1
  if san test plugins/tls/tests/all.hua unit; then
    "$T/unit.bin" > "$T/unit.out" 2> "$T/unit.err"; rc=$?
    [ $rc -eq 0 ] || bad "plugins/tls/tests/all.hua under the sanitizers: exit $rc: $(head -8 "$T/unit.err")"
    grep -q ' passed, 0 failed' "$T/unit.out" || bad "tls tests under the sanitizers: $(tail -2 "$T/unit.out")"
  fi
  if [ -n "$PY" ] && san build "$SRC" fz; then
    # the good path under the sanitizers first, then the fuzz: 4 kinds of hostile server, many seeds
    o=$(timeout 120 "$T/fz.bin" get localhost "$PORT_ec" "$FX/ca.pem" /small.bin 2>"$T/fz.err"); expect "sanitizer build over a real socket" "get ok" "$o"
    COUNT=${TLS_FUZZ_COUNT:-240}
    pyserve fuzz "$PORT_ec" 4242 "$((COUNT + 2))"; fp=$PORT
    i=0; fz_bad=0; ok=0; smallref=$(ref "$PORT_ec" /small.bin)
    while [ $i -lt "$COUNT" ]; do
      i=$((i + 1)); timeout 30 "$T/fz.bin" get 127.0.0.1 "$fp" "$FX/ca.pem" /small.bin >"$T/fz.out" 2>"$T/fz.err"; rc=$?
      if [ $rc -ne 0 ]; then bad "fuzz case $i: exit $rc: $(head -6 "$T/fz.err")"; fz_bad=1; break; fi
      # a stream that was changed after the handshake (inside the answer) is a read error, a cut stream ends "without close_notify": both fine.
      # What must never happen: the connection ends CLEAN with bytes that are not the real answer.
      if grep -q "end clean" "$T/fz.out" && ! grep -q "sha256 $smallref" "$T/fz.out"; then bad "fuzz case $i: a changed stream ended clean with other data: $(head -2 "$T/fz.out")"; fz_bad=1; break; fi
      ok=$((ok + 1))
    done
    [ $fz_bad -eq 0 ] && echo "note tls_plugin: fuzz: $ok hostile connections (garbage, record-shaped bytes, one flipped byte, cut streams) ended in an error or a wait, with no sanitizer finding"
  fi
else echo "note tls_plugin: sanitizers not available here; skipped"; fi

# 6 the plugin can reach the network only through the net capability: its symbol audit is current and shows no socket, no process, no file API of the program's
sh tools/plugin_audit.sh plugins/tls --check >"$T/aud" 2>&1 || bad "tls's symbol audit: $(cat "$T/aud")"
tr -d '\n ' < plugins/tls/plugin.json | grep -q '"needs":\["net","random","event"\]' || bad "the tls plugin asks for a capability other than net, random and event"
for s in socket connect bind listen accept send recv sendto recvfrom getaddrinfo gethostbyname system popen fork execv posix_spawn getenv open opendir; do
  grep -qx "$s" plugins/tls/native/AUDIT.txt && bad "the tls plugin's C calls $s"
done

# 7 every source, the shim and the generated glue compile for every desktop target (compile only: nothing is run)
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  "$ROOT/bin/hua" build "$SRC" "$T/x.c" >/dev/null 2>&1 || bad "cannot generate C for the cross checks"
  PL="$ROOT/plugins/tls"
  PSRCS=$(tr -d '\n ' < "$PL/plugin.json" | sed -n 's/.*"sources":\[\([^]]*\)\].*/\1/p' | tr -d '"' | tr ',' ' ')
  PINC_DIRS=$(tr -d '\n ' < "$PL/plugin.json" | sed -n 's/.*"include":\[\([^]]*\)\].*/\1/p' | tr -d '"' | tr ',' ' ')
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-macos aarch64-macos x86_64-linux-musl aarch64-linux-musl; do
    for s in $PSRCS; do
      set -- cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime"
      for d in $PINC_DIRS; do set -- "$@" "-I$PL/$d"; done
      "$RZ" "$@" -include "$T/x.c.tls.gen.h" "$PL/$s" -o "$T/x.o" >"$T/x.out" 2>&1 || { bad "$s does not compile for $tg: $(head -3 "$T/x.out")"; break; }
    done
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" "$T/x.c" -o "$T/x.o" >"$T/x.out" 2>&1 || bad "the generated C does not compile for $tg: $(head -3 "$T/x.out")"
  done
  # the shim has no warnings of its own (the vendored library is third party and quiet only under -w)
  if [ -n "$CCB" ]; then
    set -- -std=gnu11 -O1 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -I"$ROOT/compiler/runtime"
    for d in $PINC_DIRS; do set -- "$@" "-I$PL/$d"; done
    "$CCB" "$@" -include "$T/x.c.tls.gen.h" -fsyntax-only "$PL/native/shim.c" >"$T/w.out" 2>&1
    grep -E 'shim\.c:[0-9]+:[0-9]+: (warning|error)' "$T/w.out" > "$T/w.lines" && bad "the shim has warnings: $(head -3 "$T/w.lines")"
  fi
else echo "note tls_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
[ $fail -eq 0 ] && echo "ok   tls_plugin"; exit $fail
