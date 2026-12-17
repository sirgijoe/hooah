# What Hooah cannot do today, and why

Baseline written 2026-12-11 so a reviewer can check it; rows updated 2026-12-17 on commit 4fcea0b. Each line says whether it is by design (D), a missing feature (M), or a known bug (B), and what would change it.

| Limit | Kind | Why | What would change it |
|---|---|---|---|
| One type per variable; a name cannot be reused while in scope | D | The checker and the C generator drop values per scope; reuse caused use-after-free | Real liveness and scope analysis; large change |
| A rule must end in a value on every path | D | Falling off the end returned garbage | None needed |
| `.add`, `.pop`, `.remove_at` only on a variable, not a call result | D | The change would be silently lost | None needed |
| Compile time was quadratic in program size (12,000 statements: 19 s on 2026-12-11) | fixed | Re-measured 2026-12-17 on 4fcea0b: 3,000 statements build in 0.3 s and 12,000 in 1.1 s, close to linear | Re-measure on a 100k-statement file if it matters |
| About 20M small rule calls took 5 s with boxed values | fixed | Typed code generation is the default (`HUA_TYPED=0` gives the boxed path): 20M `Int` calls took 21 ms against 1,078 ms for CPython 3.14.4 on the same machine ([benchmark](./BENCHMARK-PYTHON-VS-HOOAH-2026-12-16.md)). `[Int]` reads are still boxed (1.3x CPython) | Unboxed scalar list storage |
| Sandbox escapes (R810 was a fault) | fixed | A path outside a scoped folder is now `Fail(fs.Denied(path))` (`exists` answers false) | none |
| A bad regex pattern (R812 was a fault) | fixed | `regex.*` return `T fails regex.Error`; a bad pattern is `Fail(regex.BadPattern(pattern, reason))` | none |
| `run(cmd)` uses a shell | D | Convenience; `run_args` does not | Remove or gate it |
| `f"{xs.first}"` prints `Hold(1)` | D | Options print as options | Unwrap in `f"..."` if wanted |
| Out-of-range slices fault (R803) instead of clamping | D | Strict by design | None |
| No floating exponent literals (`1e3`) and no `&&`, `||`, `for x in` | D | One way to write each thing; the lexer hints at the right one | None |
| Windows build needs two passes after a code generator change | B | Bootstrap needs a rebuilt first stage | Script the second pass in `rebuild.ps1` |
| Windows (MSVC) is checked by the owner's builds, not by CI on every change | B | The last full Windows run (ec81967) passed the fixpoint, 1,409 fixtures and the PowerShell wrapper checks; CI runs Linux, macOS and a Windows job on each push | Keep the Windows run part of every compiler change |
| Patterns cannot nest (`Pass(Happy)`); test the inner value with a second `when` | D | A pattern is a variant name plus names to bind; it is now a compile error to use a variant name as a binder | Add nested patterns to the parser, checker and code generator; moderate |
| A read-only handle (`fs.Read`) cannot be passed where `fs.Files` is expected | D | A read-only handle must not gain write access | None |
| Looping backwards over long text with invalid UTF-8 inside is still a walk from the start | M | Backward steps are only exact for valid text | Not needed in practice |

## Fixed in the second review round

Added limits after the second review round: the new checks skip any expression whose type the checker cannot infer, so a wrong value in such a place is still accepted; an Int parameter widened to Float later is converted on reads, not at entry. From agent C's report: the "Windows build needs two passes" row is unchanged, and the row "New runtime code only compiled with gcc on Linux" still holds (the new file-write, unzip and random-source code is POSIX tested only). Changes from agent C that remove limits: Float division by zero and out-of-range `floor`/`ceil`/`Int(Float)` now fault instead of returning garbage.

## Not in the language today (2026-12-17)

These are missing features, not bugs. None blocks building command-line tools, servers, scrapers, bots, data tools or desktop programs today.

| Missing | Kind | Why | What would change it |
|---|---|---|---|
| User-defined concurrency (threads, async) | M | Races, locks and deadlocks are a common source of subtle AI-written bugs. Today: `net.wait` multiplexing, streaming `proc` and `http`, single-threaded UI loops | A capability for isolated workers, added without changing existing syntax |
| User-defined generics and traits | M | Keeps the type checker small and its errors short. Generics exist only on the built-in types (`[T]`, `{K: V}`, `{T}`, `T?`, `T fails E`, `json.parse<T>`, `csv.recs<T>`) | A design decision, not a quick change |
| Closures, inline lambdas, function values | D | `xs.map(rule_name)` takes the name of a one-parameter rule and cannot capture a local; use `each` for that | None planned |
| Nested patterns, default or variadic parameters | D | One canonical form per construct | Could be added later without breaking existing code |
| Browser and WebAssembly target | M | A new code generator and runtime, not a language change | Work on a new backend |
| Debugger, profiler, language server | M | Tooling on top of the compiler. Editors have syntax highlighting; agents use `outline`, `context`, `impact` and `patch` | Build on those commands |
| Third-party package registry | D | Plugins are hash-pinned and their native symbols are audited | None planned |
| Shared mutable object graphs and raw pointers | D | Values copy on write, so rules stay checkable; model graphs with ids in lists or maps | None |
| Verified on real macOS hardware | M | Linux and Windows are checked by hand; macOS runs in CI on every push | Run the checks on a Mac for each release |
