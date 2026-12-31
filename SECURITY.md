# Security Policy

## Supported Versions

Security fixes target the `main` branch and the current `3.0.x` release line.

## Reporting a Vulnerability

Please do not open public issues for security vulnerabilities. Report them privately to the repository maintainer with:

- A minimal reproduction (`.hua` file or plugin directory)
- The exact `hua --version` and commit hash (`git rev-parse HEAD`)
- Operating system and C compiler version

## Security Model Overview

- **Capabilities:** Standard I/O, filesystem, network, HTTP, process, environment, and keyring access are passed explicitly via capabilities (`sys.files`, `sys.net`, `sys.proc`, etc.).
- **Native Plugin Pinning & Trust:**
  - Shipped plugins are verified against `plugins/CHECKED.json`.
  - Project-local native plugins require explicit user trust via `hua trust <folder>` (stored outside the project).
  - Every native plugin file under `include` and source folders must be pinned in `plugin.json` (`hua pin <folder>`).
  - Native plugins are compiled from an isolated staging folder containing only pinned files; `#include` paths with `..` or absolute paths are rejected, nesting depth above 16 is rejected, and project plugins cannot shadow dependencies of shipped plugins.
- **Windows Launcher:** Use the native `hua.exe` launcher (built from `tools/hua_launcher.c`) or `hua.ps1` directly rather than `hua.cmd` when passing untrusted arguments.
