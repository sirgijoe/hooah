/* shim.c: the C half of the tls plugin. Only hua_plugin.h, the C library and the vendored Mbed TLS 4.2.0 (../vendor/mbedtls); every
   function a native rule needs is hp_tls_<rule>, the prototypes come from tls.gen.h (force-included by the driver). Everything else
   here is static.

   This is a "sans I/O" TLS engine: it never touches a socket, a file or a clock of its own accord. A Session holds the TLS state and two
   byte queues. The Hooah code (tls.hua) owns the TCP connection (`sys.net`): it reads ciphertext from the socket and `feed`s it in,
   and `take`s the ciphertext the engine wants sent and writes that to the socket. Mbed TLS's BIO callbacks read the first queue and
   fill the second; an empty first queue is "want read", and the second never blocks (it is capped at 4 MB: a caller that never
   `take`s gets an error, not unlimited memory).

   What this file adds to Mbed TLS (the library itself is untouched; its config headers were edited as vendor/SOURCE.txt lists):
   - TLS 1.2 and 1.3 only, AEAD suites only (AES-GCM, ChaCha20-Poly1305) with ECDHE, RSA, ECDSA and EdDSA-free certificates;
   - the server certificate chain is always verified against the roots you give (authmode REQUIRED) and the host name is checked
     against the certificate (mbedtls_ssl_set_hostname); only `insecure` (a test flag) turns verification off;
   - no renegotiation, no session tickets, no compression, no early data; a close without close_notify is reported, never hidden;
   - failure codes (the NativeError code): 100 the certificate did not verify (the message names the reasons), 101 handshake or protocol
     failure, 102 the session is closed or failed, 103 a bad argument or configuration (bad certificate or key text), 104 the output
     queue is full, 105 out of memory. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "mbedtls/pk.h"
#include "mbedtls/error.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/version.h"
#include "psa/crypto.h"

#define E_CERT 100
#define E_HAND 101
#define E_CLOSED 102
#define E_ARG 103
#define E_FULL 104
#define E_MEM 105

#define IN_MAX (4 * 1024 * 1024)
#define OUT_MAX (4 * 1024 * 1024)
#define CHUNK 16384

enum { ST_HAND = 0, ST_OPEN = 1, ST_PEER_CLOSED = 2, ST_FAILED = 3, ST_SHUT = 4 };

typedef struct Session {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt roots;
    mbedtls_x509_crt own;
    mbedtls_pk_context key;
    int server;
    int state;
    uint8_t* in; size_t in_len, in_pos, in_cap;
    uint8_t* out; size_t out_len, out_cap;
    uint32_t verify;
    char err[200];
} Session;

static int g_psa_ready = 0;

static int32_t fail(HpCall* c, int64_t code, const char* msg) {
    char buf[260]; size_t n = 0;
    for (; msg && msg[n] && n < sizeof buf - 1; n++) { unsigned char ch = (unsigned char)msg[n]; buf[n] = (ch >= 32 && ch < 127) ? (char)ch : '?'; }
    buf[n] = 0;
    hp_fail(c, code, buf, -1);
    return 1;
}

static int bio_send(void* ctx, const unsigned char* b, size_t n) {
    Session* s = (Session*)ctx;
    if (s->out_len + n > OUT_MAX) return MBEDTLS_ERR_SSL_WANT_WRITE;
    if (s->out_len + n > s->out_cap) {
        size_t cap = s->out_cap ? s->out_cap : 4096;
        while (cap < s->out_len + n) cap *= 2;
        uint8_t* p = (uint8_t*)realloc(s->out, cap);
        if (!p) return MBEDTLS_ERR_SSL_ALLOC_FAILED;
        s->out = p; s->out_cap = cap;
    }
    memcpy(s->out + s->out_len, b, n); s->out_len += n;
    return (int)n;
}

static int bio_recv(void* ctx, unsigned char* b, size_t n) {
    Session* s = (Session*)ctx;
    size_t have = s->in_len - s->in_pos;
    if (have == 0) return MBEDTLS_ERR_SSL_WANT_READ;
    if (n > have) n = have;
    memcpy(b, s->in + s->in_pos, n); s->in_pos += n;
    if (s->in_pos == s->in_len) s->in_pos = s->in_len = 0;
    return (int)n;
}

static int init_psa(void) {
    if (!g_psa_ready) { if (psa_crypto_init() != PSA_SUCCESS) return -1; g_psa_ready = 1; }
    return 0;
}

static Session* make(void) {
    Session* s = (Session*)calloc(1, sizeof(Session));
    if (!s) return NULL;
    mbedtls_ssl_init(&s->ssl); mbedtls_ssl_config_init(&s->conf);
    mbedtls_x509_crt_init(&s->roots); mbedtls_x509_crt_init(&s->own); mbedtls_pk_init(&s->key);
    return s;
}

void hp_tls_Session_close(void* h) {
    Session* s = (Session*)h;
    if (!s) return;
    mbedtls_ssl_free(&s->ssl); mbedtls_ssl_config_free(&s->conf);
    mbedtls_x509_crt_free(&s->roots); mbedtls_x509_crt_free(&s->own); mbedtls_pk_free(&s->key);
    free(s->in); free(s->out); free(s);
}

static void note_err(Session* s, int rc) {
    char b[160];
    mbedtls_strerror(rc, b, sizeof b);
    snprintf(s->err, sizeof s->err, "%s (-0x%04x)", b, (unsigned)(-rc));
}

/* turn a library failure into the failure the caller sees */
static int32_t lib_fail(HpCall* c, Session* s, int rc) {
    if (rc == MBEDTLS_ERR_SSL_ALLOC_FAILED || rc == MBEDTLS_ERR_X509_ALLOC_FAILED) return fail(c, E_MEM, "out of memory");
    note_err(s, rc);
    /* the server's certificate may not be used for this (key usage, extended key usage) or cannot be read (an unknown signature or
       critical extension): the library has its own codes for these, but for the caller it is a certificate that did not verify */
    if (!s->server && s->state == ST_HAND) {
        uint32_t flags = mbedtls_ssl_get_verify_result(&s->ssl);
        int usage = rc == MBEDTLS_ERR_SSL_BAD_CERTIFICATE && flags != 0 && flags != 0xFFFFFFFFu;
        int unread = (rc != MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && -rc >= 0x2000 && -rc < 0x3000) || (-rc >= 0x60 && -rc <= 0x6C);
        if (usage) rc = MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
        else if (unread) {
            char why[200];
            snprintf(why, sizeof why, "certificate verification failed: the server's certificate cannot be used: %.120s", s->err);
            s->state = ST_FAILED;
            return fail(c, E_CERT, why);
        }
    }
    if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) {
        char v[220];
        s->verify = mbedtls_ssl_get_verify_result(&s->ssl);
        v[0] = 0; mbedtls_x509_crt_verify_info(v, sizeof v, "", s->verify);
        for (char* p = v; *p; p++) if (*p == '\n') *p = ';';
        snprintf(s->err, sizeof s->err, "certificate verification failed: %s", v);
        s->state = ST_FAILED;
        return fail(c, E_CERT, s->err);
    }
    s->state = ST_FAILED;
    return fail(c, E_HAND, s->err);
}

