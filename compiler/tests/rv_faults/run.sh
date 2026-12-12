#!/bin/sh
# Fault regression checks: each program must stop with the named fault (exit code non-zero, message on stderr).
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
chk as_float_text "fault[R813]: value is not a number"
chk as_float_text_sub "fault[R813]: value is not a number"
chk clock_sleep_overflow "fault[R801]: integer overflow"
chk pad_start_huge "fault[R809]: text too long"
chk range_huge "fault[R809]: range too large"
chk tag_param_int "fault[R813]: expected Int, found Text"
chk tag_text_receiver "fault[R813]: expected Text, found Int"
chk tag_list_elem "fault[R813]: expected Int, found Text"
chk tag_add_text_int "fault[R813]: expected Int, found Text"
chk tag_len_int "fault[R813]: expected a list, map or Text, found Int"
chk tag_return_int "fault[R813]: expected Int, found Text"
chk tag_map_value "fault[R813]: expected Int, found Text"
chk tag_float_param "fault[R813]: expected Float, found Bool"
chk tag_bool_cond "fault[R813]: expected Bool, found Int"
chk tag_each_int "fault[R813]: expected a list, map or Text, found Int"
chk tag_if_int "fault[R813]: expected Bool, found Int"
chk tag_ctor_arg "fault[R813]: expected Int, found Text"
chk tag_field_assign "fault[R813]: expected Text, found Int"
chk tag_div_text "fault[R813]: expected Int, found Text"
chk tag_range_text "fault[R813]: expected Int, found Text"
chk tag_compare_text "fault[R813]: expected Int, found Text"
chk tag_index_assign "fault[R813]: expected a list or map, found Int"
chk tag_rem_text "fault[R813]: expected Int, found Text"
chk tag_neg_text "fault[R813]: expected Int, found Text"
chk tag_add_elem "fault[R813]: expected Int, found Text"
chk tag_index_text "fault[R813]: expected Int, found Text"
chk tag_join_int "fault[R813]: expected a list, found Int"
chk tag_upper_int "fault[R813]: expected Text, found Int"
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
exit $bad
