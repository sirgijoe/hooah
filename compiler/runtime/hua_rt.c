#define _CRT_SECURE_NO_WARNINGS
#include "hua_rt.h"

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
/* RtlGenRandom: the OS random source on Windows (no extra headers needed) */
BOOLEAN WINAPI SystemFunction036(PVOID RandomBuffer, ULONG RandomBufferLength);
#else
#include <sys/wait.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <signal.h>
#include <poll.h>
#endif

static int64_t g_live_allocs = 0;
static int64_t g_immortal_allocs = 0;
static HuaVal* g_temps = NULL;
static size_t g_temp_len = 0;
static size_t g_temp_cap = 0;

static void* xmalloc(size_t n) {
    void* p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "fault[R809]: out of memory\n");
        exit(1);
    }
    g_live_allocs++;
    return p;
}

static void* xrealloc(void* p, size_t n) {
    void* np = realloc(p, n ? n : 1);
    if (!np) {
        fprintf(stderr, "fault[R809]: out of memory\n");
        exit(1);
    }
    if (!p) g_live_allocs++;
    return np;
}

static void xfree(void* p) {
    if (!p) return;
    g_live_allocs--;
    free(p);
}

static char* xstrdup(const char* s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char* p = (char*)xmalloc(n + 1);
    memcpy(p, s, n + 1);
    return p;
}

#define HUA_STR_HDR(t) ((HuaStr*)((char*)(t) - offsetof(HuaStr, data)))

size_t hua_temp_mark(void) {
    return g_temp_len;
}

HuaVal hua_track(HuaVal v) {
    if ((v.flags & HUA_IMMORTAL) ||
        v.tag == HUA_NOTHING || v.tag == HUA_INT || v.tag == HUA_FLOAT || v.tag == HUA_BOOL) {
        return v;
    }
    if (v.tag == HUA_OPT && !v.as.opt.has) return v;
    if (g_temp_len >= g_temp_cap) {
        size_t nc = g_temp_cap ? g_temp_cap * 2 : 1024;
        HuaVal* nt = (HuaVal*)realloc(g_temps, nc * sizeof(HuaVal));
        if (!nt) hua_fault("R809", "out of memory");
        g_temps = nt;
        g_temp_cap = nc;
    }
    g_temps[g_temp_len++] = v;
    return v;
}

void hua_temp_sweep(size_t mark) {
    while (g_temp_len > mark) {
        HuaVal t = g_temps[--g_temp_len];
        hua_drop(t);
    }
}

void hua_rt_check_leaks(void) {
    hua_rt_jobs_shutdown();
    hua_temp_sweep(0);
    if (g_temps) {
        free(g_temps);
        g_temps = NULL;
        g_temp_len = 0;
        g_temp_cap = 0;
    }
#ifdef HUA_LEAK_CHECK
    int64_t leaked = g_live_allocs - g_immortal_allocs;
    if (leaked != 0) {
        fprintf(stderr, "LEAK CHECK FAILED: live_allocs=%lld immortal=%lld leaked=%lld\n",
                (long long)g_live_allocs, (long long)g_immortal_allocs, (long long)leaked);
        exit(2);
    }
#endif
}

void hua_fault(const char* code, const char* msg) {
    fprintf(stderr, "fault[%s]: %s\n", code, msg);
    exit(1);
}

HuaVal hua_nothing(void) {
    HuaVal v = {0};
    v.tag = HUA_NOTHING;
    return v;
}

HuaVal hua_int(int64_t i) {
    HuaVal v = {0};
    v.tag = HUA_INT;
    v.as.i = i;
    return v;
}

HuaVal hua_float(double f) {
    HuaVal v = {0};
    v.tag = HUA_FLOAT;
    v.as.f = hua_fcheck(f);
    return v;
}

HuaVal hua_bool(bool b) {
    HuaVal v = {0};
    v.tag = HUA_BOOL;
    v.as.b = b;
    return v;
}

HuaVal hua_text(const char* s) {
    if (!s) s = "";
    return hua_text_n(s, strlen(s));
}

HuaVal hua_text_lit(const char* s) {
    HuaVal v = {0};
    v.tag = HUA_TEXT;
    v.flags = HUA_IMMORTAL;
    v.as.t = (char*)(s ? s : "");
    return v;
}

HuaVal hua_text_n(const char* s, size_t n) {
    HuaVal v = {0};
    v.tag = HUA_TEXT;
    HuaStr* hs = (HuaStr*)xmalloc(sizeof(HuaStr) + n + 1);
    hs->rc = 1;
    if (n > 0 && s) memcpy(hs->data, s, n);
    hs->data[n] = '\0';
    v.as.t = hs->data;
    return hua_track(v);
}

HuaVal hua_list_new(void) {
    HuaVal v = {0};
    v.tag = HUA_LIST;
    v.as.l = (HuaList*)xmalloc(sizeof(HuaList));
    v.as.l->rc = 1;
    v.as.l->len = 0;
    v.as.l->cap = 0;
    v.as.l->items = NULL;
    return hua_track(v);
}

HuaVal hua_list_of(int64_t count, ...) {
    HuaVal out = hua_list_new();
    va_list ap;
    va_start(ap, count);
    for (int64_t i = 0; i < count; i++) {
        hua_list_add(&out, va_arg(ap, HuaVal));
    }
    va_end(ap);
    return out;
}

HuaVal hua_map_new(void) {
    HuaVal v = {0};
    v.tag = HUA_MAP;
    v.as.m = (HuaMap*)xmalloc(sizeof(HuaMap));
    v.as.m->rc = 1;
    v.as.m->len = 0;
    v.as.m->cap = 0;
    v.as.m->entries = NULL;
    v.as.m->buckets = NULL;
    v.as.m->bucket_cap = 0;
    v.as.m->used_slots = 0;
    return hua_track(v);
}

static uint64_t hua_mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

static uint64_t hua_val_hash(HuaVal k) {
    switch (k.tag) {
        case HUA_NOTHING: return 0x200ULL;
        case HUA_BOOL: return k.as.b ? 0x101ULL : 0x100ULL;
        case HUA_INT: {
            if (k.as.i >= -9007199254740991LL && k.as.i <= 9007199254740991LL) {
                double d = (double)k.as.i;
                if (d == 0.0) d = 0.0;
                uint64_t bits = 0;
                memcpy(&bits, &d, sizeof(bits));
                return hua_mix64(bits);
            }
            return hua_mix64((uint64_t)k.as.i ^ 0x9E3779B97F4A7C15ULL);
        }
        case HUA_FLOAT: {
            double d = k.as.f == 0.0 ? 0.0 : k.as.f;
            uint64_t bits = 0;
            memcpy(&bits, &d, sizeof(bits));
            return hua_mix64(bits);
        }
        case HUA_TEXT: {
            const unsigned char* s = (const unsigned char*)(k.as.t ? k.as.t : "");
            uint64_t h = 14695981039346656037ULL;
            while (*s) {
                h ^= (uint64_t)(*s++);
                h *= 1099511628211ULL;
            }
            return hua_mix64(h);
        }
        case HUA_LIST: {
            uint64_t h = 0x517CC1B727220A95ULL;
            if (k.as.l) {
                for (int64_t i = 0; i < k.as.l->len; i++) {
                    h = hua_mix64(h ^ hua_val_hash(k.as.l->items[i]));
                }
            }
            return h;
        }
        case HUA_DATA: {
            uint64_t h = hua_mix64((uint64_t)k.as.d->variant_tag);
            const unsigned char* s = (const unsigned char*)(k.as.d->name ? k.as.d->name : "");
            while (*s) h = hua_mix64(h ^ (uint64_t)(*s++));
            for (int64_t i = 0; i < k.as.d->count; i++) {
                h = hua_mix64(h ^ hua_val_hash(k.as.d->fields[i]));
            }
            return h;
        }
        case HUA_OPT:
            return k.as.opt.has && k.as.opt.inner ? hua_mix64(0x5544332211ULL ^ hua_val_hash(*k.as.opt.inner)) : 0x300ULL;
        case HUA_RES:
            return k.as.res.val ? hua_mix64((k.as.res.ok ? 0x401ULL : 0x400ULL) ^ hua_val_hash(*k.as.res.val)) : 0x402ULL;
        case HUA_MAP:
            return hua_mix64((uint64_t)(k.as.m ? k.as.m->len : 0) ^ 0x600ULL);
        case HUA_CAP:
            return hua_mix64((uint64_t)(uintptr_t)k.as.cap);
    }
    return 0;
}

static void map_rehash(HuaMap* mp, int64_t new_bcap) {
    int64_t* nb = (int64_t*)xmalloc((size_t)new_bcap * sizeof(int64_t));
    for (int64_t s = 0; s < new_bcap; s++) nb[s] = -1;
    uint64_t mask = (uint64_t)(new_bcap - 1);
    for (int64_t i = 0; i < mp->len; i++) {
        uint64_t slot = hua_val_hash(mp->entries[i].key) & mask;
        while (nb[slot] != -1) slot = (slot + 1) & mask;
        nb[slot] = i;
    }
    xfree(mp->buckets);
    mp->buckets = nb;
    mp->bucket_cap = new_bcap;
    mp->used_slots = mp->len;
}

static int64_t map_find_idx(const HuaMap* mp, HuaVal k) {
    if (!mp || mp->len == 0) return -1;
    if (!mp->buckets || mp->bucket_cap <= 0) {
        for (int64_t i = 0; i < mp->len; i++) {
            if (hua_eq(mp->entries[i].key, k)) return i;
        }
        return -1;
    }
    uint64_t mask = (uint64_t)(mp->bucket_cap - 1);
    uint64_t slot = hua_val_hash(k) & mask;
    for (;;) {
        int64_t idx = mp->buckets[slot];
        if (idx == -1) return -1;
        if (idx >= 0 && hua_eq(mp->entries[idx].key, k)) return idx;
        slot = (slot + 1) & mask;
    }
}

HuaVal hua_map_of(int64_t count, ...) {
    HuaVal out = hua_map_new();
    va_list ap;
    va_start(ap, count);
    for (int64_t i = 0; i < count; i++) {
        HuaVal k = va_arg(ap, HuaVal);
        HuaVal v = va_arg(ap, HuaVal);
        hua_map_set(&out, k, v);
    }
    va_end(ap);
    return out;
}

HuaVal hua_range(int64_t lo, int64_t hi) {
    HuaVal out = hua_list_new();
    for (int64_t i = lo; i < hi; i++) hua_list_add(&out, hua_int(i));
    return out;
}

HuaVal hua_data_of(const char* name, int64_t tag, int64_t count, ...) {
    const char** fnames = count > 0 ? (const char**)xmalloc((size_t)count * sizeof(char*)) : NULL;
    HuaVal* fvals = count > 0 ? (HuaVal*)xmalloc((size_t)count * sizeof(HuaVal)) : NULL;
    va_list ap;
    va_start(ap, count);
    for (int64_t i = 0; i < count; i++) {
        fnames[i] = va_arg(ap, const char*);
        fvals[i] = va_arg(ap, HuaVal);
    }
    va_end(ap);
    HuaVal out = hua_data(name, tag, count, fnames, fvals, NULL);
    xfree((void*)fnames);
    xfree(fvals);
    return out;
}

HuaVal hua_choice_of(const char* name, int64_t tag, int64_t count, ...) {
    HuaVal* fvals = count > 0 ? (HuaVal*)xmalloc((size_t)count * sizeof(HuaVal)) : NULL;
    va_list ap;
    va_start(ap, count);
    for (int64_t i = 0; i < count; i++) fvals[i] = va_arg(ap, HuaVal);
    va_end(ap);
    HuaVal out = hua_data(name, tag, count, NULL, fvals, NULL);
    xfree(fvals);
    return out;
}

HuaVal hua_field_get(HuaVal rec, const char* fname) {
    if (rec.tag == HUA_MAP && rec.as.m) {
        int64_t idx = map_find_idx(rec.as.m, hua_text_lit(fname));
        return idx >= 0 ? hua_clone(rec.as.m->entries[idx].val) : hua_nothing();
    }
    if (rec.tag != HUA_DATA || !rec.as.d) return hua_nothing();
    for (int64_t i = 0; i < rec.as.d->count; i++) {
        if (rec.as.d->field_names[i] && strcmp(rec.as.d->field_names[i], fname) == 0) {
            return hua_clone(rec.as.d->fields[i]);
        }
    }
    return hua_nothing();
}

HuaVal hua_index_get(HuaVal base, HuaVal idx) {
    if (base.tag == HUA_MAP) return hua_map_at(base, idx);
    if (base.tag == HUA_TEXT) return hua_text_at(base, idx.as.i);
    return hua_list_at(base, idx.as.i);
}

HuaVal hua_slice_get(HuaVal base, int64_t a, int64_t b, bool has_b) {
    if (base.tag == HUA_TEXT) {
        int64_t end = has_b ? b : hua_text_len(base);
        return hua_text_slice(base, a, end);
    }
    int64_t len = base.as.l->len;
    int64_t end = has_b ? b : len;
    if (a < 0 || end < a || end > len) hua_fault("R803", "list slice out of range");
    HuaVal out = hua_list_new();
    for (int64_t i = a; i < end; i++) hua_list_add(&out, base.as.l->items[i]);
    return out;
}

int64_t hua_any_len(HuaVal v) {
    if (v.tag == HUA_TEXT) return hua_text_len(v);
    if (v.tag == HUA_MAP) return hua_map_len(v);
    if (v.tag == HUA_LIST && v.as.l) return hua_list_len(v);
    return 0;
}

bool hua_any_empty(HuaVal v) { return hua_any_len(v) == 0; }

bool hua_any_contains(HuaVal c, HuaVal x) {
    if (c.tag == HUA_TEXT) return hua_text_contains(c, x);
    if (c.tag == HUA_MAP) return hua_map_contains(c, x);
    return hua_list_contains(c, x);
}

HuaVal hua_any_get(HuaVal c, HuaVal k) {
    if (c.tag == HUA_CAP && c.as.cap && c.as.cap->kind == CAP_HTTP) return hua_http_get(c, k);
    if (c.tag == HUA_MAP) return hua_map_get(c, k);
    return hua_list_get(c, k.as.i);
}

HuaVal hua_any_or(HuaVal c, HuaVal def) {
    if (c.tag == HUA_OPT) return c.as.opt.has ? hua_clone(*c.as.opt.inner) : def;
    if (c.tag == HUA_RES) return c.as.res.ok ? hua_clone(*c.as.res.val) : def;
    return def;
}

double hua_as_float(HuaVal v) {
    return v.tag == HUA_INT ? (double)v.as.i : v.as.f;
}

HuaVal hua_absent(void) {
    HuaVal v = {0};
    v.tag = HUA_OPT;
    v.as.opt.has = false;
    v.as.opt.inner = NULL;
    return v;
}

HuaVal hua_hold(HuaVal inner) {
    HuaVal v = {0};
    v.tag = HUA_OPT;
    v.as.opt.has = true;
    HuaBox* bx = (HuaBox*)xmalloc(sizeof(HuaBox));
    bx->val = hua_own(inner);
    bx->rc = 1;
    v.as.opt.inner = &bx->val;
    return hua_track(v);
}

HuaVal hua_pass(HuaVal val) {
    HuaVal v = {0};
    v.tag = HUA_RES;
    v.as.res.ok = true;
    HuaBox* bx = (HuaBox*)xmalloc(sizeof(HuaBox));
    bx->val = hua_own(val);
    bx->rc = 1;
    v.as.res.val = &bx->val;
    return hua_track(v);
}

HuaVal hua_fail(HuaVal err) {
    HuaVal v = {0};
    v.tag = HUA_RES;
    v.as.res.ok = false;
    HuaBox* bx = (HuaBox*)xmalloc(sizeof(HuaBox));
    bx->val = hua_own(err);
    bx->rc = 1;
    v.as.res.val = &bx->val;
    return hua_track(v);
}

HuaVal hua_data(const char* name, int64_t tag, int64_t count, const char** fnames, HuaVal* fvals, const char* msg) {
    HuaData* d = (HuaData*)xmalloc(sizeof(HuaData));
    d->rc = 1;
    d->name = xstrdup(name);
    d->variant_tag = tag;
    d->count = count;
    d->msg = msg ? xstrdup(msg) : NULL;
    if (count > 0) {
        d->field_names = (const char**)xmalloc((size_t)count * sizeof(char*));
        d->fields = (HuaVal*)xmalloc((size_t)count * sizeof(HuaVal));
        for (int64_t i = 0; i < count; i++) {
            d->field_names[i] = (fnames && fnames[i]) ? xstrdup(fnames[i]) : NULL;
            d->fields[i] = hua_own(fvals[i]);
        }
    } else {
        d->field_names = NULL;
        d->fields = NULL;
    }
    HuaVal v = {0};
    v.tag = HUA_DATA;
    v.as.d = d;
    return hua_track(v);
}

HuaVal hua_own(HuaVal v) {
    if (v.flags & HUA_IMMORTAL) return v;
    switch (v.tag) {
        case HUA_NOTHING:
        case HUA_INT:
        case HUA_FLOAT:
        case HUA_BOOL:
            return v;
        case HUA_TEXT:
            if (v.as.t) {
                HuaStr* hs = HUA_STR_HDR(v.as.t);
                if (hs->rc > 0) hs->rc++;
            }
            return v;
        case HUA_LIST:
            if (v.as.l && v.as.l->rc > 0) v.as.l->rc++;
            return v;
        case HUA_MAP:
            if (v.as.m && v.as.m->rc > 0) v.as.m->rc++;
            return v;
        case HUA_OPT:
            if (v.as.opt.has && v.as.opt.inner) {
                HuaBox* bx = (HuaBox*)v.as.opt.inner;
                if (bx->rc > 0) bx->rc++;
            }
            return v;
        case HUA_RES:
            if (v.as.res.val) {
                HuaBox* bx = (HuaBox*)v.as.res.val;
                if (bx->rc > 0) bx->rc++;
            }
            return v;
        case HUA_DATA:
            if (v.as.d && v.as.d->rc > 0) v.as.d->rc++;
            return v;
        case HUA_CAP:
            if (v.as.cap && v.as.cap->rc > 0) v.as.cap->rc++;
            return v;
    }
    return v;
}

static void drop_cap_box(HuaVal* p) {
    if (!p) return;
    HuaBox* bx = (HuaBox*)p;
    if (bx->rc > 0 && --bx->rc == 0) {
        hua_drop(bx->val);
        xfree(bx);
    }
}

void hua_drop(HuaVal v) {
    if (v.flags & HUA_IMMORTAL) return;
    switch (v.tag) {
        case HUA_NOTHING:
        case HUA_INT:
        case HUA_FLOAT:
        case HUA_BOOL:
            return;
        case HUA_TEXT:
            if (v.as.t) {
                HuaStr* hs = HUA_STR_HDR(v.as.t);
                if (hs->rc > 0 && --hs->rc == 0) xfree(hs);
            }
            return;
        case HUA_LIST: {
            HuaList* l = v.as.l;
            if (l && l->rc > 0 && --l->rc == 0) {
                for (int64_t i = 0; i < l->len; i++) hua_drop(l->items[i]);
                xfree(l->items);
                xfree(l);
            }
            return;
        }
        case HUA_MAP: {
            HuaMap* m = v.as.m;
            if (m && m->rc > 0 && --m->rc == 0) {
                for (int64_t i = 0; i < m->len; i++) {
                    hua_drop(m->entries[i].key);
                    hua_drop(m->entries[i].val);
                }
                xfree(m->entries);
                xfree(m->buckets);
                xfree(m);
            }
            return;
        }
        case HUA_OPT:
            if (v.as.opt.has && v.as.opt.inner) {
                HuaBox* bx = (HuaBox*)v.as.opt.inner;
                if (bx->rc > 0 && --bx->rc == 0) {
                    hua_drop(bx->val);
                    xfree(bx);
                }
            }
            return;
        case HUA_RES:
            if (v.as.res.val) {
                HuaBox* bx = (HuaBox*)v.as.res.val;
                if (bx->rc > 0 && --bx->rc == 0) {
                    hua_drop(bx->val);
                    xfree(bx);
                }
            }
            return;
        case HUA_DATA: {
            HuaData* d = v.as.d;
            if (d && d->rc > 0 && --d->rc == 0) {
                for (int64_t i = 0; i < d->count; i++) {
                    hua_drop(d->fields[i]);
                    if (d->field_names && d->field_names[i]) xfree((void*)d->field_names[i]);
                }
                xfree((void*)d->name);
                xfree((void*)d->msg);
                xfree((void*)d->field_names);
                xfree(d->fields);
                xfree(d);
            }
            return;
        }
        case HUA_CAP: {
            HuaCap* c = v.as.cap;
            if (c && c->rc > 0 && --c->rc == 0) {
                xfree(c->root_dir);
                drop_cap_box(c->fake_files);
                drop_cap_box(c->fake_printed);
                drop_cap_box(c->fake_replies);
                drop_cap_box(c->fake_http);
                drop_cap_box(c->fake_procs);
                drop_cap_box(c->fake_jobs);
                drop_cap_box(c->fake_dialogs);
                xfree(c);
            }
            return;
        }
    }
}

void hua_set(HuaVal* dst, HuaVal val) {
    HuaVal next = hua_own(val);
    HuaVal old = *dst;
    *dst = next;
    hua_drop(old);
}

static void mark_immortal_inner(HuaVal* v);

static void mark_cap_box(HuaVal* p) {
    if (!p) return;
    HuaBox* bx = (HuaBox*)p;
    if (bx->rc > 0) {
        bx->rc = -1;
        g_immortal_allocs += 1;
        mark_immortal_inner(&bx->val);
    }
}

