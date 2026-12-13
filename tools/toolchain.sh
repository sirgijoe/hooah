#!/bin/sh
# hua toolchain [status|path]   Fetches the bundled C compiler (zig cc), checks it against the pinned SHA-256 and installs it.
#   hua toolchain          fetch and verify if missing; print where it is
#   hua toolchain status   say whether it is installed (exit 0) or not (exit 1); never downloads
#   hua toolchain path     print the path of the zig program (exit 1 if not installed)
# Needs curl or wget, and unzip, bsdtar or python3 (to open the zip). Windows: tools/toolchain.ps1, same behaviour.
# Only the pinned download is ever fetched. The wheel is checked before anything is unpacked; on a mismatch nothing is installed.
HUA_TOOLS=$(cd "$(dirname "$0")" && pwd)
. "$HUA_TOOLS/toolchain.lib.sh"
sub=${1:-install}
PLAT=$(hua_tc_platform); VER=$(hua_tc_version); SHA=$(hua_tc_sha); URL=$(hua_tc_url); SIZE=$(hua_tc_size)
[ -n "$VER" ] || { echo "toolchain: the pin file $(hua_tc_pin) has no version" >&2; exit 1; }
case "$sub" in
  status) if p=$(hua_tc_zig); then echo "installed: $p (zig $VER, $PLAT)"; exit 0; fi; echo "not installed (zig $VER, $PLAT); run: hua toolchain"; exit 1 ;;
  path)   hua_tc_zig && { echo; exit 0; }; exit 1 ;;
  install) ;;
  *) echo "usage: hua toolchain [status|path]" >&2; exit 2 ;;
esac
[ -n "$SHA" ] && [ -n "$URL" ] || { echo "toolchain: no pinned compiler for $PLAT. Install cc, gcc or clang, or set HUA_CC." >&2; exit 1; }
if p=$(hua_tc_zig); then echo "toolchain: already installed: $p"; exit 0; fi

sha256_of() {
  if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1" | awk '{print $1}'
  elif command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | awk '{print $1}'
  elif command -v openssl >/dev/null 2>&1; then openssl dgst -sha256 "$1" | awk '{print $NF}'
  else echo ""; fi
}
DIR=$(hua_tc_dir); DEST="$DIR/zig-$VER-$PLAT"
mkdir -p "$DIR" || { echo "toolchain: cannot create $DIR" >&2; exit 1; }
T=$(mktemp -d "$DIR/fetch.XXXXXX") || { echo "toolchain: cannot create a work folder in $DIR" >&2; exit 1; }
trap 'rm -rf "$T"' EXIT
echo "toolchain: fetching zig $VER for $PLAT (${SIZE:-?} bytes)"
case "$URL" in
  file://*) cp "${URL#file://}" "$T/zig.whl" || { echo "toolchain: cannot read $URL" >&2; exit 1; } ;;
  *) if command -v curl >/dev/null 2>&1; then curl -fsSL --retry 2 -o "$T/zig.whl" "$URL"
     elif command -v wget >/dev/null 2>&1; then wget -q -O "$T/zig.whl" "$URL"
     else echo "toolchain: needs curl or wget" >&2; exit 1; fi || { echo "toolchain: download failed: $URL" >&2; exit 1; } ;;
esac
GOT=$(sha256_of "$T/zig.whl")
[ -n "$GOT" ] || { echo "toolchain: no sha256sum, shasum or openssl to check the download with" >&2; exit 1; }
if [ "$GOT" != "$SHA" ]; then
  echo "toolchain: SHA-256 MISMATCH, nothing installed" >&2; echo "  pinned: $SHA" >&2; echo "  got:    $GOT" >&2; exit 1
fi
mkdir -p "$T/x"
if command -v unzip >/dev/null 2>&1; then unzip -q "$T/zig.whl" 'ziglang/*' -d "$T/x"
elif command -v bsdtar >/dev/null 2>&1; then (cd "$T/x" && bsdtar -xf "$T/zig.whl" 'ziglang/*')
elif command -v python3 >/dev/null 2>&1; then python3 -I -c 'import sys,zipfile; z=zipfile.ZipFile(sys.argv[1]); z.extractall(sys.argv[2], [n for n in z.namelist() if n.startswith("ziglang/")])' "$T/zig.whl" "$T/x"
else echo "toolchain: needs unzip, bsdtar or python3 to open the download" >&2; exit 1; fi || { echo "toolchain: unpacking failed" >&2; exit 1; }
[ -f "$T/x/ziglang/zig" ] || { echo "toolchain: the download has no ziglang/zig" >&2; exit 1; }
chmod +x "$T/x/ziglang/zig"
GOTV=$("$T/x/ziglang/zig" version 2>/dev/null)
[ "$GOTV" = "$VER" ] || { echo "toolchain: the unpacked compiler reports '$GOTV', not the pinned $VER" >&2; exit 1; }
printf '%s' "$SHA" > "$T/x/.pinned-sha256"
rm -rf "$DEST"
mv "$T/x" "$DEST" || { echo "toolchain: cannot move the compiler into $DEST" >&2; exit 1; }
echo "toolchain: installed $DEST/ziglang/zig"
