#ifndef HUA_RT_H
#define HUA_RT_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <setjmp.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

/* H3: generated code must not fuse a*b+c (FP contraction would change the last bit). The flag -ffp-contract=off does the same
   for gcc and clang; MSVC needs /fp:precise (its default) and, before Visual Studio 2022, the pragma as well. The pragma is here, not in the generated C, so that C stays unchanged. */
#if defined(__clang__)
#pragma clang fp contract(off)
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#elif !defined(__GNUC__)
#pragma STDC FP_CONTRACT OFF
#endif

typedef struct HuaVal HuaVal;
typedef struct HuaList HuaList;
typedef struct HuaMap HuaMap;

typedef enum {
    HUA_NOTHING = 0,
    HUA_INT,
    HUA_FLOAT,
    HUA_BOOL,
    HUA_TEXT,
    HUA_LIST,
    HUA_MAP,
    HUA_OPT,
    HUA_RES,
    HUA_DATA,
    HUA_CAP,
    HUA_BYTES,  /* appended last so no existing tag number moves */
    HUA_RULE,   /* L2: a rule as a value */
    HUA_CELL,   /* L5: a shared place that holds one value */
    HUA_BUFFER  /* D9: bytes that change in place, shared by every copy of the value (`as.y`, never immortal) */
} HuaTag;

typedef struct HuaCap HuaCap;
typedef struct HuaClo HuaClo;
typedef struct HuaCell HuaCell;

/* Bytes: an immutable run of bytes with its length (may hold NUL); rc < 0 means immortal */
typedef struct {
    int64_t rc;
    int64_t len;
    unsigned char data[];
} HuaBytes;

typedef struct {
    int64_t rc;
    const char* name;
    int64_t count;
    const char** field_names;
    HuaVal* fields;
    int64_t variant_tag;
    const char* msg;
    int64_t is_variant; /* 1 for a choice variant that carries fields (json.emit wraps it as {"Name":{...}}) */
    int64_t from_slab;  /* 1 when carved from g_data_slabs (returned to g_data_pool on drop, never individually freed) */
} HuaData;

struct HuaVal {
    HuaTag tag;
    uint8_t flags;
    union {
        int64_t i;
        double f;
        bool b;
        char* t;
        HuaList* l;
        HuaMap* m;
        struct { bool has; HuaVal* inner; } opt;
        struct { bool ok; HuaVal* val; } res;
        HuaData* d;
        HuaCap* cap;
        HuaBytes* y;
        struct { void (*fn)(void); const char* ty; } rule;   /* the rule's C function and its type as written; owns nothing */
        struct { HuaClo* c; const char* ty; } clo;             /* HUA_RULE with HUA_CLO: an inline rule and the values it captured */
        HuaCell* cell;
    } as;
};

/* L5: `Cell(v)`. Every copy of the value counts the same block, so all of them see what `.set` puts in. It holds plain data only (the
   checker sees to it), so a Cell never leads back to itself. */
struct HuaCell {
    int64_t rc;   /* < 0: immortal */
    HuaVal val;
};
HuaVal hua_cell(HuaVal v);
HuaVal hua_cell_get(HuaVal c);
HuaVal hua_cell_set(HuaVal c, HuaVal v);

/* L2: a rule as a value. The caller casts the function back to the argument count of the rule type, which the checker has compared. */
typedef void (*HuaRuleFn)(void);
HuaVal hua_rule_val(HuaRuleFn fn, const char* ty);
/* L3: an inline rule that captures. The values it uses are copied when it is written; `fn` is a C function that takes them before the
   arguments. One block, counted like a list; a HUA_RULE value that has HUA_CLO in its flags holds one. */
#define HUA_CLO 4
struct HuaClo {
    int64_t rc;
    HuaRuleFn fn;
    int64_t n;
    HuaVal caps[];
};
HuaVal hua_closure(HuaRuleFn fn, const char* ty, int64_t n, ...);

