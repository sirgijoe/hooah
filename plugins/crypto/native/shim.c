/* shim.c: the C half of the crypto plugin. Everything but the hp_crypto_* functions is static.
   - mix: scryptROMix (RFC 7914, sections 3 to 5) over the p blocks of B. The two PBKDF2 steps around it are Hooah's own
     hash.pbkdf2_sha256_raw.
   - ed25519: the RFC 8032 check of the vendored Monocypher (../vendor/monocypher, unchanged).
   RSA and ECDSA are not here: they are in the tls plugin, next to the one copy of Mbed TLS (its native/checksig.c).

   The working memory of scrypt (128 * N * r bytes) is wiped before it is freed. Which parts of it are read depends on the password; that
   is how scrypt is defined, and a program on the same computer that can watch the processor's cache could learn something from it.
   Failure codes: 1 a parameter is outside the bounds, 2 out of memory, 3 the Ed25519 key is not usable. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"
#include "monocypher-ed25519.h"

/* the same bounds as crypto.hua, which gives the caller the readable error; also here, so that the C code is safe on its own */
#define LN_MAX 20
#define R_MAX 32
#define P_MAX 16
#define MEM_MAX (INT64_C(1) << 21)    /* N * r:     256 MiB of memory */
#define WORK_MAX (INT64_C(1) << 22)   /* N * r * p: 4 times the work of the default */

#define ROTL(a, b) (((a) << (b)) | ((a) >> (32 - (b))))

static int32_t fail(HpCall* c, int64_t code, const char* why) { hp_fail(c, code, why, -1); return 1; }
static uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

/* a memset that the compiler may not drop although the memory is freed next */
static void* (*const volatile wipe_with)(void*, int, size_t) = memset;
static void wipe(void* p, size_t n) { wipe_with(p, 0, n); }

/* b = Salsa20/8(b xor in) */
static void xor_salsa8(uint32_t b[16], const uint32_t in[16]) {
    uint32_t x[16]; int i;
    for (i = 0; i < 16; i++) x[i] = b[i] ^= in[i];
    for (i = 0; i < 8; i += 2) {
        x[ 4] ^= ROTL(x[ 0] + x[12],  7);  x[ 8] ^= ROTL(x[ 4] + x[ 0],  9);  x[12] ^= ROTL(x[ 8] + x[ 4], 13);  x[ 0] ^= ROTL(x[12] + x[ 8], 18);
        x[ 9] ^= ROTL(x[ 5] + x[ 1],  7);  x[13] ^= ROTL(x[ 9] + x[ 5],  9);  x[ 1] ^= ROTL(x[13] + x[ 9], 13);  x[ 5] ^= ROTL(x[ 1] + x[13], 18);
        x[14] ^= ROTL(x[10] + x[ 6],  7);  x[ 2] ^= ROTL(x[14] + x[10],  9);  x[ 6] ^= ROTL(x[ 2] + x[14], 13);  x[10] ^= ROTL(x[ 6] + x[ 2], 18);
        x[ 3] ^= ROTL(x[15] + x[11],  7);  x[ 7] ^= ROTL(x[ 3] + x[15],  9);  x[11] ^= ROTL(x[ 7] + x[ 3], 13);  x[15] ^= ROTL(x[11] + x[ 7], 18);
        x[ 1] ^= ROTL(x[ 0] + x[ 3],  7);  x[ 2] ^= ROTL(x[ 1] + x[ 0],  9);  x[ 3] ^= ROTL(x[ 2] + x[ 1], 13);  x[ 0] ^= ROTL(x[ 3] + x[ 2], 18);
        x[ 6] ^= ROTL(x[ 5] + x[ 4],  7);  x[ 7] ^= ROTL(x[ 6] + x[ 5],  9);  x[ 4] ^= ROTL(x[ 7] + x[ 6], 13);  x[ 5] ^= ROTL(x[ 4] + x[ 7], 18);
        x[11] ^= ROTL(x[10] + x[ 9],  7);  x[ 8] ^= ROTL(x[11] + x[10],  9);  x[ 9] ^= ROTL(x[ 8] + x[11], 13);  x[10] ^= ROTL(x[ 9] + x[ 8], 18);
        x[12] ^= ROTL(x[15] + x[14],  7);  x[13] ^= ROTL(x[12] + x[15],  9);  x[14] ^= ROTL(x[13] + x[12], 13);  x[15] ^= ROTL(x[14] + x[13], 18);
    }
    for (i = 0; i < 16; i++) b[i] += x[i];
}