static int setup_common(HpCall* c, Session* s, int server) {
    int rc = mbedtls_ssl_config_defaults(&s->conf, server ? MBEDTLS_SSL_IS_SERVER : MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc) { fail(c, E_ARG, "cannot configure TLS"); return 1; }
    s->server = server;
    return 0;
}

static int finish_setup(HpCall* c, Session* s) {
    int rc = mbedtls_ssl_setup(&s->ssl, &s->conf);
    if (rc) { fail(c, rc == MBEDTLS_ERR_SSL_ALLOC_FAILED ? E_MEM : E_ARG, "cannot set up the TLS session"); return 1; }
    mbedtls_ssl_set_bio(&s->ssl, s, bio_send, bio_recv, NULL);
    return 0;
}

/* host: the name to verify and to send as SNI; roots: PEM text of the trusted certificates (NUL-terminated by the copy below);
   insecure: 1 = do not verify at all (tests only) */
int32_t hp_tls_new_client(HpCall* c, const char* host, int64_t hn, const uint8_t* roots, int64_t rn, int32_t insecure, void** out) {
    Session* s;
    if (init_psa()) return fail(c, E_MEM, "cannot start the crypto library");
    s = make();
    if (!s) return fail(c, E_MEM, "out of memory");
    if (setup_common(c, s, 0)) { hp_tls_Session_close(s); return 1; }
    if (!insecure) {
        uint8_t* pem = (uint8_t*)malloc((size_t)rn + 1);
        int rc;
        if (!pem) { hp_tls_Session_close(s); return fail(c, E_MEM, "out of memory"); }
        if (rn > 0) memcpy(pem, roots, (size_t)rn);
        pem[rn] = 0;
        rc = mbedtls_x509_crt_parse(&s->roots, pem, (size_t)rn + 1);
        free(pem);
        if (rc < 0 || s->roots.version == 0) { hp_tls_Session_close(s); return fail(c, E_ARG, "no usable root certificate in the trusted roots"); }
        mbedtls_ssl_conf_ca_chain(&s->conf, &s->roots, NULL);
        mbedtls_ssl_conf_authmode(&s->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    } else {
        mbedtls_ssl_conf_authmode(&s->conf, MBEDTLS_SSL_VERIFY_NONE);
    }
    if (finish_setup(c, s)) { hp_tls_Session_close(s); return 1; }
    if (hn > 0) {
        /* "example.com." (with the root's dot) is the name example.com: certificates and SNI (RFC 6066) have it without the dot */
        char* name = (char*)malloc((size_t)hn + 1);
        int64_t len = host[hn - 1] == '.' ? hn - 1 : hn;
        int bad;
        if (!name) { hp_tls_Session_close(s); return fail(c, E_MEM, "out of memory"); }
        memcpy(name, host, (size_t)len); name[len] = 0;
        bad = len == 0 || name[len - 1] == '.' || mbedtls_ssl_set_hostname(&s->ssl, name) != 0;
        free(name);
        if (bad) { hp_tls_Session_close(s); return fail(c, E_ARG, "the host name is not valid for TLS"); }
    }
    *out = s;
    return 0;
}

int32_t hp_tls_new_server(HpCall* c, const uint8_t* cert, int64_t cn, const uint8_t* key, int64_t kn, void** out) {
    Session* s;
    uint8_t* p1; uint8_t* p2; int rc;
    if (init_psa()) return fail(c, E_MEM, "cannot start the crypto library");
    s = make();
    if (!s) return fail(c, E_MEM, "out of memory");
    if (setup_common(c, s, 1)) { hp_tls_Session_close(s); return 1; }
    p1 = (uint8_t*)malloc((size_t)cn + 1); p2 = (uint8_t*)malloc((size_t)kn + 1);
    if (!p1 || !p2) { free(p1); free(p2); hp_tls_Session_close(s); return fail(c, E_MEM, "out of memory"); }
    if (cn > 0) memcpy(p1, cert, (size_t)cn);
    if (kn > 0) memcpy(p2, key, (size_t)kn);
    p1[cn] = 0; p2[kn] = 0;
    rc = mbedtls_x509_crt_parse(&s->own, p1, (size_t)cn + 1);
    if (rc == 0) rc = mbedtls_pk_parse_key(&s->key, p2, (size_t)kn + 1, NULL, 0);
    mbedtls_platform_zeroize(p2, (size_t)kn + 1);   /* the private key text does not stay in freed memory */
    free(p1); free(p2);
    if (rc != 0) { hp_tls_Session_close(s); return fail(c, E_ARG, "the certificate or the private key is not valid PEM"); }
    if (mbedtls_pk_check_pair(&s->own.pk, &s->key) != 0) { hp_tls_Session_close(s); return fail(c, E_ARG, "the private key does not fit the certificate"); }
    rc = mbedtls_ssl_conf_own_cert(&s->conf, &s->own, &s->key);
    if (rc != 0) { hp_tls_Session_close(s); return fail(c, E_ARG, "the private key does not fit the certificate"); }
    mbedtls_ssl_conf_authmode(&s->conf, MBEDTLS_SSL_VERIFY_NONE);
    if (finish_setup(c, s)) { hp_tls_Session_close(s); return 1; }
    *out = s;
    return 0;
}

int32_t hp_tls_feed(HpCall* c, void* h, const uint8_t* b, int64_t n) {
    Session* s = (Session*)h;
    if (n <= 0) return 0;
    if (s->in_len - s->in_pos + (size_t)n > IN_MAX) return fail(c, E_FULL, "too much unread data was fed in");
    if (s->in_pos > 0) { memmove(s->in, s->in + s->in_pos, s->in_len - s->in_pos); s->in_len -= s->in_pos; s->in_pos = 0; }
    if (s->in_len + (size_t)n > s->in_cap) {
        size_t cap = s->in_cap ? s->in_cap : 4096; uint8_t* p;
        while (cap < s->in_len + (size_t)n) cap *= 2;
        p = (uint8_t*)realloc(s->in, cap);
        if (!p) return fail(c, E_MEM, "out of memory");
        s->in = p; s->in_cap = cap;
    }
    memcpy(s->in + s->in_len, b, (size_t)n); s->in_len += (size_t)n;
    return 0;
}

int32_t hp_tls_take(HpCall* c, void* h) {
    Session* s = (Session*)h;
    hp_bytes(c, s->out ? (const void*)s->out : (const void*)"", (int64_t)s->out_len);
    s->out_len = 0;
    return 0;
}

int32_t hp_tls_pending(HpCall* c, void* h, int64_t* out) { (void)c; *out = (int64_t)((Session*)h)->out_len; return 0; }

/* run the handshake as far as the fed bytes allow: 0 = finished, 1 = it needs more bytes from the peer */
int32_t hp_tls_step(HpCall* c, void* h, int64_t* out) {
    Session* s = (Session*)h;
    int rc;
    if (s->state == ST_FAILED || s->state == ST_SHUT) return fail(c, E_CLOSED, "the TLS session is closed");
    if (s->state != ST_HAND) { *out = 0; return 0; }
    rc = mbedtls_ssl_handshake(&s->ssl);
    if (rc == 0) { s->state = ST_OPEN; *out = 0; return 0; }
    if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) { *out = 1; return 0; }
    return lib_fail(c, s, rc);
}

