#!/bin/sh
# usage: sh tools/plugin_audit.sh <plugin folder> [--write|--check]
# The symbol audit of a native plugin (finish plan D2): compile each source of its `native` block to an object, list the symbols
# the object needs from outside (nm -u), and compare them with what the plugin's `needs` allow. A symbol outside the list (a socket
# in a plugin that did not ask for `net`, system() in one without `proc`, ...) is an error. --write (default) records the symbols in the
# plugin's audit file (native/AUDIT.txt); --check fails when that file is out of date. Windows twin: tools/plugin_audit.ps1 (UNTESTED-WIN).
ROOT=$(cd "$(dirname "$0")/.." && pwd)
ORIG_ARG1="$1"
P=$(cd "$1" && pwd) || exit 2; MODE=${2:---write}
[ -f "$P/plugin.json" ] || { echo "plugin_audit: no plugin.json in $P"; exit 2; }
NAME=$(basename "$P")
CC=${HUA_CC:-cc}; command -v "$CC" >/dev/null 2>&1 || CC=$(command -v cc || command -v gcc || command -v clang) || { echo "plugin_audit: no C compiler"; exit 2; }
command -v nm >/dev/null 2>&1 || { echo "plugin_audit: nm not found"; exit 2; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# the words inside the `needs` array, which may be `[]` or `["fs"]` on one line or spread over lines (it ends at the first line holding a `]`, the needs line itself included)
needs=$(awk '/"needs"/ {f=1} f {print} f && /\]/ {exit}' "$P/plugin.json" | sed 's/^.*"needs"//' | grep -o '"[a-z_]*"' | tr -d '"' | tr '\n' ' ')
# the list may be written over several lines
srcs=$(tr -d '\r\n' < "$P/plugin.json" | sed -n 's/.*"sources"[[:space:]]*:[[:space:]]*\[\([^]]*\)\].*/\1/p' | tr -d '"' | tr ',' ' ')
inc=$(sed -n 's/.*"include":\[\([^]]*\)\].*/\1/p' "$P/plugin.json" | tr -d '"' | tr ',' ' ')
defs=$(sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "$P/plugin.json" | tr -d '"' | tr ',' ' ')
[ -n "$srcs" ] || { echo "plugin_audit: $NAME has no native sources"; exit 2; }
LISTS="$ROOT/tools/plugin_audit.lists"
list_of() { awk -F'\t' -v n="$1" '$1==n {print $2}' "$LISTS"; }
allow=$(list_of base)
# ABI 2: the event and queue calls of hua_plugin.h, and with `"threads":true` the thread calls of the row `threads`
ABI=$(sed -n 's/.*"abi"[[:space:]]*:[[:space:]]*\([0-9]*\).*/\1/p' "$P/plugin.json" | head -1)
grep -q '"threads"[[:space:]]*:[[:space:]]*true' "$P/plugin.json" && allow="$allow $(list_of threads)"
for n in $needs; do allow="$allow $(list_of "$n")"; done
# native/AUDIT-EXTRA.txt (optional, pinned in files): <symbol><TAB><why>, one per line, for a symbol the plugin's needs do not cover but its library
# needs anyway (sqlite's file system layer asks the time and the environment). Each one is written into the audit file, so a reviewer reads the reason.
EXTRA="$P/native/AUDIT-EXTRA.txt"; extra=""
[ -f "$EXTRA" ] && extra=$(awk -F'\t' '/^#/ || NF<2 {next} {print $1}' "$EXTRA")
allow="$allow $extra"
# macOS puts one more underscore before every C name (___error is __error), and its libraries are built from other names than Linux's.
# The recorded file is Linux's, so on a Mac --check only holds every symbol to the allow list, and nothing is written.
host=$(uname -s)
if [ "$host" = Darwin ]; then strip='s/^_//'; else strip='s/^_\([^_]\)/\1/'; fi
[ "$host" = Darwin ] && [ "$MODE" != --check ] && { echo "plugin_audit: the recorded file is written on Linux, not on a Mac"; exit 2; }
: > "$T/syms"; : > "$T/defd"; i=0
for s in $srcs; do
  i=$((i+1))
  set -- -std=gnu11 -O1 -fno-stack-protector -D_FORTIFY_SOURCE=0 -w -c -I"$ROOT/compiler/runtime" -include "$ROOT/compiler/runtime/hua_plugin.h"
  [ "${ABI:-1}" = 2 ] && set -- "$@" -DHP_ABI=2
  for d in $inc; do set -- "$@" "-I$P/$d"; done
  for d in $defs; do set -- "$@" "-D$d"; done
  "$CC" "$@" "$P/$s" -o "$T/o$i.o" 2>"$T/err" || { echo "plugin_audit: $s does not compile:"; head -5 "$T/err"; exit 1; }
  nm -u "$T/o$i.o" | awk '{print $NF}' | sed "s/@.*//; $strip" >> "$T/syms"
  if [ $host = Darwin ]; then nm -U "$T/o$i.o"; else nm --defined-only "$T/o$i.o"; fi | awk 'NF>=3 {print $NF}' | sed "s/@.*//; $strip" >> "$T/defd"
done
# a symbol that one source of the plugin defines and another uses (the shim calling the library) is not an outside call
sort -u "$T/syms" > "$T/uniq0"; sort -u "$T/defd" > "$T/defd.s"
comm -23 "$T/uniq0" "$T/defd.s" > "$T/uniq"
: > "$T/bad"; : > "$T/rows"
while read -r s; do
  case $s in hp_window) case " $needs " in *" ui "*) ;; *) echo "$s" >> "$T/bad"; echo "$s	NOT ALLOWED" >> "$T/rows"; continue ;; esac ;; esac
  case $s in hp_*) echo "$s	host api" >> "$T/rows"; continue ;; esac
  ok=0; for a in $allow; do [ "$a" = "$s" ] && { ok=1; break; }; done
  if [ $ok = 1 ]; then echo "$s	allowed" >> "$T/rows"; else echo "$s" >> "$T/bad"; echo "$s	NOT ALLOWED" >> "$T/rows"; fi
