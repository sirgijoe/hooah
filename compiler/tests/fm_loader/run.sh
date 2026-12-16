#!/bin/sh
# `hua fm` loader checks (S16a): the manual a program gets is Core plus only the chunks it needs (docs/FM.md `<!-- chunk: name -->`).
# usage: sh compiler/tests/fm_loader/run.sh        (HUA_BIN=<hua> checks another compiler; the evidence runs use the pre-S16a one)
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
H=${HUA_BIN:-$ROOT/bin/hua}; D=compiler/tests/fm_loader
T=$(mktemp -d "${TMPDIR:-/tmp}/fmloader.XXXXXX"); trap 'rm -rf "$T"' EXIT
bad=0; n=0
fm() { env -u HUA_FM_FULL HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm "$1" 2>&1; }
has()   { n=$((n+1)); fm "$D/$1.hua" >"$T/o"; grep -Fq -- "$2" "$T/o" || { echo "FAIL $1: manual lacks: $2"; bad=1; }; }
lacks() { n=$((n+1)); fm "$D/$1.hua" >"$T/o"; grep -Fq -- "$2" "$T/o" && { echo "FAIL $1: manual has: $2"; bad=1; }; }
under() { n=$((n+1)); sz=$(fm "$D/$1.hua" | wc -c); [ "$sz" -le "$2" ] || { echo "FAIL $1: manual is $sz bytes, limit $2"; bad=1; }; }

# a local variable (cron.hua: `bits`), a parameter, a loop variable and a pattern binder named like a module are not that module
lacks local_bits '## FM Capabilities'
under local_bits 7500
lacks local_module_names '## FM Capabilities'
lacks local_module_names '- `hash`:'
lacks local_module_names '- `json`:'
# f-string contents are read
has fstring_method 'Text helpers'
has fstring_module '- `math` (`use math`)'
# only the chunk of the module / capability used
has math_only '- `math` (`use math`)'
lacks math_only '- `json`:'
lacks math_only '- `http`:'
lacks math_only '- `proc`:'
has sys_files_only '- `fs`:'
lacks sys_files_only '- `http`:'
lacks sys_files_only '- `proc`:'
lacks sys_files_only '`ui.Ui` methods'
lacks sys_files_only '- `regex`:'
has sys_files_only 'never replaces'
# the gotchas that cost real time stay in the chunk that a program using them loads
has proc_only 'run_args(program, [args], timeout_ms)'
lacks proc_only '- `http`:'
# Core: small, and carries the rules that are risky to omit
under core_only 7168
lacks core_only '## FM Data & Choice'
lacks core_only '## FM Capabilities'
has core_only 'Rounding ties go away from zero'
has core_only 'the end is excluded'
has core_only 'must end in `Pass(value)` or `Fail(e)`'
has core_only 'the NAME of a one-parameter rule'
has core_only 'run left to right'
# the old way and the whole manual stay reachable
n=$((n+1)); HUA_FM_FULL=1 "$H" fm "$D/local_bits.hua" >"$T/o" 2>&1; grep -Fq '## FM Capabilities' "$T/o" || { echo "FAIL HUA_FM_FULL=1 does not load the whole volumes"; bad=1; }
n=$((n+1)); HUA_FM_FULL=all "$H" fm "$D/core_only.hua" >"$T/o" 2>&1; grep -Fq '`hua toolchain`' "$T/o" && grep -Fq 'Native plugins' "$T/o" || { echo "FAIL HUA_FM_FULL=all does not print the whole manual"; bad=1; }
n=$((n+1)); grep -q 'chunk:' "$T/o" && { echo "FAIL marker lines are printed"; bad=1; }
# every chunk marker in docs/FM.md is a name the loader knows (tools and history are never loaded by themselves)
for c in $(sed -n 's/^<!-- chunk: \(.*\) -->$/\1/p' docs/FM.md); do
  n=$((n+1)); case "$c" in tools|history|core) continue ;; esac
  grep -Fq "\"$c\"" compiler/src/devtools.hua || { echo "FAIL chunk '$c' of docs/FM.md is not named in compiler/src/devtools.hua"; bad=1; }
done
# Stage 1 (A1/A2): fm --brief, fm --topic, fm <file> --brief, outline --project, impact
n=$((n+1)); sz_brief=$("$H" fm --brief 2>&1 | wc -c); [ "$sz_brief" -le 2200 ] || { echo "FAIL fm --brief is $sz_brief bytes, limit 2200"; bad=1; }
n=$((n+1)); "$H" fm --topic fs,json >"$T/tp" 2>&1; grep -Fq -- '- `fs`:' "$T/tp" && grep -Fq -- '- `json`:' "$T/tp" && ! grep -Fq -- '- `http`:' "$T/tp" || { echo "FAIL fm --topic fs,json mismatch"; bad=1; }
n=$((n+1)); sz_fb=$(HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm examples/reference/01-filetool/filetool.hua --brief 2>&1 | wc -c); [ "$sz_fb" -le 6000 ] || { echo "FAIL fm filetool.hua --brief is $sz_fb bytes, limit 6000"; bad=1; }
n=$((n+1)); "$H" outline compiler/tests/multi_app.hua --project >"$T/op" 2>&1; grep -Fq '=== multi_core ===' "$T/op" && grep -Fq 'rule score(t Task) Int' "$T/op" || { echo "FAIL outline --project"; bad=1; }
n=$((n+1)); "$H" impact compiler/tests/multi_app.hua score >"$T/im" 2>&1; grep -Fq 'DEF multi_core:' "$T/im" && grep -Fq 'REF entry:' "$T/im" || { echo "FAIL impact score"; bad=1; }
# Stage 2 (A3/A4): context and atomic patch
n=$((n+1)); "$H" context examples/reference/01-filetool/filetool.hua walk --no-core >"$T/cx" 2>&1; grep -Fq '=== rule walk' "$T/cx" && [ "$(wc -c < "$T/cx")" -le 3000 ] || { echo "FAIL context walk"; bad=1; }
cp compiler/tests/hello_basic.hua "$T/p.hua"
cat > "$T/b_bad.hua" <<'EOF'
rule greet(name Text) Text fails Text
    "hi"
end
EOF
n=$((n+1)); ! "$H" patch "$T/p.hua" greet --body-file "$T/b_bad.hua" --no-test >"$T/po" 2>&1 && cmp -s "$T/p.hua" compiler/tests/hello_basic.hua && grep -Fq 'hint:' "$T/po" || { echo "FAIL patch atomic reject"; bad=1; }
echo "fm_loader: $n checks, $([ $bad -eq 0 ] && echo 0 || echo some) failed"
[ $bad -eq 0 ]