/* The call of a rule value with 0 to 16 arguments. */
#define HUA_RV_OK(f) do { if ((f).tag != HUA_RULE || !(f).as.rule.fn) hua_tag_fault("a rule", (f)); } while (0)
void hua_tag_fault(const char* want, HuaVal got);
static inline HuaVal hua_rv0(HuaVal f) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*))f.as.clo.c->fn)(f.as.clo.c->caps);
    return ((HuaVal (*)(void))f.as.rule.fn)();
}
static inline HuaVal hua_rv1(HuaVal f, HuaVal a0) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0);
    return ((HuaVal (*)(HuaVal))f.as.rule.fn)(a0);
}
static inline HuaVal hua_rv2(HuaVal f, HuaVal a0, HuaVal a1) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1);
    return ((HuaVal (*)(HuaVal, HuaVal))f.as.rule.fn)(a0, a1);
}
static inline HuaVal hua_rv3(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2);
}
static inline HuaVal hua_rv4(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3);
}
static inline HuaVal hua_rv5(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4);
}
static inline HuaVal hua_rv6(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5);
}
static inline HuaVal hua_rv7(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6);
}
static inline HuaVal hua_rv8(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7);
}
static inline HuaVal hua_rv9(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8);
}
static inline HuaVal hua_rv10(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9);
}
static inline HuaVal hua_rv11(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9, HuaVal a10) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10);
}
static inline HuaVal hua_rv12(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9, HuaVal a10, HuaVal a11) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11);
}
static inline HuaVal hua_rv13(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9, HuaVal a10, HuaVal a11, HuaVal a12) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12);
}
static inline HuaVal hua_rv14(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9, HuaVal a10, HuaVal a11, HuaVal a12, HuaVal a13) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13);
}
static inline HuaVal hua_rv15(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9, HuaVal a10, HuaVal a11, HuaVal a12, HuaVal a13, HuaVal a14) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14);
}
static inline HuaVal hua_rv16(HuaVal f, HuaVal a0, HuaVal a1, HuaVal a2, HuaVal a3, HuaVal a4, HuaVal a5, HuaVal a6, HuaVal a7, HuaVal a8, HuaVal a9, HuaVal a10, HuaVal a11, HuaVal a12, HuaVal a13, HuaVal a14, HuaVal a15) {
    HUA_RV_OK(f);
    if (f.flags & HUA_CLO) return ((HuaVal (*)(const HuaVal*, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.clo.c->fn)(f.as.clo.c->caps, a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15);
    return ((HuaVal (*)(HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal, HuaVal))f.as.rule.fn)(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15);
}

typedef enum {
    CAP_OUT = 1,
    CAP_FILES,
    CAP_CLOCK,
    CAP_RAND,
    CAP_MODEL,
    CAP_HTTP,
    CAP_PROC,
    CAP_JOBS,
    CAP_DIALOGS,
    CAP_NET,
    CAP_SIGNAL,
    CAP_ENV,
    CAP_KEYRING,
    CAP_UI,
    CAP_EVENTS,
    CAP_SOUND_OUT,
    CAP_SOUND_MIC,
    CAP_SOUND_MIDI,
    CAP_LOCAL,
    CAP_PLUGIN,  /* a native plugin's handle: ptr, closed by close_fn when the last reference goes */
    CAP_ADMIN
} HuaCapKind;

#define HUA_IMMORTAL 1
#define HUA_MOVED 2

typedef struct {
    int64_t rc;
    int64_t cap;   /* bytes of data[] reserved (without the NUL); x += y grows a text nobody else holds in place */
    int64_t len;   /* bytes in use (what strlen would say) */
    char data[];
} HuaStr;


typedef struct {
    HuaVal val;
    int64_t rc;
} HuaBox;

struct HuaCap {
    int64_t rc;
    HuaCapKind kind;
    bool read_only;
    bool deny_all;   /* a read_only(dir) or within(dir) whose dir left the folder it was made from: every call answers fs.Denied */
    char* root_dir;
    bool limited;        /* read_only(dir) / within(dir): only what is inside root_dir */
    HuaVal* narrowed;    /* the limited capability this one was narrowed from, or NULL */
    char* sub_dir;       /* the path from that one's folder to this one's */
    HuaVal* fake_files;
    HuaVal* fake_printed;
    HuaVal* fake_written; /* io.fake_out(): every byte given to write_bytes, as one Bytes */
    int64_t fake_ms;
    int64_t fake_mono;   /* time.fake_clock: what mono_ms answers, on its own zero point */
    bool has_fake_ms;
    uint64_t rng_state;
    bool rng_real;   /* sys.random: OS randomness only, a failure is a fault (R811), never a clock-seeded fallback */
    HuaVal* fake_replies;
    int64_t reply_idx;
    HuaVal* fake_http;
    int64_t http_timeout_ms;   /* http.Client.with_timeout(ms): the most a whole request may take; 0 = no limit */
    int64_t http_max_bytes;    /* http.Client.with_max_bytes(n): the longest body of one reply; 0 = the default */
    bool http_public_only;     /* http.Client.public_only: private and local addresses are refused */
    bool proc_env_only;        /* proc.Runner.with_only_env: the child gets proc_env and nothing else */
    bool http_no_redirects;    /* http.Client.no_redirects(): a 3xx reply is an answer like any other */
    HuaVal* fake_headers;      /* http.fake(routes, statuses, headers): url -> the header map of its replies */
    HuaVal* fake_procs;
    HuaVal* proc_env;     /* proc.Runner.with_env(map): the names -> values added to the child environment */
    HuaVal* fake_env;     /* env.fake(map): the read-only names -> values */
    HuaVal* fake_codes;   /* proc.fake(routes, codes): exit code per command key (default 0) */
    HuaVal* fake_jobs;
    HuaVal* fake_dialogs;
    int64_t dlg_idx[4];
    bool is_fake;      /* net.fake() / signal.fake(): in-memory, never touches the system */
    int64_t world;     /* a fake network's private id */
    int sig_which;     /* a fake signal watcher's pending stop (0 none) */
    int sig_caught, sig_got;   /* a fake's: the SIGHUP/SIGUSR bits asked for with catch, and those that came */
    int64_t fake_seq;  /* a fake network's counter for the ports it hands out; a proc.fake runner's id */
    void* ptr;                 /* CAP_PLUGIN: the plugin's own pointer; CAP_EVENTS: a fake's EvLoop */
    void (*close_fn)(void*);   /* CAP_PLUGIN: hp_<plugin>_<Handle>_close */
    const char* type_name;     /* CAP_PLUGIN: "<plugin>.<Handle>" (a string literal of the generated code) */
    struct HpOwn* own;         /* CAP_PLUGIN of ABI version 2: its sources and queues, and its place in the list of open handles */
    void* pins;                /* CAP_PLUGIN: folders held for a handle whose plugin did not take them (HpPin list, Windows) */
};

struct HuaList {
    int64_t rc;
    int64_t len;
    int64_t cap;
    HuaVal* items;
};

typedef struct {
    HuaVal key;
    HuaVal val;
} HuaMapEntry;

struct HuaMap {
    int64_t rc;
    int64_t len;   /* live entries */
    int64_t top;   /* slots used in entries[]: len + removed ones (a removed slot is a tombstone until the next compaction) */
    int64_t cap;
    HuaMapEntry* entries;
    int64_t* buckets;
    int64_t bucket_cap;
    int64_t used_slots;
    bool is_set;   /* a set `{T}`: the items are the keys, every value is true */
};

/* Constructors & value helpers */
HuaVal hua_nothing(void);
/* hua_int, hua_float, hua_bool: static inline, defined below after hua_fcheck */
HuaVal hua_text(const char* s);
HuaVal hua_text_lit(const char* s);
HuaVal hua_text_n(const char* s, size_t n);
HuaVal hua_list_new(void);
HuaVal hua_list_of(int64_t count, ...);
HuaVal hua_map_new(void);
HuaVal hua_map_of(int64_t count, ...);
HuaVal hua_set_new(void);
HuaVal hua_set_of(int64_t count, ...);
HuaVal hua_set_add_pend(HuaVal* s);
HuaVal hua_set_remove_pend(HuaVal* s);
HuaVal hua_list_to_set(HuaVal l);
HuaVal hua_set_union(HuaVal a, HuaVal b);
HuaVal hua_set_intersect(HuaVal a, HuaVal b);
HuaVal hua_set_minus(HuaVal a, HuaVal b);
HuaVal hua_range(int64_t lo, int64_t hi);
HuaVal hua_absent(void);
HuaVal hua_hold(HuaVal v);
HuaVal hua_pass(HuaVal v);
HuaVal hua_fail(HuaVal e);
HuaVal hua_data(const char* name, int64_t tag, int64_t count, const char** fnames, HuaVal* fvals, const char* msg);
HuaVal hua_data_of(const char* name, int64_t tag, int64_t count, ...);
HuaVal hua_choice_of(const char* name, int64_t tag, int64_t count, ...);
HuaVal hua_choice_named(const char* name, int64_t tag, const char* fnames, int64_t count, ...);
HuaVal hua_field_get(HuaVal rec, const char* fname);
HuaVal hua_index_get(HuaVal base, HuaVal idx);
HuaVal hua_slice_get(HuaVal base, int64_t a, int64_t b, bool has_b);
int64_t hua_any_len(HuaVal v);
bool hua_any_empty(HuaVal v);
bool hua_any_contains(HuaVal c, HuaVal x);
HuaVal hua_any_get(HuaVal c, HuaVal k);
HuaVal hua_any_or(HuaVal c, HuaVal def);
void hua_text_append(HuaVal* dst, HuaVal b);
HuaVal hua_take_field(HuaVal* rec, const char* fname);
HuaVal hua_take_slot(HuaVal* slot);
HuaVal hua_take_var(HuaVal* v);
HuaVal hua_take_rest(HuaVal* v, int n, ...);
HuaVal hua_take_field_arg(HuaVal* rec, const char* fname);
HuaVal hua_give(HuaVal v);
bool hua_or_test(HuaVal c);
HuaVal hua_or_val(void);
double hua_as_float(HuaVal v);
HuaVal hua_clone(HuaVal v);
HuaVal hua_own(HuaVal v);
void hua_drop(HuaVal v);
void hua_set(HuaVal* dst, HuaVal val);
void hua_set_take(HuaVal* dst, HuaVal val, size_t mark);
HuaVal hua_immortal(HuaVal v);
HuaVal hua_track(HuaVal v);
extern size_t g_temp_len;
void hua_temp_sweep_slow(size_t mark);
static inline size_t hua_temp_mark(void) { return g_temp_len; }
static inline void hua_temp_sweep(size_t mark) {
    if (g_temp_len > mark) hua_temp_sweep_slow(mark);
}
/* cl.exe only, out of line: inlined, a seed build by MSVC 19.52 at /O2 stops with R813. Bodies for it are in hua_rt.c. */
#if defined(_MSC_VER) && !defined(__clang__)
HuaVal hua_move(HuaVal* v);
void hua_adopt(HuaVal* v);
HuaVal hua_adopt_val(HuaVal v);
#else
static inline HuaVal hua_move(HuaVal* v) {
    HuaVal t = *v;
    if ((t.flags & HUA_IMMORTAL) || t.tag <= HUA_BOOL) return t;
    HuaVal z = {0};
    *v = z;
    t.flags |= HUA_MOVED;
    return t;
}
static inline void hua_adopt(HuaVal* v) {
    if (v->flags & HUA_MOVED) { v->flags &= (uint8_t)~HUA_MOVED; return; }
    (void)hua_own(*v);
}
static inline HuaVal hua_adopt_val(HuaVal v) {
    if (v.flags & HUA_MOVED) { v.flags &= (uint8_t)~HUA_MOVED; return v; }
    return hua_own(v);
}
#endif
void hua_rt_check_leaks(void);
void hua_rt_jobs_shutdown(void);
bool hua_eq(HuaVal a, HuaVal b);
HuaVal hua_to_text(HuaVal v);
void hua_fault(const char* code, const char* msg);
extern jmp_buf* hua_fuzz_jmp;
extern jmp_buf* hua_test_jmp;
void hua_test_watch(const char* file, int line);
void hua_test_begin(jmp_buf* jb);
void hua_test_end(void);
void hua_test_faulted(const char* label);
void hua_fuzz_case(void);
void hua_fuzz_case_end(void);
void hua_fuzz_begin(void);
void hua_fuzz_step(void);
void hua_fuzz_call(void);
void hua_fuzz_pass(void);
void hua_fuzz_fail(const char* rule_name, const char* input_desc, int is_big_probe);
void hua_fuzz_diff_val(const char* rule_name, const char* input_desc, HuaVal old_v, HuaVal new_v);
void hua_fuzz_diff_old_fault(const char* rule_name, const char* input_desc, HuaVal new_v);

/* Recursion limit (B2): every generated rule calls hua_depth_enter("name") first and hua_depth_leave() on each exit. */
#define HUA_MAX_DEPTH 400000
extern int64_t hua_depth;
/* What the large rules on the stack count for beyond the 1 that hua_depth holds for each. The generator works a rule's cost out from its
   source, so the limit falls at the same call with every C compiler. */
extern int64_t hua_depth_extra;
extern const char* hua_rule_stack[HUA_MAX_DEPTH];
extern char* hua_stack_floor;
/* The line each rule on the stack is running, for the fault message; 0 until its first statement. Slot d belongs to the rule
   at depth d (the first rule is at depth 1), so a statement needs no test before it stores. */
extern int32_t hua_rule_line[HUA_MAX_DEPTH + 1];
static inline void hua_at(int32_t line) { hua_rule_line[hua_depth] = line; }
void hua_depth_fault(void);
#define HUA_MAX_TAIL 100000000
void hua_tail_fault(void);
#ifdef HUA_OBSERVE
void hua_observe_enter(const char *name);
void hua_observe_leave(void);
#endif
#if defined(__GNUC__) || defined(__clang__)
#define HUA_UNLIKELY(x) __builtin_expect(!!(x), 0)
#else
#define HUA_UNLIKELY(x) (x)
#endif
void hua_depth_check_slow(int64_t d, char* sp);
static inline void hua_depth_enter(const char* name) {
    int64_t d = hua_depth;
    if (HUA_UNLIKELY(((d & 63) == 0) | (hua_fuzz_jmp != NULL))) {
        char sp;
        hua_depth_check_slow(d, &sp);
    }
    hua_rule_stack[d] = name;
    hua_depth = d + 1;
    hua_rule_line[d + 1] = 0;
#ifdef HUA_OBSERVE
    hua_observe_enter(name);
#endif
}
static inline void hua_depth_leave(void) {
#ifdef HUA_OBSERVE
    hua_observe_leave();
#endif
    hua_depth--;
}
/* A large rule: it counts for `cost` nested calls, and both the budget and the stack are looked at on every call (one frame can be larger
   than what 63 unchecked calls of small rules use). */
static inline void hua_depth_enter_big(const char* name, int32_t cost) {
    char sp;
    hua_depth_extra += cost - 1;
    if ((hua_depth & 63) != 0 && hua_fuzz_jmp == NULL) hua_depth_check_slow(hua_depth, &sp);
    hua_depth_enter(name);
}
static inline void hua_depth_leave_big(int32_t cost) {
    hua_depth_leave();
    hua_depth_extra -= cost - 1;
}
/* faults exactly when hua_depth_enter would, pushes nothing (the wrapper of a typed entry) */
static inline void hua_depth_probe(void) {
    char sp;
    if (hua_fuzz_jmp) hua_fuzz_call();
    if (hua_depth + hua_depth_extra >= HUA_MAX_DEPTH || (hua_stack_floor && &sp < hua_stack_floor)) hua_depth_fault();
}
void hua_tag_fault(const char* want, HuaVal got);

/* Inline constructors and the huaT_* helpers for typed code generation (H3, section 2 and 3 of H3-DESIGN.md).
   Every Int and Float operator the generator emits goes through one of these, so a fault has the same code and text in both modes. */
/* the same answer as isfinite, which the Microsoft C library makes a function call: this runs on every Float result */
#define HUA_FINITE(x) (fabs(x) <= 1.7976931348623157e308)
static inline double hua_fcheck(double v) {
    if (!HUA_FINITE(v)) hua_fault("R806", "result is not a finite number");
    return v == 0.0 ? 0.0 : v;
}
static inline HuaVal hua_int(int64_t i) { HuaVal v = {0}; v.tag = HUA_INT; v.as.i = i; return v; }
static inline HuaVal hua_float(double f) { HuaVal v = {0}; v.tag = HUA_FLOAT; v.as.f = hua_fcheck(f); return v; }
static inline HuaVal hua_bool(bool b) { HuaVal v = {0}; v.tag = HUA_BOOL; v.as.b = b; return v; }

/* raw -> boxed (the same bits as hua_int, hua_float, hua_bool) */
static inline HuaVal huaT_int(int64_t i) { HuaVal v = {0}; v.tag = HUA_INT; v.as.i = i; return v; }
static inline HuaVal huaT_float(double f) { HuaVal v = {0}; v.tag = HUA_FLOAT; v.as.f = f; return v; }   /* no second finiteness check */
static inline HuaVal huaT_bool(bool b) { HuaVal v = {0}; v.tag = HUA_BOOL; v.as.b = b; return v; }
/* boxed -> raw: a wrong tag is the same R813 as the boxed code gives */
static inline int64_t huaT_i(HuaVal v) { if (v.tag != HUA_INT) hua_tag_fault("Int", v); return v.as.i; }
static inline bool huaT_b(HuaVal v) { if (v.tag != HUA_BOOL) hua_tag_fault("Bool", v); return v.as.b; }
static inline double huaT_f(HuaVal v) {
    if (v.tag == HUA_FLOAT) return v.as.f;
#ifdef HUA_H3_STRICT
    hua_tag_fault("Float", v);   /* strict audit: an Int tag in a Float slot is a boxed-code site to fix */
#endif
    return hua_as_float(v);   /* accepts an Int tag, else the R813 text of today */
}
/* Group 8: the item of a list of Int, Float or Bool read in place (no clone, no temporary). Anything unusual (not a list, index out
   of range) takes the boxed path, so the fault code and text are the same as before (R803 / R813). */
void hua_cow_list(HuaVal* l);
HuaVal* hua_index_ptr(HuaVal* container, HuaVal idx);
static inline HuaVal huaT_list_elem(HuaVal l, int64_t i) {
    if (l.tag == HUA_LIST && l.as.l && i >= 0 && i < l.as.l->len) return l.as.l->items[i];
    HuaVal ix = {0}; ix.tag = HUA_INT; ix.as.i = i;
    return hua_index_get(l, ix);
}
static inline HuaVal* huaT_list_elem_ptr(HuaVal* l, int64_t i) {
    if (l && l->tag == HUA_LIST && l->as.l && i >= 0 && i < l->as.l->len) {
        if (l->as.l->rc != 1) hua_cow_list(l);
        return &l->as.l->items[i];
    }
    HuaVal ix = {0}; ix.tag = HUA_INT; ix.as.i = i;
    return hua_index_ptr(l, ix);
}
/* D9: single bytes of a Buffer, and numbers at an offset of a Buffer or of Bytes. Boxed and typed code call the same helpers. Every access is
   checked against the length first; the faults are out of line, so the common case is one test and one load or store. */
void hua_span_fault(HuaVal v, int64_t at, int64_t width);
void hua_wire_int_fault(const char* name, int64_t x, int64_t lo, int64_t hi);
void hua_wire_float_fault(const char* name, int64_t at, bool store);
static inline unsigned char* huaT_span(HuaVal v, int64_t at, int64_t width) {
    if ((v.tag != HUA_BUFFER && v.tag != HUA_BYTES) || at < 0 || at > v.as.y->len - width) hua_span_fault(v, at, width);
    return v.as.y->data + at;
}
/* a write: Bytes never change, whatever the checker let through */
static inline unsigned char* huaT_span_w(HuaVal v, int64_t at, int64_t width) {
    if (v.tag != HUA_BUFFER || at < 0 || at > v.as.y->len - width) hua_span_fault(v, at, width);
    return v.as.y->data + at;
}
static inline int64_t huaT_buffer_at(HuaVal b, int64_t i) { return *huaT_span(b, i, 1); }
static inline void huaT_buffer_put(HuaVal b, int64_t i, int64_t x) {
    unsigned char* p = huaT_span_w(b, i, 1);
    if (x < 0 || x > 255) hua_wire_int_fault("a Buffer byte", x, 0, 255);
    *p = (unsigned char)x;
}
#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define HUA_HOST_BE 1
#else
#define HUA_HOST_BE 0
#endif
#if defined(__GNUC__) || defined(__clang__)
#define HUA_SWAP16(x) __builtin_bswap16(x)
#define HUA_SWAP32(x) __builtin_bswap32(x)
#define HUA_SWAP64(x) __builtin_bswap64(x)
#else
#define HUA_SWAP16(x) _byteswap_ushort(x)
#define HUA_SWAP32(x) _byteswap_ulong(x)
#define HUA_SWAP64(x) _byteswap_uint64(x)
#endif
/* le and be forms of one integer kind: `U` the unsigned type of the width, `S` the type whose range the value has */
#define HUA_WIRE_INT(name, BITS, S, LO, HI, BE) \
    static inline int64_t huaT_##name(HuaVal v, int64_t at) { \
        uint##BITS##_t u; memcpy(&u, huaT_span(v, at, BITS / 8), BITS / 8); \
        if (HUA_HOST_BE != BE) u = HUA_SWAP##BITS(u); \
        return (int64_t)(S)u; } \
    static inline void huaT_set_##name(HuaVal v, int64_t at, int64_t x) { \
        unsigned char* p = huaT_span_w(v, at, BITS / 8); \
        if (x < (LO) || x > (HI)) hua_wire_int_fault("." "set_" #name, x, LO, HI); \
        uint##BITS##_t u = (uint##BITS##_t)x; \
        if (HUA_HOST_BE != BE) u = HUA_SWAP##BITS(u); \
        memcpy(p, &u, BITS / 8); }
HUA_WIRE_INT(int16_le, 16, int16_t, INT16_MIN, INT16_MAX, 0)
HUA_WIRE_INT(int16_be, 16, int16_t, INT16_MIN, INT16_MAX, 1)
HUA_WIRE_INT(uint16_le, 16, uint16_t, 0, UINT16_MAX, 0)
HUA_WIRE_INT(uint16_be, 16, uint16_t, 0, UINT16_MAX, 1)
HUA_WIRE_INT(int32_le, 32, int32_t, INT32_MIN, INT32_MAX, 0)
HUA_WIRE_INT(int32_be, 32, int32_t, INT32_MIN, INT32_MAX, 1)
HUA_WIRE_INT(uint32_le, 32, uint32_t, 0, (int64_t)UINT32_MAX, 0)
HUA_WIRE_INT(uint32_be, 32, uint32_t, 0, (int64_t)UINT32_MAX, 1)
HUA_WIRE_INT(int64_le, 64, int64_t, INT64_MIN, INT64_MAX, 0)
HUA_WIRE_INT(int64_be, 64, int64_t, INT64_MIN, INT64_MAX, 1)
static inline int64_t huaT_int8(HuaVal v, int64_t at) { return (int64_t)(int8_t)*huaT_span(v, at, 1); }
static inline void huaT_set_int8(HuaVal v, int64_t at, int64_t x) {
    unsigned char* p = huaT_span_w(v, at, 1);
    if (x < -128 || x > 127) hua_wire_int_fault(".set_int8", x, -128, 127);
    *p = (unsigned char)(int8_t)x;
}
/* A Hooah Float is always a finite number, so a stored infinity or NaN faults; a value too large for 32 bits does not become one. */
#define HUA_WIRE_FLOAT(name, BITS, F, BE) \
    static inline double huaT_##name(HuaVal v, int64_t at) { \
        uint##BITS##_t u; F f; memcpy(&u, huaT_span(v, at, BITS / 8), BITS / 8); \
        if (HUA_HOST_BE != BE) u = HUA_SWAP##BITS(u); \
        memcpy(&f, &u, BITS / 8); \
        double d = (double)f; \
        if (!HUA_FINITE(d)) hua_wire_float_fault("." #name, at, false); \
        return d == 0.0 ? 0.0 : d; } \
    static inline void huaT_set_##name(HuaVal v, int64_t at, double x) { \
        unsigned char* p = huaT_span_w(v, at, BITS / 8); \
        F f = (F)x; uint##BITS##_t u; \
        if (!HUA_FINITE((double)f)) hua_wire_float_fault("." "set_" #name, at, true); \
        memcpy(&u, &f, BITS / 8); \
        if (HUA_HOST_BE != BE) u = HUA_SWAP##BITS(u); \
        memcpy(p, &u, BITS / 8); }
HUA_WIRE_FLOAT(float32_le, 32, float, 0)
HUA_WIRE_FLOAT(float32_be, 32, float, 1)
HUA_WIRE_FLOAT(float64_le, 64, double, 0)
HUA_WIRE_FLOAT(float64_be, 64, double, 1)
HuaVal hua_buffer_new(int64_t n);
HuaVal hua_buffer_from(HuaVal bytes);
HuaVal hua_buffer_bytes(HuaVal b);
HuaVal hua_buffer_fill(HuaVal b, int64_t a, int64_t end, int64_t x);
HuaVal hua_buffer_write(HuaVal b, int64_t at, HuaVal bytes);
/* checked Int arithmetic: signed overflow is never executed */
#if (defined(__GNUC__) || defined(__clang__)) && !defined(HUA_NO_BUILTIN_OVF)
static inline int64_t huaT_iadd(int64_t a, int64_t b) { int64_t r; if (__builtin_add_overflow(a, b, &r)) hua_fault("R801", "integer overflow"); return r; }
static inline int64_t huaT_isub(int64_t a, int64_t b) { int64_t r; if (__builtin_sub_overflow(a, b, &r)) hua_fault("R801", "integer overflow"); return r; }
static inline int64_t huaT_imul(int64_t a, int64_t b) { int64_t r; if (__builtin_mul_overflow(a, b, &r)) hua_fault("R801", "integer overflow"); return r; }
#else
static inline int64_t huaT_iadd(int64_t a, int64_t b) {
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) hua_fault("R801", "integer overflow");
    return a + b;
}
static inline int64_t huaT_isub(int64_t a, int64_t b) {
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) hua_fault("R801", "integer overflow");
    return a - b;
}
static inline int64_t huaT_imul(int64_t a, int64_t b) {
    if (a > 0) {
        if (b > 0 && a > INT64_MAX / b) hua_fault("R801", "integer overflow");
        if (b < 0 && b < INT64_MIN / a) hua_fault("R801", "integer overflow");
    } else if (a < 0) {
        if (b > 0 && a < INT64_MIN / b) hua_fault("R801", "integer overflow");
        if (b < 0 && a != 0 && b < INT64_MAX / a) hua_fault("R801", "integer overflow");
    }
    return a * b;
}
#endif
static inline int64_t huaT_idiv(int64_t a, int64_t b) {
    if (b == 0) hua_fault("R802", "division by zero");
    if (a == INT64_MIN && b == -1) hua_fault("R801", "integer overflow");
    return a / b;
}
static inline int64_t huaT_irem(int64_t a, int64_t b) {
    if (b == 0) hua_fault("R802", "remainder of division by zero");
    if (a == INT64_MIN && b == -1) return 0;
    return a % b;
}
/* the `bits` module on Int: two's complement and/or/xor/not, shl wraps (done on uint64_t, never an overflow), shr is logical (zero fill);
   a shift count outside 0..63 faults R814. The boxed hua_bits_* in hua_rt.c call these, so boxed and typed code cannot differ. */
