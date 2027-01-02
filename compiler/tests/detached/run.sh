#!/bin/sh
# Programs that outlive ours (start_detached's token, adopt), and children that end when ours is killed (Dec 2026).
# Run alone: sh compiler/tests/detached/run.sh. Windows twin: run.ps1 (there a job object has always ended the children).
# Ends only the programs it started: by the id in their token, or by the tag of this run in their command line.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; D="$ROOT/compiler/tests/detached"; T=$(mktemp -d "${TMPDIR:-/tmp}/detached.XXXXXX"); fail=0; n=0
tidy() { for p in $(pgrep -f "$T/" 2>/dev/null); do [ "$p" = $$ ] || kill -9 "$p" 2>/dev/null; done; rm -rf "$T"; }
trap tidy EXIT
bad() { echo "FAIL detached: $1"; fail=1; }
has() { n=$((n+1)); grep -Fxq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 900)"; }
yes() { n=$((n+1)); [ "$1" = "$2" ] || bad "$3: $1, not $2"; }
count() { pgrep -f -- "$1" 2>/dev/null | grep -vx $$ | wc -l | tr -d ' '; }
alive() { kill -0 "$1" 2>/dev/null && echo yes || echo no; }
X="$T/detached_t"
for typed in 1 0; do
  HUA_TYPED=$typed sh "$HS" build "$D/detached.hua" -o "$X" >"$T/build.out" 2>&1 || { bad "detached.hua does not build: $(head -c 500 "$T/build.out")"; exit 1; }

  # one program starts it and ends, another takes it over
  token=$("$X" give "$X" 60000); id=$(echo "$token" | cut -d: -f2)
  n=$((n+1)); echo "$token" | LC_ALL=C grep -Eqx '[A-Za-z0-9:-]{1,80}' || bad "the token [$token]"
  "$X" hold "$token" end >"$T/o" 2>&1; has "$T/o" 'holding running' "adopt from another program"
  "$X" hold "$token" >/dev/null 2>&1 & holder=$!
  sleep 3; kill -9 $holder; wait $holder 2>/dev/null
  yes "$(alive "$id")" yes "it runs on when a program that had adopted it is killed"
  "$X" take "$token" >"$T/o" 2>&1
  has "$T/o" 'running [] true proc: an adopted program has no pipes' "an adopted id"
  has "$T/o" 'closed: failed:no such process' "close"
  has "$T/o" 'after kill: killed, killed, wait true, adopt absent' "kill"

  # what it started ends with it
  token=$("$X" tree "$X" "$T/deep"); sleep 3
  n=$((n+1)); [ "$(count "$T/deep")" -ge 2 ] || bad "the tree does not run"
  "$X" take "$token" >"$T/o" 2>&1; has "$T/o" 'after kill: killed, killed, wait true, adopt absent' "kill of a tree"
  sleep 3; yes "$(count "$T/deep")" 0 "what an adopted program started, after its kill"

  "$X" watch "$X" >"$T/o" 2>&1
  has "$T/o" 'wait: true, in time true, ended, ended' "wait"
  has "$T/o" 'kill after the end: ended, adopt absent' "after the end"
  has "$T/o" 'quick: token true, adopt absent' "a program that is over at once"

  "$X" wrong "$X" >"$T/o" 2>&1
  has "$T/o" 'token true, adopt hold' "a token"
  has "$T/o" 'another start: absent' "the same id, another start"
  has "$T/o" '64 at once: 64, one closed: true' "64 ids"
  has "$T/o" 'after kill: absent' "after kill"
  n=$((n+1)); grep '^\[' "$T/o" && bad "a text that is no token was adopted"

  HUA_TYPED=$typed sh "$HS" run "$D/too_many.hua" >"$T/o" 2>&1
  has "$T/o" 'no fault' "66 adopted programs at once"

  # our program is killed: what start, start_rw and run_args started ends within 2 s, with its group; the detached one and what a
  # program that had ended by itself left behind go on; nothing of ours keeps the output of the killed one open
  if command -v python3 >/dev/null 2>&1; then
    cases='start:KILL start:TERM start:HUP start:INT start:tty run_args:KILL run_args:tty shell:KILL left:KILL'
    # every case runs at once (each has its own tag and files) and waits as long as before; the checks follow, in this order
    for c in $cases; do
      how=${c%:*}; by=${c#*:}; tag="$T/$typed-$how-$by"
      (
        python3 "$D/parent.py" "$by" "$X" parent "$how" "$X" "$tag" >"$tag.o" 2>&1
        sleep 5
        count "$tag-deep" >"$tag.deep"
        count "parent $how $X $tag" >"$tag.watcher"
        count "late 30000 $tag-detached" >"$tag.detached"
        [ "$how" = left ] && count "$tag-left" >"$tag.left"
        for p in $(pgrep -f "$tag"); do kill -9 "$p" 2>/dev/null; done
      ) &
    done
    wait
    for c in $cases; do
      how=${c%:*}; by=${c#*:}; tag="$T/$typed-$how-$by"
      has "$tag.o" 'its output ended in time' "$how, $by"
      yes "$(cat "$tag.deep")" 0 "$how, $by: children left"
      yes "$(cat "$tag.watcher")" 0 "$how, $by: the watcher"
      yes "$(cat "$tag.detached")" 1 "$how, $by: the detached program"
      # sh -c and the sleep it waits for; some shells become the sleep and lose the tag
      [ "$how" = left ] && { n=$((n+1)); [ "$(cat "$tag.left")" -ge 1 ] || bad "what a program that had ended left behind is gone"; }
    done
  else echo "SKIP detached: no python3, so nothing was killed from outside"; fi
done
[ $fail -eq 0 ] && echo "PASS detached ($n checks)"
exit $fail
