# Silent-accept probe: second run (families F2, F3, F9, F10)

Date 2026-12-19. Compiler under test: committed HEAD f6992fe (group 24), built in scratch (RAN). Generator: `tools/silent_probe_fam2.hua` (a copy of
`silent_probe.hua` with `gen` replaced by four families; the original is untouched) + `tools/silent_probe_fam2.sh` + `tools/silent_probe_fam2.allow`.
Seeds: the 17 seeds plus one new seed `s18_msgvariant.hua` (a message variant, a map literal, `div`; MANIFEST `pass`, 5 examples pass, RAN), and the six
handwritten Squire files (catalog, categories, home, inventory, locations, main; copied to scratch, `assets.hua` skipped). Labels: RAN / UNVERIFIED.
Run (RAN): `sh tools/silent_probe_fam2.sh --work W --jobs 4 --skip assets.hua <hua-root> <dir>`; seeds 9 s, Squire about 4 min over two calls. Summary: `--summary W1 W2`.

## 1. What the four families are (from docs/AUDIT-silent-ignore.md)
- F2: `//` after a value starts a comment, so the rest of the line is dropped (`q = xs.len // k`); the lexer guard only catches a number or one bare word after an operator or `return`.
- F3: a variant's message string (`Ready "all good"`) is never used; at audit time it also switched off constructor checks.
- F9: duplicate literal keys in a map literal, last one wins. F10: `use X` that nothing names, no warning.

## 2. Mutation families (single-line mutants, one row each; oracle as in results 1)
f2_op: first ` + - * % / div ` outside a string becomes ` // `. f2_tail: append ` // k`, ` // xs.len`, ` // 2` to a statement line in a rule.
f3_msg / f3_msg_name: append `"zzmsg"` / `"bad {nope}"` to a variant line. f3_ctor_args: `x = Variant` becomes `x = Variant(1, "zz")`. f3_extra_arg: `, "zz"` added to the first capitalised call.
f9_dup_first / f9_dup_last: duplicate the first / last entry of a one-line map literal (not `{T: U}()` types). f10_extra_use: insert `use csv` / `use time` after a `use`.
f10_alias: `use X` becomes `use X as zq`. f10_prepend: `use csv` before line 1.

## 3. Results (RAN; 2,289 mutants = 525 seeds + 1,764 Squire)
A rejected or warned, names the mutated line; B accepted with no diagnostic (defect); C valid variation (allowlist, or a non-F2 CHANGED); D the diagnostic does not name the mutated line (mechanical flag). E (valid code rejected): 0 found. For f2_op the script counts CHANGED as C; here those 21 are B-caught-only-by-an-example (shown in the B column).

| family | total | A | B | C | D | note |
|---|---|---|---|---|---|---|
| f2_op | 81 | 49 | 31 | 0 | 1 | 49 rejected (the number/`div` message); 31 silent (21 only because an example changed) |
| f2_tail | 1995 | 668 | 1054 | 273 | 0 | `// 2` rejected in 528 rows, silent in 127; `// k` rejected only after an operator or `return` (130 rows) and silent in 525; `// xs.len` silent in 651 of 651 |
| f3_msg, f3_msg_name | 16 | 16 | 0 | 0 | 0 | warning "message text ... is not used yet"; 2 rows are an error ("one variant per line") |
| f3_ctor_args, f3_extra_arg | 23 | 23 | 0 | 0 | 0 | rejected (arity is checked now) |
| f9_dup_first, f9_dup_last | 44 | 44 | 0 | 0 | 0 | rejected, "is in this map twice", incl. inside `>>` examples |
| f10_extra_use, f10_prepend | 95 | 92 | 0 | 0 | 3 | warned "is not used"; the 3 D rows say "already on line N" at the right place (mechanical flag) |
| f10_alias | 35 | 35 | 0 | 0 | 35 | rejected, but a standard-module alias error has no `file: line N:` prefix (see finding 3) |
| ALL | 2,289 | 892 | 1,085 | 273 | 39 | B = 1,054 + 31 |