static inline int64_t huaT_bits_and(int64_t a, int64_t b) { return (int64_t)((uint64_t)a & (uint64_t)b); }
static inline int64_t huaT_bits_or(int64_t a, int64_t b) { return (int64_t)((uint64_t)a | (uint64_t)b); }
static inline int64_t huaT_bits_xor(int64_t a, int64_t b) { return (int64_t)((uint64_t)a ^ (uint64_t)b); }
static inline int64_t huaT_bits_not(int64_t a) { return (int64_t)(~(uint64_t)a); }
static inline int64_t huaT_bits_shl(int64_t a, int64_t n) {
    if (n < 0 || n > 63) hua_fault("R814", "bits shift count outside 0..63");
    return (int64_t)((uint64_t)a << n);
}
static inline int64_t huaT_bits_shr(int64_t a, int64_t n) {
    if (n < 0 || n > 63) hua_fault("R814", "bits shift count outside 0..63");
    return (int64_t)((uint64_t)a >> n);
}
/* wrapping arithmetic, and an Int read as an unsigned 64-bit number */
static inline int64_t huaT_bits_add(int64_t a, int64_t b) { return (int64_t)((uint64_t)a + (uint64_t)b); }
static inline int64_t huaT_bits_sub(int64_t a, int64_t b) { return (int64_t)((uint64_t)a - (uint64_t)b); }
static inline int64_t huaT_bits_mul(int64_t a, int64_t b) { return (int64_t)((uint64_t)a * (uint64_t)b); }
static inline bool huaT_bits_u_less(int64_t a, int64_t b) { return (uint64_t)a < (uint64_t)b; }
static inline int64_t huaT_bits_u_div(int64_t a, int64_t b) {
    if (b == 0) hua_fault("R802", "division by zero");
    return (int64_t)((uint64_t)a / (uint64_t)b);
}
static inline int64_t huaT_bits_u_rem(int64_t a, int64_t b) {
    if (b == 0) hua_fault("R802", "remainder of division by zero");
    return (int64_t)((uint64_t)a % (uint64_t)b);
}
/* a Float as its 64 bits and back; the bits of an infinity or not-a-number are refused, so a Float is always finite */
static inline int64_t huaT_bits_from_float(double x) { int64_t n; memcpy(&n, &x, 8); return n; }
static inline double huaT_bits_to_float(int64_t n) {
    double x;
    if ((((uint64_t)n >> 52) & 2047) == 2047) hua_fault("R806", "bits.to_float: the bits are an infinity or not a number, which a Float cannot hold");
    memcpy(&x, &n, 8);
    return x == 0.0 ? 0.0 : x;   /* no negative zero, as everywhere (hua_fcheck) */
}
static inline int64_t huaT_ineg(int64_t a) { if (a == INT64_MIN) hua_fault("R801", "integer overflow"); return -a; }
static inline double huaT_fcheck(double v) { return hua_fcheck(v); }
static inline double huaT_fdiv(double a, double b) { if (b == 0.0) hua_fault("R802", "division by zero"); return hua_fcheck(a / b); }
/* Float order, the cmp_hua_val formula: -1, 0 or 1 (a NaN cannot occur: every Float is checked finite) */
static inline int huaT_fcmp(double a, double b) { return (a < b) ? -1 : (a > b ? 1 : 0); }
/* Direct indexed record field reads and writes (typed mode): bypasses linear strcmp lookup and unnecessary temp/tag churn. */
void hua_cow_data(HuaVal* rec);
static inline HuaVal huaT_field_at(HuaVal rec, int64_t idx) {
    if (rec.tag == HUA_DATA && rec.as.d && idx >= 0 && idx < rec.as.d->count) return rec.as.d->fields[idx];
    hua_fault("R809", "not a record");
    return hua_nothing();
}
static inline HuaVal huaT_field_get_idx(HuaVal rec, int64_t idx) {
    if (rec.tag == HUA_DATA && rec.as.d && idx >= 0 && idx < rec.as.d->count) return hua_clone(rec.as.d->fields[idx]);
    return hua_nothing();
}
static inline HuaVal* huaT_field_ptr_idx(HuaVal* rec, int64_t idx) {
    if (!rec || rec->tag != HUA_DATA || !rec->as.d || idx < 0 || idx >= rec->as.d->count) hua_fault("R809", "not a record");
    if (rec->as.d->rc != 1) hua_cow_data(rec);
    return &rec->as.d->fields[idx];
}
static inline void huaT_field_set_i(HuaVal* rec, int64_t idx, int64_t v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_INT) { p->as.i = v; return; }
    hua_set(p, huaT_int(v));
}
static inline void huaT_field_set_f(HuaVal* rec, int64_t idx, double v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_FLOAT) { p->as.f = v; return; }
    hua_set(p, huaT_float(v));
}
static inline void huaT_field_set_b(HuaVal* rec, int64_t idx, bool v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_BOOL) { p->as.b = v; return; }
    hua_set(p, huaT_bool(v));
}
static inline void huaT_field_iadd(HuaVal* rec, int64_t idx, int64_t v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_INT) { p->as.i = huaT_iadd(p->as.i, v); return; }
    hua_set(p, huaT_int(huaT_iadd(huaT_i(*p), v)));
}
static inline void huaT_field_isub(HuaVal* rec, int64_t idx, int64_t v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_INT) { p->as.i = huaT_isub(p->as.i, v); return; }
    hua_set(p, huaT_int(huaT_isub(huaT_i(*p), v)));
}
static inline void huaT_field_imul(HuaVal* rec, int64_t idx, int64_t v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_INT) { p->as.i = huaT_imul(p->as.i, v); return; }
    hua_set(p, huaT_int(huaT_imul(huaT_i(*p), v)));
}
static inline void huaT_field_fadd(HuaVal* rec, int64_t idx, double v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_FLOAT) { p->as.f = huaT_fcheck(p->as.f + v); return; }
    hua_set(p, huaT_float(huaT_fcheck(huaT_f(*p) + v)));
}
static inline void huaT_field_fsub(HuaVal* rec, int64_t idx, double v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_FLOAT) { p->as.f = huaT_fcheck(p->as.f - v); return; }
    hua_set(p, huaT_float(huaT_fcheck(huaT_f(*p) - v)));
}
static inline void huaT_field_fmul(HuaVal* rec, int64_t idx, double v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_FLOAT) { p->as.f = huaT_fcheck(p->as.f * v); return; }
    hua_set(p, huaT_float(huaT_fcheck(huaT_f(*p) * v)));
}
static inline void huaT_field_fdiv(HuaVal* rec, int64_t idx, double v) {
    HuaVal* p = huaT_field_ptr_idx(rec, idx);
    if (p->tag == HUA_FLOAT) { p->as.f = huaT_fdiv(p->as.f, v); return; }
    hua_set(p, huaT_float(huaT_fdiv(huaT_f(*p), v)));
}
HuaVal hua_want_int(HuaVal v);
HuaVal hua_want_float(HuaVal v);
HuaVal hua_want_text(HuaVal v);
HuaVal hua_want_bool(HuaVal v);
HuaVal hua_want_list(HuaVal v);
HuaVal hua_want_map(HuaVal v);
HuaVal hua_check_shape(HuaVal v, const char* ty);
HuaVal hua_check_shape_own(HuaVal v, const char* ty);
const char* hua_eat(const char* s, const char* piece);
bool hua_eat_end(const char* s);
HuaVal hua_iter_list(HuaVal v);
/* kind checks on the parameters and results of typed rules (the macros keep the common case to one comparison) */
#define HUA_WANT_INT(v) do { if ((v).tag != HUA_INT) hua_tag_fault("Int", (v)); } while (0)
#define HUA_WANT_FLOAT(v) do { if ((v).tag == HUA_INT) (v) = hua_float((double)(v).as.i); else if ((v).tag != HUA_FLOAT) hua_tag_fault("Float", (v)); } while (0)
#define HUA_WANT_TEXT(v) do { if ((v).tag != HUA_TEXT) hua_tag_fault("Text", (v)); } while (0)
#define HUA_WANT_BOOL(v) do { if ((v).tag != HUA_BOOL) hua_tag_fault("Bool", (v)); } while (0)
#define HUA_WANT_LIST(v) do { if ((v).tag != HUA_LIST) hua_tag_fault("a list", (v)); } while (0)
#define HUA_WANT_BYTES(v) do { if ((v).tag != HUA_BYTES) hua_tag_fault("Bytes", (v)); } while (0)
#define HUA_WANT_BUFFER(v) do { if ((v).tag != HUA_BUFFER) hua_tag_fault("a Buffer", (v)); } while (0)
#define HUA_WANT_CELL(v) do { if ((v).tag != HUA_CELL) hua_tag_fault("a Cell", (v)); } while (0)
#define HUA_WANT_RULE(v) do { if ((v).tag != HUA_RULE) hua_tag_fault("a rule", (v)); } while (0)
#define HUA_WANT_MAP(v) do { if ((v).tag != HUA_MAP) hua_tag_fault("a map", (v)); } while (0)

