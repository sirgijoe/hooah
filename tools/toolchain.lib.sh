# Sourced helper for tools/cc.sh and tools/toolchain.sh: where the bundled compiler lives and what is pinned.
# The folder is $HUA_TOOLCHAIN_DIR, else the user cache (~/.cache/hua/toolchain, ~/Library/Caches/hua/toolchain on macOS).
# It is never inside the repository, so a toolchain binary cannot end up in the manifest or a release archive.
hua_tc_pin() { printf '%s' "${HUA_TOOLCHAIN_PIN:-$HUA_TOOLS/toolchain.pin}"; }
hua_tc_platform() {
  case "$(uname -s)" in Linux) o=linux ;; Darwin) o=macos ;; *) o=$(uname -s | tr 'A-Z' 'a-z') ;; esac
  case "$(uname -m)" in x86_64|amd64) a=x86_64 ;; aarch64|arm64) a=$(if [ "$o" = macos ]; then echo arm64; else echo aarch64; fi) ;; *) a=$(uname -m) ;; esac
  printf '%s-%s' "$o" "$a"
}
hua_tc_version() { awk '$1=="version"{print $2; exit}' "$(hua_tc_pin)"; }
hua_tc_sha() { awk -v p="$(hua_tc_platform)" '$1==p{print $2; exit}' "$(hua_tc_pin)"; }
hua_tc_size() { awk -v p="$(hua_tc_platform)" '$1==p{print $3; exit}' "$(hua_tc_pin)"; }
hua_tc_url() { awk -v p="$(hua_tc_platform)" '$1==p{print $4; exit}' "$(hua_tc_pin)"; }
hua_tc_dir() {
  if [ -n "$HUA_TOOLCHAIN_DIR" ]; then printf '%s' "$HUA_TOOLCHAIN_DIR"
  elif [ "$(uname -s)" = Darwin ]; then printf '%s' "$HOME/Library/Caches/hua/toolchain"
  else printf '%s' "${XDG_CACHE_HOME:-$HOME/.cache}/hua/toolchain"; fi
}
# Prints the path of the installed bundled zig and returns 0 only when the folder carries the marker
# written by tools/toolchain.sh for exactly the pinned hash of this platform.
hua_tc_zig() {
  s=$(hua_tc_sha); [ -n "$s" ] || return 1
  d=$(hua_tc_dir)/zig-$(hua_tc_version)-$(hua_tc_platform)
  [ -f "$d/.pinned-sha256" ] && [ "$(cat "$d/.pinned-sha256")" = "$s" ] && [ -x "$d/ziglang/zig" ] || return 1
  printf '%s' "$d/ziglang/zig"
}
