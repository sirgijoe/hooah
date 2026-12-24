# Hooah Agent & Frontier Workflow Guide

Use the compiler-as-API tools instead of reading full `.hua` files or the full 41 KB manual:

1. **Cold start / new files:**
   - `hua fm --brief` (~2.0 KB) for core syntax & high-frequency traps.
   - `hua fm --topic fs,json,http,flags` for requested stdlib/plugin docs + `core_brief`.
2. **Navigate a project:**
   - `hua outline <entry.hua> --project` — signatures across all project modules (omits `>>` tests; ~20× smaller than raw source). It lists what is written; it does not type-check (`hua check` does).
   - `hua context --project <entry.hua>` — the whole small project in one call: the raw source of every module the entry reaches through `use` when all of it is under 4 KB, else the outline above.
   - `hua impact <entry.hua> <symbol>` — every definition and cross-module reference site in one call, as `<relative path>:<line>` (`models.hua:8`). A record field is not tracked: `NOT TRACKED: qty is a field of Item; field uses are not tracked`. If a file was skipped or cut (over 1 MB, does not parse, project limits) the FIRST line is `INCOMPLETE: <n> file(s) skipped (<names>)`: the answer may miss uses.
3. **Edit a rule, type, or multi-file refactor in one shot:**
   - `hua context <file.hua> <rule_name> --no-core [--entry <app.hua>]` — file `use` imports, target rule source, referenced types/consts (with values), callee/caller signatures (across modules when `--entry` is set), the `>>` tests that name the rule (`=== tests ===`, at most 12 lines, `(+N more)`), and slim FM + referenced plugin docs. A skipped or cut file in the project makes the first line `INCOMPLETE: ...` (exit 3), as for `impact`.
   - `hua patch <file.hua> <target> (--stdin | --body-file <path> | --remove) [--add] [--no-test] [--no-fuzz] [--strict] [--allow-slow] [--entry <app.hua>]` — replaces/adds/removes a `rule`, `data`, `choice`, `const`, or `use` import atomically. Formats, type-checks across the bundle, runs tests + signature boundary fuzzing + **differential boundary diff** (a sample of boundary inputs old vs. new on pure rules: "no change on N sampled boundary inputs" is evidence, not a proof), and commits only if green (leaves the file untouched on any error, with offending line + inline syntax hint).
   - Without `--entry`, the other files of the folder that use the patched name are checked too; if one would stop checking, the patch is refused naming that file and line (change both with `--batch`, or pass `--entry <app.hua>`).
   - Fuzz faults (`xs[i]`, `a div b` a rule leaves to its caller) are **WARN** by default: the input and fault are printed and the patch still commits when the `>>` tests and the check pass. `--strict` makes them FAIL. `--no-fuzz` skips the fuzz and the differential diff but keeps the `>>` tests. A loop that never ends (step or time limit, R815) always FAILs (unless `--allow-slow` applies).
   - Target `tests:<rule>` replaces every `>>` line that names the rule, anywhere in the module (below the rule too), with the `>>` lines of the body (an error if the body has none, unless `--remove`). `--remove` deletes the named rule/data/choice/const (with its `//` and attached `>>` lines); with `tests:<rule>` it deletes that rule's tests only. Signature change in single edits: `tests:r --remove`, then `r`, then `tests:r`; or one batch.
   - `--allow-slow` (or `HUA_FUZZ_ALLOW_SLOW=1`; MCP `allow_slow: true`; also `hua test --fuzz <file> --allow-slow`): a correct but slow recursive rule (naive `fib`) that only hits the fuzz step limit (R815) is a WARN instead of a FAIL. Loops that never end, overflows and every other fault still FAIL.
   - `hua patch [<default.hua>] --batch <plan.json|plan.txt> [--entry <app.hua>] [--no-test] [--no-fuzz] [--strict]` — applies an atomic multi-item / multi-file batch so signature and `data`/`choice` refactors check and commit together without deadlocking. JSON: `{"edits":[{"file?":"...","target":"...","body":"...","add?":false,"remove?":false}]}` (`target` may be `tests:<rule>`). Plain text (chosen when the first character is not `{`): sections `=== <file> <target> [--add] [--remove]` followed by the body verbatim up to the next `===` line or the end. A relative `file` resolves against the entry's folder (the default file's, else the plan's), not the cwd. Broken JSON reports line and column.