/* Checked arithmetic & Do-not-inherit math */
int64_t hua_iadd(int64_t a, int64_t b);
int64_t hua_isub(int64_t a, int64_t b);
int64_t hua_imul(int64_t a, int64_t b);
int64_t hua_idiv(int64_t a, int64_t b);
int64_t hua_irem(int64_t a, int64_t b);
int64_t hua_ineg(int64_t a);
double hua_fdiv(double a, double b);
double hua_round_digits(double val, int64_t digits);
HuaVal hua_fixed(double val, int64_t digits);
int64_t hua_floor_i(double val);
int64_t hua_to_int_val(HuaVal v);
int64_t hua_ceil_i(double val);
HuaVal hua_parse_int(HuaVal txt);
HuaVal hua_parse_float(HuaVal txt);

/* Text operations */
HuaVal hua_text_cat(HuaVal a, HuaVal b);
HuaVal hua_fstr(int64_t count, ...);
int64_t hua_text_len(HuaVal t);
HuaVal hua_text_at(HuaVal t, int64_t idx);
HuaVal hua_text_slice(HuaVal t, int64_t a, int64_t b);
HuaVal hua_text_trim(HuaVal t);
HuaVal hua_text_lower(HuaVal t);
HuaVal hua_text_upper(HuaVal t);
bool hua_text_contains(HuaVal t, HuaVal part);
bool hua_text_starts_with(HuaVal t, HuaVal p);
bool hua_text_ends_with(HuaVal t, HuaVal s);
HuaVal hua_text_replace(HuaVal t, HuaVal old_s, HuaVal new_s);
HuaVal hua_text_split(HuaVal t, HuaVal sep);
HuaVal hua_text_words(HuaVal t);
HuaVal hua_text_lines(HuaVal t);
HuaVal hua_text_chars(HuaVal t);
HuaVal hua_text_codes(HuaVal t);
HuaVal hua_int_char(HuaVal n);
HuaVal hua_text_index_of(HuaVal t, HuaVal part);
HuaVal hua_text_after(HuaVal t, HuaVal part);
bool hua_text_is_digits(HuaVal t);
bool hua_text_is_letters(HuaVal t);
HuaVal hua_or_err(HuaVal r, HuaVal e);
HuaVal hua_context(HuaVal r, HuaVal msg);
HuaVal hua_ok_or(HuaVal o, HuaVal e);
HuaVal* hua_field_ptr(HuaVal* rec, const char* fname);
HuaVal* hua_list_ptr(HuaVal* l, int64_t idx);
HuaVal* hua_index_ptr(HuaVal* base, HuaVal idx);
void hua_index_set_ptr(HuaVal* base, HuaVal idx, HuaVal val);
void hua_index_add_assign_ptr(HuaVal* base, HuaVal idx, HuaVal delta);
void hua_index_op_assign_ptr(HuaVal* base, HuaVal idx, const char* op, HuaVal rhs);
HuaVal hua_list_add_val(HuaVal* l, HuaVal v);
void hua_pend_push(HuaVal v);
HuaVal hua_list_add_pend(HuaVal* l);
HuaVal hua_list_remove_at_pend(HuaVal* l);
HuaVal hua_map_remove_pend(HuaVal* m);

/* List operations */
int64_t hua_list_len(HuaVal l);
void hua_list_add(HuaVal* l, HuaVal v);
HuaVal hua_list_get(HuaVal l, int64_t idx);
HuaVal hua_list_at(HuaVal l, int64_t idx);
void hua_list_set(HuaVal* l, int64_t idx, HuaVal v);
HuaVal hua_list_pop(HuaVal* l);
HuaVal hua_list_remove_at(HuaVal* l, int64_t idx);
HuaVal hua_list_join(HuaVal l, HuaVal sep);
bool hua_list_contains(HuaVal l, HuaVal item);

/* Map operations */
int64_t hua_map_len(HuaVal m);
HuaVal hua_map_get(HuaVal m, HuaVal k);
HuaVal hua_map_at(HuaVal m, HuaVal k);
void hua_map_set(HuaVal* m, HuaVal k, HuaVal v);
bool hua_map_contains(HuaVal m, HuaVal k);
HuaVal hua_map_keys(HuaVal m);
HuaVal hua_map_values(HuaVal m);

