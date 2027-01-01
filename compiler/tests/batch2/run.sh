#!/bin/sh
# Batch 2, "files and numbers" (Dec 2026): what the fixtures here cannot check on their own (they also run from compiler/tests/MANIFEST.txt).
# Run alone: sh compiler/tests/batch2/run.sh. Prints FAIL lines and a summary. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
# T without links in it (on macOS /var is one): the names of `within(d).temp_file(..)` come with the links resolved, on every system
HS="$ROOT/hua.sh"; D=compiler/tests/batch2; T=$(mktemp -d "${TMPDIR:-/tmp}/batch2.XXXXXX"); T=$(cd "$T" && pwd -P); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL batch2: $1"; fail=1; }
ok() { n=$((n+1)); }
flat() { tr '\n' '|' <"$1" | head -c 500; }

# 1.7: two modules with a variant of the same name: the checked run mode tells their types apart, and a rename of one leaves the other
ok; HUA_VERIFY=1 HUA_VERIFY_REPORT="$T/rep" sh "$HS" test $D/same_name.hua >"$T/o" 2>&1 || bad "same_name.hua under HUA_VERIFY: $(flat "$T/o")"
if [ -f "$T/rep" ] && grep -q '^HOLE' "$T/rep"; then bad "same_name.hua reported: $(flat "$T/rep")"; fi
ok; cp -r $D/rename "$T/ren"
sh "$HS" impact "$T/ren/a_mod.hua" OutOfRange >"$T/o" 2>&1; grep -q '6 sites, 2 files' "$T/o" && ! grep -q 'b_mod' "$T/o" || bad "impact of a_mod's OutOfRange: $(flat "$T/o")"
sh "$HS" rename "$T/ren/a_mod.hua" OutOfRange Beyond >"$T/o" 2>&1 || bad "rename: $(flat "$T/o")"
cmp -s $D/rename/b_mod.hua "$T/ren/b_mod.hua" || bad "the rename changed b_mod.hua"
grep -q 'a_mod.Beyond(n)' "$T/ren/main.hua" && grep -q 'b_mod.OutOfRange(n)' "$T/ren/main.hua" || bad "the rename in main.hua: $(flat "$T/ren/main.hua")"
sh "$HS" test "$T/ren/main.hua" >"$T/o" 2>&1 || bad "the renamed project fails: $(flat "$T/o")"

# every fault, in the typed and in the untyped build
for ty in 1 0; do
  ok; HUA_TYPED=$ty sh "$HS" build $D/faults.hua -o "$T/faults$ty" >"$T/o" 2>&1 || bad "build faults.hua (typed $ty): $(flat "$T/o")"
  while IFS='	' read -r c want; do
    ok; (cd "$T" && "$T/faults$ty" "$c") </dev/null >"$T/o" 2>&1 && bad "fault $c (typed $ty): no fault"
    grep -qF "$want" "$T/o" || bad "fault $c (typed $ty): $(flat "$T/o")"
  done <$D/faults.expected
done

