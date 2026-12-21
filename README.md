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

Hooah (command `hua`) is written in Hooah. The compiler turns `.hua` files into C11 and builds native programs with MSVC on Windows, or with `cc` (gcc or clang) on Linux and macOS. It exists so AI models—from small local LLMs to the largest cloud frontier models—can write correct programs, and so a person can still read what each piece does without reading the body.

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

Generated C built with gcc `-O2` and typed code generation (the default), compared with CPython 3.14.4 on the same machine (x86_64 Linux under WSL; best of 3 for Hooah, best of 2 for Python; output checked byte for byte):

| Workload | CPython 3.14.4 | Hooah | Speedup |
|---|---|---|---|
| 20M `Int` rule calls | 1,078 ms | 21 ms | 50.9x |
| 20M `Float` and `Bool` calls | 1,788 ms | 76 ms | 23.4x |
| 70M loop iterations with integer math | 3,410 ms | 175 ms | 19.5x |
| 25M fallible calls (`fails`, `?`, `.or`) | 2,844 ms | 199 ms | 14.3x |
| `fib(35)`, naive recursion | 485 ms | 60 ms | 8.0x |
| 20,000 text replace, split, join | 22 ms | 12 ms | 1.8x |
| 20M list reads | 400 ms | 303 ms | 1.3x |

These measure the speed of the native programs Hooah produces, not how cheap Hooah is for an AI to write. Token cost against Python is measured separately, and the three-way comparison (plain Python, Python with an equal slicing tool, Hooah) has not been published yet. Every run, with compiler hashes, is in [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md).

## What Hooah can't do, and why

Every limit here is either a choice (it keeps programs easy to check and hard to get wrong) or work that has not been done yet. None stops you from building command-line tools, servers, scrapers, bots, data tools or desktop programs today.

**Left out on purpose**

- **No inline lambdas or closures.** `xs.map(rule_name)`, `.keep`, `.any` and `.all` take the name of a one-parameter rule and cannot capture a local variable; use `each` for that. There are no captured environments to get wrong, and one way to write each thing.
- **No nested patterns, default parameters or variadic functions.** A pattern is a variant name plus names to bind, so `Pass(Happy)` needs a second `when`. The grammar stays small and every construct has one form.
- **No shared mutable object graphs and no raw pointers.** Values copy on write, which keeps programs memory safe and lets the compiler check that a pure rule has no side effects. Model a graph with ids in lists or maps.
- **No third-party package registry.** Plugins are pinned by hash and their native symbols are audited, so a plugin cannot quietly gain a network or process capability.
- **One type per variable, and a name cannot be reused while it is in scope.** Reuse caused use-after-free in the generated C.
- **A rule must end in a value on every path.** Falling off the end used to return garbage.
- **`.add`, `.pop` and `.remove_at` work only on a variable, not on a call result.** On a call result the change would be silently lost.
- **Out-of-range slices fault instead of clamping.** A wrong index should stop the program, not hide.
- **No `&&`, `||`, `for x in` or exponent literals like `1e3`.** One way to write each thing, and the error message tells you which.
- **A read-only handle (`fs.Read`) cannot be passed where `fs.Files` is expected.** A read-only handle must never gain write access.
- **`f"{xs.first}"` prints `Hold(1)`, and `run(cmd)` uses a shell.** Options print as options; `run_args` avoids the shell.

**Not built yet**

- **No user-defined threads or async.** Races, locks and deadlocks are a common source of subtle bugs in AI-written code. Today you get `net.wait` multiplexing, streaming `proc` and `http`, and single-threaded UI loops.
- **No user-defined generics or traits.** This keeps the type checker small and its errors short. Generics exist only on the built-in types (`[T]`, `{K: V}`, `{T}`, `T?`, `T fails E`, `json.parse<T>`, `csv.recs<T>`).
- **No browser or WebAssembly target.** It needs a new code generator and runtime, not a change to the language.
- **No debugger, profiler or language server in the shipped `hua` command.** A separate Python front end used during development has experimental `debug`, `profile` and `lsp` commands, but it is not part of this repository; here, editors have syntax highlighting, and agents use `outline`, `context`, `impact` and `patch`.
- **Looping backwards over long text with invalid UTF-8 in it is slow.** Backward steps are exact only for valid text.
- **Windows builds need a second bootstrap pass after a code generator change.**

Known bugs are listed in [`docs/KNOWN-BUGS.md`](./docs/KNOWN-BUGS.md).

## For AI agents

If a model or an agent is going to write Hooah from this repository, start here:

1. Load the manual before writing any code: `hua fm --brief` prints the short core (about 2 KB), `hua fm --topic <name>` prints one chunk and `hua fm --list` lists them. The full text is [`docs/FM.md`](./docs/FM.md). Do not guess the syntax from another language.
2. Read and change code in small pieces: `hua outline --project <entry.hua>` (signatures only), `hua context <file>` and `hua context --project <entry.hua>` (the code that matters), `hua impact <entry.hua> <name>` (every place a rule is used), and `hua patch <file> <rule>` (replace one rule atomically; it keeps the attached `>>` tests, runs them, and fuzzes the signature before it writes).
3. `hua test <file>` prints one summary line when everything passes. Add `-v` for the full output.
4. `tools/hua_mcp/server.py` exposes the same commands as an MCP server for agents that speak MCP.