static void mark_immortal_inner(HuaVal* v) {
    if (!v) return;
    if (v->flags & HUA_IMMORTAL) return;
    switch (v->tag) {
        case HUA_NOTHING:
        case HUA_INT:
        case HUA_FLOAT:
        case HUA_BOOL:
            return;
        case HUA_TEXT:
            if (v->as.t) {
                HuaStr* hs = HUA_STR_HDR(v->as.t);
                if (hs->rc > 0) { hs->rc = -1; g_immortal_allocs += 1; }
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_LIST:
            if (v->as.l && v->as.l->rc > 0) {
                v->as.l->rc = -1;
                g_immortal_allocs += 1 + (v->as.l->items ? 1 : 0);
                for (int64_t i = 0; i < v->as.l->len; i++) mark_immortal_inner(&v->as.l->items[i]);
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_MAP:
            if (v->as.m && v->as.m->rc > 0) {
                v->as.m->rc = -1;
                g_immortal_allocs += 1 + (v->as.m->entries ? 1 : 0) + (v->as.m->buckets ? 1 : 0);
                for (int64_t i = 0; i < v->as.m->len; i++) {
                    mark_immortal_inner(&v->as.m->entries[i].key);
                    mark_immortal_inner(&v->as.m->entries[i].val);
                }
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_OPT:
            if (v->as.opt.has && v->as.opt.inner) {
                HuaBox* bx = (HuaBox*)v->as.opt.inner;
                if (bx->rc > 0) { bx->rc = -1; g_immortal_allocs += 1; mark_immortal_inner(&bx->val); }
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_RES:
            if (v->as.res.val) {
                HuaBox* bx = (HuaBox*)v->as.res.val;
                if (bx->rc > 0) { bx->rc = -1; g_immortal_allocs += 1; mark_immortal_inner(&bx->val); }
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_DATA:
            if (v->as.d && v->as.d->rc > 0) {
                HuaData* d = v->as.d;
                d->rc = -1;
                g_immortal_allocs += 1 + 1 + (d->msg ? 1 : 0) + (d->count > 0 ? 2 : 0);
                for (int64_t i = 0; i < d->count; i++) {
                    if (d->field_names && d->field_names[i]) g_immortal_allocs += 1;
                    mark_immortal_inner(&d->fields[i]);
                }
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_CAP:
            if (v->as.cap && v->as.cap->rc > 0) {
                HuaCap* c = v->as.cap;
                c->rc = -1;
                g_immortal_allocs += 1 + (c->root_dir ? 1 : 0);
                mark_cap_box(c->fake_files);
                mark_cap_box(c->fake_printed);
                mark_cap_box(c->fake_replies);
                mark_cap_box(c->fake_http);
                mark_cap_box(c->fake_procs);
                mark_cap_box(c->fake_jobs);
                mark_cap_box(c->fake_dialogs);
            }
            v->flags |= HUA_IMMORTAL;
            return;
    }
}

HuaVal hua_immortal(HuaVal v) {
    HuaVal out = hua_own(v);
    mark_immortal_inner(&out);
    return out;
}

HuaVal hua_clone(HuaVal v) {
    return hua_track(hua_own(v));
}

static void cow_list(HuaVal* l) {
    if (!l || l->tag != HUA_LIST || !l->as.l || l->as.l->rc == 1) return;
    HuaList* old = l->as.l;
    HuaList* nl = (HuaList*)xmalloc(sizeof(HuaList));
    nl->rc = 1;
    nl->len = old->len;
    nl->cap = old->len > 0 ? old->len : 8;
    nl->items = (HuaVal*)xmalloc((size_t)nl->cap * sizeof(HuaVal));
    for (int64_t i = 0; i < old->len; i++) {
        nl->items[i] = hua_own(old->items[i]);
    }
    if (old->rc > 0) old->rc--;
    l->flags &= (uint8_t)~HUA_IMMORTAL;
    l->as.l = nl;
}

static void cow_map(HuaVal* m) {
    if (!m || m->tag != HUA_MAP || !m->as.m || m->as.m->rc == 1) return;
    HuaMap* old = m->as.m;
    HuaMap* nm = (HuaMap*)xmalloc(sizeof(HuaMap));
    nm->rc = 1;
    nm->len = old->len;
    nm->cap = old->len > 0 ? old->len : 8;
    nm->entries = (HuaMapEntry*)xmalloc((size_t)nm->cap * sizeof(HuaMapEntry));
    for (int64_t i = 0; i < old->len; i++) {
        nm->entries[i].key = hua_own(old->entries[i].key);
        nm->entries[i].val = hua_own(old->entries[i].val);
    }
    if (old->buckets && old->bucket_cap > 0) {
        nm->buckets = (int64_t*)xmalloc((size_t)old->bucket_cap * sizeof(int64_t));
        memcpy(nm->buckets, old->buckets, (size_t)old->bucket_cap * sizeof(int64_t));
        nm->bucket_cap = old->bucket_cap;
        nm->used_slots = old->used_slots;
    } else {
        nm->buckets = NULL;
        nm->bucket_cap = 0;
        nm->used_slots = 0;
    }
    if (old->rc > 0) old->rc--;
    m->flags &= (uint8_t)~HUA_IMMORTAL;
    m->as.m = nm;
}

static void cow_data(HuaVal* rec) {
    if (!rec || rec->tag != HUA_DATA || !rec->as.d || rec->as.d->rc == 1) return;
    HuaData* old = rec->as.d;
    HuaData* nd = (HuaData*)xmalloc(sizeof(HuaData));
    nd->rc = 1;
    nd->name = xstrdup(old->name);
    nd->variant_tag = old->variant_tag;
    nd->count = old->count;
    nd->msg = old->msg ? xstrdup(old->msg) : NULL;
    if (old->count > 0) {
        nd->field_names = old->field_names ? (const char**)xmalloc((size_t)old->count * sizeof(char*)) : NULL;
        nd->fields = (HuaVal*)xmalloc((size_t)old->count * sizeof(HuaVal));
        for (int64_t i = 0; i < old->count; i++) {
            if (nd->field_names) nd->field_names[i] = old->field_names[i] ? xstrdup(old->field_names[i]) : NULL;
            nd->fields[i] = hua_own(old->fields[i]);
        }
    } else {
        nd->field_names = NULL;
        nd->fields = NULL;
    }
    if (old->rc > 0) old->rc--;
    rec->flags &= (uint8_t)~HUA_IMMORTAL;
    rec->as.d = nd;
}

bool hua_eq(HuaVal a, HuaVal b) {
    if (a.tag != b.tag) {
        if (a.tag == HUA_INT && b.tag == HUA_FLOAT) return (double)a.as.i == b.as.f;
        if (a.tag == HUA_FLOAT && b.tag == HUA_INT) return a.as.f == (double)b.as.i;
        return false;
    }
    switch (a.tag) {
        case HUA_NOTHING: return true;
        case HUA_INT: return a.as.i == b.as.i;
        case HUA_FLOAT: return a.as.f == b.as.f;
        case HUA_BOOL: return a.as.b == b.as.b;
        case HUA_TEXT: return strcmp(a.as.t, b.as.t) == 0;
        case HUA_LIST:
            if (a.as.l->len != b.as.l->len) return false;
            for (int64_t i = 0; i < a.as.l->len; i++) {
                if (!hua_eq(a.as.l->items[i], b.as.l->items[i])) return false;
            }
            return true;
        case HUA_MAP:
            if (a.as.m->len != b.as.m->len) return false;
            for (int64_t i = 0; i < a.as.m->len; i++) {
                HuaVal key = a.as.m->entries[i].key;
                HuaVal opt = hua_map_get(b, key);
                if (!opt.as.opt.has || !hua_eq(a.as.m->entries[i].val, *opt.as.opt.inner)) return false;
            }
            return true;
        case HUA_OPT:
            if (a.as.opt.has != b.as.opt.has) return false;
            return !a.as.opt.has || hua_eq(*a.as.opt.inner, *b.as.opt.inner);
        case HUA_RES:
            return a.as.res.ok == b.as.res.ok && hua_eq(*a.as.res.val, *b.as.res.val);
        case HUA_DATA:
            if (a.as.d->variant_tag != b.as.d->variant_tag || a.as.d->count != b.as.d->count) return false;
            if (strcmp(a.as.d->name, b.as.d->name) != 0) return false;
            for (int64_t i = 0; i < a.as.d->count; i++) {
                if (!hua_eq(a.as.d->fields[i], b.as.d->fields[i])) return false;
            }
            return true;
        case HUA_CAP:
            return a.as.cap == b.as.cap;
    }
    return false;
}

typedef struct {
    char* buf;
    size_t len;
    size_t cap;
} SB;

static void sb_append(SB* sb, const char* s, size_t n) {
    if (sb->len + n + 1 > sb->cap) {
        size_t nc = sb->cap ? sb->cap * 2 : 64;
        while (nc < sb->len + n + 1) nc *= 2;
        char* nb = (char*)xrealloc(sb->buf, nc);
        sb->buf = nb;
        sb->cap = nc;
    }
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
    sb->buf[sb->len] = '\0';
}

static void sb_str(SB* sb, const char* s) { sb_append(sb, s, strlen(s)); }

static void show_val(SB* sb, HuaVal v, bool top_level) {
    char tmp[128];
    switch (v.tag) {
        case HUA_NOTHING: sb_str(sb, "Nothing"); break;
        case HUA_INT: snprintf(tmp, sizeof(tmp), "%lld", (long long)v.as.i); sb_str(sb, tmp); break;
        case HUA_FLOAT: {
            snprintf(tmp, sizeof(tmp), "%.15g", v.as.f);
            if (!strchr(tmp, '.') && !strchr(tmp, 'e') && !strchr(tmp, 'E')) strcat(tmp, ".0");
            sb_str(sb, tmp);
            break;
        }
        case HUA_BOOL: sb_str(sb, v.as.b ? "true" : "false"); break;
        case HUA_TEXT:
            if (top_level) sb_str(sb, v.as.t);
            else {
                sb_str(sb, "\"");
                for (const char* p = v.as.t; *p; p++) {
                    if (*p == '"' || *p == '\\') { sb_append(sb, "\\", 1); sb_append(sb, p, 1); }
                    else if (*p == '\n') sb_str(sb, "\\n");
                    else sb_append(sb, p, 1);
                }
                sb_str(sb, "\"");
            }
            break;
        case HUA_LIST:
            sb_str(sb, "[");
            for (int64_t i = 0; i < v.as.l->len; i++) {
                if (i > 0) sb_str(sb, ", ");
                show_val(sb, v.as.l->items[i], false);
            }
            sb_str(sb, "]");
            break;
        case HUA_MAP:
            sb_str(sb, "{");
            for (int64_t i = 0; i < v.as.m->len; i++) {
                if (i > 0) sb_str(sb, ", ");
                show_val(sb, v.as.m->entries[i].key, false);
                sb_str(sb, ": ");
                show_val(sb, v.as.m->entries[i].val, false);
            }
            sb_str(sb, "}");
            break;
        case HUA_OPT:
            if (!v.as.opt.has) sb_str(sb, "Absent");
            else { sb_str(sb, "Hold("); show_val(sb, *v.as.opt.inner, false); sb_str(sb, ")"); }
            break;
        case HUA_RES:
            sb_str(sb, v.as.res.ok ? "Pass(" : "Fail(");
            show_val(sb, *v.as.res.val, false);
            sb_str(sb, ")");
            break;
        case HUA_DATA:
            if (top_level && v.as.d->msg) {
                sb_str(sb, v.as.d->msg);
                break;
            }
            sb_str(sb, v.as.d->name);
            if (v.as.d->count > 0) {
                sb_str(sb, "(");
                for (int64_t i = 0; i < v.as.d->count; i++) {
                    if (i > 0) sb_str(sb, ", ");
                    if (v.as.d->field_names[i] && v.as.d->field_names[i][0]) {
                        sb_str(sb, v.as.d->field_names[i]);
                        sb_str(sb, ": ");
                    }
                    show_val(sb, v.as.d->fields[i], false);
                }
                sb_str(sb, ")");
            }
            break;
        case HUA_CAP:
            sb_str(sb, "<capability>");
            break;
    }
}

HuaVal hua_to_text(HuaVal v) {
    SB sb = {0};
    sb_str(&sb, "");
    show_val(&sb, v, true);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

/* Checked arithmetic */
int64_t hua_iadd(int64_t a, int64_t b) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) hua_fault("R801", "integer overflow");
    return a + b;
}
int64_t hua_isub(int64_t a, int64_t b) {
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) hua_fault("R801", "integer overflow");
    return a - b;
}
int64_t hua_imul(int64_t a, int64_t b) {
    if (a > 0) {
        if (b > 0 && a > INT64_MAX / b) hua_fault("R801", "integer overflow");
        if (b < 0 && b < INT64_MIN / a) hua_fault("R801", "integer overflow");
    } else if (a < 0) {
        if (b > 0 && a < INT64_MIN / b) hua_fault("R801", "integer overflow");
        if (b < 0 && a != 0 && b < INT64_MAX / a) hua_fault("R801", "integer overflow");
    }
    return a * b;
}
int64_t hua_idiv(int64_t a, int64_t b) {
    if (b == 0) hua_fault("R802", "division by zero");
    if (a == INT64_MIN && b == -1) hua_fault("R801", "integer overflow");
    return a / b;
}
int64_t hua_irem(int64_t a, int64_t b) {
    if (b == 0) hua_fault("R802", "remainder of division by zero");
    if (a == INT64_MIN && b == -1) hua_fault("R801", "integer overflow");
    return a % b;
}
int64_t hua_ineg(int64_t a) {
    if (a == INT64_MIN) hua_fault("R801", "integer overflow");
    return -a;
}

double hua_fcheck(double v) {
    if (!isfinite(v)) hua_fault("R806", "result is not a finite number");
    return v == 0.0 ? 0.0 : v;
}

double hua_fdiv(double a, double b) {
    return hua_fcheck(a / b);
}

/* Decimal tie-away-from-zero rounding on shortest decimal representation */
static void format_decimal_rounded(double val, int64_t digits, char* out, size_t out_sz) {
    hua_fcheck(val);
    if (digits < 0) digits = 0;
    if (digits > 15) digits = 15;
    char raw[64];
    snprintf(raw, sizeof(raw), "%.15g", fabs(val));
    /* Parse mantissa digits + base-10 exponent */
    char digs[64];
    int dlen = 0;
    int exp10 = 0;
    const char* epos = strchr(raw, 'e');
    if (!epos) epos = strchr(raw, 'E');
    if (epos) exp10 = atoi(epos + 1);
    const char* dot = strchr(raw, '.');
    int int_digits = 0;
    for (const char* p = raw; *p && p != epos; p++) {
        if (*p == '.') continue;
        if (dlen < 60) digs[dlen++] = *p;
        if (!dot || p < dot) int_digits++;
    }
    digs[dlen] = '\0';
    int dec_pos = int_digits + exp10; /* number of digits before decimal point */
    int target_idx = dec_pos + (int)digits; /* index of first dropped digit in digs */

    /* Normalize into integer + fractional string up to target_idx */
    char work[400];                 /* 309 int digits + 15 decimals + carry + slack */
    int wlen = 0;
    bool neg = val < 0.0;
    if (target_idx < 0) {
        snprintf(out, out_sz, "%.*f", (int)digits, 0.0);
        return;
    }
    if (target_idx > (int)sizeof(work) - 2) {
        snprintf(out, out_sz, "%.*f", (int)digits, val);
        return;
    }
    for (int i = 0; i < target_idx; i++) {
        work[wlen++] = (i < dlen) ? digs[i] : '0';
    }
    bool round_up = false;
    if (target_idx < dlen) {
        char next = digs[target_idx];
        if (next >= '5') round_up = true;
    }
    if (round_up) {
        int c = 1;
        for (int i = wlen - 1; i >= 0 && c; i--) {
            int sum = (work[i] - '0') + c;
            work[i] = (char)('0' + (sum % 10));
            c = sum / 10;
        }
        if (c) {
            memmove(work + 1, work, (size_t)wlen);
            work[0] = '1';
            wlen++;
            dec_pos++;
        }
    }
    /* Check all zero */
    bool all_zero = true;
    for (int i = 0; i < wlen; i++) if (work[i] != '0') { all_zero = false; break; }
    if (all_zero) neg = false;

    size_t pos = 0;
    if (neg && pos + 1 < out_sz) out[pos++] = '-';
    if (dec_pos <= 0) {
        if (pos + 1 < out_sz) out[pos++] = '0';
        if (digits > 0 && pos + 1 < out_sz) out[pos++] = '.';
        for (int z = 0; z < -dec_pos && pos + 1 < out_sz; z++) out[pos++] = '0';
        for (int i = 0; i < wlen && pos + 1 < out_sz; i++) out[pos++] = work[i];
    } else {
        for (int i = 0; i < dec_pos && pos + 1 < out_sz; i++) {
            out[pos++] = (i < wlen) ? work[i] : '0';
        }
        if (digits > 0 && pos + 1 < out_sz) {
            out[pos++] = '.';
            for (int i = dec_pos; i < wlen && pos + 1 < out_sz; i++) out[pos++] = work[i];
        }
    }
    out[pos] = '\0';
}

double hua_round_digits(double val, int64_t digits) {
    char buf[400];
    format_decimal_rounded(val, digits, buf, sizeof(buf));
    return hua_fcheck(strtod(buf, NULL));
}

HuaVal hua_fixed(double val, int64_t digits) {
    char buf[400];
    format_decimal_rounded(val, digits, buf, sizeof(buf));
    return hua_text(buf);
}

int64_t hua_floor_i(double val) {
    hua_fcheck(val);
    return (int64_t)floor(val);
}

int64_t hua_ceil_i(double val) {
    hua_fcheck(val);
    return (int64_t)ceil(val);
}

HuaVal hua_parse_int(HuaVal txt) {
    const char* s = txt.as.t;
    if (!s || !*s) return hua_absent();
    char* end = NULL;
    errno = 0;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return hua_absent();
    return hua_hold(hua_int((int64_t)v));
}

HuaVal hua_parse_float(HuaVal txt) {
    const char* s = txt.as.t;
    if (!s || !*s) return hua_absent();
    char* end = NULL;
    errno = 0;
    double v = strtod(s, &end);
    if (errno != 0 || end == s || *end != '\0' || !isfinite(v)) return hua_absent();
    return hua_hold(hua_float(v));
}

/* UTF-8 Text helpers */
static int utf8_cp_bytes(unsigned char c) {
    if ((c & 0x80) == 0) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

static size_t utf8_byte_offset(const char* s, int64_t char_idx, int64_t* total_chars) {
    int64_t count = 0;
    size_t i = 0;
    size_t target = (size_t)-1;
    while (s[i]) {
        if (count == char_idx) target = i;
        i += (size_t)utf8_cp_bytes((unsigned char)s[i]);
        count++;
    }
    if (count == char_idx) target = i;
    if (total_chars) *total_chars = count;
    return target;
}

HuaVal hua_text_cat(HuaVal a, HuaVal b) {
    size_t la = strlen(a.as.t), lb = strlen(b.as.t);
    HuaStr* hs = (HuaStr*)xmalloc(sizeof(HuaStr) + la + lb + 1);
    hs->rc = 1;
    memcpy(hs->data, a.as.t, la);
    memcpy(hs->data + la, b.as.t, lb + 1);
    HuaVal v = {0};
    v.tag = HUA_TEXT;
    v.as.t = hs->data;
    return hua_track(v);
}

int64_t hua_text_len(HuaVal t) {
    int64_t n = 0;
    utf8_byte_offset(t.as.t, -1, &n);
    return n;
}

HuaVal hua_text_at(HuaVal t, int64_t idx) {
    int64_t n = 0;
    if (idx < 0) hua_fault("R803", "text index out of range");
    size_t off = utf8_byte_offset(t.as.t, idx, &n);
    if (idx >= n || off == (size_t)-1) hua_fault("R803", "text index out of range");
    int b = utf8_cp_bytes((unsigned char)t.as.t[off]);
    return hua_text_n(t.as.t + off, (size_t)b);
}

HuaVal hua_text_slice(HuaVal t, int64_t a, int64_t b) {
    int64_t n = 0;
    utf8_byte_offset(t.as.t, 0, &n);
    if (a < 0 || b < a || b > n) hua_fault("R803", "text slice out of range");
    size_t ba = utf8_byte_offset(t.as.t, a, NULL);
    size_t bb = utf8_byte_offset(t.as.t, b, NULL);
    return hua_text_n(t.as.t + ba, bb - ba);
}

HuaVal hua_text_trim(HuaVal t) {
    const char* s = t.as.t;
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) len--;
    return hua_text_n(s, len);
}

static bool utf8_decode_one(const unsigned char* s, size_t* idx, uint32_t* out_cp) {
    unsigned char b0 = s[*idx];
    if (b0 < 0x80) {
        *out_cp = b0;
        (*idx) += 1;
        return true;
    }
    if ((b0 & 0xE0) == 0xC0 && b0 >= 0xC2 && (s[*idx + 1] & 0xC0) == 0x80) {
        *out_cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(s[*idx + 1] & 0x3F);
        (*idx) += 2;
        return true;
    }
    if ((b0 & 0xF0) == 0xE0 && (s[*idx + 1] & 0xC0) == 0x80 && (s[*idx + 2] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) | ((uint32_t)(s[*idx + 1] & 0x3F) << 6) | (uint32_t)(s[*idx + 2] & 0x3F);
        if (cp >= 0x800 && !(cp >= 0xD800 && cp <= 0xDFFF)) {
            *out_cp = cp;
            (*idx) += 3;
            return true;
        }
    }
    if ((b0 & 0xF8) == 0xF0 && b0 <= 0xF4 && (s[*idx + 1] & 0xC0) == 0x80 && (s[*idx + 2] & 0xC0) == 0x80 && (s[*idx + 3] & 0xC0) == 0x80) {
        uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) | ((uint32_t)(s[*idx + 1] & 0x3F) << 12) | ((uint32_t)(s[*idx + 2] & 0x3F) << 6) | (uint32_t)(s[*idx + 3] & 0x3F);
        if (cp >= 0x10000 && cp <= 0x10FFFF) {
            *out_cp = cp;
            (*idx) += 4;
            return true;
        }
    }
    *out_cp = b0;
    (*idx) += 1;
    return false;
}

static void utf8_sb_cp(SB* sb, uint32_t cp) {
    char buf[4];
    if (cp < 0x80) {
        buf[0] = (char)cp;
        sb_append(sb, buf, 1);
    } else if (cp < 0x800) {
        buf[0] = (char)(0xC0 | (cp >> 6));
        buf[1] = (char)(0x80 | (cp & 0x3F));
        sb_append(sb, buf, 2);
    } else if (cp < 0x10000) {
        buf[0] = (char)(0xE0 | (cp >> 12));
        buf[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[2] = (char)(0x80 | (cp & 0x3F));
        sb_append(sb, buf, 3);
    } else {
        buf[0] = (char)(0xF0 | (cp >> 18));
        buf[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        buf[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        buf[3] = (char)(0x80 | (cp & 0x3F));
        sb_append(sb, buf, 4);
    }
}

static uint32_t unicode_cp_lower(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 32;
    if ((cp >= 0x00C0 && cp <= 0x00D6) || (cp >= 0x00D8 && cp <= 0x00DE)) return cp + 32;
    if (cp == 0x0178) return 0x00FF;
    if ((cp >= 0x0100 && cp <= 0x012E) || (cp >= 0x0132 && cp <= 0x0136) || (cp >= 0x014A && cp <= 0x0176)) {
        return (cp & 1) == 0 ? cp + 1 : cp;
    }
    if ((cp >= 0x0139 && cp <= 0x0147) || (cp >= 0x0179 && cp <= 0x017D)) {
        return (cp & 1) == 1 ? cp + 1 : cp;
    }
    if (cp == 0x0386) return 0x03AC;
    if (cp >= 0x0388 && cp <= 0x038A) return cp + 0x25;
    if (cp == 0x038C) return 0x03CC;
    if (cp == 0x038E || cp == 0x038F) return cp + 0x3F;
    if ((cp >= 0x0391 && cp <= 0x03A1) || (cp >= 0x03A3 && cp <= 0x03AB)) return cp + 0x20;
    if (cp >= 0x0400 && cp <= 0x040F) return cp + 0x50;
    if (cp >= 0x0410 && cp <= 0x042F) return cp + 0x20;
    return cp;
}

static uint32_t unicode_cp_upper(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return cp - 32;
    if ((cp >= 0x00E0 && cp <= 0x00F6) || (cp >= 0x00F8 && cp <= 0x00FE)) return cp - 32;
    if (cp == 0x00B5) return 0x039C;
    if (cp == 0x00FF) return 0x0178;
    if (cp == 0x017F) return 'S';
    if ((cp >= 0x0101 && cp <= 0x012F) || (cp >= 0x0133 && cp <= 0x0137) || (cp >= 0x014B && cp <= 0x0177)) {
        return (cp & 1) == 1 ? cp - 1 : cp;
    }
    if ((cp >= 0x013A && cp <= 0x0148) || (cp >= 0x017A && cp <= 0x017E)) {
        return (cp & 1) == 0 ? cp - 1 : cp;
    }
    if (cp == 0x03AC) return 0x0386;
    if (cp >= 0x03AD && cp <= 0x03AF) return cp - 0x25;
    if (cp == 0x03CC) return 0x038C;
    if (cp == 0x03CD || cp == 0x03CE) return cp - 0x3F;
    if (cp == 0x03C2) return 0x03A3;
    if ((cp >= 0x03B1 && cp <= 0x03C1) || (cp >= 0x03C3 && cp <= 0x03CB)) return cp - 0x20;
    if (cp >= 0x0450 && cp <= 0x045F) return cp - 0x50;
    if (cp >= 0x0430 && cp <= 0x044F) return cp - 0x20;
    return cp;
}

static HuaVal hua_text_case_conv(HuaVal t, bool to_upper) {
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    size_t n = 0;
    while (s[n] && ((unsigned char)s[n]) < 0x80) n++;
    if (!s[n]) {
        HuaStr* hs = (HuaStr*)xmalloc(sizeof(HuaStr) + n + 1);
        hs->rc = 1;
        for (size_t i = 0; i < n; i++) {
            unsigned char c = (unsigned char)s[i];
            if (to_upper) hs->data[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c;
            else hs->data[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
        }
        hs->data[n] = '\0';
        HuaVal out = {0};
        out.tag = HUA_TEXT;
        out.as.t = hs->data;
        return hua_track(out);
    }
    SB sb = {0};
    sb_str(&sb, "");
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        char ch = to_upper ? ((c >= 'a' && c <= 'z') ? (char)(c - 32) : (char)c)
                           : ((c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c);
        sb_append(&sb, &ch, 1);
    }
    const unsigned char* us = (const unsigned char*)s;
    size_t pos = n;
    while (us[pos]) {
        uint32_t cp = 0;
        if (!utf8_decode_one(us, &pos, &cp)) {
            char raw_c = (char)cp;
            sb_append(&sb, &raw_c, 1);
            continue;
        }
        utf8_sb_cp(&sb, to_upper ? unicode_cp_upper(cp) : unicode_cp_lower(cp));
    }
    HuaVal out = hua_text_n(sb.buf ? sb.buf : "", sb.len);
    xfree(sb.buf);
    return out;
}

HuaVal hua_text_lower(HuaVal t) {
    return hua_text_case_conv(t, false);
}

HuaVal hua_text_upper(HuaVal t) {
    return hua_text_case_conv(t, true);
}

bool hua_text_contains(HuaVal t, HuaVal part) { return strstr(t.as.t, part.as.t) != NULL; }
bool hua_text_starts_with(HuaVal t, HuaVal p) {
    size_t lp = strlen(p.as.t);
    return strncmp(t.as.t, p.as.t, lp) == 0;
}
bool hua_text_ends_with(HuaVal t, HuaVal s) {
    size_t lt = strlen(t.as.t), ls = strlen(s.as.t);
    return lt >= ls && strcmp(t.as.t + (lt - ls), s.as.t) == 0;
}

HuaVal hua_text_replace(HuaVal t, HuaVal old_s, HuaVal new_s) {
    const char* s = t.as.t;
    const char* o = old_s.as.t;
    const char* nw = new_s.as.t;
    size_t lo = strlen(o);
    if (lo == 0) return hua_clone(t);
    SB sb = {0};
    sb_str(&sb, "");
    const char* cur = s;
    const char* hit;
    while ((hit = strstr(cur, o)) != NULL) {
        sb_append(&sb, cur, (size_t)(hit - cur));
        sb_str(&sb, nw);
        cur = hit + lo;
    }
    sb_str(&sb, cur);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

HuaVal hua_text_split(HuaVal t, HuaVal sep) {
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    const char* sp = sep.as.t;
    size_t ls = strlen(sp);
    if (ls == 0) {
        int64_t n = hua_text_len(t);
        for (int64_t i = 0; i < n; i++) hua_list_add(&list, hua_text_at(t, i));
        return list;
    }
    const char* cur = s;
    const char* hit;
    while ((hit = strstr(cur, sp)) != NULL) {
        hua_list_add(&list, hua_text_n(cur, (size_t)(hit - cur)));
        cur = hit + ls;
    }
    hua_list_add(&list, hua_text(cur));
    return list;
}

HuaVal hua_text_words(HuaVal t) {
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    while (*s) {
        while (*s && isspace((unsigned char)*s)) s++;
        if (!*s) break;
        const char* start = s;
        while (*s && !isspace((unsigned char)*s)) s++;
        hua_list_add(&list, hua_text_n(start, (size_t)(s - start)));
    }
    return list;
}

HuaVal hua_text_lines(HuaVal t) {
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    if (!*s) return list;
    const char* cur = s;
    while (*cur) {
        const char* nl = strchr(cur, '\n');
        if (!nl) {
            hua_list_add(&list, hua_text(cur));
            break;
        }
        size_t len = (size_t)(nl - cur);
        if (len > 0 && cur[len - 1] == '\r') len--;
        hua_list_add(&list, hua_text_n(cur, len));
        cur = nl + 1;
    }
    return list;
}

HuaVal hua_text_chars(HuaVal t) {
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    size_t i = 0;
    while (s[i]) {
        int b = utf8_cp_bytes((unsigned char)s[i]);
        hua_list_add(&list, hua_text_n(s + i, (size_t)b));
        i += (size_t)b;
    }
    return list;
}

HuaVal hua_text_index_of(HuaVal t, HuaVal part) {
    const char* hit = strstr(t.as.t, part.as.t);
    if (!hit) return hua_absent();
    int64_t chars = 0;
    const char* p = t.as.t;
    while (p < hit) {
        p += utf8_cp_bytes((unsigned char)*p);
        chars++;
    }
    return hua_hold(hua_int(chars));
}

HuaVal hua_text_after(HuaVal t, HuaVal part) {
    const char* hit = strstr(t.as.t, part.as.t);
    if (!hit) return hua_text("");
    return hua_text(hit + strlen(part.as.t));
}

bool hua_text_is_digits(HuaVal t) {
    const char* s = t.as.t;
    if (!s || !*s) return false;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

bool hua_text_is_letters(HuaVal t) {
    const char* s = t.as.t;
    if (!s || !*s) return false;
    for (size_t i = 0; s[i]; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 128 && !isalpha(c)) return false;
    }
    return true;
}

HuaVal hua_or_err(HuaVal r, HuaVal e) {
    if (r.tag == HUA_RES && r.as.res.ok) return hua_pass(*r.as.res.val);
    return hua_fail(e);
}

HuaVal hua_ok_or(HuaVal o, HuaVal e) {
    if (o.tag == HUA_OPT && o.as.opt.has) return hua_pass(*o.as.opt.inner);
    return hua_fail(e);
}

HuaVal* hua_field_ptr(HuaVal* rec, const char* fname) {
    if (!rec || rec->tag != HUA_DATA || !rec->as.d) hua_fault("R809", "not a record");
    cow_data(rec);
    for (int64_t i = 0; i < rec->as.d->count; i++) {
        if (rec->as.d->field_names[i] && strcmp(rec->as.d->field_names[i], fname) == 0) {
            return &rec->as.d->fields[i];
        }
    }
    hua_fault("R809", "missing record field");
    return rec;
}

HuaVal* hua_list_ptr(HuaVal* l, int64_t idx) {
    if (!l || l->tag != HUA_LIST || idx < 0 || idx >= l->as.l->len) hua_fault("R803", "list index out of range");
    cow_list(l);
    return &l->as.l->items[idx];
}

HuaVal* hua_index_ptr(HuaVal* base, HuaVal idx) {
    if (!base) hua_fault("R809", "null index base");
    if (base->tag == HUA_MAP) {
        cow_map(base);
        HuaMap* mp = base->as.m;
        int64_t i = map_find_idx(mp, idx);
        if (i >= 0) return &mp->entries[i].val;
        hua_fault("R804", "key is not in the map");
    }
    return hua_list_ptr(base, idx.as.i);
}

void hua_index_set_ptr(HuaVal* base, HuaVal idx, HuaVal val) {
    if (!base) return;
    if (base->tag == HUA_MAP) hua_map_set(base, idx, val);
    else hua_list_set(base, idx.as.i, val);
}

void hua_index_op_assign_ptr(HuaVal* base, HuaVal idx, const char* op, HuaVal rhs) {
    if (!base || !op) return;
    bool is_add = strcmp(op, "+=") == 0;
    bool is_sub = strcmp(op, "-=") == 0;
    bool is_div = strcmp(op, "/=") == 0;
    if (base->tag == HUA_MAP) {
        HuaVal cur = hua_map_get(*base, idx);
        bool has = cur.as.opt.has;
        if (is_add && rhs.tag == HUA_TEXT) {
            HuaVal base_v = has ? *cur.as.opt.inner : hua_text("");
            hua_map_set(base, idx, hua_text_cat(base_v, rhs));
        } else if (is_div) {
            double base_v = has ? hua_as_float(*cur.as.opt.inner) : 0.0;
            hua_map_set(base, idx, hua_float(hua_fdiv(base_v, hua_as_float(rhs))));
        } else if (rhs.tag == HUA_FLOAT || (has && cur.as.opt.inner->tag == HUA_FLOAT)) {
            double a = has ? hua_as_float(*cur.as.opt.inner) : 0.0;
            double b = hua_as_float(rhs);
            double out = is_add ? (a + b) : (is_sub ? (a - b) : (a * b));
            hua_map_set(base, idx, hua_float(out));
        } else {
            int64_t a = has ? cur.as.opt.inner->as.i : 0;
            int64_t b = rhs.as.i;
            int64_t out = is_add ? hua_iadd(a, b) : (is_sub ? hua_isub(a, b) : hua_imul(a, b));
            hua_map_set(base, idx, hua_int(out));
        }
    } else {
        HuaVal* slot = hua_list_ptr(base, idx.as.i);
        if (is_add && slot->tag == HUA_TEXT) {
            hua_set(slot, hua_text_cat(*slot, rhs));
        } else if (is_div) {
            hua_set(slot, hua_float(hua_fdiv(hua_as_float(*slot), hua_as_float(rhs))));
        } else if (slot->tag == HUA_FLOAT || rhs.tag == HUA_FLOAT) {
            double a = hua_as_float(*slot);
            double b = hua_as_float(rhs);
            hua_set(slot, hua_float(is_add ? (a + b) : (is_sub ? (a - b) : (a * b))));
        } else {
            int64_t a = slot->as.i;
            int64_t b = rhs.as.i;
            hua_set(slot, hua_int(is_add ? hua_iadd(a, b) : (is_sub ? hua_isub(a, b) : hua_imul(a, b))));
        }
    }
}

void hua_index_add_assign_ptr(HuaVal* base, HuaVal idx, HuaVal delta) {
    hua_index_op_assign_ptr(base, idx, "+=", delta);
}

HuaVal hua_list_add_val(HuaVal* l, HuaVal v) {
    hua_list_add(l, v);
    return hua_nothing();
}

/* List ops */
int64_t hua_list_len(HuaVal l) { return (l.tag == HUA_LIST && l.as.l) ? l.as.l->len : 0; }

void hua_list_add(HuaVal* l, HuaVal v) {
    if (!l || l->tag != HUA_LIST || !l->as.l) return;
    HuaVal nv = hua_own(v);
    cow_list(l);
    HuaList* lst = l->as.l;
    if (lst->len >= lst->cap) {
        int64_t nc = lst->cap ? lst->cap * 2 : 8;
        lst->items = (HuaVal*)xrealloc(lst->items, (size_t)nc * sizeof(HuaVal));
        lst->cap = nc;
    }
    lst->items[lst->len++] = nv;
}

HuaVal hua_list_get(HuaVal l, int64_t idx) {
    if (l.tag != HUA_LIST || !l.as.l || idx < 0 || idx >= l.as.l->len) return hua_absent();
    return hua_hold(l.as.l->items[idx]);
}

HuaVal hua_list_at(HuaVal l, int64_t idx) {
    if (l.tag != HUA_LIST || !l.as.l || idx < 0 || idx >= l.as.l->len) hua_fault("R803", "list index out of range");
    return hua_clone(l.as.l->items[idx]);
}

void hua_list_set(HuaVal* l, int64_t idx, HuaVal v) {
    if (idx < 0 || idx >= l->as.l->len) hua_fault("R803", "list index out of range");
    HuaVal nv = hua_own(v);
    cow_list(l);
    HuaVal old = l->as.l->items[idx];
    l->as.l->items[idx] = nv;
    hua_drop(old);
}

HuaVal hua_list_pop(HuaVal* l) {
    if (l->as.l->len == 0) return hua_absent();
    cow_list(l);
    HuaVal item = l->as.l->items[--l->as.l->len];
    HuaVal res = hua_hold(item);
    hua_drop(item);
    return res;
}

HuaVal hua_list_remove_at(HuaVal* l, int64_t idx) {
    if (!l || l->tag != HUA_LIST || !l->as.l || idx < 0 || idx >= l->as.l->len) {
        hua_fault("R803", "list index out of range");
    }
    cow_list(l);
    HuaList* lst = l->as.l;
    HuaVal item = lst->items[idx];
    for (int64_t i = idx; i + 1 < lst->len; i++) {
        lst->items[i] = lst->items[i + 1];
    }
    lst->len--;
    return hua_track(item);
}

HuaVal hua_list_join(HuaVal l, HuaVal sep) {
    SB sb = {0};
    sb_str(&sb, "");
    for (int64_t i = 0; i < l.as.l->len; i++) {
        if (i > 0) sb_str(&sb, sep.as.t);
        HuaVal s = hua_to_text(l.as.l->items[i]);
        sb_str(&sb, s.as.t);
    }
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

bool hua_list_contains(HuaVal l, HuaVal item) {
    for (int64_t i = 0; i < l.as.l->len; i++) {
        if (hua_eq(l.as.l->items[i], item)) return true;
    }
    return false;
}

/* Map ops */
int64_t hua_map_len(HuaVal m) { return m.as.m->len; }

HuaVal hua_map_get(HuaVal m, HuaVal k) {
    int64_t i = map_find_idx(m.as.m, k);
    if (i >= 0) return hua_hold(m.as.m->entries[i].val);
    return hua_absent();
}

HuaVal hua_map_at(HuaVal m, HuaVal k) {
    int64_t i = map_find_idx(m.as.m, k);
    if (i >= 0) return hua_clone(m.as.m->entries[i].val);
    hua_fault("R804", "key is not in the map");
    return hua_nothing();
}

void hua_map_set(HuaVal* m, HuaVal k, HuaVal v) {
    HuaVal nv = hua_own(v);
    cow_map(m);
    HuaMap* mp = m->as.m;
    int64_t hit = map_find_idx(mp, k);
    if (hit >= 0) {
        HuaVal old = mp->entries[hit].val;
        mp->entries[hit].val = nv;
        hua_drop(old);
        return;
    }
    if (mp->len >= mp->cap) {
        int64_t nc = mp->cap ? mp->cap * 2 : 8;
        mp->entries = (HuaMapEntry*)xrealloc(mp->entries, (size_t)nc * sizeof(HuaMapEntry));
        mp->cap = nc;
    }
    int64_t new_idx = mp->len;
    mp->entries[new_idx].key = hua_own(k);
    mp->entries[new_idx].val = nv;
    mp->len++;
    if (!mp->buckets && mp->len > 4) {
        map_rehash(mp, 16);
    } else if (mp->buckets) {
        if ((mp->used_slots + 1) * 4 >= mp->bucket_cap * 3) {
            int64_t nb = (mp->len * 2 < mp->used_slots) ? mp->bucket_cap : (mp->bucket_cap * 2);
            map_rehash(mp, nb);
        } else {
            uint64_t mask = (uint64_t)(mp->bucket_cap - 1);
            uint64_t slot = hua_val_hash(mp->entries[new_idx].key) & mask;
            while (mp->buckets[slot] >= 0) slot = (slot + 1) & mask;
            if (mp->buckets[slot] == -1) mp->used_slots++;
            mp->buckets[slot] = new_idx;
        }
    }
}

bool hua_map_contains(HuaVal m, HuaVal k) {
    return map_find_idx(m.as.m, k) >= 0;
}

HuaVal hua_map_keys(HuaVal m) {
    HuaVal list = hua_list_new();
    for (int64_t i = 0; i < m.as.m->len; i++) hua_list_add(&list, m.as.m->entries[i].key);
    return list;
}

HuaVal hua_map_values(HuaVal m) {
    HuaVal list = hua_list_new();
    for (int64_t i = 0; i < m.as.m->len; i++) hua_list_add(&list, m.as.m->entries[i].val);
    return list;
}

/* System */
static int g_argc = 0;
static char** g_argv = NULL;

void hua_sys_init(int argc, char** argv) {
    g_argc = argc;
    g_argv = argv;
}

HuaVal hua_sys_args(void) {
    HuaVal list = hua_list_new();
    for (int i = 1; i < g_argc; i++) hua_list_add(&list, hua_text(g_argv[i]));
    return list;
}

void hua_sys_print(HuaVal v) {
    if (v.tag == HUA_LIST) {
        bool all_text = true;
        for (int64_t i = 0; i < v.as.l->len; i++) {
            if (v.as.l->items[i].tag != HUA_TEXT) { all_text = false; break; }
        }
        if (all_text) {
            for (int64_t i = 0; i < v.as.l->len; i++) {
                printf("%s\n", v.as.l->items[i].as.t);
            }
            return;
        }
    }
    HuaVal s = hua_to_text(v);
    printf("%s\n", s.as.t);
}

void hua_sys_warn(HuaVal v) {
    HuaVal s = hua_to_text(v);
    fprintf(stderr, "%s\n", s.as.t);
}

HuaVal hua_sys_read(HuaVal path) {
    FILE* f = fopen(path.as.t, "rb");
    if (!f) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.NotFound", 0, 1, fn, fv, NULL));
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char* buf = (char*)xmalloc((size_t)(sz > 0 ? sz : 0) + 1);
    size_t rd = sz > 0 ? fread(buf, 1, (size_t)sz, f) : 0;
    buf[rd] = '\0';
    fclose(f);
    const char* text_start = buf;
    if (rd >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
        text_start = buf + 3;
    }
    HuaVal out = hua_pass(hua_text(text_start));
    xfree(buf);
    return out;
}

HuaVal hua_sys_write(HuaVal path, HuaVal content) {
    FILE* f = fopen(path.as.t, "wb");
    if (!f) {
        HuaVal fv[2] = { path, hua_text("cannot write file") };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    fwrite(content.as.t, 1, strlen(content.as.t), f);
    fclose(f);
    return hua_pass(hua_nothing());
}

HuaVal hua_fs_exists(HuaVal path) {
    FILE* f = fopen(path.as.t, "rb");
    if (!f) return hua_bool(false);
    fclose(f);
    return hua_bool(true);
}

static int g_test_pass = 0;
static int g_test_fail = 0;

void hua_test_assert(bool ok, const char* label) {
    if (ok) {
        g_test_pass++;
        printf("PASS %s\n", label);
    } else {
        g_test_fail++;
        printf("FAIL %s\n", label);
    }
}

void hua_test_assert_eq(HuaVal got, HuaVal want, const char* label) {
    bool ok = hua_eq(got, want);
    if (ok) {
        g_test_pass++;
        printf("PASS %s\n", label);
        return;
    }
    g_test_fail++;
    HuaVal g = hua_to_text(got), w = hua_to_text(want);
    printf("FAIL %s: got %s, expected %s\n", label,
           (g.tag == HUA_TEXT && g.as.t) ? g.as.t : "?",
           (w.tag == HUA_TEXT && w.as.t) ? w.as.t : "?");
}

int hua_test_summary(void) {
    printf("%d examples: %d passed, %d failed\n", g_test_pass + g_test_fail, g_test_pass, g_test_fail);
    return g_test_fail == 0 ? 0 : 1;
}

/* Capabilities & Standard Library */
static HuaVal make_cap(HuaCapKind kind) {
    HuaCap* cap = (HuaCap*)xmalloc(sizeof(HuaCap));
    memset(cap, 0, sizeof(HuaCap));
    cap->rc = 1;
    cap->kind = kind;
    HuaVal v = {0};
    v.tag = HUA_CAP;
    v.as.cap = cap;
    return hua_track(v);
}

static HuaVal* make_cap_box(HuaVal inner) {
    HuaBox* bx = (HuaBox*)xmalloc(sizeof(HuaBox));
    bx->val = hua_own(inner);
    bx->rc = 1;
    return &bx->val;
}

HuaVal hua_sys_out(void) { return make_cap(CAP_OUT); }

HuaVal hua_sys_files(void) {
    HuaVal v = make_cap(CAP_FILES);
    v.as.cap->root_dir = xstrdup(".");
    return v;
}

HuaVal hua_sys_clock(void) {
    HuaVal v = make_cap(CAP_CLOCK);
    v.as.cap->has_fake_ms = false;
    v.as.cap->fake_ms = 0;
    return v;
}

/* Fill buf from the operating system's random source. False if the OS would not give any. */
static bool os_random_bytes(void* buf, size_t n) {
#ifdef _WIN32
    return SystemFunction036(buf, (ULONG)n) != 0;
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    size_t got = fread(buf, 1, n, f);
    fclose(f);
    return got == n;
#endif
}

HuaVal hua_sys_random(void) {
    HuaVal v = make_cap(CAP_RAND);
    uint64_t seed = 0x9E3779B97F4A7C15ULL;
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) == TIME_UTC) {
        seed ^= ((uint64_t)ts.tv_sec * 1000003ULL) ^ ((uint64_t)ts.tv_nsec << 17);
    }
    if (seed == 0) seed = 0x9E3779B97F4A7C15ULL;
    v.as.cap->rng_state = seed;
    /* Real source: every draw comes straight from the OS, so passwords are not guessable from a clock seed. */
    uint64_t probe = 0;
    v.as.cap->rng_secure = os_random_bytes(&probe, sizeof probe);
    return v;
}

HuaVal hua_io_fake_out(void) {
    HuaVal v = make_cap(CAP_OUT);
    v.as.cap->fake_printed = make_cap_box(hua_list_new());
    return v;
}

void hua_cap_print(HuaVal cap, HuaVal v) {
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_printed) {
        hua_sys_print(v);
        return;
    }
    if (v.tag == HUA_LIST) {
        bool all_text = true;
        for (int64_t i = 0; i < v.as.l->len; i++) {
            if (v.as.l->items[i].tag != HUA_TEXT) { all_text = false; break; }
        }
        if (all_text) {
            for (int64_t i = 0; i < v.as.l->len; i++) hua_list_add(cap.as.cap->fake_printed, v.as.l->items[i]);
            return;
        }
    }
    hua_list_add(cap.as.cap->fake_printed, hua_to_text(v));
}

void hua_cap_warn(HuaVal cap, HuaVal v) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_printed) return;
    hua_sys_warn(v);
}

HuaVal hua_cap_printed(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_printed) return hua_clone(*cap.as.cap->fake_printed);
    return hua_list_new();
}

HuaVal hua_fs_fake(HuaVal files) {
    HuaVal v = make_cap(CAP_FILES);
    v.as.cap->fake_files = make_cap_box(files);
    v.as.cap->root_dir = xstrdup(".");
    return v;
}

HuaVal hua_fs_fake_read(HuaVal files) {
    HuaVal v = hua_fs_fake(files);
    v.as.cap->read_only = true;
    return v;
}

static HuaVal join_rel_path(const char* root, const char* rel) {
    if (!root || strcmp(root, ".") == 0 || root[0] == '\0') return hua_text(rel);
    return hua_path_join(hua_text(root), hua_text(rel));
}

HuaVal hua_cap_read(HuaVal cap, HuaVal path) {
    if (cap.tag != HUA_CAP) return hua_sys_read(path);
    HuaVal full = join_rel_path(cap.as.cap->root_dir, path.as.t);
    if (cap.as.cap->fake_files) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_files, full);
        if (opt.as.opt.has) return hua_pass(*opt.as.opt.inner);
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.NotFound", 0, 1, fn, fv, NULL));
    }
    return hua_sys_read(full);
}

HuaVal hua_cap_write(HuaVal cap, HuaVal path, HuaVal content) {
    if (cap.tag != HUA_CAP) return hua_sys_write(path, content);
    if (cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    HuaVal full = join_rel_path(cap.as.cap->root_dir, path.as.t);
    if (cap.as.cap->fake_files) {
        hua_map_set(cap.as.cap->fake_files, full, content);
        return hua_pass(hua_nothing());
    }
    return hua_sys_write(full, content);
}

HuaVal hua_cap_exists(HuaVal cap, HuaVal path) {
    if (cap.tag != HUA_CAP) return hua_fs_exists(path);
    HuaVal full = join_rel_path(cap.as.cap->root_dir, path.as.t);
    if (cap.as.cap->fake_files) return hua_bool(hua_map_contains(*cap.as.cap->fake_files, full));
    return hua_fs_exists(full);
}

HuaVal hua_cap_read_only(HuaVal cap, HuaVal dir) {
    HuaVal v = make_cap(CAP_FILES);
    v.as.cap->read_only = true;
    HuaVal joined = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, dir.as.t) : dir;
    v.as.cap->root_dir = xstrdup(joined.as.t);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) {
        HuaBox* bx = (HuaBox*)cap.as.cap->fake_files;
        if (bx->rc > 0) bx->rc++;
        v.as.cap->fake_files = cap.as.cap->fake_files;
    }
    return v;
}

/* The names inside a real folder (not the folder itself or its parent), sorted. */
static HuaVal list_real_dir(const char* d, HuaVal orig) {
    HuaVal names = hua_list_new();
#ifdef _WIN32
    int n = MultiByteToWideChar(CP_UTF8, 0, d, -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc(((size_t)n + 4) * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, d, -1, w, n);
    size_t wl = wcslen(w);
    while (wl > 0 && (w[wl - 1] == L'\\' || w[wl - 1] == L'/')) wl--;
    if (wl == 0) wcscpy(w, L"*");
    else wcscpy(w + wl, L"\\*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    xfree(w);
    if (h == INVALID_HANDLE_VALUE) {
        HuaVal fv[1] = { orig };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.NotFound", 0, 1, fn, fv, NULL));
    }
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        char buf[1024];
        int got = WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, buf, (int)sizeof(buf), NULL, NULL);
        if (got > 0) hua_list_add(&names, hua_text(buf));
    } while (FindNextFileW(h, &fd));
    FindClose(h);
#else
    DIR* dp = opendir(d[0] ? d : ".");
    if (!dp) {
        HuaVal fv[1] = { orig };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.NotFound", 0, 1, fn, fv, NULL));
    }
    struct dirent* de;
    while ((de = readdir(dp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        hua_list_add(&names, hua_text(de->d_name));
    }
    closedir(dp);
#endif
    return hua_pass(hua_list_sorted(names, false));
}

HuaVal hua_cap_list(HuaVal cap, HuaVal dir) {
    HuaVal names = hua_list_new();
    if (cap.tag == HUA_CAP && !cap.as.cap->fake_files) {
        HuaVal real = join_rel_path(cap.as.cap->root_dir, dir.as.t);
        return list_real_dir(real.as.t ? real.as.t : "", dir);
    }
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) return hua_pass(hua_list_sorted(names, false));
    HuaVal full = join_rel_path(cap.as.cap->root_dir, dir.as.t);
    const char* d = full.as.t ? full.as.t : "";
    if (strcmp(d, ".") == 0) d = "";
    size_t dlen = strlen(d);
    while (dlen > 0 && (d[dlen - 1] == '/' || d[dlen - 1] == '\\')) dlen--;
    HuaVal mp = *cap.as.cap->fake_files;
    for (int64_t i = 0; i < mp.as.m->len; i++) {
        const char* k = mp.as.m->entries[i].key.as.t;
        if (!k) continue;
        const char* rem = NULL;
        if (dlen == 0) {
            rem = k;
        } else if (strncmp(k, d, dlen) == 0 && (k[dlen] == '/' || k[dlen] == '\\')) {
            rem = k + dlen + 1;
        }
        if (rem && *rem) {
            const char* sl = rem;
            while (*sl && *sl != '/' && *sl != '\\') sl++;
            HuaVal child = hua_text_n(rem, (size_t)(sl - rem));
            if (!hua_list_contains(names, child)) hua_list_add(&names, child);
        }
    }
    return hua_pass(hua_list_sorted(names, false));
}

/* ---- real-disk folder work: make_dir (with parents), remove (a file or an empty folder), move (a rename;
   works for any kind of file, pictures included, and never overwrites). The fake file system keeps its own logic. */
static HuaVal fs_failed(HuaVal path, const char* why) {
    HuaVal fv[2] = { path, hua_text(why) };
    const char* fn[2] = { "path", "reason" };
    return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
}

static HuaVal fs_notfound(HuaVal path) {
    HuaVal fv[1] = { path };
    const char* fn[1] = { "path" };
    return hua_fail(hua_data("fs.NotFound", 0, 1, fn, fv, NULL));
}

#ifdef _WIN32
static wchar_t* fs_wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, n);
    return w;
}
#endif

static bool fs_dir_exists(const char* d) {
#ifdef _WIN32
    wchar_t* w = fs_wide(d);
    DWORD a = GetFileAttributesW(w);
    xfree(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(d, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static bool fs_path_exists(const char* p) {
#ifdef _WIN32
    wchar_t* w = fs_wide(p);
    DWORD a = GetFileAttributesW(w);
    xfree(w);
    return a != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return lstat(p, &st) == 0;
#endif
}

static void fs_mk_one(const char* d) {
#ifdef _WIN32
    wchar_t* w = fs_wide(d);
    CreateDirectoryW(w, NULL);
    xfree(w);
#else
    mkdir(d, 0777);
#endif
}

static HuaVal real_make_dir(const char* d, HuaVal orig) {
    size_t n = strlen(d);
    if (n == 0) return hua_pass(hua_nothing());
    char* buf = xstrdup(d);
    for (size_t i = 1; i <= n; i++) {
        if (buf[i] == '/' || buf[i] == '\\' || buf[i] == '\0') {
            char c = buf[i];
            buf[i] = '\0';
            if (!(i == 2 && buf[1] == ':') && !fs_dir_exists(buf)) fs_mk_one(buf);
            buf[i] = c;
        }
    }
    xfree(buf);
    if (fs_dir_exists(d)) return hua_pass(hua_nothing());
    return fs_failed(orig, "cannot create folder");
}

static HuaVal real_remove(const char* p, HuaVal orig) {
    if (!fs_path_exists(p)) return fs_notfound(orig);
#ifdef _WIN32
    wchar_t* w = fs_wide(p);
    BOOL ok = fs_dir_exists(p) ? RemoveDirectoryW(w) : DeleteFileW(w);
    xfree(w);
    if (!ok) return fs_failed(orig, "cannot remove (in use, protected, or a folder that is not empty)");
#else
    if (remove(p) != 0) return fs_failed(orig, "cannot remove (in use, protected, or a folder that is not empty)");
#endif
    return hua_pass(hua_nothing());
}

/* replace: like move, but a file already at the destination is replaced. A folder at the destination is refused,
   and so is a folder as the source. Same-path replace leaves the file alone. */
static HuaVal real_replace(const char* s, const char* d, HuaVal orig) {
    if (!fs_path_exists(s)) return fs_notfound(orig);
    if (fs_dir_exists(d)) return fs_failed(orig, "the destination is a folder");
    if (fs_dir_exists(s)) return fs_failed(orig, "replace moves files, not folders");
#ifdef _WIN32
    wchar_t* ws = fs_wide(s);
    wchar_t* wd = fs_wide(d);
    BOOL ok = MoveFileExW(ws, wd, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    xfree(ws);
    xfree(wd);
    if (!ok) return fs_failed(orig, "cannot replace (in use, protected, or is the destination folder there?)");
#else
    if (rename(s, d) != 0) return fs_failed(orig, "cannot replace (is the destination folder there?)");
#endif
    return hua_pass(hua_nothing());
}

static HuaVal real_move(const char* s, const char* d, HuaVal orig) {
    if (!fs_path_exists(s)) return fs_notfound(orig);
    if (fs_path_exists(d)) return fs_failed(orig, "the destination already exists");
#ifdef _WIN32
    wchar_t* ws = fs_wide(s);
    wchar_t* wd = fs_wide(d);
    BOOL ok = MoveFileExW(ws, wd, MOVEFILE_COPY_ALLOWED);
    xfree(ws);
    xfree(wd);
    if (!ok) return fs_failed(orig, "cannot move (is the destination folder there?)");
#else
    if (rename(s, d) != 0) return fs_failed(orig, "cannot move (is the destination folder there?)");
#endif
    return hua_pass(hua_nothing());
}

HuaVal hua_cap_append(HuaVal cap, HuaVal path, HuaVal content) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    HuaVal cur = hua_cap_read(cap, path);
    HuaVal prev = (cur.tag == HUA_RES && cur.as.res.ok) ? *cur.as.res.val : hua_text("");
    return hua_cap_write(cap, path, hua_text_cat(prev, content));
}

HuaVal hua_cap_remove(HuaVal cap, HuaVal path) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) {
        HuaVal full = join_rel_path(cap.as.cap->root_dir, path.as.t);
        HuaVal opt = hua_map_remove(cap.as.cap->fake_files, full);
        if (opt.as.opt.has) return hua_pass(hua_nothing());
        return fs_notfound(path);
    }
    HuaVal real = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, path.as.t) : path;
    return real_remove(real.as.t ? real.as.t : "", path);
}

HuaVal hua_cap_move(HuaVal cap, HuaVal src, HuaVal dst) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { src };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) {
        HuaVal rs = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, src.as.t) : src;
        HuaVal rd = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, dst.as.t) : dst;
        return real_move(rs.as.t ? rs.as.t : "", rd.as.t ? rd.as.t : "", src);
    }
    /* fake disk: fail exactly like the real move (never replace a file that is already there) */
    HuaVal r = hua_cap_read(cap, src);
    if (r.tag == HUA_RES && !r.as.res.ok) return r;
    if (hua_cap_exists(cap, dst).as.b) return fs_failed(src, "the destination already exists");
    HuaVal w = hua_cap_write(cap, dst, *r.as.res.val);
    if (w.tag == HUA_RES && !w.as.res.ok) return w;
    return hua_cap_remove(cap, src);
}

