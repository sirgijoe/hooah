<p align="center">
  <img src="./banner.svg" alt="Hooah: a language that is fast and efficient for AI to write, and for humans to read" width="100%">
</p>

<p align="center">
  <a href="https://sirgijoe.com"><img src="https://img.shields.io/badge/home-sirgijoe.com-4ade80?style=for-the-badge&labelColor=0b1220" alt="sirgijoe.com"></a>
  <img src="https://img.shields.io/badge/compiles%20to-C11-f1f5f9?style=for-the-badge&labelColor=0b1220" alt="Compiles to C11">
  <img src="https://img.shields.io/badge/self--hosting-reproduces%20itself-4ade80?style=for-the-badge&labelColor=0b1220" alt="Self-hosting">
</p>

<p align="center">
  <img src="./docs/languages.svg" width="420" alt="Languages: Hooah 80.0%, C 19.1%, PowerShell 0.5%, Shell 0.3%">
</p>

<p align="center">
  <img src="./docs/hooah-alive.gif" width="420" alt="Hooah version alive: a metal and circuit-board fetus curled up on a motherboard">
</p>

## What is Hooah?

> A small, strict language where wrong code fails early, says exactly what to write instead, and can't be mistaken for another language.

Hooah (command `hua`) is written in Hooah. The compiler turns `.hua` files into C11 and builds native programs with MSVC on Windows, or with `cc` (gcc or clang) on Linux and macOS. It exists so local AI models can write correct programs, and so a person can still read what each piece does without reading the body.

## What makes it different

### 🎯 Hard to write wrong
Every block closes with `end`, so one mistake doesn't cascade through the file. `a / b` always gives a `Float`; whole-number division is `a div b`. Nothing that looks like another language behaves differently from it.

### 🏷️ The label can't lie
Each rule carries its signature (what goes in, what comes out, how it can fail) and `>>` tests. All of it is checked, so a reviewer can read the labels alone and trust them.

```text
>> double(4) == 8
rule double(n Int) Int
    n * 2
end
```

### ⚙️ Native and self-hosting
The compiler compiles itself and reproduces its own output byte for byte. Results are checked under ASan and LSan on Linux.

## Speed

Measured against CPython 3.13 with the generated C built at `/O2`:

| Workload | Time vs CPython | Peak memory vs CPython |
|---|---|---|
| Loops and math | 1.58x faster | 16.9 MiB vs 10.9 MiB |
| Text processing | 0.69x (slower) | 4.8 MiB vs 10.9 MiB |
| File reading (40k lines) | 1.25x faster | 8.4 MiB vs 14.7 MiB |
| Maps and lists | 1.36x faster | 7.3 MiB vs 12.3 MiB |

Every run, with compiler hashes, is in [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md).

## Models

The compiler works on its own. The models are what let an AI write Hooah: small open models fine-tuned on Hooah programs, which need the field manual ([`docs/FM.md`](./docs/FM.md)) in the prompt. They run in Ollama (`ollama run hf.co/<repo>`):

- [Hooah-Qwen3.5-4B](https://huggingface.co/Sirgijoe/Hooah-Qwen3.5-4B)
- [Hooah-Qwen3.5-9B](https://huggingface.co/Sirgijoe/Hooah-Qwen3.5-9B)

> **Beta:** both models are still in training. On the 104-task Val-104 benchmark they pass about 40 (4B) and 44 (9B) of 100 tasks after one repair round, and results at this size are only accurate to about plus or minus 10 points. Details are in the [ledger](./docs/BENCHMARK-LEDGER.md).

**Why Qwen, and training your own:** Qwen3.5 is the base because it scored best of the bases tried so far; the ledger also lists a Gemma 4 12B run (39), and differences this small are within the noise noted above. Its content filters do not touch what Hooah needs. The training data and scripts are in [`training/`](./training), so you can train a model on any base you prefer.

## Quickstart

### Windows

From the repository root:

```cmd
.\hua.cmd test .\compiler\tests\selfhost_features.hua
.\hua.cmd build .\examples\apps\workspace_audit\app.hua -OutExe .\bin\hua_audit.exe
.\hua.cmd run .\examples\apps\workspace_audit\app.hua -- .\compiler\src
```

Check that the compiler still reproduces itself:

```cmd
.\compiler\rebuild.cmd
```

### Linux and macOS

You only need a C compiler (`cc`). Build the compiler from the committed C seed (this also verifies the self-hosting fixpoint), then use it:

```sh
sh ./bootstrap.sh
sh ./hua.sh run ./compiler/tests/hello_basic.hua
sh ./hua.sh test ./compiler/tests/map_get_opt.hua
```

The Windows-only `ui` module is not available there.

> macOS and Linux are both built and tested on every push by CI (fixpoint verified, all compiler tests passing).

## What's in here

| Folder | What it is |
|---|---|
| `compiler/` | The self-hosting compiler (`src/`), the C11 runtime (`runtime/`), the locked surface spec (`SPEC.md`) and its tests |
| `examples/` | Multi-module apps, benchmark suites, 20 ported modules (20/20, 1,017/1,017 examples passing) and field-manual-only app proofs |
| `docs/` | Field manual, design principles and the benchmark ledger |
| `training/` | Fine-tuning, evaluation and cloud-GPU scripts used to train models to write Hooah |
| `compiler/bootstrap/` | The compiler's own C output (`hua.c`), used to build it on Linux and macOS |

> **About the language box:** it is drawn by hand because GitHub does not recognize Hooah yet; its database only adds a language once the `.hua` extension is in wide public use. The numbers count the language, the compiler and the runtime (source bytes, leaving out the generated C seed). The training and benchmark scripts under `training/` and `examples/benchmarks/speed/` are testing tools, not part of Hooah, so they are not counted.

## Read more

- [`docs/HOOAH-PRINCIPLES.md`](./docs/HOOAH-PRINCIPLES.md): the rules every feature is judged by
- [`compiler/SPEC.md`](./compiler/SPEC.md): the language surface
- [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md): every measured result, with the compiler hash

<p align="center">
  <sub>Made by Joe, free and open source. More at <a href="https://sirgijoe.com">sirgijoe.com</a></sub>
</p>

## AI assistance
This project was built with help from several AI tools: Claude (Anthropic), Codex (OpenAI), Gemini (Google), Grok (xAI), and Joe, a local model that drafts text. Joseph Learn directs the work, reviews every commit, and is the author of record.
