#!/bin/sh
# The sqlite plugin end to end (finish plan D3 / M6): a real disk through the path fence, the object cache and the cold build time, HUA_CC=cc,
# the bundled compiler, ASan/UBSan/LSan on Linux, the fake touching no file and no network (strace), the symbol audit, and a compile-only check
# for the Windows and macOS targets with the bundled zig cc (see tools/toolchain.sh). Unit tests: plugins/sqlite/tests/all.hua (run by run_manifest).
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/sqlite_plugin/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
SRC=compiler/tests/sqlite_plugin/real_disk.hua
FAKE=compiler/tests/sqlite_plugin/fake_only.hua
export HUA_PLUGIN_ROOT="$ROOT/plugins"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT; fail=0
bad() { echo "FAIL sqlite_plugin: $1"; fail=1; }
cat > "$T/want" <<'WANT'
persisted: 2000 Str("name 1999 ünï") Blob(Bytes(626c6f622030))
files after commit and close: app.db
read only reads: 2000
read only insert: ReadOnly
read only create: ReadOnly
read only open of a missing file: Io
files after read only use: app.db
outside, up: Denied
outside, absolute: Denied
outside, deep: Denied
attach with a full capability: Denied Sql Denied Sql Denied
attach of a new file: Denied Sql Denied Sql Denied
attach through a read-only folder: Denied Sql Denied Sql Denied
files after the attaches: app.db,box,secret.db
not a database: Corrupt
missing folder: Io
second connection while the first writes: Busy
second connection reads while the first writes: 2000
after commit the second sees: 2001
done
WANT
# run <binary or "hua.sh run"> in a new empty folder and compare
same() {   # same <output file> <label>
  grep -v "^compiled " "$1" > "$1.f"; cmp -s "$T/want" "$1.f" || { bad "$2 printed:"; cat "$1"; }
}
newdir() { d="$T/d$$.$1"; rm -rf "$d"; mkdir -p "$d"; echo "$d"; }
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.before"

# 1 the default compiler (the bundled zig cc when it is installed, else cc); this also compiles SQLite for the first time unless it is cached
D=$(newdir 1); s0=$(date +%s)
./hua.sh run "$SRC" -- "$D" 2>/dev/null > "$T/out1"; same "$T/out1" "default compiler"
echo "note sqlite_plugin: default compiler, build and run of real_disk: $(( $(date +%s) - s0 )) s (about the cold SQLite compile when it was not cached)"
# 2 HUA_CC=cc works too
if CCB=$(command -v cc || command -v gcc || command -v clang); then
  D=$(newdir 2); HUA_CC="$CCB" ./hua.sh run "$SRC" -- "$D" 2>/dev/null > "$T/out2"; same "$T/out2" "HUA_CC=$CCB"
else echo "note sqlite_plugin: no installed cc; HUA_CC check skipped"; CCB=""; fi
# 3 the object cache: SQLite is compiled once, the second build compiles none of it
if [ -n "$CCB" ]; then
  printf '#!/bin/sh\necho "$*" >> "%s/cclog"\nexec "%s" "$@"\n' "$T" "$CCB" > "$T/wrap"; chmod +x "$T/wrap"; : > "$T/cclog"
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b1" >/dev/null 2>&1 || bad "build with a logging compiler failed"
  n1=$(grep -c 'vendor/sqlite3.c' "$T/cclog")
  HUA_CC="$T/wrap" ./hua.sh build "$SRC" -o "$T/b2" >/dev/null 2>&1 || bad "second build failed"
  n2=$(grep -c 'vendor/sqlite3.c' "$T/cclog")
  [ "$n1" -le 1 ] || bad "the first build compiled SQLite $n1 times (want at most 1)"
  [ "$n2" = "$n1" ] || bad "the second build compiled SQLite again (cache miss: $n2 compiles in all)"
  grep 'vendor/sqlite3.c' "$T/cclog" | grep -q -- '-DSQLITE_OMIT_LOAD_EXTENSION=1' || [ "$n1" = 0 ] || bad "SQLite was compiled without SQLITE_OMIT_LOAD_EXTENSION"
  grep 'vendor/sqlite3.c' "$T/cclog" | grep -q -- '-DSQLITE_THREADSAFE=0' || [ "$n1" = 0 ] || bad "SQLite was compiled without SQLITE_THREADSAFE=0"
  D=$(newdir 3); "$T/b2" "$D" > "$T/out3" 2>/dev/null; same "$T/out3" "the cached build"
  echo "note sqlite_plugin: the program built with SQLite is $(wc -c < "$T/b2" | tr -d ' ') bytes"
