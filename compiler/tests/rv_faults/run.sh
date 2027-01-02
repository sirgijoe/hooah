#!/bin/sh
# Fault regression checks: each program must stop with the named fault (exit code non-zero, message on stderr).
# Since S11 typed code generation is the default: plain chk calls run typed, the loops below run HUA_TYPED=0 (boxed) and HUA_TYPED=1 (typed, same as unset).
# Run from the repo root after ./bootstrap.sh:  sh compiler/tests/rv_faults/run.sh
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
D="$ROOT/compiler/tests/rv_faults"
bad=0
chk() {  # file, expected fault text
    out=$("$ROOT/hua.sh" run "$D/$1.hua" 2>&1); rc=$?
    case "$out" in *"$2"*) [ $rc -ne 0 ] && { echo "ok   $1"; return; } ;; esac
    echo "FAIL $1 (rc=$rc): $out"; bad=1
}
chk floor_big "fault[R801]: integer overflow"
chk ceil_big "fault[R801]: integer overflow"
chk int_of_float "fault[R801]: integer overflow"
chk float_div_zero "fault[R802]: division by zero"
chk float_div_zero_float "fault[R802]: division by zero"
chk clock_sleep_overflow "fault[R801]: integer overflow"
chk pad_start_huge "fault[R809]: text too long"
chk range_huge "fault[R809]: range too large"
chk bytes_index_range "fault[R803]: bytes index out of range"
chk bytes_slice_range "fault[R803]: bytes slice out of range"
chk math_sqrt_neg "fault[R814]: math domain error"
chk float_sqrt_neg "fault[R814]: math domain error"
chk math_log_zero "fault[R814]: math domain error"
chk math_log10_neg "fault[R814]: math domain error"
chk math_log2_zero "fault[R814]: math domain error"
chk math_asin_range "fault[R814]: math domain error"
chk math_acos_range "fault[R814]: math domain error"
chk math_pow_nan "fault[R814]: math domain error"
chk math_pow_zero_neg "fault[R814]: math domain error"
chk pow_int_neg "fault[R814]: math domain error"
chk pow_int_big "fault[R801]: integer overflow"
chk pow_int_low "fault[R801]: integer overflow"
chk math_exp_big "fault[R806]: result is not a finite number"
chk math_floor_big "fault[R801]: integer overflow"
chk math_ceil_big "fault[R801]: integer overflow"
chk math_round_big "fault[R801]: integer overflow"
chk math_abs_int_min "fault[R801]: integer overflow"
chk math_clamp_f_bad "fault[R814]: math domain error"
chk math_clamp_i_bad "fault[R814]: math domain error"
# bits module: a shift count outside 0..63 faults R814, HUA_TYPED=0 (boxed) and HUA_TYPED=1 (typed, the default)
for tmode in 0 1; do
    for b in shl_neg shl_64 shl_min shr_neg shr_64; do HUA_TYPED=$tmode chk bits_$b "fault[R814]: bits shift count outside 0..63"; done
