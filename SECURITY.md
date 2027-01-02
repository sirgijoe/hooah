# Security Policy

## Supported Versions

Security fixes go to the `main` branch. No release has been published yet, so there is no older version to support.

## Reporting a Vulnerability

Please do not open public issues for security vulnerabilities. Report them privately to the repository maintainer with:

- A minimal reproduction (`.hua` file or plugin directory)
- The exact `hua --version` and commit hash (`git rev-parse HEAD`)
- Operating system and C compiler version

## Security Model Overview

- **Capabilities:** Standard I/O, filesystem, network, HTTP, process, environment, and keyring access are passed explicitly via capabilities (`sys.files`, `sys.net`, `sys.proc`, etc.).
- **Narrowing a capability:** `files.within(dir)` and `files.read_only(dir)` limit file access to a folder, `runner.with_only_env(vars)` gives a child program only the variables named, and `client.public_only()` refuses HTTP hops to addresses that are not public (not through a proxy, and not yet on Windows).
- **Randomness:** keys and tokens come from `rng.secret_bytes` and `rng.secret_int`, which take the system's randomness and fault on a fake; `hua check` warns when `main` can reach `rand.fake`.
- **Terminal output:** text printed to a terminal shows control and direction characters as `\u{..}`; `out.write_bytes` is raw.
- **Native Plugin Pinning & Trust:**
  - Shipped plugins are verified against `plugins/CHECKED.json`.
  - Project-local native plugins require explicit user trust via `hua trust <folder>` (stored outside the project).
  - Every native plugin file under `include` and source folders must be pinned in `plugin.json` (`hua pin <folder>`).
  - Each capability a plugin is handed has a word in its `needs`, and the symbols its C code uses are checked against that list: C that asks the system for random bytes needs `random`. `hua trust` names what a plugin asks for.
  - Native plugins are compiled from an isolated staging folder containing only pinned files; `#include` paths with `..` or absolute paths are rejected, nesting depth above 16 is rejected, and project plugins cannot shadow dependencies of shipped plugins.
- **Vendored code:** the C libraries inside native plugins are listed in [`NOTICE`](./NOTICE), each with a `vendor/SOURCE.txt` that says where it came from and what was changed. Several were taken from PyPI source archives and have not been compared with their upstream repositories; those files say so.
- **Windows Launcher:** Use the native `hua.exe` launcher (built from `tools/hua_launcher.c`) or `hua.ps1` directly rather than `hua.cmd` when passing untrusted arguments.
