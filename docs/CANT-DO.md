# What Hooah cannot do today, and why

Baseline written 2026-12-11 so a reviewer can check it. Each line says whether it is by design (D), a missing feature (M), or a known bug (B), and what would change it.

| Limit | Kind | Why | What would change it |
|---|---|---|---|
| One type per variable; a name cannot be reused while in scope | D | The checker and the C generator drop values per scope; reuse caused use-after-free | Real liveness and scope analysis; large change |
| A rule must end in a value on every path | D | Falling off the end returned garbage | None needed |
| `.add`, `.pop`, `.remove_at` only on a variable, not a call result | D | The change would be silently lost | None needed |
| Compile time grows with the square of program size (12,000 statements: 19 s) | B | The parser shares its state, so each add copies the expression list | Liveness-based move on last use in the code generator (only `x = f(x)` is done) |
| About 20M small rule calls take 5 s | M | Every value is a tagged, reference-counted `HuaVal`; no inlining or unboxed Ints | Type-specialised code for Int/Float locals; large change |
| Sandbox escapes (R810 was a fault) | fixed | A path outside a scoped folder is now `Fail(fs.Denied(path))` (`exists` answers false) | none |
| A bad regex pattern (R812 was a fault) | fixed | `regex.*` return `T fails regex.Error`; a bad pattern is `Fail(regex.BadPattern(pattern, reason))` | none |
| `run(cmd)` uses a shell | D | Convenience; `run_args` does not | Remove or gate it |
| `f"{xs.first}"` prints `Hold(1)` | D | Options print as options | Unwrap in `f"..."` if wanted |
| Out-of-range slices fault (R803) instead of clamping | D | Strict by design | None |
| No floating exponent literals (`1e3`) and no `&&`, `||`, `for x in` | D | One way to write each thing; the lexer hints at the right one | None |
| Windows build needs two passes after a code generator change | B | Bootstrap needs a rebuilt first stage | Script the second pass in `rebuild.ps1` |
| New runtime code was written without MSVC in the review environment | B | Each change is checked on Windows (MSVC) by the owner; 604 fixtures pass there as of 2026-12-12 | Run `tools\run_manifest.ps1` after every runtime change |
| Patterns cannot nest (`Pass(Happy)`); test the inner value with a second `when` | D | A pattern is a variant name plus names to bind; it is now a compile error to use a variant name as a binder | Add nested patterns to the parser, checker and code generator; moderate |
| A read-only handle (`fs.Read`) cannot be passed where `fs.Files` is expected | D | A read-only handle must not gain write access | None |
| Looping backwards over long text with invalid UTF-8 inside is still a walk from the start | M | Backward steps are only exact for valid text | Not needed in practice |

## Fixed in the second review round

Added limits after the second review round: the new checks skip any expression whose type the checker cannot infer, so a wrong value in such a place is still accepted; an Int parameter widened to Float later is converted on reads, not at entry. From agent C's report: the "Windows build needs two passes" row is unchanged, and the row "New runtime code only compiled with gcc on Linux" still holds (the new file-write, unzip and random-source code is POSIX tested only). Changes from agent C that remove limits: Float division by zero and out-of-range `floor`/`ceil`/`Int(Float)` now fault instead of returning garbage.
