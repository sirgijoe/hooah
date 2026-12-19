# Retest candidates: cut, flat and no-effect items

Scope: docs/BENCHMARK-LEDGER.md (555 lines) and docs/AUDIT-silent-ignore.md (254 lines). docs/IDEA-STATUS.md: NOT FOUND (file absent). Not read: archive, ports, Joe folders, sealed sets, Squire. No benchmarks or compilers run.

Counts: 9 cut or not-built rows (none measured, table 2). 14 flat or no-effect rows (measured, table 1): DEPENDS-ON-COMPILER-FEEDBACK 8, PROMPT-ONLY 3, UNCLEAR 3.

## Table 1: measured flat or no-effect items

| # | Ledger entry (date) | Measured (ledger numbers) | Class | Silent-accept or diagnostic gap that could hide a gain | Retest |
|---|---|---|---|---|---|
| 1 | Efficiency run 2026-12-18, Group 1 (small tool fixes) | N-SMALL 83,062 vs b1 82,706 (+0.4%); SLICE-M 94,788 vs 95,227 (-0.5%); G1 98,532 vs 107,381 (-8.2%); n=3 each | UNCLEAR | Item 3 rewords the patch diff line; the ledger says three of three agents found the old line confusing, but no run shows a token effect. Runs predate the group 13 and 14 fixes. | Fold into a larger edit task |
| 2 | Group 2 (2026-12-18), diagnostics name the real file, Python-habit hints, error cap of 5 | N-SMALL 81,792; SLICE-M 91,353; G1 103,044 (means, n=3); totals 276.2k vs g1 276.4k and b1 285.3k; "flat" | DEPENDS (error text, hints) | Mini tasks contain no Python-habit code, so the hints could not fire. A harness rename of `entry:` gave 0/30, 0/110, 0/22 and that wave was discarded. | Tasks with `.get(k, 0)`, property-as-method and a line ending in an operator; count hint hits |
| 3 | Group 3 (2026-12-18), impact line, patch users line, patch --line, test folder | Totals 282.6k (+2.3% vs g2 276.2k); N-SMALL 82,599; SLICE-M 96,418; G1 103,557 (n=3) | DEPENDS (patch and test output) | Mini tasks never touch the new commands. G1 run 3 failed 155/160 on an ambiguous spec, so failure counts are not comparable. | Task that edits a module with dependent tests |
| 4 | Group 4 (2026-12-18), did-you-mean, failing `>>` rule line, unused-local warning, hua search | Totals 277.9k (-1.7% vs g3); N-SMALL 83,526; SLICE-M 91,208; G1 103,143 (n=3) | DEPENDS (checker warning, error text) | The unused-local warning fires on 224 existing example and plugin files. NOT FOUND whether those warnings reached agent output. | Count warning lines in agent output; rerun with the warning off |
| 5 | Group 5 (2026-12-18), deps, slice, rename, --timings | Totals 280.8k (+1.1% vs g4); N-SMALL 83,433; SLICE-M 94,733; G1 102,664 (n=3) | UNCLEAR (commands, not feedback or prompt text) | Mini tasks never call the new commands; ledger says only "no harm" is shown. | Task that uses deps, slice and rename |
| 6 | Group 6 (2026-12-18), status, new, patch --delete, fm --for, unused mark | Totals 283.2k (+0.8% vs g5); N-SMALL 85,031; SLICE-M 93,637; G1 104,528 (n=3) | UNCLEAR | Same as row 5. Unused-mark is an outline output, not a checker warning. | Same as row 5 |
| 7 | REN-M, Efficiency run 2026-12-18 | b1 85,360 (4/4/4 calls); g6 86,182 (6/4/5); g6c 86,891 (5/5/4); n=3 each | PROMPT-ONLY (command discoverability) | Agents used grep and sed unless the prompt listed the commands. Ledger says about 80k fixed overhead dominates a task this small. | Larger rename with many call sites, commands listed |
| 8 | `--no-core` in the context line, 2026-12-18 | Cell means 107,278 to 106,613 (-0.6%), 115,103 to 110,938 (-3.6%), 109,252 to 106,894 (-2.2%); n=3 each. Correction: zero `context` calls in either arm | PROMPT-ONLY | None: the changed text was never exercised. The ledger calls the difference run noise. | Only with a task where agents call `context` |
| 9 | FM-B, lists topic and informative fm --list, 2026-12-19 (Group 16 benchmark) | A mean 107,834 median 108,327; B mean 108,549 median 109,024 (+0.7%, +0.6%); n=9 each; core_notes fetched in 2 of 9 (A) vs 7 of 9 (B) | PROMPT-ONLY (topic text) | Confounded: agents reported facts missing from the shorter topic (map .len, m[k] += 1, pad_start, parameter copy) and fetched core_notes; the index changed in the same build. | Lists topic alone vs full core_notes on fact questions, n of 9 or more |
| 10 | Diagnose benchmark 1, Dec 18 (Group 15a, BH-N tasks) | No-diag mean 94,285 median 93,470, calls 7.89; diag mean 92,977 median 93,812, calls 6.33; n=9 each; diagnose called 0 times in 9 diag runs | DEPENDS (diagnose) | Task design: each BH-N defect passes every visible example, so diagnose had no failing example to group. The "no effect" describes the tasks, not the tool. | Do not cite as no-effect; row 11 supersedes |
| 11 | Diagnose benchmark 2, failing-start tasks BH-F1..3 (Group 15a, undated) | A control mean 92,350 median 92,247 (calls 5.89); B described 90,868 / 90,653 (-1.6%, -1.7%); C directed 91,359 / 90,391 (-1.1%, -2.0%); n=9 each; spread about 4%; diagnose used in 6 of 9 (B) and 8 of 9 (C) runs | DEPENDS (diagnose, misleading note) | diagnose's note "all N pass: rule it out" pointed away from the real culprit (texts.items, plan.set_servings) in 5 runs. Defect F2 (`.remove` on a by-value parameter) compiled silently on this build; group 14 warned only for Nothing-returning rules. | Build 15c; BH-F tasks; arm A vs C, 9 or more runs each; count runs where diagnose names the real defect |
| 12 | Hint experiment, group 15c build (undated) | Hint on (H) mean 90,862 median 90,877; hint stripped (N) 90,936 / 91,186 (-0.1%, -0.3%); n=9 each; tool calls 5.7 vs 6.1; hua calls 5.4 vs 9.0; 0 of 9 H runs called diagnose | DEPENDS (test failure hint) | The hint printed but no run acted on it, so the arms compare an unused line. Some N runs repeated test 8 to 14 times. Both arms ran with the by-value warning from 15c. | Prompt sentence telling agents to follow the hint, vs control; log diagnose calls |
| 13 | Warning control BH-F2, 15c vs 15a (undated) | W (15c, hint stripped) mean 90,276 median 89,789, calls 6.7; O (15a) mean 92,147 median 92,039, calls 6.5; n=6 each; W 1.9% below O (mean), 2.4% (median) | DEPENDS (checker warning) | O lacks the by-value warning and the 15b changes, so the warning is confounded. The O arm accepted the silent by-value mutation the warning targets. | Build with only the 15c warning change; BH-F2; 12 or more runs per arm |
| 14 | REN-L, group 11 (hint for a name assigned only inside a block, brief line; undated) | g11 mean 93,109 (96,459 / 92,680 / 90,189); b1 mean 93,978 (96,037 / 95,274 / 90,622); -0.9%; n=3 each | DEPENDS (hint) | NOT FOUND whether the new hint fired in any REN-L run. | Task that assigns a name inside an if block; count hint hits |

