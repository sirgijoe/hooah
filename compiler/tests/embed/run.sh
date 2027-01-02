#!/bin/sh
# `embed.file` / `embed.bytes`: the built program runs with its source folder gone, a changed file is rebuilt, and nothing outside the project
# is read, not even through a link. Run alone: sh compiler/tests/embed/run.sh. The refusals by message are in MANIFEST.txt.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; T=$(mktemp -d "${TMPDIR:-/tmp}/embed.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL embed: $1"; fail=1; }
is() { n=$((n+1)); [ "$1" = "$2" ] || bad "$3: got [$1], want [$2]"; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 400)"; }

P="$T/proj"; mkdir -p "$P/data"; : >"$P/hua.toml"
printf 'one' >"$P/data/v.txt"
# long enough to be a "big literal", with a quote, a backslash and UTF-8
{ printf 'q"\\\303\251'; i=0; while [ $i -lt 300 ]; do printf 'abcdefghij'; i=$((i+1)); done; } >"$P/data/big.txt"
cat >"$P/main.hua" <<'HUA'
use embed

V = embed.file("data/v.txt")

rule main(sys)
    big = embed.file("data/big.txt")
    sys.print(f"{V} {big.len} {embed.bytes("data/big.txt").len}")
    _ = sys.out.write_bytes(embed.bytes("data/big.txt"))
end
HUA
cp "$P/data/big.txt" "$T/big.want"
sh "$HS" build "$P/main.hua" -o "$T/app" >"$T/o" 2>&1 || bad "build: $(head -c 400 "$T/o")"
mv "$P" "$T/gone"
"$T/app" >"$T/o" 2>&1; rc=$?; is $rc 0 "exit with the source folder gone"
is "$(head -n 1 "$T/o")" "one 3004 3005" "lengths"
tail -n +2 "$T/o" >"$T/big.got"; n=$((n+1)); cmp -s "$T/big.got" "$T/big.want" || bad "the bytes differ from the file"
mv "$T/gone" "$P"

# a changed file is seen by run, test and build (the unit and runtime caches are keyed on what is compiled)
printf '\n>> V == "one"\n' >>"$P/main.hua"
sh "$HS" test "$P/main.hua" >"$T/o" 2>&1; has "$T/o" "1 passed" "test before the change"
is "$(sh "$HS" run "$P/main.hua" 2>/dev/null | head -n 1)" "one 3004 3005" "run before the change"
printf 'two' >"$P/data/v.txt"
is "$(sh "$HS" run "$P/main.hua" 2>/dev/null | head -n 1)" "two 3004 3005" "run after the change"
sh "$HS" test "$P/main.hua" >"$T/o" 2>&1; has "$T/o" "1 failed" "test after the change"
sh "$HS" build "$P/main.hua" -o "$T/app" >/dev/null 2>&1; is "$("$T/app" | head -n 1)" "two 3004 3005" "build after the change"
rm "$P/data/v.txt"; sh "$HS" check "$P/main.hua" >"$T/o" 2>&1; rc=$?; is $rc 1 "a removed file"; has "$T/o" 'data/v.txt' "a removed file"

# a link inside the project to a file outside it
printf 'secret' >"$T/secret.txt"; ln -s "$T/secret.txt" "$P/data/v.txt"
sh "$HS" check "$P/main.hua" >"$T/o" 2>&1; rc=$?; is $rc 1 "a link out of the project"; has "$T/o" "outside the project" "a link out of the project"
rm "$P/data/v.txt"; ln -s big.txt "$P/data/v.txt"
sh "$HS" check "$P/main.hua" >"$T/o" 2>&1; rc=$?; is $rc 0 "a link inside the project: $(head -c 300 "$T/o")"

# a local named `embed` is still a local
printf 'data Box\n    file rule(Text) Text\nend\n\nrule same(t Text) Text\n    t\nend\n\nrule use_it() Text\n    embed = Box(same)\n    embed.file("no/such/file")\nend\n\n>> use_it() == "no/such/file"\n' >"$P/local.hua"
sh "$HS" test "$P/local.hua" >"$T/o" 2>&1; has "$T/o" "1 passed" "a local named embed"

# patch sees the files too
printf 'use embed\n\nrule first() Text\n    "x"\nend\n\n>> first() != ""\n' >"$P/p.hua"
printf 'rule first() Text\n    embed.file("data/big.txt")[0..1]\nend\n\n>> first() != "x"\n' >"$T/body"
sh "$HS" patch "$P/p.hua" first --body-file "$T/body" --no-fuzz >"$T/o" 2>&1; rc=$?; is $rc 0 "patch: $(tr '\n' '|' <"$T/o" | head -c 400)"

[ $fail -eq 0 ] && echo "PASS embed ($n checks)"
exit $fail
