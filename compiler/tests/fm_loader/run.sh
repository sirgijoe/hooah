#!/bin/sh
# `hua fm` loader checks (S16a): the manual a program gets is Core plus only the chunks it needs (docs/FM.md `<!-- chunk: name -->`).
# usage: sh compiler/tests/fm_loader/run.sh        (HUA_BIN=<hua> checks another compiler; the evidence runs use the pre-S16a one)
ROOT=$(cd "$(dirname "$0")/../../.." && pwd); cd "$ROOT" || exit 2
H=${HUA_BIN:-$ROOT/bin/hua}; D=compiler/tests/fm_loader
T=$(mktemp -d "${TMPDIR:-/tmp}/fmloader.XXXXXX"); trap 'rm -rf "$T"' EXIT
REQ="$T/request.jsonl"   # the last request sent to `hua mcp`, printed when its check fails
sent() { echo "  request sent:"; cat "$REQ"; }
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
under core_only 7360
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
n=$((n+1)); sz_brief=$("$H" fm --brief 2>&1 | wc -c); [ "$sz_brief" -le 2560 ] || { echo "FAIL fm --brief is $sz_brief bytes, limit 2560"; bad=1; }   # 2250 -> 2400 for 1-line tool index in core_brief
n=$((n+1)); "$H" fm --topic fs,json >"$T/tp" 2>&1; grep -Fq -- '- `fs`:' "$T/tp" && grep -Fq -- '- `json`:' "$T/tp" && ! grep -Fq -- '- `http`:' "$T/tp" || { echo "FAIL fm --topic fs,json mismatch"; bad=1; }
n=$((n+1)); sz_fb=$(HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm examples/reference/01-filetool/filetool.hua --brief 2>&1 | wc -c); [ "$sz_fb" -le 6400 ] || { echo "FAIL fm filetool.hua --brief is $sz_fb bytes, limit 6400"; bad=1; }   # 6150 -> 6200 for the temporary files of `fs`
n=$((n+1)); "$H" outline compiler/tests/multi_app.hua --project >"$T/op" 2>&1; grep -Fq '=== multi_core ===' "$T/op" && grep -Fq 'rule score(t Task) Int' "$T/op" || { echo "FAIL outline --project"; bad=1; }
n=$((n+1)); "$H" impact compiler/tests/multi_app.hua score >"$T/im" 2>&1; grep -Fq 'DEF multi_core.hua:' "$T/im" && grep -Fq 'REF multi_app.hua:' "$T/im" || { echo "FAIL impact score"; bad=1; }
# (B2) an unknown topic is an error that names the valid ones; `fm --list` shows every topic with its size and a description (group 16)
n=$((n+1)); "$H" fm --topic nosuch >"$T/o1" 2>"$T/e1"; rc=$?; [ $rc -eq 3 ] && [ ! -s "$T/o1" ] && grep -Fq 'nosuch' "$T/e1" && grep -Fq 'fs' "$T/e1" && grep -Fq 'json' "$T/e1" && [ "$(wc -l <"$T/e1")" -eq 1 ] || { echo "FAIL fm --topic nosuch: rc $rc, stdout $(wc -c <"$T/o1") bytes, stderr: $(cat "$T/e1")"; bad=1; }
n=$((n+1)); "$H" fm --topic fs,nosuch >"$T/o1" 2>"$T/e1"; rc=$?; [ $rc -eq 3 ] && [ ! -s "$T/o1" ] || { echo "FAIL fm --topic fs,nosuch should print nothing and exit 3 (rc $rc)"; bad=1; }
n=$((n+1)); HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm --topic flags >"$T/o1" 2>&1; [ $? -eq 0 ] && grep -Fq 'flags' "$T/o1" || { echo "FAIL fm --topic of a plugin name should still work"; bad=1; }
n=$((n+1)); HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm --list >"$T/ls" 2>&1; rc=$?; nch=$(grep -c '^<!-- chunk: ' docs/FM.md); [ $rc -eq 0 ] && grep -Eq '^fs [0-9]+ [^ ]' "$T/ls" && grep -Eq '^tools [0-9]+ [^ ]' "$T/ls" && grep -Eq '^flags [0-9]+ [^ ]' "$T/ls" && [ "$(grep -Ec '^[A-Za-z_0-9-]+ [0-9]+ [^ ]' "$T/ls")" -ge "$nch" ] && ! grep -Eqv '^[A-Za-z_0-9-]+ [0-9]+ [^ ]' "$T/ls" || { echo "FAIL fm --list: rc $rc, $(head -n 3 "$T/ls" | tr '\n' '|')"; bad=1; }
# (B5) the tools chunk names the tools an agent needs; the brief stays small
for w in 'hua outline' 'hua context' 'hua impact' 'hua patch' '--topic' 'fm --list' 'Exit codes'; do
  n=$((n+1)); "$H" fm --topic tools 2>&1 | grep -Fq -- "$w" || { echo "FAIL the tools chunk lacks: $w"; bad=1; }
