#!/bin/sh
# Runtime cache key (pre-freeze, Dec 2026). static.sh: every `#include "..."` of hua_rt.c / hua_rt.h is hashed into the key of both launchers.
# Behaviour: in an isolated copy (hua.sh, tools/, compiler/runtime/, bin/hua in the repo layout), a program printing "é".upper gives É.
# hua_case_table.h is compiled in only with -DHUA_CASE_TABLE (the Python front end does that through HUA_CC=tools/astra/case-cc), so
# the copy builds through such a HUA_CC wrapper. Then the {233,233,201}, row of the case table is changed so é no longer maps to É; the
# next run must build a second runtime object under build/rt/ and print é (before the fix the key ignored the header, the old object
# was reused and still printed É). run.ps1 is the hua.ps1 version.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/rtcache.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL rtcache: $1"; fail=1; }
sh "$ROOT/compiler/tests/rtcache/static.sh" || fail=1
[ -x "$ROOT/bin/hua" ] || { echo "FAIL rtcache: bin/hua missing (run bootstrap.sh first)"; exit 1; }
C="$T/copy"; mkdir -p "$C/compiler" "$C/bin" || exit 1
cp "$ROOT/hua.sh" "$C/" && cp -R "$ROOT/tools" "$C/tools" && cp -R "$ROOT/compiler/runtime" "$C/compiler/runtime" && cp "$ROOT/bin/hua" "$C/bin/hua" || { echo "FAIL rtcache: copy failed"; exit 1; }
W="$T/case-cc"; printf '#!/bin/sh\nexec "${RTC_CC:-cc}" -DHUA_CASE_TABLE "$@"\n' > "$W"; chmod +x "$W"; HUA_CC=$W; export HUA_CC
command -v "${RTC_CC:-cc}" >/dev/null 2>&1 || { echo "FAIL rtcache: no cc on PATH (set RTC_CC to a gcc-style compiler)"; exit 1; }
printf 'rule main(sys)\n    sys.print("\303\251".upper)\nend\n' > "$T/up.hua"
o1=$(sh "$C/hua.sh" run "$T/up.hua" 2>&1); r1=$?
[ $r1 -eq 0 ] && [ "$o1" = "$(printf '\303\211')" ] || bad "first run: want É, rc 0; got rc $r1: $o1"
n1=$(ls "$C/build/rt" 2>/dev/null | wc -l | tr -d ' ')
[ "$n1" = 1 ] || bad "first run: want 1 folder under build/rt, got $n1"
TB="$C/compiler/runtime/hua_case_table.h"
cp "$TB" "$T/table.orig"
sed 's/{233,233,201},/{233,233,233},/' "$T/table.orig" > "$TB"
cmp -s "$T/table.orig" "$TB" && { bad "sed changed nothing in hua_case_table.h (the {233,233,201}, row is gone?)"; exit 1; }
o2=$(sh "$C/hua.sh" run "$T/up.hua" 2>&1); r2=$?
[ $r2 -eq 0 ] && [ "$o2" = "$(printf '\303\251')" ] || bad "after the case-table change: want é (a rebuilt runtime), rc 0; got rc $r2: $o2"
n2=$(ls "$C/build/rt" 2>/dev/null | wc -l | tr -d ' ')
[ "$n2" = 2 ] || bad "after the case-table change: want 2 folders under build/rt, got $n2"
[ $fail -eq 0 ] && echo "PASS rtcache: a case-table change gives a new runtime key and a rebuilt runtime object"
exit $fail