HuaVal hua_cap_replace(HuaVal cap, HuaVal src, HuaVal dst) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { src };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) {
        HuaVal rs = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, src.as.t) : src;
        HuaVal rd = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, dst.as.t) : dst;
        const char* cs = rs.as.t ? rs.as.t : "";
        const char* cd = rd.as.t ? rd.as.t : "";
        if (!fs_path_exists(cs)) return fs_notfound(src);
        if (strcmp(cs, cd) == 0) return hua_pass(hua_nothing());
        return real_replace(cs, cd, src);
    }
    HuaVal r = hua_cap_read(cap, src);
    if (r.tag == HUA_RES && !r.as.res.ok) return r;
    HuaVal fs_ = join_rel_path(cap.as.cap->root_dir, src.as.t);
    HuaVal fd_ = join_rel_path(cap.as.cap->root_dir, dst.as.t);
    if (strcmp(fs_.as.t, fd_.as.t) == 0) return hua_pass(hua_nothing());
    HuaVal w = hua_cap_write(cap, dst, *r.as.res.val);
    if (w.tag == HUA_RES && !w.as.res.ok) return w;
    return hua_cap_remove(cap, src);
}

HuaVal hua_cap_make_dir(HuaVal cap, HuaVal dir) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { dir };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) {
        HuaVal real = (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, dir.as.t) : dir;
        return real_make_dir(real.as.t ? real.as.t : "", dir);
    }
    return hua_pass(hua_nothing());
}

/* path */
static const char* last_path_sep(const char* s) {
    const char* last = NULL;
    for (const char* p = s; *p; p++) {
        if (*p == '/' || *p == '\\') last = p;
    }
    return last;
}

HuaVal hua_path_join(HuaVal base, HuaVal part) {
    const char* b = base.as.t;
    const char* p = part.as.t;
    if (!b[0] || strcmp(b, ".") == 0) return hua_text(p);
    size_t lb = strlen(b);
    bool slash = b[lb - 1] == '/' || b[lb - 1] == '\\';
    SB sb = {0};
    sb_str(&sb, b);
    if (!slash && p[0] != '/' && p[0] != '\\') sb_str(&sb, "/");
    sb_str(&sb, p);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

HuaVal hua_path_name(HuaVal p) {
    const char* s = p.as.t;
    const char* sl = last_path_sep(s);
    return hua_text(sl ? sl + 1 : s);
}

HuaVal hua_path_stem(HuaVal p) {
    HuaVal nm = hua_path_name(p);
    const char* s = nm.as.t;
    const char* dot = strrchr(s, '.');
    if (!dot || dot == s) return nm;
    return hua_text_n(s, (size_t)(dot - s));
}

HuaVal hua_path_ext(HuaVal p) {
    HuaVal nm = hua_path_name(p);
    const char* s = nm.as.t;
    const char* dot = strrchr(s, '.');
    if (!dot || dot == s) return hua_text("");
    return hua_text(dot);
}

HuaVal hua_path_parent(HuaVal p) {
    const char* s = p.as.t;
    const char* sl = last_path_sep(s);
    if (!sl) return hua_text("");
    if (sl == s) return hua_text_n(s, 1);
    return hua_text_n(s, (size_t)(sl - s));
}

/* time */
HuaVal hua_time_fake_clock(int64_t ms) {
    HuaVal v = make_cap(CAP_CLOCK);
    v.as.cap->has_fake_ms = true;
    v.as.cap->fake_ms = ms;
    return v;
}

int64_t hua_clock_now_ms(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->has_fake_ms) return cap.as.cap->fake_ms;
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) == TIME_UTC) {
        return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000L);
    }
    return (int64_t)time(NULL) * 1000LL;
}

/* clock.sleep(ms): a real clock waits (console and Joe programs only, never inside a window loop); a fake clock
   moves its time forward and returns at once. Negative values count as 0. */
void hua_clock_sleep(HuaVal cap, int64_t ms) {
    if (ms < 0) ms = 0;
    if (cap.tag == HUA_CAP && cap.as.cap->has_fake_ms) { cap.as.cap->fake_ms += ms; return; }
    if (ms == 0) return;
#ifdef _WIN32
    Sleep((DWORD)(ms > 0x7fffffffLL ? 0x7fffffffLL : ms));
#else
    struct timespec ts;
    ts.tv_sec = (time_t)(ms / 1000);
    ts.tv_nsec = (long)((ms % 1000) * 1000000L);
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
#endif
}

/* ui.tick(ms): a wake-up, not a timer. ui.step answers "tick" at most once per interval, only when no key, mouse or
   close event is waiting, and never catches up (the next one is due interval after the one that was handed out). */
static int64_t g_ui_tick_ms = 0;
static int64_t g_ui_tick_next = 0;

void hua_ui_tick(int64_t ms) {
    g_ui_tick_ms = ms > 0 ? ms : 0;
    g_ui_tick_next = g_ui_tick_ms > 0 ? hua_clock_now_ms(hua_nothing()) + g_ui_tick_ms : 0;
}

int hua_ui_tick_poll(int64_t now_ms, int ring_empty) {
    if (g_ui_tick_ms <= 0 || !ring_empty) return 0;
    if (now_ms < g_ui_tick_next) return 0;
    g_ui_tick_next = now_ms + g_ui_tick_ms;
    return 1;
}

