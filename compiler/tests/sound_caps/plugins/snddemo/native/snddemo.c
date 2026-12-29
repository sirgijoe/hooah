/* snddemo.c: answers fixed numbers, so that the test shows this C runs only for the real capabilities. It touches no device. */
#include <stdint.h>
#include "hua_plugin.h"

int32_t hp_snddemo_outs(HpCall* c, int64_t* out) { (void)c; *out = 11; return 0; }
int32_t hp_snddemo_mics(HpCall* c, int64_t* out) { (void)c; *out = 22; return 0; }
int32_t hp_snddemo_ports(HpCall* c, int64_t add, int64_t* out) { (void)c; *out = 33 + add; return 0; }
int32_t hp_snddemo_beep(HpCall* c) { (void)c; return 0; }
