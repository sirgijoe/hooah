/* shim.c: the C half of nativedemo. Only hua_plugin.h and the C library; every function a native rule needs is hp_nativedemo_<rule>.
   The prototypes come from nativedemo.gen.h (force-included by the driver), so a signature that differs from
   nativedemo_raw.hua does not compile. Everything else here is static. */
#ifndef _WIN32
#define _GNU_SOURCE 1
#include <fcntl.h>
#include <unistd.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"

static int64_t g_calls = 0;   /* calls that reached C */
static int64_t g_live = 0;    /* counters alive */

typedef struct { int64_t n; } Counter;

int32_t hp_nativedemo_add(HpCall* c, int64_t a0, int64_t a1, int64_t* a2) {
    g_calls++;
    if ((a1 > 0 && a0 > INT64_MAX - a1) || (a1 < 0 && a0 < INT64_MIN - a1)) { hp_fail(c, 1, "overflow", -1); return 1; }
    *a2 = a0 + a1;
    return 0;
}

int32_t hp_nativedemo_scale(HpCall* c, double a0, double a1, double* a2) { (void)c; g_calls++; *a2 = a0 * a1; return 0; }
int32_t hp_nativedemo_is_even(HpCall* c, int64_t a0, int32_t* a1) { (void)c; g_calls++; *a1 = (a0 % 2 == 0); return 0; }

int32_t hp_nativedemo_upper(HpCall* c, const char* a0, int64_t a1) {
    g_calls++;
    char* buf = (char*)malloc((size_t)a1 + 1);
    if (!buf) { hp_fail(c, 2, "out of memory", -1); return 2; }
    for (int64_t i = 0; i < a1; i++) buf[i] = (a0[i] >= 'a' && a0[i] <= 'z') ? (char)(a0[i] - 32) : a0[i];
    hp_text(c, buf, a1);   /* copied by the runtime before this returns */
    free(buf);
    return 0;
}

int32_t hp_nativedemo_first_word(HpCall* c, const char* a0, int64_t a1) {
    g_calls++;
    int64_t i = 0;
    while (i < a1 && a0[i] != ' ') i++;
    if (i == 0) { hp_absent(c); return 0; }
    hp_text(c, a0, i);
    return 0;
}

int32_t hp_nativedemo_sum_bytes(HpCall* c, const uint8_t* a0, int64_t a1, int64_t* a2) {
    (void)c; g_calls++;
    int64_t s = 0;
    for (int64_t i = 0; i < a1; i++) s += a0[i];
    *a2 = s;
    return 0;
}

int32_t hp_nativedemo_make_bytes(HpCall* c, int64_t a0) {
    g_calls++;
    if (a0 < 0 || a0 > 1000000) { hp_fail(c, 3, "bad length", -1); return 3; }
    uint8_t* b = (uint8_t*)malloc((size_t)a0 + 1);
    if (!b) { hp_fail(c, 2, "out of memory", -1); return 2; }
    for (int64_t i = 0; i < a0; i++) b[i] = (uint8_t)i;
    hp_bytes(c, b, a0);
    free(b);
    return 0;
}

/* a Buffer: the program's own bytes, changed where they are */
int32_t hp_nativedemo_fill_ramp(HpCall* c, uint8_t* a0, int64_t a1, int64_t a2, int64_t* a3) {
    (void)c; g_calls++;
    for (int64_t i = 0; i < a1; i++) a0[i] = (uint8_t)((uint64_t)a2 + (uint64_t)i);
    *a3 = a1;
    return 0;
}

int32_t hp_nativedemo_same_block(HpCall* c, uint8_t* a0, int64_t a1, uint8_t* a2, int64_t a3, int32_t* a4) {
    (void)c; g_calls++;
    *a4 = (a0 == a2 && a1 == a3);
    return 0;
}

int32_t hp_nativedemo_sum_list(HpCall* c, const HpList* a0, int64_t* a1) {
    (void)c; g_calls++;
    int64_t s = 0;
    for (int64_t i = 0; i < hp_list_len(a0); i++) s += hp_list_int(a0, i);
    *a1 = s;
    return 0;
}

int32_t hp_nativedemo_mean(HpCall* c, const HpList* a0, double* a1) {
    g_calls++;
    int64_t n = hp_list_len(a0);
    if (n == 0) { hp_fail(c, 4, "empty list", -1); return 4; }
    double s = 0;
    for (int64_t i = 0; i < n; i++) s += hp_list_float(a0, i);
    *a1 = s / (double)n;
    return 0;
}