/* Minutes this PC's local time is ahead of Zulu at the given instant (negative = behind), daylight saving included.
   A fake clock has no time zone, so it answers 0. */
int64_t hua_clock_offset_min(HuaVal cap, int64_t ms) {
    if (cap.tag == HUA_CAP && cap.as.cap->has_fake_ms) return 0;
#ifdef _WIN32
    ULARGE_INTEGER u;
    u.QuadPart = ((ULONGLONG)ms * 10000ULL) + 116444736000000000ULL;
    FILETIME ft;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    SYSTEMTIME st_utc, st_loc;
    if (!FileTimeToSystemTime(&ft, &st_utc)) return 0;
    if (!SystemTimeToTzSpecificLocalTime(NULL, &st_utc, &st_loc)) return 0;
    FILETIME ft_loc;
    if (!SystemTimeToFileTime(&st_loc, &ft_loc)) return 0;
    ULARGE_INTEGER l;
    l.LowPart = ft_loc.dwLowDateTime;
    l.HighPart = ft_loc.dwHighDateTime;
    return ((int64_t)l.QuadPart - (int64_t)u.QuadPart) / 600000000LL;
#else
    time_t t = (time_t)(ms / 1000);
    struct tm g;
    if (!gmtime_r(&t, &g)) return 0;
    g.tm_isdst = -1;
    time_t as_local = mktime(&g);   /* the Zulu clock face, read as local time */
    if (as_local == (time_t)-1) return 0;
    return (int64_t)(t - as_local) / 60;
#endif
}

HuaVal hua_time_from_ms(int64_t ms) {
    int64_t secs = ms / 1000;
    int64_t rem = ms % 1000;
    if (rem < 0) { secs--; }
    int64_t days = secs / 86400;
    int64_t sod = secs % 86400;
    if (sod < 0) { sod += 86400; days--; }
    /* Howard Hinnant civil-from-days algorithm */
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
    int64_t hh = sod / 3600;
    int64_t mm = (sod % 3600) / 60;
    int64_t ss = sod % 60;
    return hua_data_of("time.DateTime", 0, 6,
        "year", hua_int(y), "month", hua_int(m), "day", hua_int(d),
        "hour", hua_int(hh), "minute", hua_int(mm), "second", hua_int(ss));
}

HuaVal hua_time_iso(HuaVal dt) {
    char buf[64];
    snprintf(buf, sizeof(buf), "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ",
        (long long)hua_field_get(dt, "year").as.i,
        (long long)hua_field_get(dt, "month").as.i,
        (long long)hua_field_get(dt, "day").as.i,
        (long long)hua_field_get(dt, "hour").as.i,
        (long long)hua_field_get(dt, "minute").as.i,
        (long long)hua_field_get(dt, "second").as.i);
    return hua_text(buf);
}

