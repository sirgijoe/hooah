# Silent-accept probe: first run

Date 2026-12-19. Generator: `tools/silent_probe.hua` (Hooah, 512 lines) + runner `tools/silent_probe.sh` (POSIX sh + awk) + `tools/silent_probe.allow`.
Seeds: 17 files in `compiler/tests/silent_probe_seeds/` (all check clean and pass their `>>` examples on both compilers below) and the 6 handwritten
Squire files (main, inventory, catalog, categories, locations, home; read only, mutated in scratch copies, nothing written to the Squire folder).
Compilers: committed HEAD 183b3fd built in scratch (`$HOME/work/hq`), the compiler under test. A snapshot copy of the working tree
(built in scratch as `hqw`, taken 2026-12-19) was used only as a second opinion on mutants the committed compiler accepted.
Label on every figure: RAN = produced by the commands below in this session; UNVERIFIED = reasoning or heuristic classification.

Run commands (RAN): `sh tools/silent_probe.sh --work W --root2 HQW HQ compiler/tests/silent_probe_seeds` (20 s, 4 jobs on 4 cores),
`sh tools/silent_probe.sh --work W2 --root2 HQW --stress assets.hua --skip assets.hua HQ <squire src copy>` (about 10 min wall, 5 invocations of
the 180 s VM window; the runner keeps state in W2 and resumes). `sh tools/silent_probe.sh --summary W W2` prints the tables below.
Oracle: ERR = `hua check` fails; WARN = accepted, diagnostics differ from the seed; CHANGED = check output same, `hua test` differs; SILENT = same
check output and same `hua test` outcome. `hua run` is not used (see Limits). Per-entry example counts: Squire main reports 21 examples and that already
includes the examples of the modules it uses; the per-file counts (catalog 5, categories 10, home 16, inventory 9, locations 7) overlap and must not be summed. RAN.

## 1. Counts per family (RAN; 12,980 mutants = 4,248 seeds + 8,732 Squire)

Classes follow the FM-validity scheme. A = invalid and rejected/warned, diagnostic names the mutated line. B = SILENT after the allowlist = compiler-defect
candidate (some are UNCERTAIN, section 3). C = valid variation (CHANGED by `test`, or SILENT and allowlisted as valid). D? = rejected but the diagnostic
does not name the mutated line (mechanical flag; a human judged only the templates in section 4). E = valid code rejected: 0 found (section 5).
Allowlist: 5 entries, 307 rows (257 repeated assignments, 26 repeated prints, 18 `"".len`-style receivers, 1 edited example, 5 `return ""`).

| family | total | ERR | WARN | CHANGED | SILENT raw | A | B | C | D? |
|---|---|---|---|---|---|---|---|---|---|
| junk (append `zzz` `)` `,` `end`) | 5968 | 5968 | 0 | 0 | 0 | 5658 | 0 | 0 | 310 |
| nearmiss (keyword/type minus or plus a letter) | 1900 | 1900 | 0 | 0 | 0 | 1184 | 0 | 0 | 716 |
| named_add / misspell / swap (`zz:` on first arg) | 502 | 42 | 0 | 0 | 460 | 42 | 460 | 0 | 0 |
| delete (one token, 2 per line) | 1759 | 1592 | 39 | 34 | 94 | 1530 | 93 | 35 | 101 |
| duplicate (line twice) | 1492 | 806 | 26 | 126 | 534 | 401 | 251 | 409 | 431 |
| missing_arg (last argument dropped) | 502 | 493 | 0 | 2 | 7 | 490 | 7 | 2 | 3 |
| receiver (first receiver becomes `""`) | 443 | 378 | 0 | 19 | 46 | 378 | 28 | 37 | 0 |
| return_type (header type swapped, `return ""`) | 176 | 165 | 1 | 5 | 5 | 119 | 0 | 10 | 47 |
| discard (`x = call()` becomes `call()`, `return` dropped) | 216 | 132 | 0 | 6 | 78 | 80 | 78 | 6 | 52 |
| drop_question (first `?` removed) | 22 | 15 | 0 | 2 | 5 | 9 | 5 | 2 | 6 |
| ALL | 12980 | 11491 | 66 | 194 | 1229 | 9891 | 922 | 501 | 1666 |

(named_add rows with names `named_misspell`/`named_swap` did not occur: no seed line uses named arguments on a call that has two.) UNCERTAIN is not a column:
it is assigned by hand to the groups marked UNCERTAIN in section 3, which sit inside B.

## 2. Re-discovery of the audit findings (generator validation)

