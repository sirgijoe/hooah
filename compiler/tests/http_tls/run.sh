#!/bin/sh
# HTTP and HTTPS in the core runtime with no curl (finish plan G1 / X15). Run from the repo root after ./bootstrap.sh:  sh compiler/tests/http_tls/run.sh
#   1  the throwaway CA and certificates (compiler/tests/tls_plugin/gen_fixtures.sh); a local server (server.py) over plain http and over TLS
#   2  http:// and https:// work with the roots from SSL_CERT_FILE: success, chunked, gzip, redirects, 1 MB, until-close, POST, streams
#   3  failures: wrong host name, expired, untrusted CA, refused, no such host, bad url, a cut-off body, not HTTP -> the right http.Error
#   4  no curl at all: PATH holds no curl, and `strace -f -e trace=execve` shows that nothing is started (skipped with a note without strace)
#   5  a 30 second silence is TimedOut (one slow check, run in the background)
#   6  sizes: a program with only http:// literals does not link Mbed TLS; one that may use https does
# Needs python3 and openssl; without them the checks are skipped with a note.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
D=compiler/tests/http_tls
export HUA_PLUGIN_ROOT="$ROOT/plugins"
command -v openssl >/dev/null 2>&1 || { echo "note http_tls: openssl is not installed; skipped"; exit 0; }
PY=$(command -v python3 || true); [ -n "$PY" ] || { echo "note http_tls: python3 is not installed; skipped"; exit 0; }
T=$(mktemp -d "${TMPDIR:-/tmp}/http_tls.XXXXXX"); PIDS=""; fail=0
cleanup() { for p in $PIDS; do kill "$p" 2>/dev/null; done; rm -rf "$T"; }
trap cleanup EXIT
bad() { echo "FAIL http_tls: $1"; fail=1; }
ok() { echo "ok   $1"; }
# the local servers must be reached directly, not through a proxy of this machine
export NO_PROXY=127.0.0.1,localhost no_proxy=127.0.0.1,localhost; unset http_proxy HTTP_PROXY all_proxy ALL_PROXY

sh compiler/tests/tls_plugin/gen_fixtures.sh "$T/fx" || { bad "gen_fixtures.sh failed"; exit 1; }
FX="$T/fx"
sh hua.sh build "$D/driver.hua" -o "$T/driver" >"$T/build.out" 2>&1 || { bad "the driver does not build: $(tail -3 "$T/build.out")"; exit 1; }
startsrv() {   # startsrv <name> [cert key]: sets PORT_<name>
  n=$1; shift
  "$PY" -I "$D/server.py" "$@" >"$T/port.$n" 2>"$T/srv.$n.log" & PIDS="$PIDS $!"
  i=0; while [ ! -s "$T/port.$n" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
  eval "PORT_$n=$(head -n 1 "$T/port.$n")"
}
startsrv http; startsrv ec "$FX/ec.pem" "$FX/ec.key"; startsrv named "$FX/named.pem" "$FX/named.key"
startsrv expired "$FX/expired.pem" "$FX/expired.key"; startsrv rogue "$FX/rogue.pem" "$FX/rogue.key"
for n in http ec named expired rogue; do eval "p=\$PORT_$n"; [ -n "$p" ] || { bad "server $n did not start: $(tail -n 5 "$T/srv.$n.log")"; exit 1; }; done
export SSL_CERT_FILE="$FX/ca.pem"
unset HUA_SYSTEM_CA_FILE
EC=$PORT_ec; HP=$PORT_http
run() { timeout 60 "$T/driver" "$@" 2>&1; }
SHA_HELLO=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824
expect() {   # expect <label> <wanted start> <output>
  case "$3" in "$2"*) ok "$1";; *) bad "$1: wanted [$2...], got [$(printf %s "$3" | cut -c1-200)]";; esac
}

# the 30 second silence, in the background (one slow check)
( s=$(date +%s); o=$(timeout 90 "$T/driver" get "https://localhost:$EC/hang" 2>&1); e=$(( $(date +%s) - s )); echo "$e $o" > "$T/hang.out" ) & HANGPID=$!

