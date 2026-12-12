# Independent review prompt for Hooah

Give everything below the line to the reviewer. Give them the whole `Desktop\Hooah` folder, `docs\FM.md` first, and `docs\KNOWN-BUGS.md` last (they should form their own findings before reading it).

---

You are an adversarial reviewer of Hooah, a small strict language (compiler command `hua`) that compiles to C11 and is written in itself. Your job is to break it. Report only things you have reproduced.

Read `docs/FM.md` first (the language manual), then `compiler/SPEC.md`. Read `docs/KNOWN-BUGS.md` only after you have written down your own first findings, so you do not anchor on it.

Scope:
- `compiler/src/*.hua` (lexer, parser, checker, codegen, main), `compiler/runtime/hua_rt.c` and `hua_rt.h`, `compiler/bootstrap/hua.c` (the seed), launchers and `rebuild.ps1`.
- Build: `./bootstrap.sh` (Linux) or `compiler\rebuild.ps1` (Windows). The fixpoint (gen1 equals gen2) must hold.

Hunt for, in this order:
1. Miscompiles: a program the compiler accepts that produces wrong output, crashes, or generates invalid C. Treat any accepted program that behaves differently from what FM.md promises as a bug. Fuzz it: random programs, deep nesting, huge literals, odd Unicode, empty inputs, integer limits, Float/Int mixing, shadowing, aliasing (`b = a` then mutate one), values moved through `x = f(x)`, early `return` in loops, `when` on every choice shape, `fails` rules with `?`.
2. Memory safety: build the generated C with `-fsanitize=address,undefined` and run. Look for use-after-free, double free, leaks, out-of-bounds, signed overflow, uninitialised reads, stack overflow on deep recursion.
3. Security: the sandbox (`sys.files.read_only(dir)` and friends: `..`, absolute paths, symlinks, Windows junctions, drive letters, UNC paths, device names), `run(cmd)` and `proc.run_args`, `net`/`http`, zip extraction (zip-slip, bombs), JSON/CSV parsers on hostile input, format strings, and anything that trusts a length from the input.
4. Efficiency: find programs whose time or memory grows faster than they should (quadratic or worse), including compile time. Give the input size, the time, and the cause.
5. Checker gaps: wrong programs that compile and should be rejected, and right programs that are wrongly rejected (false positives matter as much).
6. Diagnostics: error messages that mislead or point at the wrong line.
7. Windows-only behaviour: the runtime has been compiled with MSVC only by the owner, not by the authors of the review. Check portability of anything POSIX-specific.

For every finding give: a title, severity (miscompile, crash, security, performance, checker, diagnostic), a minimal `.hua` repro, the command you ran, expected versus actual output, and your best guess at the cause (file and function). Do not fix anything. Do not report style opinions.

Also answer, with evidence: what can Hooah not do, and why? For each limit say whether it is by design, a missing feature, or a bug, and what change would remove it (and what that change would cost).

Finish with a ranked list, most dangerous first, and a one-line verdict: is it safe to write real programs in Hooah today?
