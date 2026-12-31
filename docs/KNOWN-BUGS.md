# Known bugs and rough edges

Open: the checker skips checks on some values it has no type for (first entry under Limits). More are listed below, found 2026-12-29. Fixed entries were removed; `git log -p docs/KNOWN-BUGS.md` has the full history.

## 5. Constant overflow
A constant product that does not fit in a 64-bit Int is rejected at compile time; a non-constant one faults `R801` at run time, as intended. (Numbered for `miscompile-tests/const_overflow/product_overflow.hua`.)

## 7. Call order inside one expression
The order in which one expression evaluates its calls is not defined by the language. Forms where the order would change the result are rejected ("the order is not defined here") or ordered as written. Binding each call to a variable first is always safe. (Numbered for `compiler/tests/call_order_bound.hua`.)

## Open, found 2026-12-29 (checked on e21122c; repros in `known-bugs/`; drop the `.txt` to run one, so the repo check skips them)
Wrong or silent behaviour:
- `redis`: an extra reply is handed to the next command (`redis_extra_reply`).
- `regex.replace` has no group references; `$1` comes out as text (`regex_group_refs`).
- `u.place` moves only the main window (`place_main_only`).
- Some characters draw as nothing, such as CJK and emoji; tried with `ui.fake` only (`glyphs_blank`).
- `draw_image` does not scale, and a short buffer draws nothing (no repro yet).

Unclear or misleading messages:
- A local named like a module hides it (`module_name_hidden`).
- `data`, `choice`, `rule`, `end`, `when` used as names (`reserved_word_message`).
- `.filter` does not point to `keep` (`filter_no_hint`); `.is_present` does not name `.is_hold` (`is_present_message`).
- `mod` does not point to `%` (`mod_message`); a list of tuples (`tuple_list_message`).
- A rule written inside `data` (`rule_in_record_message`).
- `files.move` across file systems gives the wrong reason; seen in WSL (no repro yet).
- `hua.ps1` shows the `--recursive` note as a PowerShell error (no repro yet).

Missing:
- `io.fake_out` drops `warn` (`fake_out_warn`).
- `ui` has no outlines, see-through colour or minimum window size (`ui_outline_missing`).

Speed:
- A record field read in a hot loop is about 2.7x slower than a local (`record_field_slow`).
- `pdf.fill_rect` grows faster than linear per page (`pdf_fill_rect_quadratic`).

Also open (from the 2026-12-29 review). Rerun on e21122c:
- `and` / `or` accept an optional or result value (`and_or_non_bool`).
- `math.pi` without brackets passes the check and fails in the C compiler (`math_pi_no_brackets`).
- `each i from 10..0` runs zero times without a warning; nothing counts down (`empty_range_silent`).
- The `"a" * 3` message says there is no text repetition; `.repeat(n)` exists (`text_times_message`).
- `let`, `var`, `mut`, `elif`, `match` and `x: Int` get messages that do not say what to write (`msg_*`).
- Stale manual lines in the `httpd`, `websocket`, `smtp` and `unicode` plugin manuals.
- The core manual writes `...` inside code forms, and a model copies it into its program.

Recorded earlier, not rerun today:
- The recursion limit depends on the C compiler and optimisation level, not on Hooah.
- Evaluation order is partly left to C.
- A very large written list takes gcc and MSVC minutes to compile.
- `mqtt` calls fail when a message arrives while they wait; memcached, mysql and postgres read ahead.
- `textdiff.apply` refuses a valid patch that deletes a line starting `-- `.
- `files.list` says `NotFound` on access denied; `files.move` copies across drives silently.
- `hua.exe build -Gui` run directly makes no exe; `hua.cmd` mangles `%` and `^`.
- `rename` refuses when a local shares the rule's name; on Windows `tr.` and `tr ` write onto `tr`.

## Limits (by choice or not yet built, not bugs)
- **Copies:** `r = f(x); x = r.x` no longer copies `x`. It still copies when the call also reads `r` (`r = f(x, r.n)`) or a second name holds the record (`s = f(x); r = s`): about 4 s against 7 ms for 40,000 appends (2026-12-22).
- **Unknown types skip checks:** a value the checker cannot type (mostly an empty `[]`, `{}` or `Absent`) is not checked. `HUA_UNKNOWN=1 hua check` lists the sites. The cases shown to let wrong code pass (imported constants, imported `when` arms, built-in errors, `x == []`) were closed on 2026-12-23.
- **Call order:** hoisting for it adds about 6% in ordinary loops (measured 2026-12-12, not since) and copies a list that is passed and popped in one expression.
- **UI gaps:** no `drop:` events on Linux or macOS; Linux `u.screens()` returns one screen (`docs/OPEN-ITEMS.md`).
- `run(cmd)` uses a shell (`run_args` does not). `f"{xs.first}"` prints `Hold(1)`. A slice out of range faults `R803` rather than clamping.

## Not run on hardware
- macOS: CI runs bootstrap, the launcher tests, `mcp_parity` and the manifest; real hardware has not run `sh tools/gate -j 2`, and the Cocoa, `tls` and `zig` paths are unverified (`docs/OPEN-ITEMS.md`).
