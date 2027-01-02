#!/bin/sh
# H1: which C compiler hua.sh uses (HUA_CC, then the bundled zig cc, then an installed one) and the `hua toolchain`
# fetch with its SHA-256 check. Uses fake compilers and a fake wheel; downloads nothing. Needs an installed cc to wrap.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
H="$ROOT/hua.sh"; SRC="$ROOT/compiler/tests/toolchain_select/hello.hua"
REALCC=$(command -v cc || command -v gcc || command -v clang) || { echo "SKIP toolchain_select: needs an installed cc to wrap"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL toolchain_select: $1"; fail=1; }
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
PLAT=$(hua_tc_platform); VER=$(hua_tc_version); SHA=$(hua_tc_sha)
unset HUA_CC CC HUA_TOOLCHAIN_PIN ZIG_GLOBAL_CACHE_DIR
# a fake `zig`: logs its arguments, then runs the real compiler without the leading "cc"
FAKEZIG='#!/bin/sh
[ "$1" = version ] && { echo "'"$VER"'"; exit 0; }
echo "zig $*" >> "$FAKE_LOG"; shift
exec "'"$REALCC"'" "$@"'
build() { rm -f "$T/out"; "$H" build "$SRC" -o "$T/out" >"$T/b.out" 2>&1 && [ -x "$T/out" ] && [ "$("$T/out")" = "built with the chosen compiler" ]; }
# macOS sh (bash 3.2) keeps `X=y fn` assignments after a function returns, so the variables are set in a subshell
bwith() { ( export "$@"; build ); }
export FAKE_LOG="$T/log"; : > "$FAKE_LOG"
# 1 HUA_CC names the compiler; a missing one is a clear error
printf '#!/bin/sh\necho "wrapper $*" >> "$FAKE_LOG"\nexec "%s" "$@"\n' "$REALCC" > "$T/wrap"; chmod +x "$T/wrap"
bwith HUA_CC="$T/wrap" HUA_TOOLCHAIN_DIR="$T/none" || bad "HUA_CC wrapper did not build: $(cat "$T/b.out")"
grep -q '^wrapper ' "$FAKE_LOG" || bad "HUA_CC wrapper was not called"
bwith HUA_CC="$T/does-not-exist" HUA_TOOLCHAIN_DIR="$T/none" && bad "a missing HUA_CC was accepted"
grep -q 'HUA_CC' "$T/b.out" || bad "a missing HUA_CC gave no message naming HUA_CC"
# 1b a clang that stops at 256 nested brackets, as clang 18 and older do by themselves, builds deeply nested calls
if CL=$(command -v clang); then
  printf '#!/bin/sh\nexec "%s" -fbracket-depth=256 "$@"\n' "$CL" > "$T/oldclang"; chmod +x "$T/oldclang"
  (export HUA_CC="$T/oldclang"; "$H" test "$ROOT/compiler/tests/deep_brackets.hua") >"$T/b.out" 2>&1; grep -q '^3 examples: 3 passed' "$T/b.out" || bad "a clang with its old bracket limit: $(grep -m1 'error' "$T/b.out")"
else echo "note toolchain_select: no clang here; its bracket limit was not tried"; fi
# 2 bundled compiler is preferred over the installed one, only with the matching marker
D="$T/tc/zig-$VER-$PLAT"; mkdir -p "$D/ziglang"; printf '%s\n' "$FAKEZIG" > "$D/ziglang/zig"; chmod +x "$D/ziglang/zig"
printf 'wrong' > "$D/.pinned-sha256"; : > "$FAKE_LOG"
bwith HUA_TOOLCHAIN_DIR="$T/tc" || bad "build with a marker-less toolchain folder failed: $(cat "$T/b.out")"
grep -q '^zig ' "$FAKE_LOG" && bad "a toolchain folder with the wrong marker was used"
printf '%s' "$SHA" > "$D/.pinned-sha256"; : > "$FAKE_LOG"
bwith HUA_TOOLCHAIN_DIR="$T/tc" || bad "bundled build failed: $(cat "$T/b.out")"
grep -q '^zig cc ' "$FAKE_LOG" || bad "the bundled zig was not used first"
: > "$FAKE_LOG"; bwith HUA_CC="$T/wrap" HUA_TOOLCHAIN_DIR="$T/tc" ; grep -q '^zig ' "$FAKE_LOG" && bad "HUA_CC did not win over the bundled compiler"
# 3 nothing at all: a message that points to `hua toolchain`
mkdir -p "$T/bin"; for p in sh basename dirname mktemp rm cat cksum tr grep uname cp mv mkdir cmp awk sed head; do q=$(command -v $p) && ln -sf "$q" "$T/bin/$p"; done
rm -f "$T/out"; PATH="$T/bin" HUA_TOOLCHAIN_DIR="$T/none" "$H" build "$SRC" -o "$T/out" >"$T/b.out" 2>&1 && bad "built with no compiler at all"
grep -q 'hua toolchain' "$T/b.out" || bad "no-compiler message does not name 'hua toolchain': $(cat "$T/b.out")"
# 3b the runtime must compile for every target the bundled compiler can aim at (needs the real, fetched zig; skipped without it)
if RZ=$(hua_tc_zig 2>/dev/null); then
  for tg in x86_64-macos aarch64-macos x86_64-windows-gnu aarch64-windows-gnu x86_64-linux-musl aarch64-linux-musl; do
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" "$ROOT/compiler/runtime/hua_rt.c" -o "$T/rt.o" >"$T/x.out" 2>&1 || bad "hua_rt.c does not compile for $tg: $(head -3 "$T/x.out")"
  done
else echo "note toolchain_select: real bundled compiler not installed (hua toolchain); cross-target compile checks skipped"; fi
# 4 `hua toolchain`: fetch from a pin file (file:// URL), check the hash, refuse a mismatch
mkdir -p "$T/wheel/ziglang"; printf '%s\n' "$FAKEZIG" > "$T/wheel/ziglang/zig"
python3 -I -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1],"w"); i=zipfile.ZipInfo("ziglang/zig"); i.external_attr=0o755<<16; z.writestr(i,open(sys.argv[2]).read()); z.close()' "$T/z.whl" "$T/wheel/ziglang/zig" 2>/dev/null \
  || { echo "SKIP toolchain_select fetch checks: needs python3"; [ $fail -eq 0 ] && echo "ok   toolchain_select (without the fetch checks)"; exit $fail; }
