# Reference program 4: local desktop app

A task board in its own window: type a task and press Enter, click a row to tick it, click the red x to delete,
Tab switches the theme, Ctrl+C copies the open tasks. Tasks, theme and window position are saved as JSON and
put back on a screen that still exists.

Proves a GUI app can be written in Hooah alone. Capabilities used: `ui` (self-drawn window, text, events,
clipboard, geometry, `fit`/`place`), `fs`, `json`, `path`, `sys.app_dir`. No plugin.

Files: `taskboard.hua` (state in `App`, pure `update`, `draw`, `loop`, `session`, `run`), `tests.hua` (typing, clicks,
clipboard, drawn pixels, settings round trip, restoring an off-screen window, all on `ui.fake` and `fs.fake`).
Test: `./hua.sh test examples/reference/04-taskboard/tests.hua`   Build: `./hua.sh build examples/reference/04-taskboard/taskboard.hua`

GAPS: the real window opens on Windows, Linux (X11 or XWayland) and macOS; with no window system `u.open` answers false, so `main` fails with a clear
message. This program's own window was not checked by eye when it was written (by hand on Windows: run it, add, tick, delete, resize, close, reopen). The window layer itself is tested with real windows on Linux (a virtual X server) and Windows (`compiler/tests/ui_real`, `compiler/tests/ui_keys`), and not on macOS.
When this was written `u.fake_pixel` read only text pixels, so the tests do not check rectangles; it reads them now. Under `ui.fake`, `u.open` answers false and opens nothing, hence the `run` / `session` split.
