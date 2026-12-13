#!/bin/sh
# Real HTTP on Linux and macOS (curl): C1 typed errors, C2 binary bodies, C9 a missing curl. No internet needed.
#   Part 1: a stand-in `curl` program in PATH answers with chosen exit codes, so every http.Error case is reached and the arguments
#           curl gets are checked (no shell: quotes and semicolons in a url or header stay one argument).
#   Part 2: a real curl against a local python3 server (skipped when python3 is missing): status 404 is a Response, binary
#           bodies in both directions keep every byte, a 3 MB reply, a refused connection, a self-signed https certificate.
#   Part 3: no curl at all in PATH: the call fails with http.Failed saying curl is needed.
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

# ---- part 1: the stand-in curl
mkdir "$T/fakebin"
cat > "$T/fakebin/curl" <<'FAKE'
#!/bin/sh
# records its arguments one per line, copies the --data-binary file, answers with $FAKE_CURL_EXIT / $FAKE_CURL_ERR
: > "$FAKE_CURL_LOG"
for a in "$@"; do printf '%s\n' "$a" >> "$FAKE_CURL_LOG"; done
prev=""
for a in "$@"; do
  case "$prev" in --data-binary) cp "${a#@}" "$FAKE_CURL_BODY";; esac
  prev=$a
done
if [ "${FAKE_CURL_EXIT:-0}" != "0" ]; then printf '%s\n' "$FAKE_CURL_ERR" >&2; exit "$FAKE_CURL_EXIT"; fi
printf 'fake body\n%s' "${FAKE_CURL_STATUS:-200}"
FAKE
chmod +x "$T/fakebin/curl"
export FAKE_CURL_LOG="$T/args.log" FAKE_CURL_BODY="$T/body.bin"
fake() {   # name, exit code, curl's message, expected start of the driver's answer
  out=$(PATH="$T/fakebin:$SYSPATH" FAKE_CURL_EXIT=$2 FAKE_CURL_ERR=$3 "$T/driver" get "http://h.test/x" 2>&1)
  case "$out" in "$4"*) ok "$1";; *) no "$1" "got [$out], want [$4...]";; esac
}
fake timeout 28 "curl: (28) Connection timed out after 10001 milliseconds" "error TimedOut http://h.test/x"
fake refused 7 "curl: (7) Failed to connect to h.test port 80: Connection refused" "error Unreachable http://h.test/x Failed to connect to h.test port 80: Connection refused"
fake resolve 6 "curl: (6) Could not resolve host: h.test" "error Unreachable http://h.test/x Could not resolve host: h.test"
fake tls_cert 60 "curl: (60) SSL certificate problem: certificate has expired" "error Tls http://h.test/x SSL certificate problem: certificate has expired"
fake tls_connect 35 "curl: (35) SSL connect error" "error Tls http://h.test/x SSL connect error"
fake bad_url 3 "curl: (3) URL rejected: Bad hostname" "error BadUrl http://h.test/x"
fake other 22 "curl: (22) The requested URL returned error" "error Failed http://h.test/x The requested URL returned error"
fake no_message 99 "" "error Failed http://h.test/x curl exit code 99"
out=$(PATH="$T/fakebin:$SYSPATH" FAKE_CURL_EXIT=0 FAKE_CURL_STATUS=503 "$T/driver" get "http://h.test/x" 2>&1)
case "$out" in "status=503 ok=false len=9 "*"body=fake body") ok "status 503 is a Response";; *) no "status 503" "got [$out]";; esac
# the arguments: a url with quotes and a semicolon is one argument, after `--`
PATH="$T/fakebin:$SYSPATH" "$T/driver" get "http://h.test/a'b;c d?q=\"1\"" >/dev/null 2>&1
if [ "$(tail -n 1 "$T/args.log")" = "http://h.test/a'b;c d?q=\"1\"" ] && [ "$(tail -n 2 "$T/args.log" | head -n 1)" = "--" ]; then ok "url is one argument"; else no "url argument" "$(cat "$T/args.log")"; fi
# the binary body goes to curl byte for byte (all 256 values), through a file
PATH="$T/fakebin:$SYSPATH" "$T/driver" echo "http://h.test/echo" >/dev/null 2>&1
if [ "$(wc -c < "$T/body.bin" | tr -d ' ')" = "256" ] && [ "$(od -An -tu1 -v "$T/body.bin" | tr -s ' \n' ' ' | sed 's/^ //; s/ $//')" = "$(seq -s ' ' 0 255)" ]; then ok "binary request body reaches curl intact"; else no "binary body" "$(wc -c < "$T/body.bin") bytes"; fi
if ls "$T"/hua_http_* >/dev/null 2>&1 || ls "${TMPDIR:-/tmp}"/hua_http_* >/dev/null 2>&1; then no "temp file" "a hua_http_ file is left behind"; else ok "body temp file removed"; fi

# ---- part 2: a real curl and a local server
if command -v python3 >/dev/null 2>&1 && command -v curl >/dev/null 2>&1; then
  python3 "$D/server.py" > "$T/port1" 2>/dev/null & SRV1=$!
  i=0; while [ ! -s "$T/port1" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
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
      openssl req -x509 -newkey rsa:2048 -nodes -keyout "$T/key.pem" -out "$T/cert.pem" -days 1 -subj "/CN=127.0.0.1" >/dev/null 2>&1 && cat "$T/key.pem" >> "$T/cert.pem"
      python3 "$D/server.py" "$T/cert.pem" > "$T/port2" 2>/dev/null & SRV2=$!
      i=0; while [ ! -s "$T/port2" ] && [ $i -lt 50 ]; do sleep 0.1; i=$((i+1)); done
      P2=$(head -n 1 "$T/port2")
      out=$("$T/driver" get "https://127.0.0.1:$P2/text")
      case "$out" in "error Tls https://127.0.0.1:$P2/text "*) ok "self-signed certificate is Tls";; *) no "self-signed" "$out";; esac
    else echo "skip self-signed certificate (no openssl)"; fi
  fi
else echo "skip part 2 (needs python3 and curl)"; fi

# ---- part 3: no curl in PATH
mkdir "$T/emptybin"
out=$(PATH="$T/emptybin" "$T/driver" get "http://h.test/x" 2>&1)
case "$out" in "error Failed http://h.test/x curl is needed for http on this system and was not found; install curl"*) ok "missing curl is a clear http.Failed";; *) no "missing curl" "$out";; esac
out=$(PATH="$T/emptybin" "$T/driver" stream "http://h.test/x" 2>&1)
case "$out" in "failed:curl is needed for http and was not found; install curl") ok "missing curl: a stream fails with the same reason";; *) no "missing curl stream" "$out";; esac
exit $bad
