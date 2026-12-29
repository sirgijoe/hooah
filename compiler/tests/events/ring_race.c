/* The event ring and the held keys under two threads, for the thread sanitizer: on Windows a thread of the runtime fills them and the program
   empties them. Linux has no such thread, so this plays it, with the same calls under the same lock. Built by run.sh with -DHUA_PX_THREAD_TEST. */
#include "../../runtime/hua_rt.c"
#define N 200000
static void* fill(void* x) {
    (void)x;
    for (int i = 0; i < N; i++) {
        char b[40];
        while (hua_px_event_count() > PX_EV_SLOTS - 40) sched_yield();
        snprintf(b, sizeof b, "text:%d", i);
        hua_px_event_push_m(b, i & 7);
        if (i % 16 == 0) { snprintf(b, sizeof b, "resize:%d,%d", i, i); hua_px_event_put_latest("resize:", b, 0); }
        if (i % 32 == 0) { px_lock(); hua_px_key_down(0, 30, "a", 0, 0); hua_px_key_up(0, 30, 0); hua_px_keys_release(0, 0); px_unlock(); }
    }
    return NULL;
}
int main(void) {
    pthread_mutexattr_t a;
    pthread_t th;
    char ev[PX_EV_LEN];
    int next = 0, bad = 0, last = -1, downs = 0, ups = 0;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_px_cs, &a);
    pthread_create(&th, NULL, fill, NULL);
    while (next < N) {
        if (!hua_px_event_pop(ev, sizeof ev)) { sched_yield(); continue; }
        if (!strncmp(ev, "text:", 5)) { if (atoi(ev + 5) != next || hua_px_last_mods() != (next & 7)) bad++; next++; }
        else if (!strncmp(ev, "resize:", 7)) { if (atoi(ev + 7) <= last) bad++; last = atoi(ev + 7); }
        else if (!strcmp(ev, "key:a")) downs++;
        else if (!strcmp(ev, "keyup:a")) ups++;
        else bad++;
        if (next % 1000 == 0) hua_px_keys_forget(5);
    }
    pthread_join(th, NULL);
    while (hua_px_event_pop(ev, sizeof ev)) { downs += !strcmp(ev, "key:a"); ups += !strcmp(ev, "keyup:a"); }
    printf("ring_race: %d events, %d wrong, keys %d/%d\n", next, bad, downs, ups);
    return bad != 0 || downs != N / 32 || ups != downs;
}
