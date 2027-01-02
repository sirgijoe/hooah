#!/bin/sh
# The checked run mode (HUA_VERIFY=1; compiler/runtime/hua_verify.h): every value is tested against its declared type.
# 1. off by default: the C has no test in it. 2. on: correct code runs as before and nothing is reported. 3. a wrong type written into the C
# by this script is found, in the fault and in the report file. 4. each program in holes/ (none now; a new hole goes there) is a known hole of the checker: `check` refuses it
# (the hole is closed) or the mode stops it with R816. Run alone: sh compiler/tests/verify/run.sh. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/verify; T=$(mktemp -d "${TMPDIR:-/tmp}/verify.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
unset HUA_VERIFY HUA_VERIFY_REPORT HUA_VERIFY_ITEMS
bad() { echo "FAIL verify: $1"; fail=1; }
ok() { n=$((n+1)); }

ok; bin/hua test $D/ok.hua "$T/off.c" >/dev/null 2>&1 || bad "ok.hua does not build"
grep -q 'hua_v\|hua_verify' "$T/off.c" && bad "the mode is off, but the C has its tests"
ok; HUA_VERIFY=0 bin/hua test $D/ok.hua "$T/off0.c" >/dev/null 2>&1; cmp -s "$T/off.c" "$T/off0.c" || bad "HUA_VERIFY=0 changes the C"

ok; HUA_VERIFY=1 HUA_VERIFY_REPORT="$T/rep" sh "$HS" test $D/ok.hua >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -q '13 examples: 13 passed' "$T/o" || bad "ok.hua under the mode (exit $rc): $(tr '\n' '|' <"$T/o" | head -c 400)"
if [ -f "$T/rep" ] && grep -q '^HOLE\|^UNKNOWN' "$T/rep"; then bad "ok.hua is correct, but reported: $(grep '^HOLE\|^UNKNOWN' "$T/rep" | head -2 | tr '\t\n' ' |')"; fi

# a Result known by half (`Text!_`) and an Option around a Result (`(Int!Text)?`) are types the mode reads too
ok; HUA_VERIFY=1 HUA_VERIFY_REPORT="$T/rep3" sh "$HS" test compiler/tests/result_slots/half_good.hua >"$T/o" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -q '^HOLE' "$T/rep3" 2>/dev/null || bad "half_good.hua under the mode (exit $rc): $(cat "$T/rep3" "$T/o" 2>/dev/null | grep -v '^UNKNOWN' | tr '\t\n' ' |' | head -c 400)"

# generic records: each field is tested against the type argument the record was made with
for g in ops uses json_csv places; do
  say="^HOLE\\|^UNKNOWN"; [ $g = uses ] && say="^HOLE"   # a generic rule of another module does not say where a type of this one is declared
  rm -f "$T/rep4"; ok; HUA_VERIFY=1 HUA_VERIFY_REPORT="$T/rep4" sh "$HS" test compiler/tests/generic_data/$g.hua >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && ! grep -q "$say" "$T/rep4" 2>/dev/null || bad "generic_data/$g.hua under the mode (exit $rc): $(cat "$T/rep4" "$T/o" 2>/dev/null | tr '\t\n' ' |' | head -c 400)"
done

ok; HUA_VERIFY=1 bin/hua build $D/ok.hua "$T/on.c" >/dev/null 2>&1
sed 's/"Int", \("[^"]*", [^,]*, [0-9]*, "value Box\.w"\)/"Text", \1/' "$T/on.c" >"$T/sab.c"
cmp -s "$T/on.c" "$T/sab.c" && bad "found no test for the value Box.w in the C"
if ${CC:-cc} -w -O0 -I compiler/runtime -o "$T/sab" "$T/sab.c" compiler/runtime/hua_rt.c -lm -ldl -lpthread >"$T/o" 2>&1; then
  ok; "$T/sab" >"$T/o" 2>&1; rc=$?
  [ $rc -ne 0 ] && grep -q 'fault\[R816\]: ok.hua line [0-9]*: `value Box.w`: expected Text, found Int 2' "$T/o" || bad "a wrong type was not found (exit $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
  ok; HUA_VERIFY_REPORT="$T/rep2" "$T/sab" >"$T/o" 2>&1; rc=$?
  [ $rc -eq 0 ] && grep -q '^HOLE.*value Box.w' "$T/rep2" || bad "the report file (exit $rc): $(cat "$T/rep2" 2>/dev/null | head -c 300)"
else bad "the checked C does not compile: $(head -c 300 "$T/o")"; fi

# the mode frees what it does not keep (the leak checker of a sanitizer build, where there is one)
case $(sh tools/san_opts.sh --cc "${CC:-cc}" 2>/dev/null) in *detect_leaks=1*)
  printf '#!/bin/sh\nexec %s -fsanitize=address -fno-omit-frame-pointer -g "$@"\n' "${CC:-cc}" >"$T/san-cc"; chmod +x "$T/san-cc"
  for g in $D/ok.hua compiler/tests/generic_data/ops.hua compiler/tests/result_slots/half_good.hua; do
    ok; HUA_CC="$T/san-cc" HUA_VERIFY=1 ASAN_OPTIONS=detect_leaks=1 sh "$HS" test $g >"$T/o" 2>&1; rc=$?
    [ $rc -eq 0 ] && ! grep -q Sanitizer "$T/o" || bad "$g under the mode leaks (exit $rc): $(grep -E 'ERROR|SUMMARY|#[1-4]' "$T/o" | head -6 | tr '\n' '|')"
  done ;;
esac

for f in $D/holes/*.hua; do
  [ -f "$f" ] || continue
  case $f in *_lib.hua) continue ;; esac
  ok; if sh "$HS" check $f >"$T/o" 2>&1; then
    HUA_VERIFY=1 sh "$HS" run $f >"$T/o" 2>&1; rc=$?
    [ $rc -ne 0 ] && grep -q 'fault\[R816\]' "$T/o" || bad "$(basename $f): passes check and the mode does not stop it (exit $rc): $(tr '\n' '|' <"$T/o" | head -c 300)"
  fi
done
[ $fail -eq 0 ] && echo "verify: ok ($n checks)"
exit $fail