/* rand */
static uint64_t splitmix64(uint64_t* state) {
    uint64_t z = (*state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

HuaVal hua_rand_fake(int64_t seed) {
    HuaVal v = make_cap(CAP_RAND);
    v.as.cap->rng_state = (uint64_t)seed;
    return v;
}

static uint64_t rand_u64(HuaVal cap) {
    if (cap.as.cap->rng_secure) {
        uint64_t r = 0;
        if (os_random_bytes(&r, sizeof r)) return r;
        cap.as.cap->rng_secure = false; /* the OS stopped answering: carry on with the seeded stream */
    }
    return splitmix64(&cap.as.cap->rng_state);
}

int64_t hua_rand_int(HuaVal cap, int64_t lo, int64_t hi) {
    if (lo > hi) hua_fault("R809", "invalid random range");
    uint64_t span = (uint64_t)(hi - lo) + 1ULL;
    if (span == 0) return lo + (int64_t)rand_u64(cap);
    /* throw away the uneven tail so every value is equally likely */
    uint64_t limit = UINT64_MAX - (UINT64_MAX % span);
    uint64_t r = rand_u64(cap);
    while (r >= limit) r = rand_u64(cap);
    return lo + (int64_t)(r % span);
}

double hua_rand_float(HuaVal cap) {
    uint64_t r = rand_u64(cap) >> 11;
    return (double)r / 9007199254740992.0;
}

HuaVal hua_rand_pick(HuaVal cap, HuaVal list) {
    int64_t len = hua_list_len(list);
    if (len == 0) return hua_absent();
    int64_t idx = hua_rand_int(cap, 0, len - 1);
    return hua_hold(hua_list_at(list, idx));
}

/* json.emit */
static void emit_json_val(SB* sb, HuaVal v) {
    char tmp[128];
    switch (v.tag) {
        case HUA_NOTHING: sb_str(sb, "null"); break;
        case HUA_INT: snprintf(tmp, sizeof(tmp), "%lld", (long long)v.as.i); sb_str(sb, tmp); break;
        case HUA_FLOAT:
            snprintf(tmp, sizeof(tmp), "%.15g", v.as.f);
            sb_str(sb, tmp);
            break;
        case HUA_BOOL: sb_str(sb, v.as.b ? "true" : "false"); break;
        case HUA_TEXT:
            sb_str(sb, "\"");
            for (const char* p = v.as.t; *p; p++) {
                if (*p == '"' || *p == '\\') { sb_append(sb, "\\", 1); sb_append(sb, p, 1); }
                else if (*p == '\n') sb_str(sb, "\\n");
                else if (*p == '\r') sb_str(sb, "\\r");
                else if (*p == '\t') sb_str(sb, "\\t");
                else sb_append(sb, p, 1);
            }
            sb_str(sb, "\"");
            break;
        case HUA_LIST:
            sb_str(sb, "[");
            for (int64_t i = 0; i < v.as.l->len; i++) {
                if (i > 0) sb_str(sb, ",");
                emit_json_val(sb, v.as.l->items[i]);
            }
            sb_str(sb, "]");
            break;
        case HUA_MAP:
            sb_str(sb, "{");
            for (int64_t i = 0; i < v.as.m->len; i++) {
                if (i > 0) sb_str(sb, ",");
                HuaVal k = hua_to_text(v.as.m->entries[i].key);
                emit_json_val(sb, k);
                sb_str(sb, ":");
                emit_json_val(sb, v.as.m->entries[i].val);
            }
            sb_str(sb, "}");
            break;
        case HUA_OPT:
            if (!v.as.opt.has) sb_str(sb, "null");
            else emit_json_val(sb, *v.as.opt.inner);
            break;
        case HUA_DATA:
            if (v.as.d->count == 0) {
                emit_json_val(sb, hua_text(v.as.d->name));
            } else {
                sb_str(sb, "{");
                for (int64_t i = 0; i < v.as.d->count; i++) {
                    if (i > 0) sb_str(sb, ",");
                    const char* fn = (v.as.d->field_names && v.as.d->field_names[i] && v.as.d->field_names[i][0]) ? v.as.d->field_names[i] : "v";
                    emit_json_val(sb, hua_text(fn));
                    sb_str(sb, ":");
                    emit_json_val(sb, v.as.d->fields[i]);
                }
                sb_str(sb, "}");
            }
            break;
        default: sb_str(sb, "null"); break;
    }
}

static void emit_json_indent(SB* sb, int depth) {
    for (int i = 0; i < depth; i++) sb_str(sb, "  ");
}

static void emit_json_pretty_val(SB* sb, HuaVal v, int depth) {
    switch (v.tag) {
        case HUA_LIST:
            if (!v.as.l || v.as.l->len == 0) { sb_str(sb, "[]"); break; }
            sb_str(sb, "[\n");
            for (int64_t i = 0; i < v.as.l->len; i++) {
                if (i > 0) sb_str(sb, ",\n");
                emit_json_indent(sb, depth + 1);
                emit_json_pretty_val(sb, v.as.l->items[i], depth + 1);
            }
            sb_str(sb, "\n");
            emit_json_indent(sb, depth);
            sb_str(sb, "]");
            break;
        case HUA_MAP:
            if (!v.as.m || v.as.m->len == 0) { sb_str(sb, "{}"); break; }
            sb_str(sb, "{\n");
            for (int64_t i = 0; i < v.as.m->len; i++) {
                if (i > 0) sb_str(sb, ",\n");
                emit_json_indent(sb, depth + 1);
                emit_json_val(sb, hua_to_text(v.as.m->entries[i].key));
                sb_str(sb, ": ");
                emit_json_pretty_val(sb, v.as.m->entries[i].val, depth + 1);
            }
            sb_str(sb, "\n");
            emit_json_indent(sb, depth);
            sb_str(sb, "}");
            break;
        case HUA_DATA:
            if (!v.as.d || v.as.d->count == 0) { emit_json_val(sb, v); break; }
            sb_str(sb, "{\n");
            for (int64_t i = 0; i < v.as.d->count; i++) {
                if (i > 0) sb_str(sb, ",\n");
                emit_json_indent(sb, depth + 1);
                const char* fn = (v.as.d->field_names && v.as.d->field_names[i] && v.as.d->field_names[i][0]) ? v.as.d->field_names[i] : "v";
                emit_json_val(sb, hua_text(fn));
                sb_str(sb, ": ");
                emit_json_pretty_val(sb, v.as.d->fields[i], depth + 1);
            }
            sb_str(sb, "\n");
            emit_json_indent(sb, depth);
            sb_str(sb, "}");
            break;
        default:
            emit_json_val(sb, v);
            break;
    }
}

HuaVal hua_json_emit(HuaVal v) {
    SB sb = {0};
    sb_str(&sb, "");
    emit_json_val(&sb, v);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

HuaVal hua_json_emit_pretty(HuaVal v) {
    SB sb = {0};
    sb_str(&sb, "");
    emit_json_pretty_val(&sb, v, 0);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

/* Collection & numeric helpers */
static int cmp_hua_val(HuaVal a, HuaVal b) {
    if (a.tag == HUA_INT && b.tag == HUA_INT) {
        return (a.as.i < b.as.i) ? -1 : (a.as.i > b.as.i ? 1 : 0);
    }
    if ((a.tag == HUA_INT || a.tag == HUA_FLOAT) && (b.tag == HUA_INT || b.tag == HUA_FLOAT)) {
        double da = hua_as_float(a), db = hua_as_float(b);
        return (da < db) ? -1 : (da > db ? 1 : 0);
    }
    if (a.tag == HUA_TEXT && b.tag == HUA_TEXT) {
        int r = strcmp(a.as.t, b.as.t);
        return r < 0 ? -1 : (r > 0 ? 1 : 0);
    }
    if (a.tag == HUA_BOOL && b.tag == HUA_BOOL) {
        return ((int)a.as.b - (int)b.as.b);
    }
    return 0;
}

int hua_cmp(HuaVal a, HuaVal b) {
    return cmp_hua_val(a, b);
}

HuaVal hua_add(HuaVal a, HuaVal b) {
    if (a.tag == HUA_TEXT || b.tag == HUA_TEXT) return hua_text_cat(a, b);
    if (a.tag == HUA_FLOAT || b.tag == HUA_FLOAT) return hua_float(hua_as_float(a) + hua_as_float(b));
    return hua_int(hua_iadd(a.as.i, b.as.i));
}

typedef struct {
    HuaVal item;
    HuaVal key;
    int64_t idx;
} SortEntry;

static int cmp_sort_asc(const void* pa, const void* pb) {
    const SortEntry* a = (const SortEntry*)pa;
    const SortEntry* b = (const SortEntry*)pb;
    int c = cmp_hua_val(a->key, b->key);
    if (c != 0) return c;
    return a->idx < b->idx ? -1 : 1;
}

static int cmp_sort_desc(const void* pa, const void* pb) {
    const SortEntry* a = (const SortEntry*)pa;
    const SortEntry* b = (const SortEntry*)pb;
    int c = cmp_hua_val(a->key, b->key);
    if (c != 0) return -c;
    return a->idx < b->idx ? -1 : 1;
}

HuaVal hua_list_sorted_field(HuaVal l, const char* fname, bool desc) {
    if (l.tag != HUA_LIST || !l.as.l) return hua_list_new();
    int64_t n = l.as.l->len;
    HuaVal out = hua_list_new();
    if (n == 0) return out;
    SortEntry* arr = (SortEntry*)xmalloc((size_t)n * sizeof(SortEntry));
    for (int64_t i = 0; i < n; i++) {
        arr[i].item = l.as.l->items[i];
        arr[i].key = fname ? hua_field_get(arr[i].item, fname) : arr[i].item;
        arr[i].idx = i;
    }
    qsort(arr, (size_t)n, sizeof(SortEntry), desc ? cmp_sort_desc : cmp_sort_asc);
    for (int64_t i = 0; i < n; i++) hua_list_add(&out, arr[i].item);
    xfree(arr);
    return out;
}

HuaVal hua_list_sorted(HuaVal l, bool desc) {
    return hua_list_sorted_field(l, NULL, desc);
}

HuaVal hua_list_sorted_by_fn(HuaVal l, HuaVal (*key_fn)(HuaVal), bool desc) {
    if (l.tag != HUA_LIST || !l.as.l) return hua_list_new();
    int64_t n = l.as.l->len;
    HuaVal out = hua_list_new();
    if (n == 0) return out;
    SortEntry* arr = (SortEntry*)xmalloc((size_t)n * sizeof(SortEntry));
    for (int64_t i = 0; i < n; i++) {
        arr[i].item = l.as.l->items[i];
        arr[i].key = key_fn ? key_fn(arr[i].item) : arr[i].item;
        arr[i].idx = i;
    }
    qsort(arr, (size_t)n, sizeof(SortEntry), desc ? cmp_sort_desc : cmp_sort_asc);
    for (int64_t i = 0; i < n; i++) hua_list_add(&out, arr[i].item);
    xfree(arr);
    return out;
}

HuaVal hua_list_reversed(HuaVal l) {
    if (l.tag == HUA_TEXT) {
        HuaVal chs = hua_text_chars(l);
        SB sb = {0};
        sb_str(&sb, "");
        for (int64_t i = chs.as.l->len - 1; i >= 0; i--) sb_str(&sb, chs.as.l->items[i].as.t);
        HuaVal out = hua_text(sb.buf);
        xfree(sb.buf);
        return out;
    }
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    for (int64_t i = l.as.l->len - 1; i >= 0; i--) hua_list_add(&out, l.as.l->items[i]);
    return out;
}

HuaVal hua_list_first(HuaVal l) {
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    return hua_hold(l.as.l->items[0]);
}

HuaVal hua_list_last(HuaVal l) {
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    return hua_hold(l.as.l->items[l.as.l->len - 1]);
}

HuaVal hua_list_min(HuaVal l) {
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    HuaVal best = l.as.l->items[0];
    for (int64_t i = 1; i < l.as.l->len; i++) {
        if (cmp_hua_val(l.as.l->items[i], best) < 0) best = l.as.l->items[i];
    }
    return hua_hold(best);
}

HuaVal hua_list_max(HuaVal l) {
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    HuaVal best = l.as.l->items[0];
    for (int64_t i = 1; i < l.as.l->len; i++) {
        if (cmp_hua_val(l.as.l->items[i], best) > 0) best = l.as.l->items[i];
    }
    return hua_hold(best);
}

HuaVal hua_list_sum(HuaVal l) {
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_int(0);
    bool is_f = false;
    for (int64_t i = 0; i < l.as.l->len; i++) {
        if (l.as.l->items[i].tag == HUA_FLOAT) { is_f = true; break; }
    }
    if (is_f) {
        double acc = 0.0;
        for (int64_t i = 0; i < l.as.l->len; i++) acc += hua_as_float(l.as.l->items[i]);
        return hua_float(acc);
    }
    int64_t acc = 0;
    for (int64_t i = 0; i < l.as.l->len; i++) acc = hua_iadd(acc, l.as.l->items[i].as.i);
    return hua_int(acc);
}

HuaVal hua_list_unique(HuaVal l) {
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    for (int64_t i = 0; i < l.as.l->len; i++) {
        if (!hua_list_contains(out, l.as.l->items[i])) hua_list_add(&out, l.as.l->items[i]);
    }
    return out;
}

HuaVal hua_list_concat(HuaVal a, HuaVal b) {
    HuaVal out = hua_list_new();
    if (a.tag == HUA_LIST && a.as.l) {
        for (int64_t i = 0; i < a.as.l->len; i++) hua_list_add(&out, a.as.l->items[i]);
    }
    if (b.tag == HUA_LIST && b.as.l) {
        for (int64_t i = 0; i < b.as.l->len; i++) hua_list_add(&out, b.as.l->items[i]);
    }
    return out;
}

HuaVal hua_any_index_of(HuaVal c, HuaVal x) {
    if (c.tag == HUA_TEXT) return hua_text_index_of(c, x);
    if (c.tag == HUA_LIST && c.as.l) {
        for (int64_t i = 0; i < c.as.l->len; i++) {
            if (hua_eq(c.as.l->items[i], x)) return hua_hold(hua_int(i));
        }
    }
    return hua_absent();
}

int64_t hua_list_count(HuaVal l, HuaVal item) {
    if (l.tag != HUA_LIST || !l.as.l) return 0;
    int64_t cnt = 0;
    for (int64_t i = 0; i < l.as.l->len; i++) {
        if (hua_eq(l.as.l->items[i], item)) cnt++;
    }
    return cnt;
}

HuaVal hua_num_min(HuaVal a, HuaVal b) {
    if (a.tag == HUA_FLOAT || b.tag == HUA_FLOAT) {
        double da = hua_as_float(a), db = hua_as_float(b);
        return hua_float(da <= db ? da : db);
    }
    return hua_int(a.as.i <= b.as.i ? a.as.i : b.as.i);
}

HuaVal hua_num_max(HuaVal a, HuaVal b) {
    if (a.tag == HUA_FLOAT || b.tag == HUA_FLOAT) {
        double da = hua_as_float(a), db = hua_as_float(b);
        return hua_float(da >= db ? da : db);
    }
    return hua_int(a.as.i >= b.as.i ? a.as.i : b.as.i);
}

HuaVal hua_num_abs(HuaVal a) {
    if (a.tag == HUA_FLOAT) return hua_float(a.as.f < 0 ? -a.as.f : a.as.f);
    return hua_int(a.as.i < 0 ? hua_ineg(a.as.i) : a.as.i);
}

HuaVal hua_num_sqrt(HuaVal v) {
    return hua_float(sqrt(hua_as_float(v)));
}

HuaVal hua_text_words_of(HuaVal t, HuaVal seps) {
    HuaVal list = hua_list_new();
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    const char* sp = (seps.tag == HUA_TEXT && seps.as.t) ? seps.as.t : " \t\n\r";
    while (*s) {
        while (*s && strchr(sp, *s)) s++;
        if (!*s) break;
        const char* start = s;
        while (*s && !strchr(sp, *s)) s++;
        hua_list_add(&list, hua_text_n(start, (size_t)(s - start)));
    }
    return list;
}

HuaVal hua_text_trim_of(HuaVal t, HuaVal chars) {
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    const char* cs = (chars.tag == HUA_TEXT && chars.as.t) ? chars.as.t : " \t\n\r";
    size_t len = strlen(s);
    size_t a = 0;
    while (a < len && strchr(cs, s[a])) a++;
    size_t b = len;
    while (b > a && strchr(cs, s[b - 1])) b--;
    return hua_text_n(s + a, b - a);
}

HuaVal hua_text_pad_start(HuaVal t, int64_t width, HuaVal fill) {
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    const char* f = (fill.tag == HUA_TEXT && fill.as.t && fill.as.t[0]) ? fill.as.t : " ";
    int64_t slen = hua_text_len(t);
    if (slen >= width) return hua_clone(t);
    SB sb = {0};
    sb_str(&sb, "");
    for (int64_t i = slen; i < width; i++) sb_str(&sb, f);
    sb_str(&sb, s);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

HuaVal hua_map_remove(HuaVal* m, HuaVal k) {
    if (!m || m->tag != HUA_MAP || !m->as.m) return hua_absent();
    cow_map(m);
    HuaMap* mp = m->as.m;
    int64_t i = map_find_idx(mp, k);
    if (i >= 0) {
        HuaVal oldk = mp->entries[i].key;
        HuaVal oldv = mp->entries[i].val;
        for (int64_t j = i; j + 1 < mp->len; j++) mp->entries[j] = mp->entries[j + 1];
        mp->len--;
        if (mp->buckets) {
            for (int64_t s = 0; s < mp->bucket_cap; s++) {
                if (mp->buckets[s] == i) mp->buckets[s] = -2;
                else if (mp->buckets[s] > i) mp->buckets[s]--;
            }
        }
        HuaVal res = hua_hold(oldv);
        hua_drop(oldk);
        hua_drop(oldv);
        return res;
    }
    return hua_absent();
}

HuaVal hua_rand_shuffled(HuaVal cap, HuaVal list) {
    HuaVal out = hua_list_new();
    if (list.tag != HUA_LIST || !list.as.l) return out;
    for (int64_t i = 0; i < list.as.l->len; i++) hua_list_add(&out, list.as.l->items[i]);
    if (cap.tag == HUA_CAP) {
        for (int64_t i = out.as.l->len - 1; i > 0; i--) {
            int64_t j = hua_rand_int(cap, 0, i);
            HuaVal tmp = out.as.l->items[i];
            out.as.l->items[i] = out.as.l->items[j];
            out.as.l->items[j] = tmp;
        }
    }
    return out;
}

HuaVal hua_sys_model(void) {
    return make_cap(CAP_MODEL);
}

HuaVal hua_ai_fake(HuaVal replies) {
    HuaVal v = make_cap(CAP_MODEL);
    v.as.cap->fake_replies = make_cap_box(replies);
    v.as.cap->reply_idx = 0;
    return v;
}

HuaVal hua_ai_ask(HuaVal cap, HuaVal prompt, const char* expect_kind, int64_t nvariants, ...) {
    (void)prompt;
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_replies ||
        cap.as.cap->reply_idx >= hua_list_len(*cap.as.cap->fake_replies)) {
        HuaVal fv[1] = { hua_text("no model reply") };
        const char* fn[1] = { "reason" };
        return hua_fail(hua_data("ai.Unavailable", 0, 1, fn, fv, "no model reply"));
    }
    HuaVal raw = hua_list_at(*cap.as.cap->fake_replies, cap.as.cap->reply_idx++);
    HuaVal parsed = hua_json_parse(raw);
    if (parsed.tag == HUA_RES && !parsed.as.res.ok) {
        HuaVal fv[2] = { hua_text("invalid json reply"), raw };
        const char* fn[2] = { "reason", "reply" };
        return hua_fail(hua_data("ai.BadReply", 1, 2, fn, fv, "invalid json reply"));
    }
    HuaVal pv = *parsed.as.res.val;
    if (nvariants > 0 && pv.tag == HUA_TEXT && pv.as.t) {
        va_list ap;
        va_start(ap, nvariants);
        for (int64_t i = 0; i < nvariants; i++) {
            const char* vn = va_arg(ap, const char*);
            if (strcmp(vn, pv.as.t) == 0) {
                va_end(ap);
                return hua_pass(hua_choice_of(vn, i, 0));
            }
        }
        va_end(ap);
        HuaVal fv[2] = { hua_text("unexpected choice variant"), raw };
        const char* fn[2] = { "reason", "reply" };
        return hua_fail(hua_data("ai.BadReply", 1, 2, fn, fv, "unexpected choice variant"));
    }
    (void)expect_kind;
    return hua_pass(pv);
}

/* csv.parse / csv.emit */
static HuaVal csv_err(const char* msg) {
    HuaVal fv[2] = { hua_text(msg), hua_text(msg) };
    const char* fn[2] = { "message", "reason" };
    return hua_fail(hua_data("csv.Error", 0, 2, fn, fv, msg));
}

HuaVal hua_csv_parse(HuaVal txt) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal rows = hua_list_new();
    if (!*s) return hua_pass(rows);
    const char* p = s;
    while (*p) {
        HuaVal row = hua_list_new();
        while (true) {
            SB cell = {0};
            sb_str(&cell, "");
            if (*p == '"') {
                p++;
                bool closed = false;
                while (*p) {
                    if (*p == '"') {
                        if (p[1] == '"') { sb_append(&cell, "\"", 1); p += 2; continue; }
                        p++;
                        closed = true;
                        break;
                    }
                    sb_append(&cell, p, 1);
                    p++;
                }
                if (!closed) { xfree(cell.buf); return csv_err("unclosed quote in csv"); }
                while (*p == ' ' || *p == '\t') p++;
            } else {
                while (*p && *p != ',' && *p != '\n' && *p != '\r') {
                    sb_append(&cell, p, 1);
                    p++;
                }
            }
            hua_list_add(&row, hua_text(cell.buf));
            xfree(cell.buf);
            if (*p == ',') { p++; continue; }
            break;
        }
        if (*p == '\r') p++;
        if (*p == '\n') p++;
        hua_list_add(&rows, row);
    }
    return hua_pass(rows);
}

HuaVal hua_csv_emit(HuaVal rows) {
    SB sb = {0};
    sb_str(&sb, "");
    if (rows.tag == HUA_LIST && rows.as.l) {
        for (int64_t r = 0; r < rows.as.l->len; r++) {
            HuaVal row = rows.as.l->items[r];
            if (r == 0 && row.tag == HUA_DATA && row.as.d && row.as.d->count > 0) {
                for (int64_t c = 0; c < row.as.d->count; c++) {
                    if (c > 0) sb_append(&sb, ",", 1);
                    const char* fn = row.as.d->field_names[c] ? row.as.d->field_names[c] : "";
                    sb_str(&sb, fn);
                }
                sb_append(&sb, "\n", 1);
            }
            if (row.tag == HUA_DATA && row.as.d) {
                for (int64_t c = 0; c < row.as.d->count; c++) {
                    if (c > 0) sb_append(&sb, ",", 1);
                    HuaVal t = hua_to_text(row.as.d->fields[c]);
                    bool need_q = strpbrk(t.as.t, ",\"\n\r") != NULL;
                    if (need_q) sb_append(&sb, "\"", 1);
                    for (const char* q = t.as.t; *q; q++) {
                        if (*q == '"') sb_str(&sb, "\"\""); else sb_append(&sb, q, 1);
                    }
                    if (need_q) sb_append(&sb, "\"", 1);
                }
                sb_append(&sb, "\n", 1);
            } else if (row.tag == HUA_LIST && row.as.l) {
                for (int64_t c = 0; c < row.as.l->len; c++) {
                    if (c > 0) sb_append(&sb, ",", 1);
                    HuaVal t = hua_to_text(row.as.l->items[c]);
                    bool need_q = strpbrk(t.as.t, ",\"\n\r") != NULL;
                    if (need_q) sb_append(&sb, "\"", 1);
                    for (const char* q = t.as.t; *q; q++) {
                        if (*q == '"') sb_str(&sb, "\"\""); else sb_append(&sb, q, 1);
                    }
                    if (need_q) sb_append(&sb, "\"", 1);
                }
                sb_append(&sb, "\n", 1);
            }
        }
    }
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

/* json.parse */
typedef struct {
    const char* p;
    const char* err;
} JsonP;

static void jp_ws(JsonP* jp) {
    while (*jp->p == ' ' || *jp->p == '\t' || *jp->p == '\n' || *jp->p == '\r') jp->p++;
}

static HuaVal jp_val(JsonP* jp);

static HuaVal jp_str(JsonP* jp) {
    if (*jp->p != '"') { jp->err = "expected '\"'"; return hua_nothing(); }
    jp->p++;
    SB sb = {0};
    sb_str(&sb, "");
    while (*jp->p && *jp->p != '"') {
        unsigned char c = (unsigned char)*jp->p;
        if (c < 0x20) { xfree(sb.buf); jp->err = "control char in string"; return hua_nothing(); }
        if (*jp->p == '\\') {
            jp->p++;
            char e = *jp->p;
            if (!e) { xfree(sb.buf); jp->err = "unclosed escape"; return hua_nothing(); }
            if (e == 'n') sb_append(&sb, "\n", 1);
            else if (e == 'r') sb_append(&sb, "\r", 1);
            else if (e == 't') sb_append(&sb, "\t", 1);
            else if (e == 'b') sb_append(&sb, "\b", 1);
            else if (e == 'f') sb_append(&sb, "\f", 1);
            else if (e == '"' || e == '\\' || e == '/') sb_append(&sb, &e, 1);
            else if (e == 'u') {
                unsigned int cp = 0;
                for (int i = 0; i < 4; i++) {
                    jp->p++;
                    char h = *jp->p;
                    if (!isxdigit((unsigned char)h)) { xfree(sb.buf); jp->err = "bad \\u escape"; return hua_nothing(); }
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (unsigned int)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned int)(h - 'a' + 10);
                    else cp |= (unsigned int)(h - 'A' + 10);
                }
                if (cp < 0x80) { char ch = (char)cp; sb_append(&sb, &ch, 1); }
                else if (cp < 0x800) {
                    char u[2] = { (char)(0xC0 | (cp >> 6)), (char)(0x80 | (cp & 0x3F)) };
                    sb_append(&sb, u, 2);
                } else {
                    char u[3] = { (char)(0xE0 | (cp >> 12)), (char)(0x80 | ((cp >> 6) & 0x3F)), (char)(0x80 | (cp & 0x3F)) };
                    sb_append(&sb, u, 3);
                }
            } else {
                xfree(sb.buf);
                jp->err = "unknown escape";
                return hua_nothing();
            }
            jp->p++;
            continue;
        }
        sb_append(&sb, jp->p, 1);
        jp->p++;
    }
    if (*jp->p != '"') { xfree(sb.buf); jp->err = "unclosed string"; return hua_nothing(); }
    jp->p++;
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

static HuaVal jp_val(JsonP* jp) {
    jp_ws(jp);
    char c = *jp->p;
    if (!c) { jp->err = "unexpected end of input"; return hua_nothing(); }
    if (c == '"') return jp_str(jp);
    if (c == 'n' && strncmp(jp->p, "null", 4) == 0) { jp->p += 4; return hua_nothing(); }
    if (c == 't' && strncmp(jp->p, "true", 4) == 0) { jp->p += 4; return hua_bool(true); }
    if (c == 'f' && strncmp(jp->p, "false", 5) == 0) { jp->p += 5; return hua_bool(false); }
    if (c == '[') {
        jp->p++;
        HuaVal arr = hua_list_new();
        jp_ws(jp);
        if (*jp->p == ']') { jp->p++; return arr; }
        while (true) {
            HuaVal el = jp_val(jp);
            if (jp->err) return hua_nothing();
            hua_list_add(&arr, el);
            jp_ws(jp);
            if (*jp->p == ',') { jp->p++; continue; }
            if (*jp->p == ']') { jp->p++; return arr; }
            jp->err = "expected ',' or ']'";
            return hua_nothing();
        }
    }
    if (c == '{') {
        jp->p++;
        HuaVal mp = hua_map_new();
        jp_ws(jp);
        if (*jp->p == '}') { jp->p++; return mp; }
        while (true) {
            jp_ws(jp);
            HuaVal k = jp_str(jp);
            if (jp->err) return hua_nothing();
            jp_ws(jp);
            if (*jp->p != ':') { jp->err = "expected ':'"; return hua_nothing(); }
            jp->p++;
            HuaVal v = jp_val(jp);
            if (jp->err) return hua_nothing();
            hua_map_set(&mp, k, v);
            jp_ws(jp);
            if (*jp->p == ',') { jp->p++; continue; }
            if (*jp->p == '}') { jp->p++; return mp; }
            jp->err = "expected ',' or '}'";
            return hua_nothing();
        }
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        const char* start = jp->p;
        if (*jp->p == '-') jp->p++;
        if (*jp->p == '0') jp->p++;
        else if (*jp->p >= '1' && *jp->p <= '9') { while (*jp->p >= '0' && *jp->p <= '9') jp->p++; }
        else { jp->err = "invalid number"; return hua_nothing(); }
        bool is_f = false;
        if (*jp->p == '.') {
            is_f = true; jp->p++;
            if (!(*jp->p >= '0' && *jp->p <= '9')) { jp->err = "invalid fraction"; return hua_nothing(); }
            while (*jp->p >= '0' && *jp->p <= '9') jp->p++;
        }
        if (*jp->p == 'e' || *jp->p == 'E') {
            is_f = true; jp->p++;
            if (*jp->p == '+' || *jp->p == '-') jp->p++;
            if (!(*jp->p >= '0' && *jp->p <= '9')) { jp->err = "invalid exponent"; return hua_nothing(); }
            while (*jp->p >= '0' && *jp->p <= '9') jp->p++;
        }
        size_t len = (size_t)(jp->p - start);
        char* buf = (char*)xmalloc(len + 1);
        memcpy(buf, start, len);
        buf[len] = '\0';
        HuaVal out = is_f ? hua_float(strtod(buf, NULL)) : hua_int(strtoll(buf, NULL, 10));
        xfree(buf);
        return out;
    }
    jp->err = "unexpected token";
    return hua_nothing();
}

HuaVal hua_json_parse(HuaVal txt) {
    JsonP jp = { (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "", NULL };
    HuaVal v = jp_val(&jp);
    if (!jp.err) {
        jp_ws(&jp);
        if (*jp.p) jp.err = "trailing characters";
    }
    if (jp.err) {
        HuaVal fv[2] = { hua_text(jp.err), hua_text(jp.err) };
        const char* fn[2] = { "message", "reason" };
        return hua_fail(hua_data("json.Error", 0, 2, fn, fv, jp.err));
    }
    return hua_pass(v);
}

#ifdef _WIN32
static HWND g_ui_hwnd = NULL;
static HDC g_ui_memdc = NULL;
static HBITMAP g_ui_bmp = NULL;
static int g_ui_w = 0, g_ui_h = 0;
static char g_ui_events[64][256];
static int g_ui_resizable = 0;
static wchar_t g_ui_hi = 0;
static int g_ui_ev_head = 0, g_ui_ev_tail = 0;

static void ui_push_event(const char* ev) {
    int nxt = (g_ui_ev_tail + 1) % 64;
    if (nxt == g_ui_ev_head) return;
    snprintf(g_ui_events[g_ui_ev_tail], 256, "%s", ev);
    g_ui_ev_tail = nxt;
}

static COLORREF ui_colorref(int64_t hex) {
    int r = (int)((hex >> 16) & 0xFF);
    int g = (int)((hex >> 8) & 0xFF);
    int b = (int)(hex & 0xFF);
    return RGB(r, g, b);
}

static wchar_t* ui_utf8_to_wide(const char* s) {
    if (!s) s = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

static int ui_hexval(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

/* Clipboard text goes out as one or more "paste:<utf8>" events of at most 200 bytes each,
   cut at character boundaries, so a long paste still fits the 256-byte event slots. */
static void ui_push_clipboard(void) {
    if (!OpenClipboard(g_ui_hwnd)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* w = (const wchar_t*)GlobalLock(h);
        if (w) {
            int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
            if (n > 1) {
                char* u = (char*)xmalloc((size_t)n);
                WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, NULL, NULL);
                size_t len = (size_t)n - 1, pos = 0;
                while (pos < len) {
                    size_t take = (len - pos > 200) ? 200 : (len - pos);
                    while (take > 0 && pos + take < len && (((unsigned char)u[pos + take]) & 0xC0) == 0x80) take--;
                    if (take == 0) break;
                    char ev[256];
                    memcpy(ev, "paste:", 6);
                    memcpy(ev + 6, u + pos, take);
                    ev[6 + take] = 0;
                    ui_push_event(ev);
                    pos += take;
                }
                xfree(u);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

static int ui_dpi_percent(HWND hwnd) {
    typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    GetDpiForWindowFn fn = u ? (GetDpiForWindowFn)(void*)GetProcAddress(u, "GetDpiForWindow") : NULL;
    UINT dpi = fn ? fn(hwnd) : 96;
    if (dpi < 48) dpi = 96;
    return (int)((dpi * 100) / 96);
}

static LRESULT CALLBACK hua_ui_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_DROPFILES: {
            HDROP hd = (HDROP)wp;
            UINT cnt = DragQueryFileW(hd, 0xFFFFFFFFu, NULL, 0);
            for (UINT i = 0; i < cnt && i < 4; i++) {
                wchar_t w[1024];
                UINT n = DragQueryFileW(hd, i, w, 1024);
                if (n == 0) continue;
                char u[1024];
                int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, u, (int)sizeof(u), NULL, NULL);
                if (k <= 0 || k > 240) continue;
                char ev[256];
                snprintf(ev, sizeof(ev), "drop:%s", u);
                ui_push_event(ev);
            }
            DragFinish(hd);
            return 0;
        }
        case WM_LBUTTONDOWN: {
            char buf[64];
            snprintf(buf, sizeof(buf), "click:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
            ui_push_event(buf);
            return 0;
        }
        case WM_CHAR: {
            wchar_t ch = (wchar_t)wp;
            wchar_t pair[3];
            int cnt = 0;
            if (ch < 32 || ch == 127) return 0;
            if (ch >= 0xD800 && ch <= 0xDBFF) { g_ui_hi = ch; return 0; }
            if (ch >= 0xDC00 && ch <= 0xDFFF) {
                if (!g_ui_hi) return 0;
                pair[0] = g_ui_hi; pair[1] = ch; cnt = 2; g_ui_hi = 0;
            } else {
                pair[0] = ch; cnt = 1; g_ui_hi = 0;
            }
            char u8[16];
            int k = WideCharToMultiByte(CP_UTF8, 0, pair, cnt, u8, (int)sizeof(u8) - 1, NULL, NULL);
            if (k <= 0) return 0;
            u8[k] = 0;
            char ev[40];
            snprintf(ev, sizeof(ev), "text:%s", u8);
            ui_push_event(ev);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int d = GET_WHEEL_DELTA_WPARAM(wp) / 120;
            if (d != 0) {
                char buf[32];
                snprintf(buf, sizeof(buf), "scroll:%d", -d);
                ui_push_event(buf);
            }
            return 0;
        }
        case WM_SIZE: {
            if (!g_ui_memdc || wp == SIZE_MINIMIZED) return DefWindowProcW(hwnd, msg, wp, lp);
            int nw = (int)LOWORD(lp), nh = (int)HIWORD(lp);
            if (nw > 0 && nh > 0 && (nw != g_ui_w || nh != g_ui_h)) {
                HDC scr = GetDC(hwnd);
                HBITMAP nb = CreateCompatibleBitmap(scr, nw, nh);
                ReleaseDC(hwnd, scr);
                if (nb) {
                    SelectObject(g_ui_memdc, nb);
                    if (g_ui_bmp) DeleteObject(g_ui_bmp);
                    g_ui_bmp = nb;
                    g_ui_w = nw;
                    g_ui_h = nh;
                    char buf[48];
                    snprintf(buf, sizeof(buf), "resize:%d,%d", nw, nh);
                    ui_push_event(buf);
                }
            }
            return 0;
        }
        case 0x02E0: { /* WM_DPICHANGED */
            if (g_ui_resizable) {
                char buf[32];
                RECT* sug = (RECT*)lp;
                snprintf(buf, sizeof(buf), "scale:%d", (int)((LOWORD(wp) * 100) / 96));
                ui_push_event(buf);
                if (sug) SetWindowPos(hwnd, NULL, sug->left, sug->top, sug->right - sug->left, sug->bottom - sug->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            char buf[64];
            int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl && wp == 'V') { ui_push_clipboard(); return 0; }
            if (ctrl && (wp == 'A' || wp == 'C' || wp == 'X' || wp == 'Z' || wp == 'Y')) {
                snprintf(buf, sizeof(buf), "key:CTRL_%c", (char)wp);
                ui_push_event(buf);
                return 0;
            }
            if (wp == VK_TAB) snprintf(buf, sizeof(buf), (GetKeyState(VK_SHIFT) & 0x8000) ? "key:SHIFT_TAB" : "key:TAB");
            else if (wp == VK_BACK) snprintf(buf, sizeof(buf), "key:BACKSPACE");
            else if (wp == VK_DELETE) snprintf(buf, sizeof(buf), "key:DELETE");
            else if (wp == VK_UP) snprintf(buf, sizeof(buf), "key:UP");
            else if (wp == VK_DOWN) snprintf(buf, sizeof(buf), "key:DOWN");
            else if (wp == VK_HOME) snprintf(buf, sizeof(buf), "key:HOME");
            else if (wp == VK_END) snprintf(buf, sizeof(buf), "key:END");
            else if (wp == VK_PRIOR) snprintf(buf, sizeof(buf), "key:PGUP");
            else if (wp == VK_NEXT) snprintf(buf, sizeof(buf), "key:PGDN");
            else if (wp == VK_SPACE) snprintf(buf, sizeof(buf), "key:SPACE");
            else if (wp == VK_RETURN) snprintf(buf, sizeof(buf), "key:ENTER");
            else if (wp == VK_RIGHT) snprintf(buf, sizeof(buf), "key:RIGHT");
            else if (wp == VK_LEFT) snprintf(buf, sizeof(buf), "key:LEFT");
            else if (wp == VK_ESCAPE) snprintf(buf, sizeof(buf), "key:ESC");
            else if (wp >= 'A' && wp <= 'Z') snprintf(buf, sizeof(buf), "key:%c", (char)(wp + 32));
            else if (wp >= '0' && wp <= '9') snprintf(buf, sizeof(buf), "key:%c", (char)wp);
            else return 0;
            ui_push_event(buf);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            if (g_ui_memdc) BitBlt(hdc, 0, 0, g_ui_w, g_ui_h, g_ui_memdc, 0, 0, SRCCOPY);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            ui_push_event("quit");
            DestroyWindow(hwnd);
            g_ui_hwnd = NULL;
            return 0;
        case WM_DESTROY:
            ui_push_event("quit");
            g_ui_hwnd = NULL;
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void hua_ui_resizable(void) { g_ui_resizable = 1; }

HuaVal hua_ui_open(HuaVal title, int64_t w, int64_t h) {
    if (g_ui_resizable) {
        /* Per-monitor DPI awareness (v2), looked up at run time so old Windows still starts. */
        typedef BOOL (WINAPI *SetDpiCtxFn)(HANDLE);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        SetDpiCtxFn fn = u ? (SetDpiCtxFn)(void*)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
        if (fn) fn((HANDLE)(intptr_t)-4);
    }
    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = hua_ui_wndproc;
    wc.hInstance = hi;
    wc.lpszClassName = L"HooahUIClass";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);

    RECT rc = {0, 0, (LONG)w, (LONG)h};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    if (g_ui_resizable) style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&rc, style, FALSE);
    wchar_t* wt = ui_utf8_to_wide(title.tag == HUA_TEXT ? title.as.t : "Hooah");
    g_ui_w = (int)w;
    g_ui_h = (int)h;
    g_ui_ev_head = g_ui_ev_tail = 0;
    g_ui_hi = 0;
    g_ui_hwnd = CreateWindowExW(0, L"HooahUIClass", wt, style | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hi, NULL);
    xfree(wt);
    if (!g_ui_hwnd) return hua_bool(false);

    HDC scr = GetDC(g_ui_hwnd);
    g_ui_memdc = CreateCompatibleDC(scr);
    g_ui_bmp = CreateCompatibleBitmap(scr, g_ui_w, g_ui_h);
    SelectObject(g_ui_memdc, g_ui_bmp);
    ReleaseDC(g_ui_hwnd, scr);
    DragAcceptFiles(g_ui_hwnd, TRUE);
    ShowWindow(g_ui_hwnd, SW_SHOW);
    UpdateWindow(g_ui_hwnd);
    if (g_ui_resizable) {
        char buf[32];
        snprintf(buf, sizeof(buf), "scale:%d", ui_dpi_percent(g_ui_hwnd));
        ui_push_event(buf);
    }
    return hua_bool(true);
}

HuaVal hua_ui_step(int64_t timeout_ms) {
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_ui_ev_head == g_ui_ev_tail && timeout_ms > 0 && g_ui_hwnd) {
        Sleep((DWORD)(timeout_ms > 50 ? 50 : timeout_ms));
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (!g_ui_hwnd && g_ui_ev_head == g_ui_ev_tail) return hua_text("quit");
    if (g_ui_ev_head != g_ui_ev_tail) {
        HuaVal out = hua_text(g_ui_events[g_ui_ev_head]);
        g_ui_ev_head = (g_ui_ev_head + 1) % 64;
        return out;
    }
    if (hua_ui_tick_poll(hua_clock_now_ms(hua_nothing()), 1)) return hua_text("tick");
    return hua_text("");
}

void hua_ui_clear(int64_t hex) {
    if (!g_ui_memdc) return;
    HBRUSH br = CreateSolidBrush(ui_colorref(hex));
    RECT r = {0, 0, g_ui_w, g_ui_h};
    FillRect(g_ui_memdc, &r, br);
    DeleteObject(br);
}

void hua_ui_rect(int64_t x, int64_t y, int64_t w, int64_t h, int64_t hex) {
    if (!g_ui_memdc) return;
    HBRUSH br = CreateSolidBrush(ui_colorref(hex));
    RECT r = {(LONG)x, (LONG)y, (LONG)(x + w), (LONG)(y + h)};
    FillRect(g_ui_memdc, &r, br);
    DeleteObject(br);
}

void hua_ui_box(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t hex) {
    if (!g_ui_memdc) return;
    COLORREF c = ui_colorref(hex);
    HBRUSH br = CreateSolidBrush(c);
    HPEN pen = CreatePen(PS_SOLID, 1, c);
    HGDIOBJ ob = SelectObject(g_ui_memdc, br);
    HGDIOBJ op = SelectObject(g_ui_memdc, pen);
    RoundRect(g_ui_memdc, (int)x, (int)y, (int)(x + w), (int)(y + h), (int)r, (int)r);
    SelectObject(g_ui_memdc, ob);
    SelectObject(g_ui_memdc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

void hua_ui_text(int64_t x, int64_t y, int64_t w, int64_t size, int64_t hex, HuaVal txt) {
    if (!g_ui_memdc) return;
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    wchar_t* ws = ui_utf8_to_wide(s);
    HFONT fnt = CreateFontW(-(int)size, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ of = SelectObject(g_ui_memdc, fnt);
    SetBkMode(g_ui_memdc, TRANSPARENT);
    SetTextColor(g_ui_memdc, ui_colorref(hex));
    RECT r = {(LONG)x, (LONG)y, (LONG)(x + (w > 0 ? w : g_ui_w)), (LONG)g_ui_h};
    DrawTextW(g_ui_memdc, ws, -1, &r, DT_LEFT | DT_TOP | (w > 0 ? DT_WORDBREAK : DT_SINGLELINE) | DT_NOPREFIX);
    SelectObject(g_ui_memdc, of);
    DeleteObject(fnt);
    xfree(ws);
}

/* One 8x16 bitmap glyph: rows is 32 hex digits (16 rows, leftmost pixel = high bit). Each
   horizontal run of set pixels is one fill, scaled by a whole number, with a single brush. */
void hua_ui_glyph(int64_t x, int64_t y, int64_t scale, int64_t hex, HuaVal rows) {
    if (!g_ui_memdc || scale < 1 || scale > 16) return;
    const char* s = (rows.tag == HUA_TEXT && rows.as.t) ? rows.as.t : "";
    if (strlen(s) < 32) return;
    HBRUSH br = CreateSolidBrush(ui_colorref(hex));
    for (int row = 0; row < 16; row++) {
        int hi = ui_hexval(s[row * 2]), lo = ui_hexval(s[row * 2 + 1]);
        if (hi < 0 || lo < 0) continue;
        int bits = hi * 16 + lo;
        int col = 0;
        while (col < 8) {
            if (!(bits & (0x80 >> col))) { col++; continue; }
            int start = col;
            while (col < 8 && (bits & (0x80 >> col))) col++;
            RECT r = {(LONG)(x + start * scale), (LONG)(y + row * scale), (LONG)(x + col * scale), (LONG)(y + (row + 1) * scale)};
            FillRect(g_ui_memdc, &r, br);
        }
    }
    DeleteObject(br);
}

void hua_ui_present(void) {
    if (!g_ui_hwnd || !g_ui_memdc) return;
    HDC hdc = GetDC(g_ui_hwnd);
    BitBlt(hdc, 0, 0, g_ui_w, g_ui_h, g_ui_memdc, 0, 0, SRCCOPY);
    ReleaseDC(g_ui_hwnd, hdc);
}

HuaVal hua_ui_copy(HuaVal txt) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    wchar_t* ws = ui_utf8_to_wide(s);
    size_t bytes = (wcslen(ws) + 1) * sizeof(wchar_t);
    bool ok = false;
    if (OpenClipboard(g_ui_hwnd)) {
        EmptyClipboard();
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, bytes);
        if (hg) {
            void* dst = GlobalLock(hg);
            if (dst) {
                memcpy(dst, ws, bytes);
                GlobalUnlock(hg);
                if (SetClipboardData(CF_UNICODETEXT, hg)) ok = true;
                else GlobalFree(hg);
            } else {
                GlobalFree(hg);
            }
        }
        CloseClipboard();
    }
    xfree(ws);
    return hua_bool(ok);
}
#else
HuaVal hua_ui_open(HuaVal title, int64_t w, int64_t h) { (void)title; (void)w; (void)h; return hua_bool(false); }
HuaVal hua_ui_step(int64_t timeout_ms) { (void)timeout_ms; return hua_text("quit"); }
void hua_ui_clear(int64_t hex) { (void)hex; }
void hua_ui_rect(int64_t x, int64_t y, int64_t w, int64_t h, int64_t hex) { (void)x;(void)y;(void)w;(void)h;(void)hex; }
void hua_ui_box(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t hex) { (void)x;(void)y;(void)w;(void)h;(void)r;(void)hex; }
void hua_ui_text(int64_t x, int64_t y, int64_t w, int64_t size, int64_t hex, HuaVal txt) { (void)x;(void)y;(void)w;(void)size;(void)hex;(void)txt; }
void hua_ui_glyph(int64_t x, int64_t y, int64_t scale, int64_t hex, HuaVal rows) { (void)x;(void)y;(void)scale;(void)hex;(void)rows; }
void hua_ui_resizable(void) {}
void hua_ui_present(void) {}
HuaVal hua_ui_copy(HuaVal txt) { (void)txt; return hua_bool(false); }
#endif

/* ---------------------------------------------------------------- env & stdin */

HuaVal hua_sys_env(HuaVal name) {
    const char* k = (name.tag == HUA_TEXT && name.as.t) ? name.as.t : "";
    if (!k[0]) return hua_absent();
    const char* v = getenv(k);
    if (!v) return hua_absent();
    return hua_hold(hua_text(v));
}

HuaVal hua_sys_read_line(void) {
    SB sb = {0};
    int ch = fgetc(stdin);
    if (ch == EOF) return hua_absent();
    while (ch != EOF && ch != '\n') {
        if (ch != '\r') {
            char c = (char)ch;
            sb_append(&sb, &c, 1);
        }
        ch = fgetc(stdin);
    }
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return hua_hold(out);
}

/* ---------------------------------------------------------------- proc */

static HuaVal make_proc_result(int64_t code, const char* out_s) {
    const char* fn[3] = { "code", "stdout", "ok" };
    HuaVal fv[3] = { hua_int(code), hua_text(out_s ? out_s : ""), hua_bool(code == 0) };
    return hua_data("proc.Result", 0, 3, fn, fv, NULL);
}

HuaVal hua_sys_proc(void) {
    HuaVal v = make_cap(CAP_PROC);
    v.as.cap->fake_procs = NULL;
    return v;
}

HuaVal hua_proc_fake(HuaVal cmds) {
    HuaVal v = make_cap(CAP_PROC);
    v.as.cap->fake_procs = make_cap_box(cmds);
    return v;
}

HuaVal hua_proc_run(HuaVal cap, HuaVal cmd) {
    const char* cstr = (cmd.tag == HUA_TEXT && cmd.as.t) ? cmd.as.t : "";
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, cmd);
        if (opt.as.opt.has) {
            HuaVal s = hua_to_text(*opt.as.opt.inner);
            return hua_pass(make_proc_result(0, (s.tag == HUA_TEXT && s.as.t) ? s.as.t : ""));
        }
        return hua_fail(hua_text("proc: no fake command matched"));
    }
    if (!cstr[0]) return hua_fail(hua_text("proc: empty command"));
#ifdef _WIN32
    FILE* fp = _popen(cstr, "rb");
#else
    FILE* fp = popen(cstr, "r");
#endif
    if (!fp) return hua_fail(hua_text("proc: failed to start command"));
    SB sb = {0};
    char buf[4096];
    size_t nr;
    while ((nr = fread(buf, 1, sizeof(buf), fp)) > 0) {
        sb_append(&sb, buf, nr);
    }
#ifdef _WIN32
    int rc = _pclose(fp);
#else
    int st = pclose(fp);
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : st;
#endif
    HuaVal out = hua_pass(make_proc_result((int64_t)rc, sb.buf ? sb.buf : ""));
    xfree(sb.buf);
    return out;
}

/* proc.run_args(exe, args, timeout_ms): no shell, argv array, optional timeout and kill (0 = no timeout).
   Output (stdout + stderr) is capped at PROC_OUT_CAP bytes. Windows children run in a Job Object that
   kills the whole tree on timeout or when the program ends. POSIX children get their own process group. */
#define PROC_OUT_CAP ((size_t)64 * 1024 * 1024)

#ifdef _WIN32
static wchar_t* proc_wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, n);
    return w;
}

/* Quote one argument by the rules CommandLineToArgvW / the C runtime use to split it back. */
static void proc_quote_arg(SB* sb, const char* a) {
    bool plain = a[0] != '\0';
    for (const char* p = a; *p; p++) {
        if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\v' || *p == '"') { plain = false; break; }
    }
    if (plain) { sb_str(sb, a); return; }
    sb_append(sb, "\"", 1);
    for (const char* p = a;; p++) {
        size_t bs = 0;
        while (*p == '\\') { bs++; p++; }
        if (*p == '\0') {
            for (size_t i = 0; i < bs * 2; i++) sb_append(sb, "\\", 1);
            break;
        }
        if (*p == '"') {
            for (size_t i = 0; i < bs * 2 + 1; i++) sb_append(sb, "\\", 1);
            sb_append(sb, "\"", 1);
        } else {
            for (size_t i = 0; i < bs; i++) sb_append(sb, "\\", 1);
            sb_append(sb, p, 1);
        }
    }
    sb_append(sb, "\"", 1);
}
#endif

HuaVal hua_proc_run_args(HuaVal cap, HuaVal exe, HuaVal args, HuaVal timeout_ms) {
    const char* ex = (exe.tag == HUA_TEXT && exe.as.t) ? exe.as.t : "";
    int64_t n = (args.tag == HUA_LIST && args.as.l) ? args.as.l->len : 0;
    int64_t tmo = (timeout_ms.tag == HUA_INT) ? timeout_ms.as.i : 0;
    if (tmo < 0) tmo = 0;
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        /* fake key: the exe and each argument joined by single spaces */
        SB key = {0};
        sb_str(&key, ex);
        for (int64_t i = 0; i < n; i++) {
            HuaVal a = args.as.l->items[i];
            sb_append(&key, " ", 1);
            sb_str(&key, (a.tag == HUA_TEXT && a.as.t) ? a.as.t : "");
        }
        HuaVal k = hua_text(key.buf ? key.buf : "");
        xfree(key.buf);
        HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, k);
        if (opt.as.opt.has) {
            HuaVal s = hua_to_text(*opt.as.opt.inner);
            return hua_pass(make_proc_result(0, (s.tag == HUA_TEXT && s.as.t) ? s.as.t : ""));
        }
        return hua_fail(hua_text("proc: no fake command matched"));
    }
    if (!ex[0]) return hua_fail(hua_text("proc: empty program"));
    for (int64_t i = 0; i < n; i++) {
        HuaVal a = args.as.l->items[i];
        if (a.tag != HUA_TEXT) return hua_fail(hua_text("proc: every argument must be Text"));
    }
    SB sb = {0};
    bool timed_out = false, capped = false;
    int64_t rc = 0;
#ifdef _WIN32
    SB cl = {0};
    proc_quote_arg(&cl, ex);
    for (int64_t i = 0; i < n; i++) {
        sb_append(&cl, " ", 1);
        proc_quote_arg(&cl, args.as.l->items[i].as.t ? args.as.l->items[i].as.t : "");
    }
    wchar_t* wcl = proc_wide(cl.buf ? cl.buf : "");
    xfree(cl.buf);
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = NULL; sa.bInheritHandle = TRUE;
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) { xfree(wcl); return hua_fail(hua_text("proc: could not create a pipe")); }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = (nul != INVALID_HANDLE_VALUE) ? nul : NULL;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    BOOL ok = CreateProcessW(NULL, wcl, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &si, &pi);
    xfree(wcl);
    CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return hua_fail(hua_text("proc: failed to start program")); }
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl;
        memset(&jl, 0, sizeof(jl));
        jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof(jl));
        if (!AssignProcessToJobObject(job, pi.hProcess)) { CloseHandle(job); job = NULL; }
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        DWORD avail = 0;
        char buf[4096];
        if (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail > 0) {
            DWORD got = 0;
            if (ReadFile(rd, buf, (DWORD)(avail < sizeof(buf) ? avail : sizeof(buf)), &got, NULL) && got > 0) {
                if (sb.len + got <= PROC_OUT_CAP) sb_append(&sb, buf, got);
                else { capped = true; }
            }
            if (capped) break;
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
            /* process ended: drain what is left, then stop */
            if (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail > 0) continue;
            break;
        }
        if (tmo > 0 && (int64_t)(GetTickCount64() - t0) >= tmo) { timed_out = true; break; }
        Sleep(5);
    }
    if (timed_out || capped) {
        if (job) TerminateJobObject(job, 1); else TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
    }
    DWORD ec = 0;
    GetExitCodeProcess(pi.hProcess, &ec);
    rc = (int64_t)ec;
    CloseHandle(rd);
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);
#else
    int pfd[2];
    if (pipe(pfd) != 0) return hua_fail(hua_text("proc: could not create a pipe"));
    char** argv = (char**)xmalloc((size_t)(n + 2) * sizeof(char*));
    argv[0] = (char*)ex;
    for (int64_t i = 0; i < n; i++) argv[i + 1] = (char*)args.as.l->items[i].as.t;
    argv[n + 1] = NULL;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); xfree(argv); return hua_fail(hua_text("proc: failed to start program")); }
    if (pid == 0) {
        setpgid(0, 0);
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) { dup2(dn, 0); close(dn); }
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        close(pfd[0]); close(pfd[1]);
        execvp(ex, argv);
        _exit(127);
    }
    setpgid(pid, pid);
    close(pfd[1]);
    xfree(argv);
    struct timespec ts0;
    clock_gettime(CLOCK_MONOTONIC, &ts0);
    for (;;) {
        int wait_ms = 100;
        if (tmo > 0) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            int64_t el = (int64_t)(ts.tv_sec - ts0.tv_sec) * 1000 + (ts.tv_nsec - ts0.tv_nsec) / 1000000;
            if (el >= tmo) { timed_out = true; break; }
            if (tmo - el < wait_ms) wait_ms = (int)(tmo - el);
        }
        struct pollfd pf;
        pf.fd = pfd[0]; pf.events = POLLIN; pf.revents = 0;
        int pr = poll(&pf, 1, wait_ms);
        if (pr > 0) {
            char buf[4096];
            ssize_t got = read(pfd[0], buf, sizeof(buf));
            if (got > 0) {
                if (sb.len + (size_t)got <= PROC_OUT_CAP) sb_append(&sb, buf, (size_t)got);
                else { capped = true; break; }
            } else if (got == 0) break;
        }
    }
    if (timed_out || capped) kill(-pid, SIGKILL);
    close(pfd[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
#endif
    if (timed_out) { xfree(sb.buf); return hua_fail(hua_text("proc: timed out")); }
    if (capped) { xfree(sb.buf); return hua_fail(hua_text("proc: output over 64 MB")); }
    HuaVal out = hua_pass(make_proc_result(rc, sb.buf ? sb.buf : ""));
    xfree(sb.buf);
    return out;
}

/* ---------------------------------------------------------------- hash
   hash.sha1 / hash.sha256 / hash.sha512 (text): hex digest of the text's UTF-8 bytes. Pure. */
static uint32_t h_rol32(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }
static uint32_t h_ror32(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
static uint64_t h_ror64(uint64_t x, int n) { return (x >> n) | (x << (64 - n)); }

static void h_hex(SB* out, const uint8_t* d, size_t n) {
    static const char* hx = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        char c[2] = { hx[d[i] >> 4], hx[d[i] & 15] };
        sb_append(out, c, 2);
    }
}

/* Pad message: 0x80, zeros, then the bit length (8 bytes big-endian; 16 for sha512). Caller frees. */
static uint8_t* h_pad(const uint8_t* m, size_t n, size_t block, size_t lenbytes, size_t* outn) {
    size_t total = ((n + 1 + lenbytes + block - 1) / block) * block;
    uint8_t* p = (uint8_t*)xmalloc(total);
    memset(p, 0, total);
    if (n) memcpy(p, m, n);
    p[n] = 0x80;
    uint64_t bits = (uint64_t)n * 8u;
    for (int i = 0; i < 8; i++) p[total - 1 - i] = (uint8_t)(bits >> (8 * i));
    *outn = total;
    return p;
}

static void h_sha1(const uint8_t* m, size_t n, uint8_t out[20]) {
    uint32_t h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    size_t tn; uint8_t* p = h_pad(m, n, 64, 8, &tn);
    for (size_t off = 0; off < tn; off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)p[off+4*i] << 24) | ((uint32_t)p[off+4*i+1] << 16) | ((uint32_t)p[off+4*i+2] << 8) | p[off+4*i+3];
        for (int i = 16; i < 80; i++) w[i] = h_rol32(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6u; }
            uint32_t t = h_rol32(a, 5) + f + e + k + w[i];
            e = d; d = c; c = h_rol32(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    xfree(p);
    for (int i = 0; i < 5; i++) { out[4*i] = (uint8_t)(h[i] >> 24); out[4*i+1] = (uint8_t)(h[i] >> 16); out[4*i+2] = (uint8_t)(h[i] >> 8); out[4*i+3] = (uint8_t)h[i]; }
}

static const uint32_t H256K[64] = {
0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };

static void h_sha256(const uint8_t* m, size_t n, uint8_t out[32]) {
    uint32_t h[8] = { 0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u };
    size_t tn; uint8_t* p = h_pad(m, n, 64, 8, &tn);
    for (size_t off = 0; off < tn; off += 64) {
        uint32_t w[64];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)p[off+4*i] << 24) | ((uint32_t)p[off+4*i+1] << 16) | ((uint32_t)p[off+4*i+2] << 8) | p[off+4*i+3];
        for (int i = 16; i < 64; i++) {
            uint32_t s0 = h_ror32(w[i-15], 7) ^ h_ror32(w[i-15], 18) ^ (w[i-15] >> 3);
            uint32_t s1 = h_ror32(w[i-2], 17) ^ h_ror32(w[i-2], 19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 64; i++) {
            uint32_t S1 = h_ror32(e, 6) ^ h_ror32(e, 11) ^ h_ror32(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + H256K[i] + w[i];
            uint32_t S0 = h_ror32(a, 2) ^ h_ror32(a, 13) ^ h_ror32(a, 22);
            uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    xfree(p);
    for (int i = 0; i < 8; i++) { out[4*i] = (uint8_t)(h[i] >> 24); out[4*i+1] = (uint8_t)(h[i] >> 16); out[4*i+2] = (uint8_t)(h[i] >> 8); out[4*i+3] = (uint8_t)h[i]; }
}

static const uint64_t H512K[80] = {
0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL };

static void h_sha512(const uint8_t* m, size_t n, uint8_t out[64]) {
    uint64_t h[8] = { 0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,
                      0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL };
    size_t tn; uint8_t* p = h_pad(m, n, 128, 16, &tn);
    for (size_t off = 0; off < tn; off += 128) {
        uint64_t w[80];
        for (int i = 0; i < 16; i++) {
            uint64_t v = 0;
            for (int j = 0; j < 8; j++) v = (v << 8) | p[off + 8*i + j];
            w[i] = v;
        }
        for (int i = 16; i < 80; i++) {
            uint64_t s0 = h_ror64(w[i-15], 1) ^ h_ror64(w[i-15], 8) ^ (w[i-15] >> 7);
            uint64_t s1 = h_ror64(w[i-2], 19) ^ h_ror64(w[i-2], 61) ^ (w[i-2] >> 6);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint64_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 80; i++) {
            uint64_t S1 = h_ror64(e, 14) ^ h_ror64(e, 18) ^ h_ror64(e, 41);
            uint64_t ch = (e & f) ^ (~e & g);
            uint64_t t1 = hh + S1 + ch + H512K[i] + w[i];
            uint64_t S0 = h_ror64(a, 28) ^ h_ror64(a, 34) ^ h_ror64(a, 39);
            uint64_t mj = (a & b) ^ (a & c) ^ (b & c);
            uint64_t t2 = S0 + mj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    xfree(p);
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) out[8*i + j] = (uint8_t)(h[i] >> (56 - 8*j));
}

static HuaVal h_digest(HuaVal txt, int which) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    size_t n = strlen(s);
    uint8_t d[64]; size_t dn;
    if (which == 1) { h_sha1((const uint8_t*)s, n, d); dn = 20; }
    else if (which == 256) { h_sha256((const uint8_t*)s, n, d); dn = 32; }
    else { h_sha512((const uint8_t*)s, n, d); dn = 64; }
    SB sb = {0};
    h_hex(&sb, d, dn);
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}
HuaVal hua_hash_sha1(HuaVal txt) { return h_digest(txt, 1); }
HuaVal hua_hash_sha256(HuaVal txt) { return h_digest(txt, 256); }
HuaVal hua_hash_sha512(HuaVal txt) { return h_digest(txt, 512); }

/* ---------------------------------------------------------------- base64
   base64.encode(text): standard alphabet with = padding, of the text's UTF-8 bytes.
   base64.decode(text): the decoded text, or absent when the input is not valid base64 (whitespace is
   ignored) or the bytes are not valid UTF-8 text without a NUL byte. */
static const char B64A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

HuaVal hua_base64_encode(HuaVal txt) {
    const unsigned char* s = (const unsigned char*)((txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "");
    size_t n = strlen((const char*)s);
    SB sb = {0};
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)s[i] << 16;
        if (i + 1 < n) v |= (uint32_t)s[i + 1] << 8;
        if (i + 2 < n) v |= s[i + 2];
        char c[4] = { B64A[(v >> 18) & 63], B64A[(v >> 12) & 63],
                      (i + 1 < n) ? B64A[(v >> 6) & 63] : '=', (i + 2 < n) ? B64A[v & 63] : '=' };
        sb_append(&sb, c, 4);
    }
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}

static bool b64_valid_utf8(const unsigned char* s, size_t n) {
    size_t i = 0;
    while (i < n) {
        unsigned char c = s[i];
        size_t len; uint32_t cp;
        if (c == 0) return false;
        if (c < 0x80) { i++; continue; }
        else if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07; }
        else return false;
        if (i + len > n) return false;
        for (size_t j = 1; j < len; j++) {
            if ((s[i + j] & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (s[i + j] & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return false;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += len;
    }
    return true;
}

HuaVal hua_base64_decode(HuaVal txt) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    unsigned char* out = (unsigned char*)xmalloc(strlen(s) / 4 * 3 + 4);
    size_t on = 0;
    uint32_t acc = 0; int bits = 0, pad = 0;
    for (const char* p = s; *p; p++) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') { pad++; continue; }
        if (pad) { xfree(out); return hua_absent(); }
        const char* q = strchr(B64A, c);
        if (!q || !c) { xfree(out); return hua_absent(); }
        acc = (acc << 6) | (uint32_t)(q - B64A);
        bits += 6;
        if (bits >= 8) { bits -= 8; out[on++] = (unsigned char)((acc >> bits) & 0xFF); }
    }
    if (pad > 2 || (bits != 0 && (acc & ((1u << bits) - 1)) != 0) || (bits == 6)) { xfree(out); return hua_absent(); }
    if (!b64_valid_utf8(out, on)) { xfree(out); return hua_absent(); }
    out[on] = 0;
    HuaVal r = hua_hold(hua_text((const char*)out));
    xfree(out);
    return r;
}

/* ---------------------------------------------------------------- zip
   files.zip_list(zip) -> ["<uncompressed size> <name>", ...]
   files.unzip(zip, dest_dir): extracts; refuses unsafe names (.., absolute, drive letters, control chars,
     backslash tricks), existing files, encrypted or ZIP64 entries, and archives over the size/entry caps.
   files.zip(dest_zip, [paths]): stores the files (no compression) under their relative paths.
   Real files only (not fake_files). */
#define ZIP_MAX_ENTRIES 20000
#define ZIP_MAX_FILE ((uint64_t)512 * 1024 * 1024)
#define ZIP_MAX_TOTAL ((uint64_t)2048 * 1024 * 1024)

static uint32_t z_crc_table[256];
static bool z_crc_ready = false;
static uint32_t z_crc32(const uint8_t* p, size_t n) {
    if (!z_crc_ready) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            z_crc_table[i] = c;
        }
        z_crc_ready = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = z_crc_table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

/* ---- inflate (RFC 1951), bounds-checked; based on the public-domain "puff" design ---- */
typedef struct { const uint8_t* in; size_t inlen, incnt; uint32_t bitbuf; int bitcnt; uint8_t* out; size_t outlen, outcnt; } ZInf;
typedef struct { int16_t count[16]; int16_t symbol[288]; } ZHuff;

static int z_bits(ZInf* s, int need) {
    long val = (long)s->bitbuf;
    while (s->bitcnt < need) {
        if (s->incnt >= s->inlen) return -1;
        val |= (long)s->in[s->incnt++] << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = (uint32_t)(val >> need);
    s->bitcnt -= need;
    return (int)(val & ((1L << need) - 1));
}
static int z_decode(ZInf* s, const ZHuff* h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        int b = z_bits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -2;
}
static int z_construct(ZHuff* h, const int16_t* length, int n) {
    int offs[16];
    for (int len = 0; len <= 15; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len <= 15; len++) { left <<= 1; left -= h->count[len]; if (left < 0) return left; }
    offs[1] = 0;
    for (int len = 1; len < 15; len++) offs[len + 1] = offs[len] + h->count[len];
    for (int sym = 0; sym < n; sym++) if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (int16_t)sym;
    return left;
}
static const int16_t Z_LBASE[29] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const int16_t Z_LEXT[29] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const int16_t Z_DBASE[30] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const int16_t Z_DEXT[30] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};

static int z_codes(ZInf* s, const ZHuff* lc, const ZHuff* dc) {
    for (;;) {
        int sym = z_decode(s, lc);
        if (sym < 0) return -1;
        if (sym < 256) {
            if (s->outcnt >= s->outlen) return -2;
            s->out[s->outcnt++] = (uint8_t)sym;
        } else if (sym == 256) {
            return 0;
        } else {
            sym -= 257;
            if (sym >= 29) return -3;
            int e = z_bits(s, Z_LEXT[sym]);
            if (e < 0) return -1;
            size_t len = (size_t)(Z_LBASE[sym] + e);
            int ds = z_decode(s, dc);
            if (ds < 0 || ds >= 30) return -3;
            e = z_bits(s, Z_DEXT[ds]);
            if (e < 0) return -1;
            size_t dist = (size_t)(Z_DBASE[ds] + e);
            if (dist > s->outcnt) return -3;
            if (s->outcnt + len > s->outlen) return -2;
            for (size_t i = 0; i < len; i++) { s->out[s->outcnt] = s->out[s->outcnt - dist]; s->outcnt++; }
        }
    }
}
static int z_fixed(ZInf* s) {
    static ZHuff lc, dc; static bool ready = false;
    if (!ready) {
        int16_t l[288]; int sym;
        for (sym = 0; sym < 144; sym++) l[sym] = 8;
        for (; sym < 256; sym++) l[sym] = 9;
        for (; sym < 280; sym++) l[sym] = 7;
        for (; sym < 288; sym++) l[sym] = 8;
        z_construct(&lc, l, 288);
        for (sym = 0; sym < 30; sym++) l[sym] = 5;
        z_construct(&dc, l, 30);
        ready = true;
    }
    return z_codes(s, &lc, &dc);
}
static int z_dynamic(ZInf* s) {
    static const int16_t order[19] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    int16_t lengths[320];
    ZHuff lc, dc;
    int nlen = z_bits(s, 5), ndist = z_bits(s, 5), ncode = z_bits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return -1;
    nlen += 257; ndist += 1; ncode += 4;
    if (nlen > 286 || ndist > 30) return -3;
    int idx;
    for (idx = 0; idx < ncode; idx++) { int b = z_bits(s, 3); if (b < 0) return -1; lengths[order[idx]] = (int16_t)b; }
    for (; idx < 19; idx++) lengths[order[idx]] = 0;
    if (z_construct(&lc, lengths, 19) != 0) return -3;
    idx = 0;
    while (idx < nlen + ndist) {
        int sym = z_decode(s, &lc);
        if (sym < 0) return -1;
        if (sym < 16) { lengths[idx++] = (int16_t)sym; }
        else {
            int len = 0, rep;
            if (sym == 16) { if (idx == 0) return -3; len = lengths[idx - 1]; rep = 3 + z_bits(s, 2); }
            else if (sym == 17) rep = 3 + z_bits(s, 3);
            else rep = 11 + z_bits(s, 7);
            if (rep < 3 || idx + rep > nlen + ndist) return -3;
            while (rep--) lengths[idx++] = (int16_t)len;
        }
    }
    if (lengths[256] == 0) return -3;
    int err = z_construct(&lc, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lc.count[0] != 1)) return -3;
    err = z_construct(&dc, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - dc.count[0] != 1)) return -3;
    return z_codes(s, &lc, &dc);
}
/* Inflates exactly into out[0..outlen); returns true only if the stream ends having produced outlen bytes. */
static bool z_inflate(const uint8_t* in, size_t inlen, uint8_t* out, size_t outlen) {
    ZInf s;
    memset(&s, 0, sizeof(s));
    s.in = in; s.inlen = inlen; s.out = out; s.outlen = outlen;
    int last, err = 0;
    do {
        last = z_bits(&s, 1);
        int type = z_bits(&s, 2);
        if (last < 0 || type < 0) return false;
        if (type == 0) {
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.incnt + 4 > s.inlen) return false;
            unsigned len = s.in[s.incnt] | (s.in[s.incnt + 1] << 8);
            unsigned nlen = s.in[s.incnt + 2] | (s.in[s.incnt + 3] << 8);
            s.incnt += 4;
            if (len != (~nlen & 0xFFFF)) return false;
            if (s.incnt + len > s.inlen || s.outcnt + len > s.outlen) return false;
            if (len) memcpy(s.out + s.outcnt, s.in + s.incnt, len);
            s.incnt += len; s.outcnt += len;
        } else if (type == 1) err = z_fixed(&s);
        else if (type == 2) err = z_dynamic(&s);
        else return false;
        if (err != 0) return false;
    } while (!last);
    return s.outcnt == outlen;
}

