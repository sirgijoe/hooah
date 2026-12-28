#!/bin/sh
# D9 (Dec 2026): `Buffer`. The examples and the refused programs are in MANIFEST.txt; this checks what the manifest cannot: the generated programs
# under ASan, UBSan and LSan and under the runtime's own leak check, the split, the untyped and the checked build, the faults, the peak memory of a
# picture inverted in place, and the tools. A plugin that fills a Buffer: plugins/nativedemo, compiler/tests/native_plugin.
# Run alone: sh compiler/tests/buffer/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D=compiler/tests/buffer; T=$(mktemp -d "${TMPDIR:-/tmp}/buffer.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL buffer: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }

OPTS="detect_leaks=1:detect_stack_use_after_return=0"; [ "$(uname)" = Darwin ] && OPTS="detect_leaks=0"   # macOS has no LSan
k=0
for how in "-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer -g" "-DHUA_LEAK_CHECK"; do
  k=$((k+1)); W="$T/cc$k"   # its own path: the runtime cache is keyed by it
  printf '#!/bin/sh\nexec cc %s "$@"\n' "$how" >"$W"; chmod +x "$W"
  for ty in 1 0; do for f in values holders; do
    HUA_TYPED=$ty HUA_SPLIT=$ty HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" test $D/$f.hua >"$T/o" 2>&1; rc=$?
    n=$((n+1)); [ $rc -eq 0 ] || bad "$f.hua (typed and split $ty) with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
    hasnt "$T/o" "Sanitizer" "$f.hua with $how"; hasnt "$T/o" "LEAK CHECK FAILED" "$f.hua with $how"; hasnt "$T/o" "runtime error" "$f.hua with $how"
  done; done
  HUA_CC="$W" ASAN_OPTIONS="$OPTS" sh "$HS" run $D/values.hua >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] && [ "$(tail -1 "$T/o")" = "8748 181 1000" ] || bad "run values.hua with $how: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
done
HUA_VERIFY=1 sh "$HS" test $D/values.hua >"$T/o" 2>&1; has "$T/o" "15 examples: 15 passed, 0 failed" "the checked run mode"

# every fault, in the typed and in the untyped build, with the sanitizers watching
for ty in 1 0; do
  HUA_TYPED=$ty HUA_CC="$T/cc1" sh "$HS" build $D/faults.hua -o "$T/faults$ty" >"$T/o" 2>&1 || bad "build faults.hua (typed $ty): $(tail -3 "$T/o")"
  while IFS='	' read -r c want; do
    ASAN_OPTIONS="$OPTS" "$T/faults$ty" "$c" </dev/null >"$T/o" 2>&1; has "$T/o" "$want" "fault $c (typed $ty)"; hasnt "$T/o" "Sanitizer" "fault $c (typed $ty)"
  done <$D/faults.expected
done

# a 3840x2160 RGBA picture: the peak of the process may not pass that of a 1x1 picture by more than the picture and 3% (the start of the process has a peak of its own, so a little less is right too)
peak() {   # peak <width> <height> <first line expected>
  rm -f "$T/inv"; "$T/invert" "$1" "$2" >"$T/inv" 2>&1 & pid=$!; i=0
  while [ ! -s "$T/inv" ] && [ $i -lt 600 ]; do sleep 0.1; i=$((i+1)); done
  kb=$(sed -n 's/^VmHWM:[^0-9]*\([0-9]*\).*/\1/p' /proc/$pid/status); kill $pid 2>/dev/null; wait $pid 2>/dev/null; has "$T/inv" "$3" "invert $1 $2"
}
if [ -r /proc/self/status ]; then
  sh "$HS" build $D/invert.hua -o "$T/invert" >"$T/o" 2>&1 || bad "build invert.hua: $(tail -3 "$T/o")"
  peak 1 1 "4 255 1020 255 255 255"; small=$kb; peak 3840 2160 "33177600 4199178240 6376181760 255 255 255"; big=$kb; n=$((n+1))
  [ $((big - small)) -ge 30000 ] && [ $((big - small)) -le 33372 ] || bad "peak memory of a 32400 KiB picture: $big KiB against $small KiB for a 1x1 picture"
  echo "note buffer: a 32400 KiB picture inverted in place takes $((big - small)) KiB more than a 1x1 picture"
fi

mkdir "$T/p"; cp $D/values.hua $D/kit.hua "$T/p/"; : >"$T/p/hua.toml"; A="$T/p/values.hua"
sh "$HS" outline "$A" >"$T/o" 2>&1; has "$T/o" "rule use_key(key Buffer) Bytes" "outline shows the type"
sh "$HS" impact "$A" invert >"$T/o" 2>&1; has "$T/o" "IMPACT invert: 3 sites" "impact of a rule that takes a Buffer"
sh "$HS" rename "$T/p/kit.hua" Picture.pixels rgba >"$T/o" 2>&1; has "$T/p/kit.hua" "    p.rgba[at + 3] = 255" "rename a field that holds a Buffer"
sh "$HS" test "$A" >"$T/o" 2>&1; has "$T/o" "15 examples: 15 passed, 0 failed" "after the rename"
cp $D/values.hua "$T/p/f.hua"; sh "$HS" fmt "$T/p/f.hua" >"$T/o" 2>&1; n=$((n+1)); cmp -s "$T/p/f.hua" $D/values.hua || bad "fmt changed values.hua"
sh "$HS" check $D/unused.hua >"$T/o" 2>&1; has "$T/o" "line 4: warning: \`buf.int16_le(..)\` computes a value and discards it here" "a read on its own line"
has "$T/o" "line 5: warning: \`Buffer(..)\` builds a value and discards it here" "a Buffer on its own line"; hasnt "$T/o" "line 6" "\`.fill\` on its own line"; hasnt "$T/o" "line 7" "\`.set_int8\` on its own line"
sh "$HS" fm --topic pixels >"$T/o" 2>&1; has "$T/o" "makes \`n\` zero bytes" "fm --topic pixels"

[ $fail -eq 0 ] && echo "PASS buffer ($n checks)"
exit $fail