4. **MCP Server & Rule-Scoped Runner:**
   - Run `hua mcp` (native Hooah MCP server exposing `hua_outline`, `hua_context`, `hua_impact`, `hua_fm`, `hua_patch` [single & batch], `hua_test`, `hua_check`, `hua_diagnose`, `hua_rename`, `hua_search`, `hua_deps`, `hua_slice`, `hua_status`, `hua_new`).
   - One argument name per concept in every tool: `file` (a .hua file), `name` (the rule/type/symbol targeted; for `hua_patch` also `tests:<rule>`), `entry` (the app file), `body` (the new text). The old keys `rule_name`, `target` (single `hua_patch`; batch `edits[].target`) and `symbol` (`hua_impact`) still work and add a `deprecated` note to the reply. `hua_context` also takes `project: true` (`hua context --project`). `hua_fm` takes `list: true` (`hua fm --list`); `topics` always includes the core brief (`brief: false` with `topics`, or `file` with `topics`, is an error). `hua_test` takes `verbose: true` (`-v`), `fuzz`, `allow_slow`. `hua_patch` takes `add`, `remove`, `no_test`, `no_fuzz`, `strict`, `allow_slow`, `allow_fewer_tests`, `edits` (relative `edits[].file` paths resolve against `entry`'s folder). The server echoes the client's `protocolVersion` when it is one of 2024-11-05, 2025-03-26, 2025-06-18, else answers the newest.
   - **Root confinement:** `hua mcp` confines all reads and writes to `--root` / `HUA_MCP_ROOT` (defaulting to `cwd`) and refuses compiler/plugin self-patching (even when rooted at the repo root; pass `--allow-self-patch` to override). This holds for every file a tool goes on to touch, not only the one named: links are resolved, and a file whose module root (the nearest `hua.toml` at or above it) lies above `--root` is refused by every tool except `hua_search` and `hua_fm`, because its project includes files outside; start the server with `--root` at the module root. Hooah's own manual and shipped plugins are still read. Standalone CLI `hua patch` keeps root confinement opt-in via `--root <dir>` or `HUA_PATCH_ROOT=<dir>` (using native `files.realpath` on POSIX and Windows, resolving symlinks and junctions).

## Exit codes (every command, `hua.sh` and `hua.ps1` too)

| code | meaning |
| --- | --- |
| 0 | ok |
| 1 | failed or refused: your code does not check or a test fails, a file cannot be read, the input is refused (`impact` needs a `.hua` entry), unknown `fm --topic` |
| 2 | usage error: missing or wrong arguments, an unknown flag, an unknown command |
| 3 | `impact` / `context`: AMBIGUOUS name, unknown symbol (`no definitions or references found`), a record field (`NOT TRACKED`), or an INCOMPLETE answer |

`hua run` exits with the program's own code, so read a code from `run` as the program's, not as this table. `hua test` stops any single `>>` example that takes longer than `HUA_TEST_TIMEOUT` seconds (default 30, 0 = none) with the code of `timeout`, 124.

## Quiet output

- `hua test` prints failing examples and one summary line (`9 examples: 9 passed, 0 failed`); `hua test file.hua -v` (or `HUA_VERBOSE=1`) adds a `PASS` line per example and the build line on stderr. `hua patch` output is unchanged.
- `hua run` prints only the program's output; `hua run file.hua -v` shows the build line (`compiled ... -> ...`) on stderr. `-v` may stand in any position before `--`; anything after `--` goes to the program.
- `hua fm --list` prints the topic names with sizes (one per line); `hua fm --topic nosuch` exits 1 and names the valid topics on stderr.