[`docs/AGENT-WORKFLOW.md`](./docs/AGENT-WORKFLOW.md) has the full workflow, and the limits above and [`docs/KNOWN-BUGS.md`](./docs/KNOWN-BUGS.md) say what to expect.

## Models

The compiler works on its own. Frontier models can write Hooah directly using the field manual ([`docs/FM.md`](./docs/FM.md)) and the agent tools above; for running offline, the fine-tuned small open models below also need the field manual in the prompt and run in Ollama (`ollama run hf.co/<repo>`):

- [Hooah-Qwen3.5-4B](https://huggingface.co/Sirgijoe/Hooah-Qwen3.5-4B)
- [Hooah-Qwen3.5-9B](https://huggingface.co/Sirgijoe/Hooah-Qwen3.5-9B)

> **Beta, and older than the current compiler:** both models were trained on an earlier version of the language and its tools, and they are being retrained on the frozen language. On the 104-task Val-104 benchmark they passed about 40 (4B) and 44 (9B) of 100 tasks after one repair round, and results at this size are only accurate to about plus or minus 10 points. They do not know the newer commands (`context`, `impact`, `patch`, plain-text batch patches). Details are in the [ledger](./docs/BENCHMARK-LEDGER.md).

**Why Qwen, and training your own:** Qwen3.5 is the base because it scored best of the bases tried so far; the ledger also lists a Gemma 4 12B run (39), and differences this small are within the noise noted above. Its content filters do not touch what Hooah needs. The training and scoring scripts are in [`training/`](./training), so you can train a model on any base you prefer. The training data itself (`training/data`) is gitignored and is not in the repository.

## Quickstart

### Windows

You need Visual Studio or the Build Tools with the C++ workload (MSVC). From the repository root, build `bin\hua.exe` once from the committed C seed (it finds MSVC with `vswhere`, or uses a developer prompt you already opened; no PowerShell and no execution-policy setting involved):

```cmd
.\bootstrap.cmd
```

Then:

```cmd
.\hua.cmd test .\compiler\tests\selfhost_features.hua
.\hua.cmd run .\compiler\tests\hello_basic.hua
```

Check that the compiler still reproduces itself (runs `bootstrap.cmd` first if `bin\hua.exe` is missing):

```cmd
.\compiler\rebuild.cmd
```

> Windows (MSVC) is checked on a real Windows machine: the fixpoint, the fixture suite and the PowerShell wrapper were run there for the current compiler.

### Linux and macOS

You only need a C compiler (`cc`). Build the compiler from the committed C seed (this also verifies the self-hosting fixpoint), then use it:

```sh
sh ./bootstrap.sh
sh ./hua.sh run ./compiler/tests/hello_basic.hua
sh ./hua.sh test ./compiler/tests/map_get_opt.hua
sh ./hua.sh run ./compiler/tests/proc_run_args.hua -- first second
```

Anything after `--` is passed to the program. An unknown command prints the usage line and exits with status 2.

The Windows-only `ui` module is not available there.

> macOS and Linux are both built and tested on every push by CI (fixpoint verified, all compiler tests passing).

## What's in here

| Folder | What it is |
|---|---|
| `compiler/` | The self-hosting compiler (`src/`), the C11 runtime (`runtime/`), the locked surface spec (`SPEC.md`) and its tests |
| `compiler/bootstrap/` | The compiler's own C output (`hua.c`), used to build it on Linux and macOS |
| `examples/` | Example programs: `apps/`, `reference/`, `language_test/` and `benchmarks/` |
| `plugins/` | Optional native plugins (sqlite, tls, image, audio, mysql, redis and more), each pinned by hash and checked for the system calls it may use |
| `tools/` | Test and verification scripts, the MCP server (`hua_mcp/`) and the benchmark helpers |
| `docs/` | Field manual, agent workflow, known bugs and the benchmark ledger |
| `editors/` | Syntax highlighting |
| `training/` | Fine-tuning, evaluation and cloud-GPU scripts used to train models to write Hooah, with engineering notes |

> **About the language box:** it is drawn by hand because GitHub does not recognize Hooah yet; its database only adds a language once the `.hua` extension is in wide public use. The numbers count the language, the compiler and the runtime (source bytes, leaving out the generated C seed). The training and benchmark scripts under `training/` are testing tools, not part of Hooah, so they are not counted.

## Read more

- [`docs/FM.md`](./docs/FM.md): the field manual, the current rules in short form
- [`compiler/SPEC.md`](./compiler/SPEC.md): the language surface
- [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md): every measured result, with the compiler hash

<p align="center">
  <sub>Made by Joe, free and open source. More at <a href="https://sirgijoe.com">sirgijoe.com</a></sub>
</p>

## AI assistance
Hooah is built by Joseph Learn, who set the goal, directs the work, reviews every commit and is the author of record. AI tools did a large share of the writing, and this is what each did:

- **Claude (Anthropic)** contributed to the compiler, the plugins and the tests, designed and audited the agent tools (`outline`, `context`, `impact`), and built the benchmark harness.
- **Gemini (Google)**, working in Antigravity, built much of the agent tooling (`patch`, the boundary fuzzer, the MCP server, the short field manual), fixed the bugs the audits found, and ran the Windows and Linux verification.
- **joe-ai**, a locally run model, drafts text.
- **Codex (OpenAI)** and **Grok (xAI)** also helped earlier in the project.

Joseph reviews every commit, and the test suite runs before each one.
