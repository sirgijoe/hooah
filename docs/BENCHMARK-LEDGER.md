# Hooah vs CPython Results Ledger

Benchmarks compare plain **CPython 3.13.18** against compiled **Hooah** (`cl /nologo /W3 /O2 /std:c11`) on the same Windows x86_64 machine and identical inputs (`run_speed_bench.py`, not included in this tree). Each workload runs 1 warmup followed by **5 timed runs**, verifying identical stdout and measuring wall time (`time.perf_counter`) and kernel peak working set (`GetProcessMemoryInfo` `PeakWorkingSetSize`). Compile time (`hua.exe` check+codegen and full `hua + cl /O2` link) is reported separately from execution time.

> **Publication status:** **PUBLISHABLE ("After-Fix" Final)** — Change (a) refcounting/drops, Change (b) ordered `HuaMap` hash index, `[T].remove_at(i)`, and 1:1 Unicode UTF-8 `.lower`/`.upper` casing are all built with `/O2`, self-hosting fixpoint verified (generated C, first and second pass identical), DevBench2 `80/80` compiled & passing, `40/40` MSVC ASan + `-DHUA_LEAK_CHECK`, and Linux `gcc -fsanitize=address,leak` verified (`0` leaks).

---

## Model scores: Val-104 on the current compiler (2026-12-06)

- **Setup:** `score_models.ps1`, one try plus one repair round, temperature 0.6, 104 tasks (100 with an oracle). Task file `training/data/hooah_val_2.jsonl` SHA-256 `ad4ef535027f11aac299b015b57c3062acacb6b45dc97c0648b7591d0dc2f114`; `bin/hua.exe` SHA-256 `a1959cf9ed3848dfb0acd2e2c9ca74c6d5ca116ea7a3cdbb2265fd4d86eba6b7`.
- **Scale:** at 100 tasks a score is accurate to about plus or minus 10 points, so gaps under about 8 points are noise.

| Model | Final oracle passes (of 100) | First try | Compiles (of 104) |
| :--- | :---: | :---: | :---: |
| `hooah-qwen3.5:4b-1` | **40** | 38 | 90 |
| `hooah-qwen3.5:4b-2` | 34 | 32 | 91 |
| `hooah-qwen3.5:9b-1` | **44** | 43 | 87 |
| `hooah-qwen3.5:9b-2` | 44 | 41 | 88 |
| `hooah-gemma4-12b-1` (H100 bf16 run `v31-gemma4-12b-it-bf16`, served as Q4_K_M) | 39 | 29 | 80 |

- **Chosen for publishing:** `4b-1` and `9b-1`. `4b-1` leads `4b-2` on both measures; the two 9B models tie after repair, and `9b-1` is better on the first try.

---

## Run 4 — Final After-Fix (Publishable Baseline: RC + Drops + Hash Map + `remove_at` + 1:1 UTF-8 Casing, 2026-12-06)

- **Scope of change:** Full Change (a) + Change (b) + `[T].remove_at(idx)` (`hua_list_remove_at`) + simple 1-to-1 locale-independent Unicode UTF-8 casing (`.lower`/`.upper` for Latin, Greek, and Cyrillic with fast ASCII path).
- **Compiler hashes (SHA-256):**
  - generated C, first and second pass identical: `dd4ae0e947bec7a0ec3a0bb270e117927c034019467d8dc209e494320a5a96e7`
  - `bin/hua.exe`: `a1959cf9ed3848dfb0acd2e2c9ca74c6d5ca116ea7a3cdbb2265fd4d86eba6b7`
  - `compiler/runtime/hua_rt.c`: `e5568960af51711e1bcb388ed24be02ab48d76ee347923838169ba637727e895`
- **Verification:** `40/40` targets passed MSVC `/O2 /fsanitize=address` + `-DHUA_LEAK_CHECK`; Linux Ubuntu `gcc -O2 -fsanitize=address,leak` passed with `0` leaks (including `list_remove_at_and_case`, `map_hash_order`, `w4_maps_lists`, and the self-hosting compiler); **`80/80` DevBench2 tasks** compiled and passed (`0` failures).
- **Python:** CPython `3.13.18`, `5` measured runs per workload after `1` warmup (`/O2` builds via `hua.cmd build`).

