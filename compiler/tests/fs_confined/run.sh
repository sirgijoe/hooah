#!/bin/sh
# files.within / files.read_only on the real disk (real.hua), a folder that is swapped for a link while calls run (race_ro.hua, race_rw.hua), and
# who may use what write_private, make_private and make_runnable leave (private.hua). RACE_MS sets how long each race runs. Windows twin: run.ps1.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
command -v timeout >/dev/null 2>&1 || timeout() { _s=$1; shift; perl -e 'alarm shift; exec @ARGV or exit 127' "$_s" "$@"; }   # macOS has no timeout
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/fs_confined"; T=$(mktemp -d "${TMPDIR:-/tmp}/fs_confined.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0; MS=${RACE_MS:-5000}
bad() { echo "FAIL fs_confined: $1"; fail=1; }
umask 022
for p in real race_ro race_rw private; do
  n=$((n+1)); sh "$HS" build "$D/$p.hua" -o "$T/$p" >"$T/build.out" 2>&1 || { bad "$p.hua does not build: $(head -c 500 "$T/build.out")"; exit 1; }
done

mkdir "$T/w"; cd "$T/w" || exit 1
timeout 60 "$T/real" >"$T/o" 2>&1
n=$((n+1)); grep -Fxq "fs_confined ok" "$T/o" || bad "real.hua: $(head -c 1500 "$T/o")"

for p in race_ro race_rw; do
  w="$T/$p.d"; r=d; [ $p = race_rw ] && r=real
  mkdir -p "$w/in/$r" "$w/out"; cd "$w" || exit 1
  printf IN >"in/$r/f.txt"; printf SECRET >out/f.txt; printf s >out/secret_name; chmod 644 out/secret_name; ln -s "$w/out" in/l; [ $p = race_rw ] && ln -s real in/d
  timeout 200 "$T/$p" "$T/$p" "$MS" >"$T/o" 2>&1
  echo "$p: $(head -n 1 "$T/o")"
  n=$((n+1)); grep -Fxq "$p ok" "$T/o" || bad "$p: $(head -c 700 "$T/o")"
  n=$((n+1)); [ "$(ls -A out | tr '\n' ' ')" = "f.txt secret_name " ] || bad "$p: out holds $(ls -A out | tr '\n' ' ')"
  n=$((n+1)); case "$(ls -l out/secret_name)" in -rw-r--r--*) ;; *) bad "$p: the permissions of a file outside changed: $(ls -l out/secret_name)" ;; esac
done

# who may use the files. Where the system has access lists, the folder hands one that lets others read down to every new file
mkdir "$T/p"; cd "$T/p" || exit 1
LIST=no
case "$(uname)" in
  Darwin) chmod +a "everyone allow read,execute,file_inherit,directory_inherit" . 2>/dev/null && LIST=mac ;;
  *) command -v setfacl >/dev/null 2>&1 && setfacl -d -m u:daemon:rwx . 2>/dev/null && LIST=posix ;;
esac
timeout 30 "$T/private" >"$T/o" 2>&1
n=$((n+1)); grep -Fxq "private done" "$T/o" || bad "private.hua: $(head -c 700 "$T/o")"
mode() { ls -ld "$1" | cut -c1-10; }
for f in new.txt replaced.txt boxed.txt made.txt; do n=$((n+1)); [ "$(mode $f)" = "-rw-------" ] || bad "$f is $(mode $f)"; done
n=$((n+1)); [ "$(mode dir)" = "drwx------" ] || bad "dir is $(mode dir)"
n=$((n+1)); [ "$(mode run_mine.sh)" = "-rwx------" ] || bad "run_mine.sh is $(mode run_mine.sh)"
for f in run.sh run_mine.sh; do n=$((n+1)); [ "$(./$f 2>&1)" = "it runs" ] || bad "$f does not run: $(ls -l $f)"; done
if [ $LIST = no ]; then n=$((n+1)); [ "$(mode run.sh)" = "-rwxr-xr-x" ] || bad "run.sh is $(mode run.sh)"; fi
if [ $LIST = mac ]; then
  n=$((n+1)); [ "$(ls -le open.txt | grep -c everyone)" -ge 1 ] || bad "the folder hands no list down, so the check below says nothing"
  for f in new.txt replaced.txt boxed.txt made.txt dir run_mine.sh; do n=$((n+1)); [ "$(ls -led $f | grep -c everyone)" -eq 0 ] || bad "$f lets everyone read: $(ls -led $f | tr '\n' ' ')"; done
fi
if [ $LIST = posix ]; then
  n=$((n+1)); getfacl -c open.txt 2>/dev/null | grep -q '^user:daemon:' || bad "the folder hands no list down, so the check below says nothing"
  for f in new.txt replaced.txt boxed.txt made.txt dir; do n=$((n+1)); getfacl -c $f 2>/dev/null | grep '^user:daemon:' | grep -Evq 'effective:---' && bad "$f lets another user in: $(getfacl -c $f | tr '\n' ' ')"; done
fi
n=$((n+1)); [ -z "$(ls -A | grep '^\.hua-')" ] || bad "temporary files left: $(ls -A)"
cd "$ROOT" || exit 1
[ $fail = 0 ] && echo "fs_confined: $n checks passed (access lists: $LIST)"
exit $fail
