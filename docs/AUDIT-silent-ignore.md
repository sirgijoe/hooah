# Audit: input that is accepted but ignored ("silent ignore")

Status: design and scoping only, 2026-12-19, written against HEAD 183b3fd. No compiler source was changed.
Why: for an AI-first language a clean compile tells the model its instructions were understood. Anything
accepted but partly or fully ignored is a correctness bug (the group 19 `use fishing.plan` case).

Evidence labels
- RAN-g18: reproduced with `sh hua.sh` in the group 18 build (`~/work/compiler-g18`), the only built compiler
  on the VM. Its sources differ from HEAD (groups 18-19), so every RAN-g18 item must be re-run on a HEAD build;
  the cited HEAD lines were read and still show the same code path.
- UNVERIFIED: reasoned from the HEAD source only. Treat as a hypothesis.
Severity: S1 silently wrong result > S2 misleading success > S3 cosmetic. Risk = chance a fix breaks existing programs.

## 1. Findings

### S1: silently wrong result

F1. Named arguments on rule and method calls are parsed and then ignored. RAN-g18
- Where: `compiler/src/parser.hua:638-641,655` stores `name:`; `checker.hua:4021-4050,1366-1427` reads the names
  only for `data` and variant constructors. No other call path looks at them.
- Repro: `rule add(a Int, b Int) Int` / `a - b` / `end`; `sys.print(add(b: 1, a: 10))` prints `-9`.
  `add(zzz: 1, qq: 10)` also prints `-9`. `[1,2].join(sep: ",")` and `"a,b".split(by: ",")` compile.
- Expected: error. Risk: low (grep finds at most 5 candidate lines in compiler/src, examples, plugins).

F2. `//` after a value still drops the rest of the line in most shapes. RAN-g18
- Where: `compiler/src/lexer.hua:79-111`. The Python-division guard (85-106) fires only for a comment that is
  only a number, or one bare lowercase word when the token two back is an operator or `return`.
- Repro: `q = xs.len // k` prints 4 for a 4-item list and k = 2. `mid = (lo + hi) // n` prints 12 for 2, 10, 3.
  The only hint is the unrelated warning "`k` is assigned but never read". `avg = total // items.len` (dot in
  the word) is skipped by the guard the same way (UNVERIFIED).
- Expected: error whenever a `//` follows a value token on the same line and the comment text reads as an
  expression (names, numbers, dots, brackets, operators only). Risk: low to medium. A grep for trailing
  comments on string-free code lines in compiler/src, examples and plugins found none; the training corpus
  must be counted before the rule ships (see decision D2).

F3. A variant's message string is dropped, and it switches off constructor checks. RAN-g18
- Where: `parser.hua:1441-1446` keeps only `has_msg` (the text is thrown away); `checker.hua:1406-1408`
  returns early for a field-less variant that has one.
- Repro: `choice S` / `Ready "all good"` / `Blocked(why Text)` / `end`; `a = Ready(1, 2, "x")` compiles and
  `Text(a)` prints `Ready(1, 2, "x")`. The string is never printed anywhere. FM.md and SPEC.md do not describe
  the form, yet `examples/apps/workspace_audit/model.hua:16-19` and `examples/language_test/inventory/main.hua:35`
  use it with f-strings whose `{path}` is never checked.
- Expected: either the message has a defined effect, or it is an error. The arity check must apply either way.
  Risk: medium (shipped examples use the form). Decision D3.

### S2: misleading success

F4. `hua check|test|build` ignore extra files and unknown flags. RAN-g18
- Where: `hua.sh:24` (any `-x` word is waved through), `hua.sh:99,151-159,183` (entry is `$2`, the rest is never
  looked at for `check`); `hua.ps1:178-186` (first unknown word and everything after go to the program).
- Repro: `hua check ok.hua bad.hua` prints `OK: ok.hua checked cleanly`, exit 0; bad.hua is never read.
  `hua check ok.hua --strict --json`: OK. `hua test ok.hua --fuz`: runs the plain tests. `hua check ok.hua -o zzz
  --allow-slow`: OK.
- Expected: exit 2 with `unknown flag` (bin/hua already does this for outline, patch, context, diagnose, fm,
  slice, testlist: `main.hua:1377,2304,2462,2675,2813,3599,4178`). For `run`, words after the file stay program
  arguments. Risk: none for programs; scripts that pass stray flags start failing (that is the point).

F5. `hua.sh` and `hua.ps1` accept different flags. RAN-g18 (sh side), UNVERIFIED (ps1 side, read only)
- `-OutExe out` / `-Gui`: `hua.ps1:181-182` reads them; `hua.sh:153` knows only `-o`. `sh hua.sh build ok.hua
  -OutExe /tmp/out.exe` exits 0 and writes `build/cli/ok` instead. SPEC.md section 5 documents both spellings.
