# Sourced by hua.sh and bootstrap.sh: picks the C compiler. Not run on its own.
#   1. HUA_CC           a C compiler program you name (gcc/clang-style command line); wins over everything
#   2. bundled zig cc   the pinned toolchain fetched by `hua toolchain` (tools/toolchain.sh); the default
#   3. an installed compiler: $CC, then cc, gcc, clang
# Sets HUA_CC_KIND (override|bundled|installed), HUA_CC_ID (names the compiler in the runtime-object cache key),
# and defines hua_cc "$@". Returns 1 and prints a message when no compiler is found.
# The caller sets HUA_TOOLS to the tools folder before sourcing this file.
. "$HUA_TOOLS/toolchain.lib.sh"

hua_cc_select() {
  HUA_CC_KIND=""; HUA_CC_BIN=""; HUA_CC_ID=""
  if [ "$HUA_CC" = "zig" ]; then
    HUA_CC_BIN=$(hua_tc_zig 2>/dev/null) || { echo "hua: HUA_CC is set to 'zig', but the bundled toolchain is not installed (run: hua toolchain)" >&2; return 1; }
    HUA_CC_KIND=bundled; HUA_CC_ID="zig-$(hua_tc_version)-$(hua_tc_sha)"; return 0
  fi
  if [ -n "$HUA_CC" ]; then
    HUA_CC_BIN=$(command -v "$HUA_CC" 2>/dev/null) || { echo "hua: HUA_CC is set to '$HUA_CC', which is not a program on this machine" >&2; return 1; }
    HUA_CC_KIND=override; HUA_CC_ID="override:$HUA_CC_BIN"; return 0
  fi
  if hua_tc_zig >/dev/null 2>&1; then
    HUA_CC_BIN=$(hua_tc_zig); HUA_CC_KIND=bundled; HUA_CC_ID="zig-$(hua_tc_version)-$(hua_tc_sha)"; return 0
  fi
  for c in "$CC" cc gcc clang; do
    [ -n "$c" ] || continue
    if p=$(command -v "$c" 2>/dev/null); then HUA_CC_BIN=$p; HUA_CC_KIND=installed; HUA_CC_ID="installed:$p"; return 0; fi
  done
  echo "hua: no C compiler found. Run 'hua toolchain' once to fetch the bundled one (about 100 MB, checked against a pinned SHA-256), or install cc/gcc/clang, or set HUA_CC." >&2
  return 1
}

# A program may nest brackets 200 deep, which is up to 600 in C. An older clang stops at 256 unless told otherwise; only clang
# reads CCC_OVERRIDE_OPTIONS (`#`: silently), so no compiler has to be asked what it is.
HUA_CC_DEEP="# +-fbracket-depth=2048"
hua_cc() {
  if [ "$HUA_CC_KIND" = bundled ]; then
    [ -n "$ZIG_GLOBAL_CACHE_DIR" ] || { ZIG_GLOBAL_CACHE_DIR=$(hua_tc_dir)/zig-cache; export ZIG_GLOBAL_CACHE_DIR; }
    "$HUA_CC_BIN" cc "$@"
  else
    CCC_OVERRIDE_OPTIONS=${CCC_OVERRIDE_OPTIONS:-$HUA_CC_DEEP} "$HUA_CC_BIN" "$@"
  fi
}
