#!/bin/sh
# Checks tools/check_changed.sh on a small stand-in repository (stand-in suites and fixtures, no compiler).
# Run: sh tools/test_check_changed.sh     Prints `PASS check_changed` or one FAIL line per broken check; exit 1 when any failed.
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT" || exit 1
T=$(mktemp -d "${TMPDIR:-/tmp}/check_changed.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
unset GITHUB_ACTIONS
fail=0
bad() { echo "FAIL check_changed: $1: $(tr '\n' '|' <"$T/o")"; fail=1; }
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) WIN=1 ;; *) WIN=0 ;; esac
R="$T/r"
mkdir -p "$R/tools" "$R/compiler/src" "$R/compiler/runtime" "$R/compiler/tests" "$R/plugins/foo"
cp tools/check_changed.sh tools/run_suites.sh tools/run_winsuites.ps1 tools/skips.txt "$R/tools/"
# the Windows list is inside run_winsuites.ps1, so the stand-in suites borrow names from it
for s in sha cell mcp_parity mcp_confine; do
  mkdir -p "$R/compiler/tests/$s"
  echo "echo PASS $s" >"$R/compiler/tests/$s/run.sh"
  echo "Write-Output 'PASS $s'" >"$R/compiler/tests/$s/run.ps1"
  echo "main - $s x" >>"$R/tools/suites.txt"
done
printf '# c\npass compiler/tests/sha/a.hua\nprobe compiler/tests/cell/b.hua\npass plugins/foo/t.hua\n' >"$R/compiler/tests/MANIFEST.txt"
# stand-in fixture runners: they say what they were given
echo 'shift 2; echo "manifest got: $(cut -d" " -f2 "$1" | tr "\n" " ")"; [ ! -f red ]' >"$R/tools/run_manifest.sh"
printf '%s\n' 'param([int]$j, [string]$Manifest)' 'Write-Output ("manifest got: " + ((Get-Content $Manifest | ForEach-Object { ($_ -split " ")[1] }) -join " ") + " ")' 'if (Test-Path red) { exit 1 }' >"$R/tools/run_manifest.ps1"
echo x >"$R/compiler/runtime/hua_rt.c"
echo build/ >"$R/.gitignore"
# a stand-in compiler: its "C" is the source in capitals; the pin of a plugin is a copy of its source; the budget is over when `over` exists
mkdir -p "$R/bin" "$R/compiler/bootstrap"
echo "rule main" >"$R/compiler/src/main.hua"; echo "RULE MAIN" >"$R/compiler/bootstrap/hua.c"
printf 'a\n' >"$R/plugins/foo/a.c"; printf 'a\n' >"$R/plugins/foo/pin"
if [ $WIN -eq 1 ]; then X=bin/hua.exe; else X=bin/hua; fi
printf '%s\n' '#!/bin/sh' '[ "$1" = build ] && tr a-z A-Z <"$2" >"$3"' >"$R/$X"; chmod +x "$R/$X"
echo 'case "$2" in *ship*) cp "$4/plugins/foo/a.c" "$4/plugins/foo/pin" ;; *budget*) [ "$4" = --no-timing ] || exit 9; echo "budget ran"; [ ! -f over ] ;; esac' >"$R/hua.sh"
printf '@sh hua.sh %%*\r\n@exit /b %%errorlevel%%\r\n' >"$R/hua.cmd"
g() { git -C "$R" -c user.name=t -c user.email=t@t -c core.autocrlf=false "$@" >/dev/null 2>&1; }
g init && g add -A && g commit -m base && g update-ref refs/remotes/origin/main HEAD || { echo "FAIL check_changed: no stand-in repository"; exit 1; }
run() { sh "$R/tools/check_changed.sh" "$@" >"$T/o" 2>&1; rc=$?; }
has() { grep -Fq -- "$1" "$T/o"; }
ran() { grep -Eq "^(PASS )?$1( |\$)" "$T/o"; }   # its own output (Windows) or its line from run_suites.sh, which shows output only of a failing suite

