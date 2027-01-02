/* fake_libsecret.c: a stand-in for libsecret-1.so.0, for run.sh on a system without one. It has the functions the shim loads, with
   libsecret's signatures, and keeps items in memory. STUB says how it behaves: ok, locked (items are there but stay locked),
   lockederr (the same, reported as an error), noservice (every call fails as when no service answers), long (the same, with a long
   translated message: STUB_MSG). It frees what it is told
   to free and nothing else, so a leak checker sees a shim that forgets one. It does not prove that the real library agrees. */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { uint32_t domain; int code; char* message; } GErr;
typedef struct { char* p; size_t n; } Value;
typedef struct Item { struct Item* next; char* s; char* a; char* p; size_t n; } Item;
static Item* first = NULL;

static int is(const char* m) { const char* e = getenv("STUB"); return !strcmp(e ? e : "ok", m); }
static int failed(GErr** e) {
    if (!is("noservice") && !is("lockederr") && !is("long")) return 0;
    *e = malloc(sizeof(GErr));
    (*e)->domain = is("lockederr") ? 42 : 7; (*e)->code = 2;
    (*e)->message = strdup(is("long") ? getenv("STUB_MSG") : is("noservice") ? "The name org.freedesktop.secrets was not provided by any .service files" : "locked");
    return 1;
}
static Item** find(va_list v) {
    const char *s, *a; Item** p = &first;
    if (strcmp(va_arg(v, const char*), "service")) abort();
    s = va_arg(v, const char*);
    if (strcmp(va_arg(v, const char*), "account")) abort();
    a = va_arg(v, const char*);
    if (va_arg(v, const char*)) abort();
    if (strncmp(s, "hooah:hooah-test-", 17)) abort();
    while (*p && (strcmp((*p)->s, s) || strcmp((*p)->a, a))) p = &(*p)->next;
    if (!*p) { *p = calloc(1, sizeof(Item)); (*p)->s = strdup(s); (*p)->a = strdup(a); }   /* an item without p is not stored */
    return p;
}
static void drop(Item** p) { Item* it = *p; *p = it->next; free(it->s); free(it->a); free(it->p); free(it); }
void* secret_value_new(const char* p, ptrdiff_t n, const char* type) {
    Value* v = malloc(sizeof *v); (void)type;
    v->p = malloc((size_t)n + 1); memcpy(v->p, p, (size_t)n); v->n = (size_t)n; return v;
}
const char* secret_value_get(void* v, size_t* n) { *n = ((Value*)v)->n; return ((Value*)v)->p; }
void secret_value_unref(void* v) { free(((Value*)v)->p); free(v); }
int secret_password_store_binary_sync(const void* schema, const char* coll, const char* label, void* v, void* cancel, GErr** e, ...) {
    va_list l; Item** p; (void)coll; (void)label; (void)cancel;
    if (strcmp(*(const char* const*)schema, "org.hooah.Secret")) abort();
    if (failed(e)) return 0;
    if (is("locked")) return 0;
    va_start(l, e); p = find(l); va_end(l);
    free((*p)->p); (*p)->p = malloc(((Value*)v)->n + 1); (*p)->n = ((Value*)v)->n; memcpy((*p)->p, ((Value*)v)->p, (*p)->n);
    return 1;
}
void* secret_password_lookup_binary_sync(const void* schema, void* cancel, GErr** e, ...) {
    va_list l; Item** p; void* v = NULL; (void)schema; (void)cancel;
    if (failed(e) || is("locked")) return NULL;
    va_start(l, e); p = find(l); va_end(l);
    if ((*p)->p) v = secret_value_new((*p)->p, (ptrdiff_t)(*p)->n, ""); else drop(p);
    return v;
}
int secret_password_clear_sync(const void* schema, void* cancel, GErr** e, ...) {
    va_list l; Item** p; int was; (void)schema; (void)cancel;
    if (failed(e) || is("locked")) return 0;
    va_start(l, e); p = find(l); va_end(l);
    was = (*p)->p != NULL; drop(p);
    return was;
}
void* secret_password_search_sync(const void* schema, int flags, void* cancel, GErr** e, ...) {
    (void)schema; (void)flags; (void)cancel;
    if (failed(e)) return NULL;
    return is("locked") ? malloc(8) : NULL;
}
uint32_t secret_error_get_quark(void) { return 42; }
void g_error_free(GErr* e) { free(e->message); free(e); }
void g_object_unref(void* p) { (void)p; }
void g_list_free_full(void* list, void (*f)(void*)) { f(list); free(list); }