/* System I/O & Files */
void hua_sys_init(int argc, char** argv);
HuaVal hua_sys_args(void);
void hua_sys_print(HuaVal v);
void hua_sys_warn(HuaVal v);
HuaVal hua_sys_read(HuaVal path);
HuaVal hua_sys_write(HuaVal path, HuaVal content);
HuaVal hua_fs_exists(HuaVal path);

/* Capabilities & Standard Modules (io, fs, path, time, rand, json) */
HuaVal hua_sys_out(void);
HuaVal hua_sys_files(void);
HuaVal hua_sys_clock(void);
HuaVal hua_sys_random(void);
HuaVal hua_io_fake_out(void);
void hua_cap_need(HuaVal v, HuaCapKind kind);   /* faults (R813) unless v is a capability of this kind */
void hua_cap_print(HuaVal cap, HuaVal v);
void hua_cap_warn(HuaVal cap, HuaVal v);
HuaVal hua_cap_printed(HuaVal cap);
HuaVal hua_cap_warned(HuaVal cap);
HuaVal hua_fs_fake(HuaVal files);
HuaVal hua_fs_fake_read(HuaVal files);
HuaVal hua_cap_read(HuaVal cap, HuaVal path);
HuaVal hua_cap_write(HuaVal cap, HuaVal path, HuaVal content);
HuaVal hua_cap_read_bytes(HuaVal cap, HuaVal path);
HuaVal hua_cap_write_bytes(HuaVal cap, HuaVal path, HuaVal content);
HuaVal hua_cap_exists(HuaVal cap, HuaVal path);
HuaVal hua_cap_read_only(HuaVal cap, HuaVal dir);
HuaVal hua_cap_info(HuaVal cap, HuaVal path);
HuaVal hua_cap_realpath(HuaVal cap, HuaVal path);
HuaVal hua_cap_copy(HuaVal cap, HuaVal src, HuaVal dst);
HuaVal hua_cap_sync(HuaVal cap, HuaVal path);
HuaVal hua_cap_within(HuaVal cap, HuaVal dir);
HuaVal hua_cap_write_new(HuaVal cap, HuaVal path, HuaVal data);
HuaVal hua_cap_write_private(HuaVal cap, HuaVal path, HuaVal data);
HuaVal hua_cap_make_private(HuaVal cap, HuaVal path);
HuaVal hua_cap_temp_file(HuaVal cap, HuaVal name);
HuaVal hua_cap_temp_folder(HuaVal cap, HuaVal name);
HuaVal hua_cap_remove_temp(HuaVal cap, HuaVal path);
HuaVal hua_cap_space(HuaVal cap, HuaVal path);
HuaVal hua_fs_fake_sized(HuaVal files, HuaVal size);
HuaVal hua_cap_set_modified(HuaVal cap, HuaVal path, HuaVal ms);
HuaVal hua_cap_make_runnable(HuaVal cap, HuaVal path);
HuaVal hua_cap_fault_report(HuaVal cap, HuaVal path);
HuaVal hua_path_join(HuaVal base, HuaVal part);
HuaVal hua_path_name(HuaVal p);
HuaVal hua_path_stem(HuaVal p);
HuaVal hua_path_ext(HuaVal p);
HuaVal hua_path_parent(HuaVal p);
HuaVal hua_time_fake_clock(int64_t ms);
int64_t hua_clock_now_ms(HuaVal cap);
int64_t hua_clock_mono_ms(HuaVal cap);
int64_t hua_clock_mono_us(HuaVal cap);
int64_t hua_clock_offset_min(HuaVal cap, int64_t ms);
HuaVal hua_time_from_ms(int64_t ms);
HuaVal hua_time_iso(HuaVal dt);
HuaVal hua_rand_fake(int64_t seed);
int64_t hua_rand_int(HuaVal cap, int64_t lo, int64_t hi);
double hua_rand_float(HuaVal cap);
HuaVal hua_rand_bytes(HuaVal cap, int64_t n);
HuaVal hua_rand_secret_bytes(HuaVal cap, int64_t n);
int64_t hua_rand_secret_int(HuaVal cap, int64_t lo, int64_t hi);
HuaVal hua_text_visible(HuaVal t);
HuaVal hua_fs_fake_links(HuaVal files, HuaVal links);
HuaVal hua_http_public_only(HuaVal cap);
HuaVal hua_proc_with_only_env(HuaVal cap, HuaVal only);
HuaVal hua_rand_pick(HuaVal cap, HuaVal list);
HuaVal hua_json_emit(HuaVal v);
HuaVal hua_json_emit_pretty(HuaVal v);
HuaVal hua_json_parse(HuaVal txt);
/* json.Value: `v.as_int` and friends (Option; HUA_FLOAT also takes an Int), `v.get(key)` (Text key into a Map, Int index into a List). */
HuaVal hua_json_as(HuaVal v, HuaTag want);
HuaVal hua_json_get(HuaVal v, HuaVal key);
HuaVal hua_csv_parse(HuaVal txt);
HuaVal hua_ai_ask_as(HuaVal cap, HuaVal prompt, const char* type_text, const char* scope, const char* defs);
HuaVal hua_json_parse_as(HuaVal txt, const char* type_text, const char* scope, const char* defs);
HuaVal hua_csv_recs(HuaVal txt, const char* type_text, const char* scope, const char* defs);
HuaVal hua_csv_emit(HuaVal rows);

/* Collection & numeric helpers */
int hua_cmp(HuaVal a, HuaVal b);
HuaVal hua_add(HuaVal a, HuaVal b);
HuaVal hua_sub(HuaVal a, HuaVal b);
HuaVal hua_is_pass(HuaVal v);
HuaVal hua_is_fail(HuaVal v);
HuaVal hua_is_hold(HuaVal v);
HuaVal hua_is_absent(HuaVal v);
HuaVal hua_to_float_val(HuaVal v);
HuaVal hua_mul(HuaVal a, HuaVal b);
HuaVal hua_neg(HuaVal a);
HuaVal hua_list_sorted(HuaVal l, bool desc);
HuaVal hua_list_sorted_field(HuaVal l, const char* fname, bool desc);
HuaVal hua_list_sorted_by_fn(HuaVal l, HuaVal (*key_fn)(HuaVal), bool desc);
HuaVal hua_list_map_fn(HuaVal l, HuaVal (*fn)(HuaVal));
HuaVal hua_list_keep_fn(HuaVal l, HuaVal (*fn)(HuaVal));
HuaVal hua_list_keep_i(HuaVal l, bool (*fn)(int64_t));
static inline void hua_list_add_i(HuaVal* lp, int64_t x) {
    if (lp->tag == HUA_LIST && lp->as.l->rc == 1 && lp->as.l->len < lp->as.l->cap) {
        HuaList* ls = lp->as.l;
        ls->items[ls->len++] = huaT_int(x);
        return;
    }
    hua_pend_push(huaT_int(x));
    hua_list_add_pend(lp);
}
static inline void hua_list_add_f(HuaVal* lp, double x) {
    if (lp->tag == HUA_LIST && lp->as.l->rc == 1 && lp->as.l->len < lp->as.l->cap) {
        HuaList* ls = lp->as.l;
        ls->items[ls->len++] = huaT_float(x);
        return;
    }
    hua_pend_push(huaT_float(x));
    hua_list_add_pend(lp);
}
static inline void hua_list_add_b(HuaVal* lp, bool x) {
    if (lp->tag == HUA_LIST && lp->as.l->rc == 1 && lp->as.l->len < lp->as.l->cap) {
        HuaList* ls = lp->as.l;
        ls->items[ls->len++] = huaT_bool(x);
        return;
    }
    hua_pend_push(huaT_bool(x));
    hua_list_add_pend(lp);
}
HuaVal hua_list_map_ii(HuaVal l, int64_t (*fn)(int64_t));
int64_t hua_list_fold_i(HuaVal l, int64_t start, int64_t (*fn)(int64_t, int64_t));
static inline int64_t hua_list_fold_i_inline(HuaVal l, int64_t acc, int64_t (*ff)(int64_t, int64_t)) {
    if (l.tag != HUA_LIST) return acc;
    HuaList* ls = l.as.l;
    int64_t n = ls->len;
    HuaVal* items = ls->items;
    for (int64_t i = 0; i < n; i++) acc = ff(acc, items[i].as.i);
    return acc;
}
static inline int64_t hua_list_keep_fold_i(HuaVal l, int64_t acc, bool (*kf)(int64_t), int64_t (*ff)(int64_t, int64_t)) {
    if (l.tag != HUA_LIST) return acc;
    HuaList* ls = l.as.l;
    int64_t n = ls->len;
    HuaVal* items = ls->items;
    for (int64_t i = 0; i < n; i++) {
        int64_t x = items[i].as.i;
        if (kf(x)) acc = ff(acc, x);
    }
    return acc;
}
static inline int64_t hua_list_map_fold_i(HuaVal l, int64_t acc, int64_t (*mf)(int64_t), int64_t (*ff)(int64_t, int64_t)) {
    if (l.tag != HUA_LIST) return acc;
    HuaList* ls = l.as.l;
    int64_t n = ls->len;
    HuaVal* items = ls->items;
    for (int64_t i = 0; i < n; i++) acc = ff(acc, mf(items[i].as.i));
    return acc;
}
static inline int64_t hua_list_keep_map_fold_i(HuaVal l, int64_t acc, bool (*kf)(int64_t), int64_t (*mf)(int64_t), int64_t (*ff)(int64_t, int64_t)) {
    if (l.tag != HUA_LIST) return acc;
    HuaList* ls = l.as.l;
    int64_t n = ls->len;
    HuaVal* items = ls->items;
    for (int64_t i = 0; i < n; i++) {
        int64_t x = items[i].as.i;
        if (kf(x)) acc = ff(acc, mf(x));
    }
    return acc;
}
static inline bool hua_list_any_i(HuaVal l, bool (*pf)(int64_t)) {
    if (l.tag != HUA_LIST) return false;
    HuaList* ls = l.as.l;
    int64_t n = ls->len;
    HuaVal* items = ls->items;
    for (int64_t i = 0; i < n; i++) {
        if (pf(items[i].as.i)) return true;
    }
    return false;
}
static inline bool hua_list_all_i(HuaVal l, bool (*pf)(int64_t)) {
    if (l.tag != HUA_LIST) return true;
    HuaList* ls = l.as.l;
    int64_t n = ls->len;
    HuaVal* items = ls->items;
    for (int64_t i = 0; i < n; i++) {
        if (!pf(items[i].as.i)) return false;
    }
    return true;
}
HuaVal hua_list_any_fn(HuaVal l, HuaVal (*fn)(HuaVal));
HuaVal hua_list_all_fn(HuaVal l, HuaVal (*fn)(HuaVal));
HuaVal hua_list_fold_fn(HuaVal l, HuaVal start, HuaVal (*fn)(HuaVal, HuaVal));
/* the same six with a rule value (`_fn` takes the C function of a rule named in the call) */
HuaVal hua_list_sorted_by_rv(HuaVal l, HuaVal f, bool desc);
HuaVal hua_list_map_rv(HuaVal l, HuaVal f);
HuaVal hua_list_keep_rv(HuaVal l, HuaVal f);
HuaVal hua_list_any_rv(HuaVal l, HuaVal f);
HuaVal hua_list_all_rv(HuaVal l, HuaVal f);
HuaVal hua_list_fold_rv(HuaVal l, HuaVal start, HuaVal f);
HuaVal hua_list_fold_ii(HuaVal l, HuaVal start, HuaVal f, int64_t (*fn)(const HuaVal*, int64_t, int64_t));
/* HUA_PART: one piece of a very large written list, set or map (codegen.hua, _eb_lits). Put back together by inlining, the pieces would be the
   one huge function again. (Not `cold`: clang then looks for code to share between all of them, which takes longer than compiling them.) */
