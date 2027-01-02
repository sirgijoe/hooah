#!/bin/sh
# Native plugins with threads of their own (ABI 2): events and queues from a thread, and no thread left when the program ends.
# Run alone: sh compiler/tests/plugin_threads/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
D=compiler/tests/plugin_threads; T=$(mktemp -d "${TMPDIR:-/tmp}/plugin_threads.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
export HUA_PLUGIN_ROOT="$ROOT/$D/shipped"
bad() { echo "FAIL plugin_threads: $1"; fail=1; }
# want <how> <part> <exit status> <stdout, then stderr, lines joined by |>
want() {
  n=$((n+1)); timeout 60 "$T/$1" "$2" >"$T/o" 2>"$T/e"; rc=$?; cat "$T/e" >>"$T/o"
  [ $rc -eq "$3" ] && [ "$(tr '\n' '|' <"$T/o")" = "$4" ] || bad "$1 $2: status $rc, printed $(head -c 1500 "$T/o" | tr '\n' '|')"
}
all() {
  want $1 post 0 "ok 1000000 of 1000000 posts|closed 1000000|"
  want $1 echo 0 "ok 1000000 bytes through a queue of 5000|closed 1|"
  want $1 once 0 "ok one event after a wait|closed 300|"
  want $1 end 0 "open|closed 2|closed 1|"
  want $1 exit 5 "open|closed 2|closed 1|"
  want $1 fault 1 "open|fault[R802]: division by zero|  in main (line 157)|closed 2|closed 1|"
}
# stop <how> <part> <signal> <status> <all it prints>: a stop signal the program does not ask about
stop() {
  : >"$T/o"   # the job may empty it late: the "open" of the check before must not be taken for this one's
  "$T/heed" "$T/$1" "$2" >"$T/o" 2>&1 & P=$!
  i=0; while ! grep -q '^open' "$T/o" 2>/dev/null && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
  sleep 0.2; kill -$3 $P; wait $P 2>/dev/null; rc=$?; n=$((n+1))
  [ $rc -eq "$4" ] && [ "$(tr '\n' '|' <"$T/o")" = "$5" ] || bad "$1 $2, SIG$3: status $rc, printed $(head -c 1500 "$T/o" | tr '\n' '|')"
}
LATE="hua: a thread of the native plugin did not stop within 2 seconds"
build() {   # build <how> <C compiler and flags>
  printf '#!/bin/sh\nexec %s "$@"\n' "$2" >"$T/cc_$1"; chmod +x "$T/cc_$1"   # a name of its own: compiled objects are kept by this name
  HUA_CC="$T/cc_$1" sh hua.sh build $D/live.hua -o "$T/$1" >"$T/o" 2>&1 || { bad "live.hua does not build ($1): $(tail -5 "$T/o")"; return 1; }
}
can() { printf 'int main(void){return 0;}' >"$T/t.c" && cc $1 "$T/t.c" -o "$T/t" 2>/dev/null && "$T/t" 2>/dev/null; }

# A background job of sh ignores SIGINT, and what is ignored stays ignored in every program it starts, this suite too when it runs in one.
printf '#include <signal.h>\n#include <unistd.h>\nint main(int c, char** v) { (void)c; signal(SIGINT, SIG_DFL); execv(v[1], v + 1); return 127; }\n' >"$T/heed.c"
cc "$T/heed.c" -o "$T/heed" || exit 1
build plain cc || exit 1
all plain
stop plain sleep TERM 143 "open|closed 2|closed 1|"
stop plain next TERM 143 "open|closed 2|closed 1|"
stop plain next INT 130 "open|closed 2|closed 1|"
stop plain busy TERM 143 "open|$LATE (the handle of a native rule); the program ends without it|"
want plain stuck 3 "open|$LATE (the handle of evdemo.worker); the program ends without it|"
want plain owner 1 "fault[R821]: native rule evdemo.no_owner: made an event source or a queue, but gives no handle that could own it|  in no_owner (evdemo.hua line 38) <- main (line 135)|"
want plain gone 1 "ok a closed handle is out of the wait|closed 0|fault[R814]: ev.watch: no open plugin handle has an event source with this id|  in gone (line 115) <- main (line 132)|"
# no data race, and no thread that nobody joined, however the program ends
if can -fsanitize=thread; then
  build tsan "cc -fsanitize=thread -g -O1" && { all tsan; stop tsan sleep TERM 143 "open|closed 2|closed 1|"; stop tsan next TERM 143 "open|closed 2|closed 1|"; }
else echo "SKIP plugin_threads: the thread sanitizer is not here"; fi
if can -fsanitize=address,undefined; then
  build asan "cc -fsanitize=address,undefined -g -O1" && { export ASAN_OPTIONS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && ASAN_OPTIONS="detect_leaks=0"; all asan; }
else echo "SKIP plugin_threads: the address sanitizer is not here"; fi
# the audit: threads are allowed because plugin.json says so, and `hua trust` says it too
if [ "$(uname)" = Linux ] && command -v nm >/dev/null 2>&1; then
  n=$((n+1)); sh tools/plugin_audit.sh $D/plugins/evdemo --check >"$T/o" 2>&1 || bad "audit: $(cat "$T/o")"
  cp -R $D/plugins/evdemo "$T/quiet"; sed 's/"threads":true,//' $D/plugins/evdemo/plugin.json >"$T/quiet/plugin.json"
  n=$((n+1)); ! sh tools/plugin_audit.sh "$T/quiet" --check >"$T/o" 2>&1 && grep -q 'pthread_create' "$T/o" || bad "the audit lets a plugin without \`threads\` start one: $(cat "$T/o")"
fi
mkdir "$T/root"; n=$((n+1)); HUA_PLUGIN_ROOT="$T/root" sh hua.sh trust $D/plugins/evdemo >"$T/o" 2>&1; grep -q 'keeps threads of its own running' "$T/o" && grep -q 'is linked with pthread on linux' "$T/o" || bad "hua trust does not say it: $(cat "$T/o")"
[ $fail = 0 ] && echo "PASS plugin_threads ($n checks)"
exit $fail
