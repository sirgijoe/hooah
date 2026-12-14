/* fuzz.c: feeds the audio plugin's C straight with damaged files, fast, to be built with ASan/UBSan (compiler/tests/audio_plugin/run.sh).
   usage: fuzz <mutations per file> <seed> file...   Every prefix of each file, then <mutations> random edits (1 to 4 changed bytes, an inserted
   or deleted run, a changed run of bytes, garbage after a prefix, a repeated block) are decoded with a frame limit of 200000. The helpers get random
   shapes too. A crash, a sanitizer report or a decode that returns a handle with inconsistent numbers ends the run with a non-zero exit. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"

/* the host side of hua_plugin.h, enough for the shim: failures and byte results are remembered, nothing else is used */
struct HpCall { int64_t code; int failed; uint8_t* bytes; int64_t nbytes; };
void hp_fail(HpCall* c, int64_t code, const char* msg, int64_t n) { (void)msg; (void)n; c->failed = 1; c->code = code; }
void hp_text(HpCall* c, const char* p, int64_t n) { (void)c; (void)p; (void)n; }
void hp_bytes(HpCall* c, const void* p, int64_t n) { free(c->bytes); c->bytes = (uint8_t*)malloc((size_t)n + 1); memcpy(c->bytes, p, (size_t)n); c->nbytes = n; }
void hp_absent(HpCall* c) { (void)c; }
void hp_push_int(HpCall* c, int64_t v) { (void)c; (void)v; }
void hp_push_float(HpCall* c, double v) { (void)c; (void)v; }
void hp_push_text(HpCall* c, const char* p, int64_t n) { (void)c; (void)p; (void)n; }
int64_t hp_list_len(const HpList* l) { (void)l; return 0; }
int64_t hp_list_int(const HpList* l, int64_t i) { (void)l; (void)i; return 0; }
double hp_list_float(const HpList* l, int64_t i) { (void)l; (void)i; return 0; }
const char* hp_list_text(const HpList* l, int64_t i, int64_t* n) { (void)l; (void)i; (void)n; return ""; }

int32_t hp_audio_decode(HpCall*, const uint8_t*, int64_t, int64_t, void**);
int32_t hp_audio_pcm_channels(HpCall*, void*, int64_t*);
int32_t hp_audio_pcm_rate(HpCall*, void*, int64_t*);
int32_t hp_audio_pcm_frames(HpCall*, void*, int64_t*);
int32_t hp_audio_pcm_samples(HpCall*, void*);
void hp_audio_Pcm_close(void*);
int32_t hp_audio_encode_wav(HpCall*, int64_t, int64_t, const uint8_t*, int64_t);
int32_t hp_audio_to_mono(HpCall*, int64_t, const uint8_t*, int64_t);
int32_t hp_audio_gain(HpCall*, const uint8_t*, int64_t, double);
int32_t hp_audio_resample(HpCall*, int64_t, int64_t, int64_t, const uint8_t*, int64_t);

static uint64_t rs = 88172645463325252ULL;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs; }
static long n_ok = 0, n_fail = 0;

static void one(const uint8_t* p, int64_t n) {
    HpCall c; memset(&c, 0, sizeof c);
    void* h = NULL;
    int32_t rc = hp_audio_decode(&c, p, n, 200000, &h);
    if (rc == 0) {
        int64_t ch, rate, fr; HpCall d; memset(&d, 0, sizeof d);
        hp_audio_pcm_channels(&d, h, &ch); hp_audio_pcm_rate(&d, h, &rate); hp_audio_pcm_frames(&d, h, &fr); hp_audio_pcm_samples(&d, h);
        if (ch < 1 || ch > 8 || rate < 1 || rate > 768000 || fr < 0 || fr > 200000 || d.nbytes != fr * ch * 2) { fprintf(stderr, "inconsistent result ch=%ld rate=%ld frames=%ld bytes=%ld\n", (long)ch, (long)rate, (long)fr, (long)d.nbytes); exit(3); }
        if (d.nbytes) { volatile uint8_t sink = d.bytes[0] ^ d.bytes[d.nbytes - 1]; (void)sink; }
        free(d.bytes);
        hp_audio_Pcm_close(h); n_ok++;
    } else {
        if (c.code < 1 || c.code > 3) { fprintf(stderr, "failure with code %ld\n", (long)c.code); exit(3); }
        n_fail++;
    }
    free(c.bytes);
}

