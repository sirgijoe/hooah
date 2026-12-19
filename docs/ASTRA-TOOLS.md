# Hooah agent tools

Run from the repository root on Linux or WSL with Python 3.10+, patch, a C compiler and the existing sh bootstrap.sh build. The opt-in entry point is ./hua. Ordinary commands delegate to hua.sh verbatim. The Windows hua.cmd driver sends new commands to the WSL build and leaves ordinary commands on the native path. Use local WSL paths in the IDE and start ./hua lsp directly inside WSL. The Windows bridge assumes a drive mounted under /mnt and preserves application arguments after --. A build through that bridge targets Linux unless a different compiler is explicitly selected.

## Diagnose and repair

~~~sh
./hua check --json --explain compiler/tests/astra/invalid.hua
./hua repair compiler/tests/astra/invalid.hua
./hua fix compiler/tests/astra/invalid.hua --stdout
./hua test compiler/tests/astra/program.hua --json
./hua lint compiler/tests/astra/program.hua --json
./hua check compiler/tests/astra/program.hua --strict-labels
~~~

Check and repair return 1 for rejected input. The checker runs the existing compiler in test emission mode, without executing examples. Diagnostics retain the compiler text and use one-based lines and columns. When the compiler only gives a line, the default column is one. An edit uses zero-based character offsets on that line with an exclusive end. Fix prints a full replacement only if one edit checked in a temporary project. It never writes the original. H101 and H102 cover each/in and .trim(). H103–H107 cover closures, numeric types, wrappers, type expectations and lambdas. Other errors retain H100. Derived categories are heuristics, not a stable compiler ABI. Compiler follow-on errors remain visible.

Strict labels are an opt-in lint. L100 reports no examples. L101–L103 request purpose, an example calling the rule, and both outcomes for a fallible rule. Public helpers are checked, excluding main and private rules. An attached // exempt: reason is reported separately, and zero examples still fails. L104–L106 and P101–P102 are advisory. The scanner sees one-line declarations and one-line assertions. Mentioning a rule is weaker evidence than running it. Use test --coverage to see which rule entries executed. An attached assertion need not cover all paths.

## Inventory and policy

~~~sh
./hua permissions app.hua --json
./hua permissions app.hua --deny network --deny proc
./hua inspect app.hua --json
./hua inspect app.hua --verify
./hua doc app.hua
./hua run app.hua --policy policy.json
~~~

An example policy file is `{"allow":["out","clock"],"deny":["network","proc"]}`. Names include out, in, clock, files, files.read, http, net, env, proc, ui, random, model, dialogs and signals. A policy allow list defaults to deny for unlisted grants. A narrower deny can reject the broader grant. Inspect --verify actually runs tests. A policy check is static lint before execution, **not a sandbox**. A changed file, an unrecognized access path, dynamic behavior or native code can invalidate a lexical report. Declared handles, unused declarations and fake capability parameters can overstate access. Native plugins discovered by the inventory are refused in policy mode. Grant evidence includes file and line. Plugin manifest records use line 1 as a file reference. Do not use the report as authorization to run untrusted code.

## Context and editor

~~~sh
./hua fm app.hua --dependencies --budget 2048 --stats
./hua fm app.hua --level signatures
./hua fm app.hua --level examples
./hua fm app.hua --traps --brief
./hua affected app.hua calculate --verify
./hua lsp
~~~

The budget caps UTF-8 **bytes**, a conservative proxy for byte-based tokenizer input. Stats go to stderr. Selection retains whole lines, so a small budget may omit a needed line. Levels expose project signatures and assertions. Full FM topics still come from the compiler. Dependencies follows local use statements and adds failure-handling guidance for common dependencies. The affected command conservatively includes transitive local callers. It runs the entire entry for imported projects or uncertain assertion counts. No source file is modified.

The language server speaks Content-Length framed JSON-RPC over stdio. Configure a local file workspace with full buffer synchronization. It checks a scratch overlay, including named local imports. Hover gives signature, comment, example count and diagnostic status. Completion and navigation are document-local. Rename only previews edits for direct, unambiguous local calls after rechecking the edited buffer. Cross-module references, field resolution, method catalogs, project-wide rename and executing tests from hover are outside this version. The server never runs application code to service diagnostics.

## Run and observe

~~~sh
./hua run app.hua --trace --rule calculate --json
./hua run app.hua --stack
./hua run app.hua --trace --failures
./hua profile app.hua --json
./hua debug app.hua --rule calculate
./hua test app.hua --coverage --json
./hua compare app.hua
./hua property predicates.hua prop_name --seed 42 --cases 32
~~~

