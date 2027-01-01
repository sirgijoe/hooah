#!/bin/sh
# A quick, PARTIAL check of a change: runs only the suites and manifest fixtures that cover the files changed against origin/main
# (committed, uncommitted and new ones). It never replaces the whole check (tools/gate, CI), and never says PASS for it.
# Usage: sh tools/check_changed.sh [--list] [-j N] [--base REF] [file ...]
#   --list      say what would run and stop
#   -j N        passed on to the suite and fixture runners (default 1)
#   --base REF  compare with REF instead of origin/main
#   file ...    use these paths as the changed files instead of asking git
# On Windows (Git Bash) it runs the run.ps1 suites of tools/run_winsuites.ps1, elsewhere the run.sh suites of tools/suites.txt.
# Any change also gets the cheap checks that a stale file fails: the C seed is what the compiler sources give, the plugins' pins and
# plugins/CHECKED.json match their files, and nothing is over its size limit (tools/budget.hua --no-timing).
# A compiler or runtime file with no entry in the map below means everything runs. bin/hua is not rebuilt: rebuild first.
# Exit 0: nothing that ran failed. 1: something failed. 2: usage error, or git could not say what changed.
ROOT=$(cd "$(dirname "$0")/.." && pwd) || exit 2
cd "$ROOT" || exit 2
USAGE="usage: sh tools/check_changed.sh [--list] [-j N] [--base REF] [file ...]"
LIST=0; J=1; BASE=origin/main
while [ $# -gt 0 ]; do
  case "$1" in
    --list) LIST=1 ;;
    -j) [ $# -ge 2 ] || { echo "$USAGE" >&2; exit 2; }; J=$2; shift ;;
    --base) [ $# -ge 2 ] || { echo "$USAGE" >&2; exit 2; }; BASE=$2; shift ;;
    --) shift; break ;;
    -*) echo "$USAGE" >&2; exit 2 ;;
    *) break ;;
  esac
  shift
done
case "$J" in ''|*[!0-9]*|0) echo "$USAGE" >&2; exit 2 ;; esac
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) WIN=1 ;; *) WIN=0 ;; esac
W=build/changed; mkdir -p "$W" || exit 2
: >"$W/files"; : >"$W/suites"; : >"$W/fixtures"; : >"$W/self"; : >"$W/uncovered"; : >"$W/everything"