done
n=$((n+1)); [ "$(HUA_FM_FULL=all "$H" fm compiler/tests/fm_loader/core_only.hua | grep -c 'hua impact')" -ge 1 ] || { echo "FAIL the full manual never mentions hua impact"; bad=1; }
n=$((n+1)); nl=$(awk '/^<!-- chunk: tools -->/{f=1;next} /^<!-- chunk: /{f=0} f&&/^- (Source tools|`hua impact|`hua patch|`hua fm --list|Exit codes)/{c++} END{print c+0}' docs/FM.md); [ "$nl" -ge 3 ] && [ "$nl" -le 6 ] || { echo "FAIL the tools chunk should add 3 to 6 tool lines, found $nl"; bad=1; }
# (B6) the text of `fm --brief` is read from the `<!-- brief: -->` lines of docs/FM.md; brief.golden is what the compiler printed with the text in devtools.hua
n=$((n+1)); sh "$D/brief_dump.sh" "$ROOT" >"$T/brief.now" 2>&1; cmp -s "$T/brief.now" "$D/brief.golden" || { echo "FAIL fm --brief text differs from brief.golden: $(diff "$T/brief.now" "$D/brief.golden" | head -n 4 | cut -c1-120 | tr '\n' '|')"; bad=1; }
n=$((n+1)); sed '/^<!-- brief: .*`regex`/d' docs/FM.md >"$T/FM.nobrief"; FM_AUDIT_FM="$T/FM.nobrief" FM_AUDIT_FILES=none sh tools/fm_audit >"$T/fa" 2>&1; rc=$?; [ $rc -ne 0 ] && grep -Fq 'chunk regex has no brief line' "$T/fa" || { echo "FAIL fm_audit accepts a chunk without a brief line (rc $rc): $(tail -n 2 "$T/fa")"; bad=1; }
# (group 16) fm_audit also fails a chunk without one `<!-- desc: -->` line (the `fm --list` description), and the lists chunk is its own topic
n=$((n+1)); sed '/^<!-- desc: regex /d' docs/FM.md >"$T/FM.nodesc"; FM_AUDIT_FM="$T/FM.nodesc" FM_AUDIT_FILES=none sh tools/fm_audit >"$T/fa" 2>&1; rc=$?; [ $rc -ne 0 ] && grep -Fq 'chunk regex needs one desc line' "$T/fa" || { echo "FAIL fm_audit accepts a chunk without a desc line (rc $rc): $(tail -n 2 "$T/fa")"; bad=1; }
n=$((n+1)); "$H" fm --topic lists >"$T/lt" 2>&1; grep -Fq '## FM Containers & Sorting' "$T/lt" && grep -Fq -- '- Lists `[T]`:' "$T/lt" && ! grep -Fq 'Core Details' "$T/lt" || { echo "FAIL fm --topic lists is not the lists chunk: $(head -c 120 "$T/lt")"; bad=1; }
n=$((n+1)); FM_AUDIT_FM=docs/FM.md FM_AUDIT_FILES=none sh tools/fm_audit >"$T/fa" 2>&1 || { echo "FAIL fm_audit rejects docs/FM.md: $(tail -n 2 "$T/fa")"; bad=1; }
n=$((n+1)); printf '\n- UNTESTED-WIN\n' | cat docs/FM.md - >"$T/FM.tag"; FM_AUDIT_FM="$T/FM.tag" FM_AUDIT_FILES=none sh tools/fm_audit >"$T/fa" 2>&1; rc=$?; [ $rc -ne 0 ] && grep -Fq 'forbidden status tag' "$T/fa" || { echo "FAIL fm_audit accepts status tag (rc $rc): $(tail -n 2 "$T/fa")"; bad=1; }
n=$((n+1)); sed 's/R809/R999/g' docs/FM.md >"$T/FM.nor"; FM_AUDIT_FM="$T/FM.nor" FM_AUDIT_FILES=none sh tools/fm_audit >"$T/fa" 2>&1; rc=$?; [ $rc -ne 0 ] && grep -Fq 'missing runtime fault code R809' "$T/fa" || { echo "FAIL fm_audit accepts missing R809 (rc $rc): $(tail -n 2 "$T/fa")"; bad=1; }
n=$((n+1)); sed 's/net\.Unreachable/net.OtherErr/g; s/Unreachable(/OtherErr(/g' docs/FM.md >"$T/FM.nov"; FM_AUDIT_FM="$T/FM.nov" FM_AUDIT_FILES=none sh tools/fm_audit >"$T/fa" 2>&1; rc=$?; [ $rc -ne 0 ] && grep -Fq 'missing error variant net.Unreachable' "$T/fa" || { echo "FAIL fm_audit accepts missing net.Unreachable (rc $rc): $(tail -n 2 "$T/fa")"; bad=1; }
n=$((n+1)); sed 's|^<!-- brief: - `regex`:|<!-- brief: - EDITED `regex`:|' docs/FM.md >"$T/FM.edit"; mkdir -p "$T/ed/bin" "$T/ed/docs"; cp "$T/FM.edit" "$T/ed/docs/FM.md"; cp "$H" "$T/ed/bin/hua"; "$T/ed/bin/hua" fm --brief --topic regex 2>&1 | grep -Fq 'EDITED `regex`' || { echo "FAIL an edited brief line does not change fm --brief --topic"; bad=1; }
# (A4) brief bytes & regex signatures match the checker (no b.decode; regex.* fails regex.Error) and type-check cleanly
n=$((n+1)); "$H" fm --brief --topic bytes,regex >"$T/br" 2>&1
! grep -Fq 'b.decode' "$T/br" && grep -Fq 'b.as_text' "$T/br" && grep -Fq 'regex.find_all(pat, s)` -> `[Text] fails regex.Error`' "$T/br" || { echo "FAIL fm --brief --topic bytes,regex has stale signature: $(cat "$T/br")"; bad=1; }
cat > "$T/a4_ok.hua" <<'EOF'
rule use_brief(s Text) Text? fails regex.Error
    b = Bytes(s)
    xs = regex.find_all("[a-z]+", s)?
    if xs.len == 0
        return Pass(Absent)
    end
    Pass(b.as_text)
