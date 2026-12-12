# Compiler and runtime work

Source: `compiler\src` (self-hosted `.hua`), runtime `compiler\runtime`, tests `compiler\tests`.

Rebuild (from the repo root):
- `compiler\rebuild.cmd` builds gen1 and gen2 and compares hashes (the fixpoint). Alone it leaves `bin\hua.exe` stale.
- `compiler\rebuild.cmd -Install` also copies the new compiler over `bin\hua.exe`. Use this so `hua.cmd` uses it.
- After a code-generator change on Windows, rebuild twice: build, install, build again.
- Fixpoint failure prints "Fixpoint mismatch": the change is not done.

Manifest: `compiler\tests\MANIFEST.txt` classifies every `.hua` under `compiler\tests` as `pass` (hua test succeeds), `reject` (hua check fails with a message, no crash) or `probe` (hua check succeeds). A new test file must be added there or the run fails.
- Run: `powershell -NoProfile -ExecutionPolicy Bypass -File tools\run_manifest.ps1`. Read only the last line and `FAIL` lines.
- Must-reject programs go in `compiler\tests\miscompile-tests`.

Done means all of:
1. Fixpoint holds (stage2 equals stage3).
2. Every `compiler\tests` file and app suite passes.
3. ASan/LSan clean (Linux).
4. A test that failed before and passes now sits beside the fix.
Record benchmark results in `docs\BENCHMARK-LEDGER.md` with the compiler hash.
