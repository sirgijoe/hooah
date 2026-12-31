# Contributing to Hooah

## Building & Self-Hosting

After any change to `compiler/src/*.hua` or `compiler/runtime/*`:

- **Windows:** `.\compiler\rebuild.cmd -UpdateSeed -Install`
- **Linux / macOS:** `sh bootstrap.sh`

The build must reach a byte-for-byte fixpoint (`gen1.c == gen2.c == compiler/bootstrap/hua.c`).

## Required Checks Before Merging

Every pull request must pass the full gate on the exact commit:

- **Linux / macOS:** `sh tools/gate`
- **Windows:**
  - `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_winsuites.ps1`
  - `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1`
- **Formatting:** `hua fmt <file> --check` must pass on all `compiler/src/*.hua` files.
- **Size budgets:** `hua run tools/budget.hua -- --no-timing` must report `BUDGET: PASS`.
- **Sanitizers (Linux):** `sh tools/proof/sanitize.sh 12` (ASan + UBSan with pool disabled).

## Writing Tests

- Add a failing test before fixing a bug, and include 2–3 close variants of the bug class.
- Add standalone compiler fixtures to `compiler/tests/MANIFEST.txt`.
- Re-pin modified shipped plugins with `hua pin plugins/<name>` and update `plugins/CHECKED.json`.

## Scope & Style

- Keep diffs minimal and focused.
- Never silently swallow errors or weaken type checks.
- Do not commit temporary build outputs (`build/`).
