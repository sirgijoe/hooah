# Open Items

Single consolidated list of remaining open items from `docs/KNOWN-BUGS.md`, `docs/UI-STATUS.md`, and `UNTESTED-WIN` / `UNTESTED-MAC` markers in the codebase, each with a proposed outcome.

## 1. Optimization & Language-Design Open Items
- **General liveness-based `move` in `codegen.hua`**: `x = rule(.., x, ..)` moves `x` (`hua_move`/`hua_adopt`), and `parser.hua` flushes per top-level rule (`3,491 -> 1,015 ms` on `main.hua`). `r = f(x); x = r.x` now releases the old `r` before the call, and `out = b` moves `b` when it is not read again; a call that also reads `r`, or a second name for the record that is still read (even one field of it: `out = b`, then `b.n`), still copies.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits); revisit general liveness-based moves only if real workloads bottleneck on it.
- **Call-order hoisting** (`docs/KNOWN-BUGS.md`, Limits): ~6% overhead in ordinary loops (not re-measured since 2026-12-12), and a list is copied when passed and popped in one expression.
  - **Proposed outcome:** Accept as a design limit for 3.0 (documented in `README.md` limits and `KNOWN-BUGS.md`).
- **Closed: `.or(default)` is lazy** on an Option and on a Result (`compiler/tests/lazy_or`): the default is evaluated only when the value is `Absent` or failed.

- **Test time limit (cold review 2, A1):** `HUA_TEST_TIMEOUT` stays 30 s; the review suggested 10 s, but two plugin examples take over 3 s and Joe v2 has examples of 15 s.
  - **Proposed outcome:** Revisit after the slow Joe v2 `calcpage` examples are split.

- **Checks skipped for unknown types:** closed (2026-12-23). Constants of a used module, imported `when` arms written without the module, and the error bound by `Fail(..)` now have types, and `[]` / `{}` compare only with a collection. No file in `plugins`, `examples` or a copy of the Joe v2 app changed its `check` result.
- **Stack size:** closed. Every build path reserves 256 MiB (`compiler/SPEC.md`, section 5).
- **Call-heavy loops:** closed. 20M small calls take under 1 s typed or boxed (`docs/BENCHMARK-LEDGER.md`).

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
Report only (Dec 22 2026); nothing built. Joseph decides.
- **No `drop:` events on Linux.** Needs the XDND protocol in `hua_rt.c`: mark the window `XdndAware`, answer the drag's `ClientMessage`s, convert the `XdndSelection` to `text/uri-list`, decode `file://` paths. No new library (libX11 is already loaded). Test: a drag-source mode in `compiler/tests/ui_real/xinject.c`, run under Xvfb in CI. Not covered by that: real file managers, and drags from Wayland programs through XWayland.
- **No `drop:` events on macOS.** Needs `registerForDraggedTypes:` plus `draggingEntered:` and `performDragOperation:` on a view class made at run time. No new library (AppKit is already loaded). CI can prove it compiles and that the handler turns a pasteboard into events; a real drag needs a Mac with a person at it.
- **Linux `u.screens()` returns one screen.** Needs Xinerama (`libXinerama.so.1`, loaded with `dlopen`, one screen as the fallback when absent), each screen clipped to `_NET_WORKAREA`. XRandR would also name the primary monitor but is more code. Test: Xvfb with two `-screen`s and `+xinerama`. Not covered: real mixed-size or scaled monitors, and panels on a second monitor. No Mac needed; macOS already lists every screen, though that has not run on a Mac.
  - **Proposed outcome:** build the Linux screens fix (small, fully testable here); leave both drop gaps as 3.0 limits until a Mac and a Linux desktop are on hand.
