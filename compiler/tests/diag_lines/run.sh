#!/bin/sh
# Diagnostic line numbers: an error inside an f-string must name the line the f-string is on, not line 1.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/diag_lines/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
T="$ROOT/compiler/tests/miscompile-tests"
bad=0
chk() {  # file, expected text in the message
    out=$("$ROOT/bin/hua" build "$T/$1.hua" "${TMPDIR:-/tmp}/diag_lines.$$.c" 2>&1); rc=$?
    rm -f "${TMPDIR:-/tmp}/diag_lines.$$.c"
    case "$out" in *"$2"*) [ $rc -ne 0 ] && { echo "ok   $1"; return; } ;; esac
    echo "FAIL $1 (rc=$rc): $out"; bad=1
}
chk fstring_line "line 7:"
chk fstring_unknown_name "line 6: unknown name"
exit $bad
