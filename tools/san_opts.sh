#!/bin/sh
# Shared AddressSanitizer options helper for sanitizer test suites.
# Probes whether the sanitizer runtime supports `detect_leaks=1` (Linux LSan)
# instead of checking the OS name, so macOS Apple Clang ASan (which aborts on
# detect_leaks=1) still runs full ASan + UBSan + -DHUA_LEAK_CHECK cleanly.
#
# Usage:
#   sh tools/san_opts.sh <probe_bin> [extra_opts]
#   sh tools/san_opts.sh --cc <cc_cmd> [extra_opts]
#   sh tools/san_opts.sh --self-test [cc_cmd]
set -eu

_join_opts() {
  if [ -n "${1:-}" ] && [ -n "${2:-}" ]; then
    printf '%s:%s\n' "$1" "$2"
  elif [ -n "${1:-}" ]; then
    printf '%s\n' "$1"
  else
    printf '%s\n' "${2:-}"
  fi
}

_probe_bin() {
  bin=$1
  extra=${2:-}
  if ASAN_OPTIONS=detect_leaks=1 "$bin" >/dev/null 2>&1; then
    _join_opts "detect_leaks=1" "$extra"
  else
    printf '%s\n' "$extra"
  fi
}

case "${1:-}" in
  --cc)
    cc_cmd=${2:?missing compiler for --cc}
    extra=${3:-}
    T=$(mktemp -d "${TMPDIR:-/tmp}/hua_san.XXXXXX")
    trap 'rm -rf "$T"' EXIT
    printf 'int main(void){return 0;}\n' >"$T/p.c"
    if "$cc_cmd" -fsanitize=address "$T/p.c" -o "$T/p.out" >/dev/null 2>&1; then
      _probe_bin "$T/p.out" "$extra"
    else
      printf '%s\n' "$extra"
    fi
    ;;
  --self-test)
    cc_cmd=${2:-cc}
    T=$(mktemp -d "${TMPDIR:-/tmp}/hua_san_st.XXXXXX")
    trap 'rm -rf "$T"' EXIT
    printf 'int main(void){return 0;}\n' >"$T/ok.c"
    if ! "$cc_cmd" -O0 -fsanitize=address "$T/ok.c" -o "$T/ok.out" >/dev/null 2>&1; then
      echo "SKIP san_opts self-test ($cc_cmd has no AddressSanitizer)"
      exit 0
    fi
    opts=$(_probe_bin "$T/ok.out" "")
    # Guard against weakening Linux: a broken probe must never silently drop detect_leaks=1 on Linux.
    if [ "$(uname -s)" = "Linux" ]; then
      case "$opts" in
        *detect_leaks=1*) ;;
        *) echo "FAIL san_opts: probe dropped detect_leaks=1 on Linux (got '$opts')" >&2; exit 1 ;;
      esac
      cat >"$T/leak.c" <<'EOF'
#include <stdlib.h>
#include <string.h>
int main(void) {
    char *volatile p = (char *)malloc(64);
    if (!p) return 0;
    memset(p, 1, 64);
    p = NULL;
    return 0;
}
EOF
      "$cc_cmd" -O0 -g -fsanitize=address "$T/leak.c" -o "$T/leak.out" >/dev/null 2>&1 || { echo "FAIL san_opts: could not compile leak guard" >&2; exit 1; }
      set +e
      ASAN_OPTIONS="$opts" "$T/leak.out" >"$T/leak.out.txt" 2>"$T/leak.err.txt"
      lrc=$?
      set -e
      if [ "$lrc" -eq 0 ]; then
        echo "FAIL san_opts: deliberate leak was NOT caught on Linux (ASAN_OPTIONS=$opts)" >&2
        exit 1
      fi
      if ! grep -Eqi 'LeakSanitizer|detected memory leaks' "$T/leak.err.txt"; then
        echo "FAIL san_opts: deliberate leak failed without LeakSanitizer diagnostic: $(head -n 3 "$T/leak.err.txt")" >&2
        exit 1
      fi
    fi
    # Verify the clean binary always succeeds under the chosen options on every OS.
    ASAN_OPTIONS="$opts" "$T/ok.out" >/dev/null 2>&1 || { echo "FAIL san_opts: clean binary failed with ASAN_OPTIONS=$opts" >&2; exit 1; }
    echo "ok   san_opts (ASAN_OPTIONS=${opts:-<empty>})"
    ;;
  "")
    echo "usage: sh tools/san_opts.sh <probe_bin> [extra_opts] | --cc <cc> [extra_opts] | --self-test [cc]" >&2
    exit 2
    ;;
  *)
    _probe_bin "$1" "${2:-}"
    ;;
esac
