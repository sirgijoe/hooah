#!/bin/sh
# A capability method works only on a capability of its own kind: every function of hua_rt.h that takes a capability stops with
# fault[R813] when it is given a Text or a capability of another kind. The list of functions is read from the header, so a new one is covered.
# The checker's side is in MANIFEST.txt (compiler/tests/cap_kinds). Run alone: sh compiler/tests/cap_kinds/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
RT=compiler/runtime; T=$(mktemp -d "${TMPDIR:-/tmp}/cap_kinds.XXXXXX"); trap 'rm -rf "$T"' EXIT
tr -d '\r' <$RT/hua_rt.h | awk '
/^(HuaVal|void|int64_t|double|bool) hua_[a-z0-9_]+\(HuaVal (cap|ui)[,)]/ {
  name = $2; sub(/\(.*/, "", name)
  if (name ~ /^hua_hp_/ || name == "hua_cap_need") next
  args = $0; sub(/^[^(]*\(/, "", args); sub(/\);.*/, "", args)
  n = split(args, a, /, */); call = ""
  for (i = 2; i <= n; i++) {
    if (a[i] ~ /^HuaVal /) call = call ", hua_text(\"x\")"
    else if (a[i] ~ /^const char\*/) call = call ", \"\""
    else if (a[i] != "...") call = call ", 0"
  }
  own = name ~ /^hua_env_/ ? 1 : name ~ /^hua_signal_/ ? 2 : 0
  printf "    TRY(%s, %d, %s(v%s));\n", name, own, name, call
}' >"$T/calls.h"
cat >"$T/t.c" <<'EOF_C'
#include "hua_rt.h"
#include <stdio.h>
static int bad, n;
/* one call given v: a fault comes back here through the jump that `>>` examples use */
#define GIVE(val, name, call) do { jmp_buf jb; HuaVal v = (val); hua_test_begin(&jb); \
    if (setjmp(jb) == 0) { (void)(call); hua_test_end(); printf("FAIL cap_kinds: %s takes %s\n", #name, #val); bad = 1; } \
    else hua_test_faulted(#name); n++; } while (0)
#define TRY(name, own, call) do { GIVE(hua_text("x"), name, call); if (own != 1) GIVE(hua_env_fake(hua_map_new()), name, call); \
    if (own != 2) GIVE(hua_signal_fake(), name, call); } while (0)
int main(void) {
#include "calls.h"
    printf("calls %d\n", n);
    return bad;
}
EOF_C
HUA_TOOLS="$ROOT/tools"; . "$ROOT/tools/cc.sh"
hua_cc_select >/dev/null 2>&1 && hua_cc -std=gnu11 -O1 -w -I$RT -I"$T" "$T/t.c" $RT/hua_rt.c -lm -o "$T/t" >"$T/cc" 2>&1 || { echo "FAIL cap_kinds: the C program did not build: $(head -c 300 "$T/cc")"; exit 1; }
"$T/t" >"$T/o" 2>&1; rc=$?
faults=$(grep -c 'fault\[R813\]: expected [a-z]*\.[A-Z][a-z]*, found' "$T/o"); calls=$(sed -n 's/^calls //p' "$T/o")
[ $rc -eq 0 ] && [ "${calls:-0}" -gt 400 ] && [ "$faults" = "$calls" ] && { echo "PASS cap_kinds ($calls calls)"; exit 0; }
grep '^FAIL cap_kinds' "$T/o" | head -20; grep '^FAIL' "$T/o" | grep -v '^FAIL cap_kinds\|R813' | head
echo "FAIL cap_kinds: rc $rc, $calls calls, $faults faults: $(tail -n 2 "$T/o")"; exit 1
