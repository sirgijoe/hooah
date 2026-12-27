/* shim.c: the C half of secrets. One store handle is the real store of this system or the fake (a list in memory); the names and
   sizes are checked here, once for both. Real stores:
     Windows  Credential Manager: a generic credential of this user on this computer (advapi32)
     macOS    the default keychain: a generic password (Security framework)
     Linux    the Secret Service through libsecret, loaded with dlopen, so neither building nor starting a program needs it
   There is no other place: without a store the call fails with E_NONE. Every item is named "hooah:<service>", so a program sees only
   what Hooah programs stored, never the credentials of another program. No message holds a value. */
#ifndef _WIN32
#define _GNU_SOURCE 1
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "hua_plugin.h"

#define E_NONE (-201)      /* no secret store here */
#define E_REFUSED (-202)   /* locked, or the user or system said no */
#define E_BAD (-203)       /* a name or value outside the limits */
#define E_FILES (-204)     /* not the files of the whole disk */
#define MAX_VALUE 2560     /* CRED_MAX_CREDENTIAL_BLOB_SIZE; secrets.hua has the same numbers */
#define MAX_NAME 255
#define PREFIX "hooah:"

typedef struct { const char* s; int64_t sn; const char* a; int64_t an; } Key;   /* service, account */
typedef struct Item { struct Item* next; char* s; int64_t sn; char* a; int64_t an; uint8_t* v; int64_t vn; } Item;
typedef struct { int fake; Item* first; } Store;

static int32_t fail(HpCall* c, int64_t code, const char* msg) { hp_fail(c, code, msg, -1); return 1; }
static void wipe(void* p, size_t n) { volatile uint8_t* b = (volatile uint8_t*)p; while (n--) *b++ = 0; }

static int32_t bad_name(HpCall* c, const char* what, int64_t n) {
    char m[96];
    if (n >= 1 && n <= MAX_NAME) return 0;
    snprintf(m, sizeof m, "the %s name is %lld bytes; it must be 1 to %d", what, (long long)n, MAX_NAME);
    return fail(c, E_BAD, m);
}
static int32_t bad_key(HpCall* c, const Key* k) { return bad_name(c, "service", k->sn) || bad_name(c, "account", k->an); }

/* ---- the fake ---- */
static void* copy(const void* p, int64_t n) { char* r = (char*)malloc((size_t)n + 1); if (r) { memcpy(r, p, (size_t)n); r[n] = 0; } return r; }
static void drop(Item* it) {
    if (it->v) wipe(it->v, (size_t)it->vn);
    free(it->s); free(it->a); free(it->v); free(it);
}
static Item** find(Store* st, const Key* k) {
    Item** p = &st->first;
    while (*p && !((*p)->sn == k->sn && (*p)->an == k->an && !memcmp((*p)->s, k->s, (size_t)k->sn) && !memcmp((*p)->a, k->a, (size_t)k->an))) p = &(*p)->next;
    return p;
}
static int32_t fake_set(HpCall* c, Store* st, const Key* k, const uint8_t* v, int64_t n) {
    Item* it = (Item*)calloc(1, sizeof(Item));
    Item** p = find(st, k);
    if (!it) return fail(c, 1, "out of memory");
    it->sn = k->sn; it->an = k->an; it->vn = n;
    it->s = (char*)copy(k->s, k->sn); it->a = (char*)copy(k->a, k->an); it->v = (uint8_t*)copy(v, n);
    if (!it->s || !it->a || !it->v) { drop(it); return fail(c, 1, "out of memory"); }
    if (*p) { Item* old = *p; it->next = old->next; *p = it; drop(old); }
    else *p = it;
    return 0;
}

/* ---- the real store: real_open, real_set, real_get, real_delete ---- */
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincred.h>

