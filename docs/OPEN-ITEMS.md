# Open Items

Single consolidated list of remaining open items from `docs/KNOWN-BUGS.md`, `docs/UI-STATUS.md`, and `UNTESTED-WIN` / `UNTESTED-MAC` markers in the codebase, each with a proposed outcome.

## 1. Optimization & Language-Design Open Items
- **General liveness-based `move` in `codegen.hua`** (`docs/KNOWN-BUGS.md#L144`): `x = rule(.., x, ..)` moves `x` (`hua_move`/`hua_adopt`), and `parser.hua` flushes per top-level rule (`3,491 -> 1,015 ms` on `main.hua`). General `r = f(x); x = r.x` in user code still copies `x` because `r` keeps a reference alive.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits); revisit general liveness-based moves only if real workloads bottleneck on it.
- **Call-heavy loops & call-order hoisting** (`docs/KNOWN-BUGS.md#L145,L149`): 20M small rule calls (~5 s vs CPython ~4 s), ~6% call-order hoisting overhead, and copying a list when passed and popped in one expression.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits and `KNOWN-BUGS.md`).
- **`.or(default)` eager evaluation** (`docs/KNOWN-BUGS.md#L221,L238`): intentional by design (use `when` for lazy fallback).
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits); close as by-design.
- **146 `hooah_train_5.jsonl` rows** (`docs/KNOWN-BUGS.md#L112-L116`): `x = Nothing` placeholders later assigned in `when` arms and empty types after `.ok_or(..)?`/`.or_err(..)?` are rejected by `hua check` (dropped in `hooah_train_6.jsonl`).
  - **Proposed outcome:** Keep strict checker rejection; train on `hooah_train_6.jsonl` and future clean exports.

## 2. `UNTESTED-WIN` (Windows paths written on Linux, not yet exercised in automated Windows tests)
- **Toolchain & native plugins:**
  - `tools/toolchain.ps1`, `tools/toolchain.lib.ps1`, `hua.ps1` bundled `zig cc` fallback (`docs/FM.md#L282`). — **Proposed outcome:** Add a `toolchain` check to `run_winsuites.ps1` and clear `UNTESTED-WIN`.
  - `tools/plugin_audit.ps1` (`tools/plugin_audit.sh` Windows twin). — **Proposed outcome:** Run against `plugins/sqlite` on Windows and add to `run_winsuites.ps1`.
  - `hua.ps1` native plugin build & `sqlite` plugin on Windows (`docs/FM.md#L288,L291`). — **Proposed outcome:** Run `compiler/tests/native_plugin` and `compiler/tests/sqlite_plugin` on Windows and add to `run_winsuites.ps1`.
- **Runtime (`compiler/runtime/hua_rt.c`):**
  - WinHTTP error mapping and binary bodies (`hua_rt.c:13330,14336`, `docs/FM.md#L201`). — **Proposed outcome:** Add a localhost WinHTTP test in `run_winsuites.ps1` and remove `UNTESTED-WIN`.
  - Process `with_env` (`_wpopen` env swap, `hua_rt.c:9713`) and two-way streaming pipes (`Sleep`/`PeekNamedPipe`/anonymous pipes, `hua_rt.c:10187,10290,10406,10478`, `docs/FM.md#L206`). — **Proposed outcome:** Port the `sys.proc` streaming/env test to Windows and add to `run_winsuites.ps1`.
  - `signal` watch on Windows (`Ctrl-C`, `Ctrl-Break`, window close, `docs/FM.md#L214`). — **Proposed outcome:** Add a Windows console/signal test to `run_winsuites.ps1` and clear `UNTESTED-WIN`.
  - Winsock `sys.net` (`hua_rt.c:10732`, `docs/FM.md#L210`). — **Proposed outcome:** Port the loopback `sys.net` test to Windows and add to `run_winsuites.ps1`.
  - `files.copy` / `files.unzip` Windows paths (`hua_rt.c:13054`, `docs/KNOWN-BUGS.md#L175`). — **Proposed outcome:** Run `fs_copy` and `zip` fixtures in `run_winsuites.ps1` and clear `UNTESTED-WIN`.
  - `GetCurrentThreadStackLimits` thread stack check (`hua_rt.c:243`). — **Proposed outcome:** Covered by recursion-limit fixture on Windows; verify and clear marker.
- **Launchers & suites:**
  - `compiler/tests/silent22/run.ps1` (Linux `run.sh` exists), `hua diagnose` Windows path (`main.hua:2808`), and `hua.ps1` `HUA_TEST_TIMEOUT=0` / `-Gui` / `--timings` edge flags (`hua.ps1:3,14,16,19,31,45,89,96,118`). — **Proposed outcome:** Add `silent22` and `diagnose`/`--timings` checks to `run_winsuites.ps1` and clear markers.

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
