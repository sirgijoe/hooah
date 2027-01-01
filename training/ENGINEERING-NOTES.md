# Hooah Engineering & Training Notes (Dec 2026)

Field notes from building the self-hosting **Hooah** compiler (`compiler/src/*.hua` -> standard C11 + MSVC `cl.exe`) and training small/mid-sized code-synthesis models (`Qwen3.5`, `Gemma 4 12B`) on an NVIDIA H100 PCIe (`SM90`) and local `RTX 4070 SUPER` (`Ollama`).

---

## 1. H100 (`SM90`) + Gemma-4 SFT Troubleshooting

Running `unsloth/gemma-4-12B-it` QLoRA/bf16 on an H100 PCIe (`PyTorch 2.14.1+cu130`, NVIDIA Driver `580.105.08`, Unsloth `2026.12.3`) exposed several blockers that required concrete fixes in [`training/scripts/train.py`](../training/scripts/train.py):

1. **Unsloth `Gemma4Unified` `Xid 43` GPU Faults on SM90**
   - *Symptom:* Repeated CUDA `Xid 43` launch failures inside Unsloth's compiled PEFT forward and gradient checkpointing paths for Gemma-4 (`Gemma4Unified`), persisting even with `UNSLOTH_COMPILE_DISABLE=1`, `UNSLOTH_BLOCK_COMPILE=0`, `UNSLOTH_GEMMA4_FLASH_SLIDING=0`, and `CUDA_LAUNCH_BLOCKING=1`.
   - *Fix:* Added `--no-unsloth` fallback in `train.py`:
     - Uses standard `transformers` + `peft` (`adamw_torch`, gradient checkpointing with `use_reentrant=False`).
     - Explicitly disables cuDNN scaled dot-product attention for Gemma-4 on SM90: `torch.backends.cuda.enable_cudnn_sdp(False)`.
     - Merges adapters with `model.merge_and_unload().save_pretrained(...)` and exports GGUF directly via `~/.unsloth/llama.cpp/convert_hf_to_gguf.py --outtype bf16` + `llama-quantize`.
   - *Result:* Zero `Xid 43` faults across `370+` steps (`~10.8s/step`, `~28.3 / 81.6 GB` VRAM).

2. **Pre-Tokenized Dataset `KeyError: 'attention_mask'` in TRL `SFTTrainer`**
   - *Symptom:* Passing pre-tokenized rows (`input_ids`, `attention_mask`, `labels` with assistant-only masking `-100`) to `SFTTrainer` caused TRL to strip columns or fail during collation.
   - *Fix:* Passed `remove_unused_columns=False`, set `dataset_kwargs={"skip_prepare_dataset": True}`, removed `dataset_text_field`, and guarded `pad_batch` when `"attention_mask"` is absent.

3. **Ollama `Modelfile` Renderer / Parser Drift**
   - *Symptom:* Fine-tuned GGUFs exported without matching Ollama architecture directives degrade output formatting.
   - *Fix:* `train.py` selects architecture-specific settings automatically (`RENDERER qwen3.5` / `PARSER qwen3.5` / `top_k 20` vs `RENDERER gemma4` / `PARSER gemma4` / `top_k 64`) and names GGUF files self-descriptively (`<run-name>.<QUANT>.gguf`).

4. **"Obliterated" Base Model Regression**
   - Fine-tuning `shoukewei/Qwen3.5-9B-OBLITERATED` in `bf16` converged smoothly on training loss (`eval_loss 0.1870`), yet dropped **-10 oracle points** on `Val-104` (`35/100` vs `45/100` for standard `Qwen3.5-9B`), showing that alignment-ablation / obliteration weights hurt strict structured code synthesis.

---

## 2. Self-Hosting Compiler & C11 Runtime Fixes

Hooah compiles to **standard C11** (`cl /nologo /W3 /O2 /std:c11` on Windows) and verifies that the compiler reproduces its own output (`.\compiler\rebuild.cmd -Install` compares the SHA256 of the C it generates in two passes). Because MSVC `cl.exe` does not support GNU statement expressions (`({ ... })`), all lowering must produce standard C11 statements.

### Fixes Verified by `compiler/tests/miscompile-tests/` (15 of 15 fixtures passing when this was written; the folder has grown since)

