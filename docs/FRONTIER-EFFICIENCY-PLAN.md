# Hooah Frontier Efficiency & Architecture Plan

**Author:** Prepared for execution by Hydrogen  
**Date:** 2026-12-16  
**Scope:** Turn Hooah from parity/slight-tax against Python on frontier-model workflows into a measurable, undeniable advantage across **token/API cost**, **tool-call count**, **bug prevention**, and **dev-loop latency**—without breaking `.hua` text files, git review, self-hosting (`stage2 == stage3`), or the existing 1,384 fixtures (`compiler/tests/MANIFEST.txt`, commit `5db3838`). Runtime speed (`H3` typed codegen) is tracked separately in Section 5 so it is measured independently of LLM token costs.

---

## 1. Verified Baseline (Measured 2026-12-16)

| Dimension | Measured Current State | Source |
| :--- | :--- | :--- |
| **Frontier harness (10-change cron test)** | `~70k` fixed harness baseline; Python `~95k` total (`~25k` working); Hooah `~102k–118k` total (`~32k–48k` working); **`32–37` tool calls**; `~50%` `Pass(...)` hit rate; `~60%` of raw size overhead from inline `>>` tests/comments | Joseph's cron benchmark |
| **Manual / spec tax (`hua fm`)** | Full `docs/FM.md` = **41,816 chars (~10.5k tokens)**; `core` chunk alone = **6,533 chars (~1.65k tokens)**; slim `hua fm examples/reference/01-filetool/filetool.hua` = **20,683 chars (~5.2k tokens)** (3.1× larger than the file itself); requires an existing `.hua` file | Measured via `bin/hua.exe` |
| **Outline compression (`hua outline`)** | `filetool.hua` = **6,618 chars (219 lines)** → `hua outline` = **999 chars (17 lines)** (**6.6× / 85% smaller**), single-file only | Measured via `bin/hua.exe` |
| **Dev/test loop speed** | `hua` check+codegen = `7–26 ms`, but full `hua.cmd test` = **`~1.4s`** (runs `vswhere` + `vcvars64.bat` + `cl /O2` every call); parser is **`O(N²)`** (`12,000` stmts = `19s`) | `docs/BENCHMARK-LEDGER.md`, `hua.ps1`, `docs/CANT-DO.md` |
| **Runtime speed** | Boxed `HuaVal`: `w1_loops_math` `1.58×`, `w2_text` **`0.69×`**, `w3_files` `1.25×`, `w4_maps_lists` `1.36×` vs CPython (`20M` small calls = `5s`); CLI startup beats Python **`3.75×–5.67×`** on NES/SNES ROM converter | `docs/BENCHMARK-LEDGER.md`, `docs/CANT-DO.md`, ROM bench |

---

## 2. Hard Invariants (Do Not Violate)

