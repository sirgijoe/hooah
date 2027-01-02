/* ui_px_logic.c: checks the window event ring, the screen clamp rule and the sizing hit test (P3-21) without a window (the window code itself is Windows-only).
   Also the dpi percent, relative motion, and the clipboard pictures (Windows DIB; on Linux PNG).
   Build and run from the repo root:  cc -std=gnu11 -DHUA_PX_TEST -I compiler/runtime compiler/tests/ui_px_logic.c compiler/runtime/hua_rt.c -lm -o build/ui_px_logic && build/ui_px_logic
   Prints "ui_px_logic ok". Rules: events come out in the order they went in; an event of 1099 bytes fits and one of 1100 is
   dropped whole (never cut); a full ring drops the newest; the clamp keeps a reachable rectangle and centres an unreachable one. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hua_rt.h"
static int bad = 0;
static void expect(long long got, long long want, const char* what) { if (got != want) { printf("WRONG %s: got %lld, want %lld\n", what, got, want); bad = 1; } }
int main(void) {
    char out[1200];
    expect(hua_px_event_pop(out, sizeof(out)), 0, "empty ring");
    hua_px_event_push("drop:a"); hua_px_event_push("drop:b");
    expect(hua_px_event_count(), 2, "two waiting");
    expect(hua_px_event_pop(out, sizeof(out)) && strcmp(out, "drop:a") == 0, 1, "first in, first out");
    expect(hua_px_event_pop(out, sizeof(out)) && strcmp(out, "drop:b") == 0, 1, "second");
    char big[1300];
    memset(big, 'x', sizeof(big)); big[1099] = 0;
    hua_px_event_push(big);
    expect(hua_px_event_pop(out, sizeof(out)) && strlen(out) == 1099, 1, "1099 bytes fit");
    big[1099] = 'x'; big[1100] = 0;
    hua_px_event_push(big);
    expect(hua_px_event_count(), 0, "1100 bytes dropped whole");
    for (int i = 0; i < 600; i++) { char e[32]; snprintf(e, sizeof(e), "drop:%d", i); hua_px_event_push(e); }
    expect(hua_px_event_count(), 511, "ring holds 511");
    int n = 0, ordered = 1;
    while (hua_px_event_pop(out, sizeof(out))) { char e[32]; snprintf(e, sizeof(e), "drop:%d", n); if (strcmp(e, out)) ordered = 0; n++; }
    expect(n, 511, "all 511 came out"); expect(ordered, 1, "in order");
    /* a drop takes one slot, whatever the number of files and the length of a path, and keeps its place among the events */
    {
        static char e[5000];
        size_t cap = 200000, k = 0;
        char* files = (char*)malloc(cap);
        for (int i = 0; i < 3000; i++) k += (size_t)snprintf(files + k, cap - k, "/f%d", i) + 1;
        files[k++] = '/'; memset(files + k, 'y', 4000); k += 4000;
        files[k] = files[k + 1] = 0;
        char* two = (char*)calloc(1, 8); memcpy(two, "/a\0/b\0", 6);
        hua_px_event_push("click:1,1");
        expect(hua_px_drops_push(0, files, 4), 1, "3001 files are taken");
        expect(hua_px_drops_push(7, two, 0), 1, "two more");
        expect(hua_px_drops_push(0, (char*)calloc(1, 1), 0), 0, "no file, no drop");
        hua_px_event_push("key:a");
        hua_px_event_pop(e, sizeof(e)); expect(strcmp(e, "click:1,1"), 0, "what came before the drop");
        n = 0;
        for (int i = 0; i < 3000; i++) { char w[32]; snprintf(w, sizeof(w), "drop:/f%d", i); n += hua_px_event_pop(e, sizeof(e)) && !strcmp(e, w) && hua_px_last_mods() == 4; }
        expect(n, 3000, "every file, in order, with the keys held");
        expect(hua_px_event_pop(e, sizeof(e)) && strlen(e) == 4006 && !strncmp(e, "drop:/yy", 8), 1, "a path of 4001 bytes");
        hua_px_event_pop(e, sizeof(e)); expect(strcmp(e, "w7:drop:/a"), 0, "the second drop");
        hua_px_event_put_latest("resize:", "resize:9,9", 0);
        hua_px_event_pop(e, sizeof(e)); expect(strcmp(e, "w7:drop:/b"), 0, "its second file");
        hua_px_event_pop(e, sizeof(e)); expect(strcmp(e, "key:a"), 0, "what came after");
        hua_px_event_pop(e, sizeof(e)); expect(strcmp(e, "resize:9,9"), 0, "and last");
        expect(hua_px_event_count(), 0, "nothing left");
        for (int i = 0; i < 511; i++) hua_px_event_push("key:b");
        expect(hua_px_drops_push(0, (char*)memcpy(calloc(1, 8), "/c", 2), 0), 0, "a full ring refuses a drop and says so");
        while (hua_px_event_pop(e, sizeof(e))) {}
    }
    /* the display scale */
    expect(hua_px_dpi_percent(96), 100, "96 dpi"); expect(hua_px_dpi_percent(120), 125, "120 dpi");
    expect(hua_px_dpi_percent(144), 150, "144 dpi"); expect(hua_px_dpi_percent(192), 200, "192 dpi");
    expect(hua_px_dpi_percent(0), 100, "no dpi"); expect(hua_px_dpi_percent(100000), 400, "absurd dpi");
    expect(hua_px_xft_percent("Xft.antialias:\t1\nXft.dpi:\t168\n"), 175, "Xft.dpi line");
    expect(hua_px_xft_percent("Other.Xft.dpi:\t168\n"), 100, "another name");
    expect(hua_px_xft_percent(""), 100, "no resources");
    /* relative motion adds up while it is the newest event */
    hua_px_rel_push(0, 3, -2, 0); hua_px_rel_push(0, 4, 5, 0); hua_px_rel_push(2, 1, 1, 0); hua_px_rel_push(0, 1, 0, 0);
    expect(hua_px_event_pop(out, sizeof(out)) && strcmp(out, "rel:7,3") == 0, 1, "two moves, one event");
    expect(hua_px_event_pop(out, sizeof(out)) && strcmp(out, "w2:rel:1,1") == 0, 1, "another window's own");
    expect(hua_px_event_pop(out, sizeof(out)) && strcmp(out, "rel:1,0") == 0, 1, "order kept");
    /* the Windows clipboard picture */
    uint8_t pic[3 * 2 * 4], *back;
    for (int i = 0; i < (int)sizeof(pic); i++) pic[i] = (uint8_t)(i * 11 + 3);
    size_t len = 0;
    int pw = 0, ph = 0;
    uint8_t* dib = hua_px_dib_encode(pic, 3, 2, &len);
    expect((long long)len, 124 + 24, "dib length");
    back = hua_px_dib_decode(dib, len, &pw, &ph);
    expect(back && pw == 3 && ph == 2 && memcmp(back, pic, sizeof(pic)) == 0, 1, "dib there and back");
    free(back);
    expect(hua_px_dib_decode(dib, len - 1, &pw, &ph) == NULL, 1, "dib cut short");
    free(dib);
    /* a 24 bit one with a 40 byte header: 1 x 2, rows bottom up, padded to 4 bytes */
    uint8_t old[48] = { 40, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 1, 0, 24, 0 };
    memcpy(old + 40, "\x01\x02\x03\x00\x04\x05\x06\x00", 8);
    back = hua_px_dib_decode(old, sizeof(old), &pw, &ph);
    expect(back && pw == 1 && ph == 2 && memcmp(back, "\x06\x05\x04\xff\x03\x02\x01\xff", 8) == 0, 1, "24 bit dib");
    free(back);