#if defined(__GNUC__) || defined(__clang__)
#define HUA_UNUSED __attribute__((unused))
#define HUA_PART static __attribute__((noinline))
#else
#define HUA_UNUSED
#define HUA_PART static __declspec(noinline)
#endif
HuaVal hua_list_reversed(HuaVal l);
HuaVal hua_list_first(HuaVal l);
HuaVal hua_list_last(HuaVal l);
HuaVal hua_list_min(HuaVal l);
HuaVal hua_list_max(HuaVal l);
HuaVal hua_list_sum(HuaVal l);
HuaVal hua_list_unique(HuaVal l);
HuaVal hua_list_concat(HuaVal a, HuaVal b);
void hua_list_extend(HuaVal* l, HuaVal b);
HuaVal hua_any_index_of(HuaVal c, HuaVal x);
int64_t hua_list_count(HuaVal l, HuaVal item);
HuaVal hua_num_min(HuaVal a, HuaVal b);
HuaVal hua_num_max(HuaVal a, HuaVal b);
HuaVal hua_num_pow(HuaVal a, HuaVal b);
HuaVal hua_num_abs(HuaVal a);

HuaVal hua_text_words_of(HuaVal t, HuaVal seps);
HuaVal hua_text_trim_of(HuaVal t, HuaVal chars);
HuaVal hua_text_pad_start(HuaVal t, int64_t width, HuaVal fill);
HuaVal hua_text_pad_end(HuaVal t, int64_t width, HuaVal fill);
HuaVal hua_text_repeat(HuaVal t, int64_t n);
HuaVal hua_hex_encode(HuaVal b);
HuaVal hua_hex_decode(HuaVal t);
HuaVal hua_hex_int(HuaVal t);
HuaVal hua_hex_text(HuaVal n, HuaVal width);
HuaVal hua_path_is_absolute(HuaVal p);
HuaVal hua_path_safe_name(HuaVal t);
HuaVal hua_sys_os(void);
HuaVal hua_proc_open_default(HuaVal cap, HuaVal target);
HuaVal hua_cap_read_at(HuaVal cap, HuaVal path, HuaVal offset, HuaVal max);
HuaVal hua_map_remove(HuaVal* m, HuaVal k);
HuaVal hua_cap_list(HuaVal cap, HuaVal dir);
HuaVal hua_cap_append(HuaVal cap, HuaVal path, HuaVal content);
HuaVal hua_cap_remove(HuaVal cap, HuaVal path);
HuaVal hua_cap_move(HuaVal cap, HuaVal src, HuaVal dst);
HuaVal hua_cap_replace(HuaVal cap, HuaVal src, HuaVal dst);
HuaVal hua_cap_make_dir(HuaVal cap, HuaVal dir);
HuaVal hua_cap_zip_list(HuaVal cap, HuaVal zpath);
HuaVal hua_cap_unzip(HuaVal cap, HuaVal zpath, HuaVal dest);
HuaVal hua_cap_zip(HuaVal cap, HuaVal dest, HuaVal paths);
HuaVal hua_rand_shuffled(HuaVal cap, HuaVal list);
HuaVal hua_sys_model(void);
HuaVal hua_ai_fake(HuaVal replies);
HuaVal hua_ai_ask(HuaVal cap, HuaVal prompt, const char* expect_kind, int64_t nvariants, ...);
HuaVal hua_num_sqrt(HuaVal v);

/* Native UI canvas (GDI on Windows, a software surface shown through X11 or Cocoa elsewhere) */
HuaVal hua_ui_open(HuaVal title, int64_t w, int64_t h);
HuaVal hua_ui_step(int64_t timeout_ms);
void hua_ui_clear(int64_t hex);
void hua_ui_rect(int64_t x, int64_t y, int64_t w, int64_t h, int64_t hex);
void hua_ui_box(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t hex);
void hua_ui_text(int64_t x, int64_t y, int64_t w, int64_t size, int64_t hex, HuaVal txt);
void hua_ui_glyph(int64_t x, int64_t y, int64_t scale, int64_t hex, HuaVal rows);
void hua_ui_line(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t thickness, int64_t hex);
void hua_ui_clip(int64_t x, int64_t y, int64_t w, int64_t h);
void hua_ui_unclip(void);
void hua_ui_outline(int64_t x, int64_t y, int64_t w, int64_t h, int64_t hex);
void hua_ui_blend(int64_t x, int64_t y, int64_t w, int64_t h, int64_t hex, int64_t alpha);
void hua_ui_min_size(int64_t w, int64_t h);
void hua_ui_resizable(void);
void hua_ui_present(void);
HuaVal hua_ui_win_open(HuaVal title, int64_t w, int64_t h);
void hua_ui_win_close(int64_t id);
HuaVal hua_ui_target(int64_t id);
HuaVal hua_ui_copy(HuaVal txt);
HuaVal hua_ui_clip_get(void);
HuaVal hua_ui_text_width(HuaVal txt, int64_t px, bool bold);
HuaVal hua_ui_font_metrics(int64_t px, bool bold);
HuaVal hua_ui_text_fit(HuaVal txt, int64_t px, bool bold, int64_t max_w);
void hua_ui_draw_text(int64_t x, int64_t y, int64_t px, int64_t fg, int64_t bg, bool bold, HuaVal txt);
void hua_ui_draw_image(int64_t x, int64_t y, int64_t w, int64_t h, HuaVal pixels);
HuaVal hua_ui_fake_pixel(int64_t x, int64_t y);
void hua_ui_ime_at(int64_t x, int64_t y, int64_t h);
HuaVal hua_ui_fake_ime(void);
void hua_ui_on_ime_at(HuaVal ui, int64_t x, int64_t y, int64_t h);
HuaVal hua_ui_on_fake_ime(HuaVal ui);
/* the same calls with their ui.Ui value: each ui.fake has its own pixels and windows */
void hua_ui_on_clear(HuaVal ui, int64_t color);
void hua_ui_on_rect(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, int64_t color);
void hua_ui_on_box(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t color);
void hua_ui_on_line(HuaVal ui, int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t t, int64_t color);
void hua_ui_on_clip(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h);
void hua_ui_on_unclip(HuaVal ui);
void hua_ui_on_glyph(HuaVal ui, int64_t x, int64_t y, int64_t scale, int64_t color, HuaVal rows);
void hua_ui_on_draw_text(HuaVal ui, int64_t x, int64_t y, int64_t px, int64_t fg, int64_t bg, bool bold, HuaVal txt);
void hua_ui_on_draw_image(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, HuaVal pixels);
HuaVal hua_ui_on_fake_pixel(HuaVal ui, int64_t x, int64_t y);
void hua_ui_on_outline(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, int64_t color);
void hua_ui_on_blend(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, int64_t color, int64_t alpha);
HuaVal hua_ui_on_win_open(HuaVal ui, HuaVal title, int64_t w, int64_t h);
void hua_ui_on_win_close(HuaVal ui, int64_t id);
void hua_ui_ask_close(bool on);
void hua_ui_close(void);
void hua_ui_on_close(HuaVal ui);
void hua_ui_fake_close(int64_t id);
void hua_ui_on_fake_close(HuaVal ui, int64_t id);
void hua_ui_fake_dpi(int64_t dpi);
HuaVal hua_ui_cursor(HuaVal shape);
HuaVal hua_ui_grab(bool on);
HuaVal hua_ui_relative(bool on);
HuaVal hua_ui_on_grab(HuaVal ui, bool on);
HuaVal hua_ui_on_relative(HuaVal ui, bool on);
HuaVal hua_ui_fake_pointer(void);
HuaVal hua_ui_clip_set_image(int64_t w, int64_t h, HuaVal pixels);
HuaVal hua_ui_clip_get_image(void);
HuaVal hua_ui_clip_image_size(void);
HuaVal hua_ui_clip_set_files(HuaVal paths);
HuaVal hua_ui_clip_get_files(void);
int hua_px_dpi_percent(int dpi);
int hua_px_xft_percent(const char* resources);
void hua_px_rel_push(int win, int dx, int dy, int mods);
#if defined(_WIN32) || defined(HUA_PX_TEST)
uint8_t* hua_px_dib_encode(const uint8_t* rgba, int w, int h, size_t* len);
uint8_t* hua_px_dib_decode(const uint8_t* dib, size_t n, int* w, int* h);
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
uint8_t* hua_px_png_encode(const uint8_t* rgba, int w, int h, size_t* len);
uint8_t* hua_px_png_decode(const uint8_t* png, size_t n, int* w, int* h);
#endif
HuaVal hua_ui_on_target(HuaVal ui, int64_t id);
HuaVal hua_ui_geometry(void);
HuaVal hua_ui_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized);
HuaVal hua_ui_screens(void);
HuaVal hua_ui_fit(int64_t x, int64_t y, int64_t w, int64_t h);
void hua_ui_fake(HuaVal screens);
HuaVal hua_sys_ui(void);
HuaVal hua_ui_fake_cap(HuaVal screens);
void hua_ui_fake_event(HuaVal ev);
typedef struct { int64_t last_ms; int lx, ly, lkind; int pend, px, py, pkind; } PxMove;
/* double-click detection (P3-20b): the last left press, and whether it can still start a double */
typedef struct { int64_t t; int x, y, armed; } PxClick;
int hua_px_dclick_note(PxClick* c, int x, int y, int64_t now_ms, int max_ms, int max_dx, int max_dy);
void hua_px_dclick_reset(PxClick* c);
/* modifier keys of an event (1 shift, 2 ctrl, 4 alt): stamped when it is queued, current after it is popped */
void hua_px_event_push_m(const char* ev, int mods);
/* queue ev, first dropping every pending event that starts with prefix (the newest wins; order of the rest is kept) */
void hua_px_event_put_latest(const char* prefix, const char* ev, int mods);
/* the window rectangle after dragging an edge by (dx, dy): hit is the WM_NCHITTEST code 10..17, out is l, t, r, b */
void hua_px_size_rect(int hit, int l, int t, int r, int b, int dx, int dy, int minw, int minh, int* out);
int hua_px_last_mods(void);
void hua_px_set_fake_mods(int mods);
int64_t hua_ui_mods(void);
void hua_ui_fake_mods(int64_t mods);
void hua_ui_control(HuaVal role, HuaVal name, HuaVal value, HuaVal state, int64_t x, int64_t y, int64_t w, int64_t h);
void hua_ui_controls_done(void);
HuaVal hua_ui_fake_controls(void);
void hua_ui_on_control(HuaVal ui, HuaVal role, HuaVal name, HuaVal value, HuaVal state, int64_t x, int64_t y, int64_t w, int64_t h);
void hua_ui_on_controls_done(HuaVal ui);
HuaVal hua_ui_on_fake_controls(HuaVal ui);
int hua_px_move_note(PxMove* m, int x, int y, int down, int64_t now_ms, char* out, size_t cap);
int hua_px_move_flush(PxMove* m, int64_t now_ms, int force, char* out, size_t cap);
void hua_px_move_reset(PxMove* m);
void hua_px_event_push(const char* ev);
int hua_px_event_pop(char* out, size_t cap);
int64_t hua_px_event_count(void);
#if defined(_WIN32) || defined(HUA_PX_TEST)
int hua_px_drops_push(int win, char* list, int mods);
#endif
int hua_px_hit_test(int64_t x, int64_t y, int64_t left, int64_t top, int64_t right, int64_t bottom, int64_t border, int maximized);
void hua_px_fit_rect(int64_t r[4], const int64_t* screens, int64_t nints);

