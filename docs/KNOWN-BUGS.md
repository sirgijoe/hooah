# Known bugs and rough edges

Found while testing; not yet fixed. Each has a minimal repro.

## 1. FIXED 2026-12-07: a `fails` rule that returns a bare value passed the checker, then crashed

A rule declared `T fails E` whose last expression is a bare value (no `Pass(...)`) is accepted by the checker. Calling it with `?` then crashes at runtime: the generated C unwraps the result as an option and dereferences a null pointer (segfault on Linux, `0xC0000005` on Windows). Reproduced on Linux with the bootstrapped compiler; address sanitizer points at the `?` unwrap in the caller.

```
rule helper(x Text) Text fails Text
  x
end

rule main(sys) fails Text
  out = helper("hi")?
  sys.out.warn(f"after {out}")
  Pass(Nothing)
end
```

Adding `Pass(x)` in the helper fixes it. The Field Manual says to wrap with `Pass(x)`, so the program was wrong, but the compiler should have rejected it with a message such as "rule `helper` fails Text: the last value must be Pass(...) or Fail(...)". Expected fix: a check in `checker.hua` that a `fails` rule's result expressions are `Pass`/`Fail` (or the checker could wrap them).

**Fix:** `checker.hua` now rejects a bare ok-type value as the last value of, or a `return` in, a `fails` rule (`_bare_ok`, `_check_tail_block`), with the message above. Calls to `.ok_or`, `.or_err`, `.ask` and `.parse` are exempt because the checker types them as their ok type although they yield a Result at runtime. Tests: `compiler/tests/miscompile-tests/fails_bare_value.hua`, `fails_bare_return.hua` (rejected) and `fails_pass_value.hua` (correct form). Checked: self-hosting fixpoint holds, 24 compiler tests pass, the 33 programs that built before still build, and none of the 2,203 training and validation programs changed (164 failed before and after).

Found by porting `aciderix/portable-retro-games` (MIT). The first diagnosis blamed passing `sys.proc` into a helper rule; that was wrong. The proc capability passes fine when the helper returns `Pass(...)`. The helper there (`encode_base64`) ended with bare `res.stdout.trim`.

## 2. FIXED 2026-12-07: Float fields bound by a `when` arm multiplied as integers

Variables bound by a `when` arm over a `choice` were typed `?` by the checker, so `w * h` on two Float fields compiled to integer multiply and faulted with "integer overflow" (`Rect(w, h) => w * h`). A literal on one side (`3.0 * r`) hid it.

**Fix:** `checker.hua` (`_variant_field_ty`) now gives each bound name its declared field type when that is Int, Float, Bool or Text. Test: `compiler/tests/miscompile-tests/h_whenfloat.hua`.

## 3. FIXED 2026-12-07: error messages that did not say what to write instead

| Mistake | Old message | Now says |
| :--- | :--- | :--- |
| `--` or `#` comment | `unexpected top-level -` / `unexpected character #` | comments start with `//` |
| `\"` inside an `f"..."` string | `unclosed string` | bind the value to a variable first, then interpolate it |
| `if` used as an expression (`x = if ... else ... end`) | `unexpected if` | `if` is a statement; assign inside the branches |

The Field Manual also does not state the comment syntax or that `if` is statement-only.

**Fix:** `lexer.hua` and `parser.hua` now give these hints. Tests: `miscompile-tests/hint_*.hua` (rejected). The Field Manual lines are in `docs/FM.md` under Syntax Traps.

## 4. FIXED 2026-12-11: `run_args` with two arguments was accepted, then returned `Nothing`

`runner.run_args(prog, [args])` passes the checker, but `run_args` takes three arguments (program, `[args]`, timeout in ms), and the code generator emits nothing for the two-argument form, so the result is `Nothing`. In a compiled test exe on Windows the same call crashed with `0xC0000005`. `proc.fake` is not at fault: it works with three arguments.

```
rule run_ok(p Text) Int
    runner = proc.fake({"rundll32": "ok"})
    res = runner.run_args("rundll32", [p])
    when res
        Pass(r) => r.code
        Fail(_) => 9
    end
end

>> run_ok("C:\\a.txt") == 0
```

Output on Linux: `FAIL entry: got Nothing, expected 0`.

**Workaround:** pass the timeout: `runner.run_args(prog, [args], 0)` (0 = none).

