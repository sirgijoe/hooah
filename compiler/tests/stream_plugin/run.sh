#!/bin/sh
# The stream plugin over real things: one web server written against it, over TCP, TLS, a local socket, memory; a child; a peer that reads nothing.
# Unit tests: plugins/stream/tests/all.hua and plugins/tls/tests/streams.hua. Run alone: sh compiler/tests/stream_plugin/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; T=$(mktemp -d /tmp/spage.XXXXXX); PID=""; trap '[ -n "$PID" ] && kill $PID 2>/dev/null; rm -rf "$T"' EXIT; fail=0; n=0
export HUA_PLUGIN_ROOT="$ROOT/plugins"
bad() { echo "FAIL stream_plugin: $1"; fail=1; }
oks() { n=$((n+1)); [ "$(grep -c '^ok ' "$1")" -eq "$2" ] && ! grep -Eq '^FAIL|Sanitizer|runtime error|fault\[' "$1" || bad "$3: $(grep -v '^ok ' "$1" | tr '\n' '|' | head -c 900) ($(grep -c '^ok ' "$1") ok)"; }
same() { n=$((n+1)); [ "$(cat "$T/o")" = "$2" ] || bad "$1: wanted \"$2\", got \"$(head -c 500 "$T/o")\""; }
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"
printf '#!/bin/sh\nexec cc -fsanitize=address,undefined -fno-omit-frame-pointer -g "$@"\n' >"$T/cc"; chmod +x "$T/cc"
HUA_CC="$T/cc" sh "$HS" build plugins/stream/tests/page.hua -o "$T/page" >"$T/o" 2>&1 || { echo "FAIL stream_plugin: page.hua does not build: $(tail -5 "$T/o")"; exit 1; }
export ASAN_OPTIONS="$OPTS"
P="$T/page"; "$P" sum >"$T/o" 2>&1; BIG=$(cat "$T/o"); SMALL="11 bytes 3a199f508316040edb15099e7fd5dda38dde76b621e49be0347fcd6b7b03510a"
timeout 100 "$P" memory >"$T/o" 2>&1; oks "$T/o" 1 memory
timeout 60 "$P" child "$P" >"$T/o" 2>&1; oks "$T/o" 6 child
timeout 100 "$P" slow >"$T/o" 2>&1; oks "$T/o" 5 slow
sed -n 's/^CA_CERT = "\(.*\)"$/\1/p' plugins/stream/tests/certs.hua | { base64 -d 2>/dev/null || base64 -D; } >"$T/ca.pem"
# every kind twice: the server written by hand in page.hua, and httpd.serve
for sk in serve/net serve/tls serve/local httpd/net httpd/tls httpd/local; do
  srv=${sk%/*}; k=${sk#*/}
  : >"$T/srv"; "$P" $srv $k "$T/web" >"$T/srv" 2>&1 & PID=$!   # emptied here: the job may do it late, and the address of the server before would count
  i=0; while ! grep -q '^at ' "$T/srv" && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done; at=$(sed -n 's/^at //p' "$T/srv")
  timeout 60 "$P" get $k "$at" small >"$T/o" 2>&1; same "$k, a small page" "$SMALL"
  timeout 100 "$P" get $k "$at" big >"$T/o" 2>&1; same "$k, 3 MB" "$BIG"
  pages=3
  if [ $k = net ]; then timeout 60 "$P" http "http://127.0.0.1:$at/big" >"$T/o" 2>&1; same "sys.http, 3 MB" "$BIG"; pages=4; fi
  if [ $k = tls ]; then
    timeout 60 env SSL_CERT_FILE="$T/ca.pem" "$P" http "https://localhost:$at/small" >"$T/o" 2>&1; same "sys.http over TLS with a test root" "$SMALL"
    timeout 60 env SSL_CERT_FILE="$T/ca.pem" "$P" http "https://localhost:$at/big" >"$T/o" 2>&1; same "sys.http over TLS, 3 MB" "$BIG"; pages=5
    timeout 60 "$P" http "https://localhost:$at/small" >"$T/o" 2>&1; n=$((n+1)); grep -q '^http' "$T/o" || bad "sys.http takes a certificate nobody trusts: $(cat "$T/o")"
  fi
  if [ $srv = httpd ]; then
    timeout 100 "$P" put $k "$at" >"$T/o" 2>&1; same "$sk, 3 MB posted" "$BIG"
    timeout 60 "$P" late $k "$at" >"$T/o" 2>&1; oks "$T/o" 1 "$sk, an answer after 2 s"; pages=$((pages+3))
    if [ $k != local ]; then timeout 100 "$P" stall $k "$at" >"$T/o" 2>&1; oks "$T/o" 2 "$sk, a client that does not read"; pages=$((pages+2)); fi
  fi
  timeout 60 "$P" get $k "$at" quit >"$T/o" 2>&1; wait $PID; rc=$?; PID=""; [ $srv = serve ] || oks "$T/srv" 1 "$sk, waiting with a job in hand"
  n=$((n+1)); [ $rc -eq 0 ] && grep -qx "served $pages" "$T/srv" && ! grep -Eq 'Sanitizer|runtime error' "$T/srv" || bad "the server $sk (status $rc): $(head -c 700 "$T/srv")"
done
[ $fail -eq 0 ] && echo "PASS stream_plugin ($n checks)"
exit $fail
