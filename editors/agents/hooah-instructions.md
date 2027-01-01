## Writing Hooah (.hua files)

Do not guess Hooah from Python or Rust habits. Ask the compiler:

- Before writing: `hua fm --brief`, then `hua fm --list` and `hua fm --topic <names>`.
- To read code: `hua outline <entry.hua> --project`, then `hua context <file.hua> <rule>`. Avoid reading whole files.
- To change one rule, type or constant: `hua patch <file.hua> <name> --stdin`. It checks and tests, and leaves the file untouched when that fails.
- After a change: `hua check <file>` and `hua test <file|folder>`. `test` skips files with no `>>` examples, so `check` those.
- Give every new rule `>>` examples.

Exit codes: 0 ok, 1 failed or refused, 2 usage error.
