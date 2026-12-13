# 09 Game (Catch)

A small real-time game, written entirely in Hooah: steer a basket, catch falling balls, three misses end it.

Proves these capabilities work together:
- `ui` as a capability (`sys.ui`; tests use `ui.fake`): `clear`, `rect`, `draw_text`, `present`, `tick`, `step`, `fake_event`, `fake_pixel`
- `rand` (`rand.fake(seed)` makes the same game every time; the real run uses `sys.random`) and `math` (`sqrt`, `abs_int`, `min_i`, `max_i`)
- game rules as plain rules on plain data (`advance`, `press`), so they are tested without any window
- an event loop driven by `tick` events at a fixed step (no catch-up, no clock reads in the loop)

Run: `./hua.sh run examples/reference/09-game/catch.hua` (Windows opens a window; elsewhere it prints that no window exists)
Test: `./hua.sh test examples/reference/09-game/catch.hua`

Gaps: `ui` is Windows-only today, so the real window, key names (`key:LEFT` is a guess from `key:ENTER`) and the tick rate were not checked
by eye here. The fake does not record rectangles (only `draw_text` pixels), so drawing of balls and basket is untested. No sound.
