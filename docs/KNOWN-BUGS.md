# Known bugs and rough edges

Every entry that has a repro was rerun on 2026-12-30: on Windows 11 with the compiler built from commit bb55dd1 (the compiler sources of 63d9827), and on Ubuntu under WSL where it says Linux. Entries that were not rerun say so. Fixed entries are removed; `git log -p docs/KNOWN-BUGS.md` has the history. Repros are in `known-bugs/`; drop the `.txt` to run one (the ending keeps the repo check from reading them).

## 5. Constant overflow
A constant product that does not fit in a 64-bit Int is rejected at compile time; a non-constant one faults `R801` at run time, as intended. (Numbered for `miscompile-tests/const_overflow/product_overflow.hua`.)

## 7. Call order inside one expression
The order in which one expression evaluates its calls is not defined by the language. Forms where the order would change the result are rejected ("the order is not defined here") or ordered as written. Binding each call to a variable first is always safe. (Numbered for `compiler/tests/call_order_bound.hua`.)

## Open
Wrong or silent behaviour:
- `redis`: an extra reply is handed to the next command; the second `PING` answers `RdSimple("extra")` (`redis_extra_reply`).
- `regex.replace` has no group references; `$2$1` and `\2\1` come out as text (`regex_group_refs`).
- `u.place` moves only the main window (`place_main_only`).
- Some characters draw as nothing, such as CJK and emoji; tried with `ui.fake` only (`glyphs_blank`).
- A written list of 100,000 items: on Windows the program builds in 52 s and then stops with an access violation and no message (exit `0xC0000005`); `hua check` passes. On Linux with gcc the build of 20,000 items takes 84 s and that of 100,000 did not end in 200 s. 20,000 items work on Windows (5 s). No repro file (489 KB); it is `xs = [0, 1, 2, ...]` in `main`.
- `files.move` to another file system fails and says "cannot move (is the destination folder there?)", though the folder is there; the file stays where it was. Linux, home folder to `/dev/shm` (`move_cross_fs`).
- `hua.cmd` drops `^` from a program argument (`a^b` arrives as `ab`), and `cmd.exe` expands a `%NAME%` pair. A single `%` arrives.
- `hua.cmd test <folder>` on a folder with no `.hua` file exits 1 and prints nothing; `hua.sh` says "no .hua files with examples".
- `hua.cmd test <folder>` prints the note about untested subfolders wrapped in PowerShell's own error text ("hua.exe : note: ...", "NativeCommandError").
- `draw_image` does not scale, and a short buffer draws nothing (no repro; not rerun).

Unclear or misleading messages:
- A local named like a module hides it: "`Text` has no method `.name(..)`" (`module_name_hidden`).
- `data`, `choice`, `rule`, `end`, `when` used as names (`reserved_word_message`).
- `mod` does not point to `%`: "expected `)` in call" (`mod_message`). A list of tuples: "expected `)`" (`tuple_list_message`).
- A rule written inside `data` (`rule_in_record_message`).
- A parameter written `x: Int`: "expected type for parameter `x`", which does not say what to write (`msg_typed_colon`).
- `.is_present` on an Option says to handle the Absent case and never names `.is_hold` (`is_present_message`).
- `elif` and `match` get the right message, then a second error, "unexpected top-level `end`". `.filter` gets the hint for `.keep`, after a first error, "the type of `x` is not known here".
- Nothing counts down: a range that runs downward is an error when written with two literals and runs zero times otherwise.
- Stale manual lines in the `httpd`, `websocket`, `smtp` and `unicode` plugin manuals (`unicode`: it still names `tools/gen_data.py` and Unicode 15.1; the data is 17.0.0). The manuals of `audio`, `tls` and `postgres` still say `UNTESTED-WIN` and `UNTESTED-MAC`.
- The core manual writes `...` inside code forms, and a model copies it into its program (not rerun).

Missing:
- `io.fake_out` drops `warn`; the fake has no `.warned` (`fake_out_warn`).
- `ui` has no outlines, see-through colour or minimum window size (`ui_outline_missing`).

Speed:
- A Buffer read through a record field in a loop (`im.px[i]`) is about 22 times slower than through a local (`b = im.px`, then `b[i]`): 386 ms against 17.7 ms for 40 million reads (`buffer_field_slow`). Each read takes and gives back a reference to the Buffer (`huaT_field_get_idx`); an Int field read does not, and is as fast as a local (509 ms against 502 ms).
- `pdf.fill_rect` grows faster than linear per page: 5.0 ms for 2,000 rectangles, 32.7 ms for 4,000, 80.2 ms for 8,000 (`pdf_fill_rect_quadratic`).