fi
# 4 sanitizers: the unit tests and the real-disk program (Linux, needs an installed cc with the sanitizers)
if [ -n "$CCB" ] && printf 'int main(void){return 0;}' > "$T/s.c" && "$CCB" -fsanitize=address,undefined "$T/s.c" -o "$T/s.out" 2>/dev/null; then
  ASAN_OPTS=$(sh "$ROOT/tools/san_opts.sh" "$T/s.out")
  RT="$ROOT/compiler/runtime"; PL="$ROOT/plugins/sqlite"
  DEFS=$(sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "$PL/plugin.json" | tr -d '"' | tr ',' ' ')
  dargs=""; for d in $DEFS; do dargs="$dargs -D$d"; done
  # SQLite once, with the sanitizers (the shim and the generated C are rebuilt for each program)
  "$CCB" -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined $dargs -I"$PL/vendor" -c "$PL/vendor/sqlite3.c" -o "$T/sqlite3.san.o" 2>"$T/sq.err" || bad "SQLite does not compile with the sanitizers: $(head -3 "$T/sq.err")"
  san() {   # san <mode: build|test> <hua file> <name> <args...>
    mode=$1; file=$2; name=$3; shift 3
    "$ROOT/bin/hua" "$mode" "$file" "$T/$name.c" >/dev/null 2>&1 || { bad "the compiler rejected $file"; return; }
    "$CCB" -std=gnu11 -O1 -g -w -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHUA_LEAK_CHECK -I"$RT" -I"$PL/vendor" -include "$T/$name.c.sqlite.gen.h" "$T/$name.c" "$RT/hua_rt.c" "$PL/native/shim.c" "$T/sqlite3.san.o" -lm -o "$T/$name.bin" 2>"$T/$name.cc.err" || { bad "sanitizer build of $file failed: $(head -3 "$T/$name.cc.err")"; return; }
    ASAN_OPTIONS="$ASAN_OPTS" "$T/$name.bin" "$@" > "$T/$name.out" 2> "$T/$name.err"; rc=$?
    [ $rc -eq 0 ] || bad "$file under the sanitizers: exit $rc: $(head -8 "$T/$name.err")"
  }
  if [ -f "$T/sqlite3.san.o" ]; then
    D=$(newdir 4); san build "$SRC" real "$D"; same "$T/real.out" "real_disk under the sanitizers"
    san test plugins/sqlite/tests/all.hua unit
    grep -q ' passed, 0 failed' "$T/unit.out" || bad "sqlite tests under the sanitizers: $(tail -2 "$T/unit.out")"
  fi
else echo "note sqlite_plugin: sanitizers not available here; skipped"; fi
# 5 the fake touches no file and no network (Linux, strace)
if command -v strace >/dev/null 2>&1; then
  ./hua.sh build "$FAKE" -o "$T/fake" >/dev/null 2>&1 || bad "cannot build fake_only"
  mkdir "$T/emptycwd"; ( cd "$T/emptycwd" && strace -f -e trace=file,network -o "$T/strace.out" "$T/fake" > "$T/fake.out" 2>&1 )
  grep -q '^fake done' "$T/fake.out" || bad "fake_only printed: $(cat "$T/fake.out")"
  grep -E 'socket\(|connect\(' "$T/strace.out" > "$T/net.lines" && bad "the memory fake used the network: $(head -2 "$T/net.lines")"
  grep -E '(openat|open|creat|unlink|mkdir|rename|rmdir|mknod)\(' "$T/strace.out" | grep -v -E '/(lib|lib64|usr|etc/ld|etc/localtime|proc|sys|dev/(urandom|null|tty))|ENOENT' > "$T/files.lines"
  [ -s "$T/files.lines" ] && bad "the memory fake touched files: $(head -3 "$T/files.lines")"
  [ -z "$(ls -A "$T/emptycwd")" ] || bad "the memory fake left files in the current folder: $(ls "$T/emptycwd")"
