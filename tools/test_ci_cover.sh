#!/bin/sh
# Checks tools/ci_cover.sh: the real files pass, and each kind of drift between ci.yml and the local check fails it.
# Run: sh tools/test_ci_cover.sh     Prints `PASS ci_cover` or one FAIL line per broken check; exit 1 when any failed.
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/test_ci_cover.XXXXXX") || exit 1; trap 'rm -rf "$T"' EXIT
fail=0
fresh() { rm -rf "$T/r"; mkdir -p "$T/r/.github/workflows" "$T/r/tools"; for f in .github/workflows/ci.yml tools/ci_cover.txt tools/gate tools/prepush.ps1; do tr -d '\r' <$f >"$T/r/$f"; done; }
run() { CI_COVER_ROOT="$T/r" sh tools/ci_cover.sh >"$T/o" 2>&1; rc=$?; }
# $1 what, $2 file to change, $3 sed script, $4 text the output must have
drift() {
  fresh; sed "$3" "$T/r/$2" >"$T/n"
  cmp -s "$T/n" "$T/r/$2" && { echo "FAIL ci_cover: $1: the edit changed nothing"; fail=1; return; }
  cat "$T/n" >"$T/r/$2"; run
  [ $rc -eq 1 ] && grep -qF -- "$4" "$T/o" || { echo "FAIL ci_cover: $1: exit $rc: $(tr '\n' '|' <"$T/o")"; fail=1; }
}
Y=.github/workflows/ci.yml
fresh; run; [ $rc -eq 0 ] || { echo "FAIL ci_cover: the real files: $(tr '\n' '|' <"$T/o")"; fail=1; }
drift "another flag" $Y 's/run_suites.sh -j 4 main/run_suites.sh -j 8 main/' 'ci.yml runs: sh tools/run_suites.sh -j 8 main'
drift "a flag taken away" $Y 's/budget.hua -- --no-timing/budget.hua/' 'ci.yml runs: sh ./hua.sh run tools/budget.hua'
drift "a step variable" $Y 's/^      - name: Seed is current$/&\
        env:\
          HUA_TYPED: "0"/' 'ci.yml runs: HUA_TYPED=0 cmp -s'
drift "a job variable" $Y 's/^  sanitize:$/&\
    env:\
      SAN_J: 2/' 'ci.yml runs: SAN_J=2 sh ./tools/proof/sanitize.sh 12'
drift "a new command in a script already run" $Y 's/^          rm -f build.unidata_ci.bin$/&\
          sh tools\/gate --part nothing/' 'ci.yml runs: sh tools/gate --part nothing'
drift "another system" $Y 's/macos-latest\]/macos-latest, windows-11-arm]/' 'ci.yml runs: os: [ubuntu-latest, macos-latest, windows-11-arm]'
drift "the gate drops a flag" tools/gate 's/check --strict/check/' 'tools/gate no longer has `sh hua.sh check --strict'
drift "the pre-push check uses more jobs" tools/prepush.ps1 's/\[int\]\$LinuxJ = 4/[int]$LinuxJ = 8/' 'tools/prepush.ps1 no longer has'
[ $fail -eq 0 ] && echo "PASS ci_cover"
exit $fail
