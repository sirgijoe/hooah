# 09 Game (Catch)

A small real-time game, written entirely in Hooah: steer a basket, catch falling balls, three misses end it.

Proves these capabilities work together:
- `ui` as a capability (`sys.ui`; tests use `ui.fake`): `clear`, `rect`, `draw_text`, `present`, `tick`, `step`, `fake_event`, `fake_pixel`
- `rand` (`rand.fake(seed)` makes the same game every time; the real run uses `sys.random`) and `math` (`sqrt`, `abs_int`, `min_i`, `max_i`)
- game rules as plain rules on plain data (`advance`, `press`), so they are tested without any window
- an event loop driven by `tick` events at a fixed step (no catch-up, no clock reads in the loop)

Run: `./hua.sh run examples/reference/09-game/catch.hua` (opens a window on Windows, Linux with X11 or XWayland, and macOS; elsewhere it prints that no window could be opened)
Test: `./hua.sh test examples/reference/09-game/catch.hua`

Gaps: this game's real window, key names and tick rate were not checked by eye when it was written (the window layer itself is tested with real windows on Linux and Windows, `compiler/tests/ui_real` and `compiler/tests/ui_keys`, and not on macOS). When this was written `u.fake_pixel` read only `draw_text` pixels, so the drawing of balls and basket has no test; it reads rectangles now. The game has no sound.