end
EOF
n=$((n+1)); "$ROOT/hua.sh" check "$T/a4_ok.hua" >"$T/a4c" 2>&1 || { echo "FAIL A4 brief signatures do not typecheck: $(cat "$T/a4c")"; bad=1; }
# Stage 2 (A3/A4): context and atomic patch
n=$((n+1)); "$H" context examples/reference/01-filetool/filetool.hua walk --no-core >"$T/cx" 2>&1; grep -Fq '=== uses ===' "$T/cx" && grep -Fq 'use flags' "$T/cx" && grep -Fq '=== rule walk' "$T/cx" && [ "$(wc -c < "$T/cx")" -le 3000 ] || { echo "FAIL context walk"; bad=1; }
n=$((n+1)); "$H" context compiler/tests/multi_core.hua score --entry compiler/tests/multi_app.hua --no-core >"$T/cxm" 2>&1; grep -Fq '=== callers ===' "$T/cxm" && grep -Fq '// multi_app.hua:' "$T/cxm" || { echo "FAIL context --entry cross-module callers"; bad=1; }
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
    '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"/tmp/outside.hua","name":"x","body":"rule x() Int\\n    1\\nend","no_test":true}}}' \
    | tee "$REQ" | "$H" mcp --root "$T/other" >"$T/mcp.out" 2>&1 && grep -Fq 'outside workspace root' "$T/mcp.out" && [ "$(grep -Ec '"isError":[ ]*true' "$T/mcp.out")" -eq 2 ] || { echo "FAIL MCP --root confinement: $(cat "$T/mcp.out")"; sent; bad=1; }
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
  n=$((n+1)); printf '%s\n' "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$T/slow_m.hua\",\"name\":\"fib\",\"add\":true,\"body\":\"$BODY_JSON\"}}}" | tee "$REQ" | "$H" mcp --root "$T" >"$T/m1.out" 2>&1; ! grep -Fq 'rule fib' "$T/slow_m.hua" && grep -Eq '"isError":[ ]*true' "$T/m1.out" || { echo "FAIL MCP patch without allow_slow must refuse: $(cat "$T/m1.out")"; sent; bad=1; }
  n=$((n+1)); printf '%s\n' "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$T/slow_m2.hua\",\"name\":\"fib\",\"add\":true,\"allow_slow\":true,\"body\":\"$BODY_JSON\"}}}" | tee "$REQ" | "$H" mcp --root "$T" >"$T/m2.out" 2>&1; grep -Fq 'rule fib' "$T/slow_m2.hua" && ! grep -Eq '"isError":[ ]*true' "$T/m2.out" || { echo "FAIL MCP patch allow_slow:true: $(cat "$T/m2.out")"; sent; bad=1; }
  n=$((n+1)); printf '%s\n' "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_test\",\"arguments\":{\"file\":\"$ROOT/compiler/tests/fuzz_recursion_loop.hua\",\"fuzz\":true,\"allow_slow\":true}}}" | tee "$REQ" | "$H" mcp --root "$ROOT" >"$T/m3.out" 2>&1; grep -Fq 'WARN fuzz fib(' "$T/m3.out" && ! grep -Eq '"isError":[ ]*true' "$T/m3.out" || { echo "FAIL MCP test allow_slow:true: $(cat "$T/m3.out")"; sent; bad=1; }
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
n=$((n+1)); ! sh "$ROOT/hua.sh" patch "$T/r2/in/idx.hua" pick --strict --body-file "$T/r2/in/idx_bad.hua" >"$T/ib" 2>&1 && grep -Fq 'FAIL fuzz pick(' "$T/ib" && grep -Fq 'if i < 0' "$T/r2/in/idx.hua" || { echo "FAIL patch must reject real fuzz fault: $(cat "$T/ib")"; bad=1; }
# 7e. CRLF file keeps CRLF after hua patch
printf '>> f(1) == 2\r\nrule f(x Int) Int\r\n    x + 1\r\nend\r\n' > "$T/r2/in/crlf.hua"
printf 'rule f(x Int) Int\n    1 + x\nend\n' > "$T/r2/in/crlf_body.hua"
n=$((n+1)); "$H" patch "$T/r2/in/crlf.hua" f --body-file "$T/r2/in/crlf_body.hua" --no-test >"$T/cr" 2>&1 && [ "$(tr -cd '\r' < "$T/r2/in/crlf.hua" | wc -c)" -ge 4 ] || { echo "FAIL patch preserve CRLF"; bad=1; }
# 7f. MCP server: positive no_test:true + malformed edits=["x"] returns clean error without crashing
if command -v python3 >/dev/null 2>&1; then
  n=$((n+1)); printf '%s\n%s\n' \
    '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_patch","arguments":{"file":"ok.hua","name":"inc","body":"rule inc(x Int) Int\n    x + 1\nend","no_test":true}}}' \
    '{"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"hua_patch","arguments":{"edits":["x"]}}}' \
    | tee "$REQ" | "$H" mcp --root "$T/r2/in" >"$T/mcp2.out" 2>&1 && grep -Fq 'OK: patched inc' "$T/mcp2.out" && grep -Fq 'must be an object' "$T/mcp2.out" && [ "$(grep -Ec '"id":[ ]*2' "$T/mcp2.out")" -eq 1 ] || { echo "FAIL MCP no_test / malformed edits: $(cat "$T/mcp2.out")"; sent; bad=1; }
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
# ---- patch fixes A1-A7 (a failing-first test each) ----
PF="$T/pf"; mkdir -p "$PF/a1" "$PF/a2" "$PF/a3" "$PF/a5" "$PF/a6"
# A1: no --entry, an importer would break -> refused, naming the importer and pointing at --entry / batch
cat > "$PF/a1/models.hua" <<'EOT'
rule line_total(price Int, qty Int) Int
    price * qty
end
EOT
cat > "$PF/a1/cli.hua" <<'EOT'
use models

rule total(p Int) Int
    models.line_total(p, 2)
end
EOT
cat > "$PF/a1/lt_new.hua" <<'EOT'
rule line_total(price Int, qty Int, tax Int) Int
    price * qty + tax
end
EOT
cat > "$PF/a1/lt_same.hua" <<'EOT'
rule line_total(price Int, qty Int) Int
    qty * price