**Fix:** `checker.hua` now rejects `run` unless it gets exactly one argument and `run_args` unless it gets exactly three arguments (program, `[args]`, timeout in ms; 0 = none), with the message "`run_args` takes 3 arguments ... found N". Tests: `miscompile-tests/run_args_two.hua`, `run_two_args.hua` (rejected).

## 5. OPEN (rough edge): a constant product that overflows is found only at run time

`BIG_A * BIG_B` with `4000000000` for both is 1.6e19, which does not fit in a 64-bit `Int`. The checker accepts it and the program stops at run time with `fault[R801]: integer overflow`; moving the operands into variables faults the same way. The fault is correct; the gap is that nothing is said when the program is checked, even for two literal constants.

```
BIG_A = 4000000000
BIG_B = 4000000000

rule product_const() Int
    BIG_A * BIG_B
end

rule main(sys)
    sys.print(f"{product_const()}")
end
```

**Workaround:** keep products inside the 64-bit range.

## 6. FIXED 2026-12-08: `files.move` onto an existing name, and the fake disk disagreed

The real `files.move` refuses to replace a file that is already there (it keeps both files and fails), but `fs.fake`'s `move` silently overwrote it, so tests passed that failed on the real disk. `fsutil.atomic_write_text` had to park the old file as `.bak` first.

**Fix:** `files.move` still never replaces, now on the fake disk too (`fs.Failed(src, "the destination already exists")`). New `files.replace(src, dst)` moves a file onto `dst` and replaces a file already there (a folder as source or destination is refused; same path is a no-op). Runtime `hua_cap_replace`, checker and codegen only for `fs.Files`/`System`, so Text `.replace` is unchanged. Test: `compiler/tests/files_replace.hua` (the fake examples failed before; the real-disk part runs with `hua run`). Windows and Linux checked.

## 7. PARTLY FIXED 2026-12-11: calls with side effects inside one expression ran in no defined order

The order in which one expression evaluates its calls is whatever the generated C does, and it is not fixed by the language. `xs.pop()` twice in one f-string came out second call first:

```
rule _unsafe() Text
    xs = ["a", "b", "c"]
    f"{xs.pop().or("?")}{xs.pop().or("?")}"
end

>> _unsafe() == "cb"
```

Output on Linux: `FAIL entry: got bc, expected cb`. The same happened with `r.state(id) + "," + r.read(id)` (the `read` ran first).

**Workaround:** bind each call to a variable on its own line, then combine them. The safe form is kept as a passing test: `compiler/tests/call_order_bound.hua`. The Field Manual has one line on it.

**Partial fix:** the code generator now runs calls left to right in the common forms. Still unordered (found in review): a plain read after the last call (`f"{xs.len}{xs.pop()}{xs.len}"`), map literals, ranges, slices, index and assignment targets, and one call plus a plain read (`ys[xs.len - 1] + xs.pop()`). The Field Manual keeps the "bind each call first" line. When two or more operands of an f-string, list literal, call (callee base and arguments) or arithmetic/comparison operator contain a call, the earlier operands are hoisted into temporaries (`_ord_N`) in order (`_needs_order`, `_order_kids`, `_hoist_expr_stmts` in `codegen.hua`). `and`/`or` still short-circuit. Test: `compiler/tests/call_order.hua`. Checked: the compiler reproduces its own output after two bootstrap rounds (the seed `compiler/bootstrap/hua.c` was regenerated), all compiler and miscompile tests give the same results as before, and for the 2,330 training and validation programs 1,524 generate identical C, 648 generate different C with identical test output, and 158 fail with identical messages before and after.

## 8. PARTLY FIXED 2026-12-12: training rows the checker rejects, and an older FM in the training prompts

*Update 2026-12-12: the system prompts in all training files now carry the current `docs/FM.md` sections (row counts unchanged), and the regex rows and `hooah_tra__533` use the new forms. The 146 `hooah_train_5.jsonl` rows described below are still open.*

146 of the 2,226 rows in `hooah_train_5.jsonl` (the `x = Nothing` placeholder later assigned in `when` arms, and an empty type after `.ok_or(..)?` / `.or_err(..)?`) fail `hua check`. `hooah_train_6.jsonl` drops them (2,080 rows) and its system prompts add the Syntax Traps and Control flow lines from `docs/FM.md`. The checker itself is unchanged for those two patterns; whether they should be accepted is still open.

## 9. FIXED 2026-12-11: `.round`, `.fixed`, `.floor`, `.ceil` on an Int read garbage

