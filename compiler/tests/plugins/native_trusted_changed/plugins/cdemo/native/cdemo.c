/* cdemo.c: a 40-line shim for the native route fixtures. Only hua_plugin.h, a plugin header and the C library. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"
#include "factor.h"

typedef struct { int64_t sum; } Acc;

int32_t hp_cdemo_add(HpCall* c, int64_t a0, int64_t a1, int64_t* a2) {
    if (a1 > 0 && a0 > INT64_MAX - a1) { hp_fail(c, 1, "overflow", -1); return 1; }
    *a2 = a0 + a1;
    return 0;
}

int32_t hp_cdemo_shout(HpCall* c, const char* a0, int64_t a1) {
    char* b = (char*)malloc((size_t)a1 + 2);
    if (!b) { hp_fail(c, 2, "out of memory", -1); return 2; }
    for (int64_t i = 0; i < a1; i++) b[i] = (a0[i] >= 'a' && a0[i] <= 'z') ? (char)(a0[i] - 32) : a0[i];
    b[a1] = '!';
    hp_text(c, b, a1 + 1);
    free(b);
    return 0;
}

int32_t hp_cdemo_total(HpCall* c, const uint8_t* a0, int64_t a1, int64_t* a2) {
    (void)c;
    int64_t s = 0;
    for (int64_t i = 0; i < a1; i++) s += a0[i];
    *a2 = s;
    return 0;
}

int32_t hp_cdemo_scaled(HpCall* c, int64_t a0, int64_t* a1) { (void)c; *a1 = CDEMO_SCALE(a0) + (int64_t)sqrt(0.0); return 0; }

int32_t hp_cdemo_acc_new(HpCall* c, int64_t a0, void** a1) {
    Acc* a = (Acc*)malloc(sizeof(Acc));
    if (!a) { hp_fail(c, 2, "out of memory", -1); return 2; }
    a->sum = a0;
    *a1 = a;
    return 0;
}

int32_t hp_cdemo_acc_add(HpCall* c, void* a0, int64_t a1, int64_t* a2) { (void)c; ((Acc*)a0)->sum += a1; *a2 = ((Acc*)a0)->sum; return 0; }
void hp_cdemo_Acc_close(void* h) { free(h); }

/* edited after it was pinned and trusted */
