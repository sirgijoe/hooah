/* ui_tick_logic.c: checks the tick rules of ui.tick without a window (the window code itself is Windows-only).
   Build and run from the repo root:  cc -std=gnu11 -I compiler/runtime compiler/tests/ui_tick_logic.c compiler/runtime/hua_rt.c -lm -o build/ui_tick_logic && build/ui_tick_logic
   Prints "ui_tick_logic ok". Rules: off by default; due only after the interval; one tick per interval (no catch-up
   after a stall); never while an input event is waiting; ui.tick(0) turns it off. */
#include <stdio.h>
#include "hua_rt.h"
static int bad = 0;
static void expect(int got, int want, const char* what) { if (got != want) { printf("WRONG %s: got %d, want %d\n", what, got, want); bad = 1; } }
int main(void) {
    expect(hua_ui_tick_poll(1000000, 1), 0, "off by default");
    hua_ui_tick(100);
    int64_t t0 = hua_clock_now_ms(hua_nothing());
    expect(hua_ui_tick_poll(t0 + 50, 1), 0, "not due yet");
    expect(hua_ui_tick_poll(t0 + 101, 0), 0, "input waiting: no tick");
    expect(hua_ui_tick_poll(t0 + 101, 1), 1, "due and idle: tick");
    expect(hua_ui_tick_poll(t0 + 102, 1), 0, "only one tick");
    expect(hua_ui_tick_poll(t0 + 5000, 1), 1, "after a long stall: one tick");
    expect(hua_ui_tick_poll(t0 + 5001, 1), 0, "no catch-up ticks");
    expect(hua_ui_tick_poll(t0 + 5101, 1), 1, "next one is a full interval later");
    hua_ui_tick(0);
    expect(hua_ui_tick_poll(t0 + 99999, 1), 0, "turned off");
    if (!bad) printf("ui_tick_logic ok\n");
    return bad;
}
