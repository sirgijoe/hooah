# Contributing to Hooah

## Building & Self-Hosting

After any change to `compiler/src/*.hua` or `compiler/runtime/*`:

- **Windows:** `.\compiler\rebuild.cmd -UpdateSeed -Install`
- **Linux / macOS:** `sh bootstrap.sh`

The compiler must reproduce its own C output byte for byte, and that output must be the committed seed, `compiler/bootstrap/hua.c`. `sh tools/gate` and CI fail when `build/bootstrap/gen2.c` differs from the seed.

## Required Checks Before Merging

Every pull request must pass the full gate on the exact commit:

- **Linux / macOS:** `sh tools/gate` (`-j N` for more at once). It runs the suites listed in `tools/suites.txt`, the fixtures of `compiler/tests/MANIFEST.txt`, the formatting check and the budgets.
- **Windows:**
  - `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_winsuites.ps1`
  - `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1`
- **Formatting:** `hua fmt <file> --check` must pass on all `compiler/src/*.hua` files.
- **Size budgets:** `hua run tools/budget.hua -- --no-timing` must report `BUDGET: PASS`. A limit in `tools/budgets.tsv` rises only in a commit of its own whose subject starts with `budget:`; otherwise trim.
- **Sanitizers (Linux):** `sh tools/proof/sanitize.sh 12` (ASan + UBSan with pool disabled).
- **All three systems at once:** `tools\prepush.ps1` tests a commit on Windows, on Linux through WSL and on a Mac over SSH. Its header says how to name the Mac and how to leave a system out.

## Writing Tests

- Add a failing test before fixing a bug, and include 2–3 close variants of the bug class.
- Add standalone compiler fixtures to `compiler/tests/MANIFEST.txt`, and a new suite (`compiler/tests/<name>/run.sh`) to `tools/suites.txt`.
- Re-pin modified shipped plugins with `hua pin plugins/<name>` and update `plugins/CHECKED.json`. A plugin's `FM-<name>.md` is pinned too, so a change to its manual needs this as well, and the manual has a size limit in `tools/budgets.tsv`.

## Scope & Style

- Keep diffs minimal and focused.
- Never silently swallow errors or weaken type checks.
- Do not commit temporary build outputs (`build/`).