Trace and profile events go to stderr, optionally as JSON lines. Program stdout is preserved. The runtime uses rule entry lines from the existing generator. Profiling counts inclusive CPU time and allocator calls including nested work. Aborted calls do not accrue completed-call CPU costs. The debugger stops on matching rule entries. Type stack, continue or quit. It shares stdin with the program. No arguments or local values are collected. --stack reports up to 64 frames on ordinary faults. Coverage is rule-entry coverage. Observed programs can print lookalike stderr lines. The observer uses host cc with a distinct cache key.

Compare executes tests twice, so use deterministic fakes for I/O. A property is a named Bool rule with Int, Float, Text, Bool or [Int] parameters. The runner checks existing tests, generates boundary and seeded cases, isolates a failure and tries smaller inputs. Replay the printed >> assertion before accepting it. The shrinker is bounded and need not find a global minimum. A property failure is evidence about the tested relation, not a proof about all inputs.

## Build, distribution and measurement

~~~sh
./hua identity
./hua parity
./hua compile app.hua -o build/app
./hua compile app.hua --lean -o build/app-small
./hua compile app.hua --unicode-case -o build/app-unicode
./hua compile app.hua --cc gcc --target x86_64-linux-gnu -o build/app-target
./hua lock app.hua -o app.lock
./hua lock app.hua -o app.lock --verify
./hua package app.hua -o app.zip
./hua repro app.hua
./hua bench app.hua --repeat 5
./hua score attempts.jsonl
./hua library
./hua applications --verify
python3 tools/astra/measure.py
~~~

Compile caches the selected binary with a sidecar containing input and toolchain fingerprints. It checks binary content before reuse. Use an isolated output per toolchain. This is not a hermetic build cache. Lock follows explicit sibling imports, declared plugin files and plugin requirements. It cannot describe system libraries or implicit runtime dependencies. Package runs tests and includes an executable and manifest. It does not ship arbitrary user files or shared libraries. Repro compares two native builds. Cross compilation requires a working GCC-style compiler with its target libraries. Only the host target was exercised. Lean uses ELF section garbage collection. The case table is generated by tools/astra/case_table.py using the recorded Unicode version and one-code-point upper/lower results. Length-changing forms are left alone.

Score accepts one JSON object per attempt with language, task, model, seed, attempt (one-based), context, generated, ms, review_ms (nonnegative integers), accepted and correct (booleans). Each row counts newly billed context and output. Use matched tasks, languages, model versions and seeds. Include all failed attempts, never supply expected answers in prompts, and keep held-out evaluation with Joseph. Group metrics count accepted wrong answers separately. A missing or duplicate attempt is an error. No external model API is called. Bench measures wall time including startup with stdin closed. Applications uses existing reference programs and their fake-backed tests. Measure prints bytes, not tokens.

## Grammar trials

Use ./hua trial NAME show FILE to inspect lowered Hooah or replace show with check, test or run. Each request applies a single additive patch to a scratch directory under Python's temp root. Installing one persistently uses `git apply patches/astra/NAME.patch` and reversing just it uses `git apply -R patches/astra/NAME.patch`. Only the named trial is active. No patch changes existing grammar files. These are opt-in front-end experiments supporting a single edited entry and ordinary unchanged imports. The compiler still checks emitted Hooah, and diagnostics can refer to lowered line numbers.

| Patch | Experiment | Limit |
|---|---|---|
| contracts | Put requires and ensures lines first in a scalar rule returning fails Text. Refer to result in postconditions. | Emits a failure-returning wrapper. Preconditions and postconditions run on calls. No formal prover or automatic contract input synthesis. |
| domain | type UserId Int, construct UserId(3) and read .value | Distinct records over primitive types, with record representation. |
| property | property reflexive(n Int) followed by a Bool body and end | Test runs generated cases. Check only validates the lowered Bool rule. |
| static | static_assert LIMIT * 2 == 16 | Earlier integer literals, signed Int arithmetic +, - and *, and a single comparison. Unsupported syntax rejected. |
| generic | rule same<T>(x T) T and explicit same<Int>(3) | One scalar type parameter and explicit local specialization. |
| policy | A permissions block with allow and deny lines, then end | Default deny against the advisory lexical capability report. No runtime isolation. |

See compiler/tests/astra/grammar.py for complete executable positive and negative examples. No trial changes files supplied to it. As with the ordinary launcher, test, run and build may execute trusted project or plugin code.
