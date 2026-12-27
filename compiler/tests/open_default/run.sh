#!/bin/sh
# Linux and macOS: open_default hands a file or address to the system's opener. A stand-in opener on the PATH records what it was given.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/open_default.XXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT
mkdir "$W/bin" "$W/run" && cp "$ROOT/compiler/tests/open_default/real.hua" "$W/run/" || exit 1
for n in xdg-open open; do printf '#!/bin/sh\nprintf "%%s\\n" "$1" >> "%s/given"\n' "$W" > "$W/bin/$n"; chmod +x "$W/bin/$n"; done
cd "$W/run" && : > notes.txt && : > ./-dash && : > "two words"
PATH="$W/bin:$PATH" sh "$ROOT/hua.sh" run real.hua -- notes.txt -dash "two words" https://example.org </dev/null > ../out || { echo "FAIL open_default: exit $?"; cat ../out; exit 1; }
for i in 1 2 3 4 5 6 7 8 9 10; do [ "$(wc -l < ../given 2>/dev/null || echo 0)" -ge 4 ] && break; sleep 1; done
got=$(sort ../given | tr '\n' '|')
want=$(printf './-dash\nhttps://example.org\nnotes.txt\ntwo words\n' | sort | tr '\n' '|')
[ "$got" = "$want" ] || { echo "FAIL open_default: the opener was given: $got"; cat ../out; exit 1; }
[ "$(grep -c ': ok$' ../out)" -eq 4 ] && grep -q '^command: open: no such file' ../out && grep -q '^other address: open: no such file' ../out || { echo "FAIL open_default: answers"; cat ../out; exit 1; }
echo "PASS open_default"
