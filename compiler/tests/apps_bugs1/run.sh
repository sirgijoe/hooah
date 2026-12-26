#!/bin/sh
# Fixes for bugs the app builders found (Dec 2026, second batch): one part per bug. Run alone: sh compiler/tests/apps_bugs1/run.sh. Windows twin: run.ps1.
# http_error_text.hua, json_big_int.hua, sync_fake.hua and tail_boxed.hua are run by the manifest. Prints FAIL lines and a summary.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/apps_bugs1"; T=$(mktemp -d "${TMPDIR:-/tmp}/apps_bugs1.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL apps_bugs1: $1"; fail=1; }
has() { n=$((n+1)); grep -Fxq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 700)"; }
build() { sh "$HS" build "$D/$1.hua" -o "$T/$1" >"$T/build.out" 2>&1 || { bad "$1.hua does not build: $(head -c 500 "$T/build.out")"; return 1; }; }

# ---- a peer that reads nothing ends n.write after 30 s, one that reads slowly does not (both run beside the rest; looked at below)
STALL=no
if build net_stall; then
  STALL=yes
  timeout 100 "$T/net_stall" "$T/net_stall" stall >"$T/stall.out" 2>&1 & P1=$!
  timeout 200 "$T/net_stall" "$T/net_stall" slow >"$T/slow.out" 2>&1 & P2=$!
fi

# ---- a write does not go through a link that leads nowhere (it made a file at the place the link names); info says it is a link
if build link_write; then
  mkdir -p "$T/lw/in" "$T/lw/out"; cd "$T/lw" || exit 1
  ln -s ../out/new in/dangle; ln -s real.txt in/good; echo old > in/real.txt
  timeout 30 "$T/link_write" >"$T/o" 2>&1
  W='Fail(fs.Failed(path: "in/dangle", reason: "it is a link to a file that does not exist"))'
  has "$T/o" "write: $W" "write to a dangling link"
  has "$T/o" "write_bytes: $W" "write_bytes to a dangling link"
  has "$T/o" "append: $W" "append to a dangling link"
  has "$T/o" "made outside: false" "write to a dangling link"
  has "$T/o" "info: link=true folder=false size=0" "info of a dangling link"
  has "$T/o" "exists: false" "exists of a dangling link"
  has "$T/o" "good: Pass(Nothing) Pass(Nothing) through+more" "a link to a file"
  has "$T/o" "new: Pass(Nothing) Pass(Nothing) ab" "a new file"
  has "$T/o" "new append: Pass(Nothing) Pass(Nothing) 12" "append to a new file"
  has "$T/o" 'cannot: Fail(fs.Failed(path: "in/none/x", reason: "cannot write file")) Fail(fs.Failed(path: "in", reason: "cannot write file"))' "no folder, a folder"
  n=$((n+1)); [ -z "$(ls -A out)" ] || bad "a file was made outside: $(ls out)"
  cd "$ROOT" || exit 1
fi

# ---- a port that is listened on is taken, also under another address (macOS itself allows the second one, as BSD does)
if build port_taken; then
  timeout 30 "$T/port_taken" >"$T/o" 2>&1
  W="taken reopened"; [ "$(uname)" = Darwin ] && W="free reopened"
  has "$T/o" "$W" "net.listen on a taken port"
fi

# ---- write_some, connect_start/connect_poll and with_timeout: none of them waits longer than asked
if build nowait_server && build net_nowait; then
  timeout 60 "$T/net_nowait" "$T/nowait_server" >"$T/o" 2>&1
  has "$T/o" "stopped true, fast true, read all true, then 5" "write_some to a peer that does not read"
  has "$T/o" "quick true, ready 1, open true, read 2" "connect_start, wait, connect_poll"
  has "$T/o" "open false, fast true" "connect_start to an address that does not answer"
  has "$T/o" "refused: Fail" "connect_start to a refused port"
  has "$T/o" "timed out, in time true" "with_timeout on a reply that trickles in"
  has "$T/o" "stream failed:timed out, in time true" "with_timeout on a stream"
  has "$T/o" "fake true" "with_timeout on a fake client"
fi

# ---- a web server goes on serving while one client does not read its answer
n=$((n+1))
if sh "$HS" build "$ROOT/plugins/httpd/tests/slow_reader.hua" -o "$T/slow_reader" >"$T/build.out" 2>&1; then
  timeout 60 "$T/slow_reader" >"$T/o" 2>&1
  has "$T/o" "asked 1, quick true, other true, whole true" "httpd and a client that does not read"
else bad "slow_reader.hua does not build: $(head -c 500 "$T/build.out")"; fi

# ---- an argument or a variable that is not UTF-8 becomes text with replacement marks
if build bad_env; then
  # run without `timeout`: the one in newer Ubuntu refuses such an argument itself
  BADV=$(printf 'a\377b') "$T/bad_env" "$(printf 'c\376d')" >"$T/o" 2>&1
  has "$T/o" "[97, 65533, 98] [99, 65533, 100]" "bad bytes in a variable and an argument"
fi

