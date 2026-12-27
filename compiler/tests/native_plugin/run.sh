#!/bin/sh
# The native route end to end (finish plan D1, D2, G0): a real disk through the path fence, the object cache, HUA_CC=cc, the bundled compiler,
# ASan/UBSan/LSan on Linux, and a compile-only check for the Windows and macOS targets with the bundled zig cc (see tools/toolchain.sh).
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/native_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
SRC=compiler/tests/native_plugin/real_files.hua
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); trap 'rm -rf "$T" "$ROOT/build/native_plugin_links"' EXIT; fail=0
bad() { echo "FAIL native_plugin: $1"; fail=1; }
cat > "$T/want" <<'WANT'
ok 5
fail -4: access denied: the path is outside the folder this capability is limited to
fail -4: access denied: the path is outside the folder this capability is limited to
C calls made for the two refused paths: 0
fail 5: cannot open the file
read_only writable: false
full capability writable: true
ok 5
within: link made true, refused true, C calls 0, inside ok 5
by name: limited fail -4, full ok 5
done
WANT
same() { grep -v "^compiled " "$1" > "$1.f"; cmp -s "$T/want" "$1.f" || { bad "$2 printed:"; cat "$1"; }; }
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.before"

# 1 the default compiler (the bundled zig cc when it is installed, else cc)
./hua.sh run "$SRC" 2>/dev/null > "$T/out1" ; same "$T/out1" "default compiler"
# 2 HUA_CC=cc works too
if CCB=$(command -v cc || command -v gcc || command -v clang); then
  HUA_CC="$CCB" ./hua.sh run "$SRC" 2>/dev/null > "$T/out2"; same "$T/out2" "HUA_CC=$CCB"
else echo "note native_plugin: no installed cc; HUA_CC check skipped"; CCB=""; fi
# 3 the object cache: the plugin's C is compiled once, the second build compiles none of it
if [ -n "$CCB" ]; then
  printf '#!/bin/sh\necho "$*" >> "%s/cclog"\nexec "%s" "$@"\n' "$T" "$CCB" > "$T/wrap"; chmod +x "$T/wrap"; : > "$T/cclog"
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b1" >/dev/null 2>&1 || bad "build with a logging compiler failed"
  n1=$(grep -c 'native/shim.c' "$T/cclog")
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b2" >/dev/null 2>&1 || bad "second build failed"
  n2=$(grep -c 'native/shim.c' "$T/cclog")
  [ "$n1" = 1 ] || bad "the first build compiled the plugin's C $n1 times (want 1)"
  [ "$n2" = 1 ] || bad "the second build compiled the plugin's C again (cache miss: $n2 compiles in all)"
  grep 'native/shim.c' "$T/cclog" | grep -q -- '-include' || bad "the shim was not compiled with the generated header forced in (-include)"
  "$T/b2" > "$T/out3" 2>/dev/null; same "$T/out3" "the cached build"
fi
# 4 sanitizers on the compiler's own test run and on the real-disk program (needs an installed cc with the sanitizers)
if [ -n "$CCB" ] && printf 'int main(void){return 0;}' > "$T/s.c" && "$CCB" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null; then
  sh "$ROOT/tools/san_opts.sh" --self-test "$CCB" >/dev/null 2>"$T/san_st.err" || bad "san_opts self-test failed: $(cat "$T/san_st.err")"
  ASAN_OPTS=$(sh "$ROOT/tools/san_opts.sh" "$T/s.out")
  RT="$ROOT/compiler/runtime"; SH="$ROOT/plugins/nativedemo/native/shim.c"
  san() {   # san <mode: build|test> <hua file> <name>
    "$ROOT/bin/hua" "$1" "$2" "$T/$3.c" >/dev/null 2>&1 || { bad "the compiler rejected $2"; return; }
    "$CCB" -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHUA_LEAK_CHECK -I"$RT" -include "$T/$3.c.nativedemo.gen.h" "$T/$3.c" "$RT/hua_rt.c" "$SH" -lm -o "$T/$3.bin" 2>"$T/$3.cc.err" || { bad "sanitizer build of $2 failed: $(head -3 "$T/$3.cc.err")"; return; }
    ASAN_OPTIONS="$ASAN_OPTS" "$T/$3.bin" > "$T/$3.out" 2> "$T/$3.err"; rc=$?
    [ $rc -eq 0 ] || bad "$2 under the sanitizers: exit $rc: $(head -5 "$T/$3.err")"
  }
  san build "$SRC" real; same "$T/real.out" "real_files under the sanitizers"
  san test plugins/nativedemo/tests/all.hua demotests
  grep -q '34 passed, 0 failed' "$T/demotests.out" || bad "nativedemo tests under the sanitizers: $(tail -2 "$T/demotests.out")"
