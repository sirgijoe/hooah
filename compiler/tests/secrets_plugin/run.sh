#!/bin/sh
# The secrets plugin on the real store of Linux or macOS (the Windows twin is run.ps1; unit tests on the fake: plugins/secrets/tests/all.hua).
# It stores only under a service hooah-test-<number> and deletes that at the end. Where there is no store (Linux without libsecret or a
# running service) the calls must say NotAvailable and leave no file; the Linux code then runs against fake_libsecret.c, also with ASan.
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/secrets_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
D=compiler/tests/secrets_plugin; SRC=$D/real_store.hua; S=hooah-test-$$
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); fail=0
trap '"$T/rs" $S delete >/dev/null 2>&1; rm -rf "$T"' EXIT
bad() { echo "FAIL secrets_plugin: $1"; fail=1; }
./hua.sh build "$SRC" -o "$T/rs" >"$T/build" 2>&1 || { bad "does not build: $(tail -5 "$T/build")"; exit 1; }

# 1 what goes into keyring.fake() does not reach the real store
"$T/rs" $S fence >"$T/fence" 2>&1
grep -qx 'fake: set' "$T/fence" && grep -Eq '^real: (joe: \[absent\] |NotAvailable: |Refused: )' "$T/fence" || bad "keyring.fake(): $(cat "$T/fence")"

# 2 the real store, each step in its own process
mkdir "$T/cwd"; cd "$T/cwd" || exit 2
"$T/rs" $S set >"$T/set" 2>&1
case $(cat "$T/set") in
  set)
    { cat "$T/set"; "$T/rs" $S get; "$T/rs" $S limits; "$T/rs" $S delete; "$T/rs" $S get; } >"$T/real" 2>&1
    cmp -s "$ROOT/$D/want_all.expected" "$T/real" || bad "the real store printed: $(cat "$T/real")"
    echo "note secrets_plugin: the real store works: set, get, limits, delete" ;;
  "NotAvailable: "*) echo "note secrets_plugin: $(cat "$T/set")" ;;
  "Refused: "*) echo "note secrets_plugin: the real store was NOT tested here: $(cat "$T/set")" ;;
  *) bad "the real store: $(cat "$T/set")" ;;
esac
# 3 whatever happened, no file was made instead of the store
[ -z "$(ls -A "$T/cwd")" ] || bad "files in the current folder: $(ls -A "$T/cwd")"
if [ "$(uname)" = Linux ]; then
  mkdir "$T/home"; HOME="$T/home" XDG_DATA_HOME="$T/home" XDG_CONFIG_HOME="$T/home" LD_LIBRARY_PATH= "$T/rs" $S each >"$T/each" 2>&1
  if grep -q '^NotAvailable' "$T/each"; then [ -z "$(ls -A "$T/home")" ] || bad "files in the home folder: $(ls -A "$T/home")"; fi
fi
cd "$ROOT" || exit 2