| Area | Root Cause | Fix |
| :--- | :--- | :--- |
| **Nested `?` error/option propagation** (`c2.hua`, `d_qmethod.hua`, `g_qtail.hua`) | `codegen.hua` only handled `ETry` at the top level of `SAssign`, `SReturn`, and `SExpr`, dropping early returns when `?` appeared inside call args, `.len`, or `Pass(... + 1)`. | Added an AST hoisting pass (`_has_hoistable` / `_hoist_expr_stmts`) in `codegen.hua` that emits standard C11 temporaries and early-return checks in evaluation order before the enclosing statement (including short-circuiting `and`/`or`, `if`/`else if`, `while`, `each`, `when`). |
| **Chained comparisons (`0 <= i < n`)** (`d_chain.hua`) | `parser.hua` parsed comparisons left-associatively as `EBinary("<", EBinary("<=", 0, i), n)` (`Bool < Int`). | Added `ast.EChain(ops, exprs)` in `ast.hua`, updated `_parse_cmp` in `parser.hua` and `_check_expr` in `checker.hua`, and lowered chains with short-circuiting temporaries in `_hoist_expr_stmts`. |
| **Out-of-order named record args** (`e_namedswap.hua`) | `codegen.hua` emitted `hua_data_of` fields positionally and ignored `arg_names`. | Added `_emit_data_args` in `codegen.hua` (for both local and module-qualified records) to match named arguments to `DataDecl.fields`, and validated unknown field names in `checker.hua`. |
| **`each` over `Text` & `{K: V}` maps** (`d_eachtext.hua`, `d_eachmap.hua`) | `codegen.hua` always called `hua_list_len(_it)` / `hua_list_at(_it, _idx)`, and `_elem_type` returned `?` for maps. | Updated `_elem_type` in `checker.hua` for `{K: V}` and normalized `_it_raw` via `hua_text_chars` (`HUA_TEXT`) and `hua_map_keys` (`HUA_MAP`) in `SEach`. |
| **Compound index assign (`-=`, `*=`, `/=`)** (`d_subassign.hua`) | `codegen.hua` only handled `=` and `+=` on `EIndex`, silently dropping `-=`, `*=`, `/=`. | Replaced `hua_index_add_assign_ptr` with `hua_index_op_assign_ptr` in `hua_rt.h` / `hua_rt.c` handling `+=`, `-=`, `*=`, `/=` for lists and maps. |
| **Compound `Float` ops with `Int` RHS** (`g_floatint.hua`, `e_fieldsub.hua`) | Compound assignment read `.as.f` directly on the RHS `HuaVal`, misreading integer bit patterns on `Float += Int` / `*= Int` and field assignments. | Wrapped RHS evaluation in `_nv` and coerced float branches with `hua_as_float(...)` in `codegen.hua`. |
| **`fails E` implicit end / bare `return`** (`d_bareend.hua`, `d_bareend2.hua`, `e_nothing1.hua`, `e_nothing2.hua`) | When `ret_ty == "Nothing"` and `err_ty != ""`, bare `return`, rule fallthrough, and tail `Pass(Nothing)` returned `hua_nothing()` instead of `Pass(Nothing)`. | Tracked `has_err` / `ret_ty` on `EmitCtx`: `tail` includes `r.err_ty != ""`, bare/fallthrough returns emit `hua_pass(hua_nothing())`, and tail `SExpr` wraps non-`HUA_RES` values in `hua_pass(...)`. |
| **Typed empty map/list constructors (`{K: V}()`, `[T]()`) & `m.get(k)` `??` regression** (`map_get_opt.hua`, `optional_methods.hua`) | Calling `{K: V}()` in `checker.hua` hardcoded `{?: ?}` (ignoring `K` and `V`), and `[T]()` only handled bare identifiers. As a result, `{Text: Int}().get(k)` returned `??` and failed strict `Int?` argument checks (reproduced on ported DevBench2 tasks 126 and 134). | Added `_expr_as_type_str` in `checker.hua` so `{K: V}()` and `[T]()` (including nested `Int?`, `[T]`, `{K: V}`, `mod.Type`) preserve exact types (`{Text: Int}().get(k)` -> `Int?`), and allowed `??` for untyped `{}` maps in `_type_compat`. Verified across tasks 126/134 ports (`map_get_opt.hua`) and all optional-returning methods (`xs.get`, `.first`, `.last`, `.min`, `.max`, `.pop()`, `.index_of`, `m.remove`, `Int(t)`, `Float(t)`) in `optional_methods.hua`. |
| **Strict checker look-alike rejection & `None` hint** (`unknown_methods.hua`, `opt_and_round.hua`) | Unknown methods/properties like `.push`, `.size`, `.length`, `None`, and non-`Bool` `if`/`while` conditions slipped through. | Enforced strict receiver/method/property/type checks in `checker.hua` with migration hints (`.push` -> `.add(x)`, `.size`/`.length` -> `.len`, `None` -> `Absent`). |
| **Decimal rounding & test/HTTP hardening** (`hua_rt.c`, `opt_and_round.hua`) | `"%.17g"` exposed binary artifacts on `(2.675).round(2)` (`2.67`), buffers risked overflow on large floats, HTTP lacked scheme filtering, and `>>` failed silently without expected vs actual output. | Switched `format_decimal_rounded` to `"%.15g"` + `400`-byte guarded buffers, enforced `http://`/`https://` + `--proto =http,https`, and added `hua_test_assert_eq` diagnostics. Permanently covered in [`compiler/tests/opt_and_round.hua`](../compiler/tests/opt_and_round.hua): `(2.675).round(2) == 2.68`, `(-2.675).round(2) == -2.68`, `(1.005).round(2) == 1.01` (`13/13` pass). |