else echo "note native_plugin: sanitizers not available here; skipped"; fi
# 4b the symbol audit: nativedemo's recorded audit is current, and a plugin that calls fopen without `needs fs` is refused
sh tools/plugin_audit.sh plugins/nativedemo --check >"$T/aud" 2>&1 || bad "nativedemo's symbol audit: $(cat "$T/aud")"
cp -r plugins/nativedemo "$T/pa"; sed '/"fs"/d' "$T/pa/plugin.json" > "$T/pa/p.json"; mv "$T/pa/p.json" "$T/pa/plugin.json"
sh tools/plugin_audit.sh "$T/pa" --check >"$T/aud" 2>&1 && bad "the symbol audit accepted fopen in a plugin without needs fs"
grep -q 'fopen' "$T/aud" || bad "the audit refusal does not name the symbol: $(cat "$T/aud")"
# 4c `"needs": []` on one line must read as empty: the old parse ran on to the next `]` and took the words of the following array as needs
cp -r plugins/nativedemo "$T/pb"; python3 - "$T/pb/plugin.json" <<'PYEOF' 2>/dev/null
import re, sys
s = open(sys.argv[1]).read()
s = re.sub(r'"needs": \[[^\]]*\]', '"needs": []', s)
s = s.replace('"requires": []', '"requires": ["fs"]')
open(sys.argv[1], "w").write(s)
PYEOF
if command -v python3 >/dev/null 2>&1; then
  sh tools/plugin_audit.sh "$T/pb" --check >"$T/aud" 2>&1 && bad "the symbol audit took the words of \"requires\" as needs (a one-line \"needs\": [] ran on to the next array)"
  grep -q 'needs \[\]' "$T/aud" || bad "the audit of a plugin with empty needs does not say needs []: $(cat "$T/aud")"
fi
# 4d every capability a plugin can list in `needs` has a row in the symbol lists (`ui` had none)
for cap in fs net proc clock ui; do grep -q "^$cap	" tools/plugin_audit.lists || bad "tools/plugin_audit.lists has no row for the capability $cap"; done
# 5 the plugin and the generated glue compile for the Windows and macOS targets (compile only: nothing is run)
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  "$ROOT/bin/hua" build "$SRC" "$T/x.c" >/dev/null 2>&1 || bad "cannot generate C for the cross checks"
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-macos aarch64-macos x86_64-linux-musl aarch64-linux-musl; do
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" -include "$T/x.c.nativedemo.gen.h" "$ROOT/plugins/nativedemo/native/shim.c" -o "$T/shim.o" >"$T/x.out" 2>&1 || bad "the shim does not compile for $tg: $(head -3 "$T/x.out")"
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" "$T/x.c" -o "$T/x.o" >"$T/x.out" 2>&1 || bad "the generated C of a native plugin does not compile for $tg: $(head -3 "$T/x.out")"
  done
else echo "note native_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
# the work this script made in the shared cache goes away again
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.after"
comm -13 "$T/plug.before" "$T/plug.after" | while read -r d; do rm -rf "$ROOT/build/plug/$d"; done
[ $fail -eq 0 ] && echo "ok   native_plugin"; exit $fail
