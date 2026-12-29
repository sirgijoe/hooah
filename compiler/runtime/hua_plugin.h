/* hua_plugin.h: the whole C interface of a native Hooah plugin (ABI version 1; version 2 adds the last part). A plugin's shim includes only this file
   and its library's own headers; it never includes hua_rt.h.

   For each `native rule name(params) Result fails NativeError` in the plugin, the shim defines
       int32_t hp_<plugin>_<name>(HpCall* c, <params>, <result>);
   <params> are the Hooah parameters in order, each as:
       Int               int64_t
       Float             double
       Bool              int32_t (0 or 1)
       Text              const char* p, int64_t n       (valid UTF-8, no NUL byte inside; p[n] is also 0)
       Bytes             const uint8_t* p, int64_t n    (any bytes; p may point at a dummy when n is 0)
       Buffer            uint8_t* p, int64_t n          (the program's own bytes, not a copy: read and change them where they are,
                                                         never past p + n; two Buffer parameters may be the same block)
       [Int] [Float] [Text]   const HpList*              (read it with hp_list_*)
       native handle H   void*                          (the pointer the shim gave out when it made the handle)
       fs.Files or fs.Read, then the Text after it    const char* path, int32_t writable
                         (one path the runtime has already made scope-safe; writable is 0 for a read_only folder)
       keyring.Keyring   nothing: the function only runs when the program handed over the real `sys.secrets`
       sound.Out, sound.Mic, sound.Midi   nothing, in the same way: the real `sys.audio`, `sys.mic`, `sys.midi`
   A folder limited by within() or read_only() can have a link swapped into it between the test and the open, so the runtime
   holds the folder and the plugin asks for it: hp_pin_take(c, path). For such a folder `path` is a name that cannot be opened,
   on every system, and the plugin must take the pin. On Windows the held folders cannot be renamed or replaced, so it opens
   hp_pin_path(). On Linux and macOS a folder cannot be locked: it opens every name below hp_pin_dir() from hp_pin_dirfd()
   with openat and O_NOFOLLOW. A plugin that does not take the pin is refused (-4). A path of plain sys.files is the real path
   and hp_pin_take gives NULL for it.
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

/* a path of a limited folder (see above). hp_pin_take gives NULL for a path of sys.files; call it during the rule that got
   the path. The strings live as long as the pin. */
typedef struct HpPin HpPin;
HpPin* hp_pin_take(HpCall* c, const char* path);
const char* hp_pin_path(const HpPin* p);   /* the real path of the file, links resolved */
const char* hp_pin_dir(const HpPin* p);    /* the held folder's real path */
const char* hp_pin_name(const HpPin* p);   /* the name in it ("." when the path is the folder) */
int hp_pin_dirfd(const HpPin* p);          /* Linux and macOS: the held folder's descriptor; Windows: -1 */
void hp_pin_free(HpPin* p);                /* NULL is fine */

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

/* ABI version 2 (`"abi": 2` in plugin.json): events from C, and threads. All of version 1 stays as it is, with one rule changed: with
   `"threads": true` a thread may live between calls, but only as long as the handle that owns it. So:
   - a rule that gives a handle may make sources and queues and start threads. They belong to that handle: hp_<plugin>_<H>_close(h)
     must stop and join every thread of h (and end every system callback) before it returns; then the runtime frees the sources and queues.
     When the rule fails it has stopped its threads itself. A rule that gives no handle must not make a source or a queue (fault R821).
   - a plugin's thread, and a callback on a system thread, may call only hp_queue_read, hp_queue_write and hp_source_post. These never
     wait, allocate or touch a Hooah value. Nothing else of the runtime may be called there.
   - at the program's end (also sys.exit, a fault, and the first stop signal) the runtime closes every open handle, newest first. A close
     that takes over 2 seconds ends the program with one line on stderr. */
#if defined(HP_ABI) && HP_ABI >= 2 && !defined(HUA_PLUGIN_H_2)
#define HUA_PLUGIN_H_2
#ifdef __cplusplus
extern "C" {
#endif
typedef struct HpSource HpSource;   /* something the program can wait for: `ev.watch(id)`, then `event.Plugin(id, count)` */
typedef struct HpQueue HpQueue;     /* a ring of bytes between two threads: one only writes, one only reads */
HpSource* hp_source_new(HpCall* c);                                  /* NULL: out of memory */
int64_t hp_source_id(const HpSource* s);                             /* the id to give the program (a rule with the result Int) */
void hp_source_post(HpSource* s, int64_t n);                         /* n more things have happened; the program gets the sum since its last event */
HpQueue* hp_queue_new(HpCall* c, int64_t bytes);                     /* 1 byte to 1 GB; NULL: out of memory or a size outside that */
int64_t hp_queue_write(HpQueue* q, const void* p, int64_t n);        /* how many bytes went in: fewer than n when it is full. When the size and */
int64_t hp_queue_read(HpQueue* q, void* p, int64_t n);               /* every n are multiples of k (a frame), so is every answer. Same for read. */
/* The program's main window, for a plugin whose `needs` lists `ui`. Fills *w and gives 1; gives 0 when no real window is open (a fake has
   none) or `ui` is not in `needs`. Good until the program closes the window: ask in every call. On Windows the window belongs to another
   thread of the runtime: messages may be sent to it, but its procedure must not be replaced. */
typedef struct { void* window; void* display; } HpWindow;   /* Windows: HWND; Linux: the X11 Window (a number) and the Display*; macOS: NSView* */
int32_t hp_window(HpCall* c, HpWindow* w);
#ifdef __cplusplus
}
#endif
#endif
