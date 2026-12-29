# Miscompile regression tests

Each file here once compiled but produced a wrong result. The `>>` examples state the correct answer, so `hua test <file>` must pass on every one. They stay so those bugs cannot come back.

| file | what it guards |
|---|---|
| c2.hua, d_qmethod.hua, g_qtail.hua | `?` nested inside a call, method or expression (`f(g()?)`, `g()?.len`, tail `Pass(f(t)? + 1)`) |
| d_chain.hua | chained comparison `0 <= i < n` |
| e_namedswap.hua | named record arguments in any order |
| d_eachtext.hua, d_eachmap.hua | `each` over a Text and over a map |
| d_subassign.hua, e_fieldsub.hua | compound assignment (`-=`, `*=`, `/=`) on indexes and fields |
| g_floatint.hua | compound operators on a Float with an Int value |
| d_bareend.hua, d_bareend2.hua, e_nothing1.hua, e_nothing2.hua | a `fails E` rule that just ends, or a bare `return` |
| fails_bare_value.hua, fails_bare_return.hua, fails_pass_value.hua | a `fails E` rule that ends in, or `return`s, a bare value must be rejected (it crashed at runtime); `fails_pass_value.hua` is the correct `Pass(...)` form with `>>` examples |
| h_whenfloat.hua | Float fields bound by a `when` arm multiply as Floats (`w * h` used integer multiply and faulted) |
| unknown_methods.hua | look-alike methods (`.push`, `.size`, `.length`) must be rejected by `hua check` with a hint; it has no `>>` examples |
| hint_hash_comment.hua, hint_dash_comment.hua, hint_fstr_quote.hua, hint_inline_if.hua | foreign-syntax mistakes (`#`/`--` comments, `\"` inside an f-string `{}`, inline `if` value) must be rejected with a hint naming the Hooah form; no `>>` examples |
| assign_type_change.hua, ctor_field_type.hua, example_not_bool.hua | an assignment that changes a variable's type, a constructor argument of the wrong type, and a `>>` example that is not a Bool must be rejected |
| sum_text_list.hua, sorted_records_no_key.hua, json_emit_result.hua | `.sum` on Text, `.sorted` of records with no key (kept the old order), and `json.emit` of a result (printed `null`) must be rejected |
| if_no_else_tail.hua, when_no_default.hua | a rule that can fall off its end with no value (`if` with no `else`, or a literal `when` with no `_`) must be rejected |
| shadow_loop_var.hua | a loop variable named like a live variable must be rejected (`return` inside it freed the wrong value) |
| todo_last_line.hua | a rule whose last line is `todo` must compile (it produced invalid C) |
| while_true_break_tail.hua, loop_widen_index.hua, sys_param_non_main.hua | a value-returning rule ending in `while true` that can `break`, a Float index created by `/=` later in a loop body, and a parameter named `sys` outside `main` must all be rejected |
| nested_variant_pattern.hua | a variant name inside a pattern (`Pass(Happy)`) bound a variable and matched every value; it is now a nested pattern |
| rv_empty_body.hua, rv_bare_return.hua, rv_ifarm_type.hua, rv_nested_arm_no_else.hua, rv_ends_in_assign.hua | a value rule with an empty body, a bare `return`, an `if` arm ending in the wrong type, an inner `if` with no `else` on a return path, or a path ending in an assignment must be rejected |
| rv_when_option.hua, rv_when_result.hua, rv_when_bool.hua, rv_when_choice.hua | a last `when` over an Option, Result, Bool or choice that misses a case (and has no `_`) must be rejected |
| rv_try_no_fails.hua, rv_try_err_type.hua, rv_try_option_in_fails.hua | `?` in a rule that cannot fail, with an error type unlike the rule's `fails` type, or on an Option inside a `fails` rule must be rejected |
| rv_pass_payload.hua, rv_fail_payload.hua | `Pass(x)` / `Fail(e)` whose payload is not the declared `T` / `E` must be rejected |
| rv_field_assign.hua, rv_ctor_named_type.hua, rv_ctor_named_swap_type.hua, rv_variant_count.hua, rv_variant_type.hua | a field assigned the wrong type, named constructor arguments of the wrong type, and a variant constructor with the wrong number or type of values must be rejected |
| rv_list_literal.hua, rv_map_literal.hua | a list or map literal mixing item types must be rejected |
| rv_const_assign.hua, rv_const_index_assign.hua | assigning to a module constant (`LIMIT += 1`, `NAMES[0] = ..`) must be rejected |
| rv_break_outside.hua, rv_continue_outside.hua | `break` / `continue` outside a loop must be rejected |
| rv_sorted_arity.hua | `.sorted(key)` with a key rule that does not take exactly 1 parameter must be rejected |
| rv_option_bare.hua | a rule declared `T?` that ends in a bare `T` must be rejected (write `Hold(..)`) |
| rv_type_args_str.hua | a text literal inside `json.parse<...>` (C injection) must be rejected |
| rv_not_chain.hua, rv_nest_deep.hua | more than 200 `not` in a row, or blocks nested more than 200 deep, must be rejected with a message instead of crashing |
| rv_big_literal.hua, rv_bad_escape.hua, rv_ident_ascii.hua | an Int literal beyond 64 bits, an unknown string escape (`"\0"`, `"\x"`) and a non-ASCII identifier (emoji) must be rejected by `hua check`; no `>>` examples |
| rv_shape_inject.hua | a quote or `)` inside `json.parse<"...">` text must stay inside the generated C string literal (it used to break out and make invalid C) |
| s3_const_add.hua, s3_const_pop.hua, s3_const_remove_at.hua, s3_const_map_remove.hua, s3_const_nested_add.hua, modconst/s3_module_const.hua (with modconst/const_mod.hua) | a constant list or map (also one inside a constant, or one of another module) changed with `.add`, `.pop`, `.remove_at`, `.remove` or an index store must be rejected (the constant kept growing and leaked) |
| dup_param.hua, data_rule_same_name.hua, choice_rule_same_name.hua | two parameters with one name (the C compiler failed), and a data type or choice sharing a name with a rule (the record silently won) must be rejected |
| option_lt_int.hua | an Option compared with `<` `<=` `>` `>=` (`xs.first < 5`, silently false) must be rejected |
| map_remove_literal.hua, list_remove_item.hua, sorted_bad_key.hua | `.remove(k)` on a map literal (it ran the file method), `.remove(x)` on a list, and a number as a `.sorted` key must be rejected |
| add_wrong_type.hua, add_float_to_ints.hua, index_set_key_type.hua, index_set_value_type.hua, index_set_list_type.hua, index_read_key_type.hua | a value or key of the wrong type stored in (or looked up from) a typed list or map (`xs.add("three")` on `[Int]`, `m[5] = 2` on `{Text: Int}`) must be rejected |
| fstring_line.hua, fstring_unknown_name.hua | an error inside an f-string must report the line of the f-string, not line 1 (`compiler/tests/diag_lines/run.sh` checks the line number in the message) |
| calls/call_*.hua | the S4 sweep: every wrong call of a documented built-in (wrong argument count, or an argument of the wrong kind, on Text, list, map, number and Option methods, `fs`, `path`, `time`, `rand`, `io`, `json`, `csv`, `regex`, `http`, `proc`, `ai`, `hash`, `base64`, `Int(..)`, `Float(..)`, `Text(..)`, `Pass`, `Hold`) must be rejected with a message; each of these used to crash, hang, return `Nothing` or store a wrong value |
| p1_pat_extra_binds.hua, p1_pat_hold_binds.hua, p1_pat_pass_binds.hua, p1_pat_fail_binds.hua, p1_pat_absent_bind.hua, p1_pat_fs_binds.hua, p1_pat_fs_failed_binds.hua, p1_pat_ai_binds.hua | a `when` pattern naming more values than its variant has (`P(a, b, z)` on a one-field variant, `Hold(a, b)`, `Absent(x)`, `fs.NotFound(p, q, r)`) must be rejected (it read past the end of the fields) |
| p1_pluseq_list.hua, p1_pluseq_field_list.hua, p1_pluseq_map.hua, p1_pluseq_index_list.hua | `+=` on a list or map (variable, field or element) must be rejected with a `.concat` / `m[k] = v` hint (it turned the list into a garbage Float) |
| p1_rule_value.hua, p1_module_value.hua, p1_type_value.hua, p1_sys_value.hua, p1_sys_arg.hua | a rule, module or data name, or `sys`, used as a value (and `sys` passed to a helper) must be rejected (invalid C) |
| p1_bare_variant.hua, p1mod/p1_bare_variant_mod.hua (with p1mod/pv_mod.hua) | a variant that declares fields written without its values (`x = B`, `mod.Circle`) must be rejected (null dereference on match) |
| p1_main_extra_param.hua, p1_main_no_sys.hua, p1_main_returns_int.hua, p1_no_main.hua, p1_empty_file.hua | `main` must take exactly `sys` and return Nothing (or `fails E`); a file with no `main` or an empty file must be rejected by `hua check` / `build` / `run` (not by `hua test`) |
| p1_when_list_field.hua, p1_when_field_to_param.hua | a name bound by a `when` arm has the field's declared type for every type (a `[Int]` field is a list, not an open `?`) |
| p1_empty_list_mixed_add.hua, p1_empty_list_mixed_branches.hua, p1_empty_list_loop_mixed.hua, p1_empty_map_mixed_keys.hua, p1_empty_map_mixed_values.hua, p1_absent_mixed.hua | `[]`, `{}` and `Absent` take their type from the first `add` / `m[k] = v` / `Hold(..)`; a later (or sibling-branch) store of another kind must be rejected |
| p1_names_ok.hua, p1_first_use_ok.hua | the legitimate forms next to those checks must keep compiling: a rule name as a `.sorted` key, `sys.out` passed to a helper, bare variants with no fields, `[]` / `{}` / `Absent` filled in loops and branches |
| p2_when_typo_choice.hua, p2_when_typo_option.hua, p2_when_typo_result.hua, p2_when_typo_bool.hua, p2_when_foreign_arm.hua | a `when` arm that is not a case of the head's type (`Grn`, `Hodl`, `Pas`, `ture`, a variant of another choice) must be rejected; it used to count as a catch-all and the rule returned Nothing |
| p2_when_typo_unknown_head.hua | a misspelt arm (`Pas`) over a value whose type the checker does not know (untyped `json.parse`) must still be rejected: the name must exist as `Pass` / `Fail` / `Hold` / `Absent`, a variant or a record |
| p2_when_empty.hua | a `when` with no arms must be rejected |
| p2_when_float_arm.hua, p2_when_dup_arm.hua, p2_when_dup_default.hua, p2_when_dup_variant.hua, p2_when_lit_on_choice.hua, p2_when_text_on_int.hua | a Float literal arm (it never matched), an arm written twice (also `_` twice), and a literal arm whose kind does not fit the head (`2 =>` on a choice, `"1" =>` on an Int) must be rejected |
| p2_when_arms_ok.hua | the legitimate arms next to those checks: negative Int literals, Text and Bool literals, record patterns, Option and Result arms, `fs.NotFound(p)` on an `fs.Error` |
| p2_ok_or_type.hua, p2_ok_or_type_rec.hua, p2_or_err_type.hua | `.ok_or(e)?` / `.or_err(e)?` whose `e` does not fit the rule's `fails` type must be rejected |
| p2_ok_or_fits.hua | `.ok_or(..)` / `.or_err(..)` with a Text, record or choice error that matches the rule's `fails` type |
| p2_ok_or_stdlib_err.hua | `.ok_or(fs.NotFound(..))?`, `.or_err(fs.Denied(..))?` and `.ok_or(ai.Unavailable(..))?` in rules that fail with `fs.Error` / `ai.Error` stay legal |
| regex_dropped_bare.hua, regex_unhandled_value.hua, regex_arm_typo.hua, regex_arm_binds.hua, regex_each_result.hua, regex_pass_result.hua, regex_or_option.hua, regex_each_list_result.hua | the regex functions return `T fails regex.Error`: a bare call statement drops the failure, a result used as a plain Bool is rejected, and a misspelt or wrongly bound `regex.BadPattern` arm is rejected, `each` over a result (also `files.list(d)`), `Pass(<result>)` into a list slot and `.or("")` on a `Text? fails E` result (it stays a `Text?`) are rejected; before, each compiled and silently looped over nothing, or stored a nested Pass, or faulted at run time (see also `compiler/tests/regex_result.hua`) |
| p2mod/p2_when_arms_module.hua (with p2mod/p2_shapes_mod.hua) | `when` arms over a choice or record of another module, bare or written `module.Name`, stay legal |
| p2_drop_result_rule.hua, p2_drop_result_fs.hua, p2_drop_result_tail.hua | a call that can fail (a `fails` rule, `files.remove`, `files.move`) used as a bare statement, also as the last line of a rule that cannot fail, must be rejected |
| p2_drop_result_ask.hua | `.ask<T>(..)`, `json.parse<T>(..)` and `csv.parse(..)` used as a bare statement must be rejected like any other call that can fail |
| p2_drop_result_ok.hua | the forms that stay legal: `_ = call()`, `call()?`, a fallible call as the last line of a `fails` rule (also inside `if`/`when`), a handled `when`, and a dropped Option |
| p2_neg_literal_method.hua | `-2.5.floor` is `(-2.5).floor` (`-3`), `-5.abs` is `5`: a sign written right before a number belongs to the number; `-x.abs` still negates the result |
| p2_chain_mixed.hua, p2_chain_eq.hua, p2_chain_mixdir.hua, p2_chain_ok.hua | a comparison chain may only use `<` / `<=` or `>` / `>=` all pointing one way; `1 < 2 == true` (was `false`), `a == b == c` and `a < b > c` must be rejected, `0 <= i < n` and `a > b >= c` stay |
| p2_dup_variant_choices.hua, p2_dup_variant_same.hua | a variant name declared in two choices, or twice in one choice, must be rejected (the later one silently won) |
| p2_range_text.hua, p2_range_bool.hua, p2_range_option.hua, p2_range_ok.hua | range bounds must be Int (`"a".."c"` and `0..true` ran 65 and 1 times); Int bounds, `.or(0)` and unknown-typed bounds stay legal |
| p2_slice_text_bound.hua, p2_slice_bool_bound.hua | slice bounds must be Int (`xs["a"..2]`, `xs[0..true]` were accepted), like range bounds |
| p2_assign_call.hua, p2_assign_literal_index.hua, p2_assign_len.hua, p2_assign_call_field.hua, p2_assign_ok.hua | an assignment whose left side is not a variable, field or list/map slot (`f() = 1`, `[1][0] = 2`, `"a".len = 3`, `mk().n = 4`) must be rejected (it did nothing); the real places stay legal |
| p2_sorted_unknown_field.hua, p2_sorted_field_on_int.hua, p2_sorted_ok.hua | `.sorted(.field)` naming a field the items do not have (or on a list of plain values) must be rejected (the order was left unchanged) |
| p2_desc_var.hua, p2_desc_param.hua, p2_desc_loop.hua | `desc` is reserved for `.sorted(desc)`: a variable, parameter, loop variable or pattern name `desc` must be rejected (the sort ignored it) |
| p2_data_named_text.hua, p2_choice_named_int.hua, p2_variant_named_pass.hua, p2_data_named_hold.hua | a data type or choice named like a built-in type (`Text`, `Int`, `Float`, `Bool`, `Nothing`, `System`), a variant named `Pass` / `Fail` / `Hold` / `Absent`, and a data type that cannot be told from `Pass(x)` / `Fail(x)` / `Hold(x)` / `Absent` by its field count must be rejected (`Text(1)` returned Nothing) |
| p2_const_dup.hua, p2_const_call.hua, p2_const_method_call.hua, p2_const_ok.hua | a constant defined twice, or set by a rule or method call (it runs before the other constants exist), must be rejected; literals, arithmetic on other constants, lists, maps and record or variant values stay legal |
| p2_return_value_no_type.hua, p2_return_text_no_type.hua, p2_return_ok.hua | `return 5` in a rule with no return type (the caller received the 5) must be rejected; a bare `return`, `return other_nothing_rule()` and `Pass` / `Fail` in a `fails` rule stay legal |
| p2_eq_int_text.hua, p2_eq_int_list.hua, p2_eq_text_bool.hua, p2_eq_records.hua, p2_eq_ok.hua | `==` / `!=` between types that can never be equal (`count() != "0"` passed vacuously) must be rejected; Int with Float, `T` with `T?`, `Hold(..)`, `Absent`, `Pass(..)`, `Fail(..)`, `[]` stay legal |
| p2_opt_method_int.hua, p2_is_hold_int.hua, p2_is_pass_text.hua, p2_ok_or_int.hua, p2_opt_method_ok.hua | `.or(..)`, `.ok_or(..)`, `.or_err(..)`, `.is_hold` and friends on a plain Int, Text, list or record (`n.ok_or("e")` returned `Fail`) must be rejected; real Options and Results (also a variable that holds `json.parse<T>(..)` or `.ok_or(..)`) stay legal |
| nul_in_source.hua | a source file with a NUL byte (it was cut at the NUL with no message) must be rejected: "the file contains a NUL byte"; no `>>` examples |
| float_literal_inf.hua | a Float literal that is not a finite 64-bit double (a 400-digit literal became C `inf`) must be rejected: "float literal is out of range"; no `>>` examples |
| use_entry_reserved.hua | `use entry` (`entry` is the internal name of the program's own file, used in every generated C name) must be rejected: "module name `entry` is reserved" |
| when_hold_over_result.hua | `Hold`/`Absent` arms over a `Text?!regex.Error` value (a Result whose value is an Option) must be rejected: its arms are `Pass`/`Fail`; it used to compile and the rule returned Nothing |
| is_hold_on_result.hua | `.is_hold` / `.is_absent` on a Result (`regex.find(..).is_hold`, type `Text?!regex.Error`) must be rejected: it is `Pass(Hold(..))`, never `Hold`, so the test was always false |
