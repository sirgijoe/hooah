/* checksig.c: signature checks with a public key, on the vendored Mbed TLS (its PSA interface). Only `tls.check_signature` calls it, and
   that is there for the `crypto` plugin: a second copy of the library in `crypto` would define the same symbols twice.
   Verification only: no private key is read and nothing is signed.

   Failure codes: 110 the text is not a usable public key, 111 the key is of another type or curve than asked, 105 out of memory,
   112 the library failed. A signature that does not fit is not a failure: the result is 0. */
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"
#include "mbedtls/asn1.h"
#include "mbedtls/pk.h"
#include "psa/crypto.h"

#define E_MEM 105
#define E_KEY 110
#define E_TYPE 111
#define E_LIB 112

#define PEM_MAX 16384
#define RSA_MIN_BITS 2048
#define RSA_MAX_BITS 4096

enum { K_PKCS1 = 1, K_PSS = 2, K_EC_RAW = 3, K_EC_DER = 4 };

/* One DER INTEGER of an ECDSA signature into w bytes, big-endian. Strict (one encoding per number): short length, not negative, no
   needless leading zero. 1 when it is right. */
static int der_int(const uint8_t** p, const uint8_t* end, uint8_t* out, size_t w) {
    const uint8_t* v; size_t n;
    if (end - *p < 3 || (*p)[0] != 0x02) return 0;
    n = (*p)[1]; v = *p + 2;
    if (n == 0 || n > 0x7f || n > (size_t)(end - v)) return 0;
    if (v[0] & 0x80) return 0;
    if (n > 1 && v[0] == 0 && !(v[1] & 0x80)) return 0;
    *p = v + n;
    if (v[0] == 0) { v++; n--; }
    if (n > w) return 0;
    memset(out, 0, w - n);
    memcpy(out + (w - n), v, n);
    return 1;
}

/* SEQUENCE { r, s } with nothing after it. For P-256 and P-384 it is at most 104 bytes, so the length is always one byte. */
static int der_to_raw(const uint8_t* sig, size_t sn, uint8_t* raw, size_t w) {
    const uint8_t* p; const uint8_t* end;
    if (sn < 8 || sig[0] != 0x30 || sig[1] > 0x7f || (size_t)sig[1] != sn - 2) return 0;
    p = sig + 2; end = sig + sn;
    return der_int(&p, end, raw, w) && der_int(&p, end, raw + w, w) && p == end;
}

/* Is the RSA signature a number below the modulus, with as many bytes? 1 yes, 0 no, -1 the library failed. Asked first, because the library
   answers a number that is too large with the same error as a lack of memory. */
static int rsa_in_range(mbedtls_svc_key_id_t id, const uint8_t* sig, size_t sn) {
    uint8_t der[1200]; unsigned char* p = der; size_t n, len;
    if (psa_export_public_key(id, der, sizeof der, &n) != PSA_SUCCESS) return -1;   /* SEQUENCE { modulus, exponent } */
    if (mbedtls_asn1_get_tag(&p, der + n, &len, MBEDTLS_ASN1_CONSTRUCTED | MBEDTLS_ASN1_SEQUENCE) != 0) return -1;
    if (mbedtls_asn1_get_tag(&p, der + n, &len, MBEDTLS_ASN1_INTEGER) != 0) return -1;
    while (len > 0 && *p == 0) { p++; len--; }
    return sn == len && memcmp(sig, p, len) < 0;
}

static int32_t fail(HpCall* c, int64_t code, const char* why) { hp_fail(c, code, why, -1); return 1; }

