#!/bin/sh
# Safety features that need a run of their own: the fault of a secret call on a fake source, safe printing to a terminal,
# a clean child environment, public_only on the real client, and the `random` word of a plugin's needs.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
D=compiler/tests/safety; T=$(mktemp -d "${TMPDIR:-/tmp}/safety.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
export HUA_PLUGIN_ROOT="$ROOT/plugins"
bad() { echo "FAIL safety: $1"; fail=1; }
ok() { n=$((n+1)); }
build() { ./hua.sh build $D/$1.hua -o "$T/$1" >"$T/$1.build" 2>&1 || { bad "$1.hua does not build: $(head -5 "$T/$1.build")"; return 1; }; }

if build secret; then
  ok; [ "$("$T/secret")" = "32 true" ] || bad "secret calls on sys.random"
  for a in bytes int; do
    ok; "$T/secret" $a >"$T/o" 2>&1; rc=$?
    [ $rc -eq 1 ] && grep -q 'fault\[R811\].*rand\.fake' "$T/o" || bad "secret_$a on rand.fake: exit $rc: $(cat "$T/o")"
  done
fi

if build term; then
  E=$(printf '\033'); R=$(printf '\342\200\256')
  ok; "$T/term" >"$T/o" 2>"$T/e"
  [ "$(cat "$T/o")" = "$(printf 'A%s[2J%sZ\nA%s[2J%sZ\nraw%s[0m' "$E" "$R" "$E" "$R" "$E")" ] || bad "piped stdout is not byte for byte"
  [ "$(cat "$T/e")" = "$(printf 'A%s[2J%sZ' "$E" "$R")" ] || bad "piped stderr is not byte for byte"
  if [ "$(uname -s)" = Linux ] && command -v script >/dev/null 2>&1; then
    ok; script -qec "$T/term" /dev/null </dev/null >"$T/tty" 2>&1
    [ "$(grep -cF 'A\u{1B}[2J\u{202E}Z' "$T/tty")" = 3 ] || bad "on a terminal the three lines are not made visible: $(cat -v "$T/tty")"
    grep -qF "raw$E[0m" "$T/tty" || bad "write_bytes on a terminal is not raw"
  else echo "note safety: no util-linux script; the terminal check is skipped"; fi
fi

if build env_clean; then
  ok; HOME=/tmp/h SECRET_TOKEN=x "$T/env_clean" >"$T/o" 2>&1
  grep -q SECRET_TOKEN "$T/o" && bad "with_only_env passed the parent's variable on"
  grep -q '^ONLY=yes$' "$T/o" && grep -q '^\[\] yes$' "$T/o" && grep -q '^\[\]$' "$T/o" || bad "with_only_env: $(cat "$T/o")"
fi

if build public_real; then
  ok; no_proxy='*' NO_PROXY='*' "$T/public_real" >"$T/o" 2>&1
  [ "$(grep -c 'not a public address' "$T/o")" = 4 ] || bad "public_only on the real client: $(cat "$T/o")"
  ok; http_proxy=http://127.0.0.1:1 no_proxy= NO_PROXY= "$T/public_real" >"$T/o" 2>&1
  grep -q 'proxy' "$T/o" || bad "public_only behind a proxy is not refused: $(cat "$T/o")"
fi

# `random`: the two shipped plugins whose C asks the system for random bytes say so; without the word the audit refuses them
# (--check: a Mac does not write the recorded file, and the call is refused before that file is looked at)
for p in tls sqlite; do
  ok; grep -q '"random"' plugins/$p/plugin.json || bad "plugins/$p does not list random"
  rm -rf "$T/pa"; mkdir "$T/pa"; cp -r plugins/$p "$T/pa/$p"
  sed -i.bak -e 's/, *"random"//' -e '/^ *"random",\{0,1\}$/d' "$T/pa/$p/plugin.json"
  ok; sh tools/plugin_audit.sh "$T/pa/$p" --check >"$T/o" 2>&1 && bad "$p without random passes the audit"
  grep -q 'random' "$T/o" || bad "$p audit message does not name random: $(cat "$T/o")"
done
# a plugin written in Hooah gets randomness as a rand.Source (`rand`); `random` is for C code
mkdir -p "$T/root/dice" "$T/app"
printf '{"format":1,"name":"dice","version":"1.0.0","kind":"hooah","hua":"0.1","needs":["random"],"requires":[],"modules":["dice"],"fm":"FM-dice.md","fake":"","files":{}}\n' > "$T/root/dice/plugin.json"
printf '# dice\n' > "$T/root/dice/FM-dice.md"
printf 'rule one() Int\n    1\nend\n' > "$T/root/dice/dice.hua"
printf 'use dice\n\nrule main(sys)\n    sys.print(dice.one())\nend\n' > "$T/app/app.hua"
ok; HUA_PLUGIN_ROOT="$T/root" ./hua.sh check "$T/app/app.hua" >"$T/o" 2>&1 && bad "a hooah plugin with random is accepted"
grep -q 'needs lists `random`' "$T/o" || bad "the refusal does not name random: $(cat "$T/o")"

[ $fail -eq 0 ] && echo "safety: $n checks passed"
exit $fail
