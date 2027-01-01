#!/bin/sh
# hp_window: a native plugin with `ui` in its needs reads the title of the program's real window; one without gets no window.
# Run alone: sh compiler/tests/plugin_window/run.sh (Linux with Xvfb). Windows twin: run.ps1.
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
[ "$(uname)" = Linux ] || { echo "SKIP plugin_window: Linux only"; exit 0; }
D=compiler/tests/plugin_window; T=$(mktemp -d "${TMPDIR:-/tmp}/plugin_window.XXXXXX"); XPID=""; trap '[ -n "$XPID" ] && kill $XPID 2>/dev/null; rm -rf "$T"' EXIT; fail=0
export HUA_PLUGIN_ROOT="$ROOT/$D/shipped"
if command -v nm >/dev/null 2>&1; then
  sh tools/plugin_audit.sh $D/plugins/windemo --check >"$T/o" 2>&1 || { echo "FAIL plugin_window: the audit of windemo: $(cat "$T/o")"; fail=1; }
  ! sh tools/plugin_audit.sh $D/plugins/nowin --check >"$T/o" 2>&1 && grep -q 'hp_window' "$T/o" || { echo "FAIL plugin_window: the audit lets a plugin without \`ui\` ask for the window: $(cat "$T/o")"; fail=1; }
fi
sh hua.sh build $D/live.hua -o "$T/live" >"$T/o" 2>&1 || { echo "FAIL plugin_window: live.hua does not build: $(tail -5 "$T/o")"; exit 1; }
command -v Xvfb >/dev/null 2>&1 || { echo "SKIP plugin_window: Xvfb is not installed"; exit $fail; }
if [ -d /tmp/.X11-unix ] && [ ! -w /tmp/.X11-unix ]; then echo "SKIP plugin_window: Xvfb would not start: /tmp/.X11-unix is read-only, as under WSLg"; exit $fail; fi
N=""
for i in 21 22 23 24 25 26 27 28 29 30 31 32 33 34 35 36 37 38 39; do
  [ -e "/tmp/.X$i-lock" ] || [ -e "/tmp/.X11-unix/X$i" ] && continue
  Xvfb ":$i" -screen 0 640x480x24 -nolisten tcp -noreset >"$T/xvfb.log" 2>&1 & XPID=$!
  k=0; while [ $k -lt 300 ] && [ ! -e "/tmp/.X11-unix/X$i" ] && kill -0 $XPID 2>/dev/null; do sleep 0.1; k=$((k+1)); done
  [ -e "/tmp/.X11-unix/X$i" ] && kill -0 $XPID 2>/dev/null && { N=$i; break; }
  kill $XPID 2>/dev/null; XPID=""
done
[ -n "$N" ] || { echo "SKIP plugin_window: Xvfb would not start"; exit $fail; }
timeout 30 env DISPLAY=:$N "$T/live" >"$T/o" 2>&1; grep -q '^ok hp_window' "$T/o" || { echo "FAIL plugin_window: $(cat "$T/o")"; fail=1; }
[ $fail = 0 ] && echo "PASS plugin_window"
exit $fail