done
# S13: a Float digit count computed at run time must be 0..15
chk fixed_digits_big "fault[R814]: digit count outside 0..15"
chk fixed_digits_neg "fault[R814]: digit count outside 0..15"
chk round_digits_big "fault[R814]: digit count outside 0..15"
# S15 item 1: sys.exit(n) ends the program with exit code n (0..255); 256 is fault R814; output printed before it is kept (HUA_TYPED=0 and 1)
chk_exit() {  # file, env code, expected exit code, expected output text
    for tmode in 0 1; do
        exe=$(mktemp "${TMPDIR:-/tmp}/rvexit.XXXXXX")
        if ! HUA_TYPED=$tmode "$ROOT/hua.sh" build "$D/../s15/$1.hua" -o "$exe" >/dev/null 2>&1; then echo "FAIL $1 (build, HUA_TYPED=$tmode)"; bad=1; rm -f "$exe"; continue; fi
        out=$(HUA_EXIT_CODE="$2" "$exe" 2>&1); rc=$?
        rm -f "$exe"
        case "$out" in *"$4"*) [ $rc -eq "$3" ] && { echo "ok   $1 code=$2 (HUA_TYPED=$tmode)"; continue; } ;; esac
        echo "FAIL $1 code=$2 (HUA_TYPED=$tmode, rc=$rc): $out"; bad=1
    done
}
chk_exit exit_probe 0 0 "after"
chk_exit exit_probe 7 7 "before"
chk_exit exit_probe 255 255 "before"
chk_exit exit_range 0 1 "fault[R814]: exit code outside 0..255"
# S15 item 4: binary stdin and stdout (every byte value, CR, LF, NUL, Ctrl-Z, no newline change), HUA_TYPED=0 and 1
for tmode in 0 1; do
    exe=$(mktemp "${TMPDIR:-/tmp}/rvio.XXXXXX"); inp=$(mktemp "${TMPDIR:-/tmp}/rvio.XXXXXX"); got=$(mktemp "${TMPDIR:-/tmp}/rvio.XXXXXX"); want=$(mktemp "${TMPDIR:-/tmp}/rvio.XXXXXX")
    if ! HUA_TYPED=$tmode "$ROOT/hua.sh" build "$D/../s15/stdio_bytes.hua" -o "$exe" >/dev/null 2>&1; then echo "FAIL stdio_bytes (build, HUA_TYPED=$tmode)"; bad=1; rm -f "$exe" "$inp" "$got" "$want"; continue; fi
    { printf 'hd\r\n'; i=0; while [ $i -lt 256 ]; do printf "\\$(printf %03o $i)"; i=$((i+1)); done; printf '\r\n\032\000end'; } > "$inp"
    "$exe" < "$inp" > "$got" 2>/dev/null; rc=$?
    n=$(( $(wc -c < "$inp") - 4 ))
    { printf 'head=hd rest=%s\n' "$n"; tail -c +5 "$inp"; printf '\000\n'; } > "$want"
    if [ $rc -eq 0 ] && cmp -s "$got" "$want"; then echo "ok   stdio_bytes (HUA_TYPED=$tmode, $n bytes)"; else echo "FAIL stdio_bytes (HUA_TYPED=$tmode, rc=$rc)"; bad=1; fi
    "$exe" < /dev/null > "$got" 2>/dev/null; rc=$?
    { printf 'head= rest=0\n\000\n'; } > "$want"
    if [ $rc -eq 0 ] && cmp -s "$got" "$want"; then echo "ok   stdio_bytes empty stdin (HUA_TYPED=$tmode)"; else echo "FAIL stdio_bytes empty stdin (HUA_TYPED=$tmode, rc=$rc)"; bad=1; fi
    rm -f "$exe" "$inp" "$got" "$want"
done
# S15 item 5: proc.with_env adds names to the child environment (run, run_args, start), keeps the parent's, chains; a bad name fails the call (HUA_TYPED=0 and 1)
for tmode in 0 1; do
    got=$(HUA_TYPED=$tmode HUA_S15_PARENT=parent HUA_S15_OVER=parentover "$ROOT/hua.sh" run "$D/../s15/proc_with_env.hua" 2>&1 | grep -v '^compiled ')
    want='parent/over/new/
parent/chained/new/later
parent/parentover/
new
failed: proc: bad environment name'
    if [ "$got" = "$want" ]; then echo "ok   proc_with_env (HUA_TYPED=$tmode)"; else echo "FAIL proc_with_env (HUA_TYPED=$tmode): $got"; bad=1; fi
