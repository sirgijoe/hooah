#!/bin/sh
# Trimming the build caches must not take away what another build is using: entries used in the last 10 minutes stay,
# however many there are; older ones beyond the newest 16 still go. Run in a private copy, so the real caches are left alone.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/compiler" "$T/build/plug" && cp -r "$ROOT/bin" "$ROOT/hua.sh" "$ROOT/tools" "$T/" && cp -r "$ROOT/compiler/runtime" "$T/compiler/" || exit 1
i=0; while [ $i -lt 40 ]; do i=$((i+1)); mkdir "$T/build/plug/fresh-$i"; : >"$T/build/plug/fresh-$i/a.o"; done
i=0; while [ $i -lt 40 ]; do i=$((i+1)); mkdir "$T/build/plug/stale-$i"; touch -t 202001010000 "$T/build/plug/stale-$i"; done
printf 'rule main(sys)\n    sys.print("ok")\nend\n' >"$T/p.hua"
out=$(sh "$T/hua.sh" run "$T/p.hua" 2>&1) || { echo "FAIL cache_keep: the program did not run: $out"; exit 1; }
fresh=$(ls "$T/build/plug" | grep -c '^fresh-'); stale=$(ls "$T/build/plug" | grep -c '^stale-')
[ "$fresh" -eq 40 ] || { echo "FAIL cache_keep: only $fresh of 40 entries in use survived the trim"; exit 1; }
[ "$stale" -eq 0 ] || { echo "FAIL cache_keep: $stale old entries were not trimmed"; exit 1; }
echo "PASS cache_keep (2 checks)"
