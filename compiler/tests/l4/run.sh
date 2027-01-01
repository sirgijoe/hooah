#!/bin/sh
# Fixes for known bugs (Dec 2026): one part per bug. Run alone: sh compiler/tests/l4/run.sh. Windows twin: run.ps1.
# Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/l4"; T=$(mktemp -d "${TMPDIR:-/tmp}/l4.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL l4: $1"; fail=1; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; }
hasnt() { n=$((n+1)); if grep -Fq -- "$2" "$1"; then bad "$3: has [$2]: $(tr '\n' '|' <"$1" | head -c 500)"; fi; }
build() { sh "$HS" build "$D/$1.hua" -o "$T/$1" >"$T/build.out" 2>&1 || { bad "$1.hua does not build: $(head -c 500 "$T/build.out")"; return 1; }; }

# ---- files.zip takes regular files only
mkdir -p "$T/zf"
if build zip_folder; then
  P=""; if mkfifo "$T/zf/p" 2>/dev/null; then P=p; fi
  (cd "$T/zf" && timeout 30 "$T/zip_folder" $P) >"$T/o" 2>&1; rc=$?
  n=$((n+1)); [ $rc -eq 0 ] || bad "zip of a folder: exit $rc"
  has "$T/o" "failed d: it is a folder, not a file" "zip of a folder"
  has "$T/o" "left a zip: false" "zip of a folder"
  [ -z "$P" ] || has "$T/o" "failed p: it is not a regular file" "zip of a named pipe"
fi

# ---- files.zip says why it refuses a name
sh "$HS" test "$D/zip_names.hua" >"$T/o" 2>&1; rc=$?
n=$((n+1)); [ $rc -eq 0 ] || bad "zip_names.hua examples: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"

# ---- httpd: a partly received request must not make step stop waiting
timeout 120 env HUA_PLUGIN_ROOT="$ROOT/plugins" sh "$HS" run "$ROOT/plugins/httpd/tests/idle.hua" >"$T/o" 2>&1; rc=$?
if grep -q '^SKIP' "$T/o"; then echo "skip httpd idle (no sockets)"; else
  n=$((n+1)); [ $rc -eq 0 ] || bad "httpd idle.hua: exit $rc: $(tail -5 "$T/o" | tr '\n' '|' | head -c 500)"
  has "$T/o" "idle turns waited: true" "a partly received request"
  has "$T/o" "request completed: 1" "the rest of the request arrives"
fi

# ---- a grandchild outlives a normal finish; a timeout, kill, close or end of the program while the child runs ends the tree
mkdir -p "$T/td"
if build tree; then
  cd "$T/td" || exit 1
  # each case: mode, marker wanted (yes/no), the child's shell line with M for the marker. The cases run at once (they mostly sleep).
  one() { timeout 60 "$T/tree" "$1" /bin/sh -c "$4" >"$T/td/$2.out" 2>&1; echo $? >"$T/td/$2.rc"; }
  G="'$T/tree' grand"; S="'$T/tree' sleep"
  one run          quiet    yes "$G quiet.m >/dev/null 2>&1 &" &
  one run          holds    yes "$G holds.m &" &
  one wait         wait     yes "$G wait.m >/dev/null 2>&1 &" &
  one wait_noclose noclose  yes "$G noclose.m >/dev/null 2>&1 &" &
  one close        closed   yes "$G closed.m >/dev/null 2>&1 &" &
  one nowait       nowait   yes "$G nowait.m >/dev/null 2>&1 &" &
  one run_timeout  timeout  no  "$G timeout.m >/dev/null 2>&1 & $S" &
  one kill         kill     no  "$G kill.m >/dev/null 2>&1 & $S" &
  one close        closerun no  "$G closerun.m >/dev/null 2>&1 & $S" &
  one nowait       exitrun  no  "$G exitrun.m >/dev/null 2>&1 & $S" &
  # the child is a Hooah program that started the grandchild itself, with run_args or start (each makes a group of its own)
  nest() { timeout 60 "$T/tree" "$1" "$T/tree" "$3" "$2.m" >"$T/td/$2.out" 2>&1; echo $? >"$T/td/$2.rc"; }
  nest kill        nkill    nest &
  nest run_timeout ntimeout nest &
  nest close       nclose   nest &
  nest nowait      nexit    nest &
  nest kill        nskill   nest_start &
  wait; sleep 10
  for c in quiet holds wait noclose closed nowait; do n=$((n+1)); [ -f $c.m ] || bad "tree $c: the grandchild should have lived: $(cat $c.out)"; done
  for c in timeout kill closerun exitrun nkill ntimeout nclose nexit nskill; do n=$((n+1)); [ ! -f $c.m ] || bad "tree $c: the grandchild should have been ended: $(cat $c.out)"; done
  for c in quiet holds wait noclose closed nowait timeout kill closerun exitrun nkill ntimeout nclose nexit nskill; do n=$((n+1)); [ "$(cat $c.rc)" = 0 ] || bad "tree $c: exit $(cat $c.rc): $(cat $c.out)"; done
  has holds.out "run_args failed: false, quick: true" "run_args returns when its child ends, though a grandchild holds the pipe"
  has timeout.out "run_args failed: true" "run_args times out"
  has wait.out "state: done:0" "wait"
  has kill.out "state: killed" "kill"
  cd "$ROOT" || exit 1