done
chk deep_recursion "fault[R815]: recursion too deep"
chk deep_recursion "in entry.down (line 3)"
# S10 F6: the temporaries of a range bound with `.or` are swept each pass, so the program fits in a small address space (HUA_TYPED=0 and 1).
chk_mem() {  # file, address-space limit in KB, expected output
    # macOS refuses `ulimit -v`: run there without the limit, so only the output and exit code are checked (Linux enforces it)
    limit=$2; note=""
    (ulimit -v "$2") >/dev/null 2>&1 || { limit=""; note=", no memory limit here"; }
    for tmode in 0 1; do
        exe=$(mktemp "${TMPDIR:-/tmp}/rvmem.XXXXXX")
        if ! HUA_TYPED=$tmode "$ROOT/hua.sh" build "$D/$1.hua" -o "$exe" >/dev/null 2>&1; then echo "FAIL $1 (build, HUA_TYPED=$tmode)"; bad=1; rm -f "$exe"; continue; fi
        out=$( (if [ -n "$limit" ]; then ulimit -v "$limit"; fi; "$exe") 2>&1 ); rc=$?
        rm -f "$exe"
        if [ "$out" = "$3" ] && [ $rc -eq 0 ]; then echo "ok   $1 (HUA_TYPED=$tmode$note)"; else echo "FAIL $1 (HUA_TYPED=$tmode, rc=$rc): $out"; bad=1; fi
    done
}
chk_mem range_or_temp_growth 60000 2000000
HUA_PLUGIN_ROOT="$ROOT/plugins" chk native_unfailable "fault[R821]: native rule"
chk deep_data_eq "fault[R815]: recursion too deep"
# operand order: the leftmost fault wins. These fail with gcc (it runs call arguments right to left) unless the generator orders the operands, so they run with `cc` when there is one.
chk_cc() {
    if command -v cc >/dev/null 2>&1; then HUA_CC=cc chk "$@"; else chk "$@"; fi
}
chk_cc order_call_then_div "fault[R801]: integer overflow"
chk_cc order_div_then_mul "fault[R802]: division by zero"
# S10 F2: properties and conversions that fault by themselves are ordered too (floor, abs, Int(f), sum), and a map miss (R804) differs from a list index (R803); HUA_TYPED=0 (boxed) and HUA_TYPED=1 (typed, the default)
for tmode in 0 1; do
    HUA_TYPED=$tmode chk_cc order_floor_then_call "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk_cc order_abs_then_call "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk_cc order_intconv_sum "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk_cc order_map_then_list_index "fault[R804]: key is not in the map"
    # range bounds, the receiver of a method, an assignment target, an in-place method, and faults that differ only in the kind of value
    HUA_TYPED=$tmode chk_cc order_range "fault[R802]: division by zero"
    HUA_TYPED=$tmode chk_cc order_range_plain "fault[R802]: division by zero"
    HUA_TYPED=$tmode chk_cc order_receiver "fault[R803]: list index out of range"
    HUA_TYPED=$tmode chk_cc order_quiet_arg "fault[R803]: list index out of range"
    HUA_TYPED=$tmode chk_cc order_target_index "fault[R802]: division by zero"
    HUA_TYPED=$tmode chk_cc order_place_late "fault[R802]: division by zero"
    HUA_TYPED=$tmode chk_cc order_text_then_list "fault[R803]: text index out of range"
    HUA_TYPED=$tmode chk_cc order_div_overflow "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk_cc order_moved_sibling "fault[R802]: division by zero"
done
# H3 S3: raw operators and conditions fault exactly like boxed code, HUA_TYPED=0 (boxed) and HUA_TYPED=1 (typed, the default)
for tmode in 0 1; do
    HUA_TYPED=$tmode chk typed_cond_ovf "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk typed_while_ovf "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk typed_float_inf "fault[R806]: result is not a finite number"
    HUA_TYPED=$tmode chk typed_div_zero "fault[R802]: division by zero"
    HUA_TYPED=$tmode chk typed_local_ovf "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk typed_local_finf "fault[R806]: result is not a finite number"
    HUA_TYPED=$tmode chk typed_call_ovf "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk typed_arg_ovf "fault[R801]: integer overflow"
    HUA_TYPED=$tmode chk typed_float_ret_inf "fault[R806]: result is not a finite number"
    for extra in "x" "x y"; do   # one argument: Int / Int by zero; two: the remainder
        out=$(HUA_TYPED=$tmode "$ROOT/hua.sh" run "$D/typed_div_zero.hua" -- $extra 2>&1); rc=$?
        case "$extra" in x) want="fault[R802]: division by zero" ;; *) want="fault[R802]: remainder of division by zero" ;; esac
        case "$out" in *"$want"*) [ $rc -ne 0 ] && echo "ok   typed_div_zero ($extra, HUA_TYPED=$tmode)" || { echo "FAIL typed_div_zero (rc=0)"; bad=1; } ;; *) echo "FAIL typed_div_zero ($extra, HUA_TYPED=$tmode): $out"; bad=1 ;; esac
    done