The checker allowed these on an `Int` but the code generator read the value as a Float (`5.round(1)` gave 0.0). `codegen.hua` now converts with `hua_as_float`. Test: `compiler/tests/int_round.hua`.

## 10. FIXED 2026-12-11: checks added after the 2026-12-11 audit

`checker.hua` now rejects: `?` on a plain value (it segfaulted); `+`, `-`, `*` on Text, list or map operands except Text + Text (`[1] + [2]` hints `.concat`); a number compared with Text, list or map; `and`/`or` on non-Bool values; `in` with a number on the right; a Float used as an index, slice bound or range bound (`xs[xs.len / 2]` faulted and `0..n / 2` ran out of memory; use `div`); `run` with other than 1 argument. `parser.hua` reads `<` as type arguments only after `parse`, `recs` or `ask`, so `i < 5 and n > (8)` parses. Tests: `miscompile-tests/try_plain_value`, `list_plus`, `text_times`, `float_index`, `float_range`, `cmp_int_text`, `and_int`, `in_int`; `tests/less_than_parse.hua`. `Int + Bool` is still accepted on purpose (a training program uses it).

## 11. PARTLY FIXED: found by the 2026-12-11 audits

Fixed in the second pass on 2026-12-11 (each has a test in `compiler\tests` or `compiler\tests\miscompile-tests`):
- `"banana".count("a")` was 0 (now 3); `"7".pad_start(4, "ab")` gave `ababab7` (now `aba7`); `xs.first == 1` was always false (an Option compared with a plain value now compares the inner value).
- `["a", "b"].sum`, `.sorted` on records with no key, and `.min`/`.max` on lists of lists or records are now compile errors (they gave garbage or kept the old order). `json.emit` of a result is a compile error (it printed `null`).
- An assignment that changes a variable's type, a constructor argument of the wrong type, a `>>` example that is not a Bool, a rule that can fall off its end with no value (`if` with no `else`, loop, or literal `when` with no `_`), and `.add`/`.pop`/`.remove_at` on a call result (`mk().pop()` was Nothing) are now compile errors.
- A loop variable or `when` name that reuses a live name is now a compile error; `return` inside such a loop freed the wrong value (use-after-free).
- A variable named `parse`, `recs` or `ask` no longer breaks `<`.
- `files.read_only(dir)` (and any folder-scoped access) now refuses `..`, absolute paths and symlinks that leave the folder (`Fail(fs.Denied(path))`; it was fault R810 before).
- A bad regex pattern was a fault (R812). `regex.matches`, `find`, `find_all`, `replace` and `split` now return `T fails regex.Error`; a bad pattern is `Fail(regex.BadPattern(pattern, reason))` (R812 is retired). Tests: `compiler/tests/regex_result.hua`, `compiler/tests/rv_faults/run.sh` (`regex_bad_*`), `compiler/tests/miscompile-tests/regex_*.hua`.
- Speed: `each i from 0..n` is a counting loop (no list; 20M iterations 1.3 s to 0.65 s, 507 MB to none); `split("")` on 200 KB 19 s to 0.08 s; `while i < s.len` with `s[i]` on 200 KB 29 s to 0.08 s (length and ASCII cached); `.unique` on 50,000 items 3.5 s to 0.01 s.
- Files over 2 GB no longer read as empty on Windows (64-bit size); a file too large to load returns `fs.Failed`.
- Fixed after Fable's final review: truncated UTF-8 at the end of a Text over-read the heap in `.chars`, `.index_of` and the length walk; `read_only(".")` and `read_only("")` were not sandboxed; `while true ... return ... end` as the last statement was wrongly rejected; `total = 0` then `total += price` (Float) was rejected at the return and, worse, added the Float's bits as an Int when the result was printed; `todo` as the last line produced invalid C.
- The compiler crashed on an expression of about 300 `+` terms (stack). The stack request is now 256 MB (Linux at start-up, Windows `/STACK` in `rebuild.ps1`), and more than 1,500 operators in one expression or 200 nested brackets is a clear error.