# 1.1: the story of write_handle.hua in a real folder gives what the fake gives; one leak warning; 5 GB with HUA_BIG=1
ok; sh "$HS" build $D/write_handle.hua -o "$T/wh" >"$T/o" 2>&1 || bad "build write_handle.hua: $(flat "$T/o")"
mkdir "$T/wh.d"; "$T/wh" "$T/wh.d" >"$T/o" 2>&1 || bad "write_handle: $(flat "$T/o")"
[ "$(grep -c ': same$' "$T/o")" = 7 ] && grep -q '^64 MB in pieces: true$' "$T/o" || bad "write_handle: $(tr '\n' '|' <"$T/o" | head -c 3000)"
ok; ln -s "$T/nowhere" "$T/wh.d/dangling"; ln -s "$T/wh.d/k.txt" "$T/wh.d/link"; "$T/wh" "$T/wh.d" links >"$T/o" 2>&1
[ "$(cat "$T/o")" = "it is a link to a file that does not exist|it is a link to a file that does not exist|denied|denied|LINK" ] || bad "write_handle links: $(flat "$T/o")"
[ -e "$T/nowhere" ] && bad "a file was made through a dangling link"
ok; sh "$HS" check $D/write_leak.hua >"$T/o" 2>&1; [ "$(grep -c 'is still open when' "$T/o")" = 1 ] && grep -q 'the file from `files.open_write`' "$T/o" || bad "write_leak.hua: $(flat "$T/o")"
# peak <program> <args..>: runs it into $T/o; its peak memory in KB is $kb
peak() {
  if [ "$(uname)" = Darwin ]; then /usr/bin/time -l "$@" >"$T/o" 2>&1; kb=$(awk '/maximum resident/ {print int($1/1024)}' "$T/o")
  else "$@" >"$T/o" 2>&1; kb=$(awk '/VmHWM/ {print $2}' "$T/o"); fi
}
# 1.8: the same for a Buffer; 64 MB in and out in 4 MB pieces takes the Buffer and little more
ok; sh "$HS" build $D/buffer_files.hua -o "$T/bf" >"$T/o" 2>&1 || bad "build buffer_files.hua: $(flat "$T/o")"
mkdir "$T/bf.d"; peak "$T/bf" "$T/bf.d"
grep -q '^story: same$' "$T/o" && grep -q '^64 MB through a Buffer: true$' "$T/o" || bad "buffer_files: $(tr '\n' '|' <"$T/o" | head -c 2000)"
[ "${kb:-999999}" -lt 81920 ] || bad "buffer_files: peak memory $kb KB, want under 80 MB"
# 1.4: the time of the last change, set and read back, and on a link the file it names
ok; sh "$HS" build $D/times.hua -o "$T/tm" >"$T/o" 2>&1 || bad "build times.hua: $(flat "$T/o")"
mkdir "$T/tm.d"; "$T/tm" "$T/tm.d" >"$T/o" 2>&1
[ "$(cat "$T/o")" = "story: same
1700000000000
far time: right" ] || bad "times: $(flat "$T/o")"
ok; mkdir "$T/tl.d"; echo x >"$T/tl.d/real"; ln -s real "$T/tl.d/b.txt"; touch -h -t 200001010000 "$T/tl.d/b.txt"
printf 'rule main(sys) fails fs.Error\n    f = sys.files\n    f.set_modified(sys.args[0] + "/b.txt", 1_300_000_000_000)?\n    sys.print(f"{f.info(sys.args[0] + "/real")?.modified}")\n    Pass(Nothing)\nend\n' >"$T/tl.hua"
sh "$HS" run "$T/tl.hua" "$T/tl.d" >"$T/o" 2>&1; grep -q '^1300000000000$' "$T/o" || bad "set_modified through a link: $(flat "$T/o")"
[ -n "$(find "$T/tl.d/b.txt" -prune ! -newer "$T/tl.d/real")" ] || bad "set_modified changed the link itself"
# 1.5: the free space, within 5% of what df says
ok; sh "$HS" build $D/space.hua -o "$T/sp" >"$T/o" 2>&1 || bad "build space.hua: $(flat "$T/o")"
"$T/sp" "$T" >"$T/o" 2>&1; set -- $(cat "$T/o"); df=$(df -Pk "$T" | awk 'NR==2 {print $4 * 1024}')
[ "$3 $4" = "true true" ] && awk -v a="${1:-0}" -v b="$df" 'BEGIN { d = a > b ? a - b : b - a; exit !(d <= b * 0.05) }' || bad "space: $(flat "$T/o"), df says $df free"
# 1.9: temporary files: the steps on a real disk; made for their owner only; a program that ends, exits or faults leaves none behind
ok; sh "$HS" build $D/temps.hua -o "$T/te" >"$T/o" 2>&1 || bad "build temps.hua: $(flat "$T/o")"
mkdir "$T/te.d" "$T/te.out" "$T/te.tmp"; "$T/te" "$T/te.d" steps >"$T/o" 2>&1
[ "$(cat "$T/o")" = "[true, true, true, true, true, true, true, true, true, true] true
4 true true NotFound a" ] && [ "$(ls -A "$T/te.d" | tr '\n' ' ')" = "kept.png mine.txt " ] || bad "temps steps: $(flat "$T/o") left $(ls -A "$T/te.d" | tr '\n' ' ')"
rights() { if [ "$(uname)" = Darwin ]; then stat -f %Lp "$1"; else stat -c %a "$1"; fi; }
echo keep >"$T/te.out/keep"; mkfifo "$T/te.in"
(umask 0; cd "$T" && TMPDIR="$T/te.tmp" "$T/te" "$T/te.d" hold <"$T/te.in" >"$T/o2" 2>&1) & pid=$!
exec 9>"$T/te.in"; i=0; while [ "$(wc -l <"$T/o2" 2>/dev/null || echo 0)" -lt 4 ] && [ $i -lt 300 ]; do sleep 0.1; i=$((i+1)); done
ok; while IFS= read -r p; do want=600; [ -d "$p" ] && want=700; [ "$(rights "$p")" = $want ] || bad "temps: $p has the rights $(rights "$p"), want $want"; done <"$T/o2"
g=$(sed -n 2p "$T/o2"); case $g in "$T/te.tmp/hua-test-"*) ln -s "$T/te.out" "$g/link" ;; *) bad "temps: not in TMPDIR: $(flat "$T/o2")" ;; esac
echo >&9; exec 9>&-; wait $pid || bad "temps hold: $(flat "$T/o2")"
[ -z "$(ls -A "$T/te.tmp")" ] || bad "temps hold left $(ls -A "$T/te.tmp")"
[ -f "$T/te.out/keep" ] || bad "temps: the removal went through a link"
for how in end exit fault; do
  ok; TMPDIR="$T/te.tmp" "$T/te" "$T/te.d" $how >"$T/o" 2>&1 </dev/null; rc=$?
  case $how$rc in end0|exit3|fault1) ;; *) bad "temps $how: exit $rc: $(flat "$T/o")" ;; esac
  [ "$(grep -c "$T/te" "$T/o")" -ge 4 ] || bad "temps $how printed $(flat "$T/o")"
  [ -z "$(ls -A "$T/te.tmp")" ] && [ "$(ls -A "$T/te.d" | tr '\n' ' ')" = "kept.png mine.txt " ] || bad "temps $how left $(ls -A "$T/te.tmp" "$T/te.d" | tr '\n' ' ')"
