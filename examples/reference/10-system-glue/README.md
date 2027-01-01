# 10 System glue (backup tool)

A command-line backup and verify tool, written entirely in Hooah.

Proves these capabilities work together:
- `fs` with `Bytes` (`list`, `read_bytes`, `write_bytes`, `make_dir`, `exists`, `remove`; tests use `fs.fake` seeded with Bytes)
- `gzip.pack` / `gzip.unpack` (damaged archives are `gzip.Error`, reported, not crashes) and `hash.sha256` over Bytes
- `proc` (`runner.run_shell("git rev-parse --short HEAD")`, fake in tests; "unknown" when git is missing), `sys.env`, `time` (`fake_clock`, `time.iso`)
- `json.emit_pretty` / `json.parse<Manifest>` for the manifest, and the `flags` plugin for `--dry-run` and the command line

Run: `./hua.sh run examples/reference/10-system-glue/backup.hua -- backup <src folder> <dst folder>` then `-- verify <dst folder>`
Test: `./hua.sh test examples/reference/10-system-glue/backup.hua`

Gaps: `.zip` archives (`files.zip`, `unzip`) had no fake when this was written, so they are not used here (gzip per file instead); they work on a fake disk now (`compiler/tests/fake_zip.hua`).
The host name path is not tested through `env.fake` (added later); the host is a parameter of `backup` instead.
