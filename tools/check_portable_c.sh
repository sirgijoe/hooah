#!/bin/sh
# Portable-C check: the C that hua generates must compile with a strict ISO C11 compiler (no GNU extensions such as
# statement expressions, which MSVC rejects). Generates C for every pass/probe fixture in compiler/tests/MANIFEST.txt
# and runs  cc -std=c11 -pedantic-errors -fsyntax-only  on it.   usage: tools/check_portable_c.sh   (after ./bootstrap.sh)
ROOT=$(cd "$(dirname "$0")/.." && pwd)
RT="$ROOT/compiler/runtime"; CC=${CC:-cc}
cd "$ROOT" || exit 2
T=$(mktemp -d "${TMPDIR:-/tmp}/portable.XXXXXX"); trap 'rm -rf "$T"' EXIT
bad=0; n=0
grep -E '^(pass|probe)[[:space:]]' compiler/tests/MANIFEST.txt | tr -d '\r' | while read -r cls f _rest; do
  echo "$f"
done >"$T/list"
while read -r f; do
  n=$((n+1))
  "$ROOT/bin/hua" test "$f" "$T/x.c" >/dev/null 2>&1 || { echo "FAIL $f (hua rejected it)"; bad=1; continue; }
  # the runtime header may use things ISO C forbids; report only errors that come from the generated file itself
  # MSVC limits: at most 128 nested blocks, and no C string literal over ~16,000 bytes (we allow 8,000)
  awk 'BEGIN{d=0;m=0;ins=0;len=0;ml=0}
       { n=length($0); for(i=1;i<=n;i++){ c=substr($0,i,1)
           if(ins){ if(c=="\\"){i++;len++} else if(c=="\""){ins=0; if(len>ml)ml=len} else len++ }
           else if(c=="\""){ins=1;len=0}
           else if(c=="\047"){ i++; if(substr($0,i,1)=="\\") i++; i++ }
           else if(c=="/" && substr($0,i+1,1)=="/") break
           else if(c=="{"){d++; if(d>m)m=d} else if(c=="}") d-- } ins=0 }
       END{ if(m>100) print "block nesting " m " (limit 100)"; if(ml>8000) print "string literal of " ml " bytes (limit 8000)" }' "$T/x.c" >"$T/lim"
  if [ -s "$T/lim" ]; then echo "FAIL $f (MSVC limit)"; cat "$T/lim"; bad=1; fi
  "$CC" -std=c11 -pedantic-errors -fsyntax-only -I"$RT" "$T/x.c" 2>"$T/err"
  if grep -q "x\.c:[0-9]*:[0-9]*: error" "$T/err"; then echo "FAIL $f"; grep "x\.c:[0-9]*:[0-9]*: error" "$T/err" | head -3; bad=1; fi
done <"$T/list"
echo "check_portable_c: $n programs, $([ $bad -eq 0 ] && echo clean || echo FAILED)"
exit $bad
