#!/bin/sh
# Runs every fixture listed in compiler/tests/MANIFEST.txt with hua.sh and checks the expected outcome.
#   usage: tools/run_manifest.sh [-j N] [manifest]      (default manifest: compiler/tests/MANIFEST.txt)
# Manifest lines: "<class> <path relative to the repo root>" (no spaces in paths); blank lines and # lines are ignored.
#   pass    must pass `hua.sh test` (its >> examples hold, and it builds and runs)
#   reject  must be rejected by `hua.sh check`: non-zero exit, no crash, and a diagnostic on stderr
#   probe   must pass `hua.sh check`; a program to compile that has no >> examples to test
# Also fails when a .hua file under compiler/tests (miscompile-tests included) is missing from the manifest,
# is listed twice, or the manifest names a file that does not exist.
ROOT=$(cd "$(dirname "$0")/.." && pwd)
HUASH="$ROOT/hua.sh"
SELF="$ROOT/tools/run_manifest.sh"
cd "$ROOT" || exit 2

if [ "$1" = "--one" ]; then            # worker: --one <class> <path>
  cls=$2; f=$3
  tmp=$(mktemp "${TMPDIR:-/tmp}/manifest.XXXXXX"); trap 'rm -f "$tmp" "$tmp.err"' EXIT
  case "$cls" in
    pass)
      if "$HUASH" test "$f" >"$tmp" 2>&1; then echo "ok   pass   $f"; exit 0; fi
      printf 'FAIL pass   %s (hua test failed)\n' "$f"; exit 1 ;;
    reject)
      "$HUASH" check "$f" >"$tmp" 2>"$tmp.err"; rc=$?
      if [ $rc -eq 0 ]; then printf 'FAIL reject %s (was accepted)\n' "$f"; exit 1; fi
      if [ $rc -ge 126 ]; then printf 'FAIL reject %s (compiler crashed, exit %s)\n' "$f" "$rc"; exit 1; fi
      if [ ! -s "$tmp.err" ]; then printf 'FAIL reject %s (rejected with no diagnostic)\n' "$f"; exit 1; fi
      echo "ok   reject $f"; exit 0 ;;
    rejectbuild)   # must be rejected by `hua.sh build` (rules that only build/run enforce, e.g. a missing main)
      "$HUASH" build "$f" -o "$tmp.bin" >"$tmp" 2>"$tmp.err"; rc=$?; rm -f "$tmp.bin"
      if [ $rc -eq 0 ]; then printf 'FAIL rejectbuild %s (was accepted)\n' "$f"; exit 1; fi
      if [ $rc -ge 126 ]; then printf 'FAIL rejectbuild %s (compiler crashed, exit %s)\n' "$f" "$rc"; exit 1; fi
      if [ ! -s "$tmp.err" ]; then printf 'FAIL rejectbuild %s (rejected with no diagnostic)\n' "$f"; exit 1; fi
      echo "ok   rejectbuild $f"; exit 0 ;;
    probe)
      if "$HUASH" check "$f" >"$tmp" 2>&1; then echo "ok   probe  $f"; exit 0; fi
      printf 'FAIL probe  %s (check failed)\n' "$f"; exit 1 ;;
    *) printf 'FAIL %s %s (unknown class)\n' "$cls" "$f"; exit 1 ;;
  esac
fi

JOBS=1
if [ "$1" = "-j" ]; then JOBS=$2; shift 2; fi
MANIFEST=${1:-$ROOT/compiler/tests/MANIFEST.txt}
[ -f "$MANIFEST" ] || { echo "run_manifest: no manifest at $MANIFEST" >&2; exit 2; }
T=$(mktemp -d "${TMPDIR:-/tmp}/manifest.XXXXXX"); trap 'rm -rf "$T"' EXIT
tr -d '\r' <"$MANIFEST" | grep -v '^[[:space:]]*\(#\|$\)' | sed 's/[[:space:]]*$//' >"$T/list"

bad=0
while read -r cls f; do
  case "$cls" in pass|reject|rejectbuild|probe) ;; *) echo "FAIL bad class '$cls' for $f"; bad=1 ;; esac
  [ -f "$f" ] || { echo "FAIL listed but missing: $f"; bad=1; }
done <"$T/list"
find compiler/tests -name '*.hua' | sort >"$T/disk"
awk '{print $2}' "$T/list" | sort >"$T/listed"
comm -23 "$T/disk" "$T/listed" | sed 's/^/FAIL not classified in the manifest: /' >"$T/problems"
uniq -d "$T/listed" | sed 's/^/FAIL listed twice: /' >>"$T/problems"
if [ -s "$T/problems" ]; then cat "$T/problems"; bad=1; fi
[ $bad -eq 0 ] || { echo "run_manifest: the manifest is inconsistent"; exit 1; }

xargs -L 1 -P "$JOBS" "$SELF" --one <"$T/list" >"$T/out"
sort -k3 "$T/out"
fails=$(grep -c '^FAIL' "$T/out"); total=$(wc -l <"$T/list" | tr -d ' ')
got=$(grep -c '^\(ok\|FAIL\)' "$T/out")
if [ "$got" -ne "$total" ]; then echo "FAIL $((total - got)) fixture(s) produced no result (a worker died)"; fails=$((fails + total - got)); fi
echo "run_manifest: $total fixtures, $fails failed"
[ "$fails" -eq 0 ]