- Fixed in the third pass (each has a test in `compiler\tests`; the reviewer's last findings are included): an operand that reads a variable now runs before or after a call that changes it in the order written (`qs[ps.len - 1] + ps.pop()`, f-strings, index targets, nested index targets, compound `+=` targets); `.or_err(..)?` also keeps its type after `json.parse<T>`; `model.ask<Record>` checks the reply against the record (a wrong shape is `ai.BadReply`); `json.emit` escapes control characters as `\u00XX`; `fs.fake` `make_dir("d/../a")` creates the same folders as the real disk; calls inside `xs[f()] = g()`, map literals and slices now run left to right; `.or_err(..)?` keeps its type on results; `json.parse<T>` and `csv.recs<T>` check and build the real shape of `T` (JSON also: numbers out of range, `\u0000`, surrogate pairs and nesting over 256 are errors, not crashes or silent changes); `when e` matches `fs.NotFound/Denied/BadPath/Failed` (and `ai.Unavailable/BadReply`); `fs.fake` is now an in-memory disk with the same results and errors as the real one (and the real disk now agrees across Windows and Linux: `exists(folder)` is false, `read(folder)` is NotFound); `ai.fake` reads replies by the asked type; a variable that becomes a Float later in a loop body is seen by the whole body (a Float index is a compile error); a parameter named `sys` outside `main` is a compile error (it made invalid C); `Pass(Happy)` / `Pass(Sad)` (a variant name inside a pattern) is a compile error (it bound a variable and matched every value; patterns cannot nest, use `Pass(v)` then `when v`); indexing and slicing long non-ASCII text keeps a cursor, so a loop over 250,000 characters takes 0.5 s (was over 2 minutes).

Still open:
- **Compile time still grows with the square of program size, but less than before** (600 small rules: 10.7 s to 4.7 s; 6,000 statements in one rule: 7.6 s to 3.6 s; 12,000 statements: 33 s to 19 s; a normal program of a few hundred lines is well under a second). Cause: values are copied when shared, and the parser passes its state (`p`) by value, so a share left alive makes each `exprs.add` copy the whole expression list. Fixed so far: `x = rule(.., x, ..)` now hands `x` to the callee (move on last use; `hua_move`/`hua_adopt`), so `state = step(state)` on a big list is linear (40,000 steps: 3.6 s to 0.005 s). Still open: the move applies only to that assignment form. The parser's own pattern (`r = parse_x(p)` then `p = r.p`, and `return Result(p, ..)`) shares `p` with a live variable, so it needs a real liveness analysis (is this variable read again on any path, including loops). A wrong move silently turns a value into Nothing, so it was not guessed at.
- Run time of call-heavy code: a 20M-iteration loop of small rule calls takes about 5 s (CPython 4 s); passing a list and popping it in one expression copies it (3.5 s on 40,000 items).
- Sandbox escapes are `Fail(fs.Denied(path))` values, no longer faults (R810 is not raised any more). Windows junctions and symlinks inside a scoped folder are followed to their real path and refused when they leave it (checked by hand on Windows; no automatic test because it needs a junction on the real disk; the Windows branch of the confinement check was changed to return a flag and is not compiled on Linux).
- `run(cmd)` uses a shell (by design; `run_args` does not).
- `f"{xs.first}"` prints `Hold(1)`; slices out of range fault (R803) rather than clamp (by design).
- Hoisting for call order adds about 6% in ordinary loops and a list copy when a list is passed and popped in one expression.
- Windows: `rebuild.ps1` needs two passes after a code-generator change (build, copy `build\bootstrap\hua_gen1.exe` over `bin\hua.exe`, build again). The new runtime code was tested only with gcc on Linux, not with Visual Studio.

## 12. Fixed in the second review round

Filled from the agents' reports; every item has a test in `compiler\tests` or a must-reject file in `compiler\tests\miscompile-tests` (`rv_*`).

Checker and parser:
- A rule that returns a value now needs a value on every path: an empty body, a bare `return`, an `if` arm of the wrong type, an inner `if` with no `else`, or a last `when` over an Option, Result, Bool or choice that misses a case is a compile error (it returned `Nothing` or the wrong type).
- `?` needs a rule that can fail (a `fails` clause, or an Option result), and the error type must fit. `Pass(x)` / `Fail(e)` must hold the declared `T` / `E`.
- A field assigned the wrong type, named constructor arguments of the wrong name or type, a variant constructor with the wrong count or type, and list/map literals that mix item types are compile errors.
- Assigning to a module constant, `break`/`continue` outside a loop, `.sorted(key)` with a rule that does not take exactly one parameter, and a rule declared `T?` that ends in a bare `T` are compile errors.
- A text literal inside `json.parse<...>` was copied into the generated C (code injection); it is now an error. More than 200 `not` in a row or blocks nested more than 200 deep give an error instead of a crash.
- Limit of these checks: they use the checker's inferred types, which are sometimes unknown, and a check is skipped when a type is unknown. So some wrong code can still get through.

Code generator and lexer:
- A variable widened to Float later (`n = 3; old = n + 1; n += 0.5`) no longer makes earlier integer arithmetic read the wrong bits; `-`, `*` and unary `-` on `?`-typed values (for example a Float read from JSON) dispatch on the real type. Not covered: an Int parameter that is widened to Float later is fixed on reads only, not by converting at entry.
- `.is_hold`, `.is_absent`, `.is_pass`, `.is_fail`, `Int(x)` and `Float(x)` evaluate their operand once (`xs.pop().is_hold` popped twice).
- Integer literals are decimal (`010` is 10, `08` is 8); a literal beyond 64 bits is an error; `-9223372036854775808` is valid.
- Unknown string escapes are an error (they silently dropped the backslash); `\$` is allowed and means `$`. Identifiers are ASCII letters, digits and `_`.
- `xs[i][j] = rhs` computes `rhs` before taking the element pointer (a growing list could leave it dangling; gcc happens to order it safely, other compilers may not).
- Type text and module names put into generated C string literals are escaped.

Agent C (runtime, from /tmp/gc/REPORT.md):
- Writes to the real disk now check the write, flush and close and fail with `fs.Failed`; reads fail on a read error or short read (also the zip writer and unzip). Test: `rv_fs_real.hua`.
- A copy job no longer clobbers or removes a `dst.part` it did not create (it picks `dst.<8 hex>.part` instead). Test: `rv_fs_real.hua`.
- Unzip creates output files exclusively and refuses any entry path with a link in it (POSIX tested, Windows code untested). Test: `rv_fs_real.hua`.
- POSIX `files.move` no longer replaces a file that appears between the check and the move (`renameat2` no-replace, with a fallback). The race itself cannot be tested deterministically.
- `floor`/`ceil` and `Int(Float)` fault on a value outside the Int range or NaN (R801) instead of reading garbage. Tests: `compiler/tests/rv_faults/run.sh`.
- Int hashing agrees with equality beyond 2^53. `Int(" 42")`, `Float(" 1.5")`, hex-float, `inf` and `nan` text parse to Absent. Tests: `rv_round_json.hua`, `rv_parse_strict.hua`.
- Rounding starts from the shortest decimal that round-trips the double (`0.49999999999999994.round(0)` is `0.0`); `json.emit` writes payload variants with field names (`{"Gray":{"level":4}}`) and round-trips; Floats emit the shortest exact form. Test: `rv_round_json.hua`.
- Float division by zero faults R802 on every path, including `/=`. A failing OS random source faults R811 instead of using a clock-seeded stream (R811 is new; no automatic test). `is_letters` and the other character tests are ASCII-only helpers that understand UTF-8 letters.
- Not changed: the 64 MiB stack flag for Windows builds (`hua.ps1`, `ci-windows.yml` use 16 MiB; `rebuild.ps1` already uses 256 MiB).

Agent D (launchers, CI, docs):
- `hua.sh` rejects an unknown command (usage, exit 2), uses a private work directory per run, publishes `-o` only after success, and compiles the runtime object once per key. Test: `tools/test_hua_sh.sh`.
- Fixtures and their expected outcomes are in one file, `compiler/tests/MANIFEST.txt`, read by both CI workflows through `tools/run_manifest.sh` and `.ps1`; unclassified files fail the run.
- Windows: `bootstrap.cmd` builds `bin\hua.exe` from the C seed; `hua.ps1` parses `--` by hand and keeps per-run work directories and a keyed runtime object. Written on Linux, not run on Windows.

## 13. FIXED 2026-12-11: in-place calls took the place pointer while the argument was still borrowed (codegen, runtime)
- `t.kids.add(t)` stored the value into itself (cycle: leak, and printing recursed until the stack overflowed); `t.kids[0] = t` did the same. Now the argument is evaluated and owned (`hua_pend_push`) before the place pointer is taken, so the pointer step copies the shared value and the list receives a copy; field and index assignment own the right side the same way. `.add`, `.remove_at` and map `.remove` go through `hua_pend_push` plus `hua_list_add_pend` / `hua_list_remove_at_pend` / `hua_map_remove_pend`. Tests: `compiler/tests/place_arg_alias.hua`.
- Compiler temporaries `v__wh_N` and `v__it_N` shared the user's `v_` namespace: a user variable `_wh_3` or `_it_3` could shadow the temporary. They are now `w_N` and `it_N`. Tests: `temp_name_when.hua`, `temp_name_each.hua`.
- `hua_as_float` read the union without a tag check, so a Text or List that reached Float arithmetic (for example a wrong-kind untyped `json.parse` value) gave garbage. It now faults R813 "value is not a number". Tests: `compiler/tests/rv_faults/run.sh` (`as_float_text`, `as_float_text_sub`).

## 14. FIXED 2026-12-12: the third audit round (two reviewers plus Fable), in five phases

Each item has a test in `compiler\tests` (pass fixtures) or `compiler\tests\miscompile-tests` (must-reject fixtures, listed in `MANIFEST.txt`). All 604 fixtures pass on Linux and on Windows (MSVC).
- **Memory safety:** a `when` pattern that names more values than the variant has (heap over-read); `xs += [..]` / `d.xs += [..]` on a list or map (the list became a garbage Float; now an error with a `.concat` hint); a rule, data type, module or `sys` used as a value, and `sys` passed to a helper; a bare variant that has fields; `main` must be exactly `rule main(sys)` (and `build`/`run` need one; `check` does not); `[]`, `{}` and `Absent` take their type from first use; `when` binders get their declared field type, and `Hold(x)` takes the type inside the Option (except over a call into another module, where the checker only knows a bare name).
- **Accepted but wrong:** a misspelt `when` arm, an empty `when`, Float/Bool/duplicate/foreign arms; `.ok_or(e)?` / `.or_err(e)?` with an `e` that does not fit the rule's `fails` type; a fallible call dropped as a bare statement (`_ = call()` to ignore it on purpose); `-2.5.floor` (now `(-2.5).floor`); `1 < 2 == true`; same variant name in two choices; range and slice bounds that are not Int; assignment to a non-place; `.sorted(.zzz)`; `desc` as a name; user types named like built-ins; duplicate constants and constants set by a call; `return 5` in a rule with no return type; `==`/`!=` between unrelated types; Option/Result methods on plain values; `Hold`/`Absent` arms and `.is_hold`/`.is_absent` on a Result (`regex.find(..)`), which were always false.
- **Runtime:** signed overflow in `rng.int` and the fake clock `sleep`; unbounded `pad_start` and stored ranges (now R809); a NUL byte in a source or data file (clear error, no silent cut); Int/Float `==` above 2^53 (exact); scoped file access returns `Fail(fs.Denied)` instead of faulting; an untyped value reaching a typed slot faults R813 "expected Int, found Text" (partial, see section 15); `regex.*` return `T fails regex.Error`.
- **Portability:** `"??/"` under strict `-std=c11` (every `?` is written `\?`); a Float literal beyond the double range; C name collisions between modules (names are length-prefixed `m{len}_{module}_...`; the module name `entry` is reserved); MSVC block-nesting and string-literal limits (long `else if` chains are flat, long literals are built in pieces); Windows console in binary mode and UTF-8 (output is byte-exact when redirected; checked on Windows).
- **The fake disk:** unchanged, and by design the same as the real disk: a folder is declared by a file under it (`{"C:/x/a.json": ""}`) or a key with a trailing slash (`"C:/x/"`); `"C:/x": ""` is a file named `x`; `files.write` needs the parent folder to exist.

## 14b. FIXED 2026-12-12: found by the final review (Fable)

- `xs = []` then `xs = fill(xs)` leaked one list: the moved argument was shape-checked into a new list and the original never released. The shape check now takes ownership of a moved argument. Test: `compiler/tests/shape_arg_leak.hua` (leaked=1 before, under `-DHUA_LEAK_CHECK`).
- A very long text pattern in a `when` arm was emitted as one C string literal (a 9,000-character pattern was 18,000 bytes; MSVC stops at about 16,000). It is now compared in pieces of 2,000 characters. Test: `compiler/tests/when_long_pattern.hua` (longest literal 18,001 bytes before, 4,000 after).

## 15. OPEN after 2026-12-12 (known, not fixed)

- Untyped JSON: runtime tag checks do not cover choice-variant constructor arguments, `T?` / `T fails E` / data / choice parameters and results, and `xs.add(untyped)` is only caught when a later operation uses the item. Sorting, `min` and `max` of mixed kinds treat them as equal. A real `json.Value` type is the proper fix (it changes what untyped `json.parse` returns).
- First-use typing of `[]`/`{}`/`Absent` is not refined through `xs[i] = v`, `m[k] += d` or `xs.concat`; `Pass`/`Fail` binders and module-qualified field types still bind an open type.
- A variant name that clashes across two different modules is accepted; an arm placed after `_` is accepted (unreachable).
- `ui.*` needs no capability (ambient authority). `>>` examples are checked only by `hua test`. Deep recursion in drop/eq/show can overflow the stack. Text is NUL-terminated (no binary data).
- An index inside a place path that itself mutates the base (`xs[xs.pop().or(0)].add(1)`) is still in C's unspecified order.
- Unverified: macOS, the `ui` module, dialogs, HTTP; the two GitHub workflows have never run; the Windows UTF-8 console display was not checked by eye.
- Not yet built: `xs.map(rule)` / `keep` / `any` taking a rule name (approved; reuses the `.sorted(rule)` path).


- First-use typing stops at an assignment from a call: `xs = []`, `xs = fill(xs)`, then `xs.add(5)` is accepted next to text items.
- `x.fixed(40)` returns 15 decimals with no error (digits beyond what a double holds are not meaningful).
- An Int beside a Float in one list literal is stored as a Float, so an integer above 2^53 loses precision silently.
- `.or(default)` evaluates its default eagerly, even when the value is present.
- The staged training files still have 22 old-style `regex.` uses (14 corpus rows the checker now rejects); rewrite or drop them before the next training run.

## 16. Status on 2026-12-16 (Pre-Freeze Audit)

All correctness bugs previously listed as open in sections 5, 12, and 15 have been verified **FIXED** against the compiler:
- Constant 64-bit integer overflow (`BIG_A * BIG_B`), mixed `Int`/`Float` literals above 2^53, `.fixed(40)` out-of-range digit counts, `when` arm after `_`, cross-module variant clashes, ambient `ui.*` calls, `json.Value` untyped JSON safety, `Bytes`, `xs.map`/`keep`/`any`/`all`, deep-recursion stack safety (`R815`), open `[]`/`{}`/`Absent` refinement across `xs[i] = v` / `m[k] += d` / `.concat` / `xs = fill(xs)` / `Pass(v)`, `Int` param widening, and mutating index inside place paths (`xs[xs.pop().or(0)] = 99`).
- Tooling & confinement fixes landed before freeze:
  - Added native `files.realpath(p)` (`Text fails fs.Error`) and `fs.Info.is_link` (`Bool`) on `fs.Files` / `fs.Read` / `System`.
  - Replaced subprocess `_canon_path` in `main.hua` with native `files.realpath` (resolves Windows junctions/symlinks as well as POSIX symlinks, zero subprocess overhead).
  - Fixed Windows mixed relative/absolute path caller resolution in `impact.hua` (`_clean`/`_rel_under` normalize backslashes, drive letters, and case; falls back to `files.realpath(".")`).
  - Raised `impact.hua` `MAX_FILE_BYTES` from 256 KB to 1 MB so `hua impact`/`context` searches Hooah's own `compiler/src/checker.hua` (264 KB) cleanly, and skipped sibling-folder symlinks via `Info.is_link`.
  - Fixed `tools/hua_mcp/server.py` self-patch guard (now enforced even when rooted at the repo root unless `--allow-self-patch`), batch relative `edits[].file` resolution against `entry`'s folder, and exposed `hua_context(project=true)`, `hua_fm(list=true)`, and `hua_test(verbose=true)`.
  - Fixed MSVC `cl.exe` stdout chatter in `hua.ps1` and macOS BSD `sed`/`grep` portability in `compiler/tests/fm_loader/run.sh` and `tools/test_hua_sh.sh`.

Remaining intentional limits & unrun hardware (not correctness bugs):
- Compile time on huge single files (>400 KB) grows roughly quadratically (~9 s); normal modules (<1,000 lines) compile well under 1 s.
- `.or(default)` evaluates its default argument eagerly (by design; use `when` for lazy fallback).
- Real macOS hardware has not yet run `sh bootstrap.sh; sh tools/gate -j 2`; Windows `hua.ps1` zig/WinHTTP/native-plugin paths and `u.draw_image` remain marked `UNTESTED-WIN`.
