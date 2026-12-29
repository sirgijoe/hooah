#!/bin/sh
# The plugins that reach the operating system, against the real one on Linux or macOS (the Windows twin is run.ps1). Unit tests on the
# fakes: plugins/<name>/tests/all.hua. Works only in a temporary folder and on 127.0.0.1.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/os_plugins/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
D=compiler/tests/os_plugins
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); T=$(cd "$T" && pwd -P); fail=0
trap 'rm -rf "$T"' EXIT
bad() { echo "FAIL os_plugins: $1"; fail=1; }
build() { ./hua.sh build "$D/$1.hua" -o "$T/$1" >"$T/build" 2>&1 || bad "$1 does not build: $(tail -5 "$T/build")"; }
# compare <name> <arguments>: what the program printed must start with <name>.expected
compare() {
  _n=$1; shift
  "$T/$_n" "$@" >"$T/$_n.txt" 2>&1
  head -n "$(wc -l < "$D/$_n.expected")" "$T/$_n.txt" | cmp -s - "$D/$_n.expected" || bad "$_n printed: $(cat "$T/$_n.txt")"
}

# dns: a server on this computer (wrong, cut, forged, late and missing answers, UDP and TCP); then the servers this computer names
build dns_server; build dns_real
compare dns_real "$T/dns_server"
tail -1 "$T/dns_real.txt" | grep -Eqx 'this computer: (true|this computer names no DNS server)' || bad "the DNS servers of this computer: $(tail -1 "$T/dns_real.txt")"

for p in dns; do
  ./hua.sh test plugins/$p/tests/all.hua >"$T/unit" 2>&1 || bad "$p unit tests: $(cat "$T/unit")"
done
# macOS has no Linux symbol names: --check there only holds every symbol to the allow list
for p in dns; do
  sh tools/plugin_audit.sh plugins/$p --check >"$T/audit" 2>&1 || bad "audit $p: $(cat "$T/audit")"
done
[ $fail = 0 ] && echo "os_plugins: ok"
exit $fail
