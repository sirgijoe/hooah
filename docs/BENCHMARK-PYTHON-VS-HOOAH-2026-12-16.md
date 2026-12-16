# Hooah vs. Python 3.14.4 Runtime Benchmark

**Date:** 2026-12-16  
**Machine:** x86_64 Linux (WSL, 28 cores)  
**Compilers / Runtimes:**
- **Hooah:** Self-hosting compiler (`gen1.c == gen2.c` SHA-256 `B597E86115506108EC5976B53E6F3DD35ED39CEDA7ECDC019B289E25DE17393A`), built via `hua.sh build` (`gcc -O2`, C11), comparing **Boxed** (`HUA_TYPED=0`) vs. **Typed** (`H3`, default)
- **Python:** CPython `3.14.4` (`/usr/bin/python3`)

**Method:** Best-of-3 wall time (`time.perf_counter`) for compiled Hooah binaries and best-of-2 for Python 3.14.4 on identical inputs; compile time excluded from execution time; stdout verified byte-for-byte identical across all three runs.

---

## Results

| Workload | Description | Python 3.14.4 (ms) | Hooah Boxed (ms) | **Hooah Typed (ms)** | **Speedup (`Py / Hua`)** | Output Match |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| **`calls`** | 20M rule calls (`Int` args & return) | `1,078.0` | `813.8` | **`21.2`** | **`50.9×`** | yes |
| **`flt`** | 20M `Float` + `Bool` rule calls | `1,787.5` | `2,209.5` | **`76.4`** | **`23.4×`** | yes |
| **`loops`** | 70M loop iterations + integer arithmetic (`*`, `+`, `%`) | `3,409.9` | `1,440.0` | **`174.8`** | **`19.5×`** | yes |
| **`fails`** | 25M fallible `Int fails Text` calls (`?` + `.or`) | `2,843.7` | `2,412.1` | **`199.3`** | **`14.3×`** | yes |
| **`fib`** | Naive recursive `fib(35)` (~30M recursive calls) | `485.1` | `662.0` | **`60.3`** | **`8.0×`** | yes |
| **`text`** | 20,000 × `.replace` + `.split` + `.join` + `.lower` + `+=` | `22.3` | `12.6` | **`12.3`** | **`1.8×`** | yes |
| **`lists`** | 20M `xs[i % 1000]` list reads over 1,000-item `[Int]` | `399.8` | `592.1` | **`303.4`** | **`1.3×`** | yes |

---

## Key Takeaways

1. **7 / 7 wins over Python 3.14.4** with 100% byte-for-byte identical stdout.
2. **`H3` typed codegen (default)** delivers **8.0× to 50.9×** faster execution than Python 3.14.4 on calls, floats, loops, recursion, and typed error handling (`fails E` with `?` and `.or`).
3. **Text processing (`text`)** runs **1.8× faster than Python 3.14.4** using the optimized single-pass `hua_text_replace`, `hua_text_split`, and `hua_list_join` fast paths (with properly initialized `HuaStr.cap`/`len` for in-place `+=` appends).
4. **Next runtime opportunity (`lists`):** `[Int]` elements are still stored as 24-byte `HuaVal`s inside `HuaList` (`1.3×` vs Python); unboxing scalar list storage (`int64_t*` / `double*`) is the clearest remaining hotspot.

---

## Verification Status

- Self-hosting fixpoint verified on both Windows (MSVC) and Linux (GCC): `gen1.c == gen2.c` (runtime bench hash `B597E861...`; post-fuzz-polish hash `B010D903724DF2E509034CC0A738641C84D8F3BE13194746EB363393362DB8A3`)
- Manifest suite: `1,388` fixtures, `0` failed (`fm_loader`: `79` checks, `0` failed; `dev_tools`: `1,391` files formatted)
- Real-world app sweep (`Hooah Joe v2`, 126 `.hua` files / 58,509 lines / 2.10 MB): `126/126` compiled cleanly, `40,268` `>>` examples passed (`0` failed), `10,098` boundary fuzz cases passed (`0` failed, `0` timeouts)

---

## Part 2 — Live AI Agent Token A/B Benchmark (Local Ollama, `$0` API Cost)

**Harness:** `tools/bench_tokens/bench_ab.py` (`--no-think`, `num_ctx=16384`, exact Ollama `prompt_eval_count` & `eval_count`, external hidden-oracle verification).  
**Fairness:** On `large_file_edit` (~32 KB module), Python outputs *only* the edited function (spliced cleanly back into the file) while paying the realistic file-read input cost; Hooah uses `hua fm --brief` (~507 tokens) + `hua context --no-core` + atomic `hua patch` (with automatic `>>` tests, boundary fuzzing, and differential diff).

### Run A — Untrained Local MoE (`qwen4:35b-a3b-q4_K_M`, Zero Hooah Fine-Tuning)

| Task | Language | Oracle | Tries | Input Tokens | Output Tokens | **Total Tokens** | Wall Time (s) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`small_edit`** (~40 lines) | Python | PASS | 2 | `453` | `172` | `625` | `3.9` |
| **`small_edit`** (~40 lines) | **Hooah** | **PASS** | **1** | `884` | **`141`** | `1,025` | **`3.5`** |
| **`large_file_edit`** (~32 KB) | Python | PASS | 1 | `11,107` | `86` | `11,193` | `1.6` |
| **`large_file_edit`** (~32 KB) | **Hooah** | **PASS** | **1** | **`993`** | `210` | **`1,203`** (**`9.3×` fewer**) | `4.8` |
| **`refactor_batch`** (2 files) | Python | PASS | 1 | `373` | `273` | `646` | `4.2` |
| **`refactor_batch`** (2 files) | **Hooah** | **PASS** | 2 | `2,956` | `928` | `3,884` | `17.4` |
| **3-Task Total** | Python | 3/3 | 4 | `11,933` | `531` | `12,464` | `9.7` |
| **3-Task Total** | **Hooah** | **3/3** | 4 | **`4,833`** | `1,279` | **`6,112`** (**`2.04×` fewer / `−51%`**) | `25.7` |

### Run B — Stock 9B Python (`qwen3.5:9b`) vs. Hooah-Trained 9B (`hooah-qwen3.5:9b-2`)

| Task | Language | Oracle | Tries | Input Tokens | Output Tokens | **Total Tokens** | Wall Time (s) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`small_edit`** (~40 lines) | Python | PASS | 2 | `431` | `167` | `598` | `9.3` |
| **`small_edit`** (~40 lines) | **Hooah** | **PASS** | **1** | `873` | `180` | `1,053` | **`7.4`** |
| **`large_file_edit`** (~32 KB) | Python | PASS | 1 | `11,096` | `80` | `11,176` | `7.4` |
| **`large_file_edit`** (~32 KB) | **Hooah** | **PASS** | **1** | **`982`** | `202` | **`1,184`** (**`9.4×` fewer**) | **`7.0`** |
| **`refactor_batch`** (2 files) | Python | PASS | 1 | `361` | `307` | `668` | `8.1` |
| **`refactor_batch`** (2 files) | Hooah | FAIL | 3 | `4,388` | `1,569` | `5,957` | `23.5` |

### Scaling Note (Measured on Real 139 KB `Hooah Joe v2/app/update.hua`)
- Full file read (Python-style): **`138,979` chars (`~34,744` tokens)**
- Hooah 1st edit (`fm --brief` + `context --entry`): **`3,786` chars (`~946` tokens)** — **`36.7×` smaller**
- Hooah subsequent edits (cached brief + `context --entry`): **`1,755` chars (`~438` tokens)** — **`79.2×` smaller**
