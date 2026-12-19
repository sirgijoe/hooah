#!/bin/sh
# `hua patch` keeps the target file's permission bits (single file and --batch); it used to leave 0600 from mktemp.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
T=$(mktemp -d "${TMPDIR:-/tmp}/pperm.XXXXXX"); trap 'rm -rf "$T"' EXIT; bad=0
mode() { ls -l "$1" | cut -c2-10; }
printf '>> (2) == 4\nrule dbl(x Int) Int\n    x * 2\nend\n' >"$T/a.hua"; chmod 644 "$T/a.hua"
printf '>> (2) == 4\nrule dbl(x Int) Int\n    x + x\nend\n' | sh "$ROOT/hua.sh" patch "$T/a.hua" dbl --stdin >"$T/o1" 2>&1 || { echo "FAIL patch_perms: patch failed: $(head -c 300 "$T/o1")"; bad=1; }
grep -Fq 'x + x' "$T/a.hua" && [ "$(mode "$T/a.hua")" = "rw-r--r--" ] || { echo "FAIL patch_perms: single file mode $(mode "$T/a.hua"), want rw-r--r--"; bad=1; }
cp "$T/a.hua" "$T/b.hua"; chmod 664 "$T/b.hua"
printf '=== b.hua dbl\n>> (2) == 4\nrule dbl(x Int) Int\n    2 * x\nend\n' >"$T/plan.txt"
sh "$ROOT/hua.sh" patch "$T/b.hua" --batch "$T/plan.txt" >"$T/o2" 2>&1 || { echo "FAIL patch_perms: batch failed: $(head -c 300 "$T/o2")"; bad=1; }
grep -Fq '2 * x' "$T/b.hua" && [ "$(mode "$T/b.hua")" = "rw-rw-r--" ] || { echo "FAIL patch_perms: batch mode $(mode "$T/b.hua"), want rw-rw-r--"; bad=1; }
[ $bad -eq 0 ] && echo "PASS patch_perms"; exit $bad
