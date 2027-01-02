#!/bin/sh
# Runs every fixture listed in compiler/tests/MANIFEST.txt with hua.sh and checks the expected outcome.
#   usage: tools/run_manifest.sh [-j N] [manifest]      (default manifest: compiler/tests/MANIFEST.txt)
# Manifest lines: "<class><TAB><path relative to the repo root>[<TAB><text>]"; blank lines and # lines are ignored.
#   A line written "<class> <path>" with spaces and no tab is still accepted (paths contain no spaces).
#   <text> must appear in the diagnostic on stderr (reject, rejectbuild) or in the output (pass); it may contain spaces and quotes, but no tab; trailing blanks are stripped.
#   Each fixture runs with HUA_PLUGIN_ROOT set to <its folder>/shipped, so shipped plugins are per-fixture.
#   pass    must pass `hua.sh test` (its >> examples hold, and it builds and runs)
#   reject  must be rejected by `hua.sh check`: non-zero exit, no crash, and a diagnostic on stderr
#   probe   must pass `hua.sh check` (and, when column 3 is set, its output must contain that text); a program to compile that has no >> examples to test
#   support a file only another fixture loads (a plugin module, a helper); listed so nothing is unclassified, not run by itself
# Also fails when a .hua file under compiler/tests (miscompile-tests included) is missing from the manifest,
# is listed twice, or the manifest names a file that does not exist.
ROOT=$(cd "$(dirname "$0")/.." && pwd)
HUASH="$ROOT/hua.sh"
SELF="$ROOT/tools/run_manifest.sh"
cd "$ROOT" || exit 2

TAB=$(printf '\t')
if [ "$1" = "--one" ]; then            # worker: --one "<class><TAB><path>[<TAB><text>]"
  IFS=$TAB read -r cls f want <<EOF_ONE
$2
EOF_ONE
  tmp=$(mktemp "${TMPDIR:-/tmp}/manifest.XXXXXX"); trap 'rm -f "$tmp" "$tmp.err"' EXIT
  fdir=$(dirname "$f")   # each fixture sees only its own shipped/ folder (the nearest one above a fixture that lives inside it)
  case "$f" in compiler/tests/native_plugin/*.hua|compiler/tests/sqlite_plugin/*.hua|compiler/tests/secrets_plugin/*.hua|compiler/tests/crypto_plugin/*.hua|compiler/tests/os_plugins/*.hua|compiler/tests/win_names/*.hua|compiler/tests/batch2/*.hua|compiler/tests/rv_faults/native_*.hua|compiler/tests/m3_pinning_win/*.hua|compiler/tests/supervise/*.hua) HUA_PLUGIN_ROOT="$ROOT/plugins" ;; *) case "$fdir" in plugins/*|examples/*) HUA_PLUGIN_ROOT="$ROOT/plugins" ;; */shipped/*) HUA_PLUGIN_ROOT="$ROOT/${fdir%%/shipped/*}/shipped" ;; *) HUA_PLUGIN_ROOT="$ROOT/$fdir/shipped" ;; esac ;; esac
  export HUA_PLUGIN_ROOT
  case "$cls" in
    pass)
      if "$HUASH" test "$f" >"$tmp" 2>&1; then
        if [ -n "$want" ] && ! grep -Fq -- "$want" "$tmp"; then printf 'FAIL pass   %s (output lacks: %s)\n' "$f" "$want"; exit 1; fi
        echo "ok   pass   $f"; exit 0
      fi
      printf 'FAIL pass   %s (hua test failed)\n' "$f"; head -n 8 "$tmp" | sed 's/^/        | /'; exit 1 ;;
    reject)
      "$HUASH" check "$f" >"$tmp" 2>"$tmp.err"; rc=$?
      if [ $rc -eq 0 ]; then printf 'FAIL reject %s (was accepted)\n' "$f"; exit 1; fi
      if [ $rc -ge 126 ]; then printf 'FAIL reject %s (compiler crashed, exit %s)\n' "$f" "$rc"; exit 1; fi
      if [ ! -s "$tmp.err" ]; then printf 'FAIL reject %s (rejected with no diagnostic)\n' "$f"; exit 1; fi
      if [ -n "$want" ] && ! grep -Fq -- "$want" "$tmp.err"; then printf 'FAIL reject %s (diagnostic lacks: %s)\n' "$f" "$want"; exit 1; fi
      echo "ok   reject $f"; exit 0 ;;
    rejectbuild)   # must be rejected by `hua.sh build` (rules that only build/run enforce, e.g. a missing main)
      "$HUASH" build "$f" -o "$tmp.bin" >"$tmp" 2>"$tmp.err"; rc=$?; rm -f "$tmp.bin"
      if [ $rc -eq 0 ]; then printf 'FAIL rejectbuild %s (was accepted)\n' "$f"; exit 1; fi
      if [ $rc -ge 126 ]; then printf 'FAIL rejectbuild %s (compiler crashed, exit %s)\n' "$f" "$rc"; exit 1; fi
      if [ ! -s "$tmp.err" ]; then printf 'FAIL rejectbuild %s (rejected with no diagnostic)\n' "$f"; exit 1; fi
      if [ -n "$want" ] && ! grep -Fq -- "$want" "$tmp.err"; then printf 'FAIL rejectbuild %s (diagnostic lacks: %s)\n' "$f" "$want"; exit 1; fi
      echo "ok   rejectbuild $f"; exit 0 ;;
    astra)
      if [ ! -f hua ]; then echo "ok   astra  (skipped: the Python front end at the repo root is not in this checkout) $f"; exit 0; fi
      if python3 "$f" >"$tmp" 2>&1; then echo "ok   astra  $f"; exit 0; fi
      echo "FAIL astra  $f"; tail -n 20 "$tmp" | sed 's/^/        | /'; exit 1 ;;
    support) echo "ok   support $f"; exit 0 ;;
    probe)
      if "$HUASH" check "$f" >"$tmp" 2>&1; then
        if [ -n "$want" ] && ! grep -Fq -- "$want" "$tmp"; then printf 'FAIL probe  %s (check output lacks: %s)\n' "$f" "$want"; exit 1; fi
        echo "ok   probe  $f"; exit 0
      fi
      printf 'FAIL probe  %s (check failed)\n' "$f"; head -n 8 "$tmp" | sed 's/^/        | /'; exit 1 ;;
    *) printf 'FAIL %s %s (unknown class)\n' "$cls" "$f"; exit 1 ;;
  esac
fi

JOBS=1
if [ "$1" = "-j" ]; then JOBS=$2; shift 2; fi
MANIFEST=${1:-$ROOT/compiler/tests/MANIFEST.txt}
[ -f "$MANIFEST" ] || { echo "run_manifest: no manifest at $MANIFEST" >&2; exit 2; }
[ -x "$ROOT/bin/hua" ] || { echo "run_manifest: missing $ROOT/bin/hua (run sh bootstrap.sh)" >&2; exit 1; }
if [ "$ROOT/compiler/bootstrap/hua.c" -nt "$ROOT/bin/hua" ]; then
  echo "WARNING: bin/hua is older than compiler/bootstrap/hua.c" >&2
fi
_hsum=$(sha256sum "$ROOT/bin/hua" 2>/dev/null | awk '{print $1}')
[ -n "$_hsum" ] || _hsum=$(shasum -a 256 "$ROOT/bin/hua" 2>/dev/null | awk '{print $1}')
echo "run_manifest: bin/hua sha256 $_hsum"
T=$(mktemp -d "${TMPDIR:-/tmp}/manifest.XXXXXX"); trap 'rm -rf "$T"' EXIT
# Normalise to "<class><TAB><path>[<TAB><text>]": only the whitespace after the class becomes a tab.
tr -d '\r' <"$MANIFEST" | grep -Ev '^[[:space:]]*(#|$)' | sed 's/[[:space:]]*$//' | sed 's/^[[:space:]]*//' | sed "s/^\([a-z]*\)[[:space:]][[:space:]]*/\1$TAB/" >"$T/list"