done
# a program that must run to the end and print this text (exit 0)
chk_ok() {
    out=$("$ROOT/hua.sh" run "$D/$1.hua" 2>&1); rc=$?
    case "$out" in *"$2"*) [ $rc -eq 0 ] && { echo "ok   $1"; return; } ;; esac
    echo "FAIL $1 (rc=$rc): $out"; bad=1
}
chk_ok regex_bad_paren "regex_bad_paren ok: unmatched parenthesis"
chk_ok regex_bad_class "regex_bad_class ok: unclosed character class"
chk_ok regex_bad_backslash "regex_bad_backslash ok: trailing backslash"
chk_ok regex_bad_repeat "regex_bad_repeat ok: nothing to repeat"
chk_ok regex_bad_range "regex_bad_range ok: repeat range is backwards"
chk_ok unzip_atomic "unzip_atomic ok"
chk_ok read_nul "read_nul ok"
chk_ok scoped_denied "scoped_denied ok"
chk_ok bytes_real_file "bytes_real_file ok"
chk_ok deep_data "deep_data ok: 1999999"
# finish plan phase 4a (real processes and the real disk; Linux and macOS)
chk_ok proc_lines_real "proc_lines_real ok"
chk_ok proc_bytes_real "proc_bytes_real ok"
out=$("$ROOT/hua.sh" run "$ROOT/compiler/tests/fs_info_copy.hua" 2>&1); rc=$?
case "$out" in *"fs_info_copy ok"*) [ $rc -eq 0 ] && echo "ok   fs_info_copy" || { echo "FAIL fs_info_copy (rc=$rc): $out"; bad=1; } ;; *) echo "FAIL fs_info_copy (rc=$rc): $out"; bad=1 ;; esac
# a global constant that no rule reads is not a leak for LeakSanitizer (needs cc with AddressSanitizer; skipped without it)
if command -v cc >/dev/null 2>&1; then
    ASAN_OPTS=$(sh "$ROOT/tools/san_opts.sh" --cc cc)
    W=$(mktemp); printf '#!/bin/sh\nexec cc -fsanitize=address -fno-omit-frame-pointer -g "$@"\n' >"$W"; chmod +x "$W"
    out=$(HUA_CC="$W" ASAN_OPTIONS="$ASAN_OPTS" "$ROOT/hua.sh" run "$ROOT/compiler/tests/unused_global_list.hua" 2>&1); rc=$?; rm -f "$W"
    case "$out" in *LeakSanitizer*) echo "FAIL unused_global_list (rc=$rc): $out"; bad=1 ;; *"ok"*) [ $rc -eq 0 ] && echo "ok   unused_global_list" || { echo "FAIL unused_global_list (rc=$rc): $out"; bad=1; } ;; *) echo "SKIP unused_global_list (no AddressSanitizer here): $out" | head -3 ;; esac
fi
# an example or a fuzz case that faults leaves no memory behind: what its rules held (texts, lists, maps, records, a fake with a copy, ui.fake windows, a long
# literal built the first time it is read, a loop over a map, values three calls deep) is freed after the fault. Leak checker and leak counter.
if command -v cc >/dev/null 2>&1; then
    F=$(mktemp -d)
    { printf 'use fs\nuse ui\n\ndata Node\n    name Text\n    kids [Node]\n    tags {Text: [Int]}\n    note Text?\nend\n\nrule at(xs [Int], i Int) Int\n    xs[i]\nend\n\n'
      printf 'rule tree(n Int) Node\n    if n <= 0 or n > 5\n        return Node("leaf" + f"{n}", [Node](), {"a": [1, 2]}, Hold("x" + f"{n}"))\n    end\n    Node("n" + f"{n}", [tree(n - 1), tree(n - 1)], {f"k{n}": [n]}, Absent)\nend\n\n'
      printf 'rule deep(t Node, n Int, i Int) Int\n    copy = t\n    copy.kids.add(t)\n    words = copy.name.split("")\n    if n <= 0 or n > 5\n        return at(copy.tags.get("a").or([7]), i)\n    end\n    words.len + deep(copy, n - 1, i)\nend\n\n'
      printf 'rule files(i Int) Int\n    f = fs.fake({"a": "one", "b": "two"})\n    each k from ["a", "b"]\n        body = f.read(k).or("") + k\n        f.write("c" + k, body).or(Nothing)\n        if at([1], i) == 1\n            continue\n        end\n    end\n    0\nend\n\n'
      printf 'rule long(i Int) Int\n    s = "'; i=0; while [ $i -lt 260 ]; do printf '0123456789'; i=$((i+1)); done; printf '"\n    t = s + "!"\n    t.len + at([1], i)\nend\n\n'
      printf 'rule screens(i Int) Int\n    a = ui.fake([0, 0, 800, 600])\n    b = ui.fake([Int]())\n    each u from [a, b]\n        id = u.win_open("w", 200, 100)\n        u.target(id)\n        u.clip(0, 0, 9, 9)\n        u.rect(0, 0, 5, 5, 255)\n        u.control("button", "Save", "", "", 0, 0, 5, 5)\n        u.controls_done()\n    end\n    a.fake_pixel(1, 1) + at([0 - 255], i)\nend\n\n'
      i=0; while [ $i -lt 40 ]; do printf '>> deep(tree(3), 3, 9) == 1\n>> files(4) == 0\n>> long(5) == 0\n>> screens(6) == 0\n'; i=$((i+1)); done
      printf '>> long(0) == 2602\n>> files(0) == 0\n>> deep(tree(1), 1, 0) > 0\n>> screens(0) == 0\n'
      printf 'rule done() Bool\n    true\nend\n'; } >"$F/leak.hua"
    w=0
    for how in "-fsanitize=address -fno-omit-frame-pointer -g" "-DHUA_LEAK_CHECK"; do
        w=$((w+1)); W="$F/cc$w"   # its own path: the runtime cache is keyed by it
        printf '#!/bin/sh\nexec cc %s "$@"\n' "$how" >"$W"; chmod +x "$W"
        out=$(HUA_CC="$W" ASAN_OPTIONS="$ASAN_OPTS" "$ROOT/hua.sh" test "$F/leak.hua" 2>&1)
        case "$out" in *LeakSanitizer*|*AddressSanitizer*|*"LEAK CHECK FAILED"*) echo "FAIL faulting examples leave memory ($how): $(printf '%s\n' "$out" | grep -E 'SUMMARY|LEAK CHECK|ERROR' | head -3)"; bad=1 ;;
            *"164 examples: 4 passed, 160 failed"*) echo "ok   faulting examples free their memory ($how)" ;;
            *) echo "FAIL faulting examples ($how): $(printf '%s\n' "$out" | tail -4)"; bad=1 ;; esac
        out=$(HUA_CC="$W" ASAN_OPTIONS="$ASAN_OPTS" "$ROOT/hua.sh" test --fuzz "$F/leak.hua" 2>&1)
        case "$out" in *LeakSanitizer*|*AddressSanitizer*|*"LEAK CHECK FAILED"*) echo "FAIL faulting fuzz cases leave memory ($how): $(printf '%s\n' "$out" | grep -E 'SUMMARY|LEAK CHECK|ERROR' | head -3)"; bad=1 ;;
            *"fault[R803]"*) echo "ok   faulting fuzz cases free their memory ($how)" ;;
            *) echo "FAIL faulting fuzz cases ($how): $(printf '%s\n' "$out" | tail -4)"; bad=1 ;; esac
    done
    rm -rf "$F"