#if !defined(_WIN32) && !defined(__APPLE__)
    uint8_t* png = hua_px_png_encode(pic, 3, 2, &len);
    back = png ? hua_px_png_decode(png, len, &pw, &ph) : NULL;
    expect(back && pw == 3 && ph == 2 && memcmp(back, pic, sizeof(pic)) == 0, 1, "png there and back");
    free(back);
    expect(png && hua_px_png_decode(png, len / 2, &pw, &ph) == NULL, 1, "png cut short");
    free(png);
#endif
    int64_t scr[8] = { 0, 0, 1920, 1040, 1920, 0, 1280, 1024 };
    int64_t r[4] = { 5000, 5000, 800, 600 };
    hua_px_fit_rect(r, scr, 8);
    expect(r[0], 560, "centred x"); expect(r[1], 220, "centred y");
    int64_t k[4] = { 2100, 100, 800, 600 };
    hua_px_fit_rect(k, scr, 8);
    expect(k[0], 2100, "second screen kept");
    int64_t z[4] = { 9, 9, 9, 9 };
    hua_px_fit_rect(z, scr, 0);
    expect(z[0] + z[1] + z[2] + z[3], 36, "no screens: untouched");
    int64_t huge[4] = { 9000000000000000000LL, -9000000000000000000LL, 9000000000000000000LL, 1 };
    hua_px_fit_rect(huge, scr, 8);
    expect(huge[0] >= 0 && huge[0] + huge[2] <= 1920, 1, "huge values stay on the screen");
    /* sizing grab zone: window 100,100 to 900,700, border 8 (a 100% screen); codes are the Windows HT values */
    expect(hua_px_hit_test(500, 400, 100, 100, 900, 700, 8, 0), 0, "middle: no opinion");
    expect(hua_px_hit_test(100, 400, 100, 100, 900, 700, 8, 0), 10, "left edge");
    expect(hua_px_hit_test(107, 400, 100, 100, 900, 700, 8, 0), 10, "8th pixel in from the left");
    expect(hua_px_hit_test(108, 400, 100, 100, 900, 700, 8, 0), 0, "9th pixel in is not a grab");
    expect(hua_px_hit_test(899, 400, 100, 100, 900, 700, 8, 0), 11, "right edge");
    expect(hua_px_hit_test(500, 100, 100, 100, 900, 700, 8, 0), 12, "top edge (over the title bar too)");
    expect(hua_px_hit_test(500, 699, 100, 100, 900, 700, 8, 0), 15, "bottom edge");
    expect(hua_px_hit_test(100, 100, 100, 100, 900, 700, 8, 0), 13, "top left corner");
    expect(hua_px_hit_test(110, 103, 100, 100, 900, 700, 8, 0), 13, "corner reaches 16 px along the top");
    expect(hua_px_hit_test(103, 112, 100, 100, 900, 700, 8, 0), 13, "corner reaches 16 px along the left");
    expect(hua_px_hit_test(899, 100, 100, 100, 900, 700, 8, 0), 14, "top right corner");
    expect(hua_px_hit_test(100, 699, 100, 100, 900, 700, 8, 0), 16, "bottom left corner");
    expect(hua_px_hit_test(899, 699, 100, 100, 900, 700, 8, 0), 17, "bottom right corner");
    expect(hua_px_hit_test(99, 400, 100, 100, 900, 700, 8, 0), 0, "outside the window");
    expect(hua_px_hit_test(100, 400, 100, 100, 900, 700, 8, 1), 0, "maximized: no resize");
    expect(hua_px_hit_test(100, 400, 100, 100, 900, 700, 0, 0), 0, "border 0: no opinion");
    expect(hua_px_hit_test(115, 400, 100, 100, 900, 700, 16, 0), 10, "200% screen: 16 px border");
    expect(hua_px_hit_test(111, 400, 100, 100, 900, 700, 12, 0), 10, "150% screen: 12 px border");
    expect(hua_px_hit_test(-1995, 400, -2000, 100, -1200, 700, 8, 0), 10, "window on a monitor left of the main one");
    /* Enter key events: Shift+Enter and Ctrl+Enter are not plain Enter (P3-23) */
    char ek[40];
    hua_px_enter_event(0, 0, ek, sizeof(ek)); expect(strcmp(ek, "key:ENTER") == 0, 1, "Enter");
    hua_px_enter_event(1, 0, ek, sizeof(ek)); expect(strcmp(ek, "key:SHIFT_ENTER") == 0, 1, "Shift+Enter");
    hua_px_enter_event(0, 1, ek, sizeof(ek)); expect(strcmp(ek, "key:CTRL_ENTER") == 0, 1, "Ctrl+Enter");
    hua_px_enter_event(1, 1, ek, sizeof(ek)); expect(strcmp(ek, "key:CTRL_ENTER") == 0, 1, "Ctrl wins over Shift");
    /* key names: (key, mods, types a character) -> the event and its mods; the same table on every system */
    {
        static const struct { const char* name; int mods, typed; const char* ev; int emods; } ks[] = {
            { "a", 0, 1, "key:a", 0 }, { "a", 1, 1, "key:a", 1 }, { "a", 2, 0, "key:CTRL_A", 2 }, { "a", 6, 1, "key:a", 0 }, { "a", 7, 1, "key:a", 1 },
            { "s", 2, 0, "key:CTRL_S", 2 }, { "z", 3, 0, "key:CTRL_Z", 3 }, { "f", 4, 0, "key:ALT_F", 4 }, { "f", 4, 1, "key:f", 0 }, { "t", 6, 0, "key:CTRL_ALT_T", 6 },
            { "1", 0, 1, "key:1", 0 }, { "1", 1, 1, "key:1", 1 }, { "1", 2, 0, "key:CTRL_1", 2 }, { "=", 1, 1, "key:=", 1 }, { "=", 2, 0, "key:CTRL_=", 2 },
            { "\\", 0, 1, "key:\\", 0 }, { "+", 4, 0, "key:ALT_+", 4 }, { "LEFT", 2, 0, "key:LEFT", 2 }, { "LEFT", 7, 0, "key:LEFT", 7 }, { "SPACE", 2, 0, "key:SPACE", 2 },
            { "SPACE", 4, 1, "key:SPACE", 0 }, { "F10", 4, 0, "key:F10", 4 }, { "TAB", 0, 0, "key:TAB", 0 }, { "TAB", 1, 0, "key:SHIFT_TAB", 1 }, { "TAB", 2, 0, "key:TAB", 2 },
            { "ENTER", 4, 0, "key:ENTER", 4 }, { "ENTER", 1, 0, "key:SHIFT_ENTER", 1 }, { "ENTER", 3, 0, "key:CTRL_ENTER", 3 }, { "INSERT", 1, 0, "key:INSERT", 1 } };
        char kb[40], why[120];
        for (size_t i = 0; i < sizeof(ks) / sizeof(ks[0]); i++) {
            int m = hua_px_key_event(ks[i].name, ks[i].mods, ks[i].typed, kb, sizeof(kb));
            if (strcmp(kb, ks[i].ev) || m != ks[i].emods) { printf("WRONG key %s mods %d typed %d: got %s mods %d, want %s mods %d\n", ks[i].name, ks[i].mods, ks[i].typed, kb, m, ks[i].ev, ks[i].emods); bad = 1; }
            expect(hua_px_key_refused(kb, 0, why, sizeof(why)), 0, "the fake takes what a window sends");
        }
        static const char* const wrong[] = { "key:", "keyup:", "key:A", "key:F13", "key:F0", "key:PAGE_DOWN", "key:CTRL_UP", "key:SHIFT_LEFT", "key:ALT_ENTER", "key:CTRL_s",
            "key:ALT_CTRL_S", "key:CTRL_", "key: ", "key:ab", "key:\xc3\xa9", "key:CAPSLOCK", "key:MINUS", "keyup:CTRL_S", "keyup:SHIFT_TAB", "keyup:A", "w2:key:CTRL_SHIFT_Z", "w2:keyup:F13" };
        for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) if (!hua_px_key_refused(wrong[i], 0, why, sizeof(why)) || !strstr(why, "ui.fake: no real window sends key")) { printf("WRONG %s is accepted by the fake\n", wrong[i]); bad = 1; }
        expect(hua_px_key_refused("w2:key:s", 4, why, sizeof(why)) && !strcmp(why, "ui.fake: with Alt held a real window sends key:ALT_S"), 1, "a plain letter with Alt held");
        expect(hua_px_key_refused("key:CTRL_A", 0, why, sizeof(why)) + hua_px_key_refused("key:UP", 6, why, sizeof(why)) + hua_px_key_refused("keyup:s", 2, why, sizeof(why)) + hua_px_key_refused("text:key:A", 2, why, sizeof(why)), 0, "nothing else about mods is checked");
        /* press and release pair up by the physical key, whatever is held at the release */
        #define NEXT(text, m) do { char g[64] = ""; hua_px_event_pop(g, sizeof(g)); if (strcmp(g, text) || hua_px_last_mods() != (m)) { printf("WRONG line %d: got %s mods %d, want %s mods %d\n", __LINE__, g, hua_px_last_mods(), text, m); bad = 1; } } while (0)
        hua_px_key_down(0, 37, "CTRL", 0, 0); NEXT("key:CTRL", 2);
        hua_px_key_down(0, 37, "CTRL", 2, 0); expect(hua_px_event_count(), 0, "a held Ctrl does not repeat");
        hua_px_key_down(0, 39, "s", 2, 0); NEXT("key:CTRL_S", 2);
        hua_px_key_down(0, 39, "s", 2, 0); NEXT("key:CTRL_S", 2);
        hua_px_key_up(0, 37, 2); NEXT("keyup:CTRL", 0);
        hua_px_key_up(0, 39, 0); NEXT("keyup:s", 0);
        hua_px_key_up(0, 39, 0); expect(hua_px_event_count(), 0, "one keyup for each press");
        hua_px_key_down(0, 23, "TAB", 1, 0); NEXT("key:SHIFT_TAB", 1);
        hua_px_key_up(0, 23, 1); NEXT("keyup:TAB", 1);
        /* left and right Shift are one key */
        hua_px_key_down(0, 50, "SHIFT", 0, 0); NEXT("key:SHIFT", 1);
        hua_px_key_down(0, 62, "SHIFT", 1, 0); hua_px_key_up(0, 50, 1); expect(hua_px_event_count(), 0, "the second Shift, and the first one's release, are silent");
        hua_px_key_up(0, 62, 1); NEXT("keyup:SHIFT", 0);
        /* focus loss releases that window's keys only, the modifiers last */
        hua_px_key_down(2, 50, "SHIFT", 0, 0); hua_px_key_down(2, 38, "a", 1, 1); hua_px_key_down(0, 40, "d", 0, 1);
        NEXT("w2:key:SHIFT", 1); NEXT("w2:key:a", 1); NEXT("key:d", 0);
        hua_px_keys_release(2, 1); NEXT("w2:keyup:a", 1); NEXT("w2:keyup:SHIFT", 0);
        hua_px_key_up(2, 38, 0); expect(hua_px_event_count(), 0, "already released");
        hua_px_keys_forget(-1); hua_px_key_up(0, 40, 0); expect(hua_px_event_count(), 0, "a closed window's keys are forgotten");
        #undef NEXT
    }
    /* pointer moves: rate limit, never lose the newest position, drag vs move, no duplicates (P3-20) */
    PxMove mv; char me[64];
    memset(&mv, 0, sizeof(mv));
    expect(hua_px_move_note(&mv, 10, 10, 0, 1000, me, sizeof(me)) && strcmp(me, "move:10,10") == 0, 1, "first move goes at once");
    expect(hua_px_move_note(&mv, 11, 10, 0, 1005, me, sizeof(me)), 0, "5 ms later: held back");
    expect(hua_px_move_note(&mv, 12, 10, 0, 1008, me, sizeof(me)), 0, "still held, newest replaces older");
    expect(hua_px_move_flush(&mv, 1010, 0, me, sizeof(me)), 0, "flush before the interval: nothing");
    expect(hua_px_move_flush(&mv, 1016, 0, me, sizeof(me)) && strcmp(me, "move:12,10") == 0, 1, "after 16 ms the newest goes");
    expect(hua_px_move_flush(&mv, 1100, 0, me, sizeof(me)), 0, "nothing pending");
    expect(hua_px_move_note(&mv, 12, 10, 0, 1200, me, sizeof(me)), 0, "same position again: not repeated");
    expect(hua_px_move_note(&mv, 12, 10, 1, 1300, me, sizeof(me)) && strcmp(me, "drag:12,10") == 0, 1, "button held: drag, even at the same place");
    expect(hua_px_move_note(&mv, 20, 30, 1, 1302, me, sizeof(me)), 0, "drag held back too");
    expect(hua_px_move_flush(&mv, 1303, 1, me, sizeof(me)) && strcmp(me, "drag:20,30") == 0, 1, "forced flush (before up) sends it now");
    expect(hua_px_move_note(&mv, -5, 400, 0, 1400, me, sizeof(me)) && strcmp(me, "move:-5,400") == 0, 1, "negative coordinates (outside while captured)");
    hua_px_move_reset(&mv);
    expect(hua_px_move_note(&mv, -5, 400, 0, 1401, me, sizeof(me)), 1, "after reset the same position goes again");
    /* modifier keys travel with the event that was produced (P3-20b): popping an event makes its mods the current ones */
    {
        char eo[64];
        hua_px_event_push_m("click:1,1", 5);   /* shift + alt */
        hua_px_event_push_m("up:1,1", 2);      /* ctrl */
        hua_px_event_push_m("move:2,2", 0);
        expect(hua_px_last_mods(), 0, "no event popped yet: mods 0");
        hua_px_event_pop(eo, sizeof(eo)); expect(hua_px_last_mods(), 5, "click: shift + alt");
        hua_px_event_pop(eo, sizeof(eo)); expect(hua_px_last_mods(), 2, "up: ctrl (the click's mods are gone)");
        hua_px_event_pop(eo, sizeof(eo)); expect(hua_px_last_mods(), 0, "move: none");
        hua_px_event_push("key:a");             /* plain push stamps the fake/default mods */
        hua_px_set_fake_mods(7);
        hua_px_event_push("click:3,3");
        hua_px_event_pop(eo, sizeof(eo)); expect(hua_px_last_mods(), 0, "pushed before fake_mods: 0");
        hua_px_event_pop(eo, sizeof(eo)); expect(hua_px_last_mods(), 7, "pushed after fake_mods(7): 7");
        hua_px_set_fake_mods(0);
        hua_px_event_pop(eo, sizeof(eo)); /* empty: mods stay */
        expect(hua_px_last_mods(), 7, "empty pop leaves the last mods alone");
    }
    /* double-click: second press within the time and the distance; a third press starts over (P3-20b) */
    {
        PxClick dc;
        memset(&dc, 0, sizeof(dc));
        expect(hua_px_dclick_note(&dc, 50, 50, 1000, 500, 2, 2), 0, "first press is a single click");
        expect(hua_px_dclick_note(&dc, 51, 49, 1300, 500, 2, 2), 1, "second press 300 ms later, 1 px away: double");
        expect(hua_px_dclick_note(&dc, 51, 49, 1400, 500, 2, 2), 0, "third press right after a double: single again");
        expect(hua_px_dclick_note(&dc, 51, 49, 1900, 500, 2, 2), 1, "fourth press within time of the third: double");
        expect(hua_px_dclick_note(&dc, 10, 10, 2000, 500, 2, 2), 0, "new place: single");
        expect(hua_px_dclick_note(&dc, 10, 13, 2100, 500, 2, 2), 0, "3 px away (limit 2): single, and it is the new first press");
        expect(hua_px_dclick_note(&dc, 10, 13, 2600, 500, 2, 2), 1, "exactly 500 ms later: double (limit is inclusive)");
        expect(hua_px_dclick_note(&dc, 10, 13, 3101, 500, 2, 2), 0, "501 ms after a double: single");
        expect(hua_px_dclick_note(&dc, 10, 13, 3700, 500, 2, 2), 0, "600 ms later: too slow, single");
        hua_px_dclick_reset(&dc);
        expect(hua_px_dclick_note(&dc, 10, 13, 3750, 500, 2, 2), 0, "after reset the press is a first press");
        expect(hua_px_dclick_note(&dc, 10, 13, 3700, 500, 2, 2), 0, "clock going backwards: single, no crash");
    }
    /* resize: only the newest pending size matters (P3-20c); and a manual edge drag computes the window rectangle */
    {
        char eo[64]; int rc[4];
        hua_px_event_push_m("click:1,1", 1);
        hua_px_event_push_m("resize:100,100", 0);
        hua_px_event_push_m("move:2,2", 0);
        hua_px_event_push_m("resize:110,100", 0);
        hua_px_event_put_latest("resize:", "resize:120,130", 2);
        expect(hua_px_event_count(), 3, "older pending resizes dropped, newest kept: 3 events");
        hua_px_event_pop(eo, sizeof(eo)); expect(strcmp(eo, "click:1,1") == 0, 1, "order kept: click first");
        expect(hua_px_last_mods(), 1, "click mods kept");
        hua_px_event_pop(eo, sizeof(eo)); expect(strcmp(eo, "move:2,2") == 0, 1, "then move");
        hua_px_event_pop(eo, sizeof(eo)); expect(strcmp(eo, "resize:120,130") == 0, 1, "newest size last");
        expect(hua_px_last_mods(), 2, "the new resize carries its own mods");
        hua_px_event_put_latest("resize:", "resize:5,5", 0);
        expect(hua_px_event_count(), 1, "none pending: it is just pushed");
        hua_px_event_pop(eo, sizeof(eo));
        /* edge drag: window 100,100 .. 500,400; hit codes 10 left, 11 right, 12 top, 13 top-left, 14 top-right, 15 bottom, 16 bottom-left, 17 bottom-right */
        hua_px_size_rect(11, 100, 100, 500, 400, 30, 99, 200, 150, rc); expect(rc[2], 530, "right edge +30");
        expect(rc[0] == 100 && rc[1] == 100 && rc[3] == 400, 1, "right edge: others stay");
        hua_px_size_rect(10, 100, 100, 500, 400, -40, 7, 200, 150, rc); expect(rc[0], 60, "left edge -40 grows");
        expect(rc[2] == 500 && rc[1] == 100, 1, "left edge: right stays");
        hua_px_size_rect(10, 100, 100, 500, 400, 390, 0, 200, 150, rc); expect(rc[0], 300, "left edge cannot pass min width (right-200)");
        hua_px_size_rect(17, 100, 100, 500, 400, -400, -400, 200, 150, rc); expect(rc[2] == 300 && rc[3] == 250, 1, "bottom-right stops at the minimum size");
        hua_px_size_rect(13, 100, 100, 500, 400, 20, 30, 200, 150, rc); expect(rc[0] == 120 && rc[1] == 130 && rc[2] == 500 && rc[3] == 400, 1, "top-left moves two edges");
        hua_px_size_rect(12, 100, 100, 500, 400, 50, 500, 200, 150, rc); expect(rc[1] == 250 && rc[0] == 100, 1, "top edge stops at min height, x ignored");
        hua_px_size_rect(16, 100, 100, 500, 400, -10, 10, 200, 150, rc); expect(rc[0] == 90 && rc[3] == 410, 1, "bottom-left");
        hua_px_size_rect(14, 100, 100, 500, 400, 10, -10, 200, 150, rc); expect(rc[2] == 510 && rc[1] == 90, 1, "top-right");
        hua_px_size_rect(15, 100, 100, 500, 400, 99, 25, 200, 150, rc); expect(rc[3] == 425 && rc[2] == 500, 1, "bottom edge");
    }
    /* dirname for sys.app_dir (P3-24) */
    char dn[64];
    hua_px_dirname("/usr/bin/hua", dn, sizeof(dn)); expect(strcmp(dn, "/usr/bin") == 0, 1, "unix dir");
    hua_px_dirname("C:\\Users\\Joe\\Hooah\\bin\\hua.exe", dn, sizeof(dn)); expect(strcmp(dn, "C:\\Users\\Joe\\Hooah\\bin") == 0, 1, "windows dir");
    hua_px_dirname("C:\\hua.exe", dn, sizeof(dn)); expect(strcmp(dn, "C:\\") == 0, 1, "drive root keeps its separator");
    hua_px_dirname("/hua", dn, sizeof(dn)); expect(strcmp(dn, "/") == 0, 1, "unix root");
    hua_px_dirname("hua", dn, sizeof(dn)); expect(strcmp(dn, ".") == 0, 1, "no separator");
    hua_px_dirname("/a//b//c", dn, sizeof(dn)); expect(strcmp(dn, "/a//b") == 0, 1, "double separators inside kept, trailing ones cut");
    hua_px_dirname("/a/b//c", dn, sizeof(dn)); expect(strcmp(dn, "/a/b") == 0, 1, "separator run before the name");
    hua_px_dirname("/usr/bin/hua", dn, 5); expect(strcmp(dn, "/usr") == 0, 1, "short buffer cuts, never overruns");
    if (!bad) printf("ui_px_logic ok\n");
    return bad;
}