/* ---- zip container ---- */
static uint32_t z_u16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t z_u32(const uint8_t* p) { return z_u16(p) | (z_u16(p + 2) << 16); }

typedef struct { char* name; uint32_t method, crc, csize, usize, lho, flags; } ZEnt;

static FILE* z_fopen(const char* path, bool write) {
#ifdef _WIN32
    wchar_t* w = fs_wide(path);
    FILE* f = _wfopen(w, write ? L"wb" : L"rb");
    xfree(w);
    return f;
#else
    return fopen(path, write ? "wb" : "rb");
#endif
}
static uint8_t* z_read_file(const char* path, size_t* n, const char** why) {
    FILE* f = z_fopen(path, false);
    if (!f) { *why = "cannot open the file"; return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || (uint64_t)sz > (uint64_t)ZIP_MAX_TOTAL) { fclose(f); *why = "the file is too large"; return NULL; }
    uint8_t* buf = (uint8_t*)xmalloc((size_t)sz + 1);
    size_t got = sz ? fread(buf, 1, (size_t)sz, f) : 0;
    fclose(f);
    if (got != (size_t)sz) { xfree(buf); *why = "cannot read the file"; return NULL; }
    *n = got;
    return buf;
}
static void z_free_ents(ZEnt* e, int n) { for (int i = 0; i < n; i++) xfree(e[i].name); xfree(e); }

/* Parses the central directory. Returns entry count (>=0) or -1 with *why set. */
static int z_parse(const uint8_t* d, size_t n, ZEnt** outents, const char** why) {
    *outents = NULL;
    if (n < 22) { *why = "not a zip file"; return -1; }
    size_t lo = n > 22 + 65535 ? n - 22 - 65535 : 0;
    size_t eocd = (size_t)-1;
    for (size_t i = n - 22 + 1; i-- > lo;) { if (z_u32(d + i) == 0x06054b50u) { eocd = i; break; } }
    if (eocd == (size_t)-1) { *why = "not a zip file"; return -1; }
    uint32_t count = z_u16(d + eocd + 10), cdsize = z_u32(d + eocd + 12), cdoff = z_u32(d + eocd + 16);
    if (count == 0xFFFF || cdsize == 0xFFFFFFFFu || cdoff == 0xFFFFFFFFu) { *why = "zip64 archives are not supported"; return -1; }
    if (count > ZIP_MAX_ENTRIES) { *why = "too many entries"; return -1; }
    if ((uint64_t)cdoff + cdsize > n) { *why = "the zip directory is damaged"; return -1; }
    ZEnt* ents = (ZEnt*)xmalloc(sizeof(ZEnt) * (count ? count : 1));
    memset(ents, 0, sizeof(ZEnt) * (count ? count : 1));
    size_t p = cdoff;
    for (uint32_t i = 0; i < count; i++) {
        if (p + 46 > n || z_u32(d + p) != 0x02014b50u) { z_free_ents(ents, (int)i); *why = "the zip directory is damaged"; return -1; }
        uint32_t nl = z_u16(d + p + 28), el = z_u16(d + p + 30), cl = z_u16(d + p + 32);
        if (p + 46 + nl + el + cl > n) { z_free_ents(ents, (int)i); *why = "the zip directory is damaged"; return -1; }
        ents[i].flags = z_u16(d + p + 8);
        ents[i].method = z_u16(d + p + 10);
        ents[i].crc = z_u32(d + p + 16);
        ents[i].csize = z_u32(d + p + 20);
        ents[i].usize = z_u32(d + p + 24);
        ents[i].lho = z_u32(d + p + 42);
        ents[i].name = (char*)xmalloc((size_t)nl + 1);
        memcpy(ents[i].name, d + p + 46, nl);
        ents[i].name[nl] = '\0';
        p += 46 + nl + el + cl;
    }
    *outents = ents;
    return (int)count;
}

/* A name is safe when it is relative, has no .. or . parts, no drive letter or stream colon, no control
   characters, and no empty name. Backslashes count as separators. */
static bool z_safe_name(const char* nm) {
    size_t n = strlen(nm);
    if (n == 0) return false;
    if (nm[0] == '/' || nm[0] == '\\') return false;
    size_t start = 0;
    for (size_t i = 0; i <= n; i++) {
        unsigned char c = (unsigned char)nm[i];
        if (i < n && (c < 32 || c == 127 || c == ':')) return false;
        if (i == n || c == '/' || c == '\\') {
            size_t len = i - start;
            if (len == 2 && nm[start] == '.' && nm[start + 1] == '.') return false;
            if (len == 1 && nm[start] == '.') return false;
            start = i + 1;
        }
    }
    return true;
}
static bool z_is_dir_name(const char* nm) { size_t n = strlen(nm); return n > 0 && (nm[n - 1] == '/' || nm[n - 1] == '\\'); }

static HuaVal z_real_path(HuaVal cap, HuaVal p) {
    return (cap.tag == HUA_CAP) ? join_rel_path(cap.as.cap->root_dir, p.as.t ? p.as.t : "") : p;
}

HuaVal hua_cap_zip_list(HuaVal cap, HuaVal zpath) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return fs_failed(zpath, "zip needs real files");
    HuaVal rp = z_real_path(cap, zpath);
    size_t n = 0; const char* why = "";
    uint8_t* d = z_read_file(rp.as.t ? rp.as.t : "", &n, &why);
    if (!d) return fs_failed(zpath, why);
    ZEnt* ents = NULL;
    int cnt = z_parse(d, n, &ents, &why);
    if (cnt < 0) { xfree(d); return fs_failed(zpath, why); }
    HuaVal l = hua_list_new();
    for (int i = 0; i < cnt; i++) {
        char num[32];
        snprintf(num, sizeof(num), "%u ", (unsigned)ents[i].usize);
        SB sb = {0};
        sb_str(&sb, num);
        sb_str(&sb, ents[i].name);
        HuaVal line = hua_text(sb.buf ? sb.buf : "");
        xfree(sb.buf);
        hua_list_add_val(&l, line);
    }
    z_free_ents(ents, cnt);
    xfree(d);
    return hua_pass(l);
}

HuaVal hua_cap_unzip(HuaVal cap, HuaVal zpath, HuaVal dest) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { dest };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return fs_failed(zpath, "zip needs real files");
    HuaVal rp = z_real_path(cap, zpath);
    HuaVal rd = z_real_path(cap, dest);
    size_t n = 0; const char* why = "";
    uint8_t* d = z_read_file(rp.as.t ? rp.as.t : "", &n, &why);
    if (!d) return fs_failed(zpath, why);
    ZEnt* ents = NULL;
    int cnt = z_parse(d, n, &ents, &why);
    if (cnt < 0) { xfree(d); return fs_failed(zpath, why); }
    /* pass 1: check everything before writing anything */
    uint64_t total = 0;
    for (int i = 0; i < cnt; i++) {
        ZEnt* e = &ents[i];
        if (!z_safe_name(e->name)) { why = "an entry has an unsafe name"; goto bad; }
        if (e->flags & 1) { why = "encrypted entries are not supported"; goto bad; }
        if (e->method != 0 && e->method != 8) { why = "an entry uses an unsupported compression method"; goto bad; }
        if (e->csize == 0xFFFFFFFFu || e->usize == 0xFFFFFFFFu) { why = "zip64 archives are not supported"; goto bad; }
        if (e->usize > ZIP_MAX_FILE) { why = "an entry is too large"; goto bad; }
        total += e->usize;
        if (total > ZIP_MAX_TOTAL) { why = "the archive is too large when unpacked"; goto bad; }
        if (e->method == 0 && e->csize != e->usize) { why = "an entry is damaged"; goto bad; }
        if ((uint64_t)e->lho + 30 > n || z_u32(d + e->lho) != 0x04034b50u) { why = "an entry is damaged"; goto bad; }
        {
            size_t ds = (size_t)e->lho + 30 + z_u16(d + e->lho + 26) + z_u16(d + e->lho + 28);
            if ((uint64_t)ds + e->csize > n) { why = "an entry is damaged"; goto bad; }
        }
    }
    (void)real_make_dir(rd.as.t ? rd.as.t : "", dest);
    for (int i = 0; i < cnt; i++) {
        ZEnt* e = &ents[i];
        SB out = {0};
        sb_str(&out, rd.as.t ? rd.as.t : "");
        size_t base = out.len;
        if (base && out.buf[base - 1] != '/' && out.buf[base - 1] != '\\') sb_append(&out, "/", 1);
        for (const char* q = e->name; *q; q++) { char c = (*q == '\\') ? '/' : *q; sb_append(&out, &c, 1); }
        if (z_is_dir_name(e->name)) {
            HuaVal mk = real_make_dir(out.buf, hua_text(e->name));
            (void)mk;
            xfree(out.buf);
            continue;
        }
        /* parent folders */
        for (size_t k = out.len; k > base; k--) {
            if (out.buf[k - 1] == '/') { out.buf[k - 1] = '\0'; (void)real_make_dir(out.buf, hua_text(e->name)); out.buf[k - 1] = '/'; break; }
        }
        if (fs_path_exists(out.buf)) { xfree(out.buf); why = "a file already exists there"; goto bad; }
        size_t ds = (size_t)e->lho + 30 + z_u16(d + e->lho + 26) + z_u16(d + e->lho + 28);
        uint8_t* data = (uint8_t*)xmalloc((size_t)e->usize + 1);
        bool ok;
        if (e->method == 0) { if (e->usize) memcpy(data, d + ds, e->usize); ok = true; }
        else ok = z_inflate(d + ds, e->csize, data, e->usize);
        if (ok && z_crc32(data, e->usize) != e->crc) ok = false;
        if (!ok) { xfree(data); xfree(out.buf); why = "an entry is damaged"; goto bad; }
        FILE* f = z_fopen(out.buf, true);
        if (!f) { xfree(data); xfree(out.buf); why = "cannot write a file"; goto bad; }
        size_t wr = e->usize ? fwrite(data, 1, e->usize, f) : 0;
        fclose(f);
        xfree(data);
        xfree(out.buf);
        if (wr != e->usize) { why = "cannot write a file"; goto bad; }
    }
    z_free_ents(ents, cnt);
    xfree(d);
    return hua_pass(hua_nothing());
bad:
    z_free_ents(ents, cnt);
    xfree(d);
    return fs_failed(zpath, why);
}

static void z_put16(SB* sb, uint32_t v) { char c[2] = { (char)(v & 255), (char)((v >> 8) & 255) }; sb_append(sb, c, 2); }
static void z_put32(SB* sb, uint32_t v) { z_put16(sb, v & 0xFFFF); z_put16(sb, v >> 16); }