MB=""
if [ $# -gt 0 ]; then
  for f in "$@"; do printf '%s\n' "$f" | tr '\\' '/' >>"$W/files"; done
else
  MB=$(git merge-base "$BASE" HEAD) || { echo "check_changed: no common commit with $BASE" >&2; exit 2; }
  { git -c core.quotepath=off diff --name-only --no-renames "$MB" && git -c core.quotepath=off ls-files --others --exclude-standard; } >"$W/files" || exit 2
  grep -v "^build/" "$W/files" | sort -u >"$W/files.s"; mv "$W/files.s" "$W/files"
fi

tr -d '\r' <compiler/tests/MANIFEST.txt | grep -Ev '^[[:space:]]*(#|$)' >"$W/manifest.all"

suite() { [ -f "compiler/tests/$1/run.sh" ] || [ -f "compiler/tests/$1/run.ps1" ] || return 1; echo "$1" >>"$W/suites"; }
# fixtures whose path is $1, or is under $1 when it ends in /
fixtures() { awk -v p="$1" '$2 == p || (p ~ /\/$/ && index($2, p) == 1) { print; n++ } END { exit n ? 0 : 1 }' "$W/manifest.all" >>"$W/fixtures"; }
# suites whose script names the text $1 (a path; either slash)
naming() {
  pat=$(printf '%s' "$1" | sed 's/\./\\./g; s|/|[/\\\\]|g')
  found=1
  for s in $(grep -lE "$pat([^A-Za-z0-9_]|\$)" compiler/tests/*/run.sh compiler/tests/*/run.ps1 2>/dev/null | sed 's|/run\.[a-z0-9]*$||; s|.*/||' | sort -u); do
    suite "$s" && found=0
  done
  return $found
}
none() { echo "$1" >>"$W/uncovered"; }
all() { echo "$1" >>"$W/everything"; }

while IFS= read -r f; do
  case "$f" in
    '') ;;
    compiler/SPEC.md|docs/FM.md) for s in fm_loader discover10 fm16 dev_tools; do suite $s; done ;;
    compiler/tests/MANIFEST.txt)
      # the lines this change added
      if [ -n "$MB" ]; then git diff "$MB" -- "$f" | tr -d '\r' | sed -n 's/^+\([a-z]\)/\1/p' >>"$W/fixtures"; else none "$f"; fi ;;
    compiler/src/mcp.hua) suite mcp_parity; suite mcp_confine; fixtures "$f" ;;
    compiler/src/impact.hua) suite impact_project; suite agent_cmds; suite dev_tools; fixtures "$f" ;;
    compiler/runtime/fonts/*|compiler/runtime/hua_font_data.h|compiler/runtime/stb_truetype.h) suite ui_real; suite ui_keys ;;
    compiler/bootstrap/hua.c) grep -q '^compiler/src/' "$W/files" || all "$f" ;;   # made from compiler/src, which is mapped by itself
    compiler/src/*|compiler/runtime/*|compiler/rebuild.*|hua.sh|hua.ps1|hua.cmd|bootstrap.sh|bootstrap.cmd) all "$f" ;;
    compiler/tests/*/*)
      d=${f#compiler/tests/}; d=${d%%/*}; got=1
      suite "$d" && got=0
      [ "$d" = cold2_patch ] && suite cold2 && got=0
      fixtures "compiler/tests/$d/" && got=0
      naming "tests/$d" && got=0
      [ $got -eq 0 ] || none "$f" ;;
    compiler/tests/*) got=1; fixtures "$f" && got=0; naming "${f##*/}" && got=0; [ $got -eq 0 ] || none "$f" ;;
    plugins/*/*)
      p=${f#plugins/}; p=${p%%/*}; got=1
      suite "${p}_plugin" && got=0
      fixtures "plugins/$p/" && got=0
      fixtures "compiler/tests/${p}_plugin/" && got=0
      naming "plugins/$p" && got=0
      [ $got -eq 0 ] || none "$f" ;;
    .github/workflows/*) echo tools/test_ci_cover.sh >>"$W/self" ;;
    tools/ci_cover.*|tools/gate|tools/prepush.ps1) echo tools/test_ci_cover.sh >>"$W/self" ;;
    tools/skips.txt) echo tools/test_run_suites.sh >>"$W/self" ;;
    examples/*) fixtures "$f" || fixtures "${f%/*}/" || none "$f" ;;
    tools/suites.txt|tools/run_suites.sh) echo tools/test_run_suites.sh >>"$W/self" ;;
    tools/*)
      b=${f#tools/}; stem=${b%.*}; got=1
      case "$b" in test_*.sh) [ -f "$f" ] && echo "$f" >>"$W/self" && got=0 ;; esac
      [ -f "tools/test_$stem.sh" ] && echo "tools/test_$stem.sh" >>"$W/self" && got=0
      naming "tools/$b" && got=0
      [ $got -eq 0 ] || none "$f" ;;
    *) none "$f" ;;
  esac
done <"$W/files"

sort -u "$W/suites" -o "$W/suites"; sort -u "$W/self" -o "$W/self"
awk '!seen[$2]++' "$W/fixtures" >"$W/MANIFEST.txt"
EVERY=0; [ -s "$W/everything" ] && EVERY=1
# the suites of this system among those chosen, as a comma list (Windows) or as a cut-down suites.txt (elsewhere)
: >"$W/run"; : >"$W/elsewhere"
if [ $EVERY -eq 0 ]; then
  while read -r s; do
    if [ $WIN -eq 1 ]; then
      if [ -f "compiler/tests/$s/run.ps1" ] && grep -q "\"$s\"" tools/run_winsuites.ps1; then echo "$s" >>"$W/run"; else echo "$s" >>"$W/elsewhere"; fi
    else
      if awk -v s="$s" '!/^#/ && $3 == s { f = 1 } END { exit f ? 0 : 1 }' tools/suites.txt; then echo "$s" >>"$W/run"; else echo "$s" >>"$W/elsewhere"; fi
    fi
  done <"$W/suites"
fi
NS=$(wc -l <"$W/run" | tr -d ' '); NF=$(wc -l <"$W/MANIFEST.txt" | tr -d ' ')

echo "changed files: $(grep -c . "$W/files")"
sed 's/^/  /' "$W/files"
if [ $EVERY -eq 1 ]; then
  echo "RUN EVERYTHING (all suites and the whole manifest): not mapped: $(tr '\n' ' ' <"$W/everything")"
else
  echo "suites ($NS): $(tr '\n' ' ' <"$W/run")"
  echo "fixtures ($NF):"; awk '{ print "  " $1 " " $2 }' "$W/MANIFEST.txt"
fi
[ -s "$W/self" ] && echo "tool tests: $(tr '\n' ' ' <"$W/self")"
[ -s "$W/elsewhere" ] && echo "NOT run on this system (no such suite here): $(tr '\n' ' ' <"$W/elsewhere")"
[ -s "$W/uncovered" ] && echo "NOT covered by any test known here: $(tr '\n' ' ' <"$W/uncovered")"
[ -s "$W/files" ] && echo "stale files: seed, plugin pins, size budgets"
[ $LIST -eq 1 ] && { echo "CHANGED: PARTIAL (listed only, nothing ran)"; exit 0; }

if [ $WIN -eq 1 ]; then BIN=bin/hua.exe; else BIN=bin/hua; fi
if [ ! -f $BIN ]; then echo "WARNING: no $BIN: build it first, or every suite and fixture fails"
else
  while IFS= read -r f; do
    case "$f" in compiler/src/*|compiler/runtime/*|compiler/bootstrap/*) [ -f "$f" ] && [ "$f" -nt $BIN ] && { echo "WARNING: $BIN is older than $f: rebuild first, or the old compiler is what gets tested"; break; } ;; esac
  done <"$W/files"
fi

bad=""; ran=0
# run a runner; its own summary must not read as a pass of the whole check
step() {
  name=$1; shift; ran=1
  { "$@" 2>&1; echo $? >"$W/rc"; } | sed 's/^\(WIN\)\{0,1\}SUITES: PASS/\1SUITES: PARTIAL, no failure/'
  [ "$(cat "$W/rc")" -eq 0 ] || bad="$bad $name"
}
hua() { if [ $WIN -eq 1 ]; then ./hua.cmd "$@"; else sh hua.sh "$@"; fi; }
seed() {
  rm -f "$W/seed.c"
  "./$BIN" build compiler/src/main.hua "$W/seed.c" && cmp "$W/seed.c" compiler/bootstrap/hua.c && { echo "ok   seed"; return 0; }
  echo "FAIL seed: compiler/bootstrap/hua.c is not what $BIN makes of compiler/src (rebuild, then update the seed)"; return 1
}
# the pins are made anew in a copy
pins() {
  rm -rf "$W/ship"; mkdir -p "$W/ship" && cp -r bin plugins "$W/ship/" && hua run tools/ship_plugins.hua -- "$W/ship" && diff -rq plugins "$W/ship/plugins"; r=$?
  rm -rf "$W/ship"
  [ $r -eq 0 ] && echo "ok   plugin pins" || echo "FAIL plugin pins: stale (sh tools/ship_plugins.sh . makes them anew)"
  return $r
}
ps() { powershell -NoProfile -ExecutionPolicy Bypass -File "$@"; }
if [ -s "$W/files" ]; then
  step seed seed
  step plugin-pins pins
  step budget hua run tools/budget.hua -- --no-timing
fi
while read -r t; do step "$t" sh "$t"; done <"$W/self"
if [ $EVERY -eq 1 ]; then
  if [ $WIN -eq 1 ]; then
    step suites ps tools/run_winsuites.ps1 -j "$J"; step manifest ps tools/run_manifest.ps1 -j "$J"
  else
    step suites sh tools/run_suites.sh -j "$J"; step manifest sh tools/run_manifest.sh -j "$J"
  fi
else
  if [ "$NS" -gt 0 ]; then
    if [ $WIN -eq 1 ]; then step suites ps tools/run_winsuites.ps1 -j "$J" -Only "$(paste -sd, "$W/run")"
    else
      awk 'NR == FNR { want[$1] = 1; next } /^#/ || ($3 in want)' "$W/run" tools/suites.txt >"$W/suites.txt"
      step suites env HUA_SUITES_FILE="$W/suites.txt" sh tools/run_suites.sh -j "$J"
    fi
  fi
  if [ "$NF" -gt 0 ]; then
    if [ $WIN -eq 1 ]; then step manifest ps tools/run_manifest.ps1 -j "$J" -Manifest "$W/MANIFEST.txt"
    else step manifest sh tools/run_manifest.sh -j "$J" "$W/MANIFEST.txt"
    fi
  fi
fi
if [ -n "$bad" ]; then echo "CHANGED: FAIL (failed:$bad)"; exit 1; fi
if [ $ran -eq 0 ]; then echo "CHANGED: PARTIAL, nothing ran (no test here covers this change)"; exit 0; fi
echo "CHANGED: PARTIAL, no failure in what ran (this is not the whole check)"
