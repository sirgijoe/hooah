# Open Items

Single consolidated list of remaining open items from `docs/KNOWN-BUGS.md`, `docs/UI-STATUS.md`, and `UNTESTED-WIN` / `UNTESTED-MAC` markers in the codebase, each with a proposed outcome.

## 1. Optimization & Language-Design Open Items
- **General liveness-based `move` in `codegen.hua`**: `x = rule(.., x, ..)` moves `x` (`hua_move`/`hua_adopt`), and `parser.hua` flushes per top-level rule (`3,491 -> 1,015 ms` on `main.hua`). `r = f(x); x = r.x` now releases the old `r` before the call; a call that also reads `r`, or a second name for the record, still copies.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits); revisit general liveness-based moves only if real workloads bottleneck on it.
- **Call-order hoisting** (`docs/KNOWN-BUGS.md`, Limits): ~6% overhead in ordinary loops (not re-measured since 2026-12-12), and a list is copied when passed and popped in one expression.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits and `KNOWN-BUGS.md`).
- **Closed: `.or(default)` is lazy** on an Option and on a Result (`compiler/tests/lazy_or`): the default is evaluated only when the value is `Absent` or failed.

- **Test time limit (cold review 2, A1):** `HUA_TEST_TIMEOUT` stays 30 s; the review suggested 10 s, but two plugin examples take over 3 s and Joe v2 has examples of 15 s.
  - **Proposed outcome:** Revisit after the slow Joe v2 `calcpage` examples are split.

## 2. Windows Verification Status (`tools/run_winsuites.ps1`)
- **Verified in `tools/run_winsuites.ps1` (29 suites):** `fs_copy_win`, `fs_unzip_win`, `fs_err_win`, `proc_env_win`, `proc_rw_win`, `net_win`, `http_win`, `signal_win`, `stack_limit_win`, `diag_flags_win`, `native_plugin_win` (`nativedemo`, `sqlite`, `tools/plugin_audit.ps1`), `toolchain_win` (`toolchain status`, `HUA_CC=msvc`), `cold2`, and `junction_win`.
- **Verified on demand (outside `run_winsuites.ps1`):** bundled `zig cc` (`0.17.1`) download/SHA-256/unpack/compile on Windows (`rtcache` behaviour check passed with `zig cc`), and `zig` variants (`boxed-zig-O2`, `typed-zig-O2`) of `tools/proof/nine_build.sh` (`10/10`, `0 disagree`). No open `UNTESTED-WIN` items remain.

## 3. `UNTESTED-MAC` (macOS hardware not yet run)
- **Full MacBook verification** (`STATE.md`): `sh bootstrap.sh; sh tools/gate -j 2` has not run on real macOS hardware (CI `macos-latest` runs `bootstrap.sh`, `test_hua_sh.sh`, `mcp_parity`, and `run_manifest.sh`).
  - **Proposed outcome:** Run full `tools/gate -j 2` on real macOS hardware before 3.0 release and clear `UNTESTED-MAC`.
- **Cocoa UI layer** (`hua_rt.c:9086`, `docs/UI-STATUS.md`): AppKit/CoreGraphics windowing (`open`, `step`, `draw_text`, `draw_image`, `place`, `screens`, `clip_set`/`clip_get`, `win_open`, `win_close`, `target`).
  - **Proposed outcome:** Run a real-window Cocoa UI smoke test on real macOS hardware before 3.0 release and clear `UNTESTED-MAC`.
- **Runtime POSIX-on-macOS paths:**
  - `sys.http` TLS/HTTP client (`docs/FM.md#L202`), `sys.net` `SO_NOSIGPIPE` (`hua_rt.c:10732`), `sys.proc` streaming pipes (`hua_rt.c:10290`), `files.copy` (`hua_rt.c:13054`), `pthread_get_stackaddr_np` (`hua_rt.c:248`), and `libSystem` / `mach-o/dyld.h` paths (`hua_rt.c:13343`). — **Proposed outcome:** Verify remaining POSIX-on-macOS paths on real macOS hardware before 3.0 release and clear `UNTESTED-MAC`.
  - Native plugin & `sqlite` plugin macOS linking (`docs/FM.md#L288,L291`) and bundled `zig cc` on macOS (`docs/FM.md#L282`). — **Proposed outcome:** Run `native_plugin`, `sqlite_plugin`, and `toolchain` tests on `macos-latest` CI / macOS hardware before 3.0 release and clear `UNTESTED-MAC`.

## 4. Known UI Platform Gaps (`docs/UI-STATUS.md`)
- No `drop:` events on Linux/macOS (`docs/FM.md#L253`).
  - **Proposed outcome:** Accept as a 3.0 platform limit (documented in `README.md` limits).
- Linux `u.screens()` returns 1 screen (`_NET_WORKAREA`) instead of multi-monitor work areas.
  - **Proposed outcome:** Accept as a 3.0 platform limit (documented in `README.md` limits).
