#!/bin/sh
# Linux/macOS launcher, same commands as hua.cmd:  ./hua.sh <check|build|test|run> file.hua [-v] [-o out] [-- args]
# Exit codes (all hua commands): 0 ok, 1 failed or refused, 2 usage error, 3 ambiguous / unknown symbol / incomplete result; `run` exits with the program's own code.
# `test` prints failures and one summary line (`test <folder>`: every .hua file in it with `>>` examples), `-v` (or HUA_VERBOSE=1) adds a PASS line per example; `run` prints only the program's output, `-v` shows the build line on stderr.
# Run ./bootstrap.sh once first. ui opens real windows on Windows, on Linux (X11 or XWayland, libX11 loaded at run time) and on macOS (Cocoa, loaded at run time); with no window system u.open answers false and says why on stderr.
# Each invocation works in its own temporary directory (removed on exit), so concurrent runs never share files.
# this file may be run through a link to it; CDPATH would make `cd` print the folder
_self=$0
while [ -L "$_self" ]; do _to=$(readlink "$_self"); case "$_to" in /*) _self=$_to ;; *) _self=$(dirname "$_self")/$_to ;; esac; done
ROOT=$(CDPATH= cd "$(dirname "$_self")" && pwd)
HUA="$ROOT/bin/hua"; RT="$ROOT/compiler/runtime"; HUA_TOOLS="$ROOT/tools"
USAGE="usage: $0 <check|build|test|run> file.hua [-v] [-o out] [check: --strict] [--allow-slow (test --fuzz, patch)] [patch: --strict --no-fuzz --line old new --verbose] [-- args]   or   $0 test <folder> [--recursive]   or   $0 status <folder>   or   $0 new <name> [folder]   or   $0 patch file.hua --delete <rule>   or   $0 pin|trust <plugin folder>   or   $0 toolchain [status|path]   or   $0 outline|context|slice|impact|deps|search|rename|fm|fmt ...   or   $0 help (every command with its flags)"
[ $# -ge 1 ] || { echo "$USAGE" >&2; exit 2; }
# --timings (check and test, any position before any `--`): one last line `timings: parse N check N codegen N [cc N run N] ms` (F1)
# --allow-slow (any position, before any `--`): fuzz step-limit hits from slow recursion (naive fib) become WARN, loops still FAIL (HUA_FUZZ_ALLOW_SLOW=1)
# -v / --verbose (every command but patch, whose own `--verbose` is read below; any position before the program's own arguments and before any `--`, so before or after the file name, -o or --fuzz): same as HUA_VERBOSE=1
# -o / -OutExe (any letter case) take the next word as the output name; only `build` has them (group 20)
hua_outflag() { case "$1" in -o|-O|-[Oo][Uu][Tt][Ee][Xx][Ee]) return 0 ;; esac; return 1; }
_n=$#; _i=0; _dd=0; _c1=$1; _ent=0; _skip=0; _stop=0; _slow=0; _strict=0
while [ "$_i" -lt "$_n" ]; do
  _a=$1; shift; _i=$((_i + 1))
  if [ "$_dd" -eq 0 ] && [ "$_a" = "--allow-slow" ]; then HUA_FUZZ_ALLOW_SLOW=1; export HUA_FUZZ_ALLOW_SLOW; _slow=1
  elif [ "$_dd" -eq 0 ] && [ "$_a" = "--timings" ] && { [ "$_c1" = "check" ] || [ "$_c1" = "test" ]; }; then HUA_TIMINGS=1; export HUA_TIMINGS
  elif [ "$_dd" -eq 0 ] && [ "$_a" = "--strict" ] && [ "$_c1" = "check" ]; then _strict=1   # group 24 (D4, check only, any position before any `--`): a warning makes check exit 1
  elif [ "$_dd" -eq 0 ] && [ "$_i" -gt 1 ] && [ "$_stop" -eq 0 ] && [ "$_skip" -eq 0 ] && [ "$_c1" != "patch" ] && { [ "$_a" = "-v" ] || [ "$_a" = "--verbose" ]; }; then HUA_VERBOSE=1
  else
    if [ "$_dd" -eq 0 ] && [ "$_i" -gt 1 ]; then
      if [ "$_skip" -eq 1 ]; then _skip=0
      elif [ "$_c1" = "build" ] && hua_outflag "$_a"; then _skip=1
      elif [ "$_c1" != "run" ] && { [ "$_a" = "--fuzz" ] || [ "${_a#-}" != "$_a" ]; }; then :   # run: the first word after the file (flag or not) starts the program's arguments
      elif [ "$_ent" -eq 0 ]; then _ent=1
      else _stop=1; fi
    fi
    { [ "$_a" = "--" ] && _dd=1; set -- "$@" "$_a"; }
  fi
done
CMD=$1
# C compiler: HUA_CC if set, else the bundled zig cc (fetched by `hua toolchain`), else an installed cc/gcc/clang. See tools/cc.sh.
if [ "$CMD" = "toolchain" ]; then shift; exec sh "$ROOT/tools/toolchain.sh" "$@"; fi
# pack: a Windows folder, a Linux folder and a macOS app (tools/pack.hua), built with the same compiler as `build`
if [ "$CMD" = "pack" ]; then
  shift; [ -x "$HUA" ] || { echo "Missing bin/hua. Run ./bootstrap.sh first." >&2; exit 1; }
  . "$HUA_TOOLS/cc.sh"; hua_cc_select || exit 1
  if [ "$HUA_CC_KIND" = bundled ] && [ -z "$ZIG_GLOBAL_CACHE_DIR" ]; then ZIG_GLOBAL_CACHE_DIR=$(hua_tc_dir)/zig-cache; export ZIG_GLOBAL_CACHE_DIR; fi
  CCC_OVERRIDE_OPTIONS=${CCC_OVERRIDE_OPTIONS:-$HUA_CC_DEEP}; export CCC_OVERRIDE_OPTIONS
  exec sh "$ROOT/hua.sh" run "$HUA_TOOLS/pack.hua" -- "$ROOT" "$HUA_CC_KIND" "$HUA_CC_BIN" "$@"
fi
# source tools: hua fmt, outline, impact, context, fm, search, deps, slice, rename, new, diagnose (runs `hua.sh test -v` itself); help, --help, -h print every command (see docs/FM.md)
case "$CMD" in fmt|outline|impact|context|fm|search|deps|slice|rename|new|diagnose|lsp|version|--version|-V|help|--help|-h) [ -x "$HUA" ] || { echo "Missing bin/hua. Run ./bootstrap.sh first." >&2; exit 1; }; exec "$HUA" "$@" ;; esac
# status [folder] (A10): bin/hua's summary lines, then `test <folder>` as `tests:` (its failure lines, at most 8); exit 1 only when a test fails
if [ "$CMD" = "status" ]; then
  [ -x "$HUA" ] || { echo "Missing bin/hua. Run ./bootstrap.sh first." >&2; exit 1; }
  _sr=""; if [ $# -eq 3 ] && { [ "$3" = "--recursive" ] || [ "$3" = "-r" ]; }; then _sr=--recursive; set -- "$1" "$2"; fi
  [ $# -le 2 ] || { echo "usage: $0 status [folder] [--recursive]" >&2; exit 2; }
  _d=${2:-.}; "$HUA" status "$_d" || exit $?
  _o=$(HUA_TEST_HINT=0 sh "$ROOT/hua.sh" test "$_d" $_sr </dev/null 2>&1); _rc=$?
  printf '%s\n' "$_o" | sed '$d' | head -n 8
  _l=$(printf '%s\n' "$_o" | tail -n 1); echo "tests: ${_l#*: }"
  case "$_l" in *": no .hua files with examples"*) exit 0 ;; esac
  exit $_rc
fi
case "$CMD" in
  check|build|test|run|pin|trust|patch) ;;
  *) [ -x "$HUA" ] && exec "$HUA" "$@"; echo "hua.sh: unknown command '$CMD'" >&2; echo "$USAGE" >&2; exit 2 ;;   # bin/hua says `did you mean` (1.9)
esac
# patch output is compact by default: no PASS line per example; the counts, fuzz, diff and warning lines and the result line stay, and a
# rejected patch starts with `PATCH REJECTED` and shows the `>>` line of each failing example under its FAIL line. `--verbose` (patch only; taken
# out here, never as the value of --line, --body-file, --entry, --root, --batch or --delete) gives the full old output, a PASS line per example.
_pverb=0
if [ "$CMD" = "patch" ]; then
  _pv=0; _pn=$#; _pi=0
  while [ "$_pi" -lt "$_pn" ]; do
    _a=$1; shift; _pi=$((_pi + 1))
    if [ "$_pv" -gt 0 ]; then _pv=$((_pv - 1)); set -- "$@" "$_a"; continue; fi
    case "$_a" in
      --verbose) _pverb=1; continue ;;
      --line) _pv=2 ;;
      --body-file|--entry|--root|--batch|--delete) _pv=1 ;;
    esac
    set -- "$@" "$_a"
  done
  if [ $_pverb -eq 1 ]; then HUA_TEST_VERBOSE=1; export HUA_TEST_VERBOSE; else unset HUA_TEST_VERBOSE; fi
fi
[ $# -ge 2 ] || { echo "$USAGE" >&2; exit 2; }
[ -x "$HUA" ] || { echo "Missing bin/hua. Run ./bootstrap.sh first." >&2; exit 1; }
# group 20 (F4-F6): check, build, test, pin and trust take one file (test: or one folder) and only their own flags, in any order; any other
# word is exit 2 with the command's usage line (it used to be ignored). `run`: the words after the file go to the program. hua.ps1 has the same table.
hua_strict() {
  _sc=$1; shift; _np=0; _p1=""; _sfz=0; _src=0; _sdd=0; _sw=file; { [ "$_sc" = pin ] || [ "$_sc" = trust ]; } && _sw=folder
  while [ $# -gt 0 ]; do
    _w=$1; shift
    if [ $_sdd -eq 0 ]; then
      case "$_sc:$_w" in
        *:--) _sdd=1; continue ;;
        *:-v|*:--verbose) continue ;;
        test:--fuzz) _sfz=1; continue ;;
        test:--recursive|test:-r) _src=1; continue ;;
        build:-[Gg][Uu][Ii]) continue ;;   # Windows: no console window; nothing to do on Linux and macOS
      esac
      if [ "$_sc" = build ] && hua_outflag "$_w"; then
        [ $# -ge 1 ] || { echo "hua build: $_w needs a file name" >&2; "$HUA" flag-usage "$_sc" >&2; exit 2; }
        shift; continue
      fi
      case "$_w" in -?*) "$HUA" flag-usage "$_sc" "$_w"; exit 2 ;; esac
    fi
    _np=$((_np + 1)); [ $_np -eq 1 ] && { _p1=$_w; continue; }
    echo "hua $_sc: one $_sw at a time; \`$_w\` is an extra argument (run hua $_sc once for each $_sw)" >&2; "$HUA" flag-usage "$_sc" >&2; exit 2
  done
  [ $_np -ge 1 ] || { "$HUA" flag-usage "$_sc" >&2; exit 2; }
  [ $_slow -eq 1 ] && [ $_sfz -eq 0 ] && { echo "hua $_sc: \`--allow-slow\` is only for \`test --fuzz\` and \`patch\`" >&2; "$HUA" flag-usage "$_sc" >&2; exit 2; }
  if [ "$_sc" = test ] && [ -d "$_p1" ]; then
    [ $_sfz -eq 0 ] || { echo "hua test: \`--fuzz\` takes a file, not a folder" >&2; "$HUA" flag-usage "$_sc" >&2; exit 2; }
  elif [ $_src -eq 1 ]; then echo "hua $_sc: \`--recursive\` is for a folder" >&2; "$HUA" flag-usage "$_sc" >&2; exit 2
  fi
  return 0
}
case "$CMD" in check|build|test|pin|trust) hua_strict "$@" ;; esac
# test <folder> [--recursive|-r]: `hua test` on every .hua file with `>>` examples that `bin/hua testlist` lists (the folder itself; with --recursive its
# subfolders too, see the module-roots design 2.7); the output of each failing file (at most 5 lines, without its own summary), then one summary
# line. Each file is its own entry; a used module that is itself in the list runs its examples only in its own run (HUA_TEST_LISTED), one that is not
# runs them with every file that uses it. The files without examples are checked (B74). Exit 1 when one fails or does not compile, or none has examples.
_tr=""
if [ "$CMD" = "test" ] && [ $# -eq 3 ] && [ -d "$2" ] && { [ "$3" = "--recursive" ] || [ "$3" = "-r" ]; }; then _tr=--recursive; set -- "$1" "$2"; fi
if [ "$CMD" = "test" ] && [ $# -eq 3 ] && [ -d "$3" ] && { [ "$2" = "--recursive" ] || [ "$2" = "-r" ]; }; then _tr=--recursive; set -- "$1" "$3"; fi
if [ "$CMD" = "test" ] && [ $# -eq 2 ] && [ -d "$2" ]; then
  D=${2%/}; [ -n "$D" ] || D=/; _n=0; _nf=0; _fail=""; _skip=0; _hf=""
  _TL=$(mktemp -d "${TMPDIR:-/tmp}/hua.XXXXXX") || { echo "hua.sh: cannot create a work directory" >&2; exit 1; }
  trap 'rm -rf "$_TL"' EXIT
  "$HUA" testlist "$D" $_tr >"$_TL/rel" 2>"$_TL/note"
  while IFS= read -r r; do [ -n "$r" ] && printf '%s\n' "$D/$r"; done <"$_TL/rel" >"$_TL/listed"
  "$HUA" testlist "$D" $_tr --no-examples >"$_TL/bare" 2>/dev/null
  [ -z "$_tr" ] && _skip=$(grep -c . "$_TL/bare")
  while IFS= read -r r; do
    [ -n "$r" ] || continue
    f="$D/$r"; _n=$((_n + 1))
    _o=$(HUA_TEST_HINT=0 HUA_TEST_LISTED="$_TL/listed" sh "$ROOT/hua.sh" test "$f" </dev/null 2>&1) && continue
    _nf=$((_nf + 1)); _fail="$_fail${_fail:+, }$r"
    [ -z "$_hf" ] && printf '%s\n' "$_o" | grep -Eq '^[0-9]+ examples?: [0-9]+ passed, [1-9][0-9]* failed$' && _hf=$f
    printf '%s\n' "$_o" | grep -Ev '^(PASS |[0-9]+ examples?: )' | head -n 5
  done <"$_TL/rel"
  while IFS= read -r r; do
    [ -n "$r" ] || continue
    _o=$(sh "$ROOT/hua.sh" check "$D/$r" </dev/null 2>&1) && continue
    _n=$((_n + 1)); _nf=$((_nf + 1)); _fail="$_fail${_fail:+, }$r"
    printf '%s\n' "$_o" | head -n 5
  done <"$_TL/bare"
  grep -v '^$' "$_TL/note"
  _sk=""; [ $_skip -gt 0 ] && _sk=" ($_skip without examples)"
  [ $_n -eq 0 ] && { echo "test $D: no .hua files with examples$_sk"; exit 1; }
  [ $_nf -eq 0 ] && { echo "test $D: $_n files pass$_sk"; exit 0; }
  echo "test $D: $_n files, $_nf FAIL ($_fail)$_sk"
  [ -n "$_hf" ] && [ "${HUA_TEST_HINT:-1}" != 0 ] && echo "hint: run hua diagnose $_hf to group failures by rule"   # group 15c: once, the last line
  exit 1
fi
if [ "$CMD" = "patch" ]; then
  # fuzz faults found while patching are WARN (the rule may leave an index or a division to its caller); --strict makes them FAIL, a loop that never ends always FAILs
  HUA_FUZZ_SOFT=1; export HUA_FUZZ_SOFT
  for a in "$@"; do [ "$a" = "--strict" ] && unset HUA_FUZZ_SOFT; done
  for a in "$@"; do { [ "$a" = "--no-test" ] || [ "$a" = "--delete" ]; } && exec "$HUA" "$@"; done   # --delete (B5) runs no tests
fi
if [ "$CMD" = "pin" ] || [ "$CMD" = "trust" ]; then [ -d "$2" ] || { echo "hua.sh: no such plugin folder: $2" >&2; exit 1; }; exec "$HUA" "$CMD" "$2"; fi
PRE_FUZZ=0
if [ "$CMD" = "test" ] && [ "$2" = "--fuzz" ]; then
  [ $# -ge 3 ] || { echo "$USAGE" >&2; exit 2; }
  PRE_FUZZ=1; ENTRY=$3; shift 3
else
  ENTRY=$2; shift 2
fi
if [ "$CMD" = "patch" ]; then
  WORK=$(mktemp -d "${TMPDIR:-/tmp}/hua.XXXXXX") || { echo "hua.sh: cannot create a work directory" >&2; exit 1; }
  COMMITTING=0; CUR_TMP=""; BAK_LOG=""
  hua_rollback() {
    [ -n "${CUR_TMP:-}" ] && rm -f "$CUR_TMP" 2>/dev/null || true
    if [ -n "${BAK_LOG:-}" ] && [ -f "$BAK_LOG" ]; then
      TAB_R=$(printf '\t')
      while IFS=$TAB_R read -r bp dp; do
        [ -n "$bp" ] && [ -n "$dp" ] || continue
        cp "$bp" "$dp" 2>/dev/null || true
      done < "$BAK_LOG"
    fi
  }
  hua_cleanup() {
    if [ "${COMMITTING:-0}" -eq 1 ]; then
      hua_rollback
    fi
    rm -rf "$WORK"
  }
  trap 'hua_cleanup' EXIT
  trap 'hua_cleanup; exit 130' INT
  trap 'hua_cleanup; exit 143' TERM
  IS_BATCH=0
  if [ "$ENTRY" = "--batch" ]; then
    IS_BATCH=1; STEM="batch"
  else
    [ -f "$ENTRY" ] || { echo "hua.sh: no such file: $ENTRY" >&2; exit 1; }
    STEM=$(basename "$ENTRY" .hua)
    for a in "$@"; do [ "$a" = "--batch" ] && IS_BATCH=1; done
  fi
  STAGE_HUA="$WORK/$STEM.patched.hua"
  STAGE_MANIFEST="$WORK/batch.manifest"
  BODY_HUA="$WORK/body.hua"
  READ_STDIN=0
  for a in "$@"; do [ "$a" = "--stdin" ] && READ_STDIN=1; done
  if [ "$READ_STDIN" -eq 1 ]; then
    cat > "$BODY_HUA"
    set -- "$ENTRY" "$@"
    # rebuild args replacing --stdin with --body-file "$BODY_HUA"
    first=1
    for a in "$@"; do
      if [ "$first" -eq 1 ]; then set --; first=0; fi
      if [ "$a" = "--stdin" ]; then set -- "$@" --body-file "$BODY_HUA"; else set -- "$@" "$a"; fi
    done
    STAGE_OUT=$("$HUA" patch "$@" --stage-c "$WORK/$STEM.gen.c" --stage-hua "$STAGE_HUA" --stage-manifest "$STAGE_MANIFEST") || exit $?
  else
    STAGE_OUT=$("$HUA" patch "$ENTRY" "$@" --stage-c "$WORK/$STEM.gen.c" --stage-hua "$STAGE_HUA" --stage-manifest "$STAGE_MANIFEST") || exit $?
  fi
  set --
else
OUT=""; VERBOSE=${HUA_VERBOSE:-0}; _fz=0
if [ "$CMD" = "run" ]; then   # run: -v, then the program's own arguments (`--` optional); -o belongs to the program too
  while [ "$1" = "-v" ] || [ "$1" = "--verbose" ]; do VERBOSE=1; shift; done
else   # check, build, test: hua_strict let only their own flags through, in any order
  while [ $# -gt 0 ]; do
    if [ "$CMD" = "build" ] && hua_outflag "$1"; then OUT=$2; shift 2; continue; fi
    case "$1" in -v|--verbose) VERBOSE=1 ;; --fuzz) _fz=1 ;; esac
    shift
  done
fi
if [ "$CMD" = "test" ] && [ "$VERBOSE" != 0 ] && [ -n "$VERBOSE" ]; then HUA_TEST_VERBOSE=1; export HUA_TEST_VERBOSE; fi
[ "$1" = "--" ] && shift
[ -f "$ENTRY" ] || { echo "hua.sh: no such file: $ENTRY" >&2; exit 1; }
WORK=$(mktemp -d "${TMPDIR:-/tmp}/hua.XXXXXX") || { echo "hua.sh: cannot create a work directory" >&2; exit 1; }
trap 'rm -rf "$WORK"' EXIT
trap 'exit 130' INT; trap 'exit 143' TERM
STEM=$(basename "$ENTRY" .hua)
hua_ms() { _t=$(date +%s%N 2>/dev/null); case "$_t" in *N|'') echo $(( $(date +%s) * 1000 )) ;; *) echo $(( _t / 1000000 )) ;; esac; }
hua_timings() {   # F1: prints the phase line; $1 = extra phases (`cc N run N`) or empty
  [ "${HUA_TIMINGS:-}" = 1 ] || return 0
  _tl=$(cat "$WORK/$STEM.gen.c.timings" 2>/dev/null) || _tl="parse ? check ? codegen ?"
  echo "timings: $_tl${1:+ $1} ms"
}
MODE=build; [ "$CMD" = "test" ] && MODE=test; [ "$CMD" = "check" ] && MODE=check
if [ "$CMD" = "test" ] && [ "$PRE_FUZZ" -eq 1 ]; then MODE=fuzz; fi
if [ "$CMD" = "test" ] && [ "$_fz" -eq 1 ]; then MODE=fuzz; fi
# test and run write split C (one unit per module, compiled once per text and cached, see hua_units); HUA_SPLIT=0 writes one file
SPLIT=""; { [ "$CMD" = "run" ] || [ "$CMD" = "test" ]; } && [ "$MODE" != fuzz ] && [ "${HUA_SPLIT:-1}" != 0 ] && SPLIT="--split"
if [ "$CMD" = "run" ] || [ "$CMD" = "test" ]; then   # the "compiled ..." line is build chatter: gone unless -v, then on stderr
  if [ "$VERBOSE" != 0 ] && [ -n "$VERBOSE" ]; then "$HUA" "$MODE" "$ENTRY" "$WORK/$STEM.gen.c" $SPLIT >&2 || exit $?
  else "$HUA" "$MODE" "$ENTRY" "$WORK/$STEM.gen.c" $SPLIT >/dev/null || exit $?; fi
else
  _wall=0; [ $_strict -eq 1 ] && _wall=1   # group 26: --strict prints every warning (plain check keeps the cap of 5)
  if [ "$CMD" = "check" ]; then HUA_WARN_ALL=$_wall HUA_WARN_COUNT=1 "$HUA" "$MODE" "$ENTRY" "$WORK/$STEM.gen.c" >/dev/null || exit $?   # check prints only its OK line (the compiler writes the warning count to <gen.c>.warnings)
  else "$HUA" "$MODE" "$ENTRY" "$WORK/$STEM.gen.c" || exit $?; fi
fi
if [ "$CMD" = "check" ]; then   # group 24 (D4): "cleanly" only when no warning was printed; --strict makes a warning exit 1
  _nw=$(cat "$WORK/$STEM.gen.c.warnings" 2>/dev/null); case "$_nw" in ""|*[!0-9]*) _nw=0 ;; esac
  _ws="warnings"; [ "$_nw" -eq 1 ] && _ws="warning"
  if [ "$_nw" -eq 0 ]; then echo "OK: $ENTRY checked cleanly"
  elif [ $_strict -eq 1 ]; then echo "FAIL: $ENTRY checked, with $_nw $_ws (--strict: warnings fail)"; hua_timings ""; exit 1
  else echo "OK: $ENTRY checked, with $_nw $_ws"; fi
  hua_timings ""; exit 0
fi
fi

. "$HUA_TOOLS/cc.sh"; hua_cc_select || exit 1
[ "${HUA_TIMINGS:-}" = 1 ] && T_CC0=$(hua_ms)
EXTRA=""
if [ "$(uname)" = "Darwin" ]; then
  EXTRA="-Wl,-stack_size,0x10000000 -Wl,-dead_strip"
elif [ "$(uname)" = "Linux" ]; then
  EXTRA="-Wl,--gc-sections"
fi
# The runtime object is compiled once per key (hash of the runtime sources + compiler + flags) and shared;
# it is built in this run's work directory and moved into place, so concurrent runs never write the same file.
OPT="-O2"; { [ "$CMD" = "test" ] || [ "$CMD" = "patch" ]; } && OPT="-O0"
CFLAGS="-std=gnu11 $OPT -ffp-contract=off -ffunction-sections -fdata-sections -w"
KEY=$(cat "$RT/hua_rt.c" "$RT/hua_rt.h" "$RT/hua_plugin.h" "$RT/hua_font_data.h" "$RT/stb_truetype.h" "$RT/hua_case_table.h" "$RT/hua_observe.h" "$RT/hua_math.h" "$RT/hua_a11y.h" 2>/dev/null | cksum | tr ' ' '_')
KEY="$KEY-$(printf '%s %s' "$HUA_CC_ID" "$CFLAGS" | cksum | tr ' ' '_')"
RTO="$ROOT/build/rt/$KEY/hua_rt.o"
[ -f "$RTO" ] && touch "$ROOT/build/rt/$KEY"   # in use: not to be trimmed
if [ ! -f "$RTO" ]; then
  hua_cc $CFLAGS -I"$RT" -c "$RT/hua_rt.c" -o "$WORK/hua_rt.o" || exit $?
  mkdir -p "$ROOT/build/rt/$KEY" && mv -f "$WORK/hua_rt.o" "$RTO.$$" && mv -f "$RTO.$$" "$RTO" || exit 1
  for _cdir in "$ROOT/build/rt" "$ROOT/build/plug"; do
    if [ -d "$_cdir" ] && [ "$(ls -1 "$_cdir" 2>/dev/null | wc -l)" -gt 32 ]; then
      # only what nobody used for 10 minutes: another build may be about to link the rest
      ls -1t "$_cdir" 2>/dev/null | tail -n +17 | while IFS= read -r _old; do
        [ -n "$_old" ] && [ -n "$(find "$_cdir/$_old" -maxdepth 0 -mmin +10 2>/dev/null)" ] && rm -rf "$_cdir/$_old"
      done
    fi
  done
fi
# Native plugins: the compiler wrote <gen.c>.plan (see main.hua, _write_native). Each `cc` line is compiled once into build/plug/<key>-<compiler and flags>/
# (built in this run's work directory, then moved into place, like the runtime object); `lib` lines add system libraries. No plan: nothing changes.
hua_plan() {   # a function, so its `set --` never touches the program's own arguments
  P="$WORK/$STEM.gen.c.plan"; [ -f "$P" ] || return 0
  TAB=$(printf '\t'); : > "$WORK/plan.objs"; : > "$WORK/plan.libs"
  while IFS=$TAB read -r kind a b c d e; do
    case "$kind" in
      abi) [ "$a" = 1 ] || { echo "hua: this plugin plan is for C interface version $a; hua.sh reads version 1" >&2; return 1; } ;;
      cc)
        VTAG=""; if [ "$HUA_CC_KIND" = bundled ] && printf '%s' "$d" | grep -Eq '(^|;|/)vendor($|;|/)'; then VTAG="-noubsan"; fi
        PK="$a-$(printf '%s %s%s' "$HUA_CC_ID" "$CFLAGS" "$VTAG" | cksum | tr ' ' '_')"; OBJ="$ROOT/build/plug/$PK/$(basename "$b" .c).o"
        if [ ! -f "$OBJ" ]; then
          set -- $CFLAGS -I"$RT" -include "$c"
          if [ "$HUA_CC_KIND" = bundled ] && printf '%s' "$d" | grep -Eq '(^|;|/)vendor($|;|/)'; then set -- "$@" -fno-sanitize=undefined; fi
          OLDIFS=$IFS; IFS=';'; for i in $d; do [ "$i" = "-" ] || set -- "$@" -I"$i"; done; for i in $e; do [ "$i" = "-" ] || set -- "$@" -D"$i"; done; IFS=$OLDIFS
          hua_cc "$@" -c "$b" -o "$WORK/plug.o" || return 1
          mkdir -p "$ROOT/build/plug/$PK" && mv -f "$WORK/plug.o" "$OBJ.$$" && mv -f "$OBJ.$$" "$OBJ" || return 1
        fi
        touch "$ROOT/build/plug/$PK"   # in use: not to be trimmed
        printf '%s\n' "$OBJ" >> "$WORK/plan.objs" ;;
      lib)
        case "$a:$(uname)" in
          linux:Linux) printf '%s\n' "-l$b" >> "$WORK/plan.libs" ;;
          macos:Darwin) case "$b" in [A-Z]*) printf '%s\n%s\n' "-framework" "$b" >> "$WORK/plan.libs" ;; *) printf '%s\n' "-l$b" >> "$WORK/plan.libs" ;; esac ;;
        esac ;;
    esac
  done < "$P"
}
# Split C: the compiler wrote <gen.c> (main) and the units listed in <gen.c>.units. Each unit is compiled once per text into
# build/unit/<runtime key>/<sha256 of the unit>.o (HUA_UNIT_CACHE names another folder; built in this run's work directory, then moved into place), up to HUA_JOBS
# at once (default: the number of processors, at most 2 when less than 2 GB of memory is free); only changed units compile.
hua_hash() {   # prints the hash of file $1
  if command -v sha256sum >/dev/null 2>&1; then _h=$(sha256sum < "$1") || return 1
  elif command -v shasum >/dev/null 2>&1; then _h=$(shasum -a 256 < "$1") || return 1
  else _h=$(cksum < "$1" | tr ' ' '_') || return 1; fi
  printf '%s\n' "${_h%% *}"
}
hua_units() {
  UDIR="${HUA_UNIT_CACHE:-$ROOT/build/unit}/$KEY"; mkdir -p "$UDIR" || return 1
  : > "$WORK/units.objs"; : > "$WORK/units.todo"; _n=0
  { printf '%s\n' "$WORK/$STEM.gen.c"; cat "$WORK/$STEM.gen.c.units"; } > "$WORK/units.all"
  while IFS= read -r f; do
    [ -n "$f" ] || continue
    h=$(hua_hash "$f") || return 1; o="$UDIR/$h.o"
    printf '%s\n' "$o" >> "$WORK/units.objs"
    if [ ! -f "$o" ]; then printf '%s\t%s\n' "$f" "$o" >> "$WORK/units.todo"; _n=$((_n + 1)); fi
  done < "$WORK/units.all"
  [ "$_n" -gt 0 ] || return 0
  _j=${HUA_JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 2)}
  case "$_j" in ''|*[!0-9]*|0) _j=2 ;; esac
  if [ -z "$HUA_JOBS" ] && [ -r /proc/meminfo ]; then
    _ma=$(awk '/^MemAvailable:/ { print int($2 / 1024) }' /proc/meminfo)
    [ -n "$_ma" ] && [ "$_ma" -lt 2048 ] && [ "$_j" -gt 2 ] && _j=2
  fi
  [ "$_j" -gt "$_n" ] && _j=$_n
  awk -v j="$_j" -v d="$WORK" '{ print > (d "/units.todo." (NR % j)) }' "$WORK/units.todo"
  rm -f "$WORK/units.failed"; _w=0
  while [ "$_w" -lt "$_j" ]; do
    (
      TAB=$(printf '\t')
      while IFS=$TAB read -r f o; do
        hua_cc $CFLAGS -I"$RT" -c "$f" -o "$f.o" && mv -f "$f.o" "$o.$$.$_w" && mv -f "$o.$$.$_w" "$o" || { : > "$WORK/units.failed"; exit 1; }
      done < "$WORK/units.todo.$_w"
    ) &
    _w=$((_w + 1))
  done
  wait
  [ ! -f "$WORK/units.failed" ]
}
hua_link() {
  if [ -f "$WORK/$STEM.gen.c.units" ]; then
    hua_units || return 1
    set -- $CFLAGS
    while IFS= read -r o; do set -- "$@" "$o"; done < "$WORK/units.objs"
    set -- "$@" "$RTO"
  else
    set -- $CFLAGS -I"$RT" "$WORK/$STEM.gen.c" "$RTO"
  fi
  while IFS= read -r o; do [ -n "$o" ] && set -- "$@" "$o"; done < "$WORK/plan.objs"
  set -- "$@" -lm
  [ "$(uname)" = "Linux" ] && set -- "$@" -ldl   # ui loads libX11 with dlopen at run time (in libc since glibc 2.34, in libdl before)
  while IFS= read -r l; do [ -n "$l" ] && set -- "$@" "$l"; done < "$WORK/plan.libs"
  hua_cc "$@" $EXTRA -o "$WORK/$STEM.exe"
}
: > "$WORK/plan.objs"; : > "$WORK/plan.libs"
hua_plan || exit $?
hua_link || exit $?
[ "${HUA_TIMINGS:-}" = 1 ] && { T_CC=$(( $(hua_ms) - T_CC0 )); T_RUN0=$(hua_ms); }
if [ "$CMD" = "build" ]; then
  [ -n "$OUT" ] || { mkdir -p "$ROOT/build/cli"; OUT="$ROOT/build/cli/$STEM"; }
  cp "$WORK/$STEM.exe" "$OUT.tmp.$$" && mv -f "$OUT.tmp.$$" "$OUT" || { rm -f "$OUT.tmp.$$"; exit 1; }
  echo "Built: $OUT"; exit 0
fi
# Portable timeout runner (exit 124 on timeout; exact child exit code otherwise): GNU timeout -> Homebrew gtimeout -> pure POSIX watcher.
# 0 (or 0.0) means no limit; fractional values round up to whole seconds in the watcher tier; child stdin is </dev/null (tests do not read interactive input).
# compact patch output (see _pverb): prints the test run's output $1 with the `>>` line of each failing example under its FAIL line,
# as `  file:line: >> call` (a short `>> (args) == v` gets the rule's name in front); the patched file's line is read from the staged copy
hua_patch_calls() {
  _map="$WORK/patch.map"; : > "$_map"; _tb=$(printf '\t')
  if [ -f "$STAGE_MANIFEST" ]; then
    while IFS=$_tb read -r sp dp; do [ -n "$sp" ] && [ -n "$dp" ] && printf '%s\t%s\n' "$dp" "$sp" >> "$_map"; done < "$STAGE_MANIFEST"
  fi
  [ -f "$STAGE_HUA" ] && printf '%s\t%s\n' "$ENTRY" "$STAGE_HUA" >> "$_map"
  awk -v edir="$(dirname "${ENTRY:-.}")" '
    function bn(p) { sub(/.*\//, "", p); return p }
    function readable(p,   t, r) { r = (getline t < p); if (r >= 0) close(p); return r >= 0 }
    FNR == NR { split($0, kv, "\t"); m[kv[1]] = kv[2]; b = bn(kv[1]); mb[b] = (b in mb) ? "" : kv[2]; next }
    {
      print
      if ($0 !~ /^FAIL /) next
      s = substr($0, 6); i = index(s, ": "); if (i == 0) next
      f = substr(s, 1, i - 1); n = split(substr(s, i + 2), w, " ")
      # `FAIL file: rule line N: ..` (short form) or `FAIL file: line N: ..` (full form)
      at = (w[1] == "line") ? 1 : 2
      if (n < at + 1 || w[at] != "line") next
      ln = w[at + 1]; sub(/:$/, "", ln); if (ln !~ /^[0-9]+$/) next
      p = ""
      if (f in m) p = m[f]
      else if ((bn(f) in mb) && mb[bn(f)] != "") p = mb[bn(f)]
      else if (readable(f)) p = f
      else if (readable(edir "/" f)) p = edir "/" f
      if (p == "") next
      k = 0; ex = ""
      while ((getline t < p) > 0) { k++; if (k == ln + 0) { ex = t; break } }
      close(p)
      sub(/^\357\273\277/, "", ex); sub(/^[ \t]+/, "", ex); if (substr(ex, 1, 2) != ">>") next
      ex = substr(ex, 3); sub(/^[ \t]+/, "", ex); sub(/[ \t\r]+$/, "", ex)
      if (substr(ex, 1, 1) == "(") ex = w[1] ex
      print "  " f ":" ln ": >> " ex
    }' "$_map" "$1"
}
hua_run_timeout() {
  _t=$1; shift
  if command -v timeout >/dev/null 2>&1; then
    timeout "$_t" "$@"
    return $?
  fi
  if command -v gtimeout >/dev/null 2>&1; then
    gtimeout "$_t" "$@"
    return $?
  fi
  _whole=${_t%%.*}
  _frac=""
  case "$_t" in *.*) _frac=${_t#*.} ;; esac
  [ -n "$_whole" ] || _whole=0
  case "$_whole" in *[!0-9]*) _whole=30; _frac="" ;; esac
  case "$_frac" in *[!0-9]*) _frac="" ;; esac
  case "$_frac" in *[1-9]*) _whole=$((_whole + 1)) ;; esac
  if [ "$_whole" -le 0 ]; then
    "$@"
    return $?
  fi
  rm -f "$WORK/timed_out" "$WORK/done"
  "$@" </dev/null &
  _pid=$!
  (
    _rem=$_whole
    while [ "$_rem" -gt 0 ]; do
      [ -f "$WORK/done" ] && exit 0
      sleep 1 &
      _sp=$!
      trap 'kill "$_sp" 2>/dev/null || true; exit 0' TERM INT
      wait "$_sp" 2>/dev/null || true
      [ -f "$WORK/done" ] && exit 0
      _rem=$((_rem - 1))
    done
    if [ ! -f "$WORK/done" ] && kill -0 "$_pid" 2>/dev/null; then
      : > "$WORK/timed_out"
      kill -TERM "$_pid" 2>/dev/null || true
      sleep 1 &
      _sp=$!
      trap 'kill "$_sp" 2>/dev/null || true; exit 0' TERM INT
      wait "$_sp" 2>/dev/null || true
      [ ! -f "$WORK/done" ] && kill -KILL "$_pid" 2>/dev/null || true
    fi
  ) >/dev/null 2>&1 &
  _wpid=$!
  wait "$_pid" 2>/dev/null
  _rc=$?
  : > "$WORK/done"
  kill "$_wpid" 2>/dev/null || true
  wait "$_wpid" 2>/dev/null || true
  [ -f "$WORK/timed_out" ] && return 124
  return "$_rc"
}
# No ulimit here: the runtime raises its own stack soft limit to 256 MiB, which a lowered hard limit would block.
if [ "$CMD" = "patch" ] || [ "$CMD" = "test" ]; then
  # group 15c: the runtime writes the failed-example count here; a failing `test` then ends with one `hua diagnose` hint line (HUA_TEST_HINT=0: none)
  [ "$CMD" = "test" ] && [ "$MODE" = test ] && [ "${HUA_TEST_HINT:-1}" != 0 ] && { HUA_TEST_FAILS_FILE="$WORK/test.fails"; export HUA_TEST_FAILS_FILE; }
  if [ "$CMD" = "patch" ] && [ $_pverb -eq 0 ]; then
    "$WORK/$STEM.exe" "$@" </dev/null > "$WORK/patch.out"
    RC=$?
    if [ $RC -eq 0 ]; then cat "$WORK/patch.out"; else echo "PATCH REJECTED"; hua_patch_calls "$WORK/patch.out"; fi
  else
    "$WORK/$STEM.exe" "$@" </dev/null
    RC=$?
  fi
  [ "$CMD" = "test" ] && [ "${HUA_TIMINGS:-}" = 1 ] && hua_timings "cc $T_CC run $(( $(hua_ms) - T_RUN0 ))"
  unset HUA_TEST_FAILS_FILE
  [ "$CMD" = "test" ] && [ -s "$WORK/test.fails" ] && echo "hint: run hua diagnose $ENTRY to group failures by rule"
else
  "$WORK/$STEM.exe" "$@"
  RC=$?
fi
# the file a link leads to, so that a patch writes that file and the link stays
hua_target() { _p=$1; while [ -L "$_p" ]; do _to=$(readlink "$_p"); case "$_to" in /*) _p=$_to ;; *) _p=$(dirname "$_p")/$_to ;; esac; done; printf '%s\n' "$_p"; }
if [ "$CMD" = "patch" ] && [ "$RC" -eq 0 ] && [ -f "$STAGE_MANIFEST" ]; then
  TAB=$(printf '\t')
  BAK_DIR="$WORK/backup"; mkdir -p "$BAK_DIR"; BAK_LOG="$WORK/backup.log"; : > "$BAK_LOG"; bi=0
  while IFS=$TAB read -r sp dp; do
    [ -n "$sp" ] && [ -n "$dp" ] || continue
    bi=$((bi + 1))
    cp "$dp" "$BAK_DIR/f_$bi.bak" || { echo "patch batch backup failed for $dp; no files changed" >&2; exit 1; }
  done < "$STAGE_MANIFEST"
  bi=0; commit_err=0; COMMITTING=1
  while IFS=$TAB read -r sp dp; do
    [ -n "$sp" ] && [ -n "$dp" ] || continue
    bi=$((bi + 1))
    dp=$(hua_target "$dp")
    dpar=$(dirname "$dp")
    CUR_TMP=$(mktemp "$dpar/.hua_tmp.XXXXXX") || { commit_err=1; break; }
    if cp -p "$dp" "$CUR_TMP" && cat "$sp" > "$CUR_TMP" && mv -f "$CUR_TMP" "$dp"; then   # cp -p keeps the mode of the file being replaced
      CUR_TMP=""
      printf '%s\t%s\n' "$BAK_DIR/f_$bi.bak" "$dp" >> "$BAK_LOG"
    else
      rm -f "$CUR_TMP" 2>/dev/null || true
      CUR_TMP=""
      commit_err=1
      break
    fi
  done < "$STAGE_MANIFEST"
  if [ "$commit_err" -ne 0 ]; then
    hua_rollback
    COMMITTING=0
    echo "patch batch commit failed; rolled back all files" >&2
    exit 1
  fi
  COMMITTING=0
  echo "$STAGE_OUT" | sed 's/^STAGED:/OK: patched/'
elif [ "$CMD" = "patch" ] && [ "$RC" -eq 0 ] && [ -f "$STAGE_HUA" ]; then
  dst=$(hua_target "$ENTRY"); dpar=$(dirname "$dst")
  CUR_TMP=$(mktemp "$dpar/.hua_tmp.XXXXXX") || exit 1
  cp -p "$dst" "$CUR_TMP" && cat "$STAGE_HUA" > "$CUR_TMP" && mv -f "$CUR_TMP" "$dst" || { rm -f "$CUR_TMP" 2>/dev/null || true; CUR_TMP=""; exit 1; }
  CUR_TMP=""
  echo "$STAGE_OUT" | sed 's/^STAGED:/OK: patched/'
  # B2: the test files that use the patched module (listed by bin/hua in <stage>.users) run against the patched file; one line says how they did
  if [ -s "$STAGE_HUA.users" ]; then
    _un=0; _uf=""; _nf=0; _ud=$(dirname "$ENTRY")
    while IFS= read -r uf; do
      [ -n "$uf" ] || continue
      _un=$((_un + 1))
      ( unset HUA_TEST_VERBOSE HUA_FUZZ_SOFT; sh "$ROOT/hua.sh" test "$uf" </dev/null >/dev/null 2>&1 ) && continue
      _nf=$((_nf + 1)); _uf="$_uf${_uf:+, }${uf#"$_ud"/}"
    done < "$STAGE_HUA.users"
    if [ $_nf -gt 0 ]; then echo "users: $_nf of $_un test files FAIL ($_uf)"
    elif [ $_un -eq 1 ]; then echo "users: 1 test file passes"
    else echo "users: $_un test files pass"; fi
  fi
elif [ "$CMD" = "patch" ] && [ "$RC" -ne 0 ]; then
  if [ "${IS_BATCH:-0}" -eq 1 ]; then
    echo "patch tests/fuzz failed; no files changed" >&2
  else
    echo "patch tests/fuzz failed; $ENTRY untouched" >&2
  fi
fi
exit $RC
