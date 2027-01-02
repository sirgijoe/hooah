#!/bin/sh
# Runs the test suites listed in tools/suites.txt (a suite is compiler/tests/<name>/run.sh). Every suite of the chosen groups runs,
# also after one has failed, and each gets one line: ok, SKIPPED or FAILED. tools/gate and the CI workflow both call this, so they
# run one list.
# Usage: sh tools/run_suites.sh [-j N] [-v|-q] [--allow-skip] [--log FILE] [--list] [group ...]      no group: every group
#   -j N          run up to N suites at once (default 1), the longest started first; a suite marked `alone` runs after them, by itself
#   -v            print the output of every suite, not only of the ones that fail
#   -q            print no suite output, only the lines (the gate: the output is in its log)
#   --allow-skip  a suite marked `must` that prints a line starting with SKIP is reported as SKIPPED and does not fail the run
#   --log FILE    append every suite's full output and the last line to FILE
#   --list        print the names of the suites that would run here, and stop
# A suite fails when its run.sh exits non-zero or prints a line starting with FAIL (the rule of tools/run_winsuites.ps1). A suite
# marked `must` in suites.txt also fails when it prints a line starting with SKIP (the program it needs is missing, so nothing was
# tested). A suite marked `linux` runs only on Linux. A SKIP line of any other suite is shown on its line.
# HUA_STRICT_SKIPS=1 (the local pre-push check): a suite also fails when it says it left something out that GitHub's runners do test, and
# a program they have and this system lacks fails the run. tools/skips.txt lists both; --allow-skip then has no effect.
# HUA_SUITES_FILE names another list and HUA_SUITES_DIR another folder of suites (tools/test_run_suites.sh uses both), HUA_SKIPS_FILE another skips.txt.
# The output of a failing suite is printed in full under its line; every suite's output is also in build/suites/<name>.log.
# Exit 0: no suite failed. 1: at least one failed. 2: usage error, an unknown group, or a listed suite with no run.sh.
ROOT=$(cd "$(dirname "$0")/.." && pwd) || exit 2
cd "$ROOT" || exit 2
LIST=${HUA_SUITES_FILE:-tools/suites.txt}
DIR=${HUA_SUITES_DIR:-compiler/tests}
USAGE="usage: sh tools/run_suites.sh [-j N] [-v|-q] [--allow-skip] [--log FILE] [--list] [group ...]"
QUIET=0; VERBOSE=0; ALLOW=0; ONLYLIST=0; LOG=""; WANT=""; J=1
while [ $# -gt 0 ]; do
  case "$1" in
    -j) [ $# -ge 2 ] || { echo "$USAGE" >&2; exit 2; }; J=$2; shift ;;
    -v) VERBOSE=1 ;;
    -q) QUIET=1 ;;
    --allow-skip) ALLOW=1 ;;
    --list) ONLYLIST=1 ;;
    --log) [ $# -ge 2 ] || { echo "$USAGE" >&2; exit 2; }; LOG=$2; shift ;;
    -*) echo "run_suites: unknown flag \`$1\`" >&2; echo "$USAGE" >&2; exit 2 ;;
    *) WANT="$WANT $1" ;;
  esac
  shift
done
case "$J" in ''|*[!0-9]*|0) echo "$USAGE" >&2; exit 2 ;; esac
[ -f "$LIST" ] || { echo "run_suites: missing $LIST" >&2; exit 2; }
# every group asked for must exist in the list (a mistyped group would otherwise run nothing and pass)
for g in $WANT; do
  awk -v g="$g" '$1 == g { found = 1 } END { exit found ? 0 : 1 }' "$LIST" || { echo "run_suites: no group \`$g\` in $LIST" >&2; exit 2; }
done
OS=$(uname -s)
STRICT=${HUA_STRICT_SKIPS:-}; SKIPS=${HUA_SKIPS_FILE:-tools/skips.txt}
case "$OS" in Darwin) SYS=macos ;; Linux) SYS=linux ;; *) SYS=windows ;; esac
OUT=build/suites; mkdir -p "$OUT"
tr -d '\r' <"$LIST" >"$OUT/.list"   # a checkout with CRLF line ends reads the same
ran=0; nfail=0; nskip=0; failed=""; skipped=""
: >"$OUT/.todo"; : >"$OUT/.pool"
while read -r group flags name desc; do
  case "$group" in ''|'#'*) continue ;; esac
  if [ -n "$WANT" ]; then case " $WANT " in *" $group "*) ;; *) continue ;; esac; fi
  case ",$flags," in *,linux,*) [ "$OS" = Linux ] || continue ;; esac
  [ -f "$DIR/$name/run.sh" ] || { echo "run_suites: $LIST lists `$name` but $DIR/$name/run.sh does not exist" >&2; exit 2; }
  if [ $ONLYLIST -eq 1 ]; then echo "$name"; continue; fi
  echo "$flags $name $desc" >>"$OUT/.todo"
  rm -f "$OUT/$name.res"
  case ",$flags," in *,alone,*) ;; *) echo "$name" >>"$OUT/.pool" ;; esac
done <"$OUT/.list"
[ $ONLYLIST -eq 1 ] && exit 0
lacks=""
if [ -n "$STRICT" ]; then
  [ -f "$SKIPS" ] || { echo "run_suites: missing $SKIPS" >&2; exit 2; }
  ALLOW=0; tr -d '\r' <"$SKIPS" >"$OUT/.skips"
  for p in $(awk -v s="$SYS" '$1 == "need" && ($2 == s || $2 == "all") { print $3 }' "$OUT/.skips"); do command -v "$p" >/dev/null 2>&1 || lacks="$lacks $p"; done
