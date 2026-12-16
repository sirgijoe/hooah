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
has core_only 'Pass(value)'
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
n=$((n+1)); "$H" context examples/reference/01-filetool/filetool.hua walk --no-core >"$T/cx" 2>&1; grep -Fq '=== uses ===' "$T/cx" && grep -Fq 'use flags' "$T/cx" && grep -Fq '=== rule walk' "$T/cx" && [ "$(wc -c < "$T/cx")" -le 3000 ] || { echo "FAIL context walk"; bad=1; }
n=$((n+1)); "$H" context compiler/tests/multi_core.hua score --entry compiler/tests/multi_app.hua --no-core >"$T/cxm" 2>&1; grep -Fq '=== callers ===' "$T/cxm" && grep -Fq '// entry:' "$T/cxm" || { echo "FAIL context --entry cross-module callers"; bad=1; }
cp compiler/tests/hello_basic.hua "$T/p.hua"
cat > "$T/b_bad.hua" <<'EOF'
rule greet(name Text) Text
    if name == ""
        "anon"
end
EOF
n=$((n+1)); ! "$H" patch "$T/p.hua" greet --body-file "$T/b_bad.hua" --add --no-test >"$T/po" 2>&1 && cmp -s "$T/p.hua" compiler/tests/hello_basic.hua && grep -Fq 'hint:' "$T/po" || { echo "FAIL patch atomic reject"; bad=1; }
# Patch data/choice + batch refactor (solves single-item refactor deadlock) + rename guard + differential boundary diff
cat > "$T/ref.hua" <<'EOF'
data Item
    price Int
end

>> total(Item(10)) == 10
rule total(it Item) Int
    it.price
end
EOF
cat > "$T/rename_bad.hua" <<'EOF'
rule other_name(it Item) Int
    it.price
end
EOF
n=$((n+1)); ! "$H" patch "$T/ref.hua" total --body-file "$T/rename_bad.hua" --no-test >"$T/rn" 2>&1 && grep -Fq 'does not declare' "$T/rn" || { echo "FAIL patch rename guard"; bad=1; }
cat > "$T/batch.json" <<EOF
{"edits":[
  {"target":"Item","body":"data Item\n    price Int\n    tax Int\nend"},
  {"target":"total","body":">> total(Item(10, 2)) == 12\nrule total(it Item) Int\n    it.price + it.tax\nend"}
]}
EOF
n=$((n+1)); sh "$ROOT/hua.sh" patch "$T/ref.hua" --batch "$T/batch.json" >"$T/bo" 2>&1 && grep -Fq 'OK: patched batch' "$T/bo" && grep -Fq 'tax Int' "$T/ref.hua" || { echo "FAIL patch --batch data+rule refactor"; bad=1; }
cat > "$T/diff_new.hua" <<'EOF'
>> total(Item(10, 2)) == 12
rule total(it Item) Int
    if it.price == 0
        return 99
    end
    it.price + it.tax
end
EOF
n=$((n+1)); sh "$ROOT/hua.sh" patch "$T/ref.hua" total --body-file "$T/diff_new.hua" >"$T/do" 2>&1 && grep -Fq 'diff total:' "$T/do" && grep -Fq 'changed total(' "$T/do" || { echo "FAIL patch differential boundary diff"; bad=1; }
# Opus audit regressions:
# 1. Explicit Pass/Fail when ok == err type under both HUA_TYPED=1 and HUA_TYPED=0
n=$((n+1)); HUA_TYPED=1 sh "$ROOT/hua.sh" test compiler/tests/fails_explicit_same_ty.hua >"$T/ft1" 2>&1 && HUA_TYPED=0 sh "$ROOT/hua.sh" test compiler/tests/fails_explicit_same_ty.hua >"$T/ft0" 2>&1 || { echo "FAIL fails_explicit_same_ty typed/untyped"; bad=1; }
# 2. hua patch preserves attached >> tests when replacement omits them, and refuses when test count drops
cat > "$T/keep_tests.hua" <<'EOF'
>> add1(2) == 3
>> add1(0) == 1
rule add1(x Int) Int
    x + 1
end
EOF
cat > "$T/keep_body.hua" <<'EOF'
rule add1(x Int) Int
    1 + x