---

## 3. `Val-104` Benchmark & Loss Progression (`104` tasks / `100` oracle applicable)

These rows are from the scoring runs made during training. The published scores, on the compiler of 2026-12-06 with one repair round, are in the first table of `docs/BENCHMARK-LEDGER.md` and differ by a point or two (`4b-2` 34, `9b-2` 44).

| Model / Checkpoint | Setup | Compile (`Final`) | Self-Test Pass | Oracle (`S1 -> Final`) | S2 Leaks |
| :--- | :--- | :---: | :---: | :---: | :---: |
| `gemma4:12b` (zero-shot) | Ollama baseline, 1-shot | `11 / 104` (`10.6%`) | `7 / 104` | `4 -> 5 / 100` (`5.0%`) | `4` |
| `hooah-qwen3.5:2b-1` | 1-shot | `86 / 104` (`82.7%`) | `19 / 104` | `21 -> 21 / 100` (`21.0%`) | `1` |
| `hooah-qwen3.5:4b-1` (v1) | 1-shot | `89 / 104` (`85.6%`) | `31 / 104` | `38 -> 40 / 100` (`40.0%`) | `0` |
| `hooah-qwen3.5:4b-1` (v1) | Best-of-4 | `101 / 104` (`97.1%`) | `43 / 104` | `47 -> 47 / 100` (`47.0%`) | `0` |
| `hooah-qwen3.5:4b-2` | 1-shot | `100 / 104` (`96.2%`) | `28 / 104` | `33 -> 33 / 100` (`33.0%`) | `0` |
| `hooah-qwen3.5:4b-2` | Best-of-4 | `103 / 104` (`99.0%`) | `41 / 104` | `42 -> 42 / 100` (`42.0%`) | `0` |
| `hooah-qwen3.5:9b-2` | 1-shot + repair | `93 / 104` (`89.4%`) | `48 / 104` | `42 -> 45 / 100` (`45.0%`) | `0` |
| `hooah-qwen3.5:9b-1` | 1-shot | `96 / 104` (`92.3%`) | `39 / 104` | `44 -> 44 / 100` (`44.0%`) | `0` |
| `hooah-qwen3.5:9b-1` | Best-of-4 | **`102 / 104` (`98.1%`)** | **`58 / 104`** | **`56 / 100` (`56.0%`)** | `1` |
| `qwen35-9b-oblit-bf16` | H100 `bf16`, 1-shot | `95 / 104` (`91.3%`) | `33 / 104` | `35 -> 35 / 100` (`35.0%`) | `0` |

### H100 run `gemma4-12b-it-bf16` (`unsloth/gemma-4-12B-it`, `--no-unsloth`; finished, scored as `hooah-gemma4-12b-1` in `docs/BENCHMARK-LEDGER.md`: 39 of 100)
- `eval_loss` trajectory: `0.2489` (step 50) -> `0.2174` (step 100) -> `0.2008` (step 150) -> `0.1937` (step 200) -> `0.1895` (step 250) -> `0.1869` (step 300) -> `0.1863` (step 350) -> `0.1821` (step 400).

---

## 4. Next Dataset & Evaluation Hygiene Items
- Deduplicate and group train/val splits by normalized prompt (not row ID) so near-twins never span train and validation.
- Split a separate checkpoint-selection dev slice from the final validation benchmark.
- Audit synthetic prompts/references so undocumented forms and visible oracle answers never leak into training data.
