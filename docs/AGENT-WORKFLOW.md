# Hooah Agent & Frontier Workflow Guide

Use the compiler-as-API tools instead of reading full `.hua` files or the full 41 KB manual:

1. **Cold start / new files:**
   - `hua fm --brief` (~2.0 KB) for core syntax & high-frequency traps.
   - `hua fm --topic fs,json,http,flags` for requested stdlib/plugin docs + `core_brief`.
2. **Navigate a project:**
   - `hua outline <entry.hua> --project` — compiler-verified signatures across all project modules (omits `>>` tests; ~20× smaller than raw source).
   - `hua impact <entry.hua> <symbol>` — every definition and cross-module reference site in one call. Exit codes: 0 ok (also for an unknown name, which prints a "no definitions or references found" line), 1 usage error or refused input (the entry must be a .hua file), 2 AMBIGUOUS name (several modules declare it).
3. **Edit a rule, type, or multi-file refactor in one shot:**
   - `hua context <file.hua> <rule_name> --no-core [--entry <app.hua>]` — file `use` imports, target rule source, referenced types/consts (with values), callee/caller signatures (across modules when `--entry` is set), and slim FM + referenced plugin docs.
   - `hua patch <file.hua> <target> (--stdin | --body-file <path>) [--add] [--no-test] [--allow-slow] [--entry <app.hua>]` — replaces/adds a `rule`, `data`, `choice`, `const`, or `use` import atomically. Formats, type-checks across the bundle, runs tests + signature boundary fuzzing + **differential boundary diff** (comparing old vs. new behavior on pure rules), and commits only if green (leaves the file untouched on any error, with offending line + inline syntax hint).
   - `--allow-slow` (or `HUA_FUZZ_ALLOW_SLOW=1`; MCP `allow_slow: true`; also `hua test --fuzz <file> --allow-slow`): a correct but slow recursive rule (naive `fib`) that only hits the fuzz step limit (R815) is a WARN instead of a FAIL. Loops that never end, overflows and every other fault still FAIL.
   - `hua patch [<default.hua>] --batch <plan.json> [--entry <app.hua>] [--no-test]` — applies an atomic multi-item / multi-file batch (`{"edits":[{"file?":"...","target":"...","body":"...","add?":false}]}`) so signature and `data`/`choice` refactors check and commit together without deadlocking.
4. **MCP Server & Rule-Scoped Runner:**
   - Run `python3 tools/hua_mcp/server.py` (direct-binary 6-tool MCP server exposing `hua_outline`, `hua_context`, `hua_impact`, `hua_fm`, `hua_patch` [single & batch], and `hua_test`).
   - Standalone rule-scoped runner: `python3 tools/hua_edit/hua_edit.py edit <file.hua> <rule> --task "..."` (pass `--log <path.jsonl>` or `HUA_LOG_TRAJECTORIES=1` to record verified trajectories).
   - **Root confinement:** `tools/hua_mcp/server.py` confines all reads and writes to `--root` / `HUA_MCP_ROOT` (defaulting to `cwd`) and refuses compiler/plugin self-patching. Standalone CLI `hua patch` keeps root confinement opt-in via `--root <dir>` or `HUA_PATCH_ROOT=<dir>` (using realpath resolution on both sides).