fi

# ---- output redirected to a file is there while the program runs, and stays when it is killed
if build out_file; then
  for how in sleep busy; do
    "$T/out_file" $how >"$T/$how.out" 2>&1 & pid=$!
    sleep 2; kill -9 $pid; wait $pid 2>/dev/null
    has "$T/$how.out" "first line" "a killed program's file ($how)"
    has "$T/$how.out" "second line" "a killed program's file ($how)"
  done
fi

# ---- .fold over Ints costs a few times an `each` loop, not ten times
if build fold_speed; then
  "$T/fold_speed" >"$T/o" 2>&1
  has "$T/o" "same sum: true" "fold and each"
  has "$T/o" "fold under 7 times each: true" "fold speed"
fi

# ---- a failing example is shown with the rule below it only when it is about that rule
printf '>> 1 + 1 == 3\nrule helper() Int\n    5\nend\n\n>> dbl(2) == 5\nrule other() Int\n    6\nend\n\nrule dbl(x Int) Int\n    x * 2\nend\n\n>> inc(1) == 3\nrule inc(x Int) Int\n    x + 1\nend\n\n>> (1) == 9\nrule dec(x Int) Int\n    x - 1\nend\n' >"$T/lbl.hua"
sh "$HS" test "$T/lbl.hua" >"$T/o" 2>&1
has "$T/o" "line 1: got 2, expected 3" "an example that is about no rule"
hasnt "$T/o" "rule helper" "an example that does not mention the rule below it"
hasnt "$T/o" "rule other" "an example about another rule"
has "$T/o" "  rule inc: x + 1" "an example above the rule it calls"
has "$T/o" "  rule dec: x - 1" "a short example above its rule"

# ---- files.append keeps what the file holds and does not rewrite it
mkdir -p "$T/ap"
if build append; then
  (cd "$T/ap" && timeout 120 "$T/append") >"$T/o" 2>&1
  for w in "zero byte: true [65, 0, 66, 10, 120]" "bom: true [239, 187, 191, 65, 120]" 'new file: true ["one", "two"]' "no folder: false" "big file: 300 quick: true"; do has "$T/o" "$w" "append"; done
  rm -rf "$T/ap"
fi

# ---- hua test <folder> goes on after a file whose check writes a warning to stderr
mkdir -p "$T/tf"
printf 'use path\n\n>> one() == 1\nrule one() Int\n    1\nend\n' >"$T/tf/a.hua"
printf '>> two() == 3\nrule two() Int\n    2\nend\n' >"$T/tf/b.hua"
sh "$HS" test "$T/tf" >"$T/o" 2>&1
has "$T/o" "2 files, 1 FAIL (b.hua)" "test <folder> with a warning in its first file"

# ---- a character Inter lacks comes from a font of the system, and only the font files that are needed are read
if build sys_font_fallback; then
  F="$T/home/.local/share/fonts"; [ "$(uname)" = Darwin ] && F="$T/home/Library/Fonts"
  mkdir -p "$F"; "$T/sys_font_fallback" make "$F"
  env -u XDG_DATA_HOME HOME="$T/home" timeout 60 "$T/sys_font_fallback" draw </dev/null >"$T/o" 2>&1
  has "$T/o" "square true, missing true 0" "a font of the system"
  [ "$(uname)" = Linux ] && has "$T/o" "own memory below 40 MB: true" "a font of the system"
  rm -rf "$T/home"
fi

[ $fail -eq 0 ] && echo "l4: ok ($n checks)"
exit $fail
