#!/bin/sh
# dialogs_posix.sh: checks the Linux/macOS dialog code without a screen, by putting stub programs called zenity and
# kdialog on PATH. The stubs write their arguments to a log and answer from environment variables, so the test sees
# the exact command line the runtime builds and how it reads the answer. Run from the repo root:
#   sh compiler/tests/dialogs_posix.sh        (needs bin/hua from ./bootstrap.sh and a C compiler; prints "dialogs_posix ok"; HUA_CFLAGS="-fsanitize=address,undefined -DHUA_LEAK_CHECK" adds the sanitizers)
# macOS: the osascript branch is chosen by the runtime itself and cannot be stubbed on Linux; see the Mac step in the plan note.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/zen" "$T/kde" "$T/empty"
for tool in zenity kdialog; do
  d=zen; [ $tool = kdialog ] && d=kde
  cat > "$T/$d/$tool" <<'STUB'
#!/bin/sh
printf '%s' "$(basename "$0")" >> "$STUB_LOG"
for a in "$@"; do printf ' <%s>' "$a" >> "$STUB_LOG"; done
echo >> "$STUB_LOG"
[ -n "$STUB_OUT" ] && printf '%b' "$STUB_OUT"
exit ${STUB_RC:-0}
STUB
  chmod +x "$T/$d/$tool"
done
"$ROOT/bin/hua" build "$ROOT/compiler/tests/dialogs_posix_probe.hua" "$T/p.c" >/dev/null
cc -std=gnu11 -O1 -w $HUA_CFLAGS -I"$ROOT/compiler/runtime" "$T/p.c" "$ROOT/compiler/runtime/hua_rt.c" -lm -o "$T/probe"
bad=0
check() { # name, expected line, actual line
  if [ "$2" != "$3" ]; then echo "WRONG $1"; echo "  want: $2"; echo "  got:  $3"; bad=1; fi
}
run() { STUB_LOG="$T/log" "$T/probe"; }

# 1. zenity, a screen, answers with paths
: > "$T/log"
got=$(PATH="$T/zen:/usr/bin:/bin" DISPLAY=:0 STUB_OUT='/x/a b.png\n/x/c.png\n' run)
check "zenity answers" "available=true|open=/x/a b.png|many=2:/x/a b.png,/x/c.png|save=/x/a b.png|folder=/x/a b.png" "$got"
grep -qF 'zenity <--file-selection> <--title=Pick "one" é> <--file-filter=Files (png, JPG) | *.png *.PNG *.JPG> <--file-filter=All files | *>' "$T/log" || { echo "WRONG zenity open line"; cat "$T/log"; bad=1; }
grep -qF '<--multiple> <--separator=' "$T/log" || { echo "WRONG zenity multiple line"; bad=1; }
grep -qF '<--save> <--confirm-overwrite> <--filename=my notes.txt>' "$T/log" || { echo "WRONG zenity save line"; bad=1; }
grep -qF '<--directory>' "$T/log" || { echo "WRONG zenity folder line"; bad=1; }

# 2. a folder answer loses its trailing slash; a cancel (exit 1, no output) is Absent / empty
got=$(PATH="$T/zen:/usr/bin:/bin" DISPLAY=:0 STUB_OUT='/x/dir/\n' run)
check "folder slash" "available=true|open=/x/dir/|many=1:/x/dir/|save=/x/dir/|folder=/x/dir" "$got"
got=$(PATH="$T/zen:/usr/bin:/bin" DISPLAY=:0 STUB_RC=1 run)
check "zenity cancel" "available=true|open=cancelled|many=0:|save=cancelled|folder=cancelled" "$got"

# 3. kdialog only (Wayland screen)
: > "$T/log"
got=$(PATH="$T/kde:/usr/bin:/bin" WAYLAND_DISPLAY=wayland-0 STUB_OUT='/y/one.png\n' run)
check "kdialog answers" "available=true|open=/y/one.png|many=1:/y/one.png|save=/y/one.png|folder=/y/one.png" "$got"
grep -qF 'kdialog <--title> <Pick "one" é> <--getopenfilename> <.> <*.png *.PNG *.JPG|Files (png, JPG)
*|All files>' "$T/log" || { echo "WRONG kdialog open line"; cat "$T/log"; bad=1; }
grep -qF 'kdialog <--title> <Save as> <--getsavefilename> <./my notes.txt> <*|All files>' "$T/log" || { echo "WRONG kdialog save line"; bad=1; }
grep -qF '<--getexistingdirectory> <.>' "$T/log" || { echo "WRONG kdialog folder line"; bad=1; }
grep -qF '<--multiple> <--separate-output> <--getopenfilename>' "$T/log" || { echo "WRONG kdialog multiple line"; bad=1; }

# 4. no helper, or no screen: unavailable, everything cancelled, the helper never started
: > "$T/log"
got=$(PATH="$T/empty" DISPLAY=:0 run)
check "no helper" "available=false|open=cancelled|many=0:|save=cancelled|folder=cancelled" "$got"
got=$(env -u DISPLAY -u WAYLAND_DISPLAY PATH="$T/zen:/usr/bin:/bin" STUB_LOG="$T/log" "$T/probe")
check "no screen" "available=false|open=cancelled|many=0:|save=cancelled|folder=cancelled" "$got"
[ ! -s "$T/log" ] || { echo "WRONG a helper was started without a screen"; bad=1; }

[ $bad = 0 ] && echo "dialogs_posix ok"
exit $bad