done < "$T/uniq"
# names in the source text that only a plugin with that need may use (the rows `word:<need>`)
for n in $(sed -n 's/^word:\([a-z]*\)	.*/\1/p' "$LISTS"); do
  case " $needs " in *" $n "*) continue ;; esac
  for w in $(list_of "word:$n"); do
    for s in $srcs; do grep -Eq "(^|[^A-Za-z0-9_])$w([^A-Za-z0-9_]|\$)" "$P/$s" && echo "$w($n)" >> "$T/bad"; done
  done
done
if [ -s "$T/bad" ]; then
  echo "plugin_audit: $NAME needs [$needs] but its C code calls: $(tr '\n' ' ' < "$T/bad")"
  echo "  (declare the capability in plugin.json needs, or remove the call)"; exit 1
fi
{ echo "$NAME symbol audit: written by tools/plugin_audit.sh, do not edit by hand."
  echo "needs: $needs"; echo "sources: $srcs"
  if [ -n "$defs" ]; then echo "defines: $defs"; fi
  if [ -n "$extra" ]; then echo "allowed beyond needs (native/AUDIT-EXTRA.txt):"; awk -F'\t' '/^#/ || NF<2 {next} {print "  " $1 ": " $2}' "$EXTRA"; fi
  echo "undefined symbols, one per line:"; cut -f1 "$T/rows"; } > "$T/audit"
AUD=$(sed -n 's/.*"audit":"\([^"]*\)".*/\1/p' "$P/plugin.json"); [ -n "$AUD" ] || AUD=native/AUDIT.txt
case $MODE in
  --check) [ "$host" = Darwin ] && { echo "ok   plugin_audit $NAME (every symbol is allowed; the recorded list is Linux's and is not compared on a Mac)"; exit 0; }
    cmp -s "$T/audit" "$P/$AUD" && { echo "ok   plugin_audit $NAME"; exit 0; }; echo "plugin_audit: $P/$AUD is out of date (run: sh tools/plugin_audit.sh $ORIG_ARG1 --write, then tools/ship_plugins.sh)"; exit 1 ;;
  *) cp "$T/audit" "$P/$AUD"; echo "plugin_audit: $NAME ok, $(wc -l < "$T/uniq" | tr -d ' ') symbols recorded in $AUD" ;;
esac