static void helpers(void) {
    uint8_t buf[256]; for (int i = 0; i < 256; i++) buf[i] = (uint8_t)rnd();
    for (int k = 0; k < 40; k++) {
        int64_t ch = (int64_t)(rnd() % 11), n = (int64_t)(rnd() % 200), rin = (int64_t)(rnd() % 800000) , rout = (int64_t)(rnd() % 800000);
        HpCall c; memset(&c, 0, sizeof c); hp_audio_to_mono(&c, ch, buf, n); free(c.bytes);
        memset(&c, 0, sizeof c); hp_audio_encode_wav(&c, ch, rin, buf, n); free(c.bytes);
        memset(&c, 0, sizeof c); hp_audio_resample(&c, ch, rin % 5000 + 1, rout % 5000 + 1, buf, n); free(c.bytes);
        memset(&c, 0, sizeof c); hp_audio_gain(&c, buf, n, (double)((int64_t)(rnd() % 2000) - 1000) / 7.0); free(c.bytes);
    }
}

int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "usage: fuzz <mutations> <seed> file...\n"); return 2; }
    long muts = atol(argv[1]); rs ^= (uint64_t)atol(argv[2]) * 0x9E3779B97F4A7C15ULL; for (int i = 0; i < 8; i++) rnd();
    for (int a = 3; a < argc; a++) {
        FILE* f = fopen(argv[a], "rb"); if (!f) { perror(argv[a]); return 2; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        uint8_t* b = (uint8_t*)malloc((size_t)n + 1); if (fread(b, 1, (size_t)n, f) != (size_t)n) return 2; fclose(f);
        long before = n_ok + n_fail;
        for (long k = 0; k <= n; k++) one(b, k);                       /* every prefix, the whole file last */
        uint8_t* m = (uint8_t*)malloc((size_t)n * 2 + 64);
        for (long it = 0; it < muts; it++) {
            long len = n; memcpy(m, b, (size_t)n);
            switch (rnd() % 7) {
            case 0: { long i = (long)(rnd() % (uint64_t)n); m[i] ^= (uint8_t)(1u << (rnd() % 8)); break; }                      /* one bit */
            case 1: { int c = 1 + (int)(rnd() % 4); while (c--) m[rnd() % (uint64_t)n] = (uint8_t)rnd(); break; }              /* 1 to 4 bytes */
            case 2: { long i = (long)(rnd() % (uint64_t)n), l = 1 + (long)(rnd() % 16); if (i + l > n) l = n - i; memset(m + i, (int)(rnd() & 1 ? 0xFF : 0), (size_t)l); break; }
            case 3: { long i = (long)(rnd() % (uint64_t)n), l = 1 + (long)(rnd() % 16); if (i + l > n) l = n - i; memmove(m + i, m + i + l, (size_t)(n - i - l)); len = n - l; break; }
            case 4: { long i = (long)(rnd() % (uint64_t)n), l = 1 + (long)(rnd() % 16); memmove(m + i + l, m + i, (size_t)(n - i)); for (long q = 0; q < l; q++) m[i + q] = (uint8_t)rnd(); len = n + l; break; }
            case 5: { long i = (long)(rnd() % (uint64_t)n); len = i + (long)(rnd() % 32); if (len > n * 2) len = n * 2; for (long q = i; q < len; q++) m[q] = (uint8_t)rnd(); break; }
            default: { long i = (long)(rnd() % (uint64_t)n), l = 1 + (long)(rnd() % 64); if (i + l > n) l = n - i; memcpy(m + n, m + i, (size_t)l); memmove(m + i + l, m + i, (size_t)(n - i)); len = n + l; break; }
            }
            if (len > n * 2 + 32) len = n * 2 + 32;
            one(m, len);
        }
        free(m); free(b);
        printf("%s: %ld inputs, %ld decoded so far, %ld refused so far\n", argv[a], n_ok + n_fail - before, n_ok, n_fail);
    }
    helpers();
    printf("fuzz done: %ld decoded, %ld refused\n", n_ok, n_fail);
    return 0;
}