# 4 Linux: the libsecret code against the stand-in library, then the same with the sanitizers
CCB=$(command -v cc || command -v gcc || command -v clang)
if [ "$(uname)" = Linux ] && [ -n "$CCB" ]; then
  mkdir "$T/lib" "$T/old"
  "$CCB" -shared -fPIC -w "$D/fake_libsecret.c" -o "$T/lib/libsecret-1.so.0" || bad "fake_libsecret.c does not compile"
  printf 'int nothing;\n' >"$T/old.c"; "$CCB" -shared -fPIC "$T/old.c" -o "$T/old/libsecret-1.so.0"
  LK="Refused: the secret is there, but its keyring is locked"
  NS="NotAvailable: no Secret Service answers: The name org.freedesktop.secrets was not provided by any .service files"
  LE="Refused: the Secret Service said: locked"
  stub() {   # stub <program> <label>
    LD_LIBRARY_PATH="$T/lib" STUB=ok "$1" $S all >"$T/o" 2>"$T/e" || bad "$2: ok: exit code: $(head -12 "$T/e")"
    cmp -s "$D/want_all.expected" "$T/o" || bad "$2: ok printed: $(cat "$T/o" "$T/e")"
    for m in locked lockederr noservice; do
      case $m in
        locked) printf '%s\n' "set: Refused: the Secret Service did not store the secret (its keyring stayed locked)" "get: $LK" "delete: $LK" ;;
        lockederr) printf '%s\n' "set: $LE" "get: $LE" "delete: $LE" ;;
        noservice) printf '%s\n' "set: $NS" "get: $NS" "delete: $NS" ;;
      esac >"$T/w"
      LD_LIBRARY_PATH="$T/lib" STUB=$m "$1" $S each >"$T/o" 2>"$T/e" || bad "$2: $m: exit code: $(head -12 "$T/e")"
      cmp -s "$T/w" "$T/o" || bad "$2: $m printed: $(cat "$T/o" "$T/e")"
    done
    # a long message is cut between two characters, never inside one (e\303\251, euro, U+1F600 at every offset around the cut)
    for ch in '\303\251' '\342\202\254' '\360\237\230\200'; do
      for pad in '' x xx xxx; do
        m=$pad$(i=0; while [ $i -lt 200 ]; do printf "$ch"; i=$((i + 1)); done)
        LD_LIBRARY_PATH="$T/lib" STUB=long STUB_MSG="$m" "$1" $S each >"$T/o" 2>"$T/e" || bad "$2: long message: exit code: $(head -12 "$T/e")"
        [ "$(grep -c '^set: NotAvailable: no Secret Service answers: ' "$T/o")" = 1 ] && iconv -f utf-8 -t utf-8 "$T/o" >/dev/null 2>&1 || bad "$2: long message ($pad) printed: $(head -2 "$T/o" | cut -c1-80)"
      done
    done
    LD_LIBRARY_PATH="$T/old" "$1" $S each >"$T/o" 2>&1
    grep -q '^NotAvailable: .* older than 0.19$' "$T/o" || bad "$2: an old library: $(cat "$T/o")"
  }
  stub "$T/rs" "stand-in library"
  if printf 'int main(void){return 0;}' >"$T/s.c" && "$CCB" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null; then
    export ASAN_OPTIONS="$(sh tools/san_opts.sh "$T/s.out")"
    san() {   # san <build|test> <hua file> <name>
      bin/hua "$1" "$2" "$T/$3.c" >/dev/null 2>&1 && "$CCB" -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHUA_LEAK_CHECK -Icompiler/runtime -include "$T/$3.c.secrets.gen.h" "$T/$3.c" compiler/runtime/hua_rt.c plugins/secrets/native/shim.c -lm -ldl -o "$T/$3" 2>"$T/e" || { bad "sanitizer build of $2: $(head -3 "$T/e")"; return 1; }
    }
    san build "$SRC" rs_san && stub "$T/rs_san" "sanitizers"
    san test plugins/secrets/tests/all.hua unit && { "$T/unit" >"$T/o" 2>"$T/e" || bad "unit tests under the sanitizers: $(tail -2 "$T/o"; head -8 "$T/e")"; }
  else echo "note secrets_plugin: sanitizers not available here; skipped"; fi
fi

# 5 the symbol audit, and the shim for the Windows targets (compile only; macOS needs Apple's headers)
sh tools/plugin_audit.sh plugins/secrets --check >"$T/aud" 2>&1 || bad "symbol audit: $(cat "$T/aud")"
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  bin/hua build "$SRC" "$T/x.c" >/dev/null 2>&1
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-linux-musl aarch64-linux-gnu; do
    "$RZ" cc -target $tg -std=gnu11 -O1 -Wall -c -Icompiler/runtime -include "$T/x.c.secrets.gen.h" plugins/secrets/native/shim.c -o "$T/shim.o" >"$T/x.out" 2>&1 || bad "the shim does not compile for $tg: $(head -3 "$T/x.out")"
  done
else echo "note secrets_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
[ $fail -eq 0 ] && echo "ok   secrets_plugin"; exit $fail
