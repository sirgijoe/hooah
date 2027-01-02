#!/bin/sh
# tools/package.sh and install.sh: the archive holds what `hua` needs, and the installer takes it from a file:// URL, checks
# the SHA-256, installs into ~/.hooah and replaces only an earlier Hooah install. Rebuilds bin/hua, so it runs alone.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 1
fail=0
bad() { echo "FAIL package: $1"; fail=1; }
T=$(mktemp -d "${TMPDIR:-/tmp}/hua_pkg_test.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
o=$(HOOAH_RELEASE_DIR="$T/rel" sh tools/package.sh 0.0.0-test 2>&1) || { bad "package.sh: $o"; exit 1; }
o=$(sh tools/package.sh '../x' 2>&1); [ $? -eq 2 ] || bad "a version with a slash was taken: $o"
set -- "$T"/rel/hooah-0.0.0-test-*.tar.gz
A=$1; [ -f "$A" ] || { bad "no archive"; exit 1; }
NAME=$(basename "$A" .tar.gz)

mkdir -p "$T/empty" "$T/work"
tar -xzf "$A" -C "$T/empty" || bad "cannot unpack"
printf 'rule main(sys)\n    sys.print("hello")\nend\n' >"$T/work/hello.hua"
printf 'use semver\n\nrule main(sys)\n    sys.print(f"{semver.compare(semver.Version(1, 0, 0, [Text](), [Text]()), semver.Version(1, 0, 0, [Text](), [Text]()))}")\nend\n' >"$T/work/plug.hua"
hello() {   # hello <label> <hua>
  o=$(cd "$T/work" && "$2" run hello.hua 2>&1) && [ "$o" = hello ] || bad "$1: hello: $o"
  o=$(cd "$T/work" && "$2" run plug.hua 2>&1) && [ "$o" = 0 ] || bad "$1: a shipped plugin: $o"
  o=$(cd "$T/work" && "$2" fm --list 2>&1) || bad "$1: fm: $o"
}
hello unpacked "$T/empty/$NAME/cmd/hua"

H="$T/home with space"; mkdir -p "$H"
inst() { HOME="$H" HOOAH_BASE_URL="file://$T/rel" sh "$ROOT/install.sh" 2>&1; }
o=$(inst) || bad "install: $o"
printf '%s\n' "$o" | grep -Fxq 'export PATH="$HOME/.hooah/cmd:$PATH"' || bad "install: no PATH line: $o"
hello installed "$H/.hooah/cmd/hua"
echo '{}' >"$H/.hooah/plugins/trusted-local.json"
o=$(inst) || bad "second install: $o"
[ -f "$H/.hooah/plugins/trusted-local.json" ] || bad "second install lost trusted-local.json"
[ "$(ls -A "$H")" = .hooah ] || bad "the installer left files in HOME: $(ls -A "$H")"

# a changed archive is refused and the old install stays
echo x >>"$A"; : >"$H/.hooah/marker"
o=$(inst) && bad "a wrong checksum installed"
printf '%s\n' "$o" | grep -Fq 'SHA-256 MISMATCH' || bad "wrong checksum message: $o"
[ -f "$H/.hooah/marker" ] || bad "a wrong checksum changed the old install"
# a folder that is not a Hooah install is never replaced
rm -rf "$H/.hooah"; mkdir "$H/.hooah"; : >"$H/.hooah/mine"
o=$(inst) && bad "replaced a folder that is not Hooah's"
[ -f "$H/.hooah/mine" ] || bad "removed a user's file"

[ $fail -eq 0 ] && echo "PASS package"
exit $fail
