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

## 2. Float multiplication of two variant-bound values in a `when` arm (compiler/runtime)

Multiplying two `Float` values that were both bound from a variant inside a `when` arm faults with "integer overflow". Repro not yet reduced; record one here when it is.

## 3. Error messages that do not say what to write instead

| Mistake | Message | Should say |
| :--- | :--- | :--- |
| `--` or `#` comment | `unexpected top-level -` / `unexpected character #` | comments start with `//` |
| `\"` inside an `f"..."` string | `unclosed string` | bind the value to a variable first, then interpolate it |
| `if` used as an expression (`x = if ... else ... end`) | `unexpected if` | `if` is a statement; assign inside the branches |

The Field Manual also does not state the comment syntax or that `if` is statement-only.
