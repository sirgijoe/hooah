# Reference program 1: command-line file tool

`filetool ls|du|dupes|sync <folder> ...` : list files with sizes (filter by size or regex), size per extension,
find identical files by SHA-256, copy what is missing from one folder to another (`--dry-run` supported).

Proves a plain CLI can be written in Hooah alone. Capabilities and plugins used:
- `fs` (list, info, read_bytes, copy, make_dir, `read_only(dir)` to confine the read commands), `path`, `hash`, `regex`, `io`
- `flags` plugin (subcommands, typed flags, usage text)

Files: `filetool.hua` (program, exit code from `run`), `tests.hua` (every command on `fs.fake`).
Test: `./hua.sh test examples/reference/01-filetool/tests.hua`   Build: `./hua.sh build examples/reference/01-filetool/filetool.hua`
Also run once for real against a temp tree (ls/du/dupes/sync) while writing it.

Notes: `fs.Files` cannot be passed where `fs.Read` is wanted, so `run` takes `fs.Files` and hands each read
command `files.read_only(dir)`. `exists` is false for a folder, so `_ensure_folder` asks `info`.
No gaps: everything this program needs exists today.