fi
# the lines of log $2 in which suite $1 says it left something out: the first that tools/skips.txt does not allow, or with $3 = gap
# those it calls a gap
left_out() {
  awk -v sys="$SYS" -v s="$1" -v gaps="$3" '
    NR == FNR { if (($1 == "allow" || $1 == "gap") && ($2 == sys || $2 == "all") && ($3 == s || $3 == "*")) { k = $1; sub(/^[a-z]+ +[^ ]+ +[^ ]+ +/, ""); ok[++n] = $0; gap[n] = k == "gap" } next }
    !(/^(SKIP|skip )/ || (/^note/ && /skipped|not installed|not available|NotAvailable|NOT tested|not run|left out|cannot be made|checked only/)) { next }
    { for (i = 1; i <= n; i++) if (index($0, ok[i])) { if (gaps && gap[i]) print "SKIP " s ": tested on GitHub only: " $0; next }
      if (!gaps) { print; exit } }' "$OUT/.skips" "$2"
}
# one suite: its output in <name>.log, its exit code and seconds in <name>.res
cat >"$OUT/.one" <<'END'
t0=$(date +%s)
sh "$1/$3/run.sh" >"$2/$3.log" 2>&1 </dev/null; rc=$?
echo "$rc $(( $(date +%s) - t0 ))" >"$2/$3.res"
END
# The longest start first, so none of them is the last to begin (times on GitHub's Linux and Mac runners, Jan 2027). Lines stay in list order.
printf '%s\n' sqlite_plugin tls_plugin dev_tools os_plugins audio_plugin image_plugin stream_plugin rv_faults plugin_threads recursion_cost >"$OUT/.long"
{ grep -xF -f "$OUT/.pool" "$OUT/.long"; grep -vxF -f "$OUT/.long" "$OUT/.pool"; } >"$OUT/.order"
[ "$J" -gt 1 ] && [ -s "$OUT/.order" ] && xargs -P "$J" -n 1 sh "$OUT/.one" "$DIR" "$OUT" <"$OUT/.order"
while read -r flags name desc; do
  [ -f "$OUT/$name.res" ] || sh "$OUT/.one" "$DIR" "$OUT" "$name" </dev/null
  log="$OUT/$name.log"
  read -r rc secs <"$OUT/$name.res" || { rc=125; secs=0; }   # no result is a failure
  ran=$((ran + 1))
  nsk=$(grep -c '^SKIP' "$log"); nfl=$(grep -c '^FAIL' "$log")
  if [ $rc -ne 0 ]; then state="FAILED (exit $rc)"
  elif [ "$nfl" -gt 0 ]; then state="FAILED (exit 0, but $nfl FAIL line(s))"
  elif [ "$nsk" -gt 0 ]; then
    case ",$flags," in
      *,must,*) if [ $ALLOW -eq 1 ]; then state="SKIPPED"; else state="FAILED (it skipped: $(grep -m 1 '^SKIP' "$log"))"; fi ;;
      *) state="ok, but $nsk SKIP line(s): $(grep -m 1 '^SKIP' "$log")" ;;
    esac
  else state="ok"
  fi
  if [ -n "$STRICT" ]; then
    lo=$(left_out "$name" "$log" ""); gp=$(left_out "$name" "$log" gap)
    case "$state" in FAILED*) ;; *) [ -n "$lo" ] && state="FAILED (left out here, and GitHub's runners test it: $lo)" ;; esac
  fi
  printf '%-18s %-5s %s\n' "$name" "${secs}s" "$state${desc:+   [$desc]}"
  [ -n "$STRICT" ] && [ -n "$gp" ] && { echo "$gp"; [ -n "$LOG" ] && echo "$gp" >>"$LOG"; }
  [ -n "$LOG" ] && { echo "== $name: ${state%%: SKIP*}"; cat "$log"; } >>"$LOG"
  case "$state" in
    FAILED*) nfail=$((nfail + 1)); failed="$failed $name"; [ $QUIET -eq 0 ] && sed 's/^/    /' "$log"
      [ -n "$GITHUB_ACTIONS" ] && echo "::error title=$name::$({ grep -m 5 '^FAIL' "$log" || tail -n 5 "$log"; } | tr '\n' ' ')" ;;
    SKIPPED) nskip=$((nskip + 1)); skipped="$skipped $name"; [ $VERBOSE -eq 1 ] && sed 's/^/    /' "$log" ;;
    *) [ $VERBOSE -eq 1 ] && sed 's/^/    /' "$log" ;;
  esac
done <"$OUT/.todo"
if [ -n "$lacks" ]; then nfail=$((nfail + 1)); failed="$failed programs-missing"; echo "FAILED: GitHub's runners have these programs and this system does not:$lacks"; fi
if [ $nfail -gt 0 ]; then sum="SUITES: FAIL ($ran run, $nfail failed:$failed${skipped:+; skipped:$skipped})"; else sum="SUITES: PASS ($ran run, 0 failed${skipped:+; $nskip skipped:$skipped})"; fi
echo "$sum"; [ -n "$LOG" ] && echo "$sum" >>"$LOG"
[ $nfail -eq 0 ]