1. **`.hua` files remain the single source of truth.** Do **not** replace `.hua` files with a database. All compiler APIs (`context`, `impact`, `outline`, `patch`) operate directly on normal `.hua` files so `git diff`, editors, human review, and all fixtures in `compiler/tests/MANIFEST.txt` (currently 1,384) stay intact.
2. **No silent semantic auto-repairs in the compiler.** Formatting (`hua fmt`) may rewrite whitespace, and errors should emit exact 1–2 line fix hints, but `hua check` must never silently guess imports, wrap options, or rewrite semantics (preserves `docs/HOOAH-PRINCIPLES.md` #1).
3. **Zero flag-day syntax breakage.** Any language ergonomics change in Track B must be backward-compatible with all 1,384 fixtures and the self-hosting compiler unless explicitly approved for a freeze.
4. **Repository done criteria (`AGENTS.md`):**
   - Every compiler/runtime change passes `stage2 == stage3` self-hosting fixpoint, every fixture in `compiler/tests/MANIFEST.txt` (currently 1,384; `tools/run_manifest.ps1` / `tools/run_manifest.sh`), app suites, `tools/fm_audit`, and ASan/LSan clean.
   - Every fix/feature adds a regression test listed in `compiler/tests/MANIFEST.txt`.
   - Set the pass bar **before** running each benchmark; record every result in `docs/BENCHMARK-LEDGER.md` with the compiler SHA-256 hash. Never touch sealed/held-out files.

---

## 3. Execution Plan

### Step 0 — Reuse Existing Benchmark Kit (Extend, Don't Rebuild)
**Why:** Prevents guessing which changes save 40% vs. 2%, and reconciles the gap between isolated single-shot kit tasks (where models often pass Try 1) and iterative multi-change sessions (like the 10-change cron run).

* **Reuse:** Do **not** build a second benchmark harness from scratch. Extend the existing benchmark kit with **3 real task classes** (disjoint from any training data):
  1. **Localized iterative maintenance (10 sequential edits):** Cron-style app evolution (1–3 rules touched per change) to capture context drift and multi-turn borrow rates.
  2. **Multi-file type refactor (3–5 files):** Add/rename a field on a `data` record or add a `choice` variant and update all callers/handlers.
  3. **Greenfield feature/module:** Build a new 150–250 line module with tests from a clean spec.
* **Metrics logged per run (to JSON + summary table for `docs/BENCHMARK-LEDGER.md`):**
  - Total input tokens (cached vs uncached), total output tokens, **working tokens** (above harness floor)
  - Tool-call count, wall-clock seconds, Try-1 compile rate, repair rounds, **categorized error log** (counts of every distinct compiler error hit on Try 1), and hidden-oracle defect rate
  - Keep **same-harness comparisons** (70k harness vs 70k harness) strictly separate from **`tools/hua_edit` runner comparisons** (narrow rule-scoped loop vs 70k harness).
* **Pass bar for Step 0:** Baseline runs cleanly in the existing kit on both Python and current Hooah, covering both single-shot and iterative multi-change tasks and outputting a ranked "Top 10 Frontier Compiler Errors" table.

---

### Track A — Compiler-as-API Engine (Zero Breaking Changes)

#### A1. Slim Frontier Core & Cold-Start Topic Lookup (`hua fm`)
* **Files:** `docs/FM.md`, `compiler/src/devtools.hua`, `compiler/src/main.hua`, `hua.ps1`, `hua.sh`, `tools/fm_audit`
* **Changes:**
  1. Split `docs/FM.md` core into:
     - `<!-- chunk: core_brief -->` (**target ≤ 2,200 chars / ~550 tokens**): exact grammar, types, `rule`/`data`/`choice`/`when`/`each`/`if` forms, capabilities, and only the ~8 high-frequency syntax traps. Move rare compiler footnotes (IEEE 53-bit exactness limits, fault codes `R813`, decimal tie-breaking prose, history notes) into `<!-- chunk: core_notes -->` (still emitted under `HUA_FM_FULL=1` / `all`, and still enforced by the compiler with clear errors).
  2. Add CLI flags to `hua fm`:
     - `hua fm --brief` — prints `core_brief` only (no file required).
     - `hua fm --topic <t1,t2,...>` (e.g. `hua fm --topic fs,json,http,flags`) — prints `core_brief` + only those requested stdlib/plugin chunks, solving cold-start file creation without needing an existing `.hua` file.
     - `hua fm <file> --brief` — prints `core_brief` + slim chunks detected in `<file>` (trimmed to signature tables + essential notes).
  3. Update `tools/fm_audit` so every chunk name and brief chunk stays verified in CI.
* **Pass bar:** `hua fm --brief` ≤ 2,200 chars; `hua fm examples/reference/01-filetool/filetool.hua --brief` ≤ 6,000 chars (**≥ 70% reduction** from 20,683 chars); `tools/fm_audit` passes.

#### A2. Project Outline & Cross-Module Impact (`hua outline`, `hua impact`)
* **Files:** `compiler/src/devtools.hua`, `compiler/src/ast.hua`, `compiler/src/main.hua`, `hua.ps1`, `hua.sh`
* **Changes:**
  1. `hua outline <entry.hua> [--project] [--with-tests]`:
     - Default omits `>>` examples (keeps `use`, `data`, `choice`, `const`, `rule` signatures, one-line purpose comments, and line spans) so agents don't pay the ~60% test/comment read tax when navigating callers.
     - `--project` walks the loaded `ModuleBundle` (excluding shipped plugins unless `--include-plugins`) and prints a compact, compiler-verified outline of every module in one call.
  2. `hua impact <entry.hua> <symbol>`:
     - Uses the checked `ModuleBundle` AST to list every definition and every reference site (module, rule name, signature, line number) of a `rule`, `data` type, `choice` variant, or `const`.
     - Eliminates multi-turn `grep` + full-file reads during refactors.
* **Pass bar:** `hua outline --project` compresses multi-file reference apps by **≥ 5×** vs. raw `.hua` chars; `hua impact` finds 100% of cross-module call/type sites in one command (tested with multi-file fixtures).

#### A3. One-Shot Rule Context (`hua context`)
* **Files:** `compiler/src/ast.hua` (add `end_line Int` to `RuleDecl`, `DataDecl`, `ChoiceDecl`), `compiler/src/parser.hua`, `compiler/src/devtools.hua`, `compiler/src/main.hua`, `hua.ps1`, `hua.sh`
* **Changes:**
  1. Record exact `end_line` (and span of attached preceding doc comment + `>>` tests) for every top-level `rule`, `data`, and `choice` during parsing.
  2. Implement `hua context <file.hua> <rule_name>` (and `--type <DataOrChoice>`):
     - Outputs **in a single compact response (target 1.5–3.0 KB)**:
       1. Target rule's exact source (purpose comment + `>>` tests + rule body) with line range.
       2. Definitions of all `data`/`choice`/`const` types referenced in the rule's signature or body.
       3. Direct **callee** signatures + one-line purpose comments (no bodies, no callee `>>` tests).
       4. Direct **caller** signatures (so the model knows its contract/blast radius without reading caller bodies).
       5. Slim FM snippets **only** for stdlib/plugin/language features actually used in that slice (omitting `core_brief` if `--no-core` is passed by a runner that caches `core_brief` in the system prompt).
* **Pass bar:** Typical rule context on `examples/reference/` is **≤ 3,000 chars** (excluding cached core); collapses `grep` + `read_file` + `hua outline` + `hua fm` (4–6 calls) into **1 call**.

#### A4. Atomic Rule-Level Patching + Inline Error Snippets (`hua patch`)
* **Files:** `compiler/src/devtools.hua`, `compiler/src/checker.hua`, `compiler/src/parser.hua`, `compiler/src/main.hua`, `hua.ps1`, `hua.sh`
* **Changes:**
  1. **Inline 2-line syntax hints inside compiler errors:** Map the top error classes in `parser.hua` and `checker.hua` (e.g., `Pass`/`Fail` mismatch, `?` on `Option` vs `Result`, `each`/`for`, `div`/`//`, missing `end`, side-effect expression ordering, unknown method/property parens) to a compact 1–2 line valid Hooah example appended directly to the diagnostic—so the model never needs a follow-up `hua fm` tool call.
  2. Implement `hua patch <file.hua> <rule_name> (--stdin | --body-file <path>) [--add] [--no-test]`:
     - Locates `<rule_name>` (plus its attached purpose comment and `>>` examples) by AST span—no fragile line-number or whitespace matching. (`--add` appends a new rule cleanly.)
     - Applies replacement **in memory / temp copy**, runs `hua fmt` normalization on the patched rule, runs full parse + type/capability/fails check across the module bundle, and runs **affected `>>` tests** (target rule + direct callers' `>>` tests, unless `--no-test`).
     - **If green:** atomically writes the formatted `.hua` file and returns a 3-line summary (`OK`, tests passed, updated line range).
     - **If red:** leaves the original `.hua` file **untouched** and returns all parse/check/test errors with offending source line + inline 2-line valid-syntax hint in one response.
* **Pass bar:** `edit_file` + `hua check` + `hua test` + `hua fm` (4 calls) collapses into **1 call**; failed patches never corrupt disk state; verified with regression tests in `compiler/tests/MANIFEST.txt`.

#### A5. Fast Dev/Patch Turnaround & `O(N²)` Parser Fix
* **Files:** `hua.ps1`, `hua.sh`, `compiler/src/parser.hua`, `compiler/src/codegen.hua`
* **Changes:**
  1. **Fix `hua.ps1` Windows test-loop latency:**
     - Currently every `hua.cmd test` runs `vswhere` + `vcvars64.bat` (~600–900 ms) + `cl /O2` even though `hua_rt.obj` is already cached!
     - Check if `cl.exe` is already in `PATH` (`$env:VSCMD_VER`) before calling `vcvars64.bat`; prefer bundled `zig cc -O0` (or `cl /Od`) for `hua test` and `hua patch` (keeping `/O2` / `-O2` for `hua build`), caching separate `build\rt\<key>-dev` and `build\rt\<key>-rel` runtime objects.
  2. **Fix `O(N²)` parser list copying (`docs/CANT-DO.md`):**
     - Audit `parser.hua` state passing where `p.prog.exprs.add(...)` / `stmts.add(...)` triggers copy-on-write copies because `ProgramAst` is shared across `Parser` wrappers (`rc > 1`). Ensure single ownership / in-place last-use move so parse time scales linearly `O(N)`.
* **Pass bar:** `hua.cmd test` / `hua patch` turnaround drops from `~1.4s` → **`≤ 0.4s`** warm on Windows; 12,000-statement parse drops from **`19s` → `< 1.0s`**; `stage2 == stage3` holds.

#### A6. 4-Tool MCP Server + Rule-Scoped Edit & Outline-First Runner
* **Files:** `tools/hua_mcp/` (tiny MCP server, Python or Hooah), `tools/hua_edit/` (standalone rule-scoped runner), `docs/AGENT-WORKFLOW.md`
* **Changes:**
  1. **Tiny 4-tool MCP server:** Exposes `hua_outline`, `hua_context`, `hua_impact`, and `hua_patch` directly as native tools (plus a 10-line `AGENTS.md` instruction) so standard frontier harnesses (Claude Code, Codex, Cursor, Antigravity) automatically use the compiler API instead of `grep`/`read_file`/`edit_file`.
  2. **Standalone rule-scoped runner (`tools/hua_edit`):**
     - **Edit mode:** Takes a task + target rule(s) → calls `hua context` → sends **1 narrow prompt** (cached `core_brief` + rule slice, ~2–3k tokens, **no 70k file-browsing harness**) → calls `hua patch` (max 1–2 repair turns if red).
     - **Outline-first greenfield mode:** For new modules, generates and type-checks *only* `data`/`choice` + `rule` labels + `>>` tests first (`ETodo` / `todo` bodies), verifies the outline compiles cleanly, then fills each rule body via `hua patch` (sequentially or in parallel).
* **Pass bar (measured on Step 0 Frontier Bench):**
  - Inside 70k harness (MCP): **≥ 35% fewer working tokens** and **≥ 40% fewer tool calls** vs. baseline Hooah; beats Python on working tokens across multi-file tasks.
  - Rule-scoped runner (`tools/hua_edit`): **3×–5× fewer total tokens** (`~18k–32k` vs Python's `~95k`) and **≥ 4× faster wall-clock** on the 10-change localized benchmark.

---

### Track B — Data-Driven Language Ergonomics (Zero Fixture Breakage)

#### B1. Frontier Borrow-Rate Triage
* Read the Step 0 "Top 10 Frontier Compiler Errors" log (plus any real app logs like the ROM converter / Hooah Joe sweep).
* **Rule:** Only touch syntax if an error class accounts for **≥ 10% of Turn-1 frontier failures** *and* fixing it doesn't compromise safety or ambiguity.

#### B2. Backward-Compatible Bare Happy-Path Returns in `fails E`
* **Files:** `compiler/src/checker.hua`, `compiler/src/codegen.hua`, `docs/FM.md`
* **Changes:**
  - In a rule declared `rule f(...) T fails E`, allow returning a bare expression of type `T` (both final expression and `return expr`) as implicit `Pass(expr)`, while **keeping `Pass(expr)` valid** so zero existing fixtures, plugins, or compiler files break.
  - `Fail(e)` remains explicit.
  - If `expr` already has type `T fails E` (e.g., forwarding `other_fallible()`), forward it unchanged; reject any ambiguous mismatch cleanly.
* **Pass bar:** 0 of 1,384 existing fixtures broken; `Pass(...)` Turn-1 retry rate drops from **~50% → < 5%** on Step 0 iterative bench; new positive & negative tests added to `compiler/tests/MANIFEST.txt`.

#### B3. Top 2–3 Measured Frontier Traps Only (Strictly Gated by B1)
* Evaluate only the candidates confirmed by B1's error counts (do **not** add unmeasured features):
  1. **Sequential loop-variable reuse:** Allow two non-nested `each i from ...` loops in the same rule without a shadowing error (since the first loop's `i` is already out of scope).
  2. **Compile-time non-capturing inline lambdas:** Allow `xs.map(|x| x * 2)` / `.keep(|x| x > 0)` / `.any(...)` / `.all(...)` / `.sorted(|x| x.size)` strictly when the body captures **no outer locals or capabilities**, desugared in the parser/checker into a private file-local rule (`_lam_N`). Zero closures, zero runtime changes, preserves 100% of Hooah's capability safety.
  3. **Measured stdlib gaps:** Add only the small primitives models repeatedly hand-wrote in Step 0 (e.g., Euclidean `mod` helper or collection helpers missing from `FM.md`).
* **Pass bar:** Each accepted item must cut Step 0 Try-1 errors or output tokens measurably, pass `stage2 == stage3`, and add tests to `compiler/tests/MANIFEST.txt`.

---

### Track C — Undeniable 2026 Safety Advantage (Zero Extra LLM Tokens)

#### C1. Automatic Signature-Driven Boundary Fuzzing (`hua test --fuzz` & `hua patch`)
* **Files:** `compiler/src/codegen.hua`, `compiler/src/main.hua`, `compiler/src/checker.hua`
* **Why Hooah wins uniquely:** Because pure rules take no capability parameters, running them on synthetic boundary inputs is **100% side-effect-free** (cannot touch disk, network, env, or globals).
* **Changes:**
  - For every pure rule (no capability param) touched by `hua patch` or selected by `hua test --fuzz`:
    - Auto-generate a small deterministic harness of boundary values derived directly from parameter types:
      - `Int`: `0, 1, -1, 2, -2, 1000000, 9223372036854775807, -9223372036854775807`
      - `Float`: `0.0, -0.0, 1.0, -1.0, 0.5, 1000000000.0`
      - `Text`: `"", " ", "a", "é", "a/b", "0", "-1"`
      - `Bool`: `true, false`
      - `[T]`: `[], [b0], [b0, b1]`
      - `T?`: `Absent, Hold(b0)`
      - `Bytes`: `Bytes(""), Bytes([0, 255])`
      - `data`/`choice`: Cartesian sample (capped at e.g. 64 cases per rule + 50 ms budget so it stays instant)
    - Verify the rule **never hits an unhandled runtime fault** (`R802` div-by-zero, `R803` out-of-range slice/index, etc.); returning `Fail(...)` or `Absent` cleanly is valid!
    - Report the exact minimal failing input directly inside `hua patch`'s failure output.
* **Pass bar:** Catches seeded division-by-zero / empty-list-index / empty-text-slice bugs automatically at **0 extra LLM tokens** in `< 100 ms` per patched rule.

---

## 4. Recommended Execution Order & Go/No-Go Gates (Agent Efficiency)

| Stage | Deliverables | Hard Gate Before Moving On |
| :--- | :--- | :--- |
| **0** | Extend existing benchmark kit with iterative cron + multi-file refactor + greenfield tasks | Reproducible token, tool-call, retry, and error-rank baseline logged (same-harness and runner metrics kept separate) |
| **1** | **A1** (slim FM + `--topic`) + **A2** (`outline --project`, `impact`) + **A5** (fast dev loop + `O(N²)` parser fix) | `hua fm --brief` ≤ 2.2 KB; `hua.cmd test` ≤ 0.4s; `stage2 == stage3`; all 1,384 fixtures green |
| **2** | **A3** (`hua context`) + **A4** (`hua patch` + inline error hints) + **A6** (4-tool MCP + `tools/hua_edit`) | Step 0 bench shows **≥ 35% working-token drop** inside the same 70k harness and **≥ 3× total-token win** vs Python when using `tools/hua_edit` |
| **3** | **B1–B3** (bare happy-path `fails E` + top 2–3 measured traps) + **C1** (signature boundary fuzzing) | 0 broken fixtures; Try-1 compile rate ≥ 90% on iterative Step 0 bench; fuzzer catches seeded edge faults at 0 LLM tokens |

---

## 5. Separate Track — Runtime Speed (`H3` Typed Code Generation)

*Tracked and weighed independently of agent token efficiency (zero effect on LLM tokens; targets CPU/RAM execution speed only).*

* **Files:** Per existing `H3-DESIGN.md` (`HUA_TYPED`, Steps S1–S12), `compiler/src/codegen.hua`, `compiler/runtime/hua_rt.h`, `compiler/runtime/hua_rt.c`, `tools/bench_typed.sh`
* **Focus:**
  - Unbox `Int` (`int64_t`), `Float` (`double`), `Bool` (`bool`) locals, loop counters, arithmetic, and pure typed rule calls (eliminating 24-byte `HuaVal` boxing & tag/RC overhead in hot loops).
  - Unbox flat `data` records where possible and add fast ASCII/buffer paths for hot `Text` operations so `w2_text` stops allocating per-step boxed values.
  - Keep strict behavioral identity with boxed mode (exact overflow/fault/FP-contract semantics, verified across all 1,384 fixtures with `HUA_TYPED=1` + ASan/LSan + `stage2 == stage3`).
* **Pass bar (logged in `docs/BENCHMARK-LEDGER.md` with compiler SHA-256):**
  - `w1_loops_math`: **`≥ 10×`** faster than CPython (up from `1.58×`)
  - `w2_text`: **`≥ 2.5×`** faster than CPython (flipped from `0.69×`)
  - `w3_files` & `w4_maps_lists`: **`≥ 3×–5×`** faster than CPython, peak RAM ≤ CPython on all 4 workloads
  - Multi-MB ROM / binary throughput benchmark: **`≥ 20×`** faster than CPython
