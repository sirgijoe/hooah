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
message. The window itself was NOT seen by anyone here (the Linux window layer is tested on a virtual X server only; macOS and Windows are UNTESTED) (Joseph's check on Windows: run it, add, tick, delete, resize, close, reopen).
`ui.fake_pixel` records only text pixels, so rectangles cannot be checked in tests. The fake has no `open`, hence the `run` / `session` split.