for scheme in http https; do
  if [ $scheme = http ]; then P=$HP; H=127.0.0.1; else P=$EC; H=localhost; fi
  B="$scheme://$H:$P"
  expect "$scheme get text" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$(run get $B/text)"
  expect "$scheme 404 is a Response" "status=404 ok=false len=4" "$(run get $B/missing)"
  expect "$scheme chunked body" "status=200 ok=true len=31 " "$(run get $B/chunked)"
  case "$(run get $B/chunked)" in *"body=chunk one|chunk two|chunk three") ok "$scheme chunked text";; *) bad "$scheme chunked text";; esac
  expect "$scheme gzip body is unpacked" "status=200 ok=true len=12 " "$(run get $B/gzip)"
  case "$(run get $B/gzip)" in *"body=zipped hello") ok "$scheme gzip text";; *) bad "$scheme gzip text";; esac
  expect "$scheme redirect (relative, same host)" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$(run get $B/redir)"
  expect "$scheme redirect (absolute, same host)" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$(run get $B/redir_abs)"
  expect "$scheme redirect (relative path)" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$(run get $B/redir_rel)"
  if [ $scheme = https ]; then expect "https to http redirect is refused" "error Failed $B/down the redirect goes from https to http" "$(run get $B/down)"; fi
  U="$scheme://ann:p%40ss@$H:$P"
  case "$(run get $U/who)" in *"body=Basic YW5uOnBAc3M=") ok "$scheme login in the URL";; *) bad "$scheme login in the URL: $(run get $U/who)";; esac
  case "$(run get $U/redir_who)" in *"body=Basic YW5uOnBAc3M=") ok "$scheme login stays through a same-host redirect";; *) bad "$scheme login through a redirect: $(run get $U/redir_who)";; esac
  expect "$scheme bad Content-Length" "error Failed $B/badlen the reply has a bad Content-Length" "$(run get $B/badlen)"
  expect "$scheme two lengths" "error Failed $B/twolen the reply has a bad Content-Length" "$(run get $B/twolen)"
  expect "$scheme bad status line" "error Failed $B/badstatus the reply has a bad status line" "$(run get $B/badstatus)"
  expect "$scheme redirect to another scheme" "error Failed $B/filelink the redirect goes to an address that is not http or https" "$(run get $B/filelink)"
  expect "$scheme redirect loop stops" "error Failed $B/loop too many redirects (more than 10)" "$(run get $B/loop)"
  want=$("$PY" -I -c 'import hashlib;print(hashlib.sha256((bytes(range(251))*5000)[:1048576]).hexdigest())')
  expect "$scheme 1 MB body" "status=200 ok=true len=1048576 sha256=$want" "$(run get $B/big)"
  expect "$scheme body until close" "status=200 ok=true len=11 " "$(run get $B/close)"
  expect "$scheme POST echo" "status=200 ok=true len=9 " "$(run req POST $B/echo "post body")"
  expect "$scheme 307 keeps the POST body" "status=200 ok=true len=9 " "$(run req POST $B/redir3 "post body")"
  expect "$scheme 302 turns POST into GET" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$(run req POST $B/redir_post "post body")"
  expect "$scheme HEAD has no body" "status=200 ok=true len=0 " "$(run req HEAD $B/text "")"
  case "$(run stream $B/stream)" in "one,two,three|done:200") ok "$scheme stream";; *) bad "$scheme stream: $(run stream $B/stream)";; esac
  expect "$scheme cut-off body" "error Failed $B/trunc transfer closed with 90 bytes remaining to read" "$(run get $B/trunc)"
done
expect "userinfo becomes Basic auth" "status=200 ok=true len=18 " "$(run get "http://user:pw@127.0.0.1:$HP/who")"
expect "not HTTP at all" "error Failed http://127.0.0.1:$HP/bad the reply is not HTTP" "$(run get http://127.0.0.1:$HP/bad)"
# https to the plain port and http to the TLS port are errors, not hangs
case "$(run get https://127.0.0.1:$HP/text)" in "error Tls https://127.0.0.1:$HP/text "*) ok "https to a plain server is Tls";; *) bad "https to a plain server: $(run get https://127.0.0.1:$HP/text)";; esac

