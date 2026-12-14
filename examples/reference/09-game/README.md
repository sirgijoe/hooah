# 09 Game (Catch)

A small real-time game, written entirely in Hooah: steer a basket, catch falling balls, three misses end it.

Proves these capabilities work together:
- `ui` as a capability (`sys.ui`; tests use `ui.fake`): `clear`, `rect`, `draw_text`, `present`, `tick`, `step`, `fake_event`, `fake_pixel`
- `rand` (`rand.fake(seed)` makes the same game every time; the real run uses `sys.random`) and `math` (`sqrt`, `abs_int`, `min_i`, `max_i`)
- game rules as plain rules on plain data (`advance`, `press`), so they are tested without any window
- an event loop driven by `tick` events at a fixed step (no catch-up, no clock reads in the loop)

Run: `./hua.sh run examples/reference/09-game/catch.hua` (opens a window on Windows, Linux with X11 or XWayland, and macOS; elsewhere it prints that no window could be opened)
Test: `./hua.sh test examples/reference/09-game/catch.hua`

Gaps: the real window, key names and the tick rate were not checked by eye here (the Linux window layer is tested on a virtual X server, macOS and Windows are UNTESTED). The fake does not record rectangles (only `draw_text` pixels), so drawing of balls and basket is untested. No sound.