int32_t hp_tls_send(HpCall* c, void* h, const uint8_t* b, int64_t n, int64_t* out) {
    Session* s = (Session*)h;
    size_t take = (size_t)n > CHUNK ? CHUNK : (size_t)n;
    int rc;
    if (s->state != ST_OPEN && s->state != ST_PEER_CLOSED) return fail(c, E_CLOSED, "the TLS session is not open");
    if (take == 0) { *out = 0; return 0; }
    rc = mbedtls_ssl_write(&s->ssl, b, take);
    if (rc > 0) { *out = rc; return 0; }
    if (rc == MBEDTLS_ERR_SSL_WANT_WRITE) return fail(c, E_FULL, "the output queue is full: take the pending bytes first");
    if (rc == MBEDTLS_ERR_SSL_WANT_READ) { *out = 0; return 0; }
    return lib_fail(c, s, rc);
}

/* up to max plaintext bytes; empty when none is ready (look at `state`: 2 = the peer sent close_notify) */
int32_t hp_tls_recv(HpCall* c, void* h, int64_t max) {
    Session* s = (Session*)h;
    unsigned char buf[CHUNK];
    size_t want = max < 1 ? 1 : (max > CHUNK ? CHUNK : (size_t)max);
    int rc, tries = 0, empties = 0;
    if (s->state == ST_PEER_CLOSED) { hp_bytes(c, "", 0); return 0; }
    if (s->state != ST_OPEN) return fail(c, E_CLOSED, "the TLS session is not open");
    for (;;) {
        rc = mbedtls_ssl_read(&s->ssl, buf, want);
        if (rc > 0) { hp_bytes(c, buf, rc); return 0; }
        if (rc == MBEDTLS_ERR_SSL_WANT_READ) { hp_bytes(c, "", 0); return 0; }
        /* 0 is an empty application-data record, NOT the end of the stream: go on reading; only close_notify ends it */
        if (rc == 0) { if (++empties < 4096) continue; hp_bytes(c, "", 0); return 0; }
        if (rc == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) { s->state = ST_PEER_CLOSED; hp_bytes(c, "", 0); return 0; }
        if (rc == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET && ++tries < 64) continue;
        return lib_fail(c, s, rc);
    }
}

/* one empty application-data record (a legal TLS message; used to test that a reader does not mistake it for the end) */
int32_t hp_tls_send_empty(HpCall* c, void* h) {
    Session* s = (Session*)h;
    int rc;
    if (s->state != ST_OPEN) return fail(c, E_CLOSED, "the TLS session is not open");
    rc = mbedtls_ssl_write(&s->ssl, (const unsigned char*)"", 0);
    if (rc < 0 && rc != MBEDTLS_ERR_SSL_WANT_READ) return lib_fail(c, s, rc);
    return 0;
}

int32_t hp_tls_shutdown(HpCall* c, void* h) {
    Session* s = (Session*)h;
    if (s->state == ST_OPEN || s->state == ST_PEER_CLOSED) {
        int rc = mbedtls_ssl_close_notify(&s->ssl);
        (void)rc;   /* a failed close_notify is not worth reporting: the connection is being dropped anyway */
    }
    s->state = ST_SHUT;
    return 0;
}

int32_t hp_tls_state(HpCall* c, void* h, int64_t* out) { (void)c; *out = ((Session*)h)->state; return 0; }

int32_t hp_tls_version(HpCall* c) { hp_text(c, "Mbed TLS " MBEDTLS_VERSION_STRING, -1); return 0; }