WSHA=$(sha256sum "$T/z.whl" 2>/dev/null | awk '{print $1}'); [ -n "$WSHA" ] || WSHA=$(shasum -a 256 "$T/z.whl" | awk '{print $1}')
printf 'version %s\n%s %s 1 file://%s\n' "$VER" "$PLAT" "$WSHA" "$T/z.whl" > "$T/good.pin"
printf 'version %s\n%s %s 1 file://%s\n' "$VER" "$PLAT" "0000000000000000000000000000000000000000000000000000000000000000" "$T/z.whl" > "$T/bad.pin"
HUA_TOOLCHAIN_DIR="$T/tc2" HUA_TOOLCHAIN_PIN="$T/bad.pin" "$H" toolchain >"$T/t.out" 2>&1 && bad "a SHA-256 mismatch was installed"
grep -q MISMATCH "$T/t.out" || bad "mismatch message missing"
[ ! -e "$T/tc2/zig-$VER-$PLAT" ] || bad "a mismatching download left an install behind"
HUA_TOOLCHAIN_DIR="$T/tc2" HUA_TOOLCHAIN_PIN="$T/bad.pin" "$H" toolchain status >/dev/null 2>&1 && bad "status said installed after a refused download"
HUA_TOOLCHAIN_DIR="$T/tc2" HUA_TOOLCHAIN_PIN="$T/good.pin" "$H" toolchain >"$T/t.out" 2>&1 || bad "fetch with a matching hash failed: $(cat "$T/t.out")"
HUA_TOOLCHAIN_DIR="$T/tc2" HUA_TOOLCHAIN_PIN="$T/good.pin" "$H" toolchain status >/dev/null 2>&1 || bad "status says not installed after a fetch"
: > "$FAKE_LOG"; bwith HUA_TOOLCHAIN_DIR="$T/tc2" HUA_TOOLCHAIN_PIN="$T/good.pin" || bad "build after fetch failed: $(cat "$T/b.out")"
grep -q '^zig cc ' "$FAKE_LOG" || bad "the fetched compiler was not used"
[ $fail -eq 0 ] && echo "ok   toolchain_select"; exit $fail
