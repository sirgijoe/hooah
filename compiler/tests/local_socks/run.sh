#!/bin/sh
# sys.local with real sockets in a folder of our own and a real child; local.fake() is in MANIFEST.txt (fake.hua).
# Run alone: sh compiler/tests/local_socks/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; D=compiler/tests/local_socks; T=$(mktemp -d /tmp/lsock.XXXXXX); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL local_socks: $1"; fail=1; }
oks() { n=$((n+1)); [ "$(grep -c '^ok ' "$1")" -eq "$2" ] && ! grep -Eq '^FAIL|Sanitizer|runtime error|fault\[' "$1" || bad "$3: $(grep -v '^ok ' "$1" | tr '\n' '|' | head -c 900) ($(grep -c '^ok ' "$1") ok)"; }
OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"
printf '#!/bin/sh\nexec cc -DHUA_EV_TRACE -fsanitize=address,undefined -fno-omit-frame-pointer -g "$@"\n' >"$T/cc"; chmod +x "$T/cc"
HUA_CC="$T/cc" sh "$HS" build $D/real.hua -o "$T/real" >"$T/o" 2>&1 || { echo "FAIL local_socks: real.hua does not build: $(tail -5 "$T/o")"; exit 1; }
export ASAN_OPTIONS="$OPTS"
part() { timeout 100 "$T/real" "$1" "$T/s" "$T/real" >"$T/o" 2>&1; oks "$T/o" "$2" "$1"; n=$((n+1)); [ ! -e "$T/s" ] || { bad "$1: the socket file is still there"; rm -f "$T/s"; }; }
part service 3; part all 16; part names 11; part bulk 6; part many 2; part left 2
"$T/real" mixed x >"$T/o" 2>&1; n=$((n+1)); grep -Fq "fault[R814]" "$T/o" && grep -Fq "cannot watch a fake local socket" "$T/o" || bad "a fake in the real loop: $(cat "$T/o")"
# the file: its owner's only, whatever the umask, and it goes with the listener
mode() { if [ "$(uname)" = Darwin ]; then stat -f %Lp "$1"; else stat -c %a "$1"; fi; }
hold() { rm -f "$T/h"; ( umask 000; exec "$T/real" hold "$1" >"$T/h" 2>&1 ) & P=$!; i=0; while ! grep -q '^ready' "$T/h" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done; }
hold "$T/own"; n=$((n+1)); [ "$(mode "$T/own")" = 600 ] || bad "the rights of the socket file are $(mode "$T/own"), not 600"
mv "$T/own" "$T/moved"; echo mine >"$T/own"   # another file has taken the name: closing the listener must leave it
"$T/real" poke "$T/moved" >/dev/null 2>&1; wait $P; n=$((n+1)); [ "$(cat "$T/own" 2>/dev/null)" = mine ] || bad "closing a listener removed a file that is not its socket"
# a name that something has is never cleared away: a plain file, and the socket of a program that was killed
"$T/real" hold "$T/own" >"$T/o" 2>&1; n=$((n+1)); grep -q 'the name is already in use' "$T/o" && [ "$(cat "$T/own")" = mine ] || bad "a plain file in the way: $(cat "$T/o")"
hold "$T/dead"; kill -9 $P; wait $P 2>/dev/null; "$T/real" hold "$T/dead" >"$T/o" 2>&1; n=$((n+1)); grep -q 'the name is already in use' "$T/o" && [ -S "$T/dead" ] || bad "the socket of a killed program: $(cat "$T/o")"
"$T/real" poke "$T/dead" >"$T/o" 2>&1; n=$((n+1)); grep -q 'unreachable' "$T/o" || bad "connecting to it: $(cat "$T/o")"
# waiting costs nothing: one wake in a second and a half
timeout 60 "$T/real" idle "$T/s" >"$T/o" 2>&1; n=$((n+1)); w=$(grep -c '^ev: wake' "$T/o"); [ "$w" -eq 1 ] || bad "idle: the wait came back $w times, not once: $(tail -3 "$T/o")"
HUA_CC="$T/cc" sh "$HS" test $D/fake.hua >"$T/o" 2>&1; n=$((n+1)); grep -q '7 passed, 0 failed' "$T/o" && ! grep -q Sanitizer "$T/o" || bad "fake.hua under the sanitizers: $(tail -5 "$T/o" | tr '\n' '|')"
sh "$HS" check $D/leak.hua >"$T/o" 2>&1
for w in "the listener from \`l.listen\`" "the connection from \`l.connect\`" "the connection from \`l.accept\`"; do n=$((n+1)); grep -Fq "$w" "$T/o" || bad "no leak warning for $w"; done
[ $fail -eq 0 ] && echo "PASS local_socks ($n checks)"
exit $fail