HuaVal hua_cap_zip(HuaVal cap, HuaVal dest, HuaVal paths) {
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { dest };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return fs_failed(dest, "zip needs real files");
    int64_t cnt = (paths.tag == HUA_LIST && paths.as.l) ? paths.as.l->len : 0;
    if (cnt > ZIP_MAX_ENTRIES) return fs_failed(dest, "too many files");
    HuaVal rdest = z_real_path(cap, dest);
    if (fs_path_exists(rdest.as.t ? rdest.as.t : "")) return fs_failed(dest, "the destination already exists");
    SB body = {0}, cd = {0};
    uint64_t total = 0;
    for (int64_t i = 0; i < cnt; i++) {
        HuaVal pv = paths.as.l->items[i];
        const char* nm = (pv.tag == HUA_TEXT && pv.as.t) ? pv.as.t : "";
        if (!z_safe_name(nm) || z_is_dir_name(nm)) { xfree(body.buf); xfree(cd.buf); return fs_failed(pv, "unsafe or empty file name"); }
        HuaVal rp = z_real_path(cap, pv);
        size_t n = 0; const char* why = "";
        uint8_t* data = z_read_file(rp.as.t ? rp.as.t : "", &n, &why);
        if (!data) { xfree(body.buf); xfree(cd.buf); return fs_failed(pv, why); }
        total += n;
        if (n > ZIP_MAX_FILE || total > ZIP_MAX_TOTAL) { xfree(data); xfree(body.buf); xfree(cd.buf); return fs_failed(pv, "the files are too large to zip"); }
        char* nn = xstrdup(nm);
        for (char* q = nn; *q; q++) if (*q == '\\') *q = '/';
        uint32_t crc = z_crc32(data, n), off = (uint32_t)body.len, nl = (uint32_t)strlen(nn);
        z_put32(&body, 0x04034b50u); z_put16(&body, 20); z_put16(&body, 0x0800); z_put16(&body, 0);
        z_put16(&body, 0); z_put16(&body, 0x0021); z_put32(&body, crc); z_put32(&body, (uint32_t)n); z_put32(&body, (uint32_t)n);
        z_put16(&body, nl); z_put16(&body, 0);
        sb_append(&body, nn, nl);
        if (n) sb_append(&body, (const char*)data, n);
        z_put32(&cd, 0x02014b50u); z_put16(&cd, 20); z_put16(&cd, 20); z_put16(&cd, 0x0800); z_put16(&cd, 0);
        z_put16(&cd, 0); z_put16(&cd, 0x0021); z_put32(&cd, crc); z_put32(&cd, (uint32_t)n); z_put32(&cd, (uint32_t)n);
        z_put16(&cd, nl); z_put16(&cd, 0); z_put16(&cd, 0); z_put16(&cd, 0); z_put16(&cd, 0); z_put32(&cd, 0); z_put32(&cd, off);
        sb_append(&cd, nn, nl);
        xfree(nn); xfree(data);
    }
    uint32_t cdoff = (uint32_t)body.len, cdsz = (uint32_t)cd.len;
    SB all = {0};
    if (body.len) sb_append(&all, body.buf, body.len);
    if (cd.len) sb_append(&all, cd.buf, cd.len);
    z_put32(&all, 0x06054b50u); z_put16(&all, 0); z_put16(&all, 0); z_put16(&all, (uint32_t)cnt); z_put16(&all, (uint32_t)cnt);
    z_put32(&all, cdsz); z_put32(&all, cdoff); z_put16(&all, 0);
    xfree(body.buf); xfree(cd.buf);
    FILE* f = z_fopen(rdest.as.t ? rdest.as.t : "", true);
    if (!f) { xfree(all.buf); return fs_failed(dest, "cannot write the zip"); }
    size_t wr = fwrite(all.buf, 1, all.len, f);
    fclose(f);
    bool okw = (wr == all.len);
    xfree(all.buf);
    if (!okw) return fs_failed(dest, "cannot write the zip");
    return hua_pass(hua_nothing());
}

/* ---------------------------------------------------------------- http */

static HuaVal make_http_response(int64_t status, const char* body) {
    const char* fn[3] = { "status", "body", "ok" };
    HuaVal fv[3] = { hua_int(status), hua_text(body ? body : ""), hua_bool(status >= 200 && status < 300) };
    return hua_data("http.Response", 0, 3, fn, fv, NULL);
}

HuaVal hua_sys_http(void) {
    HuaVal v = make_cap(CAP_HTTP);
    v.as.cap->fake_http = NULL;
    return v;
}

HuaVal hua_http_fake(HuaVal routes) {
    HuaVal v = make_cap(CAP_HTTP);
    v.as.cap->fake_http = make_cap_box(routes);
    return v;
}

#ifdef _WIN32
static wchar_t* rt_to_wide(const char* s) {
    if (!s) s = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}
#else
static void sb_sh_quote(SB* sb, const char* s) {
    sb_append(sb, "'", 1);
    for (const char* p = s ? s : ""; *p; p++) {
        if (*p == '\'') sb_str(sb, "'\\''");
        else sb_append(sb, p, 1);
    }
    sb_append(sb, "'", 1);
}
#endif

HuaVal hua_http_request(HuaVal cap, HuaVal method, HuaVal url, HuaVal body, HuaVal headers) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_http) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_http, url);
        if (opt.as.opt.has) {
            HuaVal s = hua_to_text(*opt.as.opt.inner);
            return hua_pass(make_http_response(200, (s.tag == HUA_TEXT && s.as.t) ? s.as.t : ""));
        }
        return hua_fail(hua_text("http: no fake route matched"));
    }
    const char* mstr = (method.tag == HUA_TEXT && method.as.t && method.as.t[0]) ? method.as.t : "GET";
    const char* ustr = (url.tag == HUA_TEXT && url.as.t) ? url.as.t : "";
    const char* bstr = (body.tag == HUA_TEXT && body.as.t) ? body.as.t : "";
    if (!ustr[0]) return hua_fail(hua_text("http: empty url"));
    if (strncmp(ustr, "http://", 7) != 0 && strncmp(ustr, "https://", 8) != 0)
        return hua_fail(hua_text("http: url must start with http:// or https://"));
#ifdef _WIN32
    wchar_t* wurl = rt_to_wide(ustr);
    wchar_t* wmeth = rt_to_wide(mstr);
    URL_COMPONENTSW uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc) || !uc.lpszHostName || uc.dwHostNameLength == 0) {
        xfree(wurl);
        xfree(wmeth);
        return hua_fail(hua_text("http: invalid url"));
    }
    wchar_t* whost = (wchar_t*)xmalloc(((size_t)uc.dwHostNameLength + 1) * sizeof(wchar_t));
    memcpy(whost, uc.lpszHostName, (size_t)uc.dwHostNameLength * sizeof(wchar_t));
    whost[uc.dwHostNameLength] = 0;

    size_t plen = (size_t)uc.dwUrlPathLength + (size_t)uc.dwExtraInfoLength;
    wchar_t* wpath = (wchar_t*)xmalloc((plen + 2) * sizeof(wchar_t));
    size_t pos = 0;
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) {
        memcpy(wpath, uc.lpszUrlPath, (size_t)uc.dwUrlPathLength * sizeof(wchar_t));
        pos += uc.dwUrlPathLength;
    } else {
        wpath[pos++] = L'/';
    }
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        memcpy(wpath + pos, uc.lpszExtraInfo, (size_t)uc.dwExtraInfoLength * sizeof(wchar_t));
        pos += uc.dwExtraInfoLength;
    }
    wpath[pos] = 0;

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hSess = WinHttpOpen(L"Hooah/3.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConn = hSess ? WinHttpConnect(hSess, whost, uc.nPort, 0) : NULL;
    HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, wmeth, wpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) : NULL;
    xfree(whost);
    xfree(wpath);
    xfree(wurl);
    xfree(wmeth);
    if (!hReq) {
        if (hConn) WinHttpCloseHandle(hConn);
        if (hSess) WinHttpCloseHandle(hSess);
        return hua_fail(hua_text("http: connection failed"));
    }
    WinHttpSetTimeouts(hReq, 10000, 10000, 15000, 30000);
    if (headers.tag == HUA_MAP && headers.as.m) {
        SB hb = {0};
        for (int64_t i = 0; i < headers.as.m->len; i++) {
            HuaVal hk = hua_to_text(headers.as.m->entries[i].key);
            HuaVal hv = hua_to_text(headers.as.m->entries[i].val);
            if (hk.tag == HUA_TEXT && hk.as.t && hv.tag == HUA_TEXT && hv.as.t) {
                sb_str(&hb, hk.as.t);
                sb_str(&hb, ": ");
                sb_str(&hb, hv.as.t);
                sb_str(&hb, "\r\n");
            }
        }
        if (hb.buf && hb.len > 0) {
            wchar_t* wh = rt_to_wide(hb.buf);
            WinHttpAddRequestHeaders(hReq, wh, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
            xfree(wh);
        }
        xfree(hb.buf);
    }
    DWORD blen = (DWORD)strlen(bstr);
    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, blen ? (LPVOID)bstr : WINHTTP_NO_REQUEST_DATA, blen, blen, 0);
    if (ok) ok = WinHttpReceiveResponse(hReq, NULL);
    if (!ok) {
        WinHttpCloseHandle(hReq);
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return hua_fail(hua_text("http: request failed"));
    }
    DWORD status = 0;
    DWORD slen = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
    SB resp = {0};
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        char* chunk = (char*)xmalloc((size_t)avail);
        DWORD got = 0;
        if (WinHttpReadData(hReq, chunk, avail, &got) && got > 0) sb_append(&resp, chunk, (size_t)got);
        xfree(chunk);
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    HuaVal res = hua_pass(make_http_response((int64_t)status, resp.buf ? resp.buf : ""));
    xfree(resp.buf);
    return res;
#else
    SB cmd = {0};
    sb_str(&cmd, "curl -sS -w '\\n%{http_code}' -X ");
    sb_sh_quote(&cmd, mstr);
    if (headers.tag == HUA_MAP && headers.as.m) {
        for (int64_t i = 0; i < headers.as.m->len; i++) {
            HuaVal hk = hua_to_text(headers.as.m->entries[i].key);
            HuaVal hv = hua_to_text(headers.as.m->entries[i].val);
            if (hk.tag == HUA_TEXT && hk.as.t && hv.tag == HUA_TEXT && hv.as.t) {
                SB hline = {0};
                sb_str(&hline, hk.as.t);
                sb_str(&hline, ": ");
                sb_str(&hline, hv.as.t);
                sb_str(&cmd, " -H ");
                sb_sh_quote(&cmd, hline.buf ? hline.buf : "");
                xfree(hline.buf);
            }
        }
    }
    if (bstr[0]) {
        sb_str(&cmd, " --data-raw ");
        sb_sh_quote(&cmd, bstr);
    }
    sb_str(&cmd, " --proto =http,https -- ");
    sb_sh_quote(&cmd, ustr);
    FILE* fp = popen(cmd.buf, "r");
    xfree(cmd.buf);
    if (!fp) return hua_fail(hua_text("http: failed to invoke curl"));
    SB out = {0};
    char buf[4096];
    size_t nr;
    while ((nr = fread(buf, 1, sizeof(buf), fp)) > 0) sb_append(&out, buf, nr);
    int st = pclose(fp);
    if (!out.buf || (WIFEXITED(st) && WEXITSTATUS(st) != 0)) {
        xfree(out.buf);
        return hua_fail(hua_text("http: request failed"));
    }
    size_t len = out.len;
    while (len > 0 && (out.buf[len - 1] == '\n' || out.buf[len - 1] == '\r')) len--;
    out.buf[len] = '\0';
    char* nl = strrchr(out.buf, '\n');
    int64_t status = 0;
    if (nl) {
        status = strtoll(nl + 1, NULL, 10);
        *nl = '\0';
    } else {
        status = strtoll(out.buf, NULL, 10);
        out.buf[0] = '\0';
    }
    HuaVal res = hua_pass(make_http_response(status, out.buf));
    xfree(out.buf);
    return res;
#endif
}

HuaVal hua_http_get(HuaVal cap, HuaVal url) {
    return hua_http_request(cap, hua_text("GET"), url, hua_text(""), hua_map_new());
}

HuaVal hua_http_post(HuaVal cap, HuaVal url, HuaVal body, HuaVal content_type) {
    HuaVal hdrs = hua_map_new();
    const char* ct = (content_type.tag == HUA_TEXT && content_type.as.t && content_type.as.t[0])
        ? content_type.as.t : "application/json";
    hua_map_set(&hdrs, hua_text("Content-Type"), hua_text(ct));
    return hua_http_request(cap, hua_text("POST"), url, body, hdrs);
}


/* ---------------------------------------------------------------- http streams
   client.stream(method, url, body, headers) starts a request on its own thread (Windows) or as a
   non-blocking curl pipe (elsewhere) and returns at once with a small whole number to hold on to.
   client.read(id) hands back whatever has arrived since the last read; client.state(id) says
   "running", "done:<status>" or "failed:<why>"; client.close(id) lets go. The window loop never waits.
   The worker thread uses plain malloc/free only: the runtime's own allocator is not thread-safe. */

#define RT_STREAMS 8

typedef struct {
    volatile int used;
    volatile int state;        /* 0 running, 1 done, 2 failed */
    volatile int cancel;
    volatile int orphan;       /* closed while still running: the worker cleans up */
    long status;
    char* buf;                 /* data that has arrived and not been read yet */
    size_t len, cap;
    char err[96];
    char* method; char* url; char* body; char* hdrs;
#ifdef _WIN32
    HANDLE th;
#else
    FILE* fp;
    int fd;
#endif
} RtStream;

static RtStream g_streams[RT_STREAMS];
#ifdef _WIN32
/* the locks live outside the slots so clearing a slot never clears a lock */
static CRITICAL_SECTION g_stream_cs[RT_STREAMS];
static int g_stream_cs_ready[RT_STREAMS];
#define RT_CS(s) (&g_stream_cs[(s) - g_streams])
#endif

static char* rt_dup(const char* s) {
    size_t n = strlen(s ? s : "");
    char* p = (char*)malloc(n + 1);
    if (!p) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
    memcpy(p, s ? s : "", n);
    p[n] = '\0';
    return p;
}

static void rt_stream_put(RtStream* s, const char* d, size_t n) {
    if (s->len + n + 1 > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 1024;
        while (nc < s->len + n + 1) nc *= 2;
        char* nb = (char*)realloc(s->buf, nc);
        if (!nb) return;
        s->buf = nb;
        s->cap = nc;
    }
    memcpy(s->buf + s->len, d, n);
    s->len += n;
    s->buf[s->len] = '\0';
}

static void rt_stream_free(RtStream* s) {
    free(s->buf); free(s->method); free(s->url); free(s->body); free(s->hdrs);
    s->buf = NULL; s->method = s->url = s->body = s->hdrs = NULL;
    s->len = s->cap = 0;
    s->used = 0;
}

static void rt_stream_headers_text(HuaVal headers, SB* out) {
    if (headers.tag != HUA_MAP || !headers.as.m) return;
    for (int64_t i = 0; i < headers.as.m->len; i++) {
        HuaVal hk = hua_to_text(headers.as.m->entries[i].key);
        HuaVal hv = hua_to_text(headers.as.m->entries[i].val);
        if (hk.tag == HUA_TEXT && hk.as.t && hv.tag == HUA_TEXT && hv.as.t) {
            sb_str(out, hk.as.t);
            sb_str(out, ": ");
            sb_str(out, hv.as.t);
            sb_str(out, "\r\n");
        }
    }
}

#ifdef _WIN32
static wchar_t* rt_wide_plain(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)malloc((size_t)n * sizeof(wchar_t));
    if (!w) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
    MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, n);
    return w;
}

static void rt_stream_finish(RtStream* s, int state, const char* why) {
    EnterCriticalSection(RT_CS(s));
    if (why) { strncpy(s->err, why, sizeof(s->err) - 1); s->err[sizeof(s->err) - 1] = '\0'; }
    s->state = state;
    if (s->orphan) rt_stream_free(s);
    LeaveCriticalSection(RT_CS(s));
}

static DWORD WINAPI rt_stream_worker(LPVOID arg) {
    RtStream* s = (RtStream*)arg;
    wchar_t* wurl = rt_wide_plain(s->url);
    wchar_t* wmeth = rt_wide_plain(s->method);
    URL_COMPONENTSW uc;
    memset(&uc, 0, sizeof(uc));
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl, 0, 0, &uc) || !uc.lpszHostName || uc.dwHostNameLength == 0) {
        free(wurl); free(wmeth);
        rt_stream_finish(s, 2, "invalid url");
        return 0;
    }
    wchar_t* whost = (wchar_t*)malloc(((size_t)uc.dwHostNameLength + 1) * sizeof(wchar_t));
    memcpy(whost, uc.lpszHostName, (size_t)uc.dwHostNameLength * sizeof(wchar_t));
    whost[uc.dwHostNameLength] = 0;
    size_t plen = (size_t)uc.dwUrlPathLength + (size_t)uc.dwExtraInfoLength;
    wchar_t* wpath = (wchar_t*)malloc((plen + 2) * sizeof(wchar_t));
    size_t pos = 0;
    if (uc.lpszUrlPath && uc.dwUrlPathLength > 0) {
        memcpy(wpath, uc.lpszUrlPath, (size_t)uc.dwUrlPathLength * sizeof(wchar_t));
        pos += uc.dwUrlPathLength;
    } else {
        wpath[pos++] = L'/';
    }
    if (uc.lpszExtraInfo && uc.dwExtraInfoLength > 0) {
        memcpy(wpath + pos, uc.lpszExtraInfo, (size_t)uc.dwExtraInfoLength * sizeof(wchar_t));
        pos += uc.dwExtraInfoLength;
    }
    wpath[pos] = 0;
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hSess = WinHttpOpen(L"Hooah/3.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET hConn = hSess ? WinHttpConnect(hSess, whost, uc.nPort, 0) : NULL;
    HINTERNET hReq = hConn ? WinHttpOpenRequest(hConn, wmeth, wpath, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) : NULL;
    free(whost); free(wpath); free(wurl); free(wmeth);
    if (!hReq) {
        if (hConn) WinHttpCloseHandle(hConn);
        if (hSess) WinHttpCloseHandle(hSess);
        rt_stream_finish(s, 2, "connection failed");
        return 0;
    }
    /* a reply can take minutes to be written: wait up to 10 minutes between chunks */
    WinHttpSetTimeouts(hReq, 10000, 10000, 15000, 600000);
    if (s->hdrs && s->hdrs[0]) {
        wchar_t* wh = rt_wide_plain(s->hdrs);
        WinHttpAddRequestHeaders(hReq, wh, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        free(wh);
    }
    DWORD blen = (DWORD)strlen(s->body);
    BOOL ok = WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, blen ? (LPVOID)s->body : WINHTTP_NO_REQUEST_DATA, blen, blen, 0);
    if (ok) ok = WinHttpReceiveResponse(hReq, NULL);
    if (!ok) {
        WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
        rt_stream_finish(s, 2, "request failed");
        return 0;
    }
    DWORD status = 0;
    DWORD slen = sizeof(status);
    WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &slen, WINHTTP_NO_HEADER_INDEX);
    DWORD avail = 0;
    char chunk[4096];
    while (!s->cancel && WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
        if (avail > sizeof(chunk)) avail = sizeof(chunk);
        DWORD got = 0;
        if (!WinHttpReadData(hReq, chunk, avail, &got) || got == 0) break;
        EnterCriticalSection(RT_CS(s));
        if (!s->orphan) rt_stream_put(s, chunk, (size_t)got);
        LeaveCriticalSection(RT_CS(s));
    }
    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
    s->status = (long)status;
    rt_stream_finish(s, 1, NULL);
    return 0;
}
#else
/* Elsewhere a non-blocking curl pipe is read a little each time the loop asks. The status line
   comes last ("\n<code>"), so the last few bytes are held back until the pipe ends. */
static void rt_stream_pump(RtStream* s) {
    if (s->state != 0 || !s->fp) return;
    char tmp[4096];
    for (;;) {
        ssize_t n = read(s->fd, tmp, sizeof(tmp));
        if (n > 0) { rt_stream_put(s, tmp, (size_t)n); continue; }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
        if (n < 0 && errno == EINTR) continue;
        break;
    }
    int st = pclose(s->fp);
    s->fp = NULL;
    if (s->len > 0) {
        while (s->len > 0 && (s->buf[s->len - 1] == '\n' || s->buf[s->len - 1] == '\r')) s->len--;
        s->buf[s->len] = '\0';
        char* nl = strrchr(s->buf, '\n');
        if (nl) { s->status = strtol(nl + 1, NULL, 10); s->len = (size_t)(nl - s->buf); s->buf[s->len] = '\0'; }
        else { s->status = strtol(s->buf, NULL, 10); s->len = 0; s->buf[0] = '\0'; }
    }
    if (WIFEXITED(st) && WEXITSTATUS(st) != 0) { strcpy(s->err, "request failed"); s->state = 2; }
    else s->state = 1;
}
#endif

HuaVal hua_http_stream(HuaVal cap, HuaVal method, HuaVal url, HuaVal body, HuaVal headers) {
    int slot = -1;
    for (int i = 0; i < RT_STREAMS; i++) if (!g_streams[i].used) { slot = i; break; }
    if (slot < 0) return hua_int(0);
    RtStream* s = &g_streams[slot];
    const char* mstr = (method.tag == HUA_TEXT && method.as.t && method.as.t[0]) ? method.as.t : "GET";
    const char* ustr = (url.tag == HUA_TEXT && url.as.t) ? url.as.t : "";
    const char* bstr = (body.tag == HUA_TEXT && body.as.t) ? body.as.t : "";
    memset(s, 0, sizeof(*s));
#ifdef _WIN32
    if (!g_stream_cs_ready[slot]) { InitializeCriticalSection(&g_stream_cs[slot]); g_stream_cs_ready[slot] = 1; }
#endif
    if (cap.tag == HUA_CAP && cap.as.cap->fake_http) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_http, url);
        s->used = 1;
        if (opt.as.opt.has) {
            HuaVal t = hua_to_text(*opt.as.opt.inner);
            if (t.tag == HUA_TEXT && t.as.t) rt_stream_put(s, t.as.t, strlen(t.as.t));
            s->status = 200;
            s->state = 1;
        } else {
            strcpy(s->err, "no fake route matched");
            s->state = 2;
        }
        return hua_int(slot + 1);
    }
    if (strncmp(ustr, "http://", 7) != 0 && strncmp(ustr, "https://", 8) != 0) return hua_int(0);
    s->method = rt_dup(mstr);
    s->url = rt_dup(ustr);
    s->body = rt_dup(bstr);
    SB hb = {0};
    rt_stream_headers_text(headers, &hb);
    s->hdrs = rt_dup(hb.buf ? hb.buf : "");
    xfree(hb.buf);
#ifdef _WIN32
    s->used = 1;
    s->th = CreateThread(NULL, 0, rt_stream_worker, s, 0, NULL);
    if (!s->th) { rt_stream_free(s); return hua_int(0); }
    CloseHandle(s->th);
    s->th = NULL;
#else
    SB cmd = {0};
    sb_str(&cmd, "curl -sS -N -w '\\n%{http_code}' -X ");
    sb_sh_quote(&cmd, mstr);
    if (s->hdrs[0]) {
        const char* p = s->hdrs;
        while (*p) {
            const char* e = strstr(p, "\r\n");
            size_t n = e ? (size_t)(e - p) : strlen(p);
            char* line = (char*)malloc(n + 1);
            memcpy(line, p, n); line[n] = '\0';
            sb_str(&cmd, " -H ");
            sb_sh_quote(&cmd, line);
            free(line);
            p += n + (e ? 2 : 0);
        }
    }
    if (bstr[0]) { sb_str(&cmd, " --data-raw "); sb_sh_quote(&cmd, bstr); }
    sb_str(&cmd, " --proto =http,https -- ");
    sb_sh_quote(&cmd, ustr);
    s->fp = popen(cmd.buf, "r");
    xfree(cmd.buf);
    if (!s->fp) { rt_stream_free(s); return hua_int(0); }
    s->fd = fileno(s->fp);
    fcntl(s->fd, F_SETFL, fcntl(s->fd, F_GETFL, 0) | O_NONBLOCK);
    s->used = 1;
#endif
    return hua_int(slot + 1);
}

static RtStream* rt_stream_get(HuaVal id) {
    if (id.tag != HUA_INT || id.as.i < 1 || id.as.i > RT_STREAMS) return NULL;
    RtStream* s = &g_streams[id.as.i - 1];
    return s->used ? s : NULL;
}

HuaVal hua_http_read(HuaVal cap, HuaVal id) {
    (void)cap;
    RtStream* s = rt_stream_get(id);
    if (!s) return hua_text("");
#ifdef _WIN32
    EnterCriticalSection(RT_CS(s));
    HuaVal out = hua_text(s->buf ? s->buf : "");
    s->len = 0;
    if (s->buf) s->buf[0] = '\0';
    LeaveCriticalSection(RT_CS(s));
    return out;
#else
    rt_stream_pump(s);
    size_t hold = (s->state == 0) ? 5 : 0;
    size_t give = s->len > hold ? s->len - hold : 0;
    char* tmp = (char*)malloc(give + 1);
    memcpy(tmp, s->buf ? s->buf : "", give);
    tmp[give] = '\0';
    HuaVal out = hua_text(tmp);
    free(tmp);
    if (give > 0) { memmove(s->buf, s->buf + give, s->len - give); s->len -= give; s->buf[s->len] = '\0'; }
    return out;
#endif
}

HuaVal hua_http_state(HuaVal cap, HuaVal id) {
    (void)cap;
    RtStream* s = rt_stream_get(id);
    if (!s) return hua_text("failed:no such stream");
#ifndef _WIN32
    rt_stream_pump(s);
#endif
    char out[160];
    if (s->state == 0) return hua_text("running");
    if (s->state == 1) { snprintf(out, sizeof(out), "done:%ld", s->status); return hua_text(out); }
    snprintf(out, sizeof(out), "failed:%s", s->err);
    return hua_text(out);
}

HuaVal hua_http_close(HuaVal cap, HuaVal id) {
    (void)cap;
    RtStream* s = rt_stream_get(id);
    if (!s) return hua_nothing();
#ifdef _WIN32
    EnterCriticalSection(RT_CS(s));
    if (s->state != 0) rt_stream_free(s);
    else { s->cancel = 1; s->orphan = 1; }
    LeaveCriticalSection(RT_CS(s));
#else
    if (s->fp) { pclose(s->fp); s->fp = NULL; }
    rt_stream_free(s);
#endif
    return hua_nothing();
}

/* ---------------------------------------------------------------- jobs
   Background work with ids, like http.stream, but with its own pool (24 jobs; streams keep their own 8, so a job that
   is never closed cannot starve chat). A job id is gen * 64 + slot: the generation grows each time a slot is
   started again, so an id of a finished and closed job can never reach the job that took its place (it answers
   "failed:no such job", and closing it does nothing). Work is time-sliced inside read/state/cancel/close calls (at
   most 64 chunks of 64 KiB per call), so no thread, no child process and nothing that can block: STOP always works,
   and hua_rt_jobs_shutdown() (called by hua_rt_check_leaks) closes every file a job still holds. P3-06 adds
   `spawn` (a child process kept by pid, killed as a group on cancel and reaped with waitpid(WNOHANG); on Windows a
   Job Object with KILL_ON_JOB_CLOSE) as a second job kind. */
#define RT_JOBS 24
#define RT_JOB_SLOTS 64
#define RT_JOB_CHUNK 65536
#define RT_JOB_PUMP_CHUNKS 64

typedef struct {
    int used;
    int64_t gen;
    int fake;
    int state;                 /* 0 running, 1 done, 2 failed */
    char err[200];
    char* out; size_t out_len, out_cap;   /* text not yet read */
    FILE* in; FILE* outf;
    char* dst; char* part;
    int64_t total, done; int mark;
    char** chunks; int nchunks, next_chunk;
} RtJob;

static RtJob g_jobs[RT_JOBS];

static void job_put(RtJob* j, const char* d) {
    size_t n = strlen(d);
    if (j->out_len + n + 1 > j->out_cap) {
        size_t nc = j->out_cap ? j->out_cap * 2 : 256;
        while (nc < j->out_len + n + 1) nc *= 2;
        char* nb = (char*)realloc(j->out, nc);
        if (!nb) return;
        j->out = nb; j->out_cap = nc;
    }
    memcpy(j->out + j->out_len, d, n + 1);
    j->out_len += n;
}

static FILE* job_fopen(const char* path, const char* mode) {
#ifdef _WIN32
    wchar_t* wp = fs_wide(path);
    wchar_t wm[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < 3 && mode[i]; i++) wm[i] = (wchar_t)mode[i];
    FILE* f = _wfopen(wp, wm);
    xfree(wp);
    return f;
#else
    return fopen(path, mode);
#endif
}

static void job_close_files(RtJob* j) {
    if (j->in) { fclose(j->in); j->in = NULL; }
    if (j->outf) { fclose(j->outf); j->outf = NULL; }
}