- `--o out` (typo) is ignored the same way on both.
- `check --json`, `run --trace`, `test --coverage`, `fm --budget` ...: `hua.ps1:12-25` routes them to the Python
  front end (`hua:31-34`); `hua.sh` ignores them and answers as if they were not there.
- `--timings` on `run`/`build`: `hua.sh:18` strips it only for check/test, so it reaches the program as an
  argument; `--allow-slow` is swallowed for every command (`hua.sh:17`, `hua.ps1:52`).
- Flag order: ps1 takes `-o`, `-v`, `--fuzz` in any order after the file; sh needs `-v`, then `-o`, then `--fuzz`.
- Expected: one flag table per command shared by both launchers; anything else exit 2. Risk: none for programs.

F6. `hua pin|trust <folder> extra` drops the extra words. UNVERIFIED
- Where: `hua.sh:93`, `hua.ps1:116` pass only `$2`; bin/hua itself wants exactly two (`main.hua:3092-3097`).
- Expected: usage error, exit 2. Risk: none.

F7. A discarded call of a rule that cannot have an effect gives no warning. RAN-g18
- Where: `checker.hua:6692-6706` (`_pure_expr` knows only method callees), `6772-6776` (`_noop_msg` returns ""
  for a plain rule call).
- Repro: `rule total(xs [Int]) Int` ...; a line `total([1, 2])` alone: no warning, the result is lost.
  Parameters are copies and the rule takes no capability, so the call provably does nothing.
- Expected: warning "result of `total(..)` is discarded". Risk: none (warning).

F8. Code after `return`, `break`, `continue` is accepted without a word. RAN-g18
- Where: no check exists (grep for unreachable in checker, main, devtools finds nothing).
- Repro: `return` / `sys.print("never")` inside `main` compiles clean. Expected: warning. Risk: none.

F9. Duplicate keys in a map literal: last one wins, no message. RAN-g18
- Repro: `m = {"a": 1, "a": 2}`; `m["a"]` is 2. A duplicate `when` arm is already an error. Where: map literal
  check in `checker.hua` (no duplicate test found; line to be pinned by Opus). Expected: error for literal keys.
  Risk: low.

F10. Unused `use`: no warning. RAN-g18
- Repro: `use json` / `use csv` in a file that calls neither. Expected: warning (the model believes it wired a
  module in). Risk: none.

F11. Text after a block header becomes the first body statement. RAN-g18
- Where: `parser.hua:1148` (if), `1162`, `1166` (else if, else), `1186` (while), `1217` (each), `1596` (rule):
  `_parse_block` starts on the same line, no end-of-line check after the header.
- Repro: `if x > 1 sys.print("a")` + `end`, `while x > 0 x -= 1` + `end`, `else sys.print("small")` all compile
  and run. `rule f(x Int) Int x` puts `x` in the body (UNVERIFIED).
- Not dropped, but a second undocumented syntax: SPEC section 2 says headers end at the line break. Expected:
  error "put the body on the next line". Risk: medium, count the corpus first.

F12. `when` arm bodies skip the one-statement-per-line rule. RAN-g18
- Where: `parser.hua:1290-1312` has no check like `1100-1108`.
- Repro: in a multi-line arm, `y = 1 sys.print("two on a line")` compiles. Expected: same error as in any other
  block. Risk: low.

F13. Several declarations on one line are accepted. RAN-g18
- Where: `parser.hua:1358-1378` (data fields), `1401-1447` (variants), `1837-1846` (constants).
- Repro: `name Text age Int` (two fields), `LIMIT = 1 MAX = 2` (two constants), `Ready Blocked` (two variants,
  UNVERIFIED). A variant with no closing `)` is accepted when the line ends there (`1437-1439`, UNVERIFIED).
- Expected: error "one field per line". Risk: low.

F14. `hua check` says "checked cleanly" above warnings, and only 5 warnings are shown. RAN-g18 (wording)
- Where: `hua.sh:183`; cap in `main.hua:3452-3473` (`(+N more warnings)`).
- With F2 the one useful hint is a warning that can fall past the cap. Expected: `OK: f.hua checked, N warning(s)`
  and a way to see all (`-v`) or fail on them (`--strict`). Risk: none. Decision D4.

F15. `hua test file.hua` with zero examples exits 0; `hua test folder` with none exits 1. RAN-g18 (file side)
- Where: runtime summary + note (`0 examples: 0 passed, 0 failed`), `hua.sh:81`. Expected: one answer. Decision D5.