end
EOT
cp "$PF/a1/models.hua" "$PF/a1/models.orig"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a1/models.hua" line_total --body-file "$PF/a1/lt_new.hua" >"$PF/a1/o1" 2>&1; rc=$?
[ $rc -eq 1 ] && cmp -s "$PF/a1/models.hua" "$PF/a1/models.orig" && grep -Fq 'cli.hua' "$PF/a1/o1" && grep -Fq -- '--entry' "$PF/a1/o1" && ! grep -Fq 'OK: patched' "$PF/a1/o1" || { echo "FAIL A1 importer break not refused (rc=$rc): $(cat "$PF/a1/o1")"; bad=1; }
n=$((n+1)); "$H" patch "$PF/a1/models.hua" line_total --body-file "$PF/a1/lt_new.hua" --no-test >"$PF/a1/o1b" 2>&1; rc=$?
[ $rc -eq 1 ] && cmp -s "$PF/a1/models.hua" "$PF/a1/models.orig" && grep -Fq 'cli.hua' "$PF/a1/o1b" || { echo "FAIL A1 (--no-test) importer break not refused (rc=$rc): $(cat "$PF/a1/o1b")"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a1/models.hua" line_total --body-file "$PF/a1/lt_same.hua" >"$PF/a1/o2" 2>&1 && grep -Fq 'OK: patched' "$PF/a1/o2" && grep -Fq 'qty * price' "$PF/a1/models.hua" || { echo "FAIL A1 compatible patch must still pass: $(cat "$PF/a1/o2")"; bad=1; }
# A2: legal partial rules are WARN by default, FAIL with --strict, --no-fuzz skips fuzz but keeps >> tests, real loops stay FAIL
printf '>> id1(1) == 1\nrule id1(x Int) Int\n    x\nend\n' > "$PF/a2/base.hua"
printf 'rule nth(xs [Int], i Int) Int\n    xs[i]\nend\n' > "$PF/a2/nth.hua"
printf 'rule mean(xs [Int]) Int\n    xs.sum div xs.len\nend\n' > "$PF/a2/mean.hua"
printf '>> nth([1, 2], 0) == 9\nrule nth(xs [Int], i Int) Int\n    xs[i]\nend\n' > "$PF/a2/nth_badtest.hua"
printf 'rule spin(n Int) Int\n    k = n\n    while k >= 0\n        k += 1\n    end\n    k\nend\n' > "$PF/a2/spin.hua"
cp "$PF/a2/base.hua" "$PF/a2/w1.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/w1.hua" nth --add --body-file "$PF/a2/nth.hua" >"$PF/a2/o1" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'WARN fuzz nth(' "$PF/a2/o1" && grep -Fq 'OK: patched' "$PF/a2/o1" && grep -Fq 'rule nth' "$PF/a2/w1.hua" || { echo "FAIL A2 nth must WARN and commit (rc=$rc): $(cat "$PF/a2/o1")"; bad=1; }
cp "$PF/a2/base.hua" "$PF/a2/w2.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/w2.hua" mean --add --body-file "$PF/a2/mean.hua" >"$PF/a2/o2" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'WARN fuzz mean(' "$PF/a2/o2" && grep -Fq 'rule mean' "$PF/a2/w2.hua" || { echo "FAIL A2 mean must WARN and commit (rc=$rc): $(cat "$PF/a2/o2")"; bad=1; }
cp "$PF/a2/base.hua" "$PF/a2/w3.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/w3.hua" nth --add --strict --body-file "$PF/a2/nth.hua" >"$PF/a2/o3" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'FAIL fuzz nth(' "$PF/a2/o3" && cmp -s "$PF/a2/w3.hua" "$PF/a2/base.hua" || { echo "FAIL A2 --strict must FAIL (rc=$rc): $(cat "$PF/a2/o3")"; bad=1; }
cp "$PF/a2/base.hua" "$PF/a2/w4.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/w4.hua" nth --add --no-fuzz --body-file "$PF/a2/nth.hua" >"$PF/a2/o4" 2>&1; rc=$?
[ $rc -eq 0 ] && [ "$(grep -c 'fuzz' "$PF/a2/o4")" = 1 ] && grep -q '^fuzz nth(.*: skipped (--no-fuzz)$' "$PF/a2/o4" && grep -Fq 'examples:' "$PF/a2/o4" && grep -Fq 'rule nth' "$PF/a2/w4.hua" || { echo "FAIL A2 --no-fuzz must skip fuzz but run tests (rc=$rc): $(cat "$PF/a2/o4")"; bad=1; }
cp "$PF/a2/base.hua" "$PF/a2/w5.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/w5.hua" nth --add --no-fuzz --body-file "$PF/a2/nth_badtest.hua" >"$PF/a2/o5" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'FAIL' "$PF/a2/o5" && cmp -s "$PF/a2/w5.hua" "$PF/a2/base.hua" || { echo "FAIL A2 --no-fuzz must keep >> tests (rc=$rc): $(cat "$PF/a2/o5")"; bad=1; }
cp "$PF/a2/base.hua" "$PF/a2/w6.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/w6.hua" spin --add --body-file "$PF/a2/spin.hua" >"$PF/a2/o6" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'FAIL fuzz spin(' "$PF/a2/o6" && cmp -s "$PF/a2/w6.hua" "$PF/a2/base.hua" || { echo "FAIL A2 a real loop must stay FAIL (rc=$rc): $(cat "$PF/a2/o6")"; bad=1; }
# A3: tests below the rule, `tests:<rule>` target and --remove, single and batch
cat > "$PF/a3/template.hua" <<'EOT'
rule render(name Text) Text
    "hi " + name
end

>> render("a") == "hi a"
>> render("b") == "hi b"

rule other() Int
    1
end

>> other() == 1
EOT
cat > "$PF/a3/render_new.hua" <<'EOT'
rule render(name Text, n Int) Text
    "hi " + name + Text(n)
end
EOT
printf '>> render("a", 2) == "hi a2"\n' > "$PF/a3/tests_new.hua"
cp "$PF/a3/template.hua" "$PF/a3/s.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/s.hua" "tests:render" --remove >"$PF/a3/o1" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -Fq 'render("a")' "$PF/a3/s.hua" && ! grep -Fq 'render("b")' "$PF/a3/s.hua" && grep -Fq '>> other() == 1' "$PF/a3/s.hua" && grep -Fq 'rule render' "$PF/a3/s.hua" || { echo "FAIL A3 tests:render --remove (rc=$rc): $(cat "$PF/a3/o1")"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/s.hua" render --body-file "$PF/a3/render_new.hua" >"$PF/a3/o2" 2>&1 && sh "$ROOT/hua.sh" patch "$PF/a3/s.hua" "tests:render" --body-file "$PF/a3/tests_new.hua" >"$PF/a3/o3" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'render("a", 2)' "$PF/a3/s.hua" && grep -Fq 'name Text, n Int' "$PF/a3/s.hua" && grep -Fq '>> other() == 1' "$PF/a3/s.hua" || { echo "FAIL A3 single signature change in steps (rc=$rc): $(cat "$PF/a3/o2" "$PF/a3/o3" 2>&1)"; bad=1; }
cp "$PF/a3/template.hua" "$PF/a3/s2.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/s2.hua" "tests:render" --body-file "$PF/a3/tests_new.hua" >"$PF/a3/o4" 2>&1; rc=$?
[ $rc -eq 1 ] && cmp -s "$PF/a3/s2.hua" "$PF/a3/template.hua" || { echo "FAIL A3 tests: with a body that does not fit the rule must be refused (rc=$rc): $(cat "$PF/a3/o4")"; bad=1; }
printf '// no tests in this body\n' > "$PF/a3/nobody.hua"
printf 'rule render(name Text) Text\n    "yo " + name\nend\n' > "$PF/a3/rulebody.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/s2.hua" "tests:render" --body-file "$PF/a3/rulebody.hua" >"$PF/a3/o5b" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'takes only' "$PF/a3/o5b" && cmp -s "$PF/a3/s2.hua" "$PF/a3/template.hua" || { echo "FAIL A3 tests: with a rule body must be refused (rc=$rc): $(cat "$PF/a3/o5b")"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/s2.hua" "tests:render" --body-file "$PF/a3/nobody.hua" >"$PF/a3/o5" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq -- '--remove' "$PF/a3/o5" && cmp -s "$PF/a3/s2.hua" "$PF/a3/template.hua" || { echo "FAIL A3 tests: with no >> lines must error unless --remove (rc=$rc): $(cat "$PF/a3/o5")"; bad=1; }
cp "$PF/a3/template.hua" "$PF/a3/b.hua"
cat > "$PF/a3/plan.json" <<'EOT'
{"edits":[
  {"target":"render","body":"rule render(name Text, n Int) Text\n    \"hi \" + name + Text(n)\nend"},
  {"target":"tests:render","body":">> render(\"a\", 2) == \"hi a2\"\n>> render(\"b\", 3) == \"hi b3\""}
]}
EOT
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/b.hua" --batch "$PF/a3/plan.json" >"$PF/a3/o6" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'render("b", 3)' "$PF/a3/b.hua" && ! grep -Fq 'render("a") ==' "$PF/a3/b.hua" && grep -Fq '>> other() == 1' "$PF/a3/b.hua" || { echo "FAIL A3 batch signature change (rc=$rc): $(cat "$PF/a3/o6")"; bad=1; }
cp "$PF/a3/template.hua" "$PF/a3/b2.hua"
printf '{"edits":[{"target":"tests:render","remove":true},{"target":"render","remove":true}]}' > "$PF/a3/plan2.json"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/b2.hua" --batch "$PF/a3/plan2.json" >"$PF/a3/o7" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -Fq 'render' "$PF/a3/b2.hua" && grep -Fq '>> other() == 1' "$PF/a3/b2.hua" || { echo "FAIL A3 batch remove (rc=$rc): $(cat "$PF/a3/o7")"; bad=1; }
cp "$PF/a3/template.hua" "$PF/a3/s3.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a3/s3.hua" "tests:render" --remove >/dev/null 2>&1 && sh "$ROOT/hua.sh" patch "$PF/a3/s3.hua" render --remove >"$PF/a3/o8" 2>&1; rc=$?
[ $rc -eq 0 ] && ! grep -Fq 'render' "$PF/a3/s3.hua" && grep -Fq 'rule other' "$PF/a3/s3.hua" || { echo "FAIL A3 single --remove of a rule (rc=$rc): $(cat "$PF/a3/o8")"; bad=1; }
# A5: batch relative paths resolve against the entry folder, not the cwd
printf 'use models\n\nrule total(p Int) Int\n    models.line_total(p, 2)\nend\n' > "$PF/a5/app.hua"
printf 'rule line_total(price Int, qty Int) Int\n    price * qty\nend\n' > "$PF/a5/models.hua"
cat > "$PF/a5/plan.json" <<'EOT'
{"edits":[{"file":"models.hua","target":"line_total","body":"rule line_total(price Int, qty Int) Int\n    qty * price\nend"}]}
EOT
n=$((n+1)); (cd /tmp && sh "$ROOT/hua.sh" patch --batch "$PF/a5/plan.json" --entry "$PF/a5/app.hua") >"$PF/a5/o1" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'qty * price' "$PF/a5/models.hua" || { echo "FAIL A5 batch relative path from another cwd (rc=$rc): $(cat "$PF/a5/o1")"; bad=1; }
printf 'rule line_total(price Int, qty Int) Int\n    price * qty\nend\n' > "$PF/a5/models.hua"
n=$((n+1)); (cd /tmp && sh "$ROOT/hua.sh" patch --batch "$PF/a5/plan.json") >"$PF/a5/o2" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'qty * price' "$PF/a5/models.hua" || { echo "FAIL A5 batch relative path resolves against the plan folder (rc=$rc): $(cat "$PF/a5/o2")"; bad=1; }
# A6: plain-text batch format (auto-detected), invalid JSON reports line and column
cat > "$PF/a6/m.hua" <<'EOT'
rule say() Text
    "x"
end

rule keep() Int
    1
end
EOT
cat > "$PF/a6/plan.txt" <<'EOT'
=== m.hua say
rule say() Text
    "say \"hi\" \\ done\n"
end
=== m.hua extra --add
rule extra() Int
    2
end
=== m.hua keep --remove
EOT
n=$((n+1)); (cd /tmp && sh "$ROOT/hua.sh" patch --batch "$PF/a6/plan.txt" --entry "$PF/a6/m.hua") >"$PF/a6/o1" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq '"say \"hi\" \\ done\n"' "$PF/a6/m.hua" && grep -Fq 'rule extra' "$PF/a6/m.hua" && ! grep -Fq 'rule keep' "$PF/a6/m.hua" || { echo "FAIL A6 text batch (rc=$rc): $(cat "$PF/a6/o1")"; cat "$PF/a6/m.hua"; bad=1; }
printf '{"edits":[\n  {"target":"say",\n   "body": oops}\n]}\n' > "$PF/a6/bad.json"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a6/m.hua" --batch "$PF/a6/bad.json" >"$PF/a6/o2" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'line 3, column 12' "$PF/a6/o2" || { echo "FAIL A6 invalid JSON must say line and column (rc=$rc): $(cat "$PF/a6/o2")"; bad=1; }
printf '=== m.hua say ===\nrule say() Text\n    "ok"\nend\n' > "$PF/a6/trail.txt"
n=$((n+1)); sh "$ROOT/hua.sh" patch --batch "$PF/a6/trail.txt" --entry "$PF/a6/m.hua" >"$PF/a6/o3" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq '"ok"' "$PF/a6/m.hua" || { echo "FAIL A6 text batch with trailing === must work (rc=$rc): $(cat "$PF/a6/o3")"; bad=1; }
printf '=== m.hua ===\nrule say() Text\n    "no"\nend\n' > "$PF/a6/notarget.txt"
n=$((n+1)); sh "$ROOT/hua.sh" patch --batch "$PF/a6/notarget.txt" --entry "$PF/a6/m.hua" >"$PF/a6/o4" 2>&1; rc=$?
[ $rc -eq 1 ] && grep -Fq 'missing `<target>` name' "$PF/a6/o4" || { echo "FAIL A6 text batch missing target with trailing === must name missing target (rc=$rc): $(cat "$PF/a6/o4")"; bad=1; }
# A7: the differential line must not read as proof
printf '>> id1(1) == 1\nrule id1(x Int) Int\n    x\nend\n' > "$PF/a2/d.hua"
printf 'rule id1(x Int) Int\n    x + 0\nend\n' > "$PF/a2/d_body.hua"
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/d.hua" id1 --body-file "$PF/a2/d_body.hua" >"$PF/a2/od" 2>&1; rc=$?
[ $rc -eq 0 ] && grep -Fq 'diff id1: no change on' "$PF/a2/od" && grep -Fq 'sampled boundary inputs (not a proof)' "$PF/a2/od" && ! grep -Fq 'identical' "$PF/a2/od" || { echo "FAIL A7 diff wording (rc=$rc): $(cat "$PF/a2/od")"; bad=1; }
# A4: MCP names (file, name, entry, body), removed aliases refused, hua_fm brief+topics, protocol negotiation
if command -v python3 >/dev/null 2>&1; then
  mcp() { printf '%s\n' "$1" | tee "$REQ" | "$H" mcp --root "$T" 2>&1; }
  mcp_r() { printf '%s\n' "$1" | tee "$REQ" | "$H" mcp --root "$ROOT" 2>&1; }
  printf '>> id1(1) == 1\nrule id1(x Int) Int\n    x\nend\n' > "$PF/a2/m1.hua"; cp "$PF/a2/m1.hua" "$PF/a2/m2.hua"; cp "$PF/a2/m1.hua" "$PF/a2/m3.hua"
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$PF/a2/m1.hua\",\"name\":\"id1\",\"body\":\"rule id1(x Int) Int\\n    x + 1\\nend\",\"no_test\":true}}}" >"$PF/m1.out"
  grep -Fq 'OK: patched id1' "$PF/m1.out" && ! grep -Fq 'deprecated' "$PF/m1.out" && grep -Fq 'x + 1' "$PF/a2/m1.hua" || { echo "FAIL A4 hua_patch name: $(cat "$PF/m1.out")"; sent; bad=1; }
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$PF/a2/m2.hua\",\"rule_name\":\"id1\",\"body\":\"rule id1(x Int) Int\\n    x + 2\\nend\",\"no_test\":true}}}" >"$PF/m2.out"
  grep -Eq '"isError":[ ]*true' "$PF/m2.out" && grep -Fq 'is not an argument of hua_patch' "$PF/m2.out" && ! grep -Fq 'x + 2' "$PF/a2/m2.hua" || { echo "FAIL A4 hua_patch rule_name must be refused: $(cat "$PF/m2.out")"; sent; bad=1; }
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"$PF/a2/m3.hua\",\"target\":\"id1\",\"body\":\"rule id1(x Int) Int\\n    x + 3\\nend\",\"no_test\":true}}}" >"$PF/m3.out"
  grep -Eq '"isError":[ ]*true' "$PF/m3.out" && grep -Fq 'is not an argument of hua_patch' "$PF/m3.out" && ! grep -Fq 'x + 3' "$PF/a2/m3.hua" || { echo "FAIL A4 hua_patch target must be refused: $(cat "$PF/m3.out")"; sent; bad=1; }
  n=$((n+1)); mcp_r "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_impact\",\"arguments\":{\"entry\":\"$ROOT/compiler/tests/multi_app.hua\",\"name\":\"score\"}}}" >"$PF/m4.out"
  grep -Fq 'IMPACT score' "$PF/m4.out" || { echo "FAIL A4 hua_impact name: $(cat "$PF/m4.out")"; sent; bad=1; }
  n=$((n+1)); mcp_r "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_impact\",\"arguments\":{\"entry\":\"$ROOT/compiler/tests/multi_app.hua\",\"symbol\":\"score\"}}}" >"$PF/m5.out"
  grep -Eq '"isError":[ ]*true' "$PF/m5.out" && grep -Fq 'is not an argument of hua_impact' "$PF/m5.out" || { echo "FAIL A4 hua_impact symbol must be refused: $(cat "$PF/m5.out")"; sent; bad=1; }
  n=$((n+1)); mcp_r "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_context\",\"arguments\":{\"file\":\"$ROOT/compiler/tests/multi_app.hua\",\"rule_name\":\"score\"}}}" >"$PF/m5c.out"
  grep -Eq '"isError":[ ]*true' "$PF/m5c.out" && grep -Fq 'is not an argument of hua_context' "$PF/m5c.out" || { echo "FAIL A4 hua_context rule_name must be refused: $(head -c 400 "$PF/m5c.out")"; sent; bad=1; }
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_fm\",\"arguments\":{\"brief\":false,\"topics\":\"fs\"}}}" >"$PF/m6.out"
  grep -Eq '"isError":[ ]*true' "$PF/m6.out" && grep -Fq 'brief' "$PF/m6.out" || { echo "FAIL A4 hua_fm brief:false + topics must error: $(cat "$PF/m6.out")"; sent; bad=1; }
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_fm\",\"arguments\":{\"brief\":true,\"topics\":\"fs\"}}}" >"$PF/m7.out"
  grep -Fq 'Syntax & Blocks' "$PF/m7.out" && grep -Fq '`fs`:' "$PF/m7.out" && ! grep -Eq '"isError":[ ]*true' "$PF/m7.out" || { echo "FAIL A4 hua_fm brief+topics must apply both: $(head -c 400 "$PF/m7.out")"; sent; bad=1; }
  # one session: only the first `topics` reply has the core; `core: true` sends it again
  fmq() { printf '{"jsonrpc":"2.0","id":%s,"method":"tools/call","params":{"name":"hua_fm","arguments":%s}}\n' "$1" "$2"; }
  n=$((n+1)); { fmq 1 '{"topics":"fs"}'; fmq 2 '{"topics":"json"}'; fmq 3 '{"topics":"fs","core":true}'; fmq 4 '{"topics":"fs"}'; } | tee "$REQ" | "$H" mcp --root "$T" >"$PF/m7s.out" 2>&1
  [ "$(grep -c 'Syntax & Blocks' "$PF/m7s.out")" = 2 ] && ! sed -n '2p;4p' "$PF/m7s.out" | grep -Fq 'Syntax & Blocks' && sed -n 3p "$PF/m7s.out" | grep -Fq 'Syntax & Blocks' && sed -n 4p "$PF/m7s.out" | grep -Fq '`fs`:' || { echo "FAIL MCP hua_fm topics must send the core once per session: $(cut -c1-200 "$PF/m7s.out")"; sent; bad=1; }
  n=$((n+1)); mcp '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-03-26"}}' >"$PF/m8.out"
  grep -Eq '"protocolVersion":[ ]*"2025-03-26"' "$PF/m8.out" || { echo "FAIL A4 protocol echo: $(cat "$PF/m8.out")"; sent; bad=1; }
  n=$((n+1)); mcp '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"1999-01-01"}}' >"$PF/m9.out"
  grep -Eq '"protocolVersion":[ ]*"2025-06-18"' "$PF/m9.out" || { echo "FAIL A4 protocol newest: $(cat "$PF/m9.out")"; sent; bad=1; }
  n=$((n+1)); printf '%s\n' '{"jsonrpc":"2.0","id":1,"method":"tools/list"}' | tee "$REQ" | "$H" mcp --root "$T" >"$PF/m10.out" 2>&1
  python3 -I - "$PF/m10.out" <<'EOT' || { echo "FAIL A4 tool schemas must use file/name/entry/body only"; sent; bad=1; }
import json, sys
tools = json.loads(open(sys.argv[1]).read())["result"]["tools"]
for t in tools:
    props = t["inputSchema"].get("properties", {})
    for old in ("rule_name", "symbol", "target"):
        if old in props:
            sys.exit(1)
sys.exit(0)
EOT
  # MCP pre-freeze fixes: self-patch guard even at repo root, batch relative edits[].file against entry folder, context project, fm list, test verbose
  n=$((n+1)); mcp_r "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"file\":\"compiler/src/ast.hua\",\"name\":\"ProgramAst\",\"body\":\"data ProgramAst\\nend\",\"no_test\":true}}}" >"$PF/m11.out"
  grep -Eq '"isError":[ ]*true' "$PF/m11.out" && grep -Fq 'compiler/plugin sources' "$PF/m11.out" || { echo "FAIL MCP must refuse compiler/src self-patch even when --root is repo root: $(cat "$PF/m11.out")"; sent; bad=1; }
  mkdir -p "$PF/mb/sub"
  printf 'use models\n\nrule main(sys)\n    sys.print(Text(models.twice(2)))\nend\n' >"$PF/mb/sub/app.hua"
  printf 'rule twice(n Int) Int\n    n * 2\nend\n' >"$PF/mb/sub/models.hua"
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_patch\",\"arguments\":{\"entry\":\"$PF/mb/sub/app.hua\",\"edits\":[{\"file\":\"models.hua\",\"name\":\"twice\",\"body\":\"rule twice(n Int) Int\\n    n + n\\nend\"}],\"no_test\":true}}}" >"$PF/m12.out"
  grep -Fq 'OK: batch patched' "$PF/m12.out" && ! grep -Eq '"isError":[ ]*true' "$PF/m12.out" && grep -Fq 'n + n' "$PF/mb/sub/models.hua" || { echo "FAIL MCP batch relative edits[].file must resolve against entry folder: $(cat "$PF/m12.out")"; sent; bad=1; }
  n=$((n+1)); mcp "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_context\",\"arguments\":{\"file\":\"$PF/mb/sub/app.hua\",\"project\":true}}}" >"$PF/m13.out"
  grep -Fq '=== models.hua ===' "$PF/m13.out" && ! grep -Eq '"isError":[ ]*true' "$PF/m13.out" || { echo "FAIL MCP hua_context project:true: $(cat "$PF/m13.out")"; sent; bad=1; }
  n=$((n+1)); mcp '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"hua_fm","arguments":{"list":true}}}' >"$PF/m14.out"
  grep -Fq 'tools ' "$PF/m14.out" && grep -Fq 'fs ' "$PF/m14.out" && ! grep -Eq '"isError":[ ]*true' "$PF/m14.out" || { echo "FAIL MCP hua_fm list:true: $(cat "$PF/m14.out")"; sent; bad=1; }
  n=$((n+1)); mcp_r "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"tools/call\",\"params\":{\"name\":\"hua_test\",\"arguments\":{\"file\":\"$ROOT/compiler/tests/hello_basic.hua\",\"verbose\":true}}}" >"$PF/m15.out"
  grep -Fq 'PASS ' "$PF/m15.out" && ! grep -Eq '"isError":[ ]*true' "$PF/m15.out" || { echo "FAIL MCP hua_test verbose:true: $(cat "$PF/m15.out")"; sent; bad=1; }
  # MCP agent-command tools: rename, search, deps, slice, status, new, patch delete/line, test folder (HUA_MCP_SERVER overrides the server path)
  MS="${HUA_MCP_SERVER:-$H}"
  # no "$( )" around the JSON: bash 3.2 (macOS sh) brace-expands a quoted {a,b} nested that way and sends half a request
  mcpt() { printf '{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"%s","arguments":%s}}\n' "$2" "$3" | tee "$REQ" | "$MS" mcp --root "$1" 2>&1; }
  MT="$PF/mt"; mkdir -p "$MT"
  printf '>> inc(1) == 2\nrule inc(x Int) Int\n    x + 1\nend\n\n>> twice(2) == 4\nrule twice(x Int) Int\n    x * 2\nend\n\n>> unused(1) == 1\nrule unused(x Int) Int\n    x\nend\n' > "$MT/m.hua"
  n=$((n+1)); mcpt "$MT" hua_rename '{"file":"m.hua","old":"inc","new":"bump"}' >"$PF/n1.out"
  grep -Fq 'rule bump' "$MT/m.hua" && ! grep -Fq 'Unknown tool' "$PF/n1.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n1.out" || { echo "FAIL MCP hua_rename: $(cat "$PF/n1.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_rename '{"file":"../../etc/x.hua","old":"a","new":"b"}' >"$PF/n2.out"
  grep -Fq 'outside workspace root' "$PF/n2.out" || { echo "FAIL MCP hua_rename must confine path: $(cat "$PF/n2.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_search '{"word":"twice","folder":"."}' >"$PF/n3.out"
  grep -Fq 'm.hua:' "$PF/n3.out" && ! grep -Fq 'Unknown tool' "$PF/n3.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n3.out" || { echo "FAIL MCP hua_search: $(cat "$PF/n3.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_search '{"word":"twice","folder":"/"}' >"$PF/n3b.out"
  grep -Fq 'outside workspace root' "$PF/n3b.out" || { echo "FAIL MCP hua_search must confine folder: $(cat "$PF/n3b.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_deps '{"file":"m.hua"}' >"$PF/n4.out"
  grep -Fq 'm.hua' "$PF/n4.out" && ! grep -Fq 'Unknown tool' "$PF/n4.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n4.out" || { echo "FAIL MCP hua_deps: $(cat "$PF/n4.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_slice '{"file":"m.hua","rules":["twice"]}' >"$PF/n5.out"
  grep -Fq 'rule twice' "$PF/n5.out" && ! grep -Fq 'rule unused' "$PF/n5.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n5.out" || { echo "FAIL MCP hua_slice: $(cat "$PF/n5.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_slice '{"file":"m.hua","rules":[]}' >"$PF/n5b.out"
  grep -Eq '"isError":[ ]*true' "$PF/n5b.out" && grep -Fq 'rules' "$PF/n5b.out" || { echo "FAIL MCP hua_slice empty rules must error: $(cat "$PF/n5b.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_status '{}' >"$PF/n6.out"
  grep -Fq 'status' "$PF/n6.out" && ! grep -Fq 'Unknown tool' "$PF/n6.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n6.out" || { echo "FAIL MCP hua_status: $(cat "$PF/n6.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_new '{"name":"proj","folder":"np"}' >"$PF/n7.out"
  [ -f "$MT/np/proj.hua" ] && ! grep -Fq 'Unknown tool' "$PF/n7.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n7.out" || { echo "FAIL MCP hua_new: $(cat "$PF/n7.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_patch '{"file":"m.hua","name":"twice","line":{"old":"x * 2","new":"x + x"}}' >"$PF/n8.out"
  grep -Fq 'x + x' "$MT/m.hua" && grep -Fq 'OK: patched twice' "$PF/n8.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n8.out" || { echo "FAIL MCP hua_patch line: $(cat "$PF/n8.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_test '{"folder":"."}' >"$PF/n10.out"
  grep -Fq 'FAIL' "$PF/n10.out" || { ! grep -Fq 'Unknown tool' "$PF/n10.out" && ! grep -Fq 'requires `file`' "$PF/n10.out" && ! grep -Eq '"isError":[ ]*true' "$PF/n10.out"; } || { echo "FAIL MCP hua_test folder: $(cat "$PF/n10.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_patch '{"file":"m.hua","delete":"unused"}' >"$PF/n9.out"
  ! grep -Fq 'rule unused' "$MT/m.hua" && grep -Fq 'rule bump' "$MT/m.hua" && ! grep -Eq '"isError":[ ]*true' "$PF/n9.out" || { echo "FAIL MCP hua_patch delete: $(cat "$PF/n9.out")"; sent; bad=1; }
  n=$((n+1)); mcpt "$MT" hua_patch '{"file":"m.hua","delete":"bump","body":"x"}' >"$PF/n11.out"
  grep -Eq '"isError":[ ]*true' "$PF/n11.out" && grep -Fq 'cannot be combined' "$PF/n11.out" || { echo "FAIL MCP hua_patch delete+body must error: $(cat "$PF/n11.out")"; sent; bad=1; }
fi
# exit codes of patch (B's table): a usage error is 2, a refused or failed patch is 1
n=$((n+1)); "$H" patch "$PF/a2/base.hua" id1 >"$T/u1" 2>&1; rc=$?; [ $rc -eq 2 ] && grep -Fq 'usage: hua patch' "$T/u1" || { echo "FAIL patch with no body must be a usage error, exit 2 (rc=$rc): $(cat "$T/u1")"; bad=1; }
n=$((n+1)); "$H" patch "$PF/a2/base.hua" id1 --bogus >"$T/u2" 2>&1; rc=$?; [ $rc -eq 2 ] && grep -Fq 'unknown flag' "$T/u2" || { echo "FAIL patch with an unknown flag must exit 2 (rc=$rc): $(cat "$T/u2")"; bad=1; }
n=$((n+1)); "$H" patch "$PF/a2/base.hua" id1 --batch >"$T/u3" 2>&1; rc=$?; [ $rc -eq 2 ] || { echo "FAIL patch --batch with no plan must exit 2 (rc=$rc): $(cat "$T/u3")"; bad=1; }
n=$((n+1)); sh "$ROOT/hua.sh" patch "$PF/a2/base.hua" id1 --bogus >"$T/u4" 2>&1; rc=$?; [ $rc -eq 2 ] || { echo "FAIL hua.sh patch with an unknown flag must exit 2 (rc=$rc): $(cat "$T/u4")"; bad=1; }
n=$((n+1)); "$H" patch "$PF/a2/nosuch.hua" id1 --body-file "$PF/a2/base.hua" >"$T/u5" 2>&1; rc=$?; [ $rc -eq 1 ] || { echo "FAIL patch of a missing file must exit 1, not usage (rc=$rc)"; bad=1; }
# fm --topic prints only the topics asked for; --with-core puts FM Core first (the old output)
n=$((n+1)); "$H" fm --topic when >"$T/tw" 2>&1; ! grep -Fq 'FM Core' "$T/tw" && grep -Fq 'when x ... end' "$T/tw" && [ "$(wc -c <"$T/tw")" -lt 1200 ] || { echo "FAIL fm --topic when prints Core or too much ($(wc -c <"$T/tw") bytes)"; bad=1; }
n=$((n+1)); "$H" fm --topic when --with-core >"$T/tw2" 2>&1; head -n 1 "$T/tw2" | grep -q '^## FM Core' && grep -Fq 'when x ... end' "$T/tw2" || { echo "FAIL fm --topic when --with-core lacks Core"; bad=1; }
n=$((n+1)); HUA_PLUGIN_ROOT="$ROOT/plugins" "$H" fm --topic flags >"$T/tf" 2>&1; [ "$(head -c 1 "$T/tf")" != "" ] && [ -n "$(head -n 1 "$T/tf")" ] || { echo "FAIL fm --topic of a plugin starts with an empty line"; bad=1; }
# fm --brief (Core) says how a sibling module is used
n=$((n+1)); "$H" fm --brief | grep -Fq '`use util` loads util.hua' || { echo "FAIL fm --brief lacks the multi-file line"; bad=1; }
# Batch B chunk coverage: every dynamically-picked FM chunk has a tiny program and `hua fm <file>` includes it
chk_chunk() {
  ch="$1"; want="$2"; code="$3"
  n=$((n+1))
  printf '%s\n' "$code" >"$T/ch_${ch}.hua"
  "$H" fm "$T/ch_${ch}.hua" >"$T/ch_${ch}.out" 2>&1 || { echo "FAIL fm chunk $ch: hua fm exited $?"; bad=1; return; }
  grep -Fq -- "$want" "$T/ch_${ch}.out" || { echo "FAIL fm chunk $ch: output lacks '$want'"; bad=1; }
}
chk_chunk data 'Construct records' 'data Pt
    x Int
end'
chk_chunk when 'Pattern match with' 'rule f(x Int?) Int
    when x
        Hold(v) => v
        Absent => 0
    end
end'
chk_chunk use 'Multi-file modules:' 'use path'
chk_chunk result 'Option `T?`' 'rule f() Int fails Text
    Pass(1)
end'
chk_chunk round 'Rounding ties' 'rule f() Float
    1.5.round(0)
end'
chk_chunk peritem '`.keep`' 'rule d(x Int) Int
    x * 2
end
rule f() [Int]
    [1].map(d)
end'
chk_chunk sorting 'Sorting:' 'rule f() [Int]
    [2, 1].sorted
end'
chk_chunk maps 'Maps `{K: V}`' 'rule f() {Text: Int}
    {"a": 1}
end'
chk_chunk sets 'Sets `{T}`' 'rule f() {Int}
    {1, 2}
end'
chk_chunk bytes '`Bytes(' 'rule f() Bytes
    Bytes("a")
end'
chk_chunk text '`.trim`' 'rule f() Text
    "a ".trim
end'
chk_chunk io 'sys.out' 'rule main(sys)
    sys.out.print("a")
end'
chk_chunk appdir 'app_dir' 'rule main(sys)
    _ = sys.app_dir
end'
chk_chunk fs 'sys.files' 'rule main(sys)
    _ = sys.files.exists("a")
end'
chk_chunk fsstream 'streaming' 'rule main(sys)
    _ = sys.files.open("a")
end'
chk_chunk path 'path.join' 'use path
rule f() Text
    path.join("a", "b")
end'
chk_chunk time 'sys.clock' 'rule main(sys)
    _ = sys.clock.now_ms()
end'
chk_chunk rand 'sys.random' 'rule main(sys)
    _ = sys.random.int(1, 2)
end'
chk_chunk json 'json.emit' 'rule f() Text
    json.emit(1)
end'
chk_chunk csv 'csv.parse' 'rule f() Text
    csv.emit([["a"]])
end'
chk_chunk regex 'regex.matches' 'rule f() Bool fails regex.Error
    regex.matches("a", "a")
end'
chk_chunk http 'sys.http' 'rule main(sys)
    _ = sys.http.get("http://x")
end'
chk_chunk proc 'sys.proc' 'rule main(sys)
    _ = sys.proc.run_shell("true")
end'
chk_chunk net 'sys.net' 'rule main(sys)
    _ = sys.net.listen("127.0.0.1:0")
end'
chk_chunk local 'sys.local' 'rule main(sys)
    _ = sys.local.listen("/tmp/x")
end'
chk_chunk signal 'sys.signals' 'rule main(sys)
    _ = sys.signals.requested()
end'
chk_chunk dialogs 'sys.dialogs' 'rule main(sys)
    _ = sys.dialogs.available()
end'
chk_chunk hash 'hash.sha256' 'rule f() Text
    hash.sha256("a")
end'
chk_chunk math 'math.sqrt' 'use math
rule f() Float
    math.sqrt(4.0)
end'
chk_chunk bits 'bits.and' 'use bits
rule f() Int
    bits.and(1, 3)
end'
chk_chunk ai 'sys.model' 'rule main(sys)
    _ = sys.model.ask("hi")
end'
chk_chunk gzip 'gzip.pack' 'use gzip
rule f() Bytes
    gzip.pack(Bytes("a"))
end'
chk_chunk keyring 'sys.secrets' 'rule main(sys)
    k = sys.secrets
    _ = k
end'
chk_chunk sound 'sys.mic' 'rule main(sys)
    k = sys.mic
    _ = k
end'
chk_chunk env 'sys.vars' 'rule main(sys)
    _ = sys.vars.get("HOME")
end'
chk_chunk ui 'ui.Ui' 'rule main(sys)
    _ = sys.ui.screens()
end'
echo "fm_loader: $n checks, $([ $bad -eq 0 ] && echo 0 || echo some) failed"
[ $bad -eq 0 ]