else echo "note sqlite_plugin: strace not installed; the fake's no-files check skipped"; fi
# 5b files.within while a link on the way to the database is swapped: nothing may reach the folder outside (race.hua)
if ./hua.sh build compiler/tests/sqlite_plugin/race.hua -o "$T/race" >"$T/race.build" 2>&1; then
  W="$T/w"; mkdir -p "$W/in/real/sub" "$W/out/sub"; ln -s real "$W/in/d"; ln -s ../out "$W/in/l"
  ( cd "$W" && "$T/race" "$T/race" "${RACE_MS:-5000}" > "$T/race.out" 2>&1 )
  grep -qx 'race ran' "$T/race.out" || bad "the race did not run: $(head -5 "$T/race.out")"
  [ -z "$(ls -A "$W/out/sub")" ] || bad "the race put files outside the folder: $(ls -A "$W/out/sub" | tr '\n' ' ')"
else bad "race.hua does not build: $(head -3 "$T/race.build")"; fi
# 6 the symbol audit: sqlite's recorded audit is current
sh tools/plugin_audit.sh plugins/sqlite --check >"$T/aud" 2>&1 || bad "sqlite's symbol audit: $(cat "$T/aud")"
# 7 SQLite, the shim and the generated glue compile for the Windows and macOS targets (compile only: nothing is run; -O0 keeps it quick)
HUA_TOOLS="$ROOT/tools"; . "$HUA_TOOLS/toolchain.lib.sh"
if RZ=$(hua_tc_zig 2>/dev/null); then
  "$ROOT/bin/hua" build "$SRC" "$T/x.c" >/dev/null 2>&1 || bad "cannot generate C for the cross checks"
  DEFS=$(sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "$ROOT/plugins/sqlite/plugin.json" | tr -d '"' | tr ',' ' ')
  dargs=""; for d in $DEFS; do dargs="$dargs -D$d"; done
  for tg in x86_64-windows-gnu aarch64-windows-gnu x86_64-macos aarch64-macos x86_64-linux-musl aarch64-linux-musl; do
    "$RZ" cc -target $tg -std=gnu11 -O0 -w -c $dargs -I"$ROOT/plugins/sqlite/vendor" "$ROOT/plugins/sqlite/vendor/sqlite3.c" -o "$T/sq.o" >"$T/x.out" 2>&1 || bad "SQLite does not compile for $tg: $(head -3 "$T/x.out")"
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" -I"$ROOT/plugins/sqlite/vendor" -include "$T/x.c.sqlite.gen.h" "$ROOT/plugins/sqlite/native/shim.c" -o "$T/shim.o" >"$T/x.out" 2>&1 || bad "the shim does not compile for $tg: $(head -3 "$T/x.out")"
    "$RZ" cc -target $tg -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" "$T/x.c" -o "$T/x.o" >"$T/x.out" 2>&1 || bad "the generated C does not compile for $tg: $(head -3 "$T/x.out")"
  done
else echo "note sqlite_plugin: the bundled compiler is not installed (hua toolchain); cross-target compile checks skipped"; fi
# the work this script made in the shared cache goes away again
ls "$ROOT/build/plug" 2>/dev/null | sort > "$T/plug.after"
comm -13 "$T/plug.before" "$T/plug.after" | while read -r d; do rm -rf "$ROOT/build/plug/$d"; done
[ $fail -eq 0 ] && echo "ok   sqlite_plugin"; exit $fail
