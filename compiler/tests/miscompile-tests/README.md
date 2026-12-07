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
