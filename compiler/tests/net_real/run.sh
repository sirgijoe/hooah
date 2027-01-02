#!/bin/sh
# Real sockets, files, signals and pipes (phase 4b): C5 sys.net (TCP and UDP on 127.0.0.1), F1 streaming file reads, F2 stop signals,
# two-way pipes. No internet needed. If the system forbids sockets the socket parts print SKIP and the rest still runs.
#   part 1: driver self        TCP and UDP loopback in one process (timeouts, wait, EOF, refused, 600000 bytes)
#   part 2: serve / client     an echo server in its own process, a client in another, then SIGTERM and SIGINT: the server stops cleanly
#   signals: SIGHUP, SIGUSR1, SIGUSR2 taken from the event loop
#   part 3: lines / chunks     a 5 MB file streamed line by line and in chunks, compared with the shell's own count and hash
#   part 4: rw                 `cat` started with start_rw: 2000 lines written while its output is read, all come back
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/net_real/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
D="$ROOT/compiler/tests/net_real"
T=$(mktemp -d "${TMPDIR:-/tmp}/net_real.XXXXXX"); SRV=""
trap 'kill $SRV 2>/dev/null; rm -rf "$T"' EXIT
bad=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1: $2"; bad=1; }
sh "$ROOT/hua.sh" build "$D/driver.hua" -o "$T/driver" >"$T/build.out" 2>&1 || { echo "FAIL net_real: driver does not build"; cat "$T/build.out"; exit 1; }

# ---- part 1: TCP and UDP loopback inside one process
timeout 120 "$T/driver" self >"$T/self.out" 2>&1; rc=$?
if head -n 1 "$T/self.out" | grep -q '^SKIP'; then
  echo "skip sockets ($(head -n 1 "$T/self.out"))"; SOCKETS=no
else
  SOCKETS=yes
  if [ $rc -ne 0 ]; then no "loopback self test" "exit code $rc: $(tail -n 3 "$T/self.out")"; fi
  if grep -q '^FAIL' "$T/self.out"; then no "loopback self test" "$(grep '^FAIL' "$T/self.out" | head -n 3)"; fi
  n=$(grep -c '^ok' "$T/self.out"); [ "$n" -ge 28 ] && ok "loopback tcp and udp ($n checks)" || no "loopback self test" "only $n checks passed"
fi

