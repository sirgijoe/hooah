#!/bin/sh
# Child programs (cold review, Dec 2026), one part per bug. Run alone: sh compiler/tests/child_procs/run.sh. Windows twin: run.ps1, which has S2
# (an argument to a .cmd or .bat file ran a command) too. S7 output read slowly; S8 a start_detached program ended with its starter (both were
# wrong on Windows only, and must stay right here); S9 a relative program path was looked up in the child's folder.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/child_procs"; T=$(mktemp -d "${TMPDIR:-/tmp}/child_procs.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL child_procs: $1"; fail=1; }
has() { n=$((n+1)); grep -Fxq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 900)"; }
mkdir -p "$T/app/bin" "$T/work/sub/bin" "$T/work/bin"; X="$T/app/child_procs"
sh "$HS" build "$D/child_procs.hua" -o "$X" >"$T/build.out" 2>&1 || { bad "child_procs.hua does not build: $(head -c 500 "$T/build.out")"; exit 1; }
cd "$T/work" || exit 1

"$X" speed "$X" >"$T/o" 2>&1
has "$T/o" 'out: 3003000 out, 0 err, in time' "S7 stdout"
has "$T/o" 'err: 0 out, 3003000 err, in time' "S7 stderr"
has "$T/o" 'chatter: proc: timed out, in time true' "S7 the limit of a program that never stops writing"
has "$T/o" 'silent: proc: timed out, in time true' "S7 the limit of a silent program"

"$X" outlive "$X" >"$T/o" 2>&1
has "$T/o" 'mid by its time limit: true' "S8"
has "$T/o" 'mid two levels down: true' "S8"
has "$T/o" 'mid by kill: started true' "S8"
for q in limit deep kill; do has "$T/o" "$q: detached true, ordinary false" "S8 $q"; done

for s in app/bin/rel work/rel work/bin/rel work/sub/rel work/sub/bin/rel work/sub/only_in_sub; do cp "$X" "$T/$s"; done
echo work >"$T/work/folder.txt"; echo sub >"$T/work/sub/folder.txt"
"$X" relative "$X" >"$T/o" 2>&1
has "$T/o" 'start ./rel in [sub]: the one in work, running in sub' "S9"
has "$T/o" 'start_rw ./rel in [sub]: the one in work, running in sub' "S9"
has "$T/o" 'start ./rel in []: the one in work, running in work' "S9"
has "$T/o" 'start_rw ./rel in []: the one in work, running in work' "S9"
has "$T/o" 'start bin/rel in [sub]: the one in work/bin, running in sub' "S9"
has "$T/o" 'start_rw bin/rel in [sub]: the one in work/bin, running in sub' "S9"
has "$T/o" 'run_args bin/rel: the one in work/bin, running in work' "S9"
has "$T/o" 'start_detached bin/rel in [sub]: true the one in work/bin, running in sub' "S9"
has "$T/o" 'start ./only_in_sub in [sub]: 0' "S9"
[ $fail -eq 0 ] && echo "PASS child_procs ($n checks)"
exit $fail
