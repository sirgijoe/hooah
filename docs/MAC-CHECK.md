# Hooah macOS Hardware Verification Checklist

Run these commands in order from a clean checkout on macOS. Each step is copy-and-paste; stop if any step fails.

## 1. Bootstrap & Self-Hosting
```sh
sh bootstrap.sh
```
- **Pass looks like:** `OK: the compiler reproduces its own output (self-hosting verified)` and `Installed bin/hua`.

## 2. Launcher, File Error Conformance, & Core Gate
```sh
sh tools/test_hua_sh.sh
sh compiler/tests/fm_loader/run.sh
sh tools/fm_audit
sh compiler/tests/mcp_parity/run.sh
sh tools/run_manifest.sh -j 2
```
- **Pass looks like:**
  - `test_hua_sh: ok` (confirms `fs_error_conformance: 62 checks, 0 mismatch(es)` on macOS)
  - `fm_loader: 229 checks, 0 failed`
  - `fm_audit: 73 example(s), 0 failed`
  - `mcp_parity: ok`
  - `run_manifest: 1743 fixtures, 0 failed`
- **Clears `UNTESTED-MAC`:** POSIX-on-macOS runtime paths (`sys.http` TLS/HTTP client, `sys.net` `SO_NOSIGPIPE`, `sys.proc` streaming pipes, `files.copy`, `pthread_get_stackaddr_np`, `libSystem` / `mach-o/dyld.h`), plus `nativedemo` / `sqlite` macOS linking.

## 3. Bundled `zig cc` Toolchain on macOS
```sh
sh tools/toolchain.sh
sh tools/toolchain.sh status
```
- **Pass looks like:** `toolchain: installed .../zig` and `installed: ... (zig 0.17.1, macos-...)`.
- **Clears `UNTESTED-MAC`:** bundled `zig cc` download/unpack/compile path on macOS.

## 4. Real-Window Cocoa UI Smoke Test
```sh
sh ./hua.sh run compiler/tests/ui_real/win_draw_image.hua
```
- **Pass looks like:** a window titled `hua win draw_image test` opens showing the drawn 2x2/scaled RGB blocks without crashing; closing the window exits `0`. Also test typing, resizing, and clipboard in any UI app (e.g. `examples/apps/kiln.hua` or a small `sys.ui` loop).
- Then the keys: `sh ./hua.sh run compiler/tests/ui_keys/keys.hua` and the table in `compiler/tests/ui_keys/BY-HAND.txt` (its macOS part too).
- **Clears `UNTESTED-MAC`:** the Cocoa / AppKit / CoreGraphics layer (`open`, `step`, `draw_text`, `draw_image`, `place`, `screens`, `clip_set`/`clip_get`, `win_open`, `win_close`, `target`).

## 5. After All Steps Pass
- Remove the cleared `UNTESTED-MAC` items from `docs/OPEN-ITEMS.md`, update `STATE.md`, and run `sh ./hua.sh run tools/check_lang_policy.hua`.
