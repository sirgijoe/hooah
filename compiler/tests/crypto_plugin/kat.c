/* The test vectors of RFC 7914 for the parts of scrypt: Salsa20/8 (section 8), scryptBlockMix (9) and scryptROMix (10). The parts are static in the
   plugin's shim, so this file includes it. The vectors of scrypt itself are in plugins/crypto/tests/all.hua. */
#include <stdio.h>
#include <string.h>
#include "../../../plugins/crypto/native/shim.c"

/* what the shim needs from the runtime and from Monocypher; not used here */
void hp_fail(HpCall* c, int64_t code, const char* msg, int64_t n) { (void)c; (void)code; (void)msg; (void)n; }
void hp_bytes(HpCall* c, const void* p, int64_t n) { (void)c; (void)p; (void)n; }
int crypto_ed25519_check(const uint8_t s[64], const uint8_t k[32], const uint8_t* m, size_t n) { (void)s; (void)k; (void)m; (void)n; return -1; }

static const char SALSA_IN[] = "7e879a214f3ec9867ca940e641718f26baee555b8c61c1b50df846116dcd3b1dee24f319df9b3d8514121e4b5ac5aa3276021d2909c74829edebc68db8b8c25e";
static const char SALSA_OUT[] = "a41f859c6608cc993b81cacb020cef05044b2181a2fd337dfd7b1c6396682f29b4393168e3c9e6bcfe6bc5b7a06d96bae424cc102c91745c24ad673dc7618f81";
static const char MIX_IN[] =
    "f7ce0b653d2d72a4108cf5abe912ffdd777616dbbb27a70e8204f3ae2d0f6fad89f68f4811d1e87bcc3bd7400a9ffd29094f0184639574f39ae5a1315217bcd7"
    "894991447213bb226c25b54da86370fbcd984380374666bb8ffcb5bf40c254b067d27c51ce4ad5fed829c90b505a571b7f4d1cad6a523cda770e67bceaaf7e89";
static const char BLOCKMIX_OUT[] =
    "a41f859c6608cc993b81cacb020cef05044b2181a2fd337dfd7b1c6396682f29b4393168e3c9e6bcfe6bc5b7a06d96bae424cc102c91745c24ad673dc7618f81"
    "20edc975323881a80540f64c162dcd3c21077cfe5f8d5fe2b1a4168f953678b77d3b3d803b60e4ab920996e59b4d53b65d2a225877d5edf5842cb9f14eefe425";
static const char ROMIX_OUT[] =
    "79ccc193629debca047f0b70604bf6b62ce3dd4a9626e355fafc6198e6ea2b46d58413673b99b029d665c357601fb426a0b2f4bba200ee9f0a43d19b571a9c71"
    "ef1142e65d5a266fddca832ce59faa7cac0b9cf1be2bffca300d01ee387619c4ae12fd4438f203a0e4e1c47ec314861f4e9087cb33396a6873e8f9d2539a4b8e";

static void from_hex(const char* h, uint8_t* b, size_t n) { size_t i; unsigned v; for (i = 0; i < n; i++) { sscanf(h + 2 * i, "%2x", &v); b[i] = (uint8_t)v; } }
static int same(const char* what, const uint8_t* got, const char* want, size_t n) {
    uint8_t w[256]; from_hex(want, w, n);
    if (memcmp(got, w, n) == 0) return 0;
    printf("FAIL %s\n", what); return 1;
}

int main(void) {
    uint8_t b[128]; uint32_t in[32], out[32], v[32 * 16], xy[64], zero[16] = {0}; int i, bad = 0;
    from_hex(SALSA_IN, b, 64); for (i = 0; i < 16; i++) in[i] = le32(b + 4 * i);
    xor_salsa8(in, zero); for (i = 0; i < 16; i++) put32(b + 4 * i, in[i]);
    bad += same("Salsa20/8", b, SALSA_OUT, 64);
    from_hex(MIX_IN, b, 128); for (i = 0; i < 32; i++) in[i] = le32(b + 4 * i);
    block_mix(in, out, 1); for (i = 0; i < 32; i++) put32(b + 4 * i, out[i]);
    bad += same("scryptBlockMix", b, BLOCKMIX_OUT, 128);
    from_hex(MIX_IN, b, 128); ro_mix(b, 1, 16, v, xy);
    bad += same("scryptROMix", b, ROMIX_OUT, 128);
    if (!bad) printf("3 vectors\n");
    return bad;
}