static int32_t win_fail(HpCall* c) {
    DWORD e = GetLastError();
    char m[96];
    if (e == ERROR_NO_SUCH_LOGON_SESSION) return fail(c, E_NONE, "this sign-in has no Windows Credential Manager (a service or a network sign-in)");
    if (e == ERROR_ACCESS_DENIED) return fail(c, E_REFUSED, "Windows Credential Manager refused access");
    snprintf(m, sizeof m, "Windows Credential Manager failed with Windows error %lu", (unsigned long)e);
    return fail(c, (int64_t)e, m);
}
/* Windows ignores the case of a target name and the account is not part of the key, so both go into the name, and every byte but
   a-z 0-9 . _ - is written as %xx: two different keys never meet. */
static WCHAR* put(WCHAR* w, const char* p, int64_t n) {
    static const char hex[] = "0123456789abcdef";
    int64_t i;
    for (i = 0; i < n; i++) {
        unsigned char b = (unsigned char)p[i];
        if ((b >= 'a' && b <= 'z') || (b >= '0' && b <= '9') || b == '.' || b == '_' || b == '-') *w++ = b;
        else { *w++ = '%'; *w++ = (WCHAR)hex[b >> 4]; *w++ = (WCHAR)hex[b & 15]; }
    }
    return w;
}
#define TARGET_LEN (sizeof PREFIX + 6 * MAX_NAME + 2)
static void target(WCHAR* w, const Key* k) {
    const char* p = PREFIX;
    while (*p) *w++ = (WCHAR)*p++;
    w = put(w, k->s, k->sn); *w++ = '/'; w = put(w, k->a, k->an); *w = 0;
}
static int32_t real_open(HpCall* c) { (void)c; return 0; }
static int32_t real_set(HpCall* c, const Key* k, const uint8_t* v, int64_t n) {
    WCHAR t[TARGET_LEN], user[MAX_NAME + 1];
    uint8_t blob[MAX_VALUE + 1];
    CREDENTIALW cr;
    BOOL ok;
    int u = MultiByteToWideChar(CP_UTF8, 0, k->a, (int)k->an, user, MAX_NAME);
    user[u] = 0;
    target(t, k);
    if (n) memcpy(blob, v, (size_t)n);
    memset(&cr, 0, sizeof cr);
    cr.Type = CRED_TYPE_GENERIC; cr.TargetName = t; cr.UserName = user;   /* the user name is only shown to people */
    cr.CredentialBlob = blob; cr.CredentialBlobSize = (DWORD)n; cr.Persist = CRED_PERSIST_LOCAL_MACHINE;
    ok = CredWriteW(&cr, 0);
    if (!ok) { int32_t r = win_fail(c); wipe(blob, sizeof blob); return r; }
    wipe(blob, sizeof blob);
    return 0;
}
static int32_t real_get(HpCall* c, const Key* k) {
    WCHAR t[TARGET_LEN];
    PCREDENTIALW cr = NULL;
    target(t, k);
    if (!CredReadW(t, CRED_TYPE_GENERIC, 0, &cr)) {
        if (GetLastError() == ERROR_NOT_FOUND) { hp_absent(c); return 0; }
        return win_fail(c);
    }
    hp_bytes(c, cr->CredentialBlobSize ? (const void*)cr->CredentialBlob : (const void*)"", (int64_t)cr->CredentialBlobSize);
    if (cr->CredentialBlobSize) wipe(cr->CredentialBlob, cr->CredentialBlobSize);
    CredFree(cr);
    return 0;
}
static int32_t real_delete(HpCall* c, const Key* k, int32_t* was) {
    WCHAR t[TARGET_LEN];
    target(t, k);
    *was = CredDeleteW(t, CRED_TYPE_GENERIC, 0) ? 1 : 0;
    return *was || GetLastError() == ERROR_NOT_FOUND ? 0 : win_fail(c);
}

#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