# failures of the certificate
expect "wrong host name -> http.Tls" "error Tls https://localhost:$PORT_named/text certificate verification failed" "$(run get https://localhost:$PORT_named/text)"
expect "expired -> http.Tls" "error Tls https://localhost:$PORT_expired/text certificate verification failed" "$(run get https://localhost:$PORT_expired/text)"
expect "untrusted CA -> http.Tls" "error Tls https://localhost:$PORT_rogue/text certificate verification failed" "$(run get https://localhost:$PORT_rogue/text)"
case "$(run get https://localhost:$PORT_expired/text)" in *"expired"*) ok "the expired reason says expired";; *) bad "expired reason";; esac
unset_ca=$(SSL_CERT_FILE= run get https://localhost:$EC/text); expect "no extra roots: the throwaway CA is not trusted" "error Tls https://localhost:$EC/text " "$unset_ca"
expect "refused -> Unreachable" "error Unreachable http://127.0.0.1:1/x Failed to connect to 127.0.0.1 port 1: Connection refused" "$(run get http://127.0.0.1:1/x)"
expect "no such host -> Unreachable" "error Unreachable http://no-such-host.invalid/x Could not resolve host: no-such-host.invalid" "$(run get http://no-such-host.invalid/x)"
expect "ftp -> BadUrl" "error BadUrl ftp://127.0.0.1/x" "$(run get ftp://127.0.0.1/x)"
expect "empty url -> BadUrl" "error BadUrl " "$(run get "")"
expect "bad port -> BadUrl" "error BadUrl http://127.0.0.1:99999/x" "$(run get http://127.0.0.1:99999/x)"

# a proxy: http through a tiny forwarding proxy, and https through CONNECT
cat > "$T/proxy.py" <<'PY'
import socket, sys, threading
def pipe(a, b):
    try:
        while True:
            d = a.recv(65536)
            if not d: break
            b.sendall(d)
    except OSError: pass
    for s in (a, b):
        try: s.shutdown(socket.SHUT_RDWR)
        except OSError: pass
def serve(c):
    buf = b""
    while b"\r\n\r\n" not in buf:
        d = c.recv(65536)
        if not d: return
        buf += d
    head, _, rest = buf.partition(b"\r\n\r\n")
    first = head.split(b"\r\n")[0].split()
    log.write(first[0].decode() + " " + first[1].decode() + "\n"); log.flush()
    if first[0] == b"CONNECT":
        h, p = first[1].decode().rsplit(":", 1)
        u = socket.create_connection((h, int(p)))
        c.sendall(b"HTTP/1.1 200 Connection established\r\n\r\n")
    else:
        url = first[1].decode(); rest_url = url.split("://", 1)[1]; hp, _, path = rest_url.partition("/")
        h, _, p = hp.partition(":")
        u = socket.create_connection((h, int(p or 80)))
        u.sendall(first[0] + b" /" + path.encode() + b" " + first[2] + b"\r\n" + head.split(b"\r\n", 1)[1] + b"\r\n\r\n" + rest)
    threading.Thread(target=pipe, args=(u, c), daemon=True).start(); pipe(c, u)
log = open(sys.argv[1], "w")
srv = socket.socket(); srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); srv.bind(("127.0.0.1", 0)); srv.listen(8)
print(srv.getsockname()[1], flush=True)
while True:
    c, _ = srv.accept(); threading.Thread(target=serve, args=(c,), daemon=True).start()
