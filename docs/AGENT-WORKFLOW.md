# Hooah agent workflow

Read less: use these commands instead of whole `.hua` files or the whole manual. `hua help` lists every command and flag.

## Read
- `hua fm --brief`, then `hua fm --list` and `hua fm --topic <names>`.
- `hua outline <entry.hua> --project`: signatures only; it does not type-check.
- `hua context <file.hua> <rule> --no-core [--entry <app.hua>]`: one rule, what it touches and its tests.
- `hua impact <entry.hua> <name>`: definitions and uses (record fields are not tracked). An `INCOMPLETE` first line means uses may be missing.
- Also `slice`, `search`, `deps`, `status`.

## Change
- `hua patch <file.hua> <target> --stdin` (`--add`, `--remove`): replaces a `rule`, `data`, `choice`, `const` or `use`, checks and tests it, and leaves the file untouched on failure. Target `tests:<rule>` replaces that rule's `>>` lines.
- Changes that must land together: `hua patch --batch <plan>`, sections `=== <file> <target> [--add] [--remove]` followed by the new text.
- `hua rename <file> <old> <new>` renames across the project.
- Fuzz faults only warn unless `--strict`. A passing differential check is evidence, not proof.

## Check
- `hua check <file>`, `hua test <file|folder>` (`-v` lists passes). `test` skips files with no `>>` lines, so `check` those.

## MCP server
`hua mcp` offers the same tools as `hua_*`. It reads and writes only inside `--root` (default: the current folder) and refuses to patch the compiler or plugins without `--allow-self-patch`. Standalone `hua patch` is confined only with `--root <dir>`.

## Exit codes
0 ok; 1 failed or refused; 2 usage error; 3 `impact`/`context` answer is ambiguous, unknown, not tracked or incomplete; 124 an example ran out of time in `hua test`. `hua run` returns the program's own code.
