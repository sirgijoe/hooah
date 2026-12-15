#!/bin/sh
# usage: sh tools/plugin_audit.sh <plugin folder> [--write|--check]
# The symbol audit of a native plugin (finish plan D2): compile each source of its `native` block to an object, list the symbols
# the object needs from outside (nm -u), and compare them with what the plugin's `needs` allow. A symbol outside the list (a socket
# in a plugin that did not ask for `net`, system() in one without `proc`, ...) is an error. --write (default) records the symbols in the
# plugin's audit file (native/AUDIT.txt); --check fails when that file is out of date. Windows twin: tools/plugin_audit.ps1 (UNTESTED-WIN).
ROOT=$(cd "$(dirname "$0")/.." && pwd)
P=$(cd "$1" && pwd) || exit 2; MODE=${2:---write}
[ -f "$P/plugin.json" ] || { echo "plugin_audit: no plugin.json in $P"; exit 2; }
NAME=$(basename "$P")
CC=${HUA_CC:-cc}; command -v "$CC" >/dev/null 2>&1 || CC=$(command -v cc || command -v gcc || command -v clang) || { echo "plugin_audit: no C compiler"; exit 2; }
command -v nm >/dev/null 2>&1 || { echo "plugin_audit: nm not found"; exit 2; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
# the words inside the `needs` array, which may be `[]` or `["fs"]` on one line or spread over lines (it ends at the first line holding a `]`, the needs line itself included)
needs=$(awk '/"needs"/ {f=1} f {print} f && /\]/ {exit}' "$P/plugin.json" | sed 's/^.*"needs"//' | grep -o '"[a-z_]*"' | tr -d '"' | tr '\n' ' ')
srcs=$(sed -n 's/.*"sources":\[\([^]]*\)\].*/\1/p' "$P/plugin.json" | tr -d '"' | tr ',' ' ')
inc=$(sed -n 's/.*"include":\[\([^]]*\)\].*/\1/p' "$P/plugin.json" | tr -d '"' | tr ',' ' ')
defs=$(sed -n 's/.*"defines":\[\([^]]*\)\].*/\1/p' "$P/plugin.json" | tr -d '"' | tr ',' ' ')
[ -n "$srcs" ] || { echo "plugin_audit: $NAME has no native sources"; exit 2; }
LISTS="$ROOT/tools/plugin_audit.lists"
list_of() { awk -F'\t' -v n="$1" '$1==n {print $2}' "$LISTS"; }
allow=$(list_of base)
for n in $needs; do allow="$allow $(list_of "$n")"; done
inc_args=""; for d in $inc; do inc_args="$inc_args -I$P/$d"; done
for d in $defs; do inc_args="$inc_args -D$d"; done   # the plugin is audited as it is built: with its defines
# native/AUDIT-EXTRA.txt (optional, pinned in files): <symbol><TAB><why>, one per line, for a symbol the plugin's needs do not cover but its library
# needs anyway (sqlite's file system layer asks the time and the environment). Each one is written into the audit file, so a reviewer reads the reason.
EXTRA="$P/native/AUDIT-EXTRA.txt"; extra=""
[ -f "$EXTRA" ] && extra=$(awk -F'\t' '/^#/ || NF<2 {next} {print $1}' "$EXTRA")
allow="$allow $extra"
: > "$T/syms"; : > "$T/defd"; i=0
for s in $srcs; do
  i=$((i+1))
  "$CC" -std=gnu11 -O1 -w -c -I"$ROOT/compiler/runtime" -include "$ROOT/compiler/runtime/hua_plugin.h" $inc_args "$P/$s" -o "$T/o$i.o" 2>"$T/err" || { echo "plugin_audit: $s does not compile:"; head -5 "$T/err"; exit 1; }
  nm -u "$T/o$i.o" | awk '{print $NF}' | sed 's/@.*//; s/^_\([^_]\)/\1/' >> "$T/syms"
  nm --defined-only "$T/o$i.o" | awk 'NF>=3 {print $NF}' | sed 's/@.*//; s/^_\([^_]\)/\1/' >> "$T/defd"
done
# a symbol that one source of the plugin defines and another uses (the shim calling the library) is not an outside call
sort -u "$T/syms" > "$T/uniq0"; sort -u "$T/defd" > "$T/defd.s"
comm -23 "$T/uniq0" "$T/defd.s" > "$T/uniq"
: > "$T/bad"; : > "$T/rows"
while read -r s; do
  case $s in hp_*) echo "$s	host api" >> "$T/rows"; continue ;; esac
  ok=0; for a in $allow; do [ "$a" = "$s" ] && { ok=1; break; }; done
  if [ $ok = 1 ]; then echo "$s	allowed" >> "$T/rows"; else echo "$s" >> "$T/bad"; echo "$s	NOT ALLOWED" >> "$T/rows"; fi
done < "$T/uniq"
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
  --check) cmp -s "$T/audit" "$P/$AUD" && { echo "ok   plugin_audit $NAME"; exit 0; }; echo "plugin_audit: $P/$AUD is out of date (run: sh tools/plugin_audit.sh $1 --write, then tools/ship_plugins.sh)"; exit 1 ;;
  *) cp "$T/audit" "$P/$AUD"; echo "plugin_audit: $NAME ok, $(wc -l < "$T/uniq" | tr -d ' ') symbols recorded in $AUD" ;;
esac