| finding | found? | evidence |
|---|---|---|
| F1 named args ignored | YES, RAN | 460 SILENT `named_add` rows (e.g. `>> clamp(zz: 5) == 5`, `id = str(zz: rec, "key")`); the working-tree snapshot rejects all 460 (RAN, column alt), so it is fixed there |
| F11 text after a block header | YES, RAN | `else not inventory.put(files,file,req.body)` (home.hua:225), `if changes.is_empty changes.len != catalog.num(v,"count")` (categories.hua:65), `else if files.exists(..) files.exists(..)` (main.hua:170). Repro: `if a b` / `else n = 2` in a 6-line file: check clean, example passes |
| F12 arm bodies skip one-statement-per-line | YES, RAN | home.hua:124 `h.code Text(rng.int(100000,999999))` (a `=` deleted) in a multi-line arm is accepted; repro `y = 5 y = 6` in an arm: check clean, example `f(1) == 6` passes |
| F7 discarded call/value, no warning | YES, RAN | 74 bare-call rows + 63 repeated bare-call rows, e.g. `m.remove("full")`, `Pass(c)` twice |
| F8 code after return | YES, RAN | 85 rows (a `return X` line repeated) |
| F24 `V()` pattern for a payload variant | YES, RAN | 7 rows, repro `Bad() => 2` for `Bad(why Text)`: check clean, example passes |
| F2 `//` after a value | NO (gap) | the junk set has no `// k`; add `// 2` and `// k` to the junk list |
| F3 variant message string | NO (gap) | no seed uses the form |
| F13 several declarations per line | PARTLY, UNVERIFIED | `data Device` repeated accepted at catalog.hua:7 (the second header probably parsed as a field); not isolated |
| F9, F10, F14-F16, F4-F6 (CLI) | NOT COVERED | no mutation family; CLI fuzz is a separate step in the audit |
Not re-found by design: F2, F3, F9, F10, F13 need seeds or families that this first generator does not have.

## 3. SILENT list (B) grouped by cause (RAN counts by regex on the mutated line, so the grouping is UNVERIFIED; every repro below RAN on the committed compiler)

Full row list: `sh tools/silent_probe.sh --summary W W2` (section "SILENT after allowlist").
1. F1 named args: 460 (above).
2. NEW-1 `.print(..)` ignores its receiver: 25 rows (`"".print("a")`, `5.print("on an Int")` print text; on any value). Repro (RAN, committed and working-tree snapshot):
   `rule main(sys)` / `"".print("silent print on a Text")` / `5.print("on an Int")` / `end` gives `hua check` clean and `hua run` prints both lines. Other methods are checked: `true.exit(2)` is an error (`Bool` has no method `.exit`).
3. NEW-2 a bare value statement is accepted without a warning when it is `Fail(..)`, `Pass(..)`, a constructor, a rule call, a literal or a name: 39 `Fail/Pass/Hold` rows (return dropped), 74 bare calls, 63 repeated bare values, 14 bare names/literals. Minimal repro (RAN, both compilers):
   `rule f(n Int) Int fails Text` / `if n < 0` / `Fail("negative")` / `end` / `Pass(n)` / `end` plus `>> f(0 - 1) == Fail("negative")`: `hua check` clean, `hua test` FAILS (the Fail is dropped, the rule returns Pass). Same for a bare `0` in an `if` branch of an `Int` rule (RAN: check clean, example fails). The existing "computed and discarded" warning fires for `n > 0` but not for these.
4. Repeated line is accepted: `use json` twice (36 rows; RAN repro, clean), a repeated `else if <same condition>` (7 rows; second branch is dead), a line after `return` (85 rows, F8). UNCERTAIN whether FM forbids a duplicate `use`.
5. F11 header tail / F12 arm tail: about 20 rows (section 2).
6. F24 `V()`: 7 rows.
7. NEW-3 `["".Value]()` accepted as a list-of-`json.Value` type: 3 rows (categories.hua:37, locations.hua:19, home.hua:113). Repro (RAN, both compilers): `use json` / `xs = ["".Value]()` / `xs.add(json.Int(1))` / `sys.print(xs.len)` runs and prints 1. `[zzz.Value]()` is an error, so only a string-literal qualifier slips through. Low severity.
8. Rule header without return type while the body ends in a value (catalog.hua:44, 161, inventory.hua:87, `rule alive(..)` minus `Bool`): 3 rows accepted with no warning, UNCERTAIN (a simple `rule alive(n Int)` / `n > 0` does warn, RAN, so the guard misses longer last expressions such as `a and not b.or(false)`).
9. `?` dropped (`pic = image.resize(..).or_err("..")` keeps a Result in a variable): 5 rows, UNCERTAIN (may be valid: the variable simply holds the Result).
10. Delete/receiver/return_type residue that is probably valid but untested (about 60 rows, e.g. `n - 1` becoming `- 1` in an untested private rule, `"".starts_with("sku:")` in an untested branch): these are C-by-judgement, UNCERTAIN, left in B because nothing proves them valid. Squire `home.hua` has no examples of its own, so many semantic mutants there cannot change `test`.

## 4. Class D: rejected with a misleading diagnostic (RAN rows, judgement by hand)