Diagnostic quality (ERR rows 826): names the mutated line 95.4% (the 4% are f10_alias); avg extra errors 0.10, max 4; cascade rows: f2_op 14 of 49, f3_extra_arg 6 of 21, f9 8 of 44, f10_alias 8 of 35; repairs offered 0 (no `did you mean`).
Fixed since the audit, confirmed here: F9 44/44, F10 90/95 warned (rest rejected), F3 arity 23/23. F3 message is a warning only: exit 0, text still ignored. F2 is not fixed.

## 4. Allowlist needed (`tools/silent_probe_fam2.allow`, 2 entries, 273 rows)
- f2_tail ` " // word$` (222 rows): a comment after a string literal; a string cannot be divided, so this is a plausible plain comment.
- f2_tail `(=>|=) // word$` (51 rows): nothing precedes the comment, no value cut off.
No f2_op row is allowlisted. Without these two entries B would be 1,327.

## 5. Findings, ranked by how likely a model or person hits them
1. F2 `//` as Python integer division after a name or call (RAN). `xs = [1,2,3,4]` / `q = xs.len // k` / `mid = (lo + hi) // n` with k=2, lo=2, hi=10, n=3: `hua check` OK (only "assigned but never read" warnings), `hua run` prints 4 and 12, not 2 and 4. 1,054 B rows. Same line with `// 2` is caught.
2. F2 `//` typed instead of `+` or `/` (RAN): `p = "dir" // "/catalog.json"` runs and `p` is "dir"; Squire rows `default_dir = user // "/.squire-hua"`, `w = (420 * pic.width + side - 1) // side`, `if subtotal > 9007199254740991 // s.cents` all accepted (31 B rows).
3. f10_alias message has no location (RAN): `use json as zq` / `rule main(sys)` ... gives `` `use json as zq`: a standard module keeps its own name; write `use json` `` then `1 error(s)`: no file or line (35 of 35 rows). For a user module the error is "unknown name" at the first use, not at the `as` line.
4. F3 message text is only a warning: `choice S` / `Ready "all good"` / `end` still compiles (exit 0); the text is never shown. Low risk (the warning is clear). With `--strict` it fails.
5. Cascade of `unexpected top-level` (section 6).
UNVERIFIED: whether training data contains `//` after names; F2 count by the corpus rule in audit D2 was not run.

## 6. `unexpected top-level` cascade (RAN on the 17 seeds only, 4,140 rejected mutants; the Squire share and the earlier 1,329 total were not reproduced)
1,241 rows (30.0%) hold 1,938 such messages. By cause: 682 rows (1 message each) are a lone stray token (`end` appended, `RATE 2.5` after a deleted `=`, a doubled `end`): one error, no cascade.
158 rows / 545 messages: the stray word is itself the first error (`rul clamp(...)`, `rules clamp(...)`), then every body line of the rule is reported again.
327 rows / 548 messages: a damaged header (`rule Int) Text` -> "expected `(` after `rule Int`") or a tail on a header, then the body spills. 74 rows / 163 messages: another root error first (`each i from + 1`, `rule` alone), then the lines after the block's `end` spill.
So 559 rows (45%) and 1,256 messages (65%) are one root error spilling; every mutant has exactly one root, so separate roots cannot occur in this data (UNVERIFIED for real files). Five examples (mutated line -> messages):
1. `rule Int) Int` (s01 line 9): 9 errors, 5 shown, lines 10-13 `if`, `return`, `else`, `return`.
2. `rules clamp(n Int) Int`: first message is `unexpected top-level rules`, then the same body lines.
3. `eac i from 0..n + 1` (s02 line 6): "one statement per line" then line 9 `total`, line 10 `end` at top level.
4. `rule` alone (s01 line 47): "expected rule name", then `sys`, `sys`, `end`.
5. `each x from` (s02 line 16): "unexpected end of line", then `found`, `end` at lines 22-23.
Proposed fix (parser.hua:2072, no change made): after an error in a `rule`/`data`/`choice`/block header, skip to the matching `end` (count openers; a column-0 `end` closes a rule) and say once "the N lines up to the `end` on line M were skipped"; also fold consecutive `unexpected top-level` lines into one message. Expected: 559 rows drop to 1-2 messages. UNVERIFIED (not built).

## 7. Limits
`hua run` is not in the oracle; `f2_tail` on lines inside untested rules can only be SILENT. Squire `home.hua` has no examples. f3 covered only seeds with a choice (Squire has no `choice` line). Second compiler not used.
