#!/bin/sh
# Runtime cache key (pre-freeze, Dec 2026): every `#include "..."` in compiler/runtime/hua_rt.c and hua_rt.h must be one of the files
# hashed into the build/rt/<key> folder name, in hua.sh (the KEY= line) and in hua.ps1 (the foreach list), or a change to that header
# leaves a stale cached runtime object linked. Plain sh; prints FAIL lines and exits 1 on a miss.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
RT=compiler/runtime; fail=0
SH_KEY=$(grep '^KEY=$(cat ' hua.sh)
PS_KEY=$(grep 'foreach (\$n in "hua_rt.c"' hua.ps1)
[ -n "$SH_KEY" ] || { echo "FAIL rtcache static: no KEY= line found in hua.sh"; exit 1; }
[ -n "$PS_KEY" ] || { echo "FAIL rtcache static: no runtime key foreach line found in hua.ps1"; exit 1; }
for n in $(sed -n 's/^[[:space:]]*#[[:space:]]*include[[:space:]]*"\([^"]*\)".*/\1/p' "$RT/hua_rt.c" "$RT/hua_rt.h" | sort -u); do
  case "$SH_KEY" in *"\$RT/$n\""*) ;; *) echo "FAIL rtcache static: hua.sh runtime key does not hash $n"; fail=1 ;; esac
  case "$PS_KEY" in *"\"$n\""*) ;; *) echo "FAIL rtcache static: hua.ps1 runtime key does not hash $n"; fail=1 ;; esac
done
[ $fail -eq 0 ] && echo "PASS rtcache static: every runtime include is in both cache keys"
exit $fail
