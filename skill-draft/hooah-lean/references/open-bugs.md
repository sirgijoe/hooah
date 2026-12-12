# Open or partly fixed (from docs\KNOWN-BUGS.md, checked 2026-12-11)

Everything else in KNOWN-BUGS.md is fixed; do not work around it.

- #5 OPEN: a constant product that overflows 64-bit (`4000000000 * 4000000000`) is not caught at check time; it faults at run time (R801). Keep products in range.
- #7 PARTLY FIXED: call order inside one expression. Calls run left to right in common forms, but not for: a plain read after the last call (`f"{xs.len}{xs.pop()}{xs.len}"`), ranges, one call plus a plain read in some index forms. Bind each call to its own variable first.
- #8 OPEN: some training rows (`x = Nothing` later assigned in `when` arms; empty type after `.ok_or(..)?`/`.or_err(..)?`) fail `hua check`. Whether to accept them is undecided.
- #11 still open:
  - Compile time grows with the square of program size (a few hundred lines is well under a second). `state = step(state)` is linear; the parser's `r = parse_x(p)` then `p = r.p` pattern is not.
  - A 20M-iteration loop of small rule calls takes about 5 s.
  - R810 sandbox faults abort; they cannot be handled with `Fail`.
  - `run(cmd)` uses a shell (by design); `run_args` does not.
  - `f"{xs.first}"` prints `Hold(1)`. Slices out of range fault (R803), no clamp.
  - Windows: new runtime code was tested only with gcc on Linux.
- #12 limit: checks use inferred types and are skipped when a type is unknown, so some wrong code still gets through.
