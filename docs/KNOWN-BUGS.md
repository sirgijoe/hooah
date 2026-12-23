# Known bugs and rough edges

Open: the checker skips checks on some values it has no type for (first entry under Limits). No other correctness bug is known (last checked 2026-12-22). Fixed entries were removed; `git log -p docs/KNOWN-BUGS.md` has the full history.

## 5. Constant overflow
A constant product that does not fit in a 64-bit Int is rejected at compile time; a non-constant one faults `R801` at run time, as intended. (Numbered for `miscompile-tests/const_overflow/product_overflow.hua`.)

## 7. Call order inside one expression
The order in which one expression evaluates its calls is not defined by the language. Forms where the order would change the result are rejected ("the order is not defined here") or ordered as written. Binding each call to a variable first is always safe. (Numbered for `compiler/tests/call_order_bound.hua`.)

## Limits (by choice or not yet built, not bugs)
- **Copies:** `r = f(x); x = r.x` no longer copies `x`. It still copies when the call also reads `r` (`r = f(x, r.n)`) or a second name holds the record (`s = f(x); r = s`): about 4 s against 7 ms for 40,000 appends (2026-12-22).
- **Unknown types skip checks:** a constant read from another module, the bindings of a `when` arm that names an imported choice without its module, and the error of `json.parse` have no type, so wrong code passes `check` and faults R813 or prints `Nothing` when run. `HUA_UNKNOWN=1 hua check` lists the sites.
- **Call order:** hoisting for it adds about 6% in ordinary loops (measured 2026-12-12, not since) and copies a list that is passed and popped in one expression.
- **UI gaps:** no `drop:` events on Linux or macOS; Linux `u.screens()` returns one screen (`docs/OPEN-ITEMS.md`).
- `run(cmd)` uses a shell (`run_args` does not). `f"{xs.first}"` prints `Hold(1)`. A slice out of range faults `R803` rather than clamping.

## Not run on hardware
- macOS: CI runs bootstrap, the launcher tests, `mcp_parity` and the manifest; real hardware has not run `sh tools/gate -j 2`, and the Cocoa, `tls` and `zig` paths are unverified (`docs/OPEN-ITEMS.md`).
