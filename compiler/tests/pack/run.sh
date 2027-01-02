#!/bin/sh
# `hua pack`: a Windows folder, a Linux folder and a macOS app for one program, each with the licence files, and the one of this system
# (Linux or macOS) runs with the sources gone. Needs the bundled compiler (hua toolchain) to build for other systems; without it only the host folder is checked.
# Run alone: sh compiler/tests/pack/run.sh. The programs of other systems are only looked at, not run.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
HS="$ROOT/hua.sh"; T=$(mktemp -d "${TMPDIR:-/tmp}/pack.XXXXXX"); trap 'rm -rf "$T"' EXIT; fail=0; n=0
bad() { echo "FAIL pack: $1"; fail=1; }
is() { n=$((n+1)); [ "$1" = "$2" ] || bad "$3: got [$1], want [$2]"; }
has() { n=$((n+1)); grep -Fq -- "$2" "$1" || bad "$3: lacks [$2]: $(tr '\n' '|' <"$1" | head -c 600)"; }
file_at() { n=$((n+1)); [ -f "$1" ] || bad "$2: no file $1"; }
HOST=linux; PROG=hello-linux/hello; LIC=hello-linux/licenses; [ "$(uname -s)" = Darwin ] && { HOST=macos; PROG=hello.app/Contents/MacOS/hello; LIC=hello.app/Contents/Resources/licenses; }
bytes() { od -An -tx1 -j "$2" -N "$3" "$1" | tr -d ' \n'; }

P="$T/proj"; mkdir -p "$P"; : >"$P/hua.toml"; printf 'packed' >"$P/v.txt"; printf 'my terms\n' >"$P/LICENSE"
mkdir -p "$P/docs"; printf 'my notice\n' >"$P/docs/n"; ln -s docs/n "$P/NOTICE"; printf 'not yours\n' >"$T/private"; ln -s ../private "$P/COPYING"; ln -s "$T/private" "$P/LICENSE-MORE"
cat >"$P/hello.hua" <<'HUA'
use embed
use crypto

rule main(sys)
    bad_key = crypto.verify_ed25519_raw(Bytes(""), Bytes(""), Bytes("")).is_fail
    sys.print(f"{embed.file("v.txt")} {sys.os()} {bad_key}")
end
HUA
sh "$HS" pack "$P/hello.hua" --target plan9 >"$T/o" 2>&1; is $? 2 "a wrong target"
sh "$HS" pack >"$T/o" 2>&1; is $? 2 "no file"
printf 'rule main(sys)\n    sys.print(nope)\nend\n' >"$P/broken.hua"
sh "$HS" pack "$P/broken.hua" -o "$T/none" --target $HOST >"$T/o" 2>&1; is $? 1 "a program that does not compile"; has "$T/o" "nope" "its error"

HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if [ -z "$HUA_CC" ] && hua_tc_zig >/dev/null 2>&1 || [ "$HUA_CC" = zig ]; then
  sh "$HS" pack "$P/hello.hua" -o "$T/dist" >"$T/o" 2>&1; rc=$?; is $rc 0 "pack: $(tail -c 900 "$T/o")"
  W="$T/dist/hello-windows"; L="$T/dist/hello-linux"; A="$T/dist/hello.app/Contents"
  file_at "$W/hello.exe" windows; is "$(bytes "$W/hello.exe" 0 2)" 4d5a "windows: an exe"
  file_at "$L/hello" linux; is "$(bytes "$L/hello" 0 4)" 7f454c46 "linux: a program"
  file_at "$A/MacOS/hello" macos; is "$(bytes "$A/MacOS/hello" 0 8)" cafebabe00000002 "macos: both processors"
  file_at "$A/Info.plist" macos; has "$A/Info.plist" "<string>hello</string>" "Info.plist"
  n=$((n+1)); [ -x "$A/MacOS/hello" ] && [ -x "$L/hello" ] || bad "the programs may not be run"
  for d in "$W/licenses" "$L/licenses" "$A/Resources/licenses"; do
    for f in hooah/LICENSE hooah/NOTICE hooah/OFL-Inter.txt program/LICENSE; do file_at "$d/$f" "licences"; done
    n=$((n+1)); [ -n "$(find "$d/plugins/crypto" -type f 2>/dev/null)" ] || bad "$d: nothing of the crypto plugin's sources"
  done
  mv "$P" "$T/gone"
  is "$(cd "$T" && env -i "$T/dist/$PROG")" "packed $HOST true" "the $HOST program with the sources gone"
else
  sh "$HS" pack "$P/hello.hua" -o "$T/dist" >"$T/o" 2>&1; is $? 1 "without the bundled compiler"; has "$T/o" "hua toolchain" "what to do"
  sh "$HS" pack "$P/hello.hua" -o "$T/dist" --target $HOST >"$T/o" 2>&1; is $? 0 "the host's own folder: $(tail -c 600 "$T/o")"
  mv "$P" "$T/gone"; is "$(cd "$T" && env -i "$T/dist/$PROG")" "packed $HOST true" "the $HOST program with the sources gone"
fi

# a licence file that is a link: packed when it stays in the project, left out and named when it leads out of it
has "$T/o" "COPYING leads out of the project" "a link out of the project"; has "$T/o" "LICENSE-MORE leads out of the project" "an absolute link out of the project"
n=$((n+1)); [ -z "$(grep -rl "not yours" "$T/dist")" ] || bad "packed a file from outside the project: $(grep -rl "not yours" "$T/dist" | head -3)"
is "$(cat "$T/dist/$LIC/program/NOTICE" 2>/dev/null)" "my notice" "a link inside the project"

[ $fail -eq 0 ] && echo "PASS pack ($n checks)"
exit $fail