static void job_fail(RtJob* j, const char* why) {
    job_close_files(j);
    if (j->part) { (void)remove(j->part); }
    j->state = 2;
    snprintf(j->err, sizeof(j->err), "%s", why);
}

static void job_release(RtJob* j) {
    job_close_files(j);
    if (j->state == 0 && j->part) (void)remove(j->part);
    free(j->out); free(j->dst); free(j->part);
    for (int i = 0; i < j->nchunks; i++) free(j->chunks[i]);
    free(j->chunks);
    int64_t gen = j->gen;
    memset(j, 0, sizeof(*j));
    j->gen = gen;
}

static RtJob* job_get(HuaVal id) {
    if (id.tag != HUA_INT || id.as.i < RT_JOB_SLOTS) return NULL;
    int64_t slot = id.as.i % RT_JOB_SLOTS, gen = id.as.i / RT_JOB_SLOTS;
    if (slot >= RT_JOBS) return NULL;
    RtJob* j = &g_jobs[slot];
    return (j->used && j->gen == gen) ? j : NULL;
}

static RtJob* job_new(int* slot_out) {
    for (int i = 0; i < RT_JOBS; i++) {
        if (!g_jobs[i].used) {
            int64_t gen = g_jobs[i].gen + 1;
            memset(&g_jobs[i], 0, sizeof(RtJob));
            g_jobs[i].gen = gen;
            g_jobs[i].used = 1;
            *slot_out = i;
            return &g_jobs[i];
        }
    }
    return NULL;
}

static HuaVal job_id_of(RtJob* j, int slot) { return hua_int(j->gen * RT_JOB_SLOTS + slot); }

static void job_pump(RtJob* j) {
    if (j->fake || j->state != 0) return;
    char* buf = (char*)malloc(RT_JOB_CHUNK);
    if (!buf) { job_fail(j, "out of memory"); return; }
    for (int c = 0; c < RT_JOB_PUMP_CHUNKS; c++) {
        size_t n = fread(buf, 1, RT_JOB_CHUNK, j->in);
        if (n > 0) {
            if (fwrite(buf, 1, n, j->outf) != n) { job_fail(j, "cannot write the copy (disk full?)"); free(buf); return; }
            j->done += (int64_t)n;
        }
        if (n < RT_JOB_CHUNK) {
            if (ferror(j->in)) { job_fail(j, "cannot read the source"); free(buf); return; }
            break;   /* end of file */
        }
    }
    free(buf);
    if (feof(j->in)) {
        if (fclose(j->outf) != 0) { j->outf = NULL; job_fail(j, "cannot finish the copy"); return; }
        j->outf = NULL;
        fclose(j->in); j->in = NULL;
        HuaVal mv = real_move(j->part, j->dst, hua_text(j->dst));
        if (mv.tag == HUA_RES && !mv.as.res.ok) { job_fail(j, "cannot finish the copy (the destination appeared)"); return; }
        free(j->part); j->part = NULL;
        char line[96];
        snprintf(line, sizeof(line), "%lld/%lld\n", (long long)j->done, (long long)j->done);
        job_put(j, line);
        j->state = 1;
        return;
    }
    if (j->total > 0 && j->done * 20 >= (int64_t)j->mark * j->total) {
        char line[96];
        snprintf(line, sizeof(line), "%lld/%lld\n", (long long)j->done, (long long)j->total);
        job_put(j, line);
        j->mark = (int)(j->done * 20 / j->total) + 1;
    }
}

void hua_rt_jobs_shutdown(void) {
    for (int i = 0; i < RT_JOBS; i++) {
        if (g_jobs[i].used) job_release(&g_jobs[i]);
    }
}

HuaVal hua_sys_jobs(void) { return make_cap(CAP_JOBS); }

HuaVal hua_jobs_fake(HuaVal routes) {
    HuaVal v = make_cap(CAP_JOBS);
    v.as.cap->fake_jobs = make_cap_box(routes);
    return v;
}

/* .copy(src, dst) -> id (0 = no free job slot or, on a fake runner, no route for src). A real copy that cannot
   start gives a job that is already "failed:<why>". The copy goes to dst + ".part" and is renamed when complete. */
HuaVal hua_jobs_copy(HuaVal cap, HuaVal src, HuaVal dst) {
    const char* s = (src.tag == HUA_TEXT && src.as.t) ? src.as.t : "";
    const char* d = (dst.tag == HUA_TEXT && dst.as.t) ? dst.as.t : "";
    int slot = 0;
    if (cap.tag == HUA_CAP && cap.as.cap->fake_jobs) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_jobs, src);
        if (!opt.as.opt.has) return hua_int(0);
        RtJob* j = job_new(&slot);
        if (!j) return hua_int(0);
        j->fake = 1;
        HuaVal lst = *opt.as.opt.inner;
        if (lst.tag == HUA_LIST) {
            int64_t n = lst.as.l->len;
            j->chunks = (char**)calloc((size_t)(n > 0 ? n : 1), sizeof(char*));
            for (int64_t i = 0; i < n && j->chunks; i++) {
                HuaVal t = hua_to_text(lst.as.l->items[i]);
                j->chunks[i] = rt_dup(t.tag == HUA_TEXT ? t.as.t : "");
                j->nchunks++;
            }
        }
        j->state = j->nchunks == 0 ? 1 : 0;
        return job_id_of(j, slot);
    }
    RtJob* j = job_new(&slot);
    if (!j) return hua_int(0);
    j->dst = rt_dup(d);
    size_t pl = strlen(d) + 6;
    j->part = (char*)malloc(pl);
    if (!j->part) { job_fail(j, "out of memory"); return job_id_of(j, slot); }
    snprintf(j->part, pl, "%s.part", d);
    if (!fs_path_exists(s)) { free(j->part); j->part = NULL; job_fail(j, "source not found"); return job_id_of(j, slot); }
    if (fs_dir_exists(s)) { free(j->part); j->part = NULL; job_fail(j, "copy needs a file, not a folder"); return job_id_of(j, slot); }
    if (fs_path_exists(d)) { free(j->part); j->part = NULL; job_fail(j, "the destination already exists"); return job_id_of(j, slot); }
    j->in = job_fopen(s, "rb");
    if (!j->in) { free(j->part); j->part = NULL; job_fail(j, "cannot read the source"); return job_id_of(j, slot); }
    j->outf = job_fopen(j->part, "wb");
    if (!j->outf) { free(j->part); j->part = NULL; job_fail(j, "cannot create the destination (is the folder there?)"); return job_id_of(j, slot); }
#ifdef _WIN32
    _fseeki64(j->in, 0, SEEK_END); j->total = (int64_t)_ftelli64(j->in); _fseeki64(j->in, 0, SEEK_SET);
#else
    fseeko(j->in, 0, SEEK_END); j->total = (int64_t)ftello(j->in); fseeko(j->in, 0, SEEK_SET);
#endif
    j->mark = 1;
    return job_id_of(j, slot);
}

HuaVal hua_jobs_read(HuaVal cap, HuaVal id) {
    (void)cap;
    RtJob* j = job_get(id);
    if (!j) return hua_text("");
    if (j->fake) {
        if (j->state != 0 || j->next_chunk >= j->nchunks) return hua_text("");
        HuaVal out = hua_text(j->chunks[j->next_chunk++]);
        if (j->next_chunk >= j->nchunks) j->state = 1;
        return out;
    }
    job_pump(j);
    HuaVal out = hua_text(j->out ? j->out : "");
    j->out_len = 0;
    if (j->out) j->out[0] = '\0';
    return out;
}

HuaVal hua_jobs_state(HuaVal cap, HuaVal id) {
    (void)cap;
    RtJob* j = job_get(id);
    if (!j) return hua_text("failed:no such job");
    job_pump(j);
    if (j->state == 0) return hua_text("running");
    if (j->state == 1) return hua_text("done");
    char out[260];
    snprintf(out, sizeof(out), "failed:%s", j->err);
    return hua_text(out);
}

HuaVal hua_jobs_cancel(HuaVal cap, HuaVal id) {
    (void)cap;
    RtJob* j = job_get(id);
    if (j && j->state == 0) job_fail(j, "cancelled");
    return hua_nothing();
}

HuaVal hua_jobs_close(HuaVal cap, HuaVal id) {
    (void)cap;
    RtJob* j = job_get(id);
    if (j) job_release(j);
    return hua_nothing();
}

/* ---------------------------------------------------------------- dialogs
   sys.dialogs: the system file open / save / folder dialogs (Windows now; Linux and macOS answer "cancelled" until the
   window shims of P3-12). A real dialog never changes the working folder. dialogs.fake({"open": [...], "save": [...],
   "folder": [...], "files": [...]}) answers each call from the next entry of its key. */
HuaVal hua_sys_dialogs(void) { return make_cap(CAP_DIALOGS); }

HuaVal hua_dialogs_fake(HuaVal routes) {
    HuaVal v = make_cap(CAP_DIALOGS);
    v.as.cap->fake_dialogs = make_cap_box(routes);
    return v;
}

/* the next answer of a fake key, or Absent (kind: 0 open, 1 save, 2 folder) */
static HuaVal dlg_fake_next(HuaVal cap, const char* key, int kind) {
    HuaVal opt = hua_map_get(*cap.as.cap->fake_dialogs, hua_text(key));
    if (!opt.as.opt.has) return hua_absent();
    HuaVal lst = *opt.as.opt.inner;
    if (lst.tag != HUA_LIST) return hua_absent();
    int64_t i = cap.as.cap->dlg_idx[kind]++;
    if (i >= lst.as.l->len) return hua_absent();
    return hua_hold(hua_to_text(lst.as.l->items[i]));
}

#ifdef _WIN32
static HuaVal dlg_text_from_wide(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return hua_text("");
    char* b = (char*)xmalloc((size_t)n + 1);
    WideCharToMultiByte(CP_UTF8, 0, w, -1, b, n, NULL, NULL);
    HuaVal t = hua_text(b);
    xfree(b);
    return t;
}

/* ["png","jpg"] -> "Files (*.png;*.jpg)\0*.png;*.jpg\0All files\0*.*\0\0"; [] -> all files only. Caller frees. */
static wchar_t* dlg_filter(HuaVal exts, wchar_t* first_ext, size_t first_cap) {
    size_t cap = 256;
    wchar_t* f;
    size_t n = 0;
    first_ext[0] = 0;
    if (exts.tag == HUA_LIST) {
        for (int64_t i = 0; i < exts.as.l->len; i++) {
            HuaVal e = exts.as.l->items[i];
            cap += (e.tag == HUA_TEXT && e.as.t ? strlen(e.as.t) : 0) * 4 + 16;
        }
    }
    f = (wchar_t*)xmalloc(cap * sizeof(wchar_t));
    if (exts.tag == HUA_LIST && exts.as.l->len > 0) {
        wchar_t pat[1024]; size_t pn = 0; pat[0] = 0;
        for (int64_t i = 0; i < exts.as.l->len; i++) {
            HuaVal e = exts.as.l->items[i];
            if (e.tag != HUA_TEXT || !e.as.t || !e.as.t[0]) continue;
            wchar_t* w = fs_wide(e.as.t);
            size_t wl = wcslen(w);
            if (i == 0 && wl < first_cap) wcscpy(first_ext, w);
            if (pn + wl + 4 < 1024) {
                if (pn) pat[pn++] = L';';
                pat[pn++] = L'*'; pat[pn++] = L'.';
                wcscpy(pat + pn, w); pn += wl;
            }
            xfree(w);
        }
        if (pn) {
            n += (size_t)swprintf(f + n, cap - n, L"Files (%ls)", pat) + 1;
            wcscpy(f + n, pat); n += wcslen(pat) + 1;
        }
    }
    wcscpy(f + n, L"All files"); n += 10;
    wcscpy(f + n, L"*.*"); n += 4;
    f[n] = 0;
    return f;
}

#define DLG_BUF 32768

static int dlg_run_file(HuaVal title, HuaVal exts, const char* deflt, int save, int multi, wchar_t* file) {
    OPENFILENAMEW ofn;
    wchar_t first_ext[32];
    memset(&ofn, 0, sizeof(ofn));
    wchar_t* filter = dlg_filter(exts, first_ext, 32);
    wchar_t* wt = fs_wide(title.tag == HUA_TEXT && title.as.t ? title.as.t : "");
    file[0] = 0;
    if (deflt && deflt[0]) { wchar_t* wd = fs_wide(deflt); wcsncpy(file, wd, DLG_BUF - 2); file[DLG_BUF - 2] = 0; xfree(wd); }
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = GetActiveWindow();
    ofn.lpstrFilter = filter;
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file;
    ofn.nMaxFile = DLG_BUF;
    ofn.lpstrTitle = wt;
    if (save && first_ext[0]) ofn.lpstrDefExt = first_ext;
    ofn.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST) | (multi ? OFN_ALLOWMULTISELECT : 0);
    int ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    xfree(filter);
    xfree(wt);
    return ok;
}
#endif

HuaVal hua_dialogs_open_file(HuaVal cap, HuaVal title, HuaVal exts) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) return dlg_fake_next(cap, "open", 0);
#ifdef _WIN32
    wchar_t* file = (wchar_t*)xmalloc(DLG_BUF * sizeof(wchar_t));
    HuaVal out = hua_absent();
    if (dlg_run_file(title, exts, NULL, 0, 0, file)) out = hua_hold(dlg_text_from_wide(file));
    xfree(file);
    return out;
#else
    (void)title; (void)exts;
    return hua_absent();
#endif
}

HuaVal hua_dialogs_save_file(HuaVal cap, HuaVal title, HuaVal deflt, HuaVal exts) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) return dlg_fake_next(cap, "save", 1);
#ifdef _WIN32
    wchar_t* file = (wchar_t*)xmalloc(DLG_BUF * sizeof(wchar_t));
    HuaVal out = hua_absent();
    if (dlg_run_file(title, exts, deflt.tag == HUA_TEXT ? deflt.as.t : NULL, 1, 0, file)) out = hua_hold(dlg_text_from_wide(file));
    xfree(file);
    return out;
#else
    (void)title; (void)deflt; (void)exts;
    return hua_absent();
#endif
}

HuaVal hua_dialogs_open_files(HuaVal cap, HuaVal title, HuaVal exts) {
    HuaVal list = hua_list_new();
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_dialogs, hua_text("files"));
        if (opt.as.opt.has && opt.as.opt.inner->tag == HUA_LIST && cap.as.cap->dlg_idx[3]++ == 0) {
            HuaVal lst = *opt.as.opt.inner;
            for (int64_t i = 0; i < lst.as.l->len; i++) hua_list_add(&list, hua_to_text(lst.as.l->items[i]));
        }
        return list;
    }
#ifdef _WIN32
    wchar_t* file = (wchar_t*)xmalloc(DLG_BUF * sizeof(wchar_t));
    if (dlg_run_file(title, exts, NULL, 0, 1, file)) {
        size_t first = wcslen(file);
        if (file[first + 1] == 0) {
            hua_list_add(&list, dlg_text_from_wide(file));       /* one file: the full path */
        } else {                                                  /* folder, then the names */
            const wchar_t* p = file + first + 1;
            while (*p) {
                size_t nl = wcslen(p);
                size_t need = first + nl + 2;
                wchar_t* full = (wchar_t*)xmalloc(need * sizeof(wchar_t));
                wcscpy(full, file);
                if (first > 0 && file[first - 1] != L'\\' && file[first - 1] != L'/') wcscat(full, L"\\");
                wcscat(full, p);
                hua_list_add(&list, dlg_text_from_wide(full));
                xfree(full);
                p += nl + 1;
            }
        }
    }
    xfree(file);
#else
    (void)title; (void)exts;
#endif
    return list;
}

HuaVal hua_dialogs_pick_folder(HuaVal cap, HuaVal title) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) return dlg_fake_next(cap, "folder", 2);
#ifdef _WIN32
    HuaVal out = hua_absent();
    wchar_t* wt = fs_wide(title.tag == HUA_TEXT && title.as.t ? title.as.t : "");
    wchar_t path[MAX_PATH + 1];
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof(bi));
    bi.hwndOwner = GetActiveWindow();
    bi.lpszTitle = wt;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        if (SHGetPathFromIDListW(pidl, path)) out = hua_hold(dlg_text_from_wide(path));
        CoTaskMemFree(pidl);
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    xfree(wt);
    return out;
#else
    (void)title;
    return hua_absent();
#endif
}

/* ---------------------------------------------------------------- regex */

static bool rx_match_seq(const char* pat, const char* p_end, const char* txt, const char* s, const char** out_end, int depth);

static const char* rx_find_close(const char* p, const char* p_end, char open_c, char close_c) {
    int d = 1;
    while (p < p_end) {
        if (*p == '\\' && p + 1 < p_end) { p += 2; continue; }
        if (*p == '[' && open_c != '[') {
            p++;
            if (p < p_end && *p == '^') p++;
            if (p < p_end && *p == ']') p++;
            while (p < p_end && *p != ']') {
                if (*p == '\\' && p + 1 < p_end) p += 2;
                else p++;
            }
            if (p < p_end) p++;
            continue;
        }
        if (*p == open_c) d++;
        else if (*p == close_c) {
            d--;
            if (d == 0) return p;
        }
        p++;
    }
    return p_end;
}

static bool rx_match_esc(char ec, unsigned char ch) {
    switch (ec) {
        case 'd': return isdigit(ch) != 0;
        case 'D': return isdigit(ch) == 0;
        case 'w': return isalnum(ch) != 0 || ch == '_';
        case 'W': return !(isalnum(ch) || ch == '_');
        case 's': return isspace(ch) != 0;
        case 'S': return isspace(ch) == 0;
        case 'n': return ch == '\n';
        case 'r': return ch == '\r';
        case 't': return ch == '\t';
        default: return ch == (unsigned char)ec;
    }
}

static bool rx_match_class(const char* cls, const char* cls_end, unsigned char ch) {
    bool neg = false;
    const char* p = cls;
    if (p < cls_end && *p == '^') { neg = true; p++; }
    bool matched = false;
    bool first = true;
    while (p < cls_end) {
        unsigned char c1 = 0;
        if (*p == '\\' && p + 1 < cls_end) {
            char ec = p[1];
            if (ec == 'd' || ec == 'D' || ec == 'w' || ec == 'W' || ec == 's' || ec == 'S') {
                if (rx_match_esc(ec, ch)) matched = true;
                p += 2; first = false; continue;
            }
            c1 = (unsigned char)(ec == 'n' ? '\n' : ec == 'r' ? '\r' : ec == 't' ? '\t' : ec);
            p += 2;
        } else {
            c1 = (unsigned char)*p++;
        }
        if (p + 1 < cls_end && *p == '-' && p[1] != ']') {
            p++;
            unsigned char c2 = 0;
            if (*p == '\\' && p + 1 < cls_end) { c2 = (unsigned char)p[1]; p += 2; }
            else { c2 = (unsigned char)*p++; }
            if (ch >= c1 && ch <= c2) matched = true;
        } else if (c1 == ch) {
            matched = true;
        }
        first = false;
    }
    return neg ? !matched : matched;
}

static bool rx_match_atom(const char* atom, const char* atom_end, const char* txt, const char* s, const char** out_end, int depth) {
    if (depth > 4096 || atom >= atom_end) return false;
    if (*atom == '(') {
        const char* close = rx_find_close(atom + 1, atom_end, '(', ')');
        return rx_match_seq(atom + 1, close, txt, s, out_end, depth + 1);
    }
    if (!*s) return false;
    unsigned char ch = (unsigned char)*s;
    if (*atom == '.') {
        if (ch == '\n') return false;
        *out_end = s + 1;
        return true;
    }
    if (*atom == '[') {
        const char* p = atom + 1;
        if (p < atom_end && *p == '^') p++;
        if (p < atom_end && *p == ']') p++;
        while (p < atom_end && *p != ']') {
            if (*p == '\\' && p + 1 < atom_end) p += 2;
            else p++;
        }
        if (rx_match_class(atom + 1, p, ch)) {
            *out_end = s + 1;
            return true;
        }
        return false;
    }
    if (*atom == '\\' && atom + 1 < atom_end) {
        if (rx_match_esc(atom[1], ch)) {
            *out_end = s + 1;
            return true;
        }
        return false;
    }
    if (ch == (unsigned char)*atom) {
        *out_end = s + 1;
        return true;
    }
    return false;
}

static bool rx_match_branch(const char* pat, const char* p_end, const char* txt, const char* s, const char** out_end, int depth) {
    if (depth > 4096) return false;
    if (pat >= p_end) { *out_end = s; return true; }
    if (*pat == '^') {
        if (s != txt) return false;
        return rx_match_branch(pat + 1, p_end, txt, s, out_end, depth + 1);
    }
    if (*pat == '$' && pat + 1 == p_end) {
        if (*s != '\0') return false;
        *out_end = s;
        return true;
    }
    const char* atom = pat;
    const char* next = pat;
    if (*atom == '(') {
        const char* close = rx_find_close(atom + 1, p_end, '(', ')');
        next = (close < p_end) ? close + 1 : p_end;
    } else if (*atom == '[') {
        const char* q = atom + 1;
        if (q < p_end && *q == '^') q++;
        if (q < p_end && *q == ']') q++;
        while (q < p_end && *q != ']') {
            if (*q == '\\' && q + 1 < p_end) q += 2;
            else q++;
        }
        next = (q < p_end) ? q + 1 : p_end;
    } else if (*atom == '\\' && atom + 1 < p_end) {
        next = atom + 2;
    } else {
        next = atom + 1;
    }
    int64_t qmin = 1, qmax = 1;
    bool lazy = false;
    if (next < p_end) {
        if (*next == '*') { qmin = 0; qmax = -1; next++; }
        else if (*next == '+') { qmin = 1; qmax = -1; next++; }
        else if (*next == '?') { qmin = 0; qmax = 1; next++; }
        else if (*next == '{') {
            const char* q = next + 1;
            char* ep = NULL;
            long long m1 = strtoll(q, &ep, 10);
            if (ep > q && ep < p_end && (*ep == '}' || *ep == ',')) {
                qmin = (int64_t)m1;
                if (*ep == '}') { qmax = qmin; next = ep + 1; }
                else if (ep[1] == '}') { qmax = -1; next = ep + 2; }
                else {
                    char* ep2 = NULL;
                    long long m2 = strtoll(ep + 1, &ep2, 10);
                    if (ep2 > ep + 1 && ep2 < p_end && *ep2 == '}') {
                        qmax = (int64_t)m2;
                        next = ep2 + 1;
                    }
                }
            }
        }
        if ((qmin != 1 || qmax != 1) && next < p_end && *next == '?') {
            lazy = true;
            next++;
        }
    }
    if (qmin == 1 && qmax == 1) {
        const char* ae = NULL;
        if (!rx_match_atom(atom, next, txt, s, &ae, depth + 1)) return false;
        return rx_match_branch(next, p_end, txt, ae, out_end, depth + 1);
    }
    const char* atom_end = next;
    /* Recompute pure atom_end before quantifier */
    if (*atom == '(') {
        const char* close = rx_find_close(atom + 1, p_end, '(', ')');
        atom_end = (close < p_end) ? close + 1 : p_end;
    } else if (*atom == '[') {
        const char* q = atom + 1;
        if (q < p_end && *q == '^') q++;
        if (q < p_end && *q == ']') q++;
        while (q < p_end && *q != ']') {
            if (*q == '\\' && q + 1 < p_end) q += 2;
            else q++;
        }
        atom_end = (q < p_end) ? q + 1 : p_end;
    } else if (*atom == '\\' && atom + 1 < p_end) {
        atom_end = atom + 2;
    } else {
        atom_end = atom + 1;
    }

    if (lazy) {
        const char* cur = s;
        for (int64_t count = 0; qmax < 0 || count <= qmax; count++) {
            if (count >= qmin && rx_match_branch(next, p_end, txt, cur, out_end, depth + 1)) return true;
            if (qmax >= 0 && count == qmax) break;
            const char* nxt = NULL;
            if (!rx_match_atom(atom, atom_end, txt, cur, &nxt, depth + 1)) break;
            if (nxt == cur) {
                if (count + 1 >= qmin && rx_match_branch(next, p_end, txt, nxt, out_end, depth + 1)) return true;
                break;
            }
            cur = nxt;
        }
        return false;
    }

    size_t cap = 64, npos = 0;
    const char** pos = (const char**)xmalloc(cap * sizeof(const char*));
    pos[npos++] = s;
    const char* cur = s;
    for (int64_t count = 0; qmax < 0 || count < qmax; count++) {
        const char* nxt = NULL;
        if (!rx_match_atom(atom, atom_end, txt, cur, &nxt, depth + 1)) break;
        if (npos == cap) { cap *= 2; pos = (const char**)xrealloc(pos, cap * sizeof(const char*)); }
        pos[npos++] = nxt;
        if (nxt == cur) break;
        cur = nxt;
    }
    bool ok = false;
    for (int64_t idx = (int64_t)npos - 1; idx >= qmin; idx--) {
        if (rx_match_branch(next, p_end, txt, pos[idx], out_end, depth + 1)) {
            ok = true;
            break;
        }
    }
    xfree(pos);
    return ok;
}

static bool rx_match_seq(const char* pat, const char* p_end, const char* txt, const char* s, const char** out_end, int depth) {
    const char* b = pat;
    while (b <= p_end) {
        const char* q = b;
        int d = 0;
        while (q < p_end) {
            if (*q == '\\' && q + 1 < p_end) { q += 2; continue; }
            if (*q == '[') {
                q++;
                if (q < p_end && *q == '^') q++;
                if (q < p_end && *q == ']') q++;
                while (q < p_end && *q != ']') {
                    if (*q == '\\' && q + 1 < p_end) q += 2;
                    else q++;
                }
                if (q < p_end) q++;
                continue;
            }
            if (*q == '(') d++;
            else if (*q == ')') { if (d > 0) d--; }
            else if (*q == '|' && d == 0) break;
            q++;
        }
        if (rx_match_branch(b, q, txt, s, out_end, depth + 1)) return true;
        if (q >= p_end) break;
        b = q + 1;
    }
    return false;
}

static bool rx_search(const char* pat, const char* txt, const char* start, const char** m_start, const char** m_end) {
    size_t plen = strlen(pat);
    const char* p_end = pat + plen;
    for (const char* s = start; ; s++) {
        const char* end = NULL;
        if (rx_match_seq(pat, p_end, txt, s, &end, 0)) {
            *m_start = s;
            *m_end = end;
            return true;
        }
        if (*s == '\0') break;
    }
    return false;
}

HuaVal hua_regex_matches(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    const char* ms = NULL;
    const char* me = NULL;
    return hua_bool(rx_search(ps, ts, ts, &ms, &me));
}

HuaVal hua_regex_find(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    const char* ms = NULL;
    const char* me = NULL;
    if (!rx_search(ps, ts, ts, &ms, &me)) return hua_absent();
    return hua_hold(hua_text_n(ms, (size_t)(me - ms)));
}

HuaVal hua_regex_find_all(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal out = hua_list_new();
    const char* cur = ts;
    for (;;) {
        const char* ms = NULL;
        const char* me = NULL;
        if (!rx_search(ps, ts, cur, &ms, &me)) break;
        hua_list_add(&out, hua_text_n(ms, (size_t)(me - ms)));
        if (me > ms) cur = me;
        else {
            if (*ms == '\0') break;
            cur = ms + 1;
        }
    }
    return out;
}

HuaVal hua_regex_replace(HuaVal pat, HuaVal txt, HuaVal repl) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    const char* rs = (repl.tag == HUA_TEXT && repl.as.t) ? repl.as.t : "";
    SB sb = {0};
    const char* cur = ts;
    for (;;) {
        const char* ms = NULL;
        const char* me = NULL;
        if (!rx_search(ps, ts, cur, &ms, &me)) break;
        if (ms > cur) sb_append(&sb, cur, (size_t)(ms - cur));
        sb_str(&sb, rs);
        if (me > ms) cur = me;
        else {
            if (*ms == '\0') break;
            sb_append(&sb, ms, 1);
            cur = ms + 1;
        }
    }
    sb_str(&sb, cur);
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}

HuaVal hua_regex_split(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal out = hua_list_new();
    const char* cur = ts;
    for (;;) {
        const char* ms = NULL;
        const char* me = NULL;
        if (!rx_search(ps, ts, cur, &ms, &me)) break;
        if (me == ms && ms == cur && *cur == '\0') break;
        hua_list_add(&out, hua_text_n(cur, (size_t)(ms - cur)));
        if (me > ms) cur = me;
        else {
            if (*ms == '\0') break;
            cur = ms + 1;
        }
    }
    hua_list_add(&out, hua_text(cur));
    return out;
}
