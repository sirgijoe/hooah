#!/bin/sh
# The `needs` word `action`: what `hua trust` says about a native plugin that lists it. The rest is in MANIFEST.txt (compiler/tests/plugin_action).
# Run alone: sh compiler/tests/plugin_action/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
D=compiler/tests/plugin_action; T=$(mktemp -d "${TMPDIR:-/tmp}/plugin_action.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
WANT='note: `actnat` asks to be handed actions (its Hooah code can then use whatever your program puts in one; its C code is never handed one) (`action` in its needs).'
HUA_PLUGIN_ROOT="$T" sh hua.sh trust $D/native/plugins/actnat >"$T/o" 2>&1 || fail=1
grep -Fxq "$WANT" "$T/o" || fail=1
[ "$(HUA_PLUGIN_ROOT="$ROOT/plugins" sh hua.sh run $D/with_word.hua 2>/dev/null | grep -c '^said by the plugin$')" = 2 ] || { echo "FAIL plugin_action: the action did not run twice"; exit 1; }
[ $fail -eq 0 ] && echo "PASS plugin_action (2 checks)" || echo "FAIL plugin_action: hua trust says: $(cat "$T/o")"
exit $fail
