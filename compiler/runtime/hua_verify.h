/* Checked run mode (HUA_VERIFY=1): the tests that `hua_v` calls in the generated C make. A testing tool for the checker, off by default: only
   C written with HUA_VERIFY=1 includes this file, and hua_rt.c knows nothing of it.

   hua_v(v, type, module, file, line, what, place) returns `v` unchanged. When `v` is not of the type (written as the checker writes it, its
   names those of `module`), the program stops with fault R816, which names the place in the source, the type expected and the value found.
   Where the type has a part the checker does not know (`?`) and a value stands there, one line `unverified: ..` a site goes to stderr.

   Environment, read by the checked program when it runs:
     HUA_VERIFY_REPORT=FILE   do not stop: append each site once to FILE (tab-separated: HOLE, UNKNOWN or LOOSE, file, line, place, what, expected, found)
     HUA_VERIFY_ITEMS=N       how many items of a list or map one test looks at, half from each end (0: all of them). Default 64 where a value goes
                              into a place, 8 where it is read; and after 2000 tests at one place only every 16th looks inside the value, the
                              others test the value itself. Any N turns that off (and is slow). HUA_VERIFY_REPORT also gets one PARTLY line with the number of tests cut short.

   Slower than a normal run, and the C is about twice as long: gcc can run out of memory on the examples of a very large program (HUA_CC=clang does not).

   LOOSE: a call the checker gives the type it has after `?`, while its value is a Result; the value inside is what is tested.

   Not tested: which of two records with the same name (from two modules) a value is; what a rule value takes and returns until it is called.

   Included twice: for the types of the tables, and after the tables for the code. */
#ifndef HUA_VERIFY_H
#define HUA_VERIFY_H
#include "hua_rt.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(_MSC_VER)
#pragma warning(disable : 4996)
#endif
typedef struct { const char* name; const char* ty; } HuaVField;
/* kind 'D' record, 'C' one variant of a choice, 'H' native handle, 'U' module `mod` uses `name` */
typedef struct { char kind; const char* mod; const char* name; const char* variant; int first; int n; } HuaVDecl;
#else

enum { VK_UNKNOWN, VK_ANY, VK_INT, VK_FLOAT, VK_NUM, VK_BOOL, VK_TEXT, VK_BYTES, VK_NOTHING, VK_LIST, VK_SET, VK_MAP, VK_OPT, VK_RES,
       VK_RESANY, VK_JSON, VK_RULE, VK_CELL, VK_BUFFER, VK_PARAM, VK_NAMED, VK_CAP, VK_STD, VK_NONAME };
typedef struct HuaVTy HuaVTy;
struct HuaVTy {
    int k;
    HuaVTy* a;
    HuaVTy* b;
    const char* mod;    /* the module whose names the type uses (VK_NAMED: the module that declares it) */
    char* name;
    int cap;            /* VK_PARAM: which type argument; VK_NAMED: how many there are */
    HuaVTy** args;      /* the type arguments of a generic record, `Box(=Int)` */
};
/* what the type parameters of the record being tested are, and where those types were written: `kids [Tree<T>]` */
typedef struct HuaVEnv { const HuaVTy* of; const struct HuaVEnv* up; } HuaVEnv;
typedef struct { const HuaVEnv* env; bool slot; int64_t items; int64_t budget; bool cut; bool unknown; char want[120]; char found[160]; char path[120]; } HuaVRun;

static HuaVTy* hv_new(int k, const char* mod) {
    HuaVTy* t = (HuaVTy*)calloc(1, sizeof *t);
    if (!t) { fprintf(stderr, "hua_verify: out of memory\n"); exit(1); }
    t->k = k; t->mod = mod;
    return t;
}
static char* hv_dup(const char* s, size_t n) {
    char* r = (char*)malloc(n + 1);
    if (!r) { fprintf(stderr, "hua_verify: out of memory\n"); exit(1); }
    memcpy(r, s, n); r[n] = 0;
    return r;
}
static const struct { const char* name; int cap; } hv_caps[] = {
    {"io.Out", CAP_OUT}, {"fs.Files", CAP_FILES}, {"fs.Read", CAP_FILES}, {"time.Clock", CAP_CLOCK}, {"rand.Source", CAP_RAND}, {"ai.Model", CAP_MODEL},
    {"http.Client", CAP_HTTP}, {"proc.Runner", CAP_PROC}, {"jobs.Runner", CAP_JOBS}, {"dialogs.Picker", CAP_DIALOGS}, {"net.Net", CAP_NET}, {"local.Local", CAP_LOCAL},
    {"signal.Watch", CAP_SIGNAL}, {"event.Loop", CAP_EVENTS}, {"env.Env", CAP_ENV}, {"keyring.Keyring", CAP_KEYRING}, {"sound.Out", CAP_SOUND_OUT}, {"sound.Mic", CAP_SOUND_MIC},
    {"sound.Midi", CAP_SOUND_MIDI}, {"ui.Ui", CAP_UI}, {"admin.Admin", CAP_ADMIN}, {0, 0}};