# ---- part 2: a server process, a client process, then stop signals
if [ "$SOCKETS" = yes ]; then
  for sig in TERM INT; do
    rm -f "$T/port"
    "$T/driver" serve "$T/port" >"$T/serve.out" 2>&1 & SRV=$!
    i=0; while [ ! -s "$T/port" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
    P=$(cat "$T/port" 2>/dev/null)
    if [ -z "$P" ]; then no "server $sig" "did not start"; kill $SRV 2>/dev/null; continue; fi
    out=$("$T/driver" client "$P"); [ "$out" = "echo=hello" ] && ok "client talks to the server ($sig run)" || no "client" "$out"
    out=$("$T/driver" client "$P"); [ "$out" = "echo=hello" ] && ok "a second client" || no "second client" "$out"
    kill -$sig $SRV
    i=0; while kill -0 $SRV 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
    if kill -0 $SRV 2>/dev/null; then no "SIG$sig" "the server did not stop"; kill -9 $SRV 2>/dev/null; else
      wait $SRV; rc=$?
      want="stopped reason=SIG$sig served=2"
      [ "$rc" = 0 ] && [ "$(cat "$T/serve.out")" = "$want" ] && ok "SIG$sig stops the server cleanly" || no "SIG$sig" "exit $rc, output [$(cat "$T/serve.out")], want [$want]"
    fi
    SRV=""
  done
  # a program that never looks at the flag: the first SIGTERM is only noted, the second ends it at once (default action restored)
  rm -f "$T/up"; "$T/driver" stuck "$T/up" >/dev/null 2>&1 & SRV=$!
  i=0; while [ ! -s "$T/up" ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
  kill -TERM $SRV; sleep 0.5
  if kill -0 $SRV 2>/dev/null; then ok "the first SIGTERM does not end a program that handles signals"; else no "first SIGTERM" "the program ended"; fi
  kill -TERM $SRV 2>/dev/null; i=0; while kill -0 $SRV 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
  if kill -0 $SRV 2>/dev/null; then no "second SIGTERM" "the program is still running"; kill -9 $SRV 2>/dev/null; else ok "the second SIGTERM ends it"; fi
  wait $SRV 2>/dev/null; SRV=""
fi

# ---- SIGHUP and the user signals reach the event loop and do not end the program
sh_wait() { i=0; while ! grep -q "$1" "$T/sigs" 2>/dev/null && [ $i -lt 600 ]; do sleep 0.1; i=$((i+1)); done; }
rm -f "$T/sigs"; "$T/driver" signals "$T/sigs" >"$T/sigs.out" 2>&1 & SRV=$!
sh_wait up
kill -HUP $SRV; sh_wait SIGHUP
kill -USR1 $SRV; sh_wait SIGUSR1
kill -USR2 $SRV; sh_wait SIGUSR2
kill -HUP $SRV; sh_wait "SIGUSR2 SIGHUP"
kill -TERM $SRV 2>/dev/null
i=0; while kill -0 $SRV 2>/dev/null && [ $i -lt 600 ]; do sleep 0.1; i=$((i+1)); done
kill -9 $SRV 2>/dev/null; wait $SRV 2>/dev/null; SRV=""
want="seen=SIGHUP SIGUSR1 SIGUSR2 SIGHUP stop=SIGTERM"
[ "$(cat "$T/sigs.out")" = "$want" ] && ok "SIGHUP, SIGUSR1, SIGUSR2 in the event loop" || no "user signals" "[$(cat "$T/sigs.out")], want [$want]"

# ---- part 3: a 5 MB file, line by line and in chunks
awk 'BEGIN { for (i = 1; i <= 200000; i++) printf "line number %d of the big file\n", i }' > "$T/big.txt"
printf 'no newline at the end' >> "$T/big.txt"
want_lines=$(wc -l < "$T/big.txt" | tr -d ' '); want_lines=$((want_lines + 1))
want_chars=$(awk '{ s += length($0) } END { print s }' "$T/big.txt")
out=$("$T/driver" lines "$T/big.txt"); [ "$out" = "lines=$want_lines chars=$want_chars" ] && ok "5 MB file line by line" || no "lines" "$out (want lines=$want_lines chars=$want_chars)"
want_sha=$(sha256sum "$T/big.txt" | cut -d' ' -f1); want_size=$(wc -c < "$T/big.txt" | tr -d ' ')
for sz in 1000 65536 1048576; do
  out=$("$T/driver" chunks "$T/big.txt" $sz); want_n=$(( (want_size + sz - 1) / sz ))
  [ "$out" = "chunks=$want_n bytes=$want_size sha256=$want_sha" ] && ok "5 MB file in chunks of $sz" || no "chunks $sz" "$out (want chunks=$want_n)"
done
out=$("$T/driver" lines "$T/no-such-file"); case "$out" in "error fs.NotFound"*) ok "missing file is NotFound";; *) no "missing file" "$out";; esac
out=$("$T/driver" lines "$T"); case "$out" in "error fs.NotFound"*) ok "a folder is NotFound";; *) no "folder" "$out";; esac
printf '\357\273\277a\r\nb\n\nc' > "$T/crlf.txt"; out=$("$T/driver" lines "$T/crlf.txt"); [ "$out" = "lines=4 chars=3" ] && ok "BOM, CRLF, blank line, last line without newline" || no "crlf" "$out"

# ---- part 4: two-way pipes with a real `cat`
if command -v cat >/dev/null 2>&1; then
  out=$("$T/driver" rw cat); [ "$out" = "sent=2000 echoed=2000 code=0" ] && ok "start_rw: 2000 lines through cat while reading" || no "start_rw cat" "$out"
  out=$("$T/driver" rw /no/such/program); [ "$out" = "error could not start" ] && ok "start_rw of a missing program is 0" || no "start_rw missing" "$out"
fi
exit $bad