C compiler:
- MSVC 19.52 (`cl` 19.52.37032, `/O2`) builds a wrong compiler from the seed when `hua_move` is inline: at a call such as `f(hua_move(&x))` it reads the value's bytes after it has cleared them, so the callee gets the right tag and an empty value, and the seed build stops with `fault[R813]: expected Text, found Text`. `compiler/runtime/hua_rt.h` keeps `hua_move` and `hua_adopt` out of line for `cl.exe` (commit ca85c7c); with that, the build reproduces itself. Not reduced to a small C file and not reported to Microsoft. Programs built with the bundled zig or with gcc or clang are not affected.

Recorded earlier, not rerun on 2026-12-30:
- The recursion limit depends on the C compiler and optimisation level, not on Hooah.
- Evaluation order is partly left to C.
- `mqtt` calls fail when a message arrives while they wait; memcached, mysql and postgres read ahead (needs live servers).
- `files.move` copies across drives silently on Windows (this PC has one drive).

## Limits (by choice or not yet built, not bugs)
- **Copies:** `r = f(x); x = r.x` no longer copies `x`. It still copies when the call also reads `r` (`r = f(x, r.n)`) or a second name holds the record (`s = f(x); r = s`): about 4 s against 7 ms for 40,000 appends (2026-12-22).
- **Unknown types skip checks:** a value the checker cannot type (mostly an empty `[]`, `{}` or `Absent`) is not checked. `HUA_UNKNOWN=1 hua check` lists the sites. The cases shown to let wrong code pass (imported constants, imported `when` arms, built-in errors, `x == []`) were closed on 2026-12-23.
- **Call order:** hoisting for it adds about 6% in ordinary loops (measured 2026-12-12, not since) and copies a list that is passed and popped in one expression.
- `run(cmd)` uses a shell (`run_args` does not). `f"{xs.first}"` prints `Hold(1)`. A slice out of range faults `R803` rather than clamping.

## UI gaps by system (nothing built; read from `compiler/runtime/hua_rt.c` on 2026-12-30)
- **No `drop:` events on Linux.** It needs the XDND protocol: mark the window `XdndAware`, answer the drag's `ClientMessage`s, convert the `XdndSelection` to `text/uri-list`, decode `file://` paths. No new library (libX11 is already loaded).
- **No `drop:` events on macOS.** It needs `registerForDraggedTypes:` with `draggingEntered:` and `performDragOperation:` on a view class made at run time. No new library. A real drag needs a Mac with a person at it.
- **Linux `u.screens()` returns one screen.** It needs Xinerama (`libXinerama.so.1`, one screen when absent). Testable with Xvfb and two `-screen`s.

## What runs where
- **Windows:** `tools/run_winsuites.ps1` runs 72 suites on every push (the Windows CI job), then the manifest. `UNTESTED-WIN` markers are still in `hua.ps1` (14 lines), `tools/toolchain.lib.ps1`, `compiler/rebuild.ps1`, `tools/plugin_audit.sh` and `plugins/sqlite/native/AUDIT-EXTRA.txt`; nobody has compared them with the suites, so some are probably out of date.
- **Linux:** the Linux CI job. Real windows are tested under Xvfb (`compiler/tests/ui_real`, `ui_keys`, and the window parts of `events` and `plugin_window`). Under WSL with WSLg, Xvfb cannot start (WSLg owns `/tmp/.X11-unix`), so on such a PC these skip and only CI runs them (seen 2026-12-30).
- **macOS:** CI on `macos-latest` runs every step of `.github/workflows/ci.yml` except the three Linux-only ones (the X11 and PostgreSQL install, the real-window UI tests, the PostgreSQL live server). No real Mac has run `sh tools/gate`, and no real Cocoa window has been opened: the Cocoa backend (`open`, `step`, `draw_text`, `draw_image`, `place`, `screens`, the clipboard, `win_open`, `win_close`, `target`) is compiled in CI and never shown. `compiler/runtime/hua_rt.c` has 11 `UNTESTED-MAC` markers that have not been compared with what CI covers. No CI step installs the bundled `zig` on macOS, so its download and the plugin suites' cross-target compile checks are unverified there (read from the scripts, not from a CI log).
- **Window tests:** `ui.fake` runs in the manifest on all three systems. Real windows: Linux as above; Windows `compiler/tests/ui_real/run.ps1` (pixel readback of `u.draw_image`) and `compiler/tests/ui_keys/run.ps1`; macOS none.
