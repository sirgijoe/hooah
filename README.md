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

Hooah (command `hua`) is a compiled, statically typed language, written in Hooah. It exists so AI models—from small local LLMs to the largest cloud frontier models—can write correct programs, and so a person can still read what each piece does without reading the body. It is free and open source.

**Contents:** [At a glance](#at-a-glance) · [Install](#install) · [First program](#run-your-first-program) · [A taste](#a-taste-of-the-language) · [What makes it different](#what-makes-it-different) · [Built with Hooah](#built-with-hooah) · [For AI agents](#for-ai-agents) · [Speed](#speed) · [Limits](#what-hooah-cant-do-and-why) · [Models](#models) · [How it is verified](#how-it-is-verified) · [What's in here](#whats-in-here)

## At a glance

| Question | Answer |
|---|---|
| Compiled or interpreted? | Compiled. `.hua` files become C11, then a native program. |
| Where is the compiler? | In this repository, written in Hooah. It builds from a committed C seed and reproduces its own output byte for byte. |
| How is it typed? | Statically. Types are checked before anything runs, including optional values (`T?`) and results that can fail (`T fails E`). Rules and records can be generic (`rule first<T>(xs [T]) T?`, `data Pair<A, B>`). |
| Memory? | Values copy on write. No raw pointers and no shared mutable object graphs. |
| Object-oriented? | No. Programs are rules (functions), `data` records and `choice` variants matched with `when`. |
| Standard library? | Yes: text, lists, maps, sets, JSON, CSV, files, processes, HTTP, sockets, signals, math and native windows. |
| Other libraries? | Plugins in this repository, such as sqlite, postgres, tls, image, pdf and websocket, each pinned by hash. There is no third-party registry, on purpose. |
| C interop? | Through native plugins, which must be pinned and trusted before they load. |
| Platforms? | Windows, Linux and macOS, built and tested on every push. |
| Tools for agents? | Built in: `outline`, `context`, `impact`, `patch`, a field manual (`hua fm`) and an MCP server (`hua mcp`). |
| Releases? | None yet. Build from source as shown below. |
| Licence? | Apache 2.0. |

## Install

There is no packaged release yet, so Hooah is built from this repository. (`install.sh` and `install.ps1` download a release and check its SHA-256; they will work once a release is published.)

### Windows

You need Visual Studio or the Build Tools with the C++ workload (MSVC). From the repository root, build `bin\hua.exe` once from the committed C seed (it finds MSVC with `vswhere`, or uses a developer prompt you already opened; no PowerShell and no execution-policy setting involved):

```cmd
.\bootstrap.cmd
```

Check that the compiler still reproduces itself (runs `bootstrap.cmd` first if `bin\hua.exe` is missing):

```cmd
.\compiler\rebuild.cmd
```

### Linux and macOS

You only need a C compiler (`cc`). Build the compiler from the committed C seed (this also verifies the self-hosting fixpoint):

```sh
sh ./bootstrap.sh
```

## Run your first program

A report on the folder you are in.

Windows:

```cmd
.\hua.cmd run .\examples\apps\sitrep.hua .
```

If any argument comes from a source you don't trust, use `.\hua.exe` instead of `.\hua.cmd`: `cmd.exe` can read characters in an argument as commands. `bootstrap.cmd` builds both `bin\hua.exe` and this launcher. See [`SECURITY.md`](./SECURITY.md).

Linux and macOS:

```sh
sh ./hua.sh run ./examples/apps/sitrep.hua .
```

It prints the size by file type, the heaviest files, stale files, likely duplicates and a GREEN, AMBER or RED call. Two more to try.

Windows:

```cmd
.\hua.cmd run .\examples\apps\kiln.hua bisque04
.\hua.cmd run .\examples\apps\delve.hua
```

Linux and macOS:

```sh
sh ./hua.sh run ./examples/apps/kiln.hua bisque04    # a kiln firing plan with times and a power estimate
sh ./hua.sh run ./examples/apps/delve.hua            # a terminal roguelike
```

`hua` can fetch its own C compiler for building your programs: `hua toolchain` downloads a pinned zig (about 100 MB), checks its SHA-256 and uses it from then on. Without it, `hua` uses the C compiler already installed; `HUA_CC` picks a specific one.

`hua pack <file>` puts one program in a folder for Windows, a folder for Linux and a macOS app, each with its licence files. With the bundled compiler it builds all three from any system; with another compiler, only for the system it runs on. Nothing is signed.

In the rest of this README, `hua` means `.\hua.cmd` on Windows and `sh ./hua.sh` on Linux and macOS. Run a file's tests with `hua test <file>` (each example gets 30 seconds; set `HUA_TEST_TIMEOUT=<seconds>` to change that, `0` for no limit). An unknown command prints the usage line and exits with status 2. Each of these three programs is under 500 lines, with its tests beside each rule.

## A taste of the language

```text
>> double(4) == 8
rule double(n Int) Int
    n * 2
end
```

The line starting `>>` is a test. The signature says what goes in, what comes out and how the rule can fail. All of it is checked, so a reviewer can read the labels alone and trust them.

## What makes it different

### 🎯 Hard to write wrong
Every block closes with `end`, so one mistake doesn't cascade through the file. `a / b` always gives a `Float`; whole-number division is `a div b`. Nothing that looks like another language behaves differently from it.

### 🏷️ The label can't lie
Each rule carries its signature (what goes in, what comes out, how it can fail) and optional `>>` tests. A result that can fail has to be handled, and an expression whose result would depend on call order is rejected.

### ⚙️ Native and self-hosting
The compiler compiles itself and reproduces its own output byte for byte. Everything in this repository is written in Hooah, apart from the C seed and runtime, the C inside native plugins, the launch, test, benchmark and training scripts, and a short named list of exceptions in [`tools/check_lang_policy.hua`](./tools/check_lang_policy.hua).

## Built with Hooah

| Program | What it is | Where |
|---|---|---|
| `sitrep` | Folder report with a readiness call | [`examples/apps/sitrep.hua`](./examples/apps/sitrep.hua) |
| `kiln` | Kiln firing planner | [`examples/apps/kiln.hua`](./examples/apps/kiln.hua) |
| `delve` | Terminal roguelike with seeded dungeons | [`examples/apps/delve.hua`](./examples/apps/delve.hua) |
| Hooah Prompt | Offline prompt library, a native desktop app | separate project |
| Squire | Inventory and collection manager | separate project |
| ROM packer | Binary file packer | separate project |
| Hooah Joe | A local AI agent, working and being polished | separate project |

There are also ten reference programs in [`examples/reference/`](./examples/reference), from a file tool to a web app.

## For AI agents

If a model or an agent is going to write Hooah from this repository, start here:

1. Load the manual before writing any code: `hua fm --brief` prints the short core (about 2.5 KB), `hua fm --topic <name>` prints one chunk and `hua fm --list` lists them. The full text is [`docs/FM.md`](./docs/FM.md). Do not guess the syntax from another language.
2. Read and change code in small pieces: `hua outline --project <entry.hua>` (signatures only), `hua context <file> <rule|CONST>` and `hua context --project <entry.hua>` (the code that matters), `hua impact <entry.hua> <name>` (every place a rule is used), and `hua patch <file> <rule> --line <old> <new>` (or `--stdin` / `--body-file <path>`; replaces one rule atomically, keeps attached `>>` tests, runs them, and fuzzes the signature before writing).
3. `hua test <file>` prints one summary line when everything passes. Add `-v` for the full output.
4. `hua mcp` serves 14 tools (`hua_outline`, `hua_context`, `hua_impact`, `hua_fm`, `hua_patch`, `hua_test`, `hua_rename`, `hua_search`, `hua_deps`, `hua_slice`, `hua_status`, `hua_check`, `hua_diagnose`, `hua_new`) over MCP and keeps parsed modules in memory between calls. See [`docs/FM.md`](./docs/FM.md) (`hua fm --tools`) for CLI-only commands such as `fmt`, `testlist`, and `version`.

Ready-made setup for Claude Code, Cursor and Codex is in [`editors/agents/`](./editors/agents/).

[`docs/AGENT-WORKFLOW.md`](./docs/AGENT-WORKFLOW.md) has the full workflow, and the limits below say what to expect.

## Speed

Generated C built with gcc `-O2` and typed code generation (the default), compared with CPython 3.14.4 on the same machine (x86_64 Linux under WSL; best of 3 for Hooah, best of 2 for Python; output checked byte for byte):

| Workload | CPython 3.14.4 | Hooah | Speedup |
|---|---|---|---|
| 20M `Int` rule calls | 1,078 ms | 21 ms | 51.3x |
| 20M `Float` and `Bool` calls | 1,788 ms | 90 ms | 19.9x |
| 70M loop iterations with integer math | 3,410 ms | 171 ms | 19.9x |
| 25M fallible calls (`fails`, `?`, `.or`) | 2,844 ms | 210 ms | 13.5x |
| `fib(35)`, naive recursion | 485 ms | 60 ms | 8.1x |
| 20,000 text replace, split, join | 22 ms | 12 ms | 1.8x |
| 20M list reads | 400 ms | 87 ms | 4.6x |

The Hooah times for the call, loop, fallible-call, `fib` and list rows were measured on 2026-12-22 (best of 3) and are in the ledger under that date. The text row and the whole CPython column are from an earlier run that has no ledger entry. Nothing in this table has been measured again since, so it does not describe today's compiler exactly.

These measure the speed of the native programs Hooah produces, not how cheap Hooah is for an AI to write. Token cost against Python is measured separately, and the three-way comparison (plain Python, Python with an equal slicing tool, Hooah) has not been published yet. The other recorded runs are in [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md); its newest entry is dated 2026-12-26.

## What Hooah can't do, and why

Every limit here is either a choice (it keeps programs easy to check and hard to get wrong) or work that has not been done yet. None stops you from building command-line tools, servers, scrapers, bots, data tools or desktop programs today.

<details>
<summary><b>Left out on purpose</b></summary>

- **No shared captured variables, and no rules declared inside rules.** An inline rule (`xs.keep(x => x > lim)`) is one expression and gets copies of the variables it reads, so it cannot change a variable outside it; the compiler says so. A longer body is a named rule. A rule value that holds a capability has its own type, `action(..)`, so authority stays visible in the types.
- **No default parameters or variadic functions.** The grammar stays small and every construct has one form.
- **No `with` or `finally` blocks.** `defer files.close(id)` closes a handle on every way out of its block, and `hua check` warns about an id that can leak. One statement covers handles and your own cleanup rules.
- **No shared mutable object graphs and no raw pointers.** Values copy on write, which keeps programs memory safe and lets the compiler check that a pure rule has no side effects. The one shared place is a `Cell<T>`: it holds plain data only, never another Cell, and its type shows wherever it goes. A `Buffer` is the same for bytes: pixels or sound that change in place. Model a graph with ids in lists or maps.
- **No third-party package registry.** Plugins are pinned by hash and their native symbols are audited, so a plugin cannot quietly gain a network or process capability.
- **One type per variable, and a name cannot be reused while it is in scope.** Reuse caused use-after-free in the generated C.
- **A value-returning rule must end in a value on every path.** Falling off the end used to return garbage.
- **`.add`, `.pop` and `.remove_at` work only on a variable, field or item, not on a call result.** On a call result the change would be silently lost.
- **Out-of-range slices fault instead of clamping.** A wrong index should stop the program, not hide.
- **No `&&`, `||`, `for x in` or exponent literals like `1e3`.** One way to write each thing, and the error message tells you which.
- **A read-only handle (`fs.Read`) cannot be passed where `fs.Files` is expected.** A read-only handle must never gain write access.
- **`f"{xs.first}"` prints `Hold(1)`, and `run(cmd)` uses a shell.** Options print as options; `run_args` avoids the shell. (`a.or(d)` is lazy: `d` is evaluated only when `a` is `Absent` or failed, on an Option and on a Result alike.)
- **No test blocks.** Separate `test "..."` blocks add another scoping and fixture syntax to maintain; write a private helper rule (`rule _helper(...)`) with `>>` example lines right above it instead.
- **No threads and no async.** Results must be the same on every run. Child processes do heavy work side by side, and `net.wait`, streaming `proc` and `http`, and the UI loop wait on several things at once.
- **One integer type.** `Int` is 64-bit and signed and faults on overflow; there are no unsigned or narrower types, and `bits` does the bit work.
- **No computed top-level values.** A constant holds a value, not a call; a rule with no parameters already says "compute this".
- **No GPU calls in the core.** What a GPU draws or computes depends on the machine's driver, so that belongs in a plugin.
- **No memory-mapped files.** Values are copies, so a mapped file would be copied anyway; read a large file in pieces with `files.open`.
- **No touch or pen input.** Hooah's windows are for desktop programs driven by keyboard and mouse.
- **A program cannot redirect its own output.** Whoever starts it does that (`> file`, a pipe, `proc`).
- **No WebAssembly, browser or freestanding target.** The runtime and every capability need an operating system.
- **No exit hook.** `defer` and the shutdown signals (`signal`) cover cleanup, where the reader can see it.
- **A program cannot read its own call stack.** The fault report prints it; a program that branched on it would change when code moves.
- **No profiler in the language.** It is a tool, not a language feature.
- **No installers or code signing.** `hua pack` makes a folder or a macOS app of a program, and stops there. Each vendor has its own tools and certificates, so the result would differ by machine; use those tools on the packed program.
- **No user-defined interfaces.** Dynamic dispatch and trait objects add hidden indirection; fake the built-in capability underneath (`fs.fake`, `http.fake`, `net.fake`, `ui.fake`), or model your own implementations as a `choice` and `when` on it.

</details>

<details>
<summary><b>Not built yet</b></summary>

- **No traits, and no generic `choice`.** Rules and `data` records can take type parameters, and the built-in types are generic (`[T]`, `{K: V}`, `{T}`, `T?`, `T fails E`, `json.parse<T>`, `csv.recs<T>`); a `choice` cannot.
- **A type parameter of a rule that appears in no parameter type is rejected.** A generic rule's types have to be inferable from its arguments.
- **No debugger, and editor support is basic.** A language server (`hua lsp`) gives diagnostics, hover, go to definition and document symbols. The bundled VS Code extension does syntax highlighting as copied, and starts the language server after `npm install` in [`editors/vscode-hooah/`](./editors/vscode-hooah).
- **Looping backwards over long text with invalid UTF-8 in it is slow.** Backward steps are exact only for valid text.
- **Some value copies.** `x = f(.., x, ..)`, `r = f(x); x = r.x` and `out = b` (when `b` is not read again) move the value; a call that also reads `r`, or a second name that is still read (`out = b`, then `b.n`), still copies. Calls are not the cost: 20M small calls took under 0.5 s with Int, record, Text or list arguments (measured 2026-12-22).
- **UI platform limits.** Real windows compose text through an input method on Windows only. `drop:` events come from the main window only. Linux `u.screens()` lists each monitor only where libXinerama is installed, and one screen otherwise. Under `ui.fake` `u.open` answers `false` (it opens no window).
- **`client.public_only()` does not work on Windows yet,** and nowhere through a proxy.
- **Windows `net.connect` local refusal latency.** Winsock takes ~2 s to report `net.Unreachable` on a refused local TCP connection.

</details>

## Models

The compiler works on its own. Frontier models can write Hooah directly using the field manual ([`docs/FM.md`](./docs/FM.md)) and the agent tools above; for running offline, the fine-tuned small open models below also need the field manual in the prompt and run in Ollama (`ollama run hf.co/<repo>`):

- [Hooah-Qwen3.5-4B](https://huggingface.co/Sirgijoe/Hooah-Qwen3.5-4B)
- [Hooah-Qwen3.5-9B](https://huggingface.co/Sirgijoe/Hooah-Qwen3.5-9B)

> **Beta, and older than the current compiler:** both models were trained on an earlier version of the language and its tools, and they are being retrained on the frozen language. On the 104-task Val-104 benchmark they passed about 40 (4B) and 44 (9B) of 100 tasks after one repair round, and results at this size are only accurate to about plus or minus 10 points. They do not know the newer commands (`context`, `impact`, `patch`, plain-text batch patches). Details are in the [ledger](./docs/BENCHMARK-LEDGER.md).

**Why Qwen, and training your own:** Qwen3.5 is the base because it scored best of the bases tried so far; the ledger also lists a Gemma 4 12B run (39), and differences this small are within the noise noted above. The training and scoring scripts are in [`training/`](./training), so you can train a model on any base you prefer. The training data itself (`training/data`) is gitignored and is not in the repository.

## How it is verified

- More than 2,900 fixtures (2,980 in `compiler/tests/MANIFEST.txt`) run on Windows, Linux and macOS on every push, beside the test suites in `compiler/tests/`.
- The compiler must reproduce its own C output byte for byte before a change is accepted.
- On Linux, the C runtime and a sample of the test programs are built with AddressSanitizer and UndefinedBehaviorSanitizer, and several plugin test suites add memory checks of their own.
- Generated programs are compared across both code generators and across C compilers.
- Measured results, including the ones that were withdrawn, are kept in [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md).

## What's in here

| Folder | What it is |
|---|---|
| `compiler/` | The self-hosting compiler (`src/`), the C11 runtime (`runtime/`), the locked surface spec (`SPEC.md`) and its tests |
| `compiler/bootstrap/` | The compiler's own C output (`hua.c`), the seed it is built from on every system |
| `examples/` | Example programs: `apps/`, `reference/` and `benchmarks/` |
| `plugins/` | Optional native plugins (sqlite, tls, image, audio, mysql, redis and more), each pinned by hash and checked for the system calls it may use |
| `tools/` | Test, proof and verification scripts and the benchmark helpers |
| `docs/` | Field manual, agent workflow and the benchmark ledger |
| `editors/` | Syntax highlighting, a VS Code extension and setup files for coding agents |
| `training/` | Fine-tuning, evaluation and cloud-GPU scripts used to train models to write Hooah, with engineering notes |

> **About the language box:** it is drawn by hand because GitHub does not recognize Hooah yet; its database only adds a language once the `.hua` extension is in wide public use. The numbers count the language, the compiler and the runtime (source bytes, leaving out the generated C seed). The training and benchmark scripts under `training/` are testing tools, not part of Hooah, so they are not counted.

## Read more

- [`docs/FM.md`](./docs/FM.md): the field manual, the current rules in short form
- [`compiler/SPEC.md`](./compiler/SPEC.md): the language surface
- [`docs/BENCHMARK-LEDGER.md`](./docs/BENCHMARK-LEDGER.md): the measured results, as they were recorded
- [`CHANGELOG.md`](./CHANGELOG.md): what changed
- [`SECURITY.md`](./SECURITY.md): reporting a vulnerability, and the security model
- [`CONTRIBUTING.md`](./CONTRIBUTING.md): building, required checks and tests

## AI assistance
Hooah is built by Joseph Learn, who set the goal, directs the work, reviews every commit and is the author of record. AI tools did a large share of the writing, and this is what each did:

- **Claude (Anthropic)** contributed to the compiler, the plugins and the tests, designed and audited the agent tools (`outline`, `context`, `impact`), and built the benchmark harness.
- **Gemini (Google)**, working in Antigravity, built much of the agent tooling (`patch`, the boundary fuzzer, the MCP server, the short field manual), fixed the bugs the audits found, and ran the Windows and Linux verification.
- **joe-ai**, a locally run model, drafts text.
- **Codex (OpenAI)** and **Grok (xAI)** also helped earlier in the project.

## License

Apache License 2.0. See [`LICENSE`](./LICENSE) and [`NOTICE`](./NOTICE).

<p align="center">
  <sub>Made by Joe, free and open source. More at <a href="https://sirgijoe.com">sirgijoe.com</a></sub>
</p>