F16. Unreadable files read as empty in the tools. UNVERIFIED
- Where: `main.hua:4216` (testlist: a file that cannot be read has "no examples" and is left out of the run),
  `4077` (status), `1294,1338` (outline --project parses ""), `884,2761,4200` (a folder that cannot be listed
  is an empty folder), `3440` (help prints nothing when docs/FM.md is missing).
- Expected: name the file and exit 1 (testlist, status) or print a note (outline). Risk: none.

### S3: cosmetic or narrow

F17. A return type that does not parse is dropped (`parser.hua:1512-1518`, `tp.stmts.len == 0` is not an error).
  The probes `rule f() [Int` and `rule f(x Int) Int -> Int` both ended in some other error (RAN-g18), so no
  silent case is known; add the direct error. A type `fs.` loses its dot (`parser.hua:184-190,265-272`),
  UNVERIFIED; same for a `when` pattern `mod.` (`998-1006`).
F18. `native handle Name junk`: the rest of the line is skipped (`parser.hua:1822-1828`). UNVERIFIED, plugin authors only.
F19. `plugin.json` `"fake"` is a known field (`main.hua:22,247`) that nothing reads; `hua pin` copies it
  (`1186`). Every shipped manifest carries `"fake": ""`. Either use it or drop it at format 2.
F20. `plugins/TRUSTED.json`: `format` is parsed (`main.hua:486-489`) and never compared; unknown keys pass because
  typed JSON allows extra fields (`497`). UNVERIFIED. plugin.json itself is strict (`200,250`). hua.toml is strict
  (`impact.hua:403-409`).
F21. Source bytes that are not UTF-8 compile and are printed raw (RAN-g18: a Latin-1 byte in a string). A BOM is fine.
F22. `todo` is a keyword (`lexer.hua:37`, fault R805 at `codegen.hua:2770`) that FM.md and SPEC.md never mention;
  `hua check` passes a rule whose body is `todo`. Document it.
F23. `bin/hua <build|test> in out.c extra...` ignores words after the third unless the fourth is `--split`
  (`main.hua:3343`). Internal interface, low.
F24. A payload variant matched without its values (`B => ...` for `B(why Text)`) is accepted (RAN-g18). Probably
  intended; say so in FM `when`, or require `B(_)`.
F25. `<T>` after a user rule called `parse`, `recs` or `ask` (`parser.hua:576-582,671-674`): the type text is
  appended to the argument names and then ignored. UNVERIFIED.

### Already guarded (group 14-19), keep as regression seeds
- Pure value on its own line (`x == 2`, `x + 1`, `[1,2].len`, `"abc".upper`, strings, lists, maps, sets):
  warning, `checker.hua:6757-6800`. `when` whose arms are all values: `6882`.
- Local assigned but never read: `devtools.hua:2344-2430`. By-value parameter changed in a `Nothing` rule:
  `checker.hua:7007-7013`. `"x is {x}"` without `f`: `checker.hua:7205`.