run; [ $rc -eq 0 ] && has 'CHANGED: PARTIAL, nothing ran' || bad "no change (exit $rc)"
# a committed change and a new file, found through git; the suites and fixtures run
echo y >"$R/compiler/tests/sha/a.hua"; g add -A; g commit -m one
echo z >"$R/plugins/foo/new.hua"
run; [ $rc -eq 0 ] && has 'suites (1): sha' && ran sha && has 'manifest got: compiler/tests/sha/a.hua plugins/foo/t.hua ' || bad "git change (exit $rc)"
has 'SUITES: PARTIAL, no failure' && has 'CHANGED: PARTIAL, no failure in what ran' || bad "no PARTIAL line"
grep -Eq '^(WIN)?SUITES: PASS|CHANGED: PASS' "$T/o" && bad "a partial run says PASS"
ran cell && bad "an unrelated suite ran"
# a failing fixture runner and a failing suite fail the run
: >"$R/red"; run compiler/tests/cell/b.hua; [ $rc -eq 1 ] && has 'CHANGED: FAIL (failed: manifest)' || bad "failing fixtures (exit $rc)"
rm "$R/red"
echo 'echo FAIL sha: boom' >"$R/compiler/tests/sha/run.sh"; echo "Write-Output 'FAIL sha: boom'" >"$R/compiler/tests/sha/run.ps1"
run compiler/tests/sha/a.hua; [ $rc -eq 1 ] && has 'CHANGED: FAIL (failed: suites)' || bad "failing suite (exit $rc)"
echo 'echo PASS sha' >"$R/compiler/tests/sha/run.sh"; echo "Write-Output 'PASS sha'" >"$R/compiler/tests/sha/run.ps1"
# a stale file fails any change: the seed, a plugin's pin, a size over its limit
run docs/x.md; [ $rc -eq 0 ] && has 'ok   seed' && has 'ok   plugin pins' && has 'budget ran' || bad "nothing stale (exit $rc)"
echo "rule other" >"$R/compiler/src/main.hua"; run docs/x.md; [ $rc -eq 1 ] && has 'CHANGED: FAIL (failed: seed)' || bad "a stale seed (exit $rc)"
echo "rule main" >"$R/compiler/src/main.hua"
echo b >"$R/plugins/foo/a.c"; run docs/x.md; [ $rc -eq 1 ] && has 'CHANGED: FAIL (failed: plugin-pins)' || bad "a stale pin (exit $rc)"
[ "$(cat "$R/plugins/foo/pin")" = a ] || bad "the check changed the plugin"
echo a >"$R/plugins/foo/a.c"
: >"$R/over"; run docs/x.md; [ $rc -eq 1 ] && has 'CHANGED: FAIL (failed: budget)' || bad "over a size limit (exit $rc)"
rm "$R/over"
# the map
run --list .github/workflows/ci.yml; has 'tool tests: tools/test_ci_cover.sh' || bad "a workflow does not run the coverage check"
run --list compiler/src/mcp.hua compiler/bootstrap/hua.c
[ $rc -eq 0 ] && has 'suites (2): mcp_confine mcp_parity' || bad "mcp.hua with its seed"
has 'listed only' || bad "--list ran something"
for f in compiler/runtime/hua_rt.c compiler/src/checker.hua compiler/src/brand_new.hua compiler/bootstrap/hua.c hua.ps1; do
  run --list "$f" compiler/tests/sha/a.hua
  has 'RUN EVERYTHING' && has "not mapped: $f" || bad "$f does not run everything"
done
run --list docs/x.md; has 'NOT covered by any test known here: docs/x.md' || bad "uncovered file not named"
run --list 'compiler\tests\cell\b.hua'; has 'suites (1): cell' || bad "backslash path"
run -j 0; [ $rc -eq 2 ] || bad "-j 0: exit $rc"
run --base nosuchref; [ $rc -eq 2 ] || bad "unknown base: exit $rc"
if [ $WIN -eq 1 ]; then
  (cd "$R" && powershell -NoProfile -ExecutionPolicy Bypass -File tools/run_winsuites.ps1 -Only nosuch) >"$T/o" 2>&1; rc=$?
  [ $rc -eq 2 ] || bad "run_winsuites -Only nosuch: exit $rc"
fi
[ $fail -eq 0 ] && echo "PASS check_changed"
exit $fail
