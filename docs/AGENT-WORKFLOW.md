# Hooah Agent & Frontier Workflow Guide

Use the compiler-as-API tools instead of reading full `.hua` files or the full 41 KB manual:

1. **Cold start / new files:**
   - `hua fm --brief` (~2.0 KB) for core syntax & high-frequency traps.
   - `hua fm --topic fs,json,http,flags` for requested stdlib/plugin docs + `core_brief`.
2. **Navigate a project:**
   - `hua outline <entry.hua> --project` — compiler-verified signatures across all project modules (omits `>>` tests; ~20× smaller than raw source).
   - `hua impact <entry.hua> <symbol>` — every definition and cross-module reference site in one call.
3. **Edit a rule in one shot:**
   - `hua context <file.hua> <rule_name> --no-core` — target rule source, referenced types, callee/caller signatures, and slim FM for that slice.
   - `hua patch <file.hua> <rule_name> (--stdin | --body-file <path>) [--add] [--no-test]` — formats, checks across the bundle, runs tests, and writes atomically only if green (leaves the file untouched on any error, with offending line + 2-line syntax hint).
4. **MCP Server:**
   - Run `python3 tools/hua_mcp/server.py` (exposes `hua_outline`, `hua_context`, `hua_impact`, `hua_patch`).
   - Standalone rule-scoped runner: `python3 tools/hua_edit/hua_edit.py edit <file.hua> <rule> --task "..."`.