## Table 2: cut or not built (not measured)

| # | Item (ledger entry) | Reason recorded | Class | Measured? | Retest |
|---|---|---|---|---|---|
| C1 | Group 7 D7, `x = if c then a else b` | Contradicts "if is a statement"; would make `then` a keyword | UNCLEAR | No | None (design) |
| C2 | Group 7 D3, rule names as values | Runtime has no function value; checker has no function type | UNCLEAR | No | None (design) |
| C3 | Group 8 4.7, `{Int: V}` lookup fast path | Built, 0.42 vs 0.43 s, reverted; n NOT FOUND | UNCLEAR (runtime) | Micro-bench only | None; stdout verified identical |
| C4 | Group 8 4.6, 4.4, 4.2, full 4.1, G3, G2, G4 | Already done, or no profile hot spot, or not attempted | UNCLEAR | No | None |
| C5 | Group 9 cuts: payload-name renames, when-pattern fields, JSON/CSV keys | Refuse rather than guess | UNCLEAR (tooling) | No | Record-field rename in a json task |
| C6 | Group 10, "hua test x.hua on a module gives a link error" | Not reproduced; no message change | DEPENDS (error text) | No | Reproduce with a module-only file |
| C7 | Group 6, skipped B4 (patch auto-detect) and 1.12 (fuzz failure print) | Needs staging rework; unclear output | UNCLEAR | No | None |
| C8 | Pre-freeze C1 (tools/hua_edit), C4 (HUA_FM_FULL) | Deferred, no action | C1 UNCLEAR; C4 PROMPT-ONLY | No | None |
| C9 | Group 12 Fable list, not built: repair feedback for a wrong `>>` | Not built | DEPENDS (repair loop) | No | Most relevant to repair accuracy; not counted |

## Top 3 retest candidates

1. Row 11: diagnose, BH-F tasks, arm A vs C, on the 15c build. Adoption is shown (8 of 9 directed); the misleading "rule it out" note was fixed in 15c but never measured.
2. Row 12: hint plus one prompt sentence vs control. The hint was never acted on (0 of 9), so this is the cheapest test.
3. Row 13: warning isolation on BH-F2. The defect class is the silent by-value accept, and the O arm lacked the warning.

## Notes

- Numbers are quoted from the ledger as printed. The ledger gives no per-run standard deviation; NOT FOUND where a spread is not stated.
- Several headings carry no date (NOT FOUND); placed by the nearest dated section.
- docs/AUDIT-silent-ignore.md silent-accept findings (F1 named arguments ignored on rule calls, F2 `//` after a value, F4 check ignores extra files, F7 discarded rule call, F8 unreachable code, F11-F13 header tail and several items per line) are not recorded as hit by any ledger run (NOT FOUND). The audit reproduced them on a group 18 build the ledger does not name.
- Timing: all 2026-12-18 efficiency runs (groups 1-6, REN-M, --no-core) ran before group 13 (silent receiver no-ops such as `g.add(3)` on `[Int]?`) and group 14 (silent no-op warnings). Any token figure from those runs may include time spent on silent behaviour, in both arms. The ledger does not say whether agents hit it.
- Noise bands used by the ledger: about 10% (groups 2 and 5 notes), about 4% (diagnose benchmark 2), and about 80k fixed overhead per run (an estimate). Haiku only; all runs passed the hidden checks.
- The user's repair-accuracy metric (first-attempt fix rate of compiler-suggested corrections) is not measured anywhere in these two docs; only row C9 touches it.