done
# a move to another file system (Linux: /dev/shm is one) copies the file and removes the old one; a folder is refused and says why
if [ -d /dev/shm ] && [ -w /dev/shm ] && [ "$(stat -c %d /dev/shm 2>/dev/null)" != "$(stat -c %d "$T" 2>/dev/null)" ]; then
  X=$(mktemp -d /dev/shm/batch2.XXXXXX); trap 'rm -rf "$T" "$X"' EXIT
  printf 'rule main(sys) fails fs.Error\n    sys.files.move(sys.args[0], sys.args[1])?\n    Pass(Nothing)\nend\n' >"$T/mv.hua"
  ok; sh "$HS" build "$T/mv.hua" -o "$T/mv" >"$T/o" 2>&1 || bad "build mv.hua: $(flat "$T/o")"
  ok; head -c 200000 /dev/urandom >"$T/m1"; cp "$T/m1" "$T/m1.was"; chmod 750 "$T/m1"; touch -t 200001010000 "$T/m1"; touch -r "$T/m1" "$T/stamp"
  "$T/mv" "$T/m1" "$X/m1" >"$T/o" 2>&1 || bad "move a file to another file system: $(flat "$T/o")"
  cmp -s "$T/m1.was" "$X/m1" && [ ! -e "$T/m1" ] || bad "move across: the content or the old file"
  [ "$(stat -c %a "$X/m1" 2>/dev/null)" = 750 ] && [ -z "$(find "$X/m1" -newer "$T/stamp")" ] || bad "move across: mode or time lost"
  ok; echo new >"$T/m2"; echo old >"$X/m2"; "$T/mv" "$T/m2" "$X/m2" >"$T/o" 2>&1 && bad "move across replaced a file"
  grep -q 'already exists' "$T/o" && [ "$(cat "$X/m2")" = old ] && [ -f "$T/m2" ] || bad "move across onto a file: $(flat "$T/o")"
  ok; mkdir "$T/md"; echo a >"$T/md/a"; "$T/mv" "$T/md" "$X/md" >"$T/o" 2>&1 && bad "a folder was moved to another file system"
  grep -q 'another file system' "$T/o" && [ -f "$T/md/a" ] && [ ! -e "$X/md" ] || bad "move a folder across: $(flat "$T/o")"
  ok; ln -s m1.was "$T/ml"; "$T/mv" "$T/ml" "$X/ml" >"$T/o" 2>&1 && bad "a link was moved to another file system"
  grep -q 'another file system' "$T/o" && [ -L "$T/ml" ] && [ ! -e "$X/ml" ] || bad "move a link across: $(flat "$T/o")"
fi
if [ "${HUA_BIG:-0}" = 1 ]; then
  ok; sh "$HS" build $D/big_file.hua -o "$T/big" >"$T/o" 2>&1 || bad "build big_file.hua: $(flat "$T/o")"
  peak "$T/big" "$T/big.bin"
  rm -f "$T/big.bin"; grep -q '^5368709120 HEADER67 far34 5368709120$' "$T/o" || bad "big_file: $(flat "$T/o")"
  echo "batch2: 5 GB file, peak memory $kb KB"; [ "${kb:-999999}" -lt 65536 ] || bad "big_file: peak memory $kb KB, want under 64 MB"
fi

[ $fail -eq 0 ] && echo "batch2: ok ($n checks)"
exit $fail