- A dropped fallible call is an error: `checker.hua:1091,1102`. Statement junk in a normal block ("one statement
  per line"): `parser.hua:1100-1108`. `use` tail: `parser.hua:1638-1671`. Unknown plugin.json fields, hua.toml
  settings, duplicate rule/constant/`when` arm, non-Bool `>>`, `rule main()` without `sys`: all errors (RAN-g18).
- Check vs test vs run (category h): `check` type-checks `>>` examples and never runs them (documented, FM core
  notes); `check` passes a file with no `main`, `run`/`build` refuse it with a clear error. No hidden gap found
  beyond F14 and F15.

## 2. Method: a probe generator Opus can run

Goal: find the cases reading cannot. One script, `tools/silent_probe.hua` (plain `fs` + `proc`), output one line
per probe: `class file:line mutation`.

Seeds: one small valid program per line type, each with a `main` that prints a value depending on that line and
one `>>` example. Line types (about 30): `use x`, `use a.b as c`, constant, `data` header, field, `choice`
header, plain variant, payload variant, `rule` header (plain, with result, with `fails`), `native rule`,
`native handle`, `>> expr`, `>> (args) == v`, assignment, `+=`, call statement, `return`, `return x`, `break`,
`continue`, `if`, `else if`, `else`, `while`, `each .. from`, `each .. from a..b`, `when`, one-line arm,
multi-line arm header, `end` (of each block kind), comment-only line, code + comment.

Mutations per seed line
- M1 append junk: each of `zzz`, `1`, `"s"`, `x = 1`, `, y`, `: Int`, `as q`, `then`, `do`, `{`, `)`, `// 2`, `// k`.
- M2 rename a keyword to a near miss: `rul`, `ends`, `els`, `elif`, `whle`, `frm`, `fail`, `retrun`, `None`,
  `True`, `chioce`, `dat`, `usee`, `natve`.
- M3 names: swap two named arguments, misspell one, add a name to a method call.
- M4 delete one token (a `)`, a type, an `end`).
- M5 duplicate the line (duplicate field, variant, map key, arm, `use`).

Oracle (pass/fail): take the seed's baseline B = exit code + stdout of `hua check`, `hua test`, `hua run`.
A mutant PASSES when at least one holds: (a) non-zero exit with a message naming the mutated line; (b) a warning
line naming the mutated line; (c) stdout or exit code of `run`/`test` differs from B. Otherwise it is SILENT
and is a finding. Mutants that pass only by (c) are printed as CHANGED for a quick human look: they are the
"junk became a second statement" family (F11-F13). Run `check` first; `test`/`run` only for mutants `check`
accepts (keeps the C compiler out of most probes: roughly 30 seeds x 40 mutants, a few hundred `check` calls).

CLI fuzz: for each command in `HUA_COMMANDS` (`main.hua:3450`) and each launcher: every flag of every other
command, each documented flag with one letter dropped, single-dash and double-dash swaps, one extra positional
(an existing file and a missing one), a flag after `--`. Oracle: exit 2 with `unknown flag` or `usage`, or the
flag's documented effect is visible; exit 0 with output identical to the run without the word is SILENT. Run the
same table through `hua.sh` and `hua.ps1` and diff the classes (the ps1 side needs Windows: Joseph's PC or Joe).
Env vars: for each `HUA_*` the launchers and compiler read (HUA_VERBOSE, HUA_SPLIT, HUA_TIMINGS, HUA_CC,
HUA_JOBS, HUA_UNIT_CACHE, HUA_TEST_TIMEOUT, HUA_FUZZ_TIMEOUT, HUA_TEST_HINT, HUA_PLUGIN_ROOT, HUA_PATCH_ROOT,
HUA_TYPED, HUA_FM_FULL) set a nonsense value (`abc`, empty, `-1`) and expect a message or the documented default.

Manifest probes: add an unknown key, a misspelt key and a wrong-typed value to plugin.json, TRUSTED.json and
hua.toml; expect an error naming the key (covers F19, F20).

FM probes (category g): for each `--flag` and each method named in FM.md, one program or command where the
feature should change the output; "no difference" is a finding. `tools/fm_audit` is the natural home.

Corpus impact: before any fix that turns accepted text into an error, run the HEAD compiler with the new check as
a warning over examples, plugins, compiler/tests and the training corpus, and count hits (never the sealed set).

## 3. Order of fixes (smallest and safest first)

Each fix lands with a test that fails first; names are proposals for `compiler/tests` + MANIFEST.txt.

| # | Fix | Finding | Kind | Failing-first test |
|---|-----|---------|------|--------------------|
| 1 | Launchers: unknown flag or extra file on check/test/build is exit 2; `-OutExe` accepted by hua.sh; pin/trust arity | F4 F5 F6 | launcher only | `agent_cmds/cli_unknown_flag`, `cli_check_extra_file`, `cli_outexe_sh` |
| 2 | Named arguments on rule and method calls: error | F1 | checker | `silent_named_arg_rule.hua`, `silent_named_arg_method.hua` |
| 3 | Variant message: arity check always applies | F3 (part) | checker | `silent_variant_msg_arity.hua` |
| 4 | `//` after a value with an expression-like comment: error | F2 | lexer | `silent_slash_slash_member.hua`, `silent_slash_slash_paren.hua` |
| 5 | Warnings: discarded pure rule call, unreachable statement, unused `use` | F7 F8 F10 | checker, warnings | `warn_discarded_rule_call.hua`, `warn_unreachable.hua`, `warn_unused_use.hua` |
| 6 | Duplicate literal map key: error | F9 | checker | `silent_dup_map_key.hua` |
| 7 | `check` wording with warnings, cap visible, `--strict` | F14 | launcher + main | `agent_cmds/cli_check_warning_wording` |
| 8 | One item per line: arm bodies, fields, variants, constants; missing `)` in a variant | F12 F13 | parser | `silent_arm_two_stmts.hua`, `silent_two_fields.hua`, `silent_variant_paren.hua` |
| 9 | Header must end its line (if, else, while, each, rule) | F11 F17 | parser | `silent_header_tail_if.hua`, `silent_header_tail_rule.hua` |
| 10 | Tools: unreadable file is an error; `test` with zero examples policy | F15 F16 | main, launcher | `agent_cmds/cli_testlist_unreadable`, `cli_test_zero_examples` |
| 11 | Manifests and docs: `fake`, TRUSTED `format`, `todo`, variant message, `B =>` | F19 F20 F22 F24 | main + FM | `plugin_fake_field.hua`, FM audit lines |

Steps 1-3 and 5-7 cannot break a correct program. Steps 4, 8 and 9 need the corpus count first. The probe generator
(section 2) should be built right after step 1, so steps 2-11 are driven by its SILENT list, not by this reading.

## 4. Summary

1. 25 findings: 3 give a silently wrong result, 13 a misleading success, 9 are cosmetic or narrow.
2. Worst: named arguments are ignored on every rule and method call (`add(b: 1, a: 10)` runs as `add(1, 10)`).
3. `//` still eats real code after `.len`, `)` or a dotted name; the existing guard covers two shapes only.
4. A variant's message string is thrown away and disables constructor checks for field-less variants.
5. `hua check a.hua b.hua` reports OK and never opens b.hua; unknown flags are ignored by check, test, build.
6. hua.sh and hua.ps1 disagree on `-OutExe`, `-Gui`, flag order and the Python-front-end flags.
7. The parser accepts body text on header lines and several fields, variants or constants per line.
8. Missing warnings: discarded pure rule call, unreachable code, unused `use`, duplicate map keys.
9. 16 findings were reproduced, at least in part, on the group 18 binary; the rest are source-only hypotheses, all marked.
10. Next step: launcher strictness (no language risk), then the probe generator, then F1-F3.

## 5. Decisions for Joseph

D1. Named arguments on rule calls: reject, or check and allow? Recommend: reject with "named arguments are for
    `data` and variant constructors"; it is the smallest rule and FM never offered the other.
D2. `//` after a value: error for expression-like comments, or forbid every trailing comment on a code line?
    Recommend: the narrow error first, behind a corpus count; go to the broad rule only if the probe still finds holes.
D3. Variant message strings (`ReadFailed(path Text) f"cannot read {path}"`): implement (as `Text(v)`), or
    deprecate? Recommend: fix the arity hole now, warn "this message is not used yet", decide the feature after the freeze.
D4. Warnings and exit codes: should `hua check --strict` (warnings fail) exist, and should agents use it by
    default? Recommend: yes to both; plain `check` keeps exit 0 but stops saying "cleanly" when it warned.
D5. `hua test file.hua` with no examples: exit 0 or 1? Recommend: exit 1, same as the folder form, since
    "checked nothing" is not a pass.
    DECIDED Dec 19 (Joseph: "do what you recommend"): exit stays 0, the note goes to stderr. Reason: 7 existing example-free `pass`
    fixtures (noop, typed_lib, ...) are valid library files, so exit 1 would call them failures. This replaces the exit-1 recommendation.
D6. Header-line and one-item-per-line strictness (F11-F13): errors now, or warnings for one release?
    Recommend: errors, after the corpus count shows the hit rate; the training data should never teach the loose forms.
D7. Who runs the probes: Opus through `hua check/run` on Linux, and Joe on the PC for the hua.ps1 half?
    Recommend: yes; build the generator as a .hua tool so Joe can rerun it after every compiler group.

## Group 23 (2026-12-19, built on HEAD 70faa79 / code 0209de9)

Corpus: every `.hua` under compiler/src, compiler/tests (silent_probe_seeds included), examples, plugins and tools: 1,685 files
(the brief said about 3,800; that count is not reproduced here). Each item was counted by running `hua check` on all 1,685 files with
the HEAD compiler and the group 23 compiler and diffing exit code and output (RAN). Tests: `compiler/tests/silent23/run.sh` (fails on
HEAD, passes on group 23, RAN) and `run.ps1` (UNTESTED-WIN); 12 fixtures appended to MANIFEST.txt.

| item | result | kind | corpus |
|---|---|---|---|
| Same module `use`d twice in one file (`use json` / `use json`, also `use a.b` / `use a.b as c`) | FIXED: "`use json` is already on line 2; remove this line" (parser) | error | 0 files. Two different modules under one name already had a loader error, which is kept |
| F9 duplicate literal key in a map literal (`{"a": 1, "a": 2}`, `{10: .., 1_0: ..}`) | FIXED: "`"a"` is in this map twice; the later value replaces the earlier one, so keep one" | error | 0 files. Computed keys are not compared |
| F8 a line after `return`, `break`, `continue` in the same block | FIXED: "this line never runs: the `return` on line N leaves the block first" (one per block) | warning | 0 files |
| F10 unused `use` | FIXED: "`use csv` is not used: nothing in this file names `csv`; remove the line" | warning | 12 files warn (12 `use` lines: 6x `use proc`, 2x `use dialogs`, 2x `use ui`, `use time`, `use fs`). False positives 0: for 11 of them the C output is byte-identical with the line blanked; the 12th is `plugin_uses_ui/plugins/demo/demo.hua`, whose unused `use ui` only exists to trigger the plugin-needs error (it warns only when checked on its own, never as a plugin). Counted as used: the name anywhere in code or a type (`fs.Files`, `[json.Value]()`), a bare type or variant another loaded module declares, and a user module with `>>` examples (FM: `hua test` runs a used module's examples) |
| F15 `hua test file.hua` with no examples | PARTLY: the note now goes to stderr. Exit code stays 0 | runtime | D5 (exit 1) is HELD: with exit 1, 7 existing manifest `pass` fixtures fail (jobs_copy_probe, miscompile-tests/todo_last_line, silent14/fstr, noop, noop_more, param_copy, typed_lib); they need reclassifying to `probe` (an edit of existing manifest lines) before exit 1 can ship |
| Probe UNCERTAIN: `else if` repeating an earlier condition of the same `if` | FIXED: "this `else if` repeats the condition on line N, so its branch never runs" | warning | 0 files. Only pure conditions are compared (a repeated rule call may differ) |
| Probe UNCERTAIN: result type deleted from a header, body ends in a longer value (`n > 0 and not m.get("dead").or(false)`) | FIXED: "rule `alive` returns Nothing (no result type in its header), so this last value is thrown away; if it is the result, write `rule alive(..) Bool`" | warning | 0 files. Only operator values (`and`, `==`, `not`, ...) that the older no-op warning missed |

Not changed: FM.md and `hua fm --brief` (byte-identical). `ProgramAst` gained `use_lines` (the line of each `use`).

## Group 24 (2026-12-19, built on HEAD 7087419)

Corpus: every tracked `.hua` under compiler/src, compiler/tests (silent_probe_seeds included), examples, plugins and tools: 1,697 files (the
1,685 of group 23 plus its 12 fixtures). Each item was counted by running `hua check` on all 1,697 files with the HEAD compiler and the group 24
compiler and diffing exit code and output (RAN). Tests: `compiler/tests/silent24/run.sh` (fails on HEAD, passes on group 24, RAN) and `run.ps1`
(UNTESTED-WIN); 19 fixtures appended to MANIFEST.txt.

| item | result | kind | corpus |
|---|---|---|---|
| D4 `hua check --strict` | FIXED: hua.sh and hua.ps1 accept `--strict` for `check` (any position before `--`); a printed warning makes it `FAIL: f.hua checked, with N warnings (--strict: warnings fail)`, exit 1 (in both usage lines). Other commands still answer `unknown flag` (exit 2). The compiler counts every warning, also past the 5-line cap, and writes the count to `<out.c>.warnings` when `HUA_WARN_COUNT=1` (set by the launchers for `check` only) | launcher + main | exit code unchanged for all 1,697 files (no file runs with `--strict`) |
| D4 wording | FIXED: plain `check` with warnings says `OK: f.hua checked, with N warnings` (`1 warning`), exit 0; "checked cleanly" only with none | launcher | 62 files change only that line (35 x 1 warning, 9 x 2, 6 x 3, 10 x 4, 2 x 5). Eight test scripts counted every line holding `warning`, so the new OK line broke them: `grep -c 'warning'` became `grep -c ': warning: '` in agent_cmds, hints11, lookup15, paramcopy15, silent14, silent22, silent23 (run.sh; silent22/23 run.ps1 too), and silent20 L2 now expects `--json` (not `--strict`) as the unknown flag |
| F11 text after a block header (`if`, `else if`, `else`, `while`, `each`, `rule`) | FIXED: "the `if` line ends after its condition; put `x` and the rest of the body on the next line" (an `end` there keeps its group 22 message) | error (D6) | 0 files newly rejected. One reject fixture (`miscompile-tests/same_line_if_end.hua`) now gets this error before its old one |
| F12 two statements on one line in a `when` arm (multi-line and one-line arms) | FIXED: "one statement per line; put `y` on a new line" (a one-line arm no longer adds "expected `=>`") | error (D6) | 0 files |
| F13 several fields, variants or constants on one line; text after a `data`/`choice` name; a variant's fields with no `)` | FIXED: "one field per line in `data P`", "one variant per line in `choice C`", "one constant per line", "the `data P` line ends after the name", "expected `)` to close the fields of variant `B`" | error (D6) | 0 files |
| F24 `V()` for a variant that holds values (`Bad() =>` for `Bad(why Text)`) | FIXED: "`Bad()` names none of the 1 value(s) of `Bad`; write `Bad` (no parentheses) to match it whatever it holds, or name its values: `Bad(_)`". `Bad =>`, `Bad(_)`, `Bad(why)` unchanged | error | 0 files |

Not changed: `hua fm --brief` (byte-identical). FM.md: the `hua check` line of the `commands` chunk names `--strict` and the new wording
(also shown by `hua help`). No item was skipped: every D6 count was 0, so all three are errors, not warnings.

## Group 25 (2026-12-19, built on HEAD f6992fe)

Corpus: every tracked `.hua` under compiler/src, compiler/tests (silent_probe_seeds and the uncommitted s18 included), examples, plugins and tools:
1,717 files, checked with the HEAD and the group 25 compiler and diffed (RAN). Tests: `compiler/tests/silent25/run.sh` (fails on HEAD, passes on
group 25, RAN) and `run.ps1` (UNTESTED-WIN); 11 fixtures appended to MANIFEST.txt. Probes RAN on the 18 seeds (fam2) and the 17 seeds (silent_probe.sh).

| item | result | kind | corpus / probe |
|---|---|---|---|
| F2 `//` after a value drops the rest of the line (`q = xs.len // k`, `p = "dir" // "/x"`) | FIXED as a warning: "`//` starts a comment here, so `k` is ignored; for integer division write `div`; for text join use `+`". Rule (lexer): the token before `//` ends a value on the same line (number, text, name, `)`, `]`, `}`, `true`/`false`/`Nothing`, or a `?` after a call) and the old number/one-word error did not fire, and the whole comment text reads as an expression: operands (names, numbers, texts, `a.b` members, calls `f(x)` and indexes `xs[i]` with no space before the bracket, `(..)` and `[..]` groups) joined by `+ - * / % < > <= >= == != div ..`. A sign glued between two letters (`read/write`, `left-to-right`), a number glued to a letter (`2x`), `:`, `=`, `?` after a bare word and two words in a row make it words. One bare word (also in parentheses) warns only when it is one lowercase letter, holds a `_`, or is a name the file's code uses | warning | 0 files change (no false alarm). The corpus has 18 trailing comments after code; none warns (2 are the old error fixtures). Stress test: of 5,154 whole-line comments read as if they were trailing, 8 read as code (`u + diaeresis + acute`, `String / Blob / ...`, `"more" / "got" / "err"`) and 36 are one word (they warn only if the word is a name of that file). fam2 seeds f2_op + f2_tail: B 228 -> 3 (211 silent + 17 caught only by an example, now 405 + 32 warned or rejected); the 3 left are `_ => continue // k` (nothing value-like before `//`). The Squire share of the 1,085 B rows was not rerun (UNVERIFIED) |
| f10_alias: `use json as zq` error had no file or line; a user-module alias gave "unknown name" at each use | FIXED: "f.hua: line 2: `use json as zq`: a standard module keeps its own name; write `use json`" (same text, now with file and line; a plugin file keeps the bare text). User module: "line 2: `use g25_helper as hp` names the module `hp`, so `g25_helper` is unknown in this file; write `hp.` where the code says `g25_helper.`, or remove ` as hp`" once, instead of one "unknown name" per use | error | 0 files change. fam2 f10_alias D 4 -> A 4 |
| Cascade of `unexpected top-level` after a damaged header (`rule Int) Int`, `rules f(..)`, `eac i ..`, `rule` alone) | FIXED (parser): an indented first token of a line at the top level, right after a step that added an error, is a body without its header: it is skipped to the next column-1 line (a column-1 `end` is taken too) and the error before it gets "(skipped N lines of the body, up to the `end` on line M)". Consecutive stray top-level lines fold into the first: "unexpected top-level `x` (and the next N lines, to line M)". A file with no error is never affected | parser | 7 files change, all intended (examples/language_test dungeon, inventory, missionboard x5: `record` blocks, e.g. 24 -> 11 errors); parse-error lists over the corpus lose only `unexpected top-level` lines (81 -> 16), no other error disappears, no exit code changes. silent_probe.sh on 17 seeds (4,248 mutants, 3,967 rejected): names the mutated line 89.6% -> 89.6%, extra errors per rejected mutant 0.46 -> 0.24 shown (0.52 -> 0.26 counted), rows with an `unexpected top-level` 1,182 -> 948, such messages shown 1,846 -> 955, rows with more than one error 1,027 -> 678; first diagnostic and class unchanged for every mutant (only the note is added) |

Messages of groups 22-24 are unchanged; the skip note is appended to the root error only when a body follows it (no group 22-24 fixture
changes). Not changed: `hua fm --brief` and FM.md (byte-identical). `LexResult` and `ProgramAst` gained `warnings` / `lex_warnings`.
Seen, not changed: `rule g(n Int Int` gives "expected `)` after parameters" and then "the `rule g` line ends after its header" on the next
(body) line, a misleading second message from group 24's header check.

## Group 26 (2026-12-19, built on the group 25 tree: HEAD f6992fe + 39c76a2 + uncommitted group 25)

Corpus: every `.hua` under compiler/src, compiler/tests, examples, plugins and tools in the scratch tree (1,732 files, silent26 left out),
checked with the group 25 and the group 26 compiler and diffed (RAN): no exit code changes, one output change (below). Tests:
`compiler/tests/silent26/run.sh` (every fix fixture fails on group 25, all pass on group 26, RAN) and `run.ps1` (UNTESTED-WIN, runs hua as
`cmd /c "hua.cmd ... 2>&1"`); 25 fixtures appended to MANIFEST.txt. New seed reproduces itself; `hua fm --brief` and FM.md byte-identical.

| item | result | kind | corpus |
|---|---|---|---|
| Stray `:` `then` `do` `{` `,` `=` `->` after a header, field, variant or constant line (and `|` / `;`, which the lexer drops) | FIXED (parser `_line_end`): one plain error and the rest of the line skipped (up to an `end` on it): "Hooah has no `:` here; remove it", "Hooah has no `do` here; remove it", "Hooah blocks have no `{`: remove `{` and `}` and close the block with `end`" (a `{ .. }` body's `}` then closes the block, so no second "expected `end`"), "Hooah has no `->`: write the return type right after the `)`", "one field per line in `data P`, with no commas; put `age` on the next line" (a trailing comma: "remove the `,`"), `choice C = A \| B`: "list the variants on the lines below, one per line, with no `=` or `\|`" (it replaces the lexer's "write `or`"), `A \| B`: "one variant per line in `choice C`, with no `\|`". Any other token after a header (a body statement) keeps its group 24 message and parsing. When the lexer already reported the line (`y = 1; z = 2`, `x = a \| b`, `# note`), the parser adds no echo ("one statement per line" is dropped). Lexer: `;` says "Hooah has no `;`: a statement ends at the end of its line; remove it" | error | 1 file changes: miscompile-tests/hint_hash_comment.hua loses its echo line (2 -> 1 errors, the `#` error stays) |
| A warning inside a multi-pattern `when` arm printed once per pattern | FIXED: `_all_warnings` returns `found.unique` (prints and counts once) | warning | 0 files |
| `when n 1 => "a"` on one line was accepted | FIXED: "the `when` line ends after the value it matches; put `1` and the arms on the next lines" | error | 0 files flagged |
| `total = 0 // reset`, `i = i + 1 // next` gave "this drops the number after it" | FIXED: one word after `//` that follows an operator is decided at the end of the file: still the old error when the word is a name the file's code uses (`return total // count`; kept because MANIFEST line `slash_slash_name.hua` is append-only and expects the error), else the group 25 one-word rule (warning for one lowercase letter or a word with `_`, else nothing) | error -> none/warning | 0 files |
| `hua check --strict` printed 5 warnings | FIXED: hua.sh and hua.ps1 set `HUA_WARN_ALL=1` for `check --strict`; the compiler then skips the cap. Plain `check` keeps 5 + `(+N more warnings)` | launcher + main | 0 files (no file runs with --strict) |
| Fixtures: unused `use .. as` alias, unused plugin `use` (plugin has `>>` examples), `Hold()`, `Pass()`, `mod.V()`, `V()` in a multi-pattern arm, `Good()` legal | ADDED (no change needed). `unused_uses`' `tests.len > 0` branch does not check `origin == ""`, but plugin modules are loaded with their tests removed, so a plugin `use` still warns (no false negative) | fixtures | - |
| `{-1: 1, -1: 2}` was accepted | FIXED: `_lit_key` reads `-<Int>` (and `-0` as `0`): "`-1` is in this map twice" | error | 0 files |
| `rule g(n Int Int` gave a second, misleading "the `rule g` line ends after its header" on the body line | FIXED: after "expected `)` after parameters" the rest of the header line is skipped and the header-end check is not run (the open `(` keeps the next lines in one lexer line) | parser | 0 files |

Seen, not changed: the manifest `probe` class ignores column 3 (both runners), so `probe compiler/tests/silent22/print_ok.hua checked cleanly`
asserts only exit 0 (the only one of 124 probe lines with a column 3). Proposed for Joseph: a probe's column 3 must appear in the `check`
output, as `pass` does.