/* the runtime's own records, and the cases of its error types */
static const char* const hv_std[] = {"time.DateTime", "proc.Result", "fs.Info", "net.Datagram", "http.Response", "json.Error", "csv.Error", "NativeError",
    "fs.Error", "ai.Error", "regex.Error", "http.Error", "net.Error", "gzip.Error", "event.Event", 0};

static bool hv_declares(const char* mod, const char* name) {
    for (const HuaVDecl* d = hua_v_decls; d->kind; d++)
        if (d->kind != 'U' && strcmp(d->mod, mod) == 0 && strcmp(d->name, name) == 0) return true;
    return false;
}
/* a name in a type: of this module, `mod.Name`, of a module this one uses, or the runtime's */
static HuaVTy* hv_name(char* nm, const char* mod) {
    HuaVTy* t = hv_new(VK_NAMED, mod);
    t->name = nm;
    if (hv_declares(mod, nm)) return t;
    char* dot = strchr(nm, '.');
    if (dot) {
        char* m = hv_dup(nm, (size_t)(dot - nm));
        if (hv_declares(m, dot + 1)) { t->mod = m; t->name = dot + 1; return t; }
        free(m);
    }
    for (int i = 0; hv_caps[i].name; i++) if (strcmp(nm, hv_caps[i].name) == 0) { t->k = VK_CAP; t->cap = hv_caps[i].cap; return t; }
    for (int i = 0; hv_std[i]; i++) if (strcmp(nm, hv_std[i]) == 0) { t->k = VK_STD; return t; }
    if (!dot) {
        for (const HuaVDecl* d = hua_v_decls; d->kind; d++)
            if (d->kind == 'U' && strcmp(d->mod, mod) == 0 && hv_declares(d->name, nm)) { t->mod = d->name; return t; }
    }
    t->k = VK_NONAME;
    return t;
}
static HuaVTy* hv_type(const char** p, const char* mod);
/* the arguments of `Box(=Int|<Text>)`, from the `(` on: inside one the marks ? ! [ ] { } and `: ` are written ~ ^ < > / \ ; (not in a deeper bracket) */
static const char* hv_args(HuaVTy* t, const char* s, const char* mod) {
    static const char marks[] = "~^<>/\\";   /* one array: two equal literals need not have one address (MSVC without /O2) */
    size_t n = strlen(s), k = 0;
    char* one = (char*)malloc(2 * n + 1);
    int depth = 1;
    if (!one) { fprintf(stderr, "hua_verify: out of memory\n"); exit(1); }
    for (s += 2; *s && depth > 0; s++) {
        if (*s == '(') depth++; else if (*s == ')') depth--;
        if (depth == 0 || (depth == 1 && *s == '|')) {
            const char* p = one;
            one[k] = 0; k = 0;
            HuaVTy** more = (HuaVTy**)realloc(t->args, (size_t)(t->cap + 1) * sizeof *more);
            if (!more) { fprintf(stderr, "hua_verify: out of memory\n"); exit(1); }
            t->args = more;
            t->args[t->cap++] = hv_type(&p, mod);
            continue;
        }
        const char* at = depth == 1 ? strchr(marks, *s) : NULL;
        if (depth == 1 && *s == ';') { one[k++] = ':'; one[k++] = ' '; }
        else one[k++] = at ? "?![]{}"[at - marks] : *s;
    }
    free(one);
    return s;
}
static HuaVTy* hv_part(const char** p, const char* mod) {
    const char* s = *p;
    HuaVTy* t;
    if (*s == '[') {
        t = hv_new(VK_LIST, mod); s++;
        t->a = hv_type(&s, mod);
        if (*s == ']') s++;
    } else if (*s == '{') {
        t = hv_new(VK_SET, mod); s++;
        t->a = hv_type(&s, mod);
        if (*s == ':') { t->k = VK_MAP; s++; while (*s == ' ') s++; t->b = hv_type(&s, mod); }
        if (*s == '}') s++;
    } else if (*s == '(') { /* `(T!E)?`: an option around a result */
        s++;
        t = hv_type(&s, mod);
        if (*s == ')') s++;
    } else if (strncmp(s, "rule(=", 6) == 0 || strncmp(s, "Cell(=", 6) == 0) {
        int depth = 0;
        t = hv_new(*s == 'C' ? VK_CELL : VK_RULE, mod);
        for (; *s; s++) { if (*s == '(') depth++; else if (*s == ')' && --depth == 0) { s++; break; } }
    } else if (*s == '$') {
        t = hv_new(VK_PARAM, mod); s++;
        while (*s >= '0' && *s <= '9') t->cap = t->cap * 10 + (*s++ - '0');
    } else if (*s == '?') {
        t = hv_new(VK_UNKNOWN, mod); s++;
    } else {
        const char* b = s;
        while ((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '_' || *s == '.' || *s == '~') s++;
        size_t n = (size_t)(s - b);
        if (n == 0) { t = hv_new(VK_UNKNOWN, mod); if (*s && *s != ']' && *s != '}' && *s != ')' && *s != '!' && *s != ':') s++; }
        else {
            static const struct { const char* n; int k; } basic[] = {{"Int", VK_INT}, {"Float", VK_FLOAT}, {"~num", VK_NUM}, {"Bool", VK_BOOL}, {"Text", VK_TEXT},
                {"Bytes", VK_BYTES}, {"Buffer", VK_BUFFER}, {"Nothing", VK_NOTHING}, {"json.Value", VK_JSON}, {"Pass", VK_RESANY}, {"Fail", VK_RESANY}, {0, 0}};
            t = NULL;
            char* nm = hv_dup(b, n);
            if (strcmp(nm, "_") == 0) t = hv_new(VK_UNKNOWN, mod); /* the side of a result nobody has said yet: `Text!_` */
            if (strcmp(nm, "Option") == 0 && *s == '?') { t = hv_new(VK_OPT, mod); t->a = hv_new(VK_UNKNOWN, mod); s++; }
            for (int i = 0; !t && basic[i].n; i++) if (strcmp(nm, basic[i].n) == 0) t = hv_new(basic[i].k, mod);
            if (t) free(nm); else t = hv_name(nm, mod);   /* which keeps nm */
            if (s[0] == '(' && s[1] == '=') s = hv_args(t, s, mod);
        }
    }
    while (*s == '?') { HuaVTy* o = hv_new(VK_OPT, mod); o->a = t; t = o; s++; }
    *p = s;
    return t;
}
static HuaVTy* hv_type(const char** p, const char* mod) {
    HuaVTy* t = hv_part(p, mod);
    if (**p == '!') {
        HuaVTy* r = hv_new(VK_RES, mod);
        (*p)++;
        r->a = t;
        r->b = hv_part(p, mod);
        return r;
    }
    return t;
}
/* one parsed type per type text and module; found by the addresses of the two literals, so a lookup is one step */
#define HV_SLOTS 65536
static struct { const char* ty; const char* mod; HuaVTy* t; } hv_cache[HV_SLOTS];
static HuaVTy* hv_get(const char* ty, const char* mod) {
    static int used = 0;
    size_t h = (((size_t)ty >> 1) * 31 + ((size_t)mod >> 1)) % HV_SLOTS;
    while (hv_cache[h].t) {
        if (hv_cache[h].ty == ty && hv_cache[h].mod == mod) return hv_cache[h].t;
        h = (h + 1) % HV_SLOTS;
    }
    const char* p = ty;
    HuaVTy* t = hv_type(&p, mod);
    if (used < HV_SLOTS / 2) { used++; hv_cache[h].ty = ty; hv_cache[h].mod = mod; hv_cache[h].t = t; }
    return t;
}

static void hv_show_ty(const HuaVTy* t, char* out, size_t cap) {
    char a[100], b[100];
    a[0] = b[0] = 0;
    if (t->a) hv_show_ty(t->a, a, sizeof a);
    if (t->b) hv_show_ty(t->b, b, sizeof b);
    switch (t->k) {
        case VK_UNKNOWN: snprintf(out, cap, "?"); break;
        case VK_INT: snprintf(out, cap, "Int"); break;
        case VK_FLOAT: snprintf(out, cap, "Float"); break;
        case VK_NUM: snprintf(out, cap, "Int or Float"); break;
        case VK_BOOL: snprintf(out, cap, "Bool"); break;
        case VK_TEXT: snprintf(out, cap, "Text"); break;
        case VK_BYTES: snprintf(out, cap, "Bytes"); break;
        case VK_NOTHING: snprintf(out, cap, "Nothing"); break;
        case VK_LIST: snprintf(out, cap, "[%s]", a); break;
        case VK_SET: snprintf(out, cap, "{%s}", a); break;
        case VK_MAP: snprintf(out, cap, "{%s: %s}", a, b); break;
        case VK_OPT: snprintf(out, cap, "%s?", a); break;
        case VK_RES: snprintf(out, cap, "%s fails %s", a, b); break;
        case VK_RESANY: snprintf(out, cap, "a result"); break;
        case VK_JSON: snprintf(out, cap, "json.Value"); break;
        case VK_RULE: snprintf(out, cap, "a rule"); break;
        case VK_CELL: snprintf(out, cap, "a Cell"); break;
        case VK_BUFFER: snprintf(out, cap, "a Buffer"); break;
        case VK_ANY: snprintf(out, cap, "any"); break;
        default: snprintf(out, cap, "%s", t->name ? t->name : "?"); break;
    }
}
static void hv_show_val(HuaVal v, char* out, size_t cap, int depth) {
    char in[80];
    in[0] = 0;
    switch (v.tag) {
        case HUA_NOTHING: snprintf(out, cap, "Nothing"); break;
        case HUA_INT: snprintf(out, cap, "Int %lld", (long long)v.as.i); break;
        case HUA_FLOAT: snprintf(out, cap, "Float %g", v.as.f); break;
        case HUA_BOOL: snprintf(out, cap, "Bool %s", v.as.b ? "true" : "false"); break;
        case HUA_TEXT: {
            size_t n = 0;
            for (const char* s = v.as.t ? v.as.t : ""; *s && n < 24 && n + 1 < sizeof in; s++) in[n++] = (*s >= 32 && *s < 127) ? *s : '.';
            in[n] = 0;
            snprintf(out, cap, "Text \"%s\"", in);
            break;
        }
        case HUA_LIST: snprintf(out, cap, "a list of %lld", (long long)(v.as.l ? v.as.l->len : 0)); break;
        case HUA_MAP: snprintf(out, cap, "a %s of %lld", v.as.m && v.as.m->is_set ? "set" : "map", (long long)(v.as.m ? v.as.m->len : 0)); break;
        case HUA_OPT:
            if (!v.as.opt.has) { snprintf(out, cap, "Absent"); break; }
            if (depth < 3) hv_show_val(*v.as.opt.inner, in, sizeof in, depth + 1);
            snprintf(out, cap, "Hold(%s)", in);
            break;
        case HUA_RES:
            if (depth < 3) hv_show_val(*v.as.res.val, in, sizeof in, depth + 1);
            snprintf(out, cap, "%s(%s)", v.as.res.ok ? "Pass" : "Fail", in);
            break;
        case HUA_DATA: snprintf(out, cap, "record %s", v.as.d && v.as.d->name ? v.as.d->name : "?"); break;
        case HUA_CAP: snprintf(out, cap, "a capability (%s %d)", v.as.cap && v.as.cap->type_name ? v.as.cap->type_name : "kind", v.as.cap ? (int)v.as.cap->kind : 0); break;
        case HUA_BYTES: snprintf(out, cap, "Bytes"); break;
        case HUA_RULE: snprintf(out, cap, "a rule"); break;
        case HUA_CELL: snprintf(out, cap, "a Cell"); break;
        case HUA_BUFFER: snprintf(out, cap, "a Buffer"); break;
        default: snprintf(out, cap, "a value of kind %d", (int)v.tag); break;
    }
}

static bool hv_bad(HuaVRun* r, const HuaVTy* t, HuaVal v) {
    hv_show_ty(t, r->want, sizeof r->want);
    hv_show_val(v, r->found, sizeof r->found, 0);
    return false;
}
static bool hv_test(HuaVRun* r, const HuaVTy* t, HuaVal v);
/* the text of the place is made only when something is wrong: this runs for every item */
static bool hv_at(HuaVRun* r, const HuaVTy* t, HuaVal v, const char* format, long long i) {
    if (hv_test(r, t, v)) return true;
    char where[64], tail[120];
    snprintf(where, sizeof where, format, i);
    snprintf(tail, sizeof tail, "%s", r->path);
    snprintf(r->path, sizeof r->path, "%s%s", where, tail);
    return false;
}
static bool hv_in(HuaVRun* r, const HuaVTy* t, HuaVal v, const char* where) {
    if (hv_test(r, t, v)) return true;
    char tail[120];
    snprintf(tail, sizeof tail, "%s", r->path);
    snprintf(r->path, sizeof r->path, "%s%s", where, tail);
    return false;
}
/* the next index to look at after `i` of `n` items: all of them, or the first and the last `items / 2` */
static int64_t hv_next(HuaVRun* r, int64_t i, int64_t n) {
    i++;
    if (r->items > 0 && n > r->items && i == r->items / 2) { r->cut = true; return n - r->items / 2; }
    return i;
}
static bool hv_test(HuaVRun* r, const HuaVTy* t, HuaVal v) {
    if (r->budget > 0 && --r->budget == 0) { r->cut = true; r->budget = -1; }
    if (r->budget < 0) return true;
    switch (t->k) {
        case VK_UNKNOWN: r->unknown = true; if (!r->found[0]) hv_show_val(v, r->found, sizeof r->found, 0); return true;
        case VK_ANY: return true;
        case VK_INT: return v.tag == HUA_INT || hv_bad(r, t, v);
        case VK_FLOAT: return v.tag == HUA_FLOAT || hv_bad(r, t, v);
        case VK_NUM: return v.tag == HUA_INT || v.tag == HUA_FLOAT || hv_bad(r, t, v);
        case VK_BOOL: return v.tag == HUA_BOOL || hv_bad(r, t, v);
        case VK_TEXT: return v.tag == HUA_TEXT || hv_bad(r, t, v);
        case VK_BYTES: return v.tag == HUA_BYTES || hv_bad(r, t, v);
        case VK_NOTHING: return v.tag == HUA_NOTHING || hv_bad(r, t, v);
        case VK_RULE: return v.tag == HUA_RULE || hv_bad(r, t, v);
        case VK_CELL: return v.tag == HUA_CELL || hv_bad(r, t, v);
        case VK_BUFFER: return v.tag == HUA_BUFFER || hv_bad(r, t, v);
        case VK_RESANY: return v.tag == HUA_RES || hv_bad(r, t, v);
        case VK_CAP: return (v.tag == HUA_CAP && v.as.cap && (int)v.as.cap->kind == t->cap) || hv_bad(r, t, v);
        case VK_LIST:
            if (v.tag != HUA_LIST || !v.as.l) return hv_bad(r, t, v);
            for (int64_t i = 0; i < v.as.l->len; i = hv_next(r, i, v.as.l->len)) {
                if (!hv_at(r, t->a, v.as.l->items[i], "[%lld]", (long long)i)) return false;
            }
            return true;
        case VK_SET:
        case VK_MAP:
            if (v.tag != HUA_MAP || !v.as.m || v.as.m->is_set != (t->k == VK_SET)) return hv_bad(r, t, v);
            for (int64_t i = 0; i < v.as.m->top; i = hv_next(r, i, v.as.m->top)) {
                if (v.as.m->entries[i].key.tag == HUA_NOTHING) continue;   /* a removed entry: no key is Nothing */
                if (!hv_in(r, t->a, v.as.m->entries[i].key, " key")) return false;
                if (t->b && !hv_at(r, t->b, v.as.m->entries[i].val, "[entry %lld]", (long long)i)) return false;
            }
            return true;
        case VK_OPT:
            if (v.tag != HUA_OPT) return hv_bad(r, t, v);
            return !v.as.opt.has || hv_in(r, t->a, *v.as.opt.inner, " in Hold");
        case VK_RES:
            if (v.tag != HUA_RES) return hv_bad(r, t, v);
            return hv_in(r, v.as.res.ok ? t->a : t->b, *v.as.res.val, v.as.res.ok ? " in Pass" : " in Fail");
        case VK_JSON:
            if (v.tag == HUA_LIST && v.as.l) {
                for (int64_t i = 0; i < v.as.l->len; i = hv_next(r, i, v.as.l->len)) if (!hv_in(r, t, v.as.l->items[i], "[json]")) return false;
                return true;
            }
            if (v.tag == HUA_MAP && v.as.m && !v.as.m->is_set) {
                for (int64_t i = 0; i < v.as.m->top; i = hv_next(r, i, v.as.m->top)) if (!hv_in(r, t, v.as.m->entries[i].val, "{json}")) return false;
                return true;
            }
            return v.tag == HUA_NOTHING || v.tag == HUA_INT || v.tag == HUA_FLOAT || v.tag == HUA_BOOL || v.tag == HUA_TEXT || hv_bad(r, t, v);
        case VK_STD: {
            const char* n = v.tag == HUA_DATA && v.as.d ? v.as.d->name : NULL;
            if (!n) return hv_bad(r, t, v);
            if (strcmp(n, t->name) == 0) return true;
            size_t m = (size_t)(strchr(t->name, '.') ? strchr(t->name, '.') - t->name + 1 : 0);
            return (m > 0 && strcmp(t->name + m, "Error") == 0 && strncmp(n, t->name, m) == 0) || hv_bad(r, t, v);
        }
        case VK_PARAM: {
            const HuaVEnv* e = r->env;
            if (!e || t->cap >= e->of->cap) { r->unknown = true; hv_show_val(v, r->found, sizeof r->found, 0); return true; }
            r->env = e->up;
            bool ok = hv_test(r, e->of->args[t->cap], v);
            r->env = e;
            return ok;
        }
        case VK_NONAME: r->unknown = true; hv_show_val(v, r->found, sizeof r->found, 0); return true;
        case VK_NAMED: break;
    }
    for (const HuaVDecl* d = hua_v_decls; d->kind; d++) {
        if (d->kind == 'U' || strcmp(d->mod, t->mod) != 0 || strcmp(d->name, t->name) != 0) continue;
        if (d->kind == 'H') return (v.tag == HUA_CAP && v.as.cap && v.as.cap->kind == CAP_PLUGIN && strcmp(v.as.cap->type_name, d->variant) == 0) || hv_bad(r, t, v);
        if (v.tag != HUA_DATA || !v.as.d) return hv_bad(r, t, v);
        if (strcmp(v.as.d->name, d->variant) != 0) { if (d->kind == 'D') return hv_bad(r, t, v); continue; }
        if (v.as.d->count != d->n) return hv_bad(r, t, v);
        const HuaVEnv in = {t, r->env};
        r->env = &in;
        for (int i = 0; i < d->n; i++) {
            const HuaVField* f = &hua_v_fields[d->first + i];
            if (!hv_test(r, hv_get(f->ty, d->mod), v.as.d->fields[i])) {
                char tail[120];
                snprintf(tail, sizeof tail, "%s", r->path);
                snprintf(r->path, sizeof r->path, ".%s%s", f->name, tail);
                r->env = in.up;
                return false;
            }
        }
        r->env = in.up;
        return true;
    }
    return hv_bad(r, t, v);
}

static int64_t hv_partly = 0;
static FILE* hv_file = NULL;
static void hv_end(void) { if (hv_file) { if (hv_partly) fprintf(hv_file, "PARTLY\t\t\t\t\t\t%lld\n", (long long)hv_partly); fclose(hv_file); } }
/* true the first time a site is reported */
static bool hv_once(const char* kind, const char* file, int line, const char* what, const char* want) {
    static size_t seen[8192];
    size_t h = 5381;
    const char* parts[4];
    parts[0] = kind; parts[1] = file; parts[2] = what; parts[3] = want;
    for (int i = 0; i < 4; i++) for (const char* s = parts[i]; *s; s++) h = h * 33 + (unsigned char)*s;
    h = h * 33 + (size_t)line;
    if (h == 0) h = 1;
    for (size_t i = h % 8192, n = 0; n < 8192; n++, i = (i + 1) % 8192) {
        if (seen[i] == h) return false;
        if (!seen[i]) { seen[i] = h; return true; }
    }
    return false;
}
/* A place that was tested 2000 times: from then on only one test in 16 looks inside the value (false). Two places that share a slot are counted as one. */
static bool hv_seldom(const char* file, int line, const char* what) {
    static uint32_t count[65536];
    size_t h = (((size_t)file >> 1) * 31 + ((size_t)what >> 1)) * 31 + (size_t)line;
    uint32_t* c = &count[(h ^ (h >> 16)) & 65535];
    if (*c < 2000) { ++*c; return false; }
    *c = *c >= 2015 ? 2000 : *c + 1;
    return *c != 2000;
}
/* The checker reads a variable as Int that may hold a Float by now: normal C cuts it to a whole number. Here a whole Float becomes an Int, one with a
   fraction goes to the test as it is, and what the test lets through (report mode) is cut as in normal C. */
static HuaVal hua_v_int(HuaVal v) { return v.tag == HUA_FLOAT ? hua_int((int64_t)v.as.f) : v; }
static HuaVal hua_v_whole(HuaVal v) {
    if (v.tag != HUA_FLOAT || !(v.as.f > -9e18 && v.as.f < 9e18) || (double)(int64_t)v.as.f != v.as.f) return v;
    return hua_v_int(v);
}
static HuaVal hua_v(HuaVal v, const char* ty, const char* mod, const char* file, int line, const char* what, int place) {
    static int64_t items = -2;
    static const char* report = NULL;
    if (items == -2) {
        const char* s = getenv("HUA_VERIFY_ITEMS");
        items = s && *s ? (int64_t)atoll(s) : -1;
        report = getenv("HUA_VERIFY_REPORT");
        if (report && *report) { hv_file = fopen(report, "ab"); atexit(hv_end); }
    }
    if (place == 2 && v.tag != HUA_RES) return v;
    const HuaVTy* t = hv_get(ty, mod);
    const HuaVal all = v;
    if (place == 3) {
        place = 0;
        if (v.tag == HUA_RES && t->k != VK_RES && t->k != VK_RESANY && t->k != VK_UNKNOWN) {
            if (hv_file && hv_once("LOOSE", file, line, what, ty)) fprintf(hv_file, "LOOSE\t%s\t%d\tread\t%s\t%s\ta result\n", file, line, what, ty);
            if (!v.as.res.ok) return all;
            v = *v.as.res.val;
        }
    }
    if ((t->k == VK_INT && v.tag == HUA_INT) || (t->k == VK_TEXT && v.tag == HUA_TEXT) || (t->k == VK_BOOL && v.tag == HUA_BOOL)) return all;
    HuaVRun r;
    r.env = NULL;
    r.slot = place != 0;
    r.items = items >= 0 ? items : (place ? 64 : 8);
    r.budget = items == 0 ? 0 : (place ? 4096 : 64);
    if (items > 0) r.budget = items * 64;
    if (items < 0 && hv_seldom(file, line, what)) r.budget = 2;   /* the value itself, not what it holds */
    r.cut = r.unknown = false;
    r.want[0] = r.found[0] = r.path[0] = 0;
    bool ok = hv_test(&r, t, v);
    if (r.cut) hv_partly++;
    if (ok && !r.unknown) return all;
    const char* kind = place ? "in" : "read";
    if (hv_file) {
        char whole[120];
        hv_show_ty(t, whole, sizeof whole);
        if (hv_once(ok ? "UNKNOWN" : "HOLE", file, line, what, whole)) {
            fprintf(hv_file, "%s\t%s\t%d\t%s\t%s\t%s\t%s%s%s\n", ok ? "UNKNOWN" : "HOLE", file, line, kind, what, whole, r.found, r.path[0] ? " at " : "", r.path);
            fflush(hv_file);
        }
        return all;
    }
    char msg[400];
    if (ok) {
        if (hv_once("UNKNOWN", file, line, what, ty)) fprintf(stderr, "unverified: %s line %d: the checker has no full type for `%s` (%s); found %s\n", file, line, what, ty, r.found);
        return all;
    }
    char whole[120];
    hv_show_ty(t, whole, sizeof whole);
    if (strcmp(whole, r.want) == 0) snprintf(msg, sizeof msg, "%s line %d: `%s`: expected %s, found %s", file, line, what, r.want, r.found);
    else snprintf(msg, sizeof msg, "%s line %d: `%s` is %s: expected %s, found %s at %s", file, line, what, whole, r.want, r.found, r.path);
    hua_fault("R816", msg);
    return all;
}
#endif
