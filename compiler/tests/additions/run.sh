#!/bin/sh
# Linux and macOS: the core additions of Dec 2026 on a real disk; make_dir keeps a backslash as part of the name.
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
W=$(mktemp -d "${TMPDIR:-/tmp}/additions.XXXXXX") || exit 1
trap 'rm -rf "$W"' EXIT
mkdir "$W/run" && cp "$ROOT/compiler/tests/additions/real.hua" "$W/run/" && cd "$W/run" || exit 1
sh "$ROOT/hua.sh" run real.hua </dev/null > ../out || { echo "FAIL additions: exit $?"; cat ../out; exit 1; }
system=linux; [ "$(uname)" = Darwin ] && system=macos
for want in "os $system" 'setup Pass(Nothing) Pass(Nothing)' 'read 789 234 []' 'limited 89 fs.Denied(path: "../x")' 'missing fs.NotFound(path: "none")' 'zip Fail(fs.NotFound(path: "none")) Fail(fs.NotFound(path: "none"))' 'zip Fail(fs.NotFound(path: "none")) Fail(fs.NotFound(path: "none"))' 'folder fs.NotFound(path: "d")' 'backslash Pass(Nothing) Pass(["d", "real.hua", "x\\y"])' 'safe names refused: []'; do
    grep -qxF "$want" ../out || { echo "FAIL additions: missing $want"; cat ../out; exit 1; }
done
echo "PASS additions"
