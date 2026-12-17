#!/bin/sh
# Prints the `hua fm --brief` text of every chunk of docs/FM.md (by --topic) and of a few programs, separated by `#### name` lines.
# compiler/tests/fm_loader/brief.golden holds the text the compiler printed before the brief lines moved into docs/FM.md (B6); run.sh compares.
# usage: sh brief_dump.sh <root of a Hooah tree>      (the tree's bin/hua and docs/FM.md are used)
R=$1; H=$R/bin/hua; D=$R/compiler/tests/fm_loader
echo "#### brief"; "$H" fm --brief
for c in $(sed -n 's/^<!-- chunk: \(.*\) -->$/\1/p' "$R/docs/FM.md"); do
  [ "$c" = tools ] && continue
  echo "#### topic $c"; "$H" fm --brief --topic "$c"
done
for f in core_only local_bits math_only sys_files_only proc_only fstring_method; do
  echo "#### file $f"; env -u HUA_FM_FULL HUA_PLUGIN_ROOT="$R/plugins" "$H" fm "$D/$f.hua" --brief
done
echo "#### file filetool"; env -u HUA_FM_FULL HUA_PLUGIN_ROOT="$R/plugins" "$H" fm "$R/examples/reference/01-filetool/filetool.hua" --brief
