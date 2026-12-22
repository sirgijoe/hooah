# Open Items

Single consolidated list of remaining open items from `docs/KNOWN-BUGS.md`, `docs/UI-STATUS.md`, and `UNTESTED-WIN` / `UNTESTED-MAC` markers in the codebase, each with a proposed outcome.

## 1. Optimization & Language-Design Open Items
- **General liveness-based `move` in `codegen.hua`** (`docs/KNOWN-BUGS.md#L144`): `x = rule(.., x, ..)` moves `x` (`hua_move`/`hua_adopt`), and `parser.hua` flushes per top-level rule (`3,491 -> 1,015 ms` on `main.hua`). General `r = f(x); x = r.x` in user code still copies `x` because `r` keeps a reference alive.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits); revisit general liveness-based moves only if real workloads bottleneck on it.
- **Call-heavy loops & call-order hoisting** (`docs/KNOWN-BUGS.md#L145,L149`): 20M small rule calls (~5 s vs CPython ~4 s), ~6% call-order hoisting overhead, and copying a list when passed and popped in one expression.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits and `KNOWN-BUGS.md`).
- **Closed: `.or(default)` is lazy** on an Option and on a Result (`compiler/tests/lazy_or`): the default is evaluated only when the value is `Absent` or failed. `docs/KNOWN-BUGS.md` still says eager in two places.
- **146 `hooah_train_5.jsonl` rows** (`docs/KNOWN-BUGS.md#L112-L116`): `x = Nothing` placeholders later assigned in `when` arms and empty types after `.ok_or(..)?`/`.or_err(..)?` are rejected by `hua check` (dropped in `hooah_train_6.jsonl`).
  - **Proposed outcome:** Keep strict checker rejection; train on `hooah_train_6.jsonl` and future clean exports.

- **`tools/check_repo_hua.hua` on Windows:** run with no arguments it fails to start `bin/hua.exe` (relative path with forward slashes); `.\hua.cmd run tools\check_repo_hua.hua -- x "<full path>\bin\hua.exe"` passes.
  - **Proposed outcome:** Resolve the default path in the tool.
- **Test time limit (cold review 2, A1):** `HUA_TEST_TIMEOUT` stays 30 s; the review suggested 10 s, but two plugin examples take over 3 s and Joe v2 has examples of 15 s.
  - **Proposed outcome:** Revisit after the slow Joe v2 `calcpage` examples are split.

## 2. Windows Verification Status (`tools/run_winsuites.ps1`)
- **Verified in `tools/run_winsuites.ps1` (28 suites):** `fs_copy_win`, `fs_unzip_win`, `fs_err_win`, `proc_env_win`, `proc_rw_win`, `net_win`, `http_win`, `signal_win`, `stack_limit_win`, `diag_flags_win`, `native_plugin_win` (`nativedemo`, `sqlite`, `tools/plugin_audit.ps1`), `toolchain_win` (`toolchain status`, `HUA_CC=msvc`), and `cold2`.
- **Verified on demand (outside `run_winsuites.ps1`):** bundled `zig cc` (`0.17.1`) download/SHA-256/unpack/compile on Windows (`rtcache` behaviour check passed with `zig cc`), and `zig` variants (`boxed-zig-O2`, `typed-zig-O2`) of `tools/proof/nine_build.sh` (`10/10`, `0 disagree`). No open `UNTESTED-WIN` items remain.

## 3. `UNTESTED-MAC` (macOS hardware not yet run)
- **Full MacBook verification** (`STATE.md`, `docs/KNOWN-BUGS.md#L239`): `sh bootstrap.sh; sh tools/gate -j 2` has not run on real macOS hardware (CI `macos-latest` runs `bootstrap.sh`, `test_hua_sh.sh`, `mcp_parity`, and `run_manifest.sh`).
  - **Proposed outcome:** Run full `tools/gate -j 2` on real macOS hardware before 3.0 release and clear `UNTESTED-MAC`.
- **Cocoa UI layer** (`hua_rt.c:9086`, `docs/UI-STATUS.md`): AppKit/CoreGraphics windowing (`open`, `step`, `draw_text`, `draw_image`, `place`, `screens`, `clip_set`/`clip_get`, `win_open`, `win_close`, `target`).
  - **Proposed outcome:** Run a real-window Cocoa UI smoke test on real macOS hardware before 3.0 release and clear `UNTESTED-MAC`.
- **Runtime POSIX-on-macOS paths:**
  - `sys.http` TLS/HTTP client (`docs/FM.md#L202`), `sys.net` `SO_NOSIGPIPE` (`hua_rt.c:10732`), `sys.proc` streaming pipes (`hua_rt.c:10290`), `files.copy` (`hua_rt.c:13054`), `pthread_get_stackaddr_np` (`hua_rt.c:248`), and `libSystem` / `mach-o/dyld.h` paths (`hua_rt.c:13343`). — **Proposed outcome:** Verify remaining POSIX-on-macOS paths on real macOS hardware before 3.0 release and clear `UNTESTED-MAC`.
  - Native plugin & `sqlite` plugin macOS linking (`docs/FM.md#L288,L291`) and bundled `zig cc` on macOS (`docs/FM.md#L282`). — **Proposed outcome:** Run `native_plugin`, `sqlite_plugin`, and `toolchain` tests on `macos-latest` CI / macOS hardware before 3.0 release and clear `UNTESTED-MAC`.

## 4. Known UI Platform Gaps (`docs/UI-STATUS.md`)
- `u.open` under `ui.fake` still attempts OS window creation if called (apps split `run`/`session` in tests).
  - **Proposed outcome:** Accept as a 3.0 pattern (documented in `README.md` limits: apps split `run`/`session` in tests).
- No `drop:` events on Linux/macOS (`docs/FM.md#L253`).
  - **Proposed outcome:** Accept as a 3.0 platform limit (documented in `README.md` limits).
- Linux `u.screens()` returns 1 screen (`_NET_WORKAREA`) instead of multi-monitor work areas.
  - **Proposed outcome:** Accept as a 3.0 platform limit (documented in `README.md` limits).
