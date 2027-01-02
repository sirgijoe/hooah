#!/bin/sh
# Builds the compiler and packs what a user needs to run `hua` on this system (Linux or macOS).
# usage: sh tools/package.sh <version>
# Writes build/release/hooah-<version>-<system>.tar.gz, and hooah-<system>.sha256 beside it (the checksum and the archive's name,
# which install.sh reads). HOOAH_RELEASE_DIR names another output folder. Windows: .github/workflows/release.yml packs its own.
set -e
[ $# -eq 1 ] || { echo "usage: sh tools/package.sh <version>" >&2; exit 2; }
VER=$1
case "$VER" in ''|[!0-9A-Za-z]*|*[!0-9A-Za-z._-]*) echo "package: bad version \`$VER\` (letters, digits, . _ - only)" >&2; exit 2 ;; esac
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
HUA_TOOLS="$ROOT/tools"
. "$HUA_TOOLS/toolchain.lib.sh"
PLAT=$(hua_tc_platform)
case "$PLAT" in linux-*|macos-*) ;; *) echo "package: Linux and macOS only, not $PLAT" >&2; exit 1 ;; esac
git rev-parse --is-inside-work-tree >/dev/null 2>&1 || { echo "package: needs a git checkout (only tracked files are packed)" >&2; exit 1; }
sh ./bootstrap.sh

OUT=${HOOAH_RELEASE_DIR:-$ROOT/build/release}
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
NAME="hooah-$VER-$PLAT"
T=$(mktemp -d "${TMPDIR:-/tmp}/hooah_pkg.XXXXXX")
trap 'rm -rf "$T"' EXIT
S="$T/$NAME"; mkdir -p "$S/bin" "$S/cmd"
COPYFILE_DISABLE=1; export COPYFILE_DISABLE   # macOS tar: no ._ files
# tracked files only, so build output and this machine's plugins/trusted-local.json stay out
git ls-files -z -- hua.sh compiler/runtime plugins docs/FM.md tools/cc.sh tools/toolchain.sh tools/toolchain.lib.sh tools/toolchain.pin \
  LICENSE NOTICE README.md SECURITY.md >"$T/files"
tar -cf "$T/files.tar" --null -T "$T/files"
tar -xf "$T/files.tar" -C "$S"
cp bin/hua "$S/bin/hua"
cat >"$S/cmd/hua" <<'END'
#!/bin/sh
exec sh "$(dirname "$0")/../hua.sh" "$@"
END
chmod +x "$S/cmd/hua" "$S/bin/hua"

tar -czf "$OUT/$NAME.tar.gz" -C "$T" "$NAME"
if command -v sha256sum >/dev/null 2>&1; then SUM=$(sha256sum "$OUT/$NAME.tar.gz" | awk '{print $1}')
else SUM=$(shasum -a 256 "$OUT/$NAME.tar.gz" | awk '{print $1}'); fi
printf '%s  %s\n' "$SUM" "$NAME.tar.gz" >"$OUT/hooah-$PLAT.sha256"
echo "package: $OUT/$NAME.tar.gz"