| Workload | `hua` C11 Gen (ms) | Full Build `hua+cl` (ms) | CPython Mean (ms) | Hooah Mean (ms) | Speedup (`py/hua`) | CPython Peak (MiB) | Hooah Peak (MiB) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Loops & math** (`w1_loops_math`) | `26.5` | `1503.5` | `62.37` | **`39.51`** | **`1.58x`** | `10.93` | `16.94` |
| **Text processing** (`w2_text`) | `6.8` | `1363.9` | **`32.43`** | `47.23` | `0.69x` | `10.90` | **`4.81`** |
| **File reading (40k lines)** (`w3_files`) | `7.5` | `1375.8` | `30.08` | **`24.11`** | **`1.25x`** | `14.65` | **`8.39`** |
| **Maps & lists** (`w4_maps_lists`) | `7.7` | `1363.2` | `25.75` | **`18.86`** | **`1.36x`** | `12.30` | **`7.31`** |

### Summary Comparison: Before-Fix Baseline (Run 1) → Final Publishable After-Fix (Run 4)
- **Loops & math (`w1_loops_math`):** `32.54 ms / 20.91 MiB` → `39.51 ms / 16.94 MiB` (`1.58x` faster than CPython)
- **Text processing (`w2_text`):** `46.61 ms / 32.83 MiB` → `47.23 ms / 4.81 MiB` (**`6.83×` less RAM** than before-fix; `56%` less RAM than CPython)
- **File reading (`w3_files`):** `24.55 ms / 24.45 MiB` → **`24.11 ms / 8.39 MiB`** (`1.25x` faster than CPython; **`2.91×` less RAM** than before-fix)
- **Maps & lists (`w4_maps_lists`):** `167.37 ms / 369.44 MiB` → **`18.86 ms / 7.31 MiB`** (**`8.87×` faster** and **`50.5×` less RAM** than before-fix; **`1.36×` faster** and `41%` less RAM than CPython)

---

## Run 3 — Change (b): + Ordered `HuaMap` Hash Index (2026-12-06)

- **Scope of change:** Added parallel open-addressing hash index (`buckets[]`, `bucket_cap`, `used_slots`) alongside insertion-ordered `entries[]` in `HuaMap` (`hua_rt.h` + `hua_rt.c`), preserving `m.keys`, `m.values`, and `each k from m` insertion order while accelerating lookup/insert/contains/field-access to `O(1)`.
- **Compiler hashes (SHA-256):**
  - generated C, first and second pass identical: `3ad2dcb26f670f05189c367e904e02e0769d33581ff4da96ab4060ca73c9f52b`
  - `bin/hua.exe`: `9a8c1282d0578049ed0dbd0c30ef8bf45a661adf78cac7fa2bda0041e8785c53`
  - `compiler/runtime/hua_rt.c`: `2cff508aecbf6611bd8ba934f775b93a0ccd6c856d8c128251c643336da62d70`
- **Sanitizers:** `39/39` targets (including `map_hash_order.hua` + the self-hosting compiler) passed MSVC `/O2 /fsanitize=address` + `-DHUA_LEAK_CHECK` (`g_live_allocs - g_immortal_allocs == 0`). Change (a) and Change (b) also verified on Linux Ubuntu (`gcc -O2 -fsanitize=address,leak`) with `0` leaks.
- **Python:** CPython `3.13.18`, `5` measured runs per workload after `1` warmup (`/O2` builds via `hua.cmd build`).

| Workload | `hua` C11 Gen (ms) | Full Build `hua+cl` (ms) | CPython Mean (ms) | Hooah Mean (ms) | Speedup (`py/hua`) | CPython Peak (MiB) | Hooah Peak (MiB) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Loops & math** (`w1_loops_math`) | `26.9` | `1497.8` | `61.35` | **`38.72`** | **`1.58x`** | `10.92` | `16.95` |
| **Text processing** (`w2_text`) | `7.4` | `1345.6` | **`32.83`** | `47.95` | `0.68x` | `10.90` | **`4.80`** |
| **File reading (40k lines)** (`w3_files`) | `7.9` | `1362.8` | `30.45` | **`24.46`** | **`1.24x`** | `14.61` | **`8.39`** |
| **Maps & lists** (`w4_maps_lists`) | `7.7` | `1340.4` | `26.03` | **`18.17`** | **`1.43x`** | `12.31` | **`7.45`** |

