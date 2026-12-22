# Known bugs and rough edges

No open correctness bugs are known (last checked 2026-12-22). Fixed entries were removed; `git log -p docs/KNOWN-BUGS.md` has the full history.

## 5. Constant overflow
A constant product that does not fit in a 64-bit Int is rejected at compile time; a non-constant one faults `R801` at run time, as intended. (Numbered for `miscompile-tests/const_overflow/product_overflow.hua`.)

## 7. Call order inside one expression
The order in which one expression evaluates its calls is not defined by the language. Forms where the order would change the result are rejected ("the order is not defined here") or ordered as written. Binding each call to a variable first is always safe. (Numbered for `compiler/tests/call_order_bound.hua`.)

## Limits (by choice or not yet built, not bugs)
- **Copies:** `r = f(x); x = r.x` copies `x`, because `r` still holds it (`x = f(x)` moves it). Avoiding the copy needs full liveness analysis.
- **Call-heavy loops:** 20M small rule calls take about 5 s (CPython about 4 s). Hoisting for call order adds about 6% in ordinary loops and copies a list that is passed and popped in one expression.
- **Checker reach:** checks use inferred types; where a type is unknown, the check is skipped.
- `run(cmd)` uses a shell (`run_args` does not). `f"{xs.first}"` prints `Hold(1)`. A slice out of range faults `R803` rather than clamping.
- Windows `hua.ps1` and CI use a 16 MiB stack; `rebuild.ps1` uses 256 MiB.

## Not run on hardware
- macOS: CI runs bootstrap, the launcher tests, `mcp_parity` and the manifest; real hardware has not run `sh tools/gate -j 2`, and the Cocoa, `tls` and `zig` paths are unverified (`docs/OPEN-ITEMS.md`).