fi
# the runtime leak counter must stay at zero for a program with a global constant (the immortal table is bookkeeping, not a leak)
if command -v cc >/dev/null 2>&1; then
    W=$(mktemp); printf '#!/bin/sh\nexec cc -DHUA_LEAK_CHECK "$@"\n' >"$W"; chmod +x "$W"
    out=$(HUA_CC="$W" "$ROOT/hua.sh" run "$ROOT/compiler/tests/unused_global_list.hua" 2>&1); rc=$?; rm -f "$W"
    case "$out" in *"LEAK CHECK FAILED"*) echo "FAIL leak_counter_globals (rc=$rc): $out"; bad=1 ;; *) [ $rc -eq 0 ] && echo "ok   leak_counter_globals" || { echo "FAIL leak_counter_globals (rc=$rc): $out"; bad=1; } ;; esac
fi
# B98 (Linux and macOS): a write past the file-size limit returns the usual fs error instead of SIGXFSZ ending the program; a child keeps the default
FL=$(mktemp -d)
if ! "$ROOT/hua.sh" build "$D/file_limit.hua" -o "$FL/prog" >/dev/null 2>&1; then echo "FAIL file_limit (build)"; bad=1
else
    out=$(cd "$FL" && ulimit -f 100 && ./prog 2>&1); rc=$?
    want='write failed: true
child code: 153'
    if [ "$out" = "$want" ] && [ $rc -eq 0 ]; then echo "ok   file_limit"; else echo "FAIL file_limit (rc=$rc): $out"; bad=1; fi
fi
rm -rf "$FL"
# B23/B57: ui.fake refuses a key name no real window sends
for k in f13:F13 made_up:NOT_A_KEY page_down:PAGE_DOWN capital:A ctrl_up:CTRL_UP second:PAUSE; do
    chk "ui_key_${k%:*}" "fault[R814]: ui.fake: no real window sends key:${k#*:}"
done
chk ui_keyup_ctrl "fault[R814]: ui.fake: no real window sends keyup:CTRL_S"
chk ui_key_stale_ctrl "fault[R814]: ui.fake: with Ctrl held a real window sends key:CTRL_S"
chk ui_key_stale_alt "fault[R814]: ui.fake: with Ctrl and Alt held a real window sends key:CTRL_ALT_1"
exit $bad
