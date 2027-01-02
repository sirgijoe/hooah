#!/bin/sh
# Installs Hooah for this user into ~/.hooah on Linux or macOS. Never uses sudo.
# usage: sh install.sh
# HOOAH_BASE_URL: where the release files are (default: the latest GitHub release). file:// works too.
# It downloads hooah-<system>.sha256, then the archive that file names, and installs only when the checksum matches.
set -e

die() { echo "install: $1" >&2; exit 1; }

fetch() {   # fetch <url> <file>
  case "$1" in
    file://*) cp "${1#file://}" "$2" ;;
    *) if command -v curl >/dev/null 2>&1; then curl -fsSL --retry 2 -o "$2" "$1"
       elif command -v wget >/dev/null 2>&1; then wget -q -O "$2" "$1"
       else die "needs curl or wget"; fi ;;
  esac || die "download failed: $1"
}

main() {
  BASE=${HOOAH_BASE_URL:-https://github.com/sirgijoe/hooah/releases/latest/download}
  BASE=${BASE%/}
  [ -n "$HOME" ] && [ -d "$HOME" ] || die "HOME is not a folder"
  case "$(uname -s)" in Linux) os=linux ;; Darwin) os=macos ;; *) die "Linux and macOS only (Windows: install.ps1)" ;; esac
  case "$(uname -m)" in x86_64|amd64) arch=x86_64 ;; arm64|aarch64) arch=aarch64; [ $os = macos ] && arch=arm64 ;; *) arch=$(uname -m) ;; esac
  PLAT=$os-$arch
  DEST="$HOME/.hooah"
  # only an earlier Hooah install is ever replaced
  if [ -e "$DEST" ] && ! { [ -f "$DEST/hua.sh" ] && [ -f "$DEST/cmd/hua" ]; }; then
    die "$DEST exists and is not a Hooah install; move it away first"
  fi
  T=$(mktemp -d "$HOME/.hooah-install.XXXXXX") || die "cannot create a work folder in $HOME"
  trap 'rm -rf "$T"' EXIT
  trap 'exit 130' INT
  trap 'exit 143' TERM

  fetch "$BASE/hooah-$PLAT.sha256" "$T/sum"
  WANT=""; FILE=""
  read -r WANT FILE <"$T/sum" || [ -n "$FILE" ] || die "the checksum file is empty"
  case "$FILE" in */*) die "bad archive name in the checksum file: $FILE" ;; hooah-*-"$PLAT".tar.gz) ;; *) die "bad archive name in the checksum file: $FILE" ;; esac
  fetch "$BASE/$FILE" "$T/$FILE"
  if command -v sha256sum >/dev/null 2>&1; then GOT=$(sha256sum "$T/$FILE" | awk '{print $1}')
  elif command -v shasum >/dev/null 2>&1; then GOT=$(shasum -a 256 "$T/$FILE" | awk '{print $1}')
  else die "needs sha256sum or shasum to check the download"; fi
  [ "$GOT" = "$WANT" ] || die "SHA-256 MISMATCH, nothing installed (expected $WANT, got $GOT)"

  mkdir "$T/x"
  tar -xzf "$T/$FILE" -C "$T/x" || die "cannot unpack $FILE"
  NEW="$T/x/${FILE%.tar.gz}"
  [ -f "$NEW/hua.sh" ] && [ -f "$NEW/cmd/hua" ] && [ -x "$NEW/bin/hua" ] || die "the archive is not a Hooah release"
  "$NEW/bin/hua" version >/dev/null 2>&1 || die "the downloaded compiler does not run on this system; build from source instead (sh bootstrap.sh)"
  if [ -e "$DEST" ]; then
    # keep the plugins this user allowed with `hua trust`
    if [ -f "$DEST/plugins/trusted-local.json" ]; then cp "$DEST/plugins/trusted-local.json" "$NEW/plugins/"; fi
    mv "$DEST" "$T/old"
  fi
  if ! mv "$NEW" "$DEST"; then
    if [ -d "$T/old" ]; then mv "$T/old" "$DEST"; fi
    die "cannot move the new install to $DEST"
  fi
  echo "Installed Hooah into $DEST"
  command -v cc >/dev/null 2>&1 || command -v gcc >/dev/null 2>&1 || command -v clang >/dev/null 2>&1 ||
    echo "No C compiler found: run \`$DEST/cmd/hua toolchain\` once, or install one."
  echo "Add this line to your shell profile:"
  echo 'export PATH="$HOME/.hooah/cmd:$PATH"'
}

main "$@"