int32_t hp_nativedemo_shout_all(HpCall* c, const HpList* a0) {
    g_calls++;
    for (int64_t i = 0; i < hp_list_len(a0); i++) {
        int64_t n = 0;
        const char* t = hp_list_text(a0, i, &n);
        char* buf = (char*)malloc((size_t)n + 2);
        if (!buf) { hp_fail(c, 2, "out of memory", -1); return 2; }
        for (int64_t k = 0; k < n; k++) buf[k] = (t[k] >= 'a' && t[k] <= 'z') ? (char)(t[k] - 32) : t[k];
        buf[n] = '!';
        hp_push_text(c, buf, n + 1);
        free(buf);
    }
    return 0;
}

int32_t hp_nativedemo_range_list(HpCall* c, int64_t a0) {
    g_calls++;
    for (int64_t i = 0; i < a0 && i < 100000; i++) hp_push_int(c, i);
    return 0;
}

/* the fences: C handing back what Text must never hold */
int32_t hp_nativedemo_bad_text(HpCall* c) { g_calls++; hp_text(c, "ab\xff\xfe", 4); return 0; }
int32_t hp_nativedemo_nul_text(HpCall* c) { g_calls++; hp_text(c, "a\0b", 3); return 0; }
int32_t hp_nativedemo_bad_list(HpCall* c) { g_calls++; hp_push_text(c, "ok", 2); hp_push_text(c, "\xc0\xaf", 2); return 0; }

int32_t hp_nativedemo_fail_with(HpCall* c, int64_t a0, const char* a1, int64_t a2) { g_calls++; hp_fail(c, a0, a1, a2); return 1; }
int32_t hp_nativedemo_fail_silent(HpCall* c) { (void)c; g_calls++; return 1; }
int32_t hp_nativedemo_bad_message(HpCall* c) { g_calls++; hp_fail(c, 9, "bad \xff message", -1); return 1; }

int32_t hp_nativedemo_counter_new(HpCall* c, int64_t a0, void** a1) {
    g_calls++;
    Counter* k = (Counter*)malloc(sizeof(Counter));
    if (!k) { hp_fail(c, 2, "out of memory", -1); return 2; }
    k->n = a0;
    g_live++;
    *a1 = k;
    return 0;
}

int32_t hp_nativedemo_counter_add(HpCall* c, void* a0, int64_t a1, int64_t* a2) {
    (void)c; g_calls++;
    Counter* k = (Counter*)a0;
    k->n += a1;
    *a2 = k->n;
    return 0;
}

int32_t hp_nativedemo_counter_live(HpCall* c, int64_t* a0) { (void)c; g_calls++; *a0 = g_live; return 0; }
void hp_nativedemo_Counter_close(void* h) { free(h); g_live--; }

int32_t hp_nativedemo_calls(HpCall* c, int64_t* a0) { (void)c; *a0 = g_calls; return 0; }   /* does not count itself */

int32_t hp_nativedemo_file_size(HpCall* c, const char* a0, int32_t a1, int64_t* a2) {
    g_calls++;
    (void)a1;   /* read only is all this does */
    FILE* f = NULL;
    HpPin* pin = hp_pin_take(c, a0);   /* a limited folder: open the name from the held folder (hua_plugin.h) */
#ifdef _WIN32
    f = fopen(pin ? hp_pin_path(pin) : a0, "rb");
#else
    if (pin) {
        int fd = openat(hp_pin_dirfd(pin), hp_pin_name(pin), O_RDONLY | O_NOFOLLOW);
        if (fd >= 0 && !(f = fdopen(fd, "rb"))) close(fd);
    } else f = fopen(a0, "rb");
#endif
    hp_pin_free(pin);
    if (!f) { hp_fail(c, 5, "cannot open the file", -1); return 5; }
    fseek(f, 0, SEEK_END);
    *a2 = (int64_t)ftell(f);
    fclose(f);
    return 0;
}

int32_t hp_nativedemo_size_by_name(HpCall* c, const char* a0, int32_t a1, int64_t* a2) {
    g_calls++;
    (void)a1;
    FILE* f = fopen(a0, "rb");
    if (!f) { hp_fail(c, 5, "cannot open the file", -1); return 5; }
    fseek(f, 0, SEEK_END);
    *a2 = (int64_t)ftell(f);
    fclose(f);
    return 0;
}

int32_t hp_nativedemo_can_write(HpCall* c, const char* a0, int32_t a1, int32_t* a2) { (void)c; (void)a0; g_calls++; *a2 = a1; return 0; }

int32_t hp_nativedemo_must_not_fail(HpCall* c, int64_t a0, int64_t* a1) {
    g_calls++;
    if (a0 < 0) { hp_fail(c, 6, "negative", -1); return 6; }
    *a1 = a0 * 2;
    return 0;
}