PY
"$PY" -I "$T/proxy.py" "$T/proxy.log" > "$T/port.proxy" & PIDS="$PIDS $!"
i=0; while [ ! -s "$T/port.proxy" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done; PX=$(head -n 1 "$T/port.proxy")
o=$(NO_PROXY= no_proxy= http_proxy="http://127.0.0.1:$PX" "$T/driver" get "http://127.0.0.1:$HP/text" 2>&1)
expect "http through a proxy" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$o"
grep -q "^GET http://127.0.0.1:$HP/text" "$T/proxy.log" && ok "the proxy saw the absolute url" || bad "the proxy did not see the request"
o=$(NO_PROXY= no_proxy= https_proxy="http://u:p@127.0.0.1:$PX" "$T/driver" get "https://localhost:$EC/text" 2>&1)
expect "https through CONNECT" "status=200 ok=true len=5 sha256=$SHA_HELLO body=hello" "$o"
grep -q "^CONNECT localhost:$EC" "$T/proxy.log" && ok "the proxy saw CONNECT" || bad "the proxy did not see CONNECT"
o=$(https_proxy="http://127.0.0.1:$PX" "$T/driver" get "https://localhost:$EC/text" 2>&1)   # NO_PROXY lists localhost: direct
expect "no_proxy skips the proxy" "status=200 ok=true len=5" "$o"

# 7 the system's certificate store (finish plan: system proxy and OS trust store). HUA_SYSTEM_CA_FILE says where it is, here a file of the test.
cp "$FX/ca.pem" "$T/store.pem"
o=$(SSL_CERT_FILE= HUA_SYSTEM_CA_FILE="$T/store.pem" run get "https://localhost:$EC/text"); expect "a root added to the system store is accepted" "status=200 ok=true len=5" "$o"
o=$(SSL_CERT_FILE= HUA_SYSTEM_CA_FILE="$T/store.pem" run get "https://localhost:$PORT_rogue/text"); expect "a system store does not accept another CA" "error Tls https://localhost:$PORT_rogue/text certificate verification failed" "$o"
o=$(SSL_CERT_FILE= HUA_SYSTEM_CA_FILE="$T/store.pem" run get "https://localhost:$PORT_named/text"); expect "a system store root still checks the host name" "error Tls https://localhost:$PORT_named/text certificate verification failed" "$o"
o=$(SSL_CERT_FILE= HUA_SYSTEM_CA_FILE="$T/store.pem" run get "https://localhost:$PORT_expired/text"); expect "a system store root still checks the dates" "error Tls https://localhost:$PORT_expired/text certificate verification failed" "$o"
o=$(HUA_SYSTEM_CA_FILE="$T/none.pem" run get "https://localhost:$EC/text"); expect "a named store that cannot be read fails" "error Failed https://localhost:$EC/text HUA_SYSTEM_CA_FILE names a file that cannot be read" "$o"
o=$(NO_PROXY= no_proxy= SSL_CERT_FILE= HUA_SYSTEM_CA_FILE="$T/store.pem" https_proxy="http://127.0.0.1:$PX" run get "https://localhost:$EC/text")
expect "a system store root through a proxy" "status=200 ok=true len=5" "$o"

# 4 no curl is started
mkdir "$T/emptybin"
o=$(PATH="$T/emptybin" "$T/driver" get "https://localhost:$EC/text" 2>&1); expect "https with no curl in PATH" "status=200 ok=true len=5" "$o"
o=$(PATH="$T/emptybin" "$T/driver" get "http://127.0.0.1:$HP/text" 2>&1); expect "http with no curl in PATH" "status=200 ok=true len=5" "$o"
o=$(PATH="$T/emptybin" "$T/driver" stream "http://127.0.0.1:$HP/stream" 2>&1); expect "stream with no curl in PATH" "one,two,three|done:200" "$o"
if command -v strace >/dev/null 2>&1; then
  for u in "http://127.0.0.1:$HP/text" "https://localhost:$EC/text" "https://localhost:$EC/redir" "http://127.0.0.1:$HP/gzip"; do
    strace -f -e trace=execve,execveat -o "$T/strace.out" "$T/driver" get "$u" >/dev/null 2>&1
    n=$(grep -c 'execve' "$T/strace.out"); [ "$n" = 1 ] && ok "strace: no program started for $u (only the driver itself)" || { bad "strace: $n exec calls for $u"; cat "$T/strace.out" | head -5; }
  done
  strace -f -e trace=execve,execveat -o "$T/strace.out" "$T/driver" stream "http://127.0.0.1:$HP/stream" >/dev/null 2>&1
  n=$(grep -c 'execve' "$T/strace.out"); [ "$n" = 1 ] && ok "strace: no program started for a stream" || bad "strace: $n exec calls for a stream"
else echo "note http_tls: strace is not installed; the exec trace check is skipped (the empty-PATH runs above still show no curl is used)"; fi

# 6 sizes
printf 'rule main(sys)\n    sys.print("hi")\nend\n' > "$T/plain.hua"
printf 'use http\nrule main(sys) fails http.Error\n    r = sys.http.get("http://127.0.0.1:1/x")?\n    sys.print(Text(r.status))\nend\n' > "$T/lit.hua"
printf 'use http\nrule main(sys) fails http.Error\n    r = sys.http.get("https://127.0.0.1:1/x")?\n    sys.print(Text(r.status))\nend\n' > "$T/lits.hua"
for n in plain lit lits; do sh hua.sh build "$T/$n.hua" -o "$T/$n" >/dev/null 2>&1 || bad "$n does not build"; done
sp=$(wc -c < "$T/plain" | tr -d ' '); sl=$(wc -c < "$T/lit" | tr -d ' '); ss=$(wc -c < "$T/lits" | tr -d ' ')
echo "note http_tls: sizes: no http $sp bytes, only http:// literals $sl bytes, an https:// literal $ss bytes"
# the zig compiler also drops the unused http client from the plain program (about 56 KB on macOS); TLS itself adds over 500 KB
[ "$sl" -le $((sp + 200000)) ] && ok "a program with only http:// literals links no TLS engine (at most 200 KB above one with no http)" || bad "http:// only program is $((sl - sp)) bytes larger than a plain one"
[ "$ss" -gt $((sp + 500000)) ] && ok "a program with an https:// url links the TLS engine" || bad "the https program is too small ($ss): TLS was not linked"
case "$("$T/lit" 2>&1)" in "") ;; *) ;; esac
o=$("$T/lits" 2>&1); case "$o" in "error: "*|*"Failed"*|*"Unreachable"*) ok "the https program runs (and fails on the closed port as it should)";; *) bad "https literal program output: $o";; esac

# 5 the silence
wait $HANGPID
read he hr < "$T/hang.out"
case "$hr" in "error TimedOut https://localhost:$EC/hang") if [ "$he" -ge 29 ] && [ "$he" -le 40 ]; then ok "30 s of silence is TimedOut (after $he s)"; else bad "TimedOut came after $he s, wanted about 30"; fi;; *) bad "silence: [$hr] after $he s";; esac
[ $fail -eq 0 ] && echo "http_tls: all checks passed"
exit $fail