bad=0
while IFS=$TAB read -r cls f want; do
  case "$cls" in pass|reject|rejectbuild|probe|support|astra) ;; *) echo "FAIL bad class '$cls' for $f"; bad=1 ;; esac
  [ -f "$f" ] || { echo "FAIL listed but missing: $f"; bad=1; }
done <"$T/list"
MDIR=$(dirname "$MANIFEST"); case "$MDIR" in "$ROOT"/*) MDIR=${MDIR#"$ROOT"/} ;; esac   # fixtures live beside their manifest
find "$MDIR" -name '*.hua' | sed 's|^\./||' | sort >"$T/disk"
cut -f2 "$T/list" | sort >"$T/listed"
# the compiler's own files must be listed too (their `>>` examples run like any other fixture's)
if [ "$MDIR" = compiler/tests ]; then ls compiler/src/*.hua >>"$T/disk"; sort -o "$T/disk" "$T/disk"; fi
comm -23 "$T/disk" "$T/listed" | sed 's/^/FAIL not classified in the manifest: /' >"$T/problems"
uniq -d "$T/listed" | sed 's/^/FAIL listed twice: /' >>"$T/problems"
if [ -s "$T/problems" ]; then cat "$T/problems"; bad=1; fi
[ $bad -eq 0 ] || { echo "run_manifest: the manifest is inconsistent"; exit 1; }

if [ -n "$CI" ]; then   # on a CI runner: stream each result as it finishes, so a cancelled or hung job still shows how far it got
  tr '\n' '\0' <"$T/list" | xargs -0 -n 1 -P "$JOBS" sh "$SELF" --one | tee "$T/out"
else
  tr '\n' '\0' <"$T/list" | xargs -0 -n 1 -P "$JOBS" sh "$SELF" --one >"$T/out"
  sort -k3 "$T/out"
fi
fails=$(grep -c '^FAIL' "$T/out"); total=$(wc -l <"$T/list" | tr -d ' ')
got=$(grep -Ec '^(ok|FAIL)' "$T/out")
if [ "$got" -ne "$total" ]; then echo "FAIL $((total - got)) fixture(s) produced no result (a worker died)"; fails=$((fails + total - got)); fi
# on GitHub the failing lines are annotations too: its public API shows those without a sign-in (10 a step at most)
if [ -n "$GITHUB_ACTIONS" ]; then grep '^FAIL' "$T/out" | head -n 10 | sed 's/^/::error title=manifest::/'; fi
echo "run_manifest: $total fixtures, $fails failed"
[ "$total" -gt 0 ] && [ "$fails" -eq 0 ]
