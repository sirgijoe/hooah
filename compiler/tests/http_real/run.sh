#!/bin/sh
# Real HTTP on Linux and macOS (finish plan G1: the core runtime speaks HTTP and HTTPS itself, no curl): C1 typed errors, C2 binary bodies. No internet needed.
#   Part 1 (was a stand-in curl program, gone with curl): the typed errors are now reached by real scenarios (refused, unknown host, bad urls,
#           a self-signed certificate); the full matrix with a throwaway CA, redirects, chunked, gzip, proxies and the exec trace is compiler/tests/http_tls/run.sh.
#   Part 2: the runtime against a local python3 server (skipped when python3 is missing): status 404 is a Response, binary
#           bodies in both directions keep every byte, a 3 MB reply, a refused connection, a self-signed https certificate.
#   Part 3: an empty PATH (no curl, no anything): http still works.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/http_real/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
D="$ROOT/compiler/tests/http_real"
T=$(mktemp -d "${TMPDIR:-/tmp}/http_real.XXXXXX"); SRV1=""; SRV2=""
trap 'kill $SRV1 $SRV2 2>/dev/null; rm -rf "$T"' EXIT
bad=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1: $2"; bad=1; }
sh "$ROOT/hua.sh" build "$D/driver.hua" -o "$T/driver" >"$T/build.out" 2>&1 || { echo "FAIL http_real: driver does not build"; cat "$T/build.out"; exit 1; }
SYSPATH=$PATH

SYSPATH=$PATH
unset SSL_CERT_FILE

# ---- part 2: a local server
if command -v python3 >/dev/null 2>&1; then
  python3 "$D/server.py" > "$T/port1" 2>/dev/null & SRV1=$!
  i=0; while [ ! -s "$T/port1" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
  P=$(head -n 1 "$T/port1")
  if [ -z "$P" ]; then no "local server" "did not start"; else
    export no_proxy=127.0.0.1 NO_PROXY=127.0.0.1; unset http_proxy HTTP_PROXY
    out=$("$T/driver" get "http://127.0.0.1:$P/text"); [ "$out" = "status=200 ok=true len=5 sha256=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824 body=hello" ] && ok "get text" || no "get text" "$out"
    out=$("$T/driver" get "http://127.0.0.1:$P/missing"); [ "$out" = "status=404 ok=false len=4 sha256=$(printf nope | sha256sum | cut -d' ' -f1) body=nope" ] && ok "404 is a Response, not an error" || no "404" "$out"
    want=$(python3 -c 'import hashlib;print(hashlib.sha256(bytes(range(256))*2).hexdigest())')
    out=$("$T/driver" get "http://127.0.0.1:$P/bin"); [ "$out" = "status=200 ok=true len=512 sha256=$want body=" ] && ok "binary reply keeps every byte (body is cut at the first NUL)" || no "binary reply" "$out"
    want=$(python3 -c 'import hashlib;print(hashlib.sha256((bytes(range(251))*12000)[:3000000]).hexdigest())')
    out=$("$T/driver" get "http://127.0.0.1:$P/big"); case "$out" in "status=200 ok=true len=3000000 sha256=$want"*) ok "3 MB reply";; *) no "3 MB reply" "$(printf %s "$out" | cut -c1-120)";; esac
    out=$("$T/driver" echo "http://127.0.0.1:$P/echo"); [ "$out" = "echo ok" ] && ok "binary request body round trip (256 byte values)" || no "echo" "$out"
    out=$("$T/driver" get "http://127.0.0.1:1/x"); case "$out" in "error Unreachable http://127.0.0.1:1/x "*) ok "refused connection is Unreachable";; *) no "refused" "$out";; esac
    out=$("$T/driver" get "http://no-such-host.invalid/x"); case "$out" in "error Unreachable "*) ok "unknown host is Unreachable";; *) no "unknown host" "$out";; esac
    out=$("$T/driver" get "ftp://127.0.0.1/x"); [ "$out" = "error BadUrl ftp://127.0.0.1/x" ] && ok "other scheme is BadUrl" || no "ftp" "$out"
    out=$("$T/driver" get ""); [ "$out" = "error BadUrl " ] && ok "empty url is BadUrl" || no "empty url" "$out"
    if command -v openssl >/dev/null 2>&1; then
      openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/key.pem" -out "$T/cert.pem" -days 1 -subj "/CN=127.0.0.1" >"$T/ssl.log" 2>&1 && cat "$T/key.pem" >> "$T/cert.pem"
      python3 "$D/server.py" "$T/cert.pem" > "$T/port2" 2>"$T/srv2.log" & SRV2=$!
      # up to 30 s: a CI machine can be slow to start the second server
      i=0; while [ ! -s "$T/port2" ] && [ $i -lt 300 ] && kill -0 $SRV2 2>/dev/null; do sleep 0.1; i=$((i+1)); done
      P2=$(head -n 1 "$T/port2")
      if [ -z "$P2" ]; then no "https server" "did not start; openssl: $(tail -n 3 "$T/ssl.log"); server: $(tail -n 5 "$T/srv2.log")"; else
        out=$("$T/driver" get "https://127.0.0.1:$P2/text")
        case "$out" in "error Tls https://127.0.0.1:$P2/text "*) ok "self-signed certificate is Tls";; *) no "self-signed" "$out";; esac
      fi
    else echo "skip self-signed certificate (no openssl)"; fi
  fi
else echo "skip part 2 (needs python3)"; fi

# ---- part 3: an empty PATH
if [ -n "$P" ]; then
  mkdir "$T/emptybin"
  out=$(PATH="$T/emptybin" "$T/driver" get "http://127.0.0.1:$P/text" 2>&1)
  case "$out" in "status=200 ok=true len=5 "*) ok "http works with nothing in PATH (no curl is run)";; *) no "empty PATH" "$out";; esac
  out=$(PATH="$T/emptybin" "$T/driver" stream "http://127.0.0.1:$P/text" 2>&1)
  case "$out" in "running"|"done:200") ok "a stream starts with nothing in PATH";; *) no "stream with empty PATH" "$out";; esac
fi

# ---- part 4: no undefined behaviour in the client (clang's check knows more than gcc's: arithmetic on a null pointer)
if [ -n "$P" ] && command -v clang >/dev/null 2>&1; then
  printf '#!/bin/sh\nexec clang -fsanitize=undefined -fno-sanitize-recover=undefined "$@"\n' >"$T/ubcc"; chmod +x "$T/ubcc"
  if HUA_CC="$T/ubcc" sh "$ROOT/hua.sh" build "$D/driver.hua" -o "$T/ubdriver" >"$T/build.out" 2>&1; then
    for u in "get http://127.0.0.1:$P/text" "get http://127.0.0.1:$P/missing" "get http://127.0.0.1:$P/big" "echo http://127.0.0.1:$P/echo"; do
      out=$("$T/ubdriver" $u 2>&1); case "$out" in *"runtime error"*) no "undefined behaviour, $u" "$out";; "status="*|"echo ok") ok "no undefined behaviour, $u";; *) no "sanitized $u" "$(printf %s "$out" | cut -c1-200)";; esac
    done
    out=$(env -u no_proxy -u NO_PROXY https_proxy="http://127.0.0.1:$P" "$T/ubdriver" get "https://proxied.invalid/x" 2>&1)
    case "$out" in *"runtime error"*) no "undefined behaviour, a proxy" "$out";; "error "*) ok "no undefined behaviour, a proxy that refuses";; *) no "sanitized proxy" "$out";; esac
  else no "sanitized build" "$(head -3 "$T/build.out")"; fi
fi
exit $bad
