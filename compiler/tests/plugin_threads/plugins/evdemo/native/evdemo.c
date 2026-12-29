/* evdemo.c: a plugin of ABI version 2 for the tests: a worker is a thread that lives as long as its handle.
   kinds: 0 posts n times as fast as it can; 1 sends back what it is given, through two queues; 2 posts once after n ms; 3 never stops */
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdint.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HANDLE Thread;
static void nap(int ms) { Sleep((DWORD)ms); }
#else
#include <pthread.h>
#include <unistd.h>
typedef pthread_t Thread;
static void nap(int ms) { usleep((useconds_t)ms * 1000u); }
#endif
#include "hua_plugin.h"

typedef struct { int64_t kind, n; HpSource* src; HpQueue* in; HpQueue* out; HpQueue* stop; Thread th; } Worker;

/* "stop" is a queue too: one byte in it ends the thread, so the test needs no atomics of its own */
static int stopped(Worker* w) { char c; return hp_queue_read(w->stop, &c, 1) == 1; }

static void work(Worker* w) {
    if (w->kind == 0) { for (int64_t i = 0; i < w->n; i++) hp_source_post(w->src, 1); return; }
    if (w->kind == 1) {
        uint8_t buf[700];
        while (!stopped(w)) {
            int64_t got = hp_queue_read(w->in, buf, sizeof buf), at = 0;
            if (got == 0) { nap(0); continue; }
            while (at < got) {
                int64_t put = hp_queue_write(w->out, buf + at, got - at);
                at += put;
                if (put > 0) hp_source_post(w->src, put);
                else if (stopped(w)) return;
                else nap(0);
            }
        }
        return;
    }
    if (w->kind == 2) { nap((int)w->n); hp_source_post(w->src, 1); return; }
    for (;;) nap(50);
}
#ifdef _WIN32
static DWORD WINAPI run(LPVOID p) { work((Worker*)p); return 0; }
static int start(Worker* w) { w->th = CreateThread(NULL, 0, run, w, 0, NULL); return w->th != NULL; }
static void join(Worker* w) { WaitForSingleObject(w->th, INFINITE); CloseHandle(w->th); }
#else
static void* run(void* p) { work((Worker*)p); return NULL; }
static int start(Worker* w) { return pthread_create(&w->th, NULL, run, w) == 0; }
static void join(Worker* w) { pthread_join(w->th, NULL); }
#endif

int32_t hp_evdemo_worker(HpCall* c, int64_t kind, int64_t n, int64_t ring, void** out) {
    Worker* w = (Worker*)calloc(1, sizeof *w);
    if (!w) { hp_fail(c, 2, "out of memory", -1); return 2; }
    w->kind = kind;
    w->n = n;
    w->src = hp_source_new(c);
    w->in = hp_queue_new(c, ring);
    w->out = hp_queue_new(c, ring);
    w->stop = hp_queue_new(c, 1);
    if (!w->src || !w->in || !w->out || !w->stop) { free(w); hp_fail(c, 3, "no source or queue", -1); return 3; }
    if (!start(w)) { free(w); hp_fail(c, 4, "no thread", -1); return 4; }
    *out = w;
    return 0;
}

void hp_evdemo_Worker_close(void* h) {
    Worker* w = (Worker*)h;
    char line[60];
    hp_queue_write(w->stop, "x", 1);
    join(w);
    snprintf(line, sizeof line, "closed %d\n", (int)w->n);
    fputs(line, stderr);
    free(w);
}

int32_t hp_evdemo_source(HpCall* c, void* h, int64_t* out) { (void)c; *out = hp_source_id(((Worker*)h)->src); return 0; }
int32_t hp_evdemo_push(HpCall* c, void* h, const uint8_t* p, int64_t n, int64_t* out) { (void)c; *out = hp_queue_write(((Worker*)h)->in, p, n); return 0; }
int32_t hp_evdemo_take(HpCall* c, void* h, int64_t max) {
    uint8_t buf[4096];
    hp_bytes(c, buf, hp_queue_read(((Worker*)h)->out, buf, max < 4096 ? max : 4096));
    return 0;
}
int32_t hp_evdemo_hold(HpCall* c, void* h) { (void)c; (void)h; return 0; }
int32_t hp_evdemo_no_owner(HpCall* c) { (void)hp_source_new(c); return 0; }