end
EOF
n=$((n+1)); sh "$ROOT/hua.sh" patch "$T/keep_tests.hua" add1 --body-file "$T/keep_body.hua" >"$T/kt" 2>&1 && grep -Fq '2 examples: 2 passed' "$T/kt" && grep -Fq '>> add1(2) == 3' "$T/keep_tests.hua" || { echo "FAIL patch preserve attached tests: $(cat "$T/kt")"; bad=1; }
cat > "$T/drop_body.hua" <<'EOF'
>> add1(2) == 3
rule add1(x Int) Int
    1 + x
end
EOF
n=$((n+1)); ! sh "$ROOT/hua.sh" patch "$T/keep_tests.hua" add1 --body-file "$T/drop_body.hua" >"$T/dt" 2>&1 && grep -Fq 'reduce test count' "$T/dt" || { echo "FAIL patch refuse test count drop"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" patch "$T/keep_tests.hua" add1 --body-file "$T/drop_body.hua" --allow-fewer-tests >"$T/dt2" 2>&1 && grep -Fq '1 examples: 1 passed' "$T/dt2" || { echo "FAIL patch --allow-fewer-tests override"; bad=1; }
# 3. hua patch refuses patching a file outside the --entry bundle (and same-stem collision in another folder)
mkdir -p "$T/other"
cat > "$T/other/multi_core.hua" <<'EOF'
rule score(x Int) Int
    x
end
EOF
cat > "$T/other_body.hua" <<'EOF'
rule score(x Int) Int
    x + 99
end
EOF
n=$((n+1)); ! "$H" patch "$T/other/multi_core.hua" score --body-file "$T/other_body.hua" --entry compiler/tests/multi_app.hua --no-test >"$T/ob" 2>&1 && grep -Fq 'not a loaded module' "$T/ob" && ! grep -Fq '99' "$T/other/multi_core.hua" || { echo "FAIL patch outside bundle check"; bad=1; }
# 4. hua patch --root confinement
n=$((n+1)); ! "$H" patch "$T/keep_tests.hua" add1 --body-file "$T/keep_body.hua" --root "$T/other" --no-test >"$T/rc" 2>&1 && grep -Fq 'outside allowed root' "$T/rc" || { echo "FAIL patch --root confinement"; bad=1; }
# 5. MCP server --root confinement (refuses /etc/hostname and out-of-root patch)
if command -v python3 >/dev/null 2>&1; then
  n=$((n+1)); printf '%s\n%s\n' \
    '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_outline","arguments":{"file":"/etc/hostname"}}}' \
    '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"/tmp/outside.hua","target":"x","body":"rule x() Int\\n    1\\nend","no_test":true}}}' \
    | python3 "$ROOT/tools/hua_mcp/server.py" --root "$T/other" >"$T/mcp.out" 2>&1 && grep -Fq 'outside workspace root' "$T/mcp.out" && [ "$(grep -c '"isError": true' "$T/mcp.out")" -eq 2 ] || { echo "FAIL MCP --root confinement: $(cat "$T/mcp.out")"; bad=1; }
fi
# 6. Fuzzer: valid loop (sum_to) passes, recursion (fib) fails fast via R815, infinite loop fails fast via R815, real overflow (sq) fails via R801, plain test times out
cat > "$T/sum_only.hua" <<'EOF'
>> sum_to(0) == 0
>> sum_to(10) == 55
rule sum_to(n Int) Int
    if n <= 0
        return 0
    end
    acc = 0
    each i from 1..(n + 1)
        acc += i
    end
    acc
end
EOF
n=$((n+1)); sh "$ROOT/hua.sh" test --fuzz "$T/sum_only.hua" >"$T/so" 2>&1 && grep -Fq '2 examples: 2 passed' "$T/so" && grep -Fq '0 failed' "$T/so" || { echo "FAIL fuzzer valid loop sum_to: $(cat "$T/so")"; bad=1; }
n=$((n+1)); ! sh "$ROOT/hua.sh" test --fuzz compiler/tests/fuzz_recursion_loop.hua >"$T/fr" 2>&1 && grep -Fq 'FAIL fuzz fib(' "$T/fr" && grep -Fq 'R815' "$T/fr" || { echo "FAIL fuzzer recursion R815 fail: $(cat "$T/fr")"; bad=1; }
cat > "$T/infloop.hua" <<'EOF'
>> evens(4) == 0
rule evens(n Int) Int
    x = n
    while x != 0
        x -= 2
    end
    x
end
EOF
n=$((n+1)); ! sh "$ROOT/hua.sh" test --fuzz "$T/infloop.hua" >"$T/il" 2>&1 && grep -Fq 'FAIL fuzz evens(' "$T/il" && grep -Fq 'R815' "$T/il" || { echo "FAIL fuzzer infinite loop R815 fail: $(cat "$T/il")"; bad=1; }
cat > "$T/plain_hang.hua" <<'EOF'
>> spin() == 0
rule spin() Int
    x = 1
    while x > 0
        x = 1
    end
    0
end
EOF
n=$((n+1)); HUA_TEST_TIMEOUT=2 sh "$ROOT/hua.sh" test "$T/plain_hang.hua" >"$T/ph" 2>&1; ph_rc=$?; [ "$ph_rc" -eq 124 ] || { echo "FAIL plain hua test timeout (rc=$ph_rc)"; bad=1; }
cat > "$T/ovf.hua" <<'EOF'
>> sq(3) == 9
rule sq(x Int) Int
    x * x
end
EOF
n=$((n+1)); ! sh "$ROOT/hua.sh" test --fuzz "$T/ovf.hua" >"$T/ov" 2>&1 && grep -Fq 'FAIL fuzz sq(' "$T/ov" && grep -Fq 'R801' "$T/ov" || { echo "FAIL fuzzer overflow catch: $(cat "$T/ov")"; bad=1; }
# 6b. --allow-slow: naive fib (slow recursion) is refused by patch without the flag and accepted with it; a real infinite loop still fails with it
printf '>> inc(1) == 2\nrule inc(n Int) Int\n    n + 1\nend\n' > "$T/slow_base.hua"
cat > "$T/fib_body.hua" <<'EOF'
rule fib(n Int) Int
    if n < 2
        return n
    end
    fib(n - 1) + fib(n - 2)
end
EOF
cp "$T/slow_base.hua" "$T/slow_a.hua"
n=$((n+1)); ! sh "$ROOT/hua.sh" patch "$T/slow_a.hua" fib --add --body-file "$T/fib_body.hua" >"$T/sa" 2>&1 && grep -Fq 'R815' "$T/sa" && cmp -s "$T/slow_a.hua" "$T/slow_base.hua" || { echo "FAIL allow-slow: naive fib patch not refused without flag: $(cat "$T/sa")"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" patch "$T/slow_a.hua" fib --add --body-file "$T/fib_body.hua" --allow-slow >"$T/sb" 2>&1 && grep -Fq 'OK: patched' "$T/sb" && grep -Fq 'WARN fuzz fib(' "$T/sb" && grep -Fq 'rule fib' "$T/slow_a.hua" || { echo "FAIL allow-slow: naive fib patch not accepted with flag: $(cat "$T/sb")"; bad=1; }
n=$((n+1)); ! sh "$ROOT/hua.sh" test --fuzz "$T/infloop.hua" --allow-slow >"$T/sc" 2>&1 && grep -Fq 'FAIL fuzz evens(' "$T/sc" || { echo "FAIL allow-slow: infinite loop must still fail: $(cat "$T/sc")"; bad=1; }
n=$((n+1)); HUA_FUZZ_ALLOW_SLOW=1 sh "$ROOT/hua.sh" test --fuzz "$T/infloop.hua" >"$T/sc2" 2>&1; [ $? -ne 0 ] && grep -Fq 'FAIL fuzz evens(' "$T/sc2" || { echo "FAIL allow-slow: infinite loop must still fail with env: $(cat "$T/sc2")"; bad=1; }
# flag before and after the file name
n=$((n+1)); sh "$ROOT/hua.sh" test --allow-slow --fuzz compiler/tests/fuzz_recursion_loop.hua >"$T/sd" 2>&1 && grep -Fq 'WARN fuzz fib(' "$T/sd" && ! grep -Fq 'FAIL' "$T/sd" || { echo "FAIL allow-slow before --fuzz: $(cat "$T/sd")"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" test --fuzz compiler/tests/fuzz_recursion_loop.hua --allow-slow >"$T/se" 2>&1 && grep -Fq 'WARN fuzz fib(' "$T/se" || { echo "FAIL allow-slow after file name: $(cat "$T/se")"; bad=1; }
n=$((n+1)); cp "$T/slow_base.hua" "$T/slow_f.hua"; sh "$ROOT/hua.sh" patch --allow-slow "$T/slow_f.hua" fib --add --body-file "$T/fib_body.hua" >"$T/sf" 2>&1 && grep -Fq 'rule fib' "$T/slow_f.hua" || { echo "FAIL allow-slow before patch file: $(cat "$T/sf")"; bad=1; }
# MCP allow_slow:true
if command -v python3 >/dev/null 2>&1; then
  cp "$T/slow_base.hua" "$T/slow_m.hua"; cp "$T/slow_base.hua" "$T/slow_m2.hua"
  BODY_JSON='rule fib(n Int) Int\n    if n < 2\n        return n\n    end\n    fib(n - 1) + fib(n - 2)\nend'
  n=$((n+1)); printf '%s\n' "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$T/slow_m.hua\",\"target\":\"fib\",\"add\":true,\"body\":\"$BODY_JSON\"}}}" | python3 "$ROOT/tools/hua_mcp/server.py" --root "$T" >"$T/m1.out" 2>&1; ! grep -Fq 'rule fib' "$T/slow_m.hua" && grep -Fq '"isError": true' "$T/m1.out" || { echo "FAIL MCP patch without allow_slow must refuse: $(cat "$T/m1.out")"; bad=1; }
  n=$((n+1)); printf '%s\n' "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$T/slow_m2.hua\",\"target\":\"fib\",\"add\":true,\"allow_slow\":true,\"body\":\"$BODY_JSON\"}}}" | python3 "$ROOT/tools/hua_mcp/server.py" --root "$T" >"$T/m2.out" 2>&1; grep -Fq 'rule fib' "$T/slow_m2.hua" && ! grep -Fq '"isError": true' "$T/m2.out" || { echo "FAIL MCP patch allow_slow:true: $(cat "$T/m2.out")"; bad=1; }
  n=$((n+1)); printf '%s\n' "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_test\",\"arguments\":{\"file\":\"$ROOT/compiler/tests/fuzz_recursion_loop.hua\",\"fuzz\":true,\"allow_slow\":true}}}" | python3 "$ROOT/tools/hua_mcp/server.py" --root "$ROOT" >"$T/m3.out" 2>&1; grep -Fq 'WARN fuzz fib(' "$T/m3.out" && ! grep -Fq '"isError": true' "$T/m3.out" || { echo "FAIL MCP test allow_slow:true: $(cat "$T/m3.out")"; bad=1; }
fi
# 7. Round 2 audit regressions:
# 7a. Positive hua patch --no-test on an existing file + symlink `<file>.hua.tmp` left untouched
mkdir -p "$T/r2/in" "$T/r2/out"
cat > "$T/r2/in/ok.hua" <<'EOF'
>> inc(1) == 2
rule inc(x Int) Int
    x + 1
end
EOF
echo "VICTIM_ORIG" > "$T/r2/out/victim.txt"
ln -s "$T/r2/out/victim.txt" "$T/r2/in/ok.hua.tmp"
cat > "$T/r2/in/inc2.hua" <<'EOF'
// Adds one safely.
rule inc(x Int) Int
    1 + x
end
EOF
n=$((n+1)); "$H" patch "$T/r2/in/ok.hua" inc --body-file "$T/r2/in/inc2.hua" --root "$T/r2/in" --no-test >"$T/nt" 2>&1 && grep -Fq 'OK: patched inc' "$T/nt" && grep -Fq '1 + x' "$T/r2/in/ok.hua" && [ "$(cat "$T/r2/out/victim.txt")" = "VICTIM_ORIG" ] && [ -L "$T/r2/in/ok.hua.tmp" ] || { echo "FAIL positive --no-test / safe tmp: $(cat "$T/nt")"; bad=1; }
# 7b. Doc comment replacement stays ABOVE preserved >> tests
n=$((n+1)); awk '/^\/\/ Adds one/{d=NR} /^>> inc/{t=NR} END{exit !(d>0 && t>0 && d<t)}' "$T/r2/in/ok.hua" || { echo "FAIL doc comment above preserved >> tests: $(cat "$T/r2/in/ok.hua")"; bad=1; }
# 7c. Symlink escape and relative path outside --root refused by CLI hua patch
cat > "$T/r2/out/esc.hua" <<'EOF'
rule f(x Int) Int
    x
end
EOF
ln -s "$T/r2/out" "$T/r2/in/link_out"
n=$((n+1)); ! "$H" patch "$T/r2/in/link_out/esc.hua" f --body-file "$T/r2/in/inc2.hua" --root "$T/r2/in" --no-test >"$T/se" 2>&1 && grep -Fq 'outside allowed root' "$T/se" || { echo "FAIL symlink escape confinement: $(cat "$T/se")"; bad=1; }
n=$((n+1)); (cd "$T/r2/out" && ! "$H" patch esc.hua f --body-file "$T/r2/in/inc2.hua" --root "$T/r2/in" --no-test) >"$T/re" 2>&1 && grep -Fq 'outside allowed root' "$T/re" || { echo "FAIL relative path outside root: $(cat "$T/re")"; bad=1; }
# 7d. Patch introducing out-of-range indexing fault MUST FAIL (not downgrade to warning)
cat > "$T/r2/in/idx.hua" <<'EOF'
>> pick([10, 20], 0) == 10
rule pick(xs [Int], i Int) Int
    if i < 0 or i >= xs.len
        return 0
    end
    xs[i]
end
EOF
cat > "$T/r2/in/idx_bad.hua" <<'EOF'
rule pick(xs [Int], i Int) Int
    xs[i]
end
EOF
n=$((n+1)); ! sh "$ROOT/hua.sh" patch "$T/r2/in/idx.hua" pick --body-file "$T/r2/in/idx_bad.hua" >"$T/ib" 2>&1 && grep -Fq 'FAIL fuzz pick(' "$T/ib" && grep -Fq 'if i < 0' "$T/r2/in/idx.hua" || { echo "FAIL patch must reject real fuzz fault: $(cat "$T/ib")"; bad=1; }
# 7e. CRLF file keeps CRLF after hua patch
printf '>> f(1) == 2\r\nrule f(x Int) Int\r\n    x + 1\r\nend\r\n' > "$T/r2/in/crlf.hua"
printf 'rule f(x Int) Int\n    1 + x\nend\n' > "$T/r2/in/crlf_body.hua"
n=$((n+1)); "$H" patch "$T/r2/in/crlf.hua" f --body-file "$T/r2/in/crlf_body.hua" --no-test >"$T/cr" 2>&1 && [ "$(tr -cd '\r' < "$T/r2/in/crlf.hua" | wc -c)" -ge 4 ] || { echo "FAIL patch preserve CRLF"; bad=1; }
# 7f. MCP server: positive no_test:true + malformed edits=["x"] returns clean error without crashing
if command -v python3 >/dev/null 2>&1; then
  n=$((n+1)); printf '%s\n%s\n' \
    '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"ok.hua","target":"inc","body":"rule inc(x Int) Int\n    x + 1\nend","no_test":true}}}' \
    '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_patch","arguments":{"edits":["x"]}}}' \
    | python3 "$ROOT/tools/hua_mcp/server.py" --root "$T/r2/in" >"$T/mcp2.out" 2>&1 && grep -Fq 'OK: patched inc' "$T/mcp2.out" && grep -Fq 'must be an object' "$T/mcp2.out" && [ "$(grep -c '"id": 2' "$T/mcp2.out")" -eq 1 ] || { echo "FAIL MCP no_test / malformed edits: $(cat "$T/mcp2.out")"; bad=1; }
fi
# 7. Batch patch rollback when second target directory is unwritable (skip under root user)
if [ "$(id -u)" -ne 0 ]; then
  mkdir -p "$T/rb/ro"
  cat > "$T/rb/a.hua" <<'EOF'
use b

>> main_val() == 1
rule main_val() Int
    b.val()
end
EOF
  cat > "$T/rb/b.hua" <<'EOF'
rule val() Int
    1
end
EOF
  cp "$T/rb/a.hua" "$T/rb/a.orig"
  cat > "$T/rb/plan.json" <<EOF
{"edits":[
  {"file":"$T/rb/a.hua","target":"main_val","body":">> main_val() == 2\nrule main_val() Int\n    b.val()\nend"},
  {"file":"$T/rb/b.hua","target":"val","body":"rule val() Int\n    2\nend"}
]}
EOF
  chmod 555 "$T/rb"
  n=$((n+1)); ! sh "$ROOT/hua.sh" patch --batch "$T/rb/plan.json" --entry "$T/rb/a.hua" >"$T/rbo" 2>&1 && cmp -s "$T/rb/a.hua" "$T/rb/a.orig" || { echo "FAIL batch rollback"; bad=1; }
  chmod 755 "$T/rb"
fi
echo "fm_loader: $n checks, $([ $bad -eq 0 ] && echo 0 || echo some) failed"
[ $bad -eq 0 ]
