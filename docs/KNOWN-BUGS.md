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

**Fix:** `lexer.hua` and `parser.hua` now give these hints. Tests: `miscompile-tests/hint_*.hua` (rejected). The Field Manual lines are still to do (needs Joseph's OK on the wording).

## 4. OPEN: `run_args` with two arguments is accepted, then returns `Nothing`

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

**Proposed fix (not done):** a checker arity rule, `run_args` must get exactly three arguments, with a must-reject test in `compiler/tests/miscompile-tests/`. A proposal only; this needs Joseph's OK.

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

## 7. OPEN: calls with side effects inside one expression run in no defined order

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

**Not fixed.** Options (Joseph's call): define left-to-right order in the code generator, or make the checker reject two side-effecting calls in one expression.
