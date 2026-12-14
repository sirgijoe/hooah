/* hua_plugin.h: the whole C interface of a native Hooah plugin (ABI version 1). A plugin's shim includes only this file
   and its library's own headers; it never includes hua_rt.h.

   For each `native rule name(params) Result fails NativeError` in the plugin, the shim defines
       int32_t hp_<plugin>_<name>(HpCall* c, <params>, <result>);
   <params> are the Hooah parameters in order, each as:
       Int               int64_t
       Float             double
       Bool              int32_t (0 or 1)
       Text              const char* p, int64_t n       (valid UTF-8, no NUL byte inside; p[n] is also 0)
       Bytes             const uint8_t* p, int64_t n    (any bytes; p may point at a dummy when n is 0)
       [Int] [Float] [Text]   const HpList*              (read it with hp_list_*)
       native handle H   void*                          (the pointer the shim gave out when it made the handle)
       fs.Files or fs.Read, then the Text after it    const char* path, int32_t writable
                         (one path the runtime has already made scope-safe; writable is 0 for a read_only folder)
   <result> follows the parameters: Nothing: nothing; Int int64_t*; Float double*; Bool int32_t*; native handle H void**;
   Text, Bytes and the three lists have no out parameter: the shim calls hp_text, hp_bytes, hp_push_int/float/text.
   `T?` results call hp_absent(c) for "no value". The shim returns 0 for success. Any other return value is a failure:
   call hp_fail(c, code, msg, n) first (without it the failure is code -1, "plugin failed without a message"). On a failure
   the result is ignored, so the shim frees what it made.
   A handle kind H needs `void hp_<plugin>_H_close(void* h)`: the runtime calls it once, when the last Hooah reference to the
   handle is gone.
   Rules for shims: keep no pointer you were lent past the call; never exit, abort, longjmp, install signal handlers or leave
   threads running after a call returns; export only hp_<plugin>_* symbols (make everything else static). The runtime holds
   the Hooah values; C never frees them. Text and Bytes you give back are copied before the call returns. */
#ifndef HUA_PLUGIN_H
#define HUA_PLUGIN_H
#include <stdint.h>
#include <stddef.h>

#define HP_ABI_VERSION 1

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HpCall HpCall;   /* opaque, valid for one call */
typedef struct HpList HpList;   /* opaque, borrowed for one call */

/* results and failures */
void hp_fail(HpCall* c, int64_t code, const char* msg, int64_t n);   /* msg: n bytes of valid UTF-8 (n < 0: a C string) */
void hp_text(HpCall* c, const char* p, int64_t n);                   /* the Text result (n < 0: a C string) */
void hp_bytes(HpCall* c, const void* p, int64_t n);                  /* the Bytes result */
void hp_absent(HpCall* c);                                           /* the result of a `T?` rule is Absent */
void hp_push_int(HpCall* c, int64_t v);                              /* the next item of a [Int] result */
void hp_push_float(HpCall* c, double v);                             /* ... [Float] */
void hp_push_text(HpCall* c, const char* p, int64_t n);              /* ... [Text] (n < 0: a C string) */

/* reading a list parameter */
int64_t hp_list_len(const HpList* l);
int64_t hp_list_int(const HpList* l, int64_t i);
double hp_list_float(const HpList* l, int64_t i);
const char* hp_list_text(const HpList* l, int64_t i, int64_t* n);

#ifdef __cplusplus
}
#endif
#endif