/* out = scryptBlockMix(in); both are 32 * r words and do not overlap */
static void block_mix(const uint32_t* in, uint32_t* out, size_t r) {
    uint32_t x[16]; size_t i;
    memcpy(x, in + (2 * r - 1) * 16, 64);
    for (i = 0; i < r; i++) {
        xor_salsa8(x, in + i * 32);      memcpy(out + i * 16, x, 64);
        xor_salsa8(x, in + i * 32 + 16); memcpy(out + (r + i) * 16, x, 64);
    }
}

/* scryptROMix on one block of 128 * r bytes; v holds n blocks, xy two */
static void ro_mix(uint8_t* b, size_t r, size_t n, uint32_t* v, uint32_t* xy) {
    size_t w = 32 * r, i, k; uint32_t* x = xy; uint32_t* y = xy + w; uint32_t* t;
    for (k = 0; k < w; k++) v[k] = le32(b + 4 * k);
    for (i = 1; i < n; i++) block_mix(v + (i - 1) * w, v + i * w, r);
    block_mix(v + (n - 1) * w, x, r);
    for (i = 0; i < n; i++) {
        /* n is a power of two, at most 2^20, so the low word of Integerify is enough */
        const uint32_t* vj = v + (x[w - 16] & (uint32_t)(n - 1)) * w;
        for (k = 0; k < w; k++) x[k] ^= vj[k];
        block_mix(x, y, r);
        t = x; x = y; y = t;
    }
    for (k = 0; k < w; k++) put32(b + 4 * k, x[k]);
}

int32_t hp_crypto_mix(HpCall* c, const uint8_t* b, int64_t bn, int64_t ln, int64_t r, int64_t p) {
    size_t block, vn, i; uint8_t* out; uint32_t* v; uint32_t* xy;
    if (ln < 1 || ln > LN_MAX || r < 1 || r > R_MAX || p < 1 || p > P_MAX || ln >= 16 * r || (r << ln) > MEM_MAX || (r << ln) * p > WORK_MAX ||
        bn != 128 * r * p) return fail(c, 1, "scrypt parameters outside the bounds");
    block = (size_t)(128 * r); vn = block << ln;
    out = (uint8_t*)malloc((size_t)bn); v = (uint32_t*)malloc(vn); xy = (uint32_t*)malloc(2 * block);
    if (!out || !v || !xy) { free(out); free(v); free(xy); return fail(c, 2, "not enough memory"); }
    memcpy(out, b, (size_t)bn);
    for (i = 0; i < (size_t)p; i++) ro_mix(out + i * block, (size_t)r, (size_t)1 << ln, v, xy);
    hp_bytes(c, out, bn);
    wipe(out, (size_t)bn); wipe(v, vn); wipe(xy, 2 * block);
    free(out); free(v); free(xy);
    return 0;
}

/* Every encoding of the points of order 1, 2, 4 and 8, without the sign bit. With such a key a signature can be right for many messages;
   Monocypher leaves refusing them to its caller. */
static const uint8_t SMALL_ORDER[7][32] = {
    {0x00},
    {0x01},
    {0x26, 0xe8, 0x95, 0x8f, 0xc2, 0xb2, 0x27, 0xb0, 0x45, 0xc3, 0xf4, 0x89, 0xf2, 0xef, 0x98, 0xf0,
     0xd5, 0xdf, 0xac, 0x05, 0xd3, 0xc6, 0x33, 0x39, 0xb1, 0x38, 0x02, 0x88, 0x6d, 0x53, 0xfc, 0x05},
    {0xc7, 0x17, 0x6a, 0x70, 0x3d, 0x4d, 0xd8, 0x4f, 0xba, 0x3c, 0x0b, 0x76, 0x0d, 0x10, 0x67, 0x0f,
     0x2a, 0x20, 0x53, 0xfa, 0x2c, 0x39, 0xcc, 0xc6, 0x4e, 0xc7, 0xfd, 0x77, 0x92, 0xac, 0x03, 0x7a},
    {0xec, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
     0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
    {0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
     0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
    {0xee, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
     0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f}};

int32_t hp_crypto_ed25519(HpCall* c, const uint8_t* key, int64_t kn, const uint8_t* msg, int64_t mn, const uint8_t* sig, int64_t sn, int32_t* out) {
    int i;
    *out = 0;
    if (kn != 32) return fail(c, 3, "an Ed25519 public key has 32 bytes");
    for (i = 0; i < 7; i++)
        if (memcmp(key, SMALL_ORDER[i], 31) == 0 && (key[31] & 0x7f) == SMALL_ORDER[i][31]) return fail(c, 3, "the Ed25519 public key is a point of small order");
    if (sn != 64) return 0;
    *out = crypto_ed25519_check(sig, key, msg, (size_t)mn) == 0;
    return 0;
}