### Key Takeaways (Change b vs Before-Fix Baseline)
- **Overall `w4_maps_lists` improvement:** Execution time dropped **`167.37 ms` → `18.17 ms` (`9.21×` faster)**, moving from `0.16×` CPython to **`1.43×` faster than CPython**, while peak memory dropped **`369.44 MiB` → `7.45 MiB` (`49.6×` less RAM**, `39%` lower than CPython's `12.31 MiB`).
- **Map insertion order preserved:** `m.keys`, `m.values`, and `each k from m` read directly from contiguous `entries[]`; hash buckets hold indices beside `entries[]`.
- **Peak memory across all heap workloads beats CPython:** `w2_text` (`4.80 MiB` vs `10.90 MiB`), `w3_files` (`8.39 MiB` vs `14.61 MiB`), `w4_maps_lists` (`7.45 MiB` vs `12.31 MiB`).

---

## Run 2 — Change (a): Refcounting + Drops (2026-12-06)

- **Scope of change:** Added `hua_own`/`hua_drop`/`hua_set`/`hua_immortal` refcounting, `hua_text_lit` immortal literals, `HuaStr`/`HuaBox`/`HuaCap` cleanup, `hua_temp_mark`/`hua_temp_sweep` per-statement & per-loop pools, and scope/exit-path (`}`/`return`/`break`/`continue`/`?`) drops in `codegen.hua`. `HuaMap` still uses linear scan (`entries[]`); hash index deferred to Change (b).
- **Compiler hashes (SHA-256):**
  - generated C, first and second pass identical: `3ad2dcb26f670f05189c367e904e02e0769d33581ff4da96ab4060ca73c9f52b`
  - `bin/hua.exe`: `d0b5beaa0926a1a73817f5b25a417c945d0215da41ebde85453044a5ebbadf03`
  - `compiler/runtime/hua_rt.c`: `6acafee666a87ca18904f1f93e715f5273133568d72be3db9e0cb639868f59fb`
- **Sanitizers:** `38/38` targets (`compiler\tests`, `miscompile-tests`, apps, benchmarks, ported modules, `w1–w4`, compiler modules, and the self-hosting compiler) passed MSVC `/O2 /fsanitize=address` + `-DHUA_LEAK_CHECK` (`g_live_allocs - g_immortal_allocs == 0`), plus Linux Ubuntu `gcc -O2 -fsanitize=address,leak` verified `0` leaks on `10` uploaded C targets (`map_get_opt`, `optional_methods`, `capabilities`, `bench_app`, `log_ledger`, `report`, `w2_text`, `w4_maps_lists`, `stage2.c`).
- **Python:** CPython `3.13.18`, `5` measured runs per workload after `1` warmup (`/O2` builds via `hua.cmd build`).

| Workload | `hua` C11 Gen (ms) | Full Build `hua+cl` (ms) | CPython Mean (ms) | Hooah Mean (ms) | Speedup (`py/hua`) | CPython Peak (MiB) | Hooah Peak (MiB) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Loops & math** (`w1_loops_math`) | `6.7` | `1545.5` | `64.36` | **`39.40`** | **`1.63x`** | `10.93` | `16.96` |
| **Text processing** (`w2_text`) | `7.5` | `1391.1` | **`33.76`** | `48.01` | `0.70x` | `10.90` | **`4.80`** |
| **File reading (40k lines)** (`w3_files`) | `7.6` | `1421.9` | `32.02` | **`25.06`** | **`1.28x`** | `14.63` | **`8.38`** |
| **Maps & lists** (`w4_maps_lists`) | `7.6` | `1414.7` | **`27.17`** | `42.27` | `0.64x` | `12.28` | **`7.17`** |

### Key Takeaways (Change a vs Before-Fix)
- **Peak memory collapsed below CPython on all heap-intensive workloads:** `w4_maps_lists` dropped from **`369.44 MiB` → `7.17 MiB`** (`51.5×` lower RAM, `42%` under CPython's `12.28 MiB`), `w2_text` from `32.83 MiB` → **`4.80 MiB`**, and `w3_files` from `24.45 MiB` → **`8.38 MiB`**.
- **Runtime speed on `w4_maps_lists` improved `3.96×`** (`167.37 ms` → `42.27 ms`) merely from eliminating `30,000` unnecessary `cow_map` clones (`EIdent` no longer forces `rc == 2`), even while map lookups are still linear (`O(n)`).

---

## Run 1 — Before-Fix Baseline (2026-12-06)

- **Compiler hashes (SHA-256):**
  - generated C, first and second pass identical: `915dee7b4efd6e6d5ea357f3afab4de49e5c3642e8991ef9aeb1f8fb610a296d`
  - `bin/hua.exe`: `4db509c583f5f768b1b4b47486356f6615a18876750b46b9443cb4fd1420a501`
  - `compiler/runtime/hua_rt.c`: `483b5cc58b58eab7e90870f5cdd9a8b9227606f461306395cce9a84a5b0e6d1d`
- **Python:** CPython `3.13.18`, `5` measured runs per workload after `1` warmup.

| Workload | `hua` C11 Gen (ms) | Full Build `hua+cl` (ms) | CPython Mean (ms) | Hooah Mean (ms) | Speedup (`py/hua`) | CPython Peak (MiB) | Hooah Peak (MiB) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Loops & math** (`w1_loops_math`) | `8.6` | `1517.3` | `61.98` | **`32.54`** | **`1.90x`** | `10.93` | `20.91` |
| **Text processing** (`w2_text`) | `8.5` | `1368.0` | **`33.02`** | `46.61` | `0.71x` | `10.89` | `32.83` |
| **File reading (40k lines)** (`w3_files`) | `7.3` | `1360.3` | `30.61` | **`24.55`** | **`1.25x`** | `14.61` | `24.45` |
| **Maps & lists** (`w4_maps_lists`) | `8.2` | `1371.0` | **`27.09`** | `167.37` | `0.16x` | `12.32` | **`369.44`** |

### Key Takeaways (Before-Fix)
- Pure compute & file scanning already beat CPython (`1.90x` on `w1_loops_math`, `1.25x` on `w3_files`), and `hua.exe` itself checks and emits C11 in **`7.3–8.6 ms`** (almost all build latency is `vcvars64.bat` + MSVC `cl /O2`).
- Heap-allocating loops (`w2_text` at `32.83 MiB` and especially `w4_maps_lists` at **`369.44 MiB`** vs Python's `12.32 MiB`) clearly expose the missing `hua_rt.c` temporary/refcount cleanup (`cow_list`/`cow_map`/cloned strings & `Hold` options allocated with `xmalloc` and never freed).

## FM change — Syntax Traps (2026-12-07)
- Added a three-line "Syntax Traps" block to FM Core (comments are `//` only; `if` is statement-only; no quotes inside f-string `{}`). Approved by Joseph.
- **FM SHA-256:** before `871d3afd91cede705650e03945beaaa6d7c5807eabe4f8fb49428d956f8b6808` (6323 bytes), after `62822338396eb3d28608510e9253967657706d92c996c51d4a5c87c75d8b2d9b` (6631 bytes).
- Models (4B, 9B) were trained and scored on the old FM. Scores recorded under the old hash are not directly comparable with runs that use the new one; re-score on Val-104 with the new FM before comparing.
- Compiler in this period: hints for the three syntax mistakes, `fails`-rule bare-value check, `when` binding types. None changed any of the 2,203 training/validation programs' build status; one generated-C difference (`sft_02089`, same result).


## Frontier Efficiency Stages 1–3 (2026-12-16)

- **Compiler generated-C SHA-256 (stage2 == stage3):** `D4F970DC1CE2514F1D9EAA1A493F83E391E1D9F02F020746635EAF6F4DBCE338`
- **Manifest:** `1,385` fixtures, `0` failed (`stage3_fuzz_pass.hua` added).
- **Measured CLI & Dev-Loop Metrics (Windows, MSVC):**
  - `hua fm --brief`: **2,024 chars** (gate `<= 2,200`)
  - `hua fm examples/reference/01-filetool/filetool.hua --brief`: **5,224 chars** (75.0% reduction from 20,909 chars; gate `<= 6,000`)
  - `hua fm --topic fs,json`: **5,335 chars**
  - `hua outline compiler/src/main.hua --project`: **32,445 chars** vs 651,034 raw chars (**20.07×** compression; gate `>= 5×`)
  - `hua context examples/reference/01-filetool/filetool.hua walk --no-core`: **2,165 chars** (gate `<= 3,000`)
  - `hua.cmd test examples/reference/01-filetool/filetool.hua` warm latency: **1,552 ms** (down from **2,337 ms** baseline via cached MSVC env + `/Od`)
  - 12,000-statement `.hua` file: `hua.exe outline` **325.7 ms**, `hua.exe test` (parse+check+codegen) **668.6 ms** (`< 1.0s`)
  - `hua test --fuzz` / `hua patch`: deterministic boundary fuzzing (`Int`, `Float`, `Text`, `Bool`, `Bytes`, `[T]`, `T?`, `data`, `choice`; capped at 64 cases/rule) catches seeded `R802` / `R803` faults at 0 LLM tokens.

## Section 5 — Text Fast Paths (`hua_rt.c`, 2026-12-16)

- **Compiler generated-C SHA-256 (stage2 == stage3):** `E02B35E8BB096B1CD3E0B0748855C66CBFF2340414BFBBBBCB836DA4B696740B`
- **Change:** Single-pass exact-size allocation in `hua_text_replace` and `hua_list_join` (when all items are `HUA_TEXT`), plus `strchr` single-byte separator fast path in `hua_text_split`.
- **`w2_text.hua` (Windows MSVC `/O2`, best of 5 runs):** `80.8 ms` → **`42.1 ms`** (**1.92× faster**).

## Pre-Freeze Candidate & Local Token A/B (2026-12-16)

- **Local Ollama Token A/B (`tools/bench_tokens/bench_ab.py --no-think`, recorded on commit `3ab4164`, seed SHA-256 `8237920BD4CB1FC79FEE84AAD7F7814551D3CE95592B24220FE622D40D5C8918`):**
  - *Baseline note:* `large_file_edit` compares Hooah's rule-context slicer against a full-file-read Python baseline (not an equal-slicer `py_edit` arm); multi-arm `py` / `py_edit` / `hooah` head-to-head runs separately.
  - **Run A (`qwen4:35b-a3b-q4_K_M`, untrained, Python vs Hooah):**
    - `small_edit`: Python PASS (2 tries, `625` tok, `24.4s`) vs Hooah PASS (1 try, `1,045` tok, `5.4s`).
    - `large_file_edit`: Python PASS (1 try, `11,193` tok, `13.6s`) vs Hooah PASS (1 try, `1,278` tok, `5.7s`).
    - `refactor_batch`: Python PASS (1 try, `646` tok, `5.2s`) vs Hooah PASS (1 try, `1,457` tok, `7.2s`; down from 2 tries / `3,884` tok / `17.4s` before `context --project` + plain-text `===` batch).
    - **3-task total:** Python 3/3 (4 tries, `12,464` tok, `43.2s`) vs Hooah **3/3 first-try (`3,780` tok, `18.3s`)**.
  - **Run B (stock `qwen3.5:9b` Python vs `hooah-qwen3.5:9b-2` Hooah):**
    - `small_edit`: Python PASS (2 tries, `598` tok, `9.1s`) vs Hooah PASS (1 try, `1,062` tok, `7.3s`).
    - `large_file_edit`: Python FAIL (3 tries, `49,152` tok, `222.9s`) vs Hooah PASS (2 tries, `2,756` tok, `10.5s`).
    - `refactor_batch`: Python PASS (1 try, `668` tok, `8.2s`) vs Hooah FAIL (3 tries, `5,094` tok, `25.0s` — exposed trailing `===` header bug fixed in `83664cd`).
- **Pre-freeze cuts C2 & C3 (on top of `83664cd`, compiler unchanged):**
  - **Compiler generated-C SHA-256 (`stage2 == stage3 == compiler/bootstrap/hua.c`):** `1B21D44F31BA13E036049443D7666935EB85182CBC158157EE668FF383D4273A`
  - **C2:** Deleted untracked stale binaries `bin/hua.before-fix.exe`, `bin/hua.before-order.exe`, `bin/hua_audit.exe` after verifying zero git references.
  - **C3:** Fixed variant clash in `examples/apps/workspace_audit/model.hua` (`Safe`/`Review`/`FixFirst` → `TagSafe`/`TagReview`/`TagFixFirst`, failing-first confirmed) and added `examples/apps/workspace_audit/app.hua` (`25 examples: 25 passed`) to `compiler/tests/MANIFEST.txt` (`1,409` fixtures, `0` failed).
  - **Deferred (no action):** C1 (`tools/hua_edit/hua_edit.py`), C4 (`HUA_FM_FULL`).
