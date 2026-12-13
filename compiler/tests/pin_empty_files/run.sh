#!/bin/sh
# B14: `hua pin` on a plugin.json whose "files" table is empty pins every module and the fm file (it used to pin nothing).
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp -r "$ROOT/compiler/tests/pin_empty_files/proj/." "$T/"
printf 'use pinme\n\n>> pinme.one() == 1\n\nrule main(sys)\n    sys.print(Text(pinme.one()))\nend\n' > "$T/entry.hua"
mkdir -p "$T/shipped"
"$ROOT/hua.sh" pin "$T/plugins/pinme" >"$T/pin.out" 2>&1 || { echo "FAIL pin_empty_files: pin failed: $(cat "$T/pin.out")"; exit 1; }
grep -q '"pinme.hua": "sha256:' "$T/plugins/pinme/plugin.json" && grep -q '"FM-pinme.md": "sha256:' "$T/plugins/pinme/plugin.json" \
  || { echo "FAIL pin_empty_files: plugin.json lacks the pinned files"; cat "$T/plugins/pinme/plugin.json"; exit 1; }
if HUA_PLUGIN_ROOT="$T/shipped" "$ROOT/hua.sh" test "$T/entry.hua" >"$T/test.out" 2>&1 && grep -q "1 examples: 1 passed" "$T/test.out"; then
  echo "ok   pin_empty_files"; exit 0
fi
echo "FAIL pin_empty_files: the pinned plugin does not load"; cat "$T/test.out"; exit 1