/* Environment, stdin, proc, http, and regex */
HuaVal hua_sys_env(HuaVal name);
HuaVal hua_sys_vars(void);
HuaVal hua_env_fake(HuaVal vars);
HuaVal hua_sys_secrets(void);
HuaVal hua_keyring_fake(void);
HuaVal hua_sys_sound(HuaCapKind kind);
HuaVal hua_sound_fake(HuaCapKind kind);
HuaVal hua_env_get(HuaVal cap, HuaVal name);
HuaVal hua_sys_admin(void);
HuaVal hua_admin_fake(HuaVal is_admin, HuaVal codes);
HuaVal hua_admin_is_admin(HuaVal cap);
HuaVal hua_admin_run_elevated(HuaVal cap, HuaVal exe, HuaVal args);
HuaVal hua_sys_app_dir(void);
void hua_sys_exit(HuaVal code);
void hua_px_dirname(const char* path, char* out, size_t cap);
HuaVal hua_sys_read_line(void);
HuaVal hua_sys_stdin_bytes(void);
HuaVal hua_sys_stdin_read(int64_t n);
void hua_cap_out_write_bytes(HuaVal cap, HuaVal b);
HuaVal hua_cap_written(HuaVal cap);
HuaVal hua_sys_http(void);
HuaVal hua_http_fake(HuaVal routes);
HuaVal hua_http_fake_statuses(HuaVal routes, HuaVal statuses);
HuaVal hua_http_fake_headers(HuaVal routes, HuaVal statuses, HuaVal headers);
HuaVal hua_http_no_redirects(HuaVal cap);
HuaVal hua_http_with_max_bytes(HuaVal cap, HuaVal n);
HuaVal hua_http_reply_header(HuaVal resp, HuaVal name);
HuaVal hua_http_get(HuaVal cap, HuaVal url);
HuaVal hua_http_post(HuaVal cap, HuaVal url, HuaVal body, HuaVal content_type);
HuaVal hua_http_request(HuaVal cap, HuaVal method, HuaVal url, HuaVal body, HuaVal headers);
HuaVal hua_http_stream(HuaVal cap, HuaVal method, HuaVal url, HuaVal body, HuaVal headers);
HuaVal hua_http_read(HuaVal cap, HuaVal id);
HuaVal hua_http_read_bytes(HuaVal cap, HuaVal id, HuaVal max, HuaVal ms);
HuaVal hua_http_state(HuaVal cap, HuaVal id);
HuaVal hua_http_status(HuaVal cap, HuaVal id);
HuaVal hua_http_header(HuaVal cap, HuaVal id, HuaVal name);
HuaVal hua_http_close(HuaVal cap, HuaVal id);
HuaVal hua_sys_proc(void);
HuaVal hua_proc_fake(HuaVal cmds);
HuaVal hua_proc_with_env(HuaVal cap, HuaVal over);
HuaVal hua_proc_env(HuaVal cap);
HuaVal hua_proc_fake_codes(HuaVal cmds, HuaVal codes);
HuaVal hua_sys_dialogs(void);
HuaVal hua_dialogs_fake(HuaVal routes);
HuaVal hua_dialogs_open_file(HuaVal cap, HuaVal title, HuaVal exts);
HuaVal hua_dialogs_open_files(HuaVal cap, HuaVal title, HuaVal exts);
HuaVal hua_dialogs_save_file(HuaVal cap, HuaVal title, HuaVal deflt, HuaVal exts);
HuaVal hua_dialogs_pick_folder(HuaVal cap, HuaVal title);
HuaVal hua_dialogs_available(HuaVal cap);
HuaVal hua_sys_jobs(void);
HuaVal hua_jobs_fake(HuaVal routes);
HuaVal hua_jobs_copy(HuaVal cap, HuaVal src, HuaVal dst);
HuaVal hua_jobs_read(HuaVal cap, HuaVal id);
HuaVal hua_jobs_state(HuaVal cap, HuaVal id);
HuaVal hua_jobs_cancel(HuaVal cap, HuaVal id);
HuaVal hua_jobs_close(HuaVal cap, HuaVal id);
void hua_clock_sleep(HuaVal cap, int64_t ms);
void hua_ui_tick(int64_t ms);
int hua_ui_tick_poll(int64_t now_ms, int ring_empty);
HuaVal hua_proc_run(HuaVal cap, HuaVal cmd);
HuaVal hua_proc_start(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd);
HuaVal hua_sys_events(void);
HuaVal hua_event_fake(HuaVal clock);
HuaVal hua_event_next(HuaVal cap, HuaVal ms);
HuaVal hua_event_timer(HuaVal cap, HuaVal ms);
HuaVal hua_event_watch_net(HuaVal cap, HuaVal net, HuaVal id);
HuaVal hua_event_watch_proc(HuaVal cap, HuaVal runner, HuaVal id);
HuaVal hua_event_watch_signal(HuaVal cap, HuaVal watch);
HuaVal hua_event_watch_ui(HuaVal cap, HuaVal ui);
HuaVal hua_event_watch(HuaVal cap, HuaVal id);
HuaVal hua_event_timer_once(HuaVal cap, HuaVal ms);
HuaVal hua_event_cancel(HuaVal cap, HuaVal id);
HuaVal hua_event_unwatch_net(HuaVal cap, HuaVal net, HuaVal id);
HuaVal hua_event_unwatch_proc(HuaVal cap, HuaVal runner, HuaVal id);
HuaVal hua_event_unwatch(HuaVal cap, HuaVal id);
HuaVal hua_event_fake_source(HuaVal cap);
HuaVal hua_event_fake_post(HuaVal cap, HuaVal id, HuaVal n);
HuaVal hua_event_fake_post_in(HuaVal cap, HuaVal id, HuaVal n, HuaVal ms);
HuaVal hua_proc_poll(HuaVal cap, HuaVal id);
HuaVal hua_proc_read_bytes(HuaVal cap, HuaVal id, HuaVal max, HuaVal ms);
HuaVal hua_proc_read_line(HuaVal cap, HuaVal id);
HuaVal hua_proc_wait(HuaVal cap, HuaVal id);
HuaVal hua_proc_state(HuaVal cap, HuaVal id);
HuaVal hua_proc_kill(HuaVal cap, HuaVal id);
HuaVal hua_proc_ask_stop(HuaVal cap, HuaVal id, HuaVal reason);
HuaVal hua_proc_close(HuaVal cap, HuaVal id);
HuaVal hua_proc_start_rw(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd);
HuaVal hua_proc_start_detached(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd);
HuaVal hua_proc_adopt(HuaVal cap, HuaVal token);
HuaVal hua_proc_write(HuaVal cap, HuaVal id, HuaVal data);
HuaVal hua_proc_close_input(HuaVal cap, HuaVal id);
HuaVal hua_sys_signals(void);
HuaVal hua_signal_fake(void);
HuaVal hua_signal_requested(HuaVal cap);
HuaVal hua_signal_reason(HuaVal cap);
HuaVal hua_signal_wait(HuaVal cap, HuaVal ms);
HuaVal hua_signal_trigger(HuaVal cap, HuaVal name);
HuaVal hua_signal_catch(HuaVal cap, HuaVal name);
HuaVal hua_cap_open(HuaVal cap, HuaVal path);
HuaVal hua_cap_read_chunk(HuaVal cap, HuaVal id, HuaVal max);
HuaVal hua_cap_read_line(HuaVal cap, HuaVal id);
HuaVal hua_cap_open_write(HuaVal cap, HuaVal path);
HuaVal hua_cap_open_update(HuaVal cap, HuaVal path);
HuaVal hua_cap_write_chunk(HuaVal cap, HuaVal id, HuaVal data);
HuaVal hua_cap_seek(HuaVal cap, HuaVal id, HuaVal pos);
HuaVal hua_cap_read_into(HuaVal cap, HuaVal id, HuaVal buf, HuaVal at, HuaVal max);
HuaVal hua_cap_write_from(HuaVal cap, HuaVal id, HuaVal buf, HuaVal at, HuaVal count);
HuaVal hua_cap_seek_end(HuaVal cap, HuaVal id);
HuaVal hua_cap_pos(HuaVal cap, HuaVal id);
HuaVal hua_cap_close_file(HuaVal cap, HuaVal id);
HuaVal hua_sys_net(void);
HuaVal hua_sys_local(void);
HuaVal hua_local_fake(void);
HuaVal hua_local_listen(HuaVal cap, HuaVal name);
HuaVal hua_local_connect(HuaVal cap, HuaVal name, HuaVal timeout);
HuaVal hua_local_accept(HuaVal cap, HuaVal id, HuaVal timeout);
HuaVal hua_local_read(HuaVal cap, HuaVal id, HuaVal max, HuaVal timeout);
HuaVal hua_local_write(HuaVal cap, HuaVal id, HuaVal data);
HuaVal hua_local_write_some(HuaVal cap, HuaVal id, HuaVal data, HuaVal timeout);
HuaVal hua_local_wait(HuaVal cap, HuaVal ids, HuaVal timeout);
HuaVal hua_net_fake(void);
HuaVal hua_net_listen(HuaVal cap, HuaVal addr);
HuaVal hua_net_local_port(HuaVal cap, HuaVal id);
HuaVal hua_net_share(HuaVal cap, HuaVal id);
HuaVal hua_net_peer(HuaVal cap, HuaVal id);
HuaVal hua_net_close(HuaVal cap, HuaVal id);
HuaVal hua_net_accept(HuaVal cap, HuaVal id, HuaVal timeout);
HuaVal hua_net_connect(HuaVal cap, HuaVal addr, HuaVal timeout);
HuaVal hua_net_read(HuaVal cap, HuaVal id, HuaVal max, HuaVal timeout);
HuaVal hua_net_write(HuaVal cap, HuaVal id, HuaVal data);
HuaVal hua_net_write_some(HuaVal cap, HuaVal id, HuaVal data, HuaVal timeout);
HuaVal hua_net_connect_start(HuaVal cap, HuaVal addr);
HuaVal hua_net_connect_poll(HuaVal cap, HuaVal id, HuaVal timeout);
HuaVal hua_http_with_timeout(HuaVal cap, HuaVal ms);
HuaVal hua_net_wait(HuaVal cap, HuaVal ids, HuaVal timeout);
HuaVal hua_net_udp_bind(HuaVal cap, HuaVal addr);
HuaVal hua_net_udp_send(HuaVal cap, HuaVal id, HuaVal addr, HuaVal data);
HuaVal hua_net_udp_recv(HuaVal cap, HuaVal id, HuaVal max, HuaVal timeout);
HuaVal hua_net_udp_bind_shared(HuaVal cap, HuaVal addr);
HuaVal hua_net_close_write(HuaVal cap, HuaVal id);
HuaVal hua_net_set_option(HuaVal cap, HuaVal id, HuaVal name, HuaVal value);
HuaVal hua_net_join_group(HuaVal cap, HuaVal id, HuaVal group, HuaVal iface);
HuaVal hua_net_leave_group(HuaVal cap, HuaVal id, HuaVal group, HuaVal iface);
HuaVal hua_net_multicast_via(HuaVal cap, HuaVal id, HuaVal iface);
HuaVal hua_cap_append_text(HuaVal cap, HuaVal path, HuaVal content);
int hua_px_enter_event(int shift, int ctrl, char* out, size_t cap);
int hua_px_key_event(const char* name, int mods, int typed, char* out, size_t cap);
int hua_px_key_down(int win, int code, const char* name, int mods, int typed);
void hua_px_key_up(int win, int code, int mods);
void hua_px_keys_release(int win, int mods);
void hua_px_keys_forget(int win);
int hua_px_key_refused(const char* ev, int mods, char* why, size_t cap);
HuaVal hua_proc_run_args(HuaVal cap, HuaVal exe, HuaVal args, HuaVal timeout_ms);
HuaVal hua_regex_matches(HuaVal pat, HuaVal txt);
HuaVal hua_regex_find(HuaVal pat, HuaVal txt);
HuaVal hua_regex_find_all(HuaVal pat, HuaVal txt);
HuaVal hua_regex_replace(HuaVal pat, HuaVal txt, HuaVal repl);
HuaVal hua_hash_sha1(HuaVal txt);
HuaVal hua_hash_sha256(HuaVal txt);
HuaVal hua_hash_sha384(HuaVal txt);
HuaVal hua_hash_sha512(HuaVal txt);
HuaVal hua_hash_sha1_raw(HuaVal txt);
HuaVal hua_hash_sha256_raw(HuaVal txt);
HuaVal hua_hash_sha384_raw(HuaVal txt);
HuaVal hua_hash_sha512_raw(HuaVal txt);
HuaVal hua_hash_hmac_sha1(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha384(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha512(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha1_raw(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha384_raw(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha512_raw(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha256(HuaVal key, HuaVal msg);
HuaVal hua_hash_hmac_sha256_raw(HuaVal key, HuaVal msg);
HuaVal hua_hash_pbkdf2_sha256(HuaVal password, HuaVal salt, HuaVal rounds, HuaVal len);
HuaVal hua_hash_pbkdf2_sha256_raw(HuaVal password, HuaVal salt, HuaVal rounds, HuaVal len);
HuaVal hua_hash_same(HuaVal a, HuaVal b);
HuaVal hua_hash_start(HuaVal kind);
HuaVal hua_hash_start_hmac(HuaVal kind, HuaVal key);
HuaVal hua_hash_add(HuaVal state, HuaVal data);
HuaVal hua_hash_done(HuaVal state);
HuaVal hua_hash_done_raw(HuaVal state);
HuaVal hua_list_as_text(HuaVal list);
HuaVal hua_base64_encode(HuaVal txt);
HuaVal hua_base64_decode(HuaVal txt);
HuaVal hua_base64_decode_bytes(HuaVal txt);
HuaVal hua_gzip_pack(HuaVal b);
HuaVal hua_gzip_unpack(HuaVal b, HuaVal max);
HuaVal hua_gzip_pack_deflate(HuaVal b);
HuaVal hua_gzip_unpack_deflate(HuaVal b, HuaVal max);
HuaVal hua_gzip_pack_zlib(HuaVal b);
HuaVal hua_gzip_unpack_zlib(HuaVal b, HuaVal max);
HuaVal hua_math_pi(void);
HuaVal hua_math_e(void);
HuaVal hua_math_sqrt(HuaVal x);
HuaVal hua_math_exp(HuaVal x);
HuaVal hua_math_log(HuaVal x);
HuaVal hua_math_log10(HuaVal x);
HuaVal hua_math_log2(HuaVal x);
HuaVal hua_math_sin(HuaVal x);
HuaVal hua_math_cos(HuaVal x);
HuaVal hua_math_tan(HuaVal x);
HuaVal hua_math_asin(HuaVal x);
HuaVal hua_math_acos(HuaVal x);
HuaVal hua_math_atan(HuaVal x);
HuaVal hua_math_floor(HuaVal x);
HuaVal hua_math_ceil(HuaVal x);
HuaVal hua_math_round(HuaVal x);
HuaVal hua_math_abs(HuaVal x);
HuaVal hua_math_abs_int(HuaVal x);
HuaVal hua_math_pow(HuaVal x, HuaVal y);
HuaVal hua_math_atan2(HuaVal x, HuaVal y);
HuaVal hua_math_min_f(HuaVal x, HuaVal y);
HuaVal hua_math_max_f(HuaVal x, HuaVal y);
HuaVal hua_math_min_i(HuaVal x, HuaVal y);
HuaVal hua_math_max_i(HuaVal x, HuaVal y);
HuaVal hua_math_clamp_f(HuaVal x, HuaVal lo, HuaVal hi);
HuaVal hua_math_clamp_i(HuaVal x, HuaVal lo, HuaVal hi);
HuaVal hua_bits_and(HuaVal a, HuaVal b);
HuaVal hua_bits_or(HuaVal a, HuaVal b);
HuaVal hua_bits_xor(HuaVal a, HuaVal b);
HuaVal hua_bits_not(HuaVal a);
HuaVal hua_bits_shl(HuaVal a, HuaVal n);
HuaVal hua_bits_shr(HuaVal a, HuaVal n);
HuaVal hua_bits_add(HuaVal a, HuaVal b);
HuaVal hua_bits_sub(HuaVal a, HuaVal b);
HuaVal hua_bits_mul(HuaVal a, HuaVal b);
HuaVal hua_bits_u_less(HuaVal a, HuaVal b);
HuaVal hua_bits_u_div(HuaVal a, HuaVal b);
HuaVal hua_bits_u_rem(HuaVal a, HuaVal b);
HuaVal hua_bits_u_text(HuaVal a);
HuaVal hua_bits_u_int(HuaVal digits);
HuaVal hua_bits_from_float(HuaVal x);
HuaVal hua_bits_to_float(HuaVal n);

/* Bytes */
HuaVal hua_bytes_n(const void* p, size_t n);
HuaVal hua_bytes_of_text(HuaVal t);
HuaVal hua_bytes_of_list(HuaVal l);
HuaVal hua_bytes_make(HuaVal v);
HuaVal hua_bytes_as_text(HuaVal b);
HuaVal hua_bytes_to_list(HuaVal b);
HuaVal hua_bytes_concat(HuaVal a, HuaVal b);
HuaVal hua_bytes_join(HuaVal l, HuaVal sep);
HuaVal hua_bytes_at(HuaVal b, int64_t i);
HuaVal hua_bytes_get(HuaVal b, int64_t i);
HuaVal hua_bytes_slice(HuaVal b, int64_t a, int64_t end);
HuaVal hua_want_bytes(HuaVal v);
HuaVal hua_regex_split(HuaVal pat, HuaVal txt);


/* Native plugin glue (finish plan D1): the generated wrapper of each `native rule` calls these. See hua_plugin.h. */
#ifndef HP_ABI
#define HP_ABI 2
#endif
#include "hua_plugin.h"
struct HpList { HuaVal v; };
struct HpCall {
    const char* where;          /* "plugin.rule", for messages */
    int failed; int64_t code; char* msg;
    int absent, has_text, has_bytes, bad_text;
    char* data; size_t data_n;  /* the Text or Bytes result, copied */
    HuaVal list;                /* a list result being built (tag HUA_LIST once started) */
    HpPin* pins;                /* the folders held for this call's limited paths */
    int refused;                /* a limited path was given and the plugin never asked for its folder */
    int abi;                    /* 2: set by the generated code of a plugin of ABI version 2 */
    int ui;                     /* its `needs` lists `ui`, so hp_window answers */
    struct HpOwn* own;          /* the sources and queues made in this call */
};
enum { HP_R_NOTHING = 0, HP_R_INT, HP_R_FLOAT, HP_R_BOOL, HP_R_TEXT, HP_R_BYTES, HP_R_LIST_INT, HP_R_LIST_FLOAT, HP_R_LIST_TEXT, HP_R_HANDLE };
void hua_hp_begin(HpCall* c, const char* where);
int64_t hua_hp_int_arg(HuaVal v);
double hua_hp_float_arg(HuaVal v);
int32_t hua_hp_bool_arg(HuaVal v);
const char* hua_hp_text_arg(HuaVal v, int64_t* n);
const uint8_t* hua_hp_bytes_arg(HuaVal v, int64_t* n);
uint8_t* hua_hp_buffer_arg(HuaVal v, int64_t* n);
void* hua_hp_handle_arg(HuaVal v, const char* type_name);
int hua_hp_keyring_arg(HuaVal cap, int fails, HuaVal* fail_out);
int hua_hp_sound_arg(HuaVal cap, HuaCapKind kind, int fails, HuaVal* fail_out);
int hua_hp_path_arg(HuaVal cap, HuaVal rel, int fails, const char** path, int32_t* writable, HuaVal* fail_out);
HuaVal hua_hp_finish(HpCall* c, int32_t rc, int fails, int rkind, int opt, HuaVal scalar, const char* type_name, void (*close_fn)(void*), void* hptr);

/* HTTPS from the core runtime (finish plan G1): the generated main() of a program that holds the `tls` plugin hands over the plugin's own
   sans-I/O engine functions and the bundled trusted roots (a Bytes constant). The runtime never links the TLS library itself. */
typedef struct {
    int32_t (*new_client)(HpCall*, const char*, int64_t, const uint8_t*, int64_t, int32_t, void**);
    int32_t (*feed)(HpCall*, void*, const uint8_t*, int64_t);
    int32_t (*take)(HpCall*, void*);
    int32_t (*step)(HpCall*, void*, int64_t*);
    int32_t (*send)(HpCall*, void*, const uint8_t*, int64_t, int64_t*);
    int32_t (*recv)(HpCall*, void*, int64_t);
    int32_t (*state)(HpCall*, void*, int64_t*);
    int32_t (*shutdown)(HpCall*, void*);
    void (*close)(void*);
} HuaTlsFns;
void hua_http_tls_install(const HuaTlsFns* f, const HuaVal* roots);

/* Test harness */
void hua_test_assert(bool ok, const char* label);
void hua_test_assert_eq(HuaVal got, HuaVal want, const char* label);
int hua_test_summary(void);

#endif