# ---- a path that does not exist below a link out of a read_only folder is refused, not looked for
if build deep_link; then
  mkdir -p "$T/dl/in" "$T/dl/out"; cd "$T/dl" || exit 1
  ln -s ../out in/away
  timeout 30 "$T/deep_link" >"$T/o" 2>&1
  has "$T/o" 'deep: Fail(fs.Denied(path: "away/a/b"))' "below a link out of the folder"
  has "$T/o" 'plain: Fail(fs.NotFound(path: "no/such/file"))' "a path that is just not there"
  cd "$ROOT" || exit 1
fi

# ---- copy keeps the permissions, and so does writing a new file and replacing the old one with it
if build keep_mode; then
  mkdir "$T/km"; cd "$T/km" || exit 1
  for f in secret tool closed plain; do echo "$f" > $f; done; chmod 600 secret closed; chmod 755 tool; chmod 644 plain
  (umask 022; timeout 60 "$T/keep_mode") >"$T/o" 2>&1
  has "$T/o" "copy: -rw------- -rwxr-xr-x" "files.copy"
  has "$T/o" "replace: -rw------- -rwxr-xr-x" "files.replace"
  has "$T/o" "own mode: -rw------- -rw-r--r--" "files.replace with a private new file"
  has "$T/o" "job: -rw-------" "jobs.copy"
  cd "$ROOT" || exit 1
fi

# ---- a child's zero bytes and lines over 8 MB, and programs that ended do not count toward the 16
if build child_out; then
  timeout 60 "$T/child_out" "$T/child_out" nul >"$T/o" 2>&1
  has "$T/o" "poll: 11 true" "zero bytes from a child"
  has "$T/o" "read_line: 4 true" "zero bytes from a child"
  has "$T/o" "fake: true true" "zero bytes from a fake child"
  timeout 60 "$T/child_out" "$T/child_out" long >"$T/o" 2>&1
  has "$T/o" "poll: 4500006 characters, whole true, done:0" "a line of 9 MB"
  has "$T/o" "read_line: 4500004 characters, whole true, last end" "a line of 9 MB"
  has "$T/o" "many lines: 300000, quick true" "20 MB of lines (some were lost, and each line read moved all that was held)"
  timeout 60 "$T/child_out" "$T/child_out" slots >"$T/o" 2>&1
  has "$T/o" "ended: 0 refused, 40 still say done" "40 programs that ended"
  has "$T/o" "running: 0 failed:16 programs are already running" "the 17th running program"
  has "$T/o" "after one is closed: true" "the 17th running program"
  has "$T/o" "missing: 0 failed:could not start the program" "a program that is not there"
fi

# ---- a zero byte does not cut sys.read_line
if build stdin_line; then
  printf 'a\0b\nc\n\0' | timeout 30 "$T/stdin_line" >"$T/o" 2>&1
  has "$T/o" "1: 3 true" "zero byte on standard input"
  has "$T/o" "2: 1 true" "zero byte on standard input"
  has "$T/o" "3: 1 true" "zero byte on standard input"
fi

# ---- files.sync: the file, then the folder of its name, and nothing else is ever flushed
if build sync_real; then
  mkdir "$T/sy"; cd "$T/sy" || exit 1
  timeout 60 "$T/sync_real" check >"$T/o" 2>&1
  has "$T/o" "file: Pass(Nothing) one" "files.sync"
  has "$T/o" "replace: Pass(Nothing) Pass(Nothing)" "files.sync"
  has "$T/o" "empty, not ASCII: Pass(Nothing)" "files.sync"
  has "$T/o" 'missing: Fail(fs.NotFound(path: "none")) Fail(fs.NotFound(path: "none/a.txt"))' "files.sync"
  has "$T/o" 'slash: Fail(fs.NotFound(path: "d/in/a.txt/"))' "files.sync"
  has "$T/o" 'folder: Fail(fs.Failed(path: "d", reason: "sync takes a file, not a folder"))' "files.sync"
  has "$T/o" "absolute: true" "files.sync"
  if command -v strace >/dev/null 2>&1; then
    rm -rf "$T/sy2"; mkdir "$T/sy2"; cd "$T/sy2" || exit 1
    strace -f -y -e trace=fsync,fdatasync,sync,syncfs,sync_file_range -o "$T/tr" "$T/sync_real" check >/dev/null 2>&1
    grep -o 'sync[a-z_]*([0-9]*<[^>]*>' "$T/tr" | sed "s|.*<$T/||; s|>||" | tr '\n' ' ' >"$T/o"; echo >>"$T/o"
    has "$T/o" "sy2/d/in/a.txt sy2/d/in sy2/new sy2 sy2/d/in/a.txt sy2/d/in $(printf 'sy2/vid\\303\\251.txt') sy2 sy2/d/in/a.txt sy2/d/in " "what files.sync flushes"
  fi
  cd "$ROOT" || exit 1
fi

if [ $STALL = yes ]; then
  wait $P1; wait $P2
  has "$T/stall.out" "stall: TimedOut, after 30 s true" "n.write to a peer that reads nothing"
  has "$T/stall.out" "still open: 100" "n.write to a peer that reads nothing"
  has "$T/slow.out" "slow: Pass, one write over 30 s true" "n.write to a peer that reads slowly"
fi

[ $fail -eq 0 ] && echo "apps_bugs1: $n checks, 0 failed"
exit $fail