static int32_t mac_fail(HpCall* c, OSStatus e) {
    char m[96];
    if (e == errSecNotAvailable || e == errSecNoDefaultKeychain || e == errSecNoSuchKeychain) return fail(c, E_NONE, "there is no macOS keychain for this user");
    if (e == errSecInteractionNotAllowed) return fail(c, E_REFUSED, "the macOS keychain is locked and this session cannot ask the user to unlock it");
    if (e == errSecAuthFailed || e == errSecUserCanceled || e == errSecInteractionRequired) return fail(c, E_REFUSED, "the macOS keychain refused access");
    snprintf(m, sizeof m, "the macOS keychain failed with status %ld", (long)e);
    return fail(c, (int64_t)e, m);
}
/* a dictionary that names the item; NULL when memory is out */
static CFMutableDictionaryRef query(const Key* k) {
    char s[sizeof PREFIX + MAX_NAME];
    size_t pn = sizeof PREFIX - 1;
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef cs, ca;
    memcpy(s, PREFIX, pn); memcpy(s + pn, k->s, (size_t)k->sn);
    cs = CFStringCreateWithBytes(NULL, (const UInt8*)s, (CFIndex)(pn + (size_t)k->sn), kCFStringEncodingUTF8, false);
    ca = CFStringCreateWithBytes(NULL, (const UInt8*)k->a, (CFIndex)k->an, kCFStringEncodingUTF8, false);
    if (d && cs && ca) {
        CFDictionarySetValue(d, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(d, kSecAttrService, cs);
        CFDictionarySetValue(d, kSecAttrAccount, ca);
    } else if (d) { CFRelease(d); d = NULL; }
    if (cs) CFRelease(cs);
    if (ca) CFRelease(ca);
    return d;
}
/* Without a default keychain SecItemAdd waits for a system dialog, so that is asked first. The call is deprecated, with no successor. */
static int32_t real_open(HpCall* c) {
    SecKeychainRef kc = NULL;
    OSStatus e;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    e = SecKeychainCopyDefault(&kc);
#pragma clang diagnostic pop
    if (kc) CFRelease(kc);
    return e == errSecSuccess ? 0 : mac_fail(c, e);
}
static int32_t real_set(HpCall* c, const Key* k, const uint8_t* v, int64_t n) {
    CFMutableDictionaryRef q = query(k), up = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDataRef val = CFDataCreate(NULL, v, (CFIndex)n);
    OSStatus e = errSecAllocate;
    if (q && up && val) {
        CFDictionarySetValue(up, kSecValueData, val);
        e = SecItemUpdate(q, up);
        if (e == errSecItemNotFound) {
            CFDictionarySetValue(q, kSecValueData, val);
            e = SecItemAdd(q, NULL);
            if (e == errSecDuplicateItem) {   /* another program added it in between */
                CFDictionaryRemoveValue(q, kSecValueData);
                e = SecItemUpdate(q, up);
            }
        }
    }
    if (val) CFRelease(val);
    if (up) CFRelease(up);
    if (q) CFRelease(q);
    return e == errSecSuccess ? 0 : mac_fail(c, e);
}
static int32_t real_get(HpCall* c, const Key* k) {
    CFMutableDictionaryRef q = query(k);
    CFTypeRef got = NULL;
    OSStatus e = errSecAllocate;
    if (q) {
        CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
        CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
        e = SecItemCopyMatching(q, &got);
        CFRelease(q);
    }
    if (e == errSecItemNotFound) { hp_absent(c); return 0; }
    if (e != errSecSuccess) return mac_fail(c, e);
    if (got) { CFIndex n = CFDataGetLength((CFDataRef)got); hp_bytes(c, n ? (const void*)CFDataGetBytePtr((CFDataRef)got) : (const void*)"", (int64_t)n); CFRelease(got); }
    else hp_bytes(c, "", 0);
    return 0;
}
static int32_t real_delete(HpCall* c, const Key* k, int32_t* was) {
    CFMutableDictionaryRef q = query(k);
    OSStatus e = errSecAllocate;
    if (q) { e = SecItemDelete(q); CFRelease(q); }
    *was = e == errSecSuccess;
    return *was || e == errSecItemNotFound ? 0 : mac_fail(c, e);
}

#else
#include <dlfcn.h>

/* the part of libsecret-1 and GLib used here, written out so no header is needed (libsecret 0.19 or newer) */
typedef struct { uint32_t domain; int code; char* message; } GErr;
typedef struct { const char* name; int type; } SchemaAttr;
typedef struct { const char* name; int flags; SchemaAttr attributes[32]; int reserved; void* reserved_p[7]; } Schema;
static const Schema SCHEMA = { "org.hooah.Secret", 0, { { "service", 0 }, { "account", 0 }, { NULL, 0 } }, 0, { NULL } };

static struct {
    void* (*value_new)(const char*, ptrdiff_t, const char*);
    const char* (*value_get)(void*, size_t*);
    void (*value_unref)(void*);
    int (*store)(const Schema*, const char*, const char*, void*, void*, GErr**, ...);
    void* (*lookup)(const Schema*, void*, GErr**, ...);
    int (*clear)(const Schema*, void*, GErr**, ...);
    void* (*search)(const Schema*, int, void*, GErr**, ...);
    uint32_t (*error_quark)(void);
    void (*error_free)(GErr*);
    void (*list_free_full)(void*, void (*)(void*));
    void (*object_unref)(void*);
} L;
static int g_loaded = 0;

static int32_t real_open(HpCall* c) {
    static const char* names[] = { "secret_value_new", "secret_value_get", "secret_value_unref", "secret_password_store_binary_sync",
        "secret_password_lookup_binary_sync", "secret_password_clear_sync", "secret_password_search_sync", "secret_error_get_quark",
        "g_error_free", "g_list_free_full", "g_object_unref" };
    void* h;
    void* f[sizeof names / sizeof *names];
    size_t i;
    if (g_loaded) return 0;
    h = dlopen("libsecret-1.so.0", RTLD_NOW | RTLD_LOCAL);   /* never closed: GLib cannot be unloaded */
    if (!h) return fail(c, E_NONE, "the Secret Service library libsecret-1.so.0 is not installed");
    for (i = 0; i < sizeof names / sizeof *names; i++)
        if (!(f[i] = dlsym(h, names[i]))) return fail(c, E_NONE, "the Secret Service library libsecret is older than 0.19");
    memcpy(&L, f, sizeof f);
    g_loaded = 1;
    return 0;
}
static int32_t linux_fail(HpCall* c, GErr* e) {
    int64_t code = E_NONE;
    char m[400];
    if (e->domain == L.error_quark()) code = e->code == 2 ? E_REFUSED : 1000 + e->code;   /* 2: the item is locked */
    snprintf(m, sizeof m, code == E_NONE ? "no Secret Service answers: %.300s" : "the Secret Service said: %.300s", e->message ? e->message : "no reason given");
    L.error_free(e);
    return fail(c, code, m);
}
/* the service name with its prefix; k's texts end in a 0 byte (hua_plugin.h) */
static const char* prefixed(char* s, const Key* k) { memcpy(s, PREFIX, sizeof PREFIX - 1); memcpy(s + sizeof PREFIX - 1, k->s, (size_t)k->sn + 1); return s; }
#define SERVICE_LEN (sizeof PREFIX + MAX_NAME)

/* Nothing was read or deleted: is there really no such item, or is it locked and the user did not unlock it? 0: there is none. */
static int32_t still_there(HpCall* c, const char* s, const char* a) {
    GErr* e = NULL;
    void* items = L.search(&SCHEMA, 0, NULL, &e, "service", s, "account", a, (char*)NULL);
    if (e) return linux_fail(c, e);
    if (!items) return 0;
    L.list_free_full(items, L.object_unref);
    return fail(c, E_REFUSED, "the secret is there, but its keyring is locked");
}
static int32_t real_set(HpCall* c, const Key* k, const uint8_t* v, int64_t n) {
    char s[SERVICE_LEN];
    GErr* e = NULL;
    int ok;
    void* val = L.value_new((const char*)v, (ptrdiff_t)n, "application/octet-stream");
    prefixed(s, k);
    ok = L.store(&SCHEMA, NULL, s, val, NULL, &e, "service", s, "account", k->a, (char*)NULL);
    L.value_unref(val);   /* libsecret wipes it */
    if (e) return linux_fail(c, e);
    return ok ? 0 : fail(c, E_REFUSED, "the Secret Service did not store the secret (its keyring stayed locked)");
}
static int32_t real_get(HpCall* c, const Key* k) {
    char s[SERVICE_LEN];
    GErr* e = NULL;
    size_t n = 0;
    const char* p;
    void* val = L.lookup(&SCHEMA, NULL, &e, "service", prefixed(s, k), "account", k->a, (char*)NULL);
    if (e) return linux_fail(c, e);
    if (!val) {
        if (still_there(c, s, k->a)) return 1;
        hp_absent(c);
        return 0;
    }
    p = L.value_get(val, &n);
    hp_bytes(c, n ? p : "", (int64_t)n);
    L.value_unref(val);
    return 0;
}
static int32_t real_delete(HpCall* c, const Key* k, int32_t* was) {
    char s[SERVICE_LEN];
    GErr* e = NULL;
    *was = L.clear(&SCHEMA, NULL, &e, "service", prefixed(s, k), "account", k->a, (char*)NULL) ? 1 : 0;
    if (e) return linux_fail(c, e);
    return *was ? 0 : still_there(c, s, k->a);
}
#endif

/* ---- the rules ---- */
static int32_t new_store(HpCall* c, int fake, void** out) {
    Store* st = (Store*)calloc(1, sizeof(Store));
    if (!st) return fail(c, 1, "out of memory");
    st->fake = fake;
    *out = st;
    return 0;
}

/* The path is only a proof: the runtime refuses a fake, a pin means a folder of within(), and writable is 0 for a read-only one. */
int32_t hp_secrets_open(HpCall* c, const char* path, int32_t writable, void** out) {
    HpPin* pin = hp_pin_take(c, path);
    int limited = pin != NULL;
    hp_pin_free(pin);
    if (limited || !writable) return fail(c, E_FILES, "the secret store needs the files of the whole disk (sys.files), not one folder");
    if (real_open(c)) return 1;
    return new_store(c, 0, out);
}
int32_t hp_secrets_open_fake(HpCall* c, void** out) { return new_store(c, 1, out); }

int32_t hp_secrets_set(HpCall* c, void* h, const char* s, int64_t sn, const char* a, int64_t an, const uint8_t* v, int64_t vn) {
    Store* st = (Store*)h;
    Key k = { s, sn, a, an };
    if (bad_key(c, &k)) return 1;
    if (vn > MAX_VALUE) {
        char m[96];
        snprintf(m, sizeof m, "the value is %lld bytes; the limit is %d", (long long)vn, MAX_VALUE);
        return fail(c, E_BAD, m);
    }
    return st->fake ? fake_set(c, st, &k, v, vn) : real_set(c, &k, v, vn);
}
int32_t hp_secrets_get(HpCall* c, void* h, const char* s, int64_t sn, const char* a, int64_t an) {
    Store* st = (Store*)h;
    Key k = { s, sn, a, an };
    if (bad_key(c, &k)) return 1;
    if (!st->fake) return real_get(c, &k);
    {
        Item* it = *find(st, &k);
        if (it) hp_bytes(c, it->v, it->vn); else hp_absent(c);
    }
    return 0;
}
int32_t hp_secrets_delete(HpCall* c, void* h, const char* s, int64_t sn, const char* a, int64_t an, int32_t* was) {
    Store* st = (Store*)h;
    Key k = { s, sn, a, an };
    if (bad_key(c, &k)) return 1;
    if (!st->fake) return real_delete(c, &k, was);
    {
        Item** p = find(st, &k);
        Item* it = *p;
        *was = it != NULL;
        if (it) { *p = it->next; drop(it); }
    }
    return 0;
}
void hp_secrets_Store_close(void* h) {
    Store* st = (Store*)h;
    while (st->first) { Item* it = st->first; st->first = it->next; drop(it); }
    free(st);
}