| mutation | mutated line | message | why it misleads | rows |
|---|---|---|---|---|
| `end` appended to an `if` header (or `else` line repeated) | `if n > LIMIT end` (s01_arith.hua:10) | `line 12: unexpected else: else is a reserved word in Hooah; if it is meant as a variable name, rename it (for example else_val)` | wrong line and wrong cause: the real problem is an extra `end` two lines earlier; the advice (rename a variable) sends an agent the wrong way | 98 |
| `end` lost or added in a block | `en` / `ends` at s01_arith.hua:16 | `line 19: unexpected >>` | right place is two lines up; message names a test marker, not the unbalanced block | 194 (location only; the cause is not wrong) |
| `x = ` dropped from a binding | catalog.str(v,"sack") at categories.hua:31 | `line 46: unknown name sack; did you mean catalog.save?` | the name is unbound because its assignment line was damaged 15 lines up; the suggestion is an unrelated module member (repair test below: not fixed) | 28 not-fixed suggestions, all of this shape |
| header type swapped | `rule clamp(n Int) Text` (s01_arith.hua:9) | `line 11: return type expects Text, found Int` | points at the body line, not the header that was changed (UNCERTAIN whether to call it misleading; the message is accurate) | 47 flagged D? |
The remaining D? rows (1,666 in total) are mechanical "reported line is not the mutated line" flags that were not hand-judged: UNVERIFIED as to misleading.

## 5. Class E (valid code rejected) and the second compiler (RAN)

- All 17 seeds and all 6 Squire files check clean and pass their examples unmutated on both compilers (BASE rows, `alt` rc0 each).
- Class C set (194 CHANGED + 307 allowlisted + the other accepted mutants, 1,423 accepted rows re-checked): the working-tree snapshot accepted every one except the 460 `named_add` rows (correct rejections of F1). Zero class E in this sample. Accepted-row counts by family on the snapshot: duplicate 660 ok, delete 128, discard 84, receiver 65, missing_arg 9, return_type 10, drop_question 7. The snapshot also rejects `hua check a.hua b.hua` (F4 launcher strictness), RAN.
- The snapshot still accepts NEW-1, NEW-2 and NEW-3 (RAN with the repros above).
- Caveat: C was judged by "accepted by the committed compiler", so class E can only appear for valid mutants the committed compiler also rejected, which this run cannot see (no mutant was hand-verified valid and rejected). UNVERIFIED.

## 6. Diagnostic quality over rejected mutants (RAN; n = ERR rows)

| family | n | location accuracy (message names mutated line) | rows with extra errors | avg extra errors | max extra | repairs tried |
|---|---|---|---|---|---|---|
| junk | 5968 | 94.8% | 1264 | 0.56 | 4 | 0 |
| nearmiss | 1900 | 62.3% | 990 | 1.39 | 4 | 108 |
| delete | 1592 | 93.9% | 637 | 1.06 | 4 | 2 |
| duplicate | 806 | 46.5% (a repeated line shifts every later line, so low is partly the method) | 242 | 0.68 | 4 | 0 |
| receiver | 378 | 100.0% | 76 | 0.33 | 4 | 0 |
| missing_arg | 493 | 99.4% | 19 | 0.05 | 4 | 5 |
| return_type | 165 | 72.1% | 80 | 0.97 | 4 | 0 |
| discard | 132 | 60.6% | 86 | 1.13 | 4 | 10 |
| drop_question | 15 | 60.0% (n small) | 8 | 1.33 | 4 | 0 |
| named_add | 42 | 100.0% (n small) | 9 | 0.55 | 4 | 0 |
| ALL | 11491 | 85.5% | 3,411 (29.7%) | 0.76 | 4 | 125 |

Cascade rate = error lines beyond the first per single mutation. The maximum of 4 in every family suggests the checker stops at 5 errors (UNVERIFIED).
Repair accuracy: only messages with `did you mean `X`` were applied (sed-style replace of the first backticked name in the mutated line, then `check`, then the seed's examples):
125 attempts (1.1% of rejected mutants offer a suggestion), 96 fixed and the seed examples pass (76.8%), 0 check-only, 29 not fixed (23.2%). Seeds 16 of 17 fixed; Squire 80 of 108 fixed (74%).
Every not-fixed case is an `unknown name` suggestion that picked an unrelated module member (class D above). Small samples: the seeds figure is n = 17; treat it as an anecdote.
The 98.9% of rejected mutants whose message offers no suggestion are not measured for repair accuracy.

## 7. Timing and stress (RAN)

- assets.hua (356,601 bytes, one very long base64 line): `hua check` OK in 112 ms; `hua test` says no examples ran. No mutants were generated for it.
- Generator: 4,248 seed mutants in 20 s; Squire 8,732 mutants in about 10 min wall (slow: home.hua and main.hua check in 0.2 s and import many modules).

## 8. Limits and how to extend

- `hua run` is not part of the oracle (a C compile per mutant); the oracle is check plus test. Mutants in code with no covering example (large parts of Squire home.hua) can be classified SILENT only by check, so B contains untested-but-valid rows.
- Lines over 240 characters and comment-only lines get no mutants; junk is added before a trailing comment.
- Missing families: `// k` junk (F2), variant message strings (F3), duplicate map keys, unused `use`, CLI/launcher flags, manifests, plugin native forms.
- No stdlib gap blocked the tool: it uses `proc.run_args`, `fs.read/write/append`, Text slicing and `.words`, nothing else.
- Re-run after every compiler group: `sh tools/silent_probe.sh --work W HQ compiler/tests/silent_probe_seeds` (about 20 s) and diff the SILENT list.