/* kind: K_* above; bits: 256 or 384, the curve (0 for RSA); hash: 256, 384 or 512. *out: 1 the signature is right, 0 it is not. */
int32_t hp_tls_check_sig(HpCall* c, int64_t kind, int64_t bits, int64_t hash, const char* pem, int64_t pn, const uint8_t* msg, int64_t mn,
                         const uint8_t* sig, int64_t sn, int64_t* out) {
    mbedtls_pk_context pk;
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    mbedtls_svc_key_id_t id = MBEDTLS_SVC_KEY_ID_INIT;
    psa_algorithm_t md, alg;
    psa_key_type_t have, want;
    psa_status_t st;
    size_t have_bits;
    uint8_t raw[96];
    int rc, ec = kind == K_EC_RAW || kind == K_EC_DER;
    *out = 0;
    if (kind < K_PKCS1 || kind > K_EC_DER || (ec && bits != 256 && bits != 384)) return fail(c, E_LIB, "unknown signature kind");
    md = hash == 256 ? PSA_ALG_SHA_256 : hash == 384 ? PSA_ALG_SHA_384 : hash == 512 ? PSA_ALG_SHA_512 : 0;
    if (!md) return fail(c, E_LIB, "unknown digest");
    if (pn > PEM_MAX) return fail(c, E_KEY, "the key text is longer than 16384 bytes");
    /* the library also reads DER: only PEM is meant here */
    if (!strstr(pem, "-----BEGIN PUBLIC KEY-----") && !strstr(pem, "-----BEGIN RSA PUBLIC KEY-----"))
        return fail(c, E_KEY, strstr(pem, "PRIVATE KEY-----") ? "this is a private key; give the public key" :
                              strstr(pem, "-----BEGIN CERTIFICATE-----") ? "this is a certificate; give its public key" :
                              "no PEM public key in the text (-----BEGIN PUBLIC KEY-----)");
    if (psa_crypto_init() != PSA_SUCCESS) return fail(c, E_LIB, "cannot start the crypto library");

    mbedtls_pk_init(&pk);
    rc = mbedtls_pk_parse_public_key(&pk, (const unsigned char*)pem, (size_t)pn + 1);   /* pem[pn] is 0 */
    if (rc != 0) {
        mbedtls_pk_free(&pk);
        if (rc == PSA_ERROR_INSUFFICIENT_MEMORY) return fail(c, E_MEM, "out of memory");
        return fail(c, E_KEY, "the PEM text does not hold a valid RSA (up to 4096 bits) or EC public key");
    }
    have = mbedtls_pk_get_key_type(&pk); have_bits = mbedtls_pk_get_bitlen(&pk);
    want = ec ? PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1) : PSA_KEY_TYPE_RSA_PUBLIC_KEY;
    if (have != want || (ec && have_bits != (size_t)bits)) {
        mbedtls_pk_free(&pk);
        return fail(c, E_TYPE, !ec ? "an RSA key is needed" : bits == 256 ? "an EC key on P-256 is needed" : "an EC key on P-384 is needed");
    }
    if (!ec && (have_bits < RSA_MIN_BITS || have_bits > RSA_MAX_BITS)) {
        mbedtls_pk_free(&pk);
        return fail(c, E_KEY, "the RSA key must have 2048 to 4096 bits");
    }
    /* PSA_ALG_RSA_PSS takes only a salt as long as the digest (RFC 7518, 3.5) */
    alg = kind == K_PKCS1 ? PSA_ALG_RSA_PKCS1V15_SIGN(md) : kind == K_PSS ? PSA_ALG_RSA_PSS(md) : PSA_ALG_ECDSA(md);
    psa_set_key_type(&attr, want);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_VERIFY_MESSAGE);
    psa_set_key_algorithm(&attr, alg);
    rc = mbedtls_pk_import_into_psa(&pk, &attr, &id);
    mbedtls_pk_free(&pk);
    if (rc == PSA_ERROR_INSUFFICIENT_MEMORY) return fail(c, E_MEM, "out of memory");
    if (rc != 0) return fail(c, E_KEY, "the public key is not valid");

    if (!ec) {
        int in = rsa_in_range(id, sig, (size_t)sn);
        if (in != 1) { psa_destroy_key(id); return in == 0 ? 0 : fail(c, E_LIB, "the crypto library failed"); }
    }
    if (kind == K_EC_DER) {
        size_t w = (size_t)bits / 8;
        if (!der_to_raw(sig, (size_t)sn, raw, w)) { psa_destroy_key(id); return 0; }
        sig = raw; sn = (int64_t)(2 * w);
    }
    st = psa_verify_message(id, alg, msg, (size_t)mn, sig, (size_t)sn);
    psa_destroy_key(id);
    if (st == PSA_SUCCESS) { *out = 1; return 0; }
    if (st == PSA_ERROR_INVALID_SIGNATURE || st == PSA_ERROR_INVALID_PADDING) return 0;
    /* a PSS block whose unused top bits are not 0: every argument was checked above, so this can only be about the signature */
    if (kind == K_PSS && st == PSA_ERROR_INVALID_ARGUMENT) return 0;
    if (st == PSA_ERROR_INSUFFICIENT_MEMORY) return fail(c, E_MEM, "out of memory");
    return fail(c, E_LIB, "the crypto library failed");
}
