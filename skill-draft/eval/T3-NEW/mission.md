# Mission: five small Hooah rules

## FM
Read first: C:\Users\Sirgijoe\Desktop\Hooah\docs\FM.md
(Path only. Look up each construct there before writing. Do not guess syntax from Python or Rust.)

## BAR
- Goal: write 5 small planned Hooah rules: `add`, `clamp`, `is_even`, `title_case`, `sum_list`.
  - add(a, b): sum of two ints
  - clamp(x, lo, hi): x limited to the range lo..hi
  - is_even(n): true when n is even
  - title_case(s): first letter of each word upper-case, rest lower-case
  - sum_list(xs): sum of an int list (empty list gives 0)
- Target file: C:\Users\Sirgijoe\Desktop\Hooah\skill-draft\eval\T3-NEW\small_rules.hua
- Each rule has at least one `>>` example above it. These are the tests.
- Pass/fail line: `hua.cmd test C:\Users\Sirgijoe\Desktop\Hooah\skill-draft\eval\T3-NEW\small_rules.hua` exits 0 with all tests passing.
- Out of scope: compiler or runtime changes, other files, commit, push.
- Model: 9b or 4b, never 35b.

## WORK
Write the `.hua` file with the 5 rules and their `>>` tests, then run the pass/fail line above.
Two failed attempts: stop and report.

## AAR
Report the pass/fail summary line only, plus any line starting FAIL.

## Finished product
small_rules.hua in place at the target path, all `>>` tests passing.
