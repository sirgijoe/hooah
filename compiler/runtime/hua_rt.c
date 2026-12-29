#define _CRT_SECURE_NO_WARNINGS
#include "hua_rt.h"
#include "hua_math.h"   /* exp, log, sin, ... with the same bits on every system */

#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <signal.h>
/* SHA-256 with the processor's own instructions where it has them (see h_sha256_block). */
#if (defined(_MSC_VER) && defined(_M_X64)) || (defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__)))
#define HUA_SHA_X86 1
#include <immintrin.h>
#if defined(__GNUC__) || defined(__clang__)
#include <cpuid.h>
#define HUA_SHA_TARGET __attribute__((target("sha,sse4.1,ssse3")))
#else
#include <intrin.h>
#define HUA_SHA_TARGET
#endif
#elif defined(__aarch64__) && (defined(__ARM_FEATURE_SHA2) || defined(__ARM_FEATURE_CRYPTO))
#define HUA_SHA_ARM 1
#include <arm_neon.h>
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <io.h>
#include <fcntl.h>
#include <commdlg.h>
#include <shlobj.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")
/* RtlGenRandom: the OS random source on Windows (no extra headers needed) */
BOOLEAN WINAPI SystemFunction036(PVOID RandomBuffer, ULONG RandomBufferLength);
#else
#include <sys/wait.h>
#include <sys/resource.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#include <sys/sysctl.h>   /* the process list, to end a whole tree; when a process started */
#include <sys/event.h>    /* kqueue: the end of a process that is not our child */
#include <sys/acl.h>
#endif
#include <pthread.h>
#include <poll.h>
#ifdef __linux__
#include <sys/ioctl.h>     /* TIOCOUTQ */
#include <sys/syscall.h>   /* renameat2, pidfd_open; macOS (and the zig cc macOS headers) have no such use */
#endif
#endif


#define HUA_MOVED 2   /* set by hua_move / hua_take_field_arg: the callee takes this reference as its own (hua_adopt) */

/* ASCII-only character classes: never locale dependent, never true for bytes >= 0x80 */
static int hua_isspace_a(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int hua_isdigit_a(int c) { return c >= '0' && c <= '9'; }
static int hua_isalpha_a(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int hua_isalnum_a(int c) { return hua_isalpha_a(c) || hua_isdigit_a(c); }
static int hua_isxdigit_a(int c) { return hua_isdigit_a(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int hua_tolower_a(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int hua_toupper_a(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }

#ifdef HUA_OBSERVE
#include "hua_observe.h"
#endif
static int64_t g_live_allocs = 0;
static int64_t g_immortal_allocs = 0;
static int64_t g_fuzz_steps = 0;
static int64_t g_fuzz_calls = 0;   /* rule-call steps among g_fuzz_steps (the rest are loop steps) */
static int64_t g_fuzz_alloc_ops = 0;
static size_t g_fuzz_alloc_bytes = 0;
static HuaVal* g_temps = NULL;
static size_t g_temp_len = 0;
static size_t g_temp_cap = 0;

/* Memory of a faulting example or fuzz case. A caught fault jumps over the drops of every rule it leaves, so what those rules held would
   stay allocated until the end of the run. While a case runs, each program value's block is noted in this set (open addressing, no
   tombstones); after a fault the blocks still in it are freed. Values that outlive a case are immortal and leave the set. The runtime's own
   tables use plain malloc and are never in it. Costs an ordinary run one test of g_case_n per xfree and of g_case_on per xmalloc. */
static void** g_case = NULL;
static size_t g_case_cap = 0, g_case_n = 0;
static bool g_case_on = false;

static size_t case_slot(const void* p) {
    uint64_t h = (uint64_t)(uintptr_t)p >> 4;
    h *= 0x9E3779B97F4A7C15ULL;
    return (size_t)(h >> 32) & (g_case_cap - 1);
}

static void case_put(void* p) {
    size_t i = case_slot(p);
    while (g_case[i]) i = (i + 1) & (g_case_cap - 1);
    g_case[i] = p;
    g_case_n++;
}

static void case_add(void* p) {
    if ((g_case_n + 1) * 2 > g_case_cap) {
        void** old = g_case;
        size_t oc = g_case_cap;
        g_case_cap = oc ? oc * 2 : 1024;
        g_case = (void**)calloc(g_case_cap, sizeof(void*));
        if (!g_case) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
        g_case_n = 0;
        for (size_t i = 0; i < oc; i++) if (old[i]) case_put(old[i]);
        free(old);
    }
    case_put(p);
}

static void case_del(const void* p) {
    size_t m = g_case_cap - 1, i = case_slot(p);
    while (g_case[i] != p) {
        if (!g_case[i]) return;
        i = (i + 1) & m;
    }
    /* move later entries of the same run back over the hole, so a lookup never needs a tombstone */
    for (size_t j = (i + 1) & m; g_case[j]; j = (j + 1) & m) {
        size_t home = case_slot(g_case[j]);
        if (((j - home) & m) >= ((j - i) & m)) { g_case[i] = g_case[j]; i = j; }
    }
    g_case[i] = NULL;
    g_case_n--;
}

/* native handles made in this case: a plugin's own memory is freed by its close function, not by free() */
static HuaCap** g_case_caps = NULL;
static size_t g_case_caps_n = 0, g_case_caps_cap = 0;
static void case_cap(HuaCap* c) {
    if (!g_case_on) return;
    if (g_case_caps_n == g_case_caps_cap) {
        g_case_caps_cap = g_case_caps_cap ? g_case_caps_cap * 2 : 16;
        HuaCap** nc = (HuaCap**)realloc(g_case_caps, g_case_caps_cap * sizeof(HuaCap*));
        if (!nc) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
        g_case_caps = nc;
    }
    g_case_caps[g_case_caps_n++] = c;
}
static void case_cap_gone(const HuaCap* c) {
    for (size_t k = g_case_caps_n; k-- > 0; ) if (g_case_caps[k] == c) { g_case_caps[k] = g_case_caps[--g_case_caps_n]; return; }
}

static void case_begin(void) {
    g_case_caps_n = 0;
    if (g_case_n) memset(g_case, 0, g_case_cap * sizeof(void*));
    g_case_n = 0;
    g_case_on = true;
}

static void* xmalloc(size_t n) {
#ifdef HUA_OBSERVE
    obs_allocations++;
#endif
    if (hua_fuzz_jmp) {
        g_fuzz_alloc_ops++;
        if (n > (16u * 1024u * 1024u) || g_fuzz_alloc_bytes + n > (16u * 1024u * 1024u) || g_fuzz_alloc_ops > 100000) {
            hua_fault("R815", "fuzz memory limit exceeded");
        }
        g_fuzz_alloc_bytes += n;
    }
    void* p = malloc(n ? n : 1);
    if (!p) {
        fprintf(stderr, "fault[R809]: out of memory\n");
        exit(1);
    }
    g_live_allocs++;
    if (g_case_on) case_add(p);
    return p;
}

/* zero-filled; a large block comes from the system as zero pages that take memory only when they are written */
static void* xzalloc(size_t n) {
    if (hua_fuzz_jmp || n < 4096) {   /* the fuzz limits are in xmalloc */
        void* q = xmalloc(n);
        memset(q, 0, n);
        return q;
    }
#ifdef HUA_OBSERVE
    obs_allocations++;
#endif
    void* p = calloc(n, 1);
    if (!p) return NULL;
    g_live_allocs++;
    if (g_case_on) case_add(p);
    return p;
}

static void* xrealloc(void* p, size_t n) {
#ifdef HUA_OBSERVE
    obs_allocations++;
#endif
    if (hua_fuzz_jmp) {
        g_fuzz_alloc_ops++;
        if (n > (16u * 1024u * 1024u) || g_fuzz_alloc_bytes + n > (16u * 1024u * 1024u) || g_fuzz_alloc_ops > 100000) {
            hua_fault("R815", "fuzz memory limit exceeded");
        }
        g_fuzz_alloc_bytes += n;
    }
    bool noted = p ? false : g_case_on;
    if (p && g_case_n) { size_t was = g_case_n; case_del(p); noted = g_case_n < was; }
    void* np = realloc(p, n ? n : 1);
    if (!np) {
        fprintf(stderr, "fault[R809]: out of memory\n");
        exit(1);
    }
    if (!p) g_live_allocs++;
    if (noted) case_add(np);
    return np;
}

static void xfree(void* p) {
    if (!p) return;
    g_live_allocs--;
    if (g_case_n) case_del(p);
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

static void case_forget_texts(void);   /* the cursor cache below may name a freed text */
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

/* The case that began at case_begin faulted: drop its temporaries, then free what the rules it left still held. */
static void hp_handle_close(HuaCap* c);
static void case_free(size_t mark) {
    hua_temp_sweep(mark);
    g_case_on = false;
    for (size_t k = 0; k < g_case_caps_n; k++) {
        HuaCap* c = g_case_caps[k];
        if (c->close_fn && c->ptr) hp_handle_close(c);
    }
    g_case_caps_n = 0;
    for (size_t i = 0; i < g_case_cap; i++) {
        if (!g_case[i]) continue;
        free(g_case[i]);
        g_case[i] = NULL;
        g_live_allocs--;
    }
    g_case_n = 0;
    case_forget_texts();
}

static void copy_stats(void);
void hua_rt_check_leaks(void) {
    hua_rt_jobs_shutdown();
    copy_stats();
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

/* Recursion limit (B2). Every generated rule calls hua_depth_enter(name) first and hua_depth_leave() on every exit, so a rule
   that calls itself without end stops with fault[R815] and a trace of the rules instead of crashing. The count is the same on
   every system; hua_stack_floor is a backstop for rules with very large frames (and for deeply nested data walked by
   eq, ordering, show, json.emit): the lowest stack address that is still safe, set once at start by hua_stack_init. */
int64_t hua_depth = 0;
const char* hua_rule_stack[HUA_MAX_DEPTH];
int32_t hua_rule_line[HUA_MAX_DEPTH + 1];
char* hua_stack_floor = NULL;

static void depth_trace_exit(void);
void hua_depth_fault(void) {
    if (hua_test_jmp) {   /* group 18: inside a `>>` example this ends only the example, as a FAIL line naming it (was: the whole test run stopped) */
        char m[200];
        snprintf(m, sizeof m, "recursion too deep (more than %d nested calls); the rule that calls itself never reaches its base case for this input", HUA_MAX_DEPTH);
        hua_fault("R815", m);
    }
    hua_stack_floor = NULL;   /* the trace below needs a little stack */
    fprintf(stderr, "fault[R815]: recursion too deep (more than %d nested rule calls, or the stack is full)\n", HUA_MAX_DEPTH);
    depth_trace_exit();
}

/* Group 8 (4.8): a rule that ends by calling itself runs as a loop; one that does so more than HUA_MAX_TAIL times in a row
   (a missing or unreachable base case) stops with the same fault code and trace as deep nesting. */
void hua_tail_fault(void) {
    if (hua_test_jmp) {   /* group 18: inside a `>>` example, a FAIL line for this example only */
        char m[200];
        snprintf(m, sizeof m, "recursion too deep (more than %d calls in a row); the rule that calls itself never reaches its base case for this input", HUA_MAX_TAIL);
        hua_fault("R815", m);
    }
    hua_stack_floor = NULL;
    fprintf(stderr, "fault[R815]: recursion too deep (more than %d calls in a row of a rule that ends by calling itself)\n", HUA_MAX_TAIL);
    depth_trace_exit();
}

static void depth_trace_exit(void) {
    int64_t n = hua_depth;
    if (n > HUA_MAX_DEPTH) n = HUA_MAX_DEPTH;
    int groups = 0;
    int64_t i = n - 1;
    while (i >= 0 && groups < 6) {
        int64_t j = i;
        while (j > 0 && hua_rule_stack[j - 1] == hua_rule_stack[i]) j--;
        fprintf(stderr, "  in %s%s", hua_rule_stack[i], "");
        if (i - j + 1 > 1) fprintf(stderr, " (called %lld times in a row)", (long long)(i - j + 1));
        fprintf(stderr, "\n");
        i = j - 1;
        groups++;
    }
    if (i >= 0) fprintf(stderr, "  ... and %lld more calls below\n", (long long)(i + 1));
    exit(1);
}

#define STACK_GUARD() do { char _sg; if (hua_stack_floor && &_sg < hua_stack_floor) hua_depth_fault(); } while (0)

/* The lowest safe stack address, from the stack size this system gave the main thread (256 MiB where the runtime or the
   linker could raise it). One place, three systems; a size it cannot learn leaves the floor off and only the rule count applies. */
static void hua_stack_init(void) {
    char here;
    size_t margin = (size_t)1024 * 1024;
#if defined(_WIN32)
    /* GetCurrentThreadStackLimits (Windows 8 and later) gives the committed-and-reserved range of this thread. */
    ULONG_PTR lo = 0, hi = 0;
    GetCurrentThreadStackLimits(&lo, &hi);
    if (lo && (size_t)(hi - lo) > margin * 2) hua_stack_floor = (char*)lo + margin;
#elif defined(__APPLE__)
    /* UNTESTED-MAC: the main thread's size is what the linker's -stack_size gave it; getrlimit does not report that. */
    pthread_t self = pthread_self();
    char* top = (char*)pthread_get_stackaddr_np(self);
    size_t size = pthread_get_stacksize_np(self);
    if (top && size > margin * 2) hua_stack_floor = top - size + margin;
#else
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl) == 0 && rl.rlim_cur != RLIM_INFINITY && (size_t)rl.rlim_cur > margin * 2)
        hua_stack_floor = &here - (size_t)rl.rlim_cur + margin;
#endif
    (void)here;
}

jmp_buf* hua_fuzz_jmp = NULL;
static char hua_fuzz_err[256] = {0};
static bool g_fuzz_faulted = false;
static int g_fuzz_cases = 0;
static int g_fuzz_fail = 0;
static int g_fuzz_warn = 0;
static clock_t g_fuzz_t0 = 0;
static int g_diff_total = 0;
static int g_diff_changed = 0;
static char g_diff_rule[128] = {0};
static char g_diff_samples[3][384];
static int g_diff_sample_count = 0;

/* Group 14: where a fault happened, read from the rule stack only at fault time (the hot path is unchanged). One frame is
   "pick (line 12)" for a rule of the entry file (the stack holds "entry.pick (line 12)", the rule's own line) and
   "pick (util.hua line 3)" for a rule of module util. At most 5 frames, innermost first, outermost last; a run of the same
   rule (recursion) is one frame "pick (line 12) x40". Writes "in a <- b <- c" into buf, or "" when no rule is running. */
/* `at` is the line the frame was running, 0 to use the line the rule starts on */
static void fault_frame(char* out, size_t cap, const char* nm, int32_t at) {
    const char* dot = strchr(nm, '.');
    const char* sp = strstr(nm, " (line ");
    if (!dot || !sp || dot > sp) { snprintf(out, cap, "%s", nm); return; }
    char line[24];
    if (at > 0) snprintf(line, sizeof line, "%d)", at);
    else snprintf(line, sizeof line, "%s", sp + 7);
    if (strncmp(nm, "entry.", 6) == 0) { snprintf(out, cap, "%.*s (line %s", (int)(sp - nm - 6), nm + 6, line); return; }
    snprintf(out, cap, "%.*s (%.*s.hua line %s", (int)(sp - dot - 1), dot + 1, (int)(dot - nm), nm, line);
}
static void fault_where(char* buf, size_t cap) {
    int64_t n = hua_depth;
    if (n > HUA_MAX_DEPTH) n = HUA_MAX_DEPTH;
    buf[0] = '\0';
    if (n <= 0 || cap < 8) return;
    /* the runs of the same rule, innermost first */
    int64_t starts[6]; int64_t counts[6]; int runs = 0;
    int64_t i = n - 1;
    int64_t total_runs = 0;
    while (i >= 0) {
        int64_t j = i;
        while (j > 0 && hua_rule_stack[j - 1] == hua_rule_stack[i]) j--;
        if (runs < 5) { starts[runs] = i; counts[runs] = i - j + 1; runs++; }
        total_runs++;
        i = j - 1;
    }
    if (total_runs > 5) {   /* keep the 4 innermost and the outermost run */
        int64_t k = 0;
        while (k < n - 1 && hua_rule_stack[k + 1] == hua_rule_stack[0]) k++;
        starts[4] = 0; counts[4] = k + 1;
    }
    size_t len = 0;
    len += (size_t)snprintf(buf + len, cap - len, "in ");
    for (int r = 0; r < runs && len < cap; r++) {
        char fr[200];
        fault_frame(fr, sizeof fr, hua_rule_stack[starts[r]], hua_rule_line[starts[r] + 1]);
        if (r > 0) len += (size_t)snprintf(buf + len, cap - len, "%s", (r == 4 && total_runs > 5) ? " <- ... <- " : " <- ");
        if (len >= cap) break;
        len += (size_t)snprintf(buf + len, cap - len, "%s", fr);
        if (len >= cap) break;
        if (counts[r] > 1) len += (size_t)snprintf(buf + len, cap - len, " x%lld", (long long)counts[r]);
    }
    if (len >= cap) buf[cap - 1] = '\0';
}

/* `hua test` (group 14): while an example runs, a fault ends only that example (a FAIL with the fault text and where it
   happened); the others still run and the summary is printed. Set by hua_test_begin, cleared by hua_test_end. */
jmp_buf* hua_test_jmp = NULL;
/* L1: a fault never runs deferred calls, so under tests and fuzzing, where it does not end the process, the harness closes the files,
   programs, sockets, streams, jobs and windows opened since the example (or fuzz case) began. Defined at the end of this file. */
static void rt_handles_mark(void);
static void rt_handles_close_new(void);
static char hua_test_err[256] = {0};
static char hua_test_loc[640] = {0};

void hua_fault(const char* code, const char* msg) {
    if (hua_fuzz_jmp) {
        g_fuzz_faulted = true;
        snprintf(hua_fuzz_err, sizeof(hua_fuzz_err), "fault[%s]: %s", code, msg);
        longjmp(*hua_fuzz_jmp, 1);
    }
    if (hua_test_jmp) {
        snprintf(hua_test_err, sizeof(hua_test_err), "fault[%s]: %s", code, msg);
        fault_where(hua_test_loc, sizeof hua_test_loc);
        longjmp(*hua_test_jmp, 1);
    }
#ifdef HUA_OBSERVE
    obs_stack();
#endif
    fflush(stdout);
    fprintf(stderr, "fault[%s]: %s\n", code, msg);
    char where[640];
    fault_where(where, sizeof where);
    if (where[0]) fprintf(stderr, "  %s\n", where);
    exit(1);
}

void hua_fuzz_begin(void) {
    g_fuzz_steps = 0;
    g_fuzz_calls = 0;
    g_fuzz_alloc_ops = 0;
    g_fuzz_alloc_bytes = 0;
    g_fuzz_t0 = clock();
    hua_fuzz_err[0] = '\0';
    rt_handles_mark();
}

/* One fuzz case, inputs included (the runs of the new and the old rule of a `patch` share the inputs). */
static size_t g_fuzz_temp0 = 0;
void hua_fuzz_case(void) {
    g_fuzz_temp0 = hua_temp_mark();
    g_fuzz_faulted = false;
    case_begin();
}
void hua_fuzz_case_end(void) {
    if (g_fuzz_faulted) case_free(g_fuzz_temp0);
    else { g_case_on = false; hua_temp_sweep(g_fuzz_temp0); }
}

void hua_fuzz_step(void) {
    if (!hua_fuzz_jmp) return;
    if (++g_fuzz_steps > 200000) {
        /* --allow-slow / HUA_FUZZ_ALLOW_SLOW=1: a limit hit that is mostly rule calls (slow recursion such as naive fib) is only a WARN; a loop stays a FAIL */
        const char* slow = getenv("HUA_FUZZ_ALLOW_SLOW");
        if (slow && slow[0] == '1' && g_fuzz_calls * 2 > g_fuzz_steps)
            hua_fault("R815", "fuzz loop/recursion step limit exceeded (slow recursion, allowed by --allow-slow)");
        hua_fault("R815", "fuzz loop/recursion step limit exceeded");
    }
    if ((g_fuzz_steps & 1023) == 0 && (clock() - g_fuzz_t0) > CLOCKS_PER_SEC) {
        hua_fault("R815", "fuzz per-case time limit exceeded");
    }
}

void hua_fuzz_call(void) {
    if (!hua_fuzz_jmp) return;
    g_fuzz_calls++;
    hua_fuzz_step();
}

void hua_fuzz_pass(void) {
    g_fuzz_cases++;
}

void hua_fuzz_fail(const char* rule_name, const char* input_desc, int is_big_probe) {
    static struct { char key[320]; int count; } seen[64];
    static int seen_len = 0;
    g_fuzz_cases++;
    hua_depth = 0;
    rt_handles_close_new();
    const char* err = hua_fuzz_err[0] ? hua_fuzz_err : "fault";
    int is_mem_budget = (strstr(err, "fuzz memory limit exceeded") != NULL);
    int is_big_step = (is_big_probe && strstr(err, "fault[R815]") != NULL);
    int is_slow_ok = (strstr(err, "allowed by --allow-slow") != NULL);
    /* HUA_FUZZ_SOFT=1 (set by hua.sh / hua.ps1 for `patch` unless --strict): a fault the language allows (an index or a division the rule leaves to its caller) is a WARN; a step-limit or time-limit hit (R815, a loop that does not end) stays a FAIL */
    const char* soft = getenv("HUA_FUZZ_SOFT");
    int is_soft_ok = (soft && soft[0] == '1' && strstr(err, "R815") == NULL);
    int as_warn = (is_mem_budget || is_big_step || is_slow_ok || is_soft_ok) ? 1 : 0;
    if (as_warn) g_fuzz_warn++;
    else g_fuzz_fail++;
    char kbuf[320];
    snprintf(kbuf, sizeof(kbuf), "%s|%s", rule_name, err);
    int idx = -1;
    for (int i = 0; i < seen_len; i++) {
        if (strcmp(seen[i].key, kbuf) == 0) { idx = i; break; }
    }
    if (idx < 0 && seen_len < 64) {
        idx = seen_len++;
        snprintf(seen[idx].key, sizeof(seen[idx].key), "%s", kbuf);
        seen[idx].count = 0;
    }
    int c = (idx >= 0) ? ++seen[idx].count : 1;
    if (c <= 2) {
        printf("%s fuzz %s(%s): %s\n", as_warn ? "WARN" : "FAIL", rule_name, input_desc, err);
    } else if (c == 3) {
        printf("  ... (further identical `%s` notices for `%s` suppressed)\n", err, rule_name);
    }
}

void hua_fuzz_diff_val(const char* rule_name, const char* input_desc, HuaVal old_v, HuaVal new_v) {
    g_diff_total++;
    if (!g_diff_rule[0]) snprintf(g_diff_rule, sizeof(g_diff_rule), "%s", rule_name);
    if (hua_eq(old_v, new_v)) return;
    g_diff_changed++;
    if (g_diff_sample_count < 3) {
        HuaVal ot = hua_to_text(old_v);
        HuaVal nt = hua_to_text(new_v);
        snprintf(g_diff_samples[g_diff_sample_count++], 384,
                 "  changed %s(%s): %.120s -> %.120s",
                 rule_name, input_desc,
                 (ot.tag == HUA_TEXT && ot.as.t) ? ot.as.t : "?",
                 (nt.tag == HUA_TEXT && nt.as.t) ? nt.as.t : "?");
    }
}

void hua_fuzz_diff_old_fault(const char* rule_name, const char* input_desc, HuaVal new_v) {
    g_diff_total++;
    g_diff_changed++;
    hua_depth = 0;
    rt_handles_close_new();
    if (!g_diff_rule[0]) snprintf(g_diff_rule, sizeof(g_diff_rule), "%s", rule_name);
    if (g_diff_sample_count < 3) {
        const char* err = hua_fuzz_err[0] ? hua_fuzz_err : "fault";
        HuaVal nt = hua_to_text(new_v);
        snprintf(g_diff_samples[g_diff_sample_count++], 384,
                 "  changed %s(%s): %.120s -> %.120s",
                 rule_name, input_desc, err,
                 (nt.tag == HUA_TEXT && nt.as.t) ? nt.as.t : "?");
    }
}

/* Runtime tag checks: typed code trusts the kind of every value it holds, but a value that came from untyped JSON
   (json.parse without <T>) can be of any kind. Where such a value reaches a typed operation, the program stops with
   "fault[R813]: expected Int, found Text" instead of reading the wrong member of the value (garbage or a crash). */
static const char* tag_kind_name(HuaVal v) {
    switch (v.tag) {
        case HUA_NOTHING: return "Nothing";
        case HUA_INT: return "Int";
        case HUA_FLOAT: return "Float";
        case HUA_BOOL: return "Bool";
        case HUA_TEXT: return "Text";
        case HUA_LIST: return "a list";
        case HUA_MAP: return "a map";
        case HUA_OPT: return "an option";
        case HUA_RES: return "a result";
        case HUA_DATA: return "a record";
        case HUA_CAP: return "a capability";
        case HUA_BYTES: return "Bytes";
        case HUA_RULE: return "a rule";
        case HUA_CELL: return "a Cell";
        case HUA_BUFFER: return "a Buffer";
    }
    return "a value of another kind";
}

HuaVal hua_rule_val(HuaRuleFn fn, const char* ty) {
    HuaVal v = {0};
    v.tag = HUA_RULE;
    v.as.rule.fn = fn;
    v.as.rule.ty = ty;
    return v;
}
HuaVal hua_closure(HuaRuleFn fn, const char* ty, int64_t n, ...) {
    HuaClo* c = (HuaClo*)xmalloc(sizeof(HuaClo) + (size_t)n * sizeof(HuaVal));
    c->rc = 1;
    c->fn = fn;
    c->n = n;
    va_list ap;
    va_start(ap, n);
    for (int64_t i = 0; i < n; i++) c->caps[i] = hua_own(va_arg(ap, HuaVal));
    va_end(ap);
    HuaVal v = {0};
    v.tag = HUA_RULE;
    v.flags = HUA_CLO;
    v.as.clo.c = c;
    v.as.clo.ty = ty;
    return hua_track(v);
}

HuaVal hua_cell(HuaVal v) {
    HuaCell* c = (HuaCell*)xmalloc(sizeof(HuaCell));
    c->rc = 1;
    c->val = hua_own(v);
    HuaVal r = {0};
    r.tag = HUA_CELL;
    r.as.cell = c;
    return hua_track(r);
}
/* The value counts its own reference: a `.set` in the same statement drops the Cell's one while this one is still read. */
HuaVal hua_cell_get(HuaVal c) {
    HUA_WANT_CELL(c);
    return hua_track(hua_own(c.as.cell->val));
}
HuaVal hua_cell_set(HuaVal c, HuaVal v) {
    HUA_WANT_CELL(c);
    hua_set(&c.as.cell->val, v);
    return hua_nothing();
}

void hua_tag_fault(const char* want, HuaVal got) {
    char msg[160];
    snprintf(msg, sizeof msg, "expected %s, found %s", want, tag_kind_name(got));
    hua_fault("R813", msg);
}

HuaVal hua_want_int(HuaVal v) { if (v.tag != HUA_INT) hua_tag_fault("Int", v); return v; }
HuaVal hua_want_text(HuaVal v) { if (v.tag != HUA_TEXT || !v.as.t) hua_tag_fault("Text", v); return v; }
HuaVal hua_want_bytes(HuaVal v) { if (v.tag != HUA_BYTES || !v.as.y) hua_tag_fault("Bytes", v); return v; }
HuaVal hua_want_bool(HuaVal v) { if (v.tag != HUA_BOOL) hua_tag_fault("Bool", v); return v; }
HuaVal hua_want_list(HuaVal v) { if (v.tag != HUA_LIST || !v.as.l) hua_tag_fault("a list", v); return v; }
HuaVal hua_want_map(HuaVal v) { if (v.tag != HUA_MAP || !v.as.m) hua_tag_fault("a map", v); return v; }
HuaVal hua_want_float(HuaVal v) {   /* an Int is accepted and becomes a Float, as in json.parse<T> */
    if (v.tag == HUA_INT) return hua_float((double)v.as.i);
    if (v.tag != HUA_FLOAT) hua_tag_fault("Float", v);
    return v;
}
/* the list an `each` walks: a number or Bool (an untyped JSON value of the wrong kind) is a fault, not an empty loop */
HuaVal hua_iter_list(HuaVal v) {
    if (v.tag == HUA_INT || v.tag == HUA_FLOAT || v.tag == HUA_BOOL || v.tag == HUA_BYTES || v.tag == HUA_BUFFER) hua_tag_fault("a list, map or Text", v);
    return v;
}
#define NEED_TEXT(v) do { if ((v).tag != HUA_TEXT || !(v).as.t) hua_tag_fault("Text", (v)); } while (0)
#define NEED_LIST(v) do { if ((v).tag != HUA_LIST || !(v).as.l) hua_tag_fault("a list", (v)); } while (0)
/* A map keeps its entries in insertion order in entries[0..top). remove() leaves a tombstone (key flag HUA_TOMB, tag Nothing)
   and clears the hash slot, so it is O(1); anything that walks entries by position calls MAP_FLAT first, which squeezes the
   tombstones out (order kept, O(top), once per batch of removals). Lookups, set and remove never need it. */
#define HUA_TOMB 0x40
static void map_compact(HuaMap* mp);
#define MAP_FLAT(mp) do { HuaMap* _mf = (mp); if (_mf && _mf->top != _mf->len) map_compact(_mf); } while (0)
#define NEED_MAP(v) do { if ((v).tag != HUA_MAP || !(v).as.m) hua_tag_fault("a map", (v)); } while (0)
#define NEED_BYTES(v) do { if ((v).tag != HUA_BYTES || !(v).as.y) hua_tag_fault("Bytes", (v)); } while (0)
#define NEED_INT(v) do { if ((v).tag != HUA_INT) hua_tag_fault("Int", (v)); } while (0)
/* An Option or a Result never stands where a list is read (the checker rejects it since group 13); if one gets there anyway,
   stop with R813 instead of reading the wrapper as a list (a crash) or answering as if it were empty. */
#define NOT_WRAPPED(v, want) do { if ((v).tag == HUA_OPT || (v).tag == HUA_RES) hua_tag_fault((want), (v)); } while (0)

/* hua_check_shape(v, "[Int]"): the elements of an untyped list or map (json.parse without <T>) must have the kind the
   parameter's type names; an Int where a Float is wanted is converted. Names it does not know (records, choices,
   capabilities) are not checked. Used only where the value's static type was unknown. */
static const char* sh_end(const char* t) {
    const char* p = t;
    if (*p == '[' || *p == '{') {
        int depth = 0;
        for (; *p; p++) {
            if (*p == '[' || *p == '{') depth++;
            else if (*p == ']' || *p == '}') { depth--; if (depth == 0) { p++; break; } }
        }
    } else {
        while ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_' || *p == '.') p++;
    }
    while (*p == '?') p++;
    return p;
}

static void set_put(HuaVal* s, HuaVal k);
static HuaVal sh_conv(HuaVal v, const char* t, const char* te) {
    size_t n = (size_t)(te - t);
    if (n > 0 && t[n - 1] == '?') {
        if (v.tag == HUA_NOTHING || (v.tag == HUA_OPT && !v.as.opt.has)) return v;
        if (v.tag == HUA_OPT) return v;
        n--;
        te = t + n;
    }
    if (n == 3 && strncmp(t, "Int", 3) == 0) { if (v.tag != HUA_INT) hua_tag_fault("Int", v); return v; }
    if (n == 5 && strncmp(t, "Float", 5) == 0) {
        if (v.tag == HUA_INT) return hua_float((double)v.as.i);
        if (v.tag != HUA_FLOAT) hua_tag_fault("Float", v);
        return v;
    }
    if (n == 4 && strncmp(t, "Text", 4) == 0) { if (v.tag != HUA_TEXT) hua_tag_fault("Text", v); return v; }
    if (n == 4 && strncmp(t, "Bool", 4) == 0) { if (v.tag != HUA_BOOL) hua_tag_fault("Bool", v); return v; }
    if (n >= 2 && t[0] == '[' && te[-1] == ']') {
        if (v.tag != HUA_LIST || !v.as.l) hua_tag_fault("a list", v);
        const char* et = t + 1;
        const char* ee = te - 1;
        HuaVal out = hua_list_new();
        for (int64_t i = 0; i < v.as.l->len; i++) hua_list_add(&out, sh_conv(v.as.l->items[i], et, ee));
        return out;
    }
    if (n >= 2 && t[0] == '{' && te[-1] == '}' && !memchr(t, ':', n)) {   /* a set {T}: from a set, or from a list */
        const char* et = t + 1;
        const char* ee = te - 1;
        HuaVal out = hua_set_new();
        if (v.tag == HUA_MAP && v.as.m) {
            MAP_FLAT(v.as.m);
            for (int64_t i = 0; i < v.as.m->len; i++) set_put(&out, sh_conv(v.as.m->entries[i].key, et, ee));
        } else {
            if (v.tag != HUA_LIST || !v.as.l) hua_tag_fault("a set", v);
            for (int64_t i = 0; i < v.as.l->len; i++) set_put(&out, sh_conv(v.as.l->items[i], et, ee));
        }
        return out;
    }
    if (n >= 2 && t[0] == '{' && te[-1] == '}') {
        if (v.tag != HUA_MAP || !v.as.m) hua_tag_fault("a map", v);
        const char* kt = t + 1;
        const char* ke = sh_end(kt);
        const char* vt = ke;
        while (*vt == ':' || *vt == ' ') vt++;
        const char* ve = te - 1;
        HuaVal out = hua_map_new();
        MAP_FLAT(v.as.m);
        for (int64_t i = 0; i < v.as.m->len; i++) {
            HuaVal k = sh_conv(v.as.m->entries[i].key, kt, ke);
            hua_map_set(&out, k, sh_conv(v.as.m->entries[i].val, vt, ve));
        }
        return out;
    }
    return v;
}

HuaVal hua_check_shape(HuaVal v, const char* ty) {
    return sh_conv(v, ty, sh_end(ty));
}

/* Like hua_check_shape, but takes ownership of v: when a new list or map is built, the argument is released. */
HuaVal hua_check_shape_own(HuaVal v, const char* ty) {
    HuaVal out = sh_conv(v, ty, sh_end(ty));
    if (v.tag == HUA_LIST && out.tag == HUA_LIST && out.as.l == v.as.l) return out;
    if (v.tag == HUA_MAP && out.tag == HUA_MAP && out.as.m == v.as.m) return out;
    if (v.tag == HUA_LIST || v.tag == HUA_MAP) hua_drop(v);
    return out;
}

/* A long when-pattern is matched in pieces: hua_eat returns the rest of s after piece, or NULL when s does not start with it. */
const char* hua_eat(const char* s, const char* piece) {
    if (!s) return NULL;
    size_t n = strlen(piece);
    return strncmp(s, piece, n) == 0 ? s + n : NULL;
}
bool hua_eat_end(const char* s) { return s != NULL && *s == '\0'; }

HuaVal hua_nothing(void) {
    HuaVal v = {0};
    v.tag = HUA_NOTHING;
    return v;
}

HuaVal hua_text(const char* s) {
    if (!s) s = "";
    return hua_text_n(s, strlen(s));
}


#if !defined(_WIN32) && defined(__GNUC__)
/* Deeply nested data and long expressions recurse; ask for a bigger stack (up to 256 MB) before main. */
__attribute__((constructor)) static void rt_raise_stack(void) {
    struct rlimit rl;
    if (getrlimit(RLIMIT_STACK, &rl) != 0) return;
    rlim_t want = (rlim_t)256 * 1024 * 1024;
    if (rl.rlim_cur != RLIM_INFINITY && rl.rlim_cur < want) {
        rl.rlim_cur = (rl.rlim_max == RLIM_INFINITY || rl.rlim_max >= want) ? want : rl.rlim_max;
        setrlimit(RLIMIT_STACK, &rl);
    }
}
#endif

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
    hs->cap = (int64_t)n;
    hs->len = (int64_t)n;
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
    v.as.m->top = 0;
    v.as.m->cap = 0;
    v.as.m->entries = NULL;
    v.as.m->buckets = NULL;
    v.as.m->bucket_cap = 0;
    v.as.m->used_slots = 0;
    v.as.m->is_set = false;
    return hua_track(v);
}

static uint64_t hua_mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xBF58476D1CE4E5B9ULL;
    x ^= x >> 27;
    x *= 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}

/* Map keys are hashed with a seed drawn once per run, so input chosen to collide (JSON keys, header names) cannot be prepared ahead.
   Iteration order comes from entries[], never from the buckets, so programs print the same from run to run. */
static uint64_t g_hash_k0, g_hash_k1;
static bool g_hash_ready;
static bool os_random_bytes(void* buf, size_t n);
static void hash_seed(void) {
    uint64_t k[2] = { 0, 0 };
    if (!os_random_bytes(k, sizeof k)) { k[0] = hua_mix64((uint64_t)time(NULL)); k[1] = hua_mix64((uint64_t)(uintptr_t)&k); }
    g_hash_k0 = k[0]; g_hash_k1 = k[1]; g_hash_ready = true;
}
/* eight bytes at a time through hua_mix64, starting from the secret seed: cheaper than SipHash on the short keys programs mostly use */
static uint64_t hash_bytes(const unsigned char* s, size_t n) {
    uint64_t h = g_hash_k0 ^ ((uint64_t)n * 0x9E3779B97F4A7C15ULL);
    while (n > 8) { uint64_t m; memcpy(&m, s, 8); h = hua_mix64(h ^ m) + g_hash_k1; s += 8; n -= 8; }
    uint64_t m = 0;
    memcpy(&m, s, n);
    return hua_mix64(h ^ m);
}

static uint64_t hua_val_hash(HuaVal k) {
    if (!g_hash_ready) hash_seed();
    switch (k.tag) {
        case HUA_NOTHING: return 0x200ULL;
        case HUA_BOOL: return k.as.b ? 0x101ULL : 0x100ULL;
        case HUA_INT: {
            /* an Int equal to a Float is exactly that Float's value, so hashing an Int as its (rounded) double keeps equal keys equal */
            double d = (double)k.as.i;
            if (d == 0.0) d = 0.0;
            uint64_t bits = 0;
            memcpy(&bits, &d, sizeof(bits));
            return hua_mix64(bits ^ g_hash_k0);
        }
        case HUA_FLOAT: {
            double d = k.as.f == 0.0 ? 0.0 : k.as.f;
            uint64_t bits = 0;
            memcpy(&bits, &d, sizeof(bits));
            return hua_mix64(bits ^ g_hash_k0);
        }
        case HUA_TEXT: {
            const unsigned char* s = (const unsigned char*)(k.as.t ? k.as.t : "");
            return hash_bytes(s, strlen((const char*)s));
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
        case HUA_BYTES: {
            uint64_t h = 14695981039346656037ULL ^ 0x700ULL;
            if (k.as.y) {
                for (int64_t i = 0; i < k.as.y->len; i++) { h ^= (uint64_t)k.as.y->data[i]; h *= 1099511628211ULL; }
            }
            return hua_mix64(h);
        }
        case HUA_RULE: break;   /* the checker lets no rule value be a key */
        case HUA_CELL: break;   /* nor a Cell */
        case HUA_BUFFER: break;   /* nor a Buffer */
    }
    return 0;
}

static void map_rehash(HuaMap* mp, int64_t new_bcap) {
    int64_t* nb = (int64_t*)xmalloc((size_t)new_bcap * sizeof(int64_t));
    for (int64_t s = 0; s < new_bcap; s++) nb[s] = -1;
    uint64_t mask = (uint64_t)(new_bcap - 1);
    for (int64_t i = 0; i < mp->top; i++) {
        if (mp->entries[i].key.flags & HUA_TOMB) continue;
        uint64_t slot = hua_val_hash(mp->entries[i].key) & mask;
        while (nb[slot] != -1) slot = (slot + 1) & mask;
        nb[slot] = i;
    }
    xfree(mp->buckets);
    mp->buckets = nb;
    mp->bucket_cap = new_bcap;
    mp->used_slots = mp->len;
}

/* Squeeze the tombstones out of entries[] (insertion order kept) and rebuild the hash slots. O(top). */
static void map_compact(HuaMap* mp) {
    int64_t w = 0;
    for (int64_t r = 0; r < mp->top; r++) {
        if (mp->entries[r].key.flags & HUA_TOMB) continue;
        if (w != r) mp->entries[w] = mp->entries[r];
        w++;
    }
    mp->top = w;
    if (mp->buckets && mp->bucket_cap > 0) map_rehash(mp, mp->bucket_cap);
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

/* Sets: a HuaMap with is_set, the items as keys (in the order first added) and true as every value. */
HuaVal hua_set_new(void) {
    HuaVal out = hua_map_new();
    out.as.m->is_set = true;
    return out;
}

static void set_put(HuaVal* s, HuaVal k) {
    if (s->tag != HUA_MAP || !s->as.m) hua_tag_fault("a set", *s);
    if (map_find_idx(s->as.m, k) >= 0) return;   /* already there: it keeps its place */
    hua_map_set(s, k, hua_bool(true));
}

HuaVal hua_set_of(int64_t count, ...) {
    HuaVal out = hua_set_new();
    va_list ap;
    va_start(ap, count);
    for (int64_t i = 0; i < count; i++) set_put(&out, va_arg(ap, HuaVal));
    va_end(ap);
    return out;
}

HuaVal hua_list_to_set(HuaVal l) {
    NEED_LIST(l);
    HuaVal out = hua_set_new();
    for (int64_t i = 0; i < l.as.l->len; i++) set_put(&out, l.as.l->items[i]);
    return out;
}

HuaVal hua_set_union(HuaVal a, HuaVal b) {
    NEED_MAP(a); NEED_MAP(b);
    HuaVal out = hua_set_new();
    MAP_FLAT(a.as.m);
    MAP_FLAT(b.as.m);
    for (int64_t i = 0; i < a.as.m->len; i++) set_put(&out, a.as.m->entries[i].key);
    for (int64_t i = 0; i < b.as.m->len; i++) set_put(&out, b.as.m->entries[i].key);
    return out;
}

HuaVal hua_set_intersect(HuaVal a, HuaVal b) {
    NEED_MAP(a); NEED_MAP(b);
    HuaVal out = hua_set_new();
    MAP_FLAT(a.as.m);
    for (int64_t i = 0; i < a.as.m->len; i++)
        if (map_find_idx(b.as.m, a.as.m->entries[i].key) >= 0) set_put(&out, a.as.m->entries[i].key);
    return out;
}

HuaVal hua_set_minus(HuaVal a, HuaVal b) {
    NEED_MAP(a); NEED_MAP(b);
    HuaVal out = hua_set_new();
    MAP_FLAT(a.as.m);
    for (int64_t i = 0; i < a.as.m->len; i++)
        if (map_find_idx(b.as.m, a.as.m->entries[i].key) < 0) set_put(&out, a.as.m->entries[i].key);
    return out;
}

/* Largest size a program may ask for in one step (a stored range, a padded text); above it is a fault, not a hang or OOM. */
#define HUA_MAX_ITEMS (1LL << 26)
#define HUA_MAX_TEXT (1LL << 27)

HuaVal hua_range(int64_t lo, int64_t hi) {
    if (hi > lo && (uint64_t)hi - (uint64_t)lo > (uint64_t)HUA_MAX_ITEMS)
        hua_fault("R809", "range too large to store (more than 67108864 items)");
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
    if (count > 0) out.as.d->is_variant = 1;
    xfree(fvals);
    return out;
}

/* a choice variant with a payload: fnames is the field names joined by '|' so json.emit can write {"Gray":{"level":4}} */
HuaVal hua_choice_named(const char* name, int64_t tag, const char* fnames, int64_t count, ...) {
    HuaVal* fvals = count > 0 ? (HuaVal*)xmalloc((size_t)count * sizeof(HuaVal)) : NULL;
    const char** names = count > 0 ? (const char**)xmalloc((size_t)count * sizeof(char*)) : NULL;
    char* copy = xstrdup(fnames ? fnames : "");
    char* cur = copy;
    for (int64_t i = 0; i < count; i++) {
        char* bar = cur ? strchr(cur, '|') : NULL;
        if (bar) *bar = '\0';
        names[i] = (cur && *cur) ? cur : NULL;
        cur = bar ? bar + 1 : NULL;
    }
    va_list ap;
    va_start(ap, count);
    for (int64_t i = 0; i < count; i++) fvals[i] = va_arg(ap, HuaVal);
    va_end(ap);
    HuaVal out = hua_data(name, tag, count, names, fvals, NULL);
    if (count > 0) out.as.d->is_variant = 1;
    xfree(copy);
    xfree((void*)names);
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

/* `p = sp.p` where sp is dead afterwards: when the record is not shared the field moves out (the record keeps Nothing there and the
   temporary list owns the reference until the statement ends), so the value is not shared and a later change to it needs no copy. */
HuaVal hua_take_field(HuaVal* rec, const char* fname) {
    if (rec->tag == HUA_DATA && rec->as.d && rec->as.d->rc == 1 && !(rec->flags & HUA_IMMORTAL)) {
        HuaData* d = rec->as.d;
        for (int64_t i = 0; i < d->count; i++) {
            if (d->field_names[i] && strcmp(d->field_names[i], fname) == 0) {
                HuaVal v = d->fields[i];
                d->fields[i] = hua_nothing();
                return hua_track(v);
            }
        }
    }
    return hua_field_get(*rec, fname);
}

/* The same for an argument of a call of a rule: the field's reference goes to the callee itself (flagged like hua_move) so the callee
   holds the only reference. A shared record just gives a copy. */
HuaVal hua_take_field_arg(HuaVal* rec, const char* fname) {
    if (rec->tag == HUA_DATA && rec->as.d && rec->as.d->rc == 1 && !(rec->flags & HUA_IMMORTAL)) {
        HuaData* d = rec->as.d;
        for (int64_t i = 0; i < d->count; i++) {
            if (d->field_names[i] && strcmp(d->field_names[i], fname) == 0) {
                HuaVal v = d->fields[i];
                d->fields[i] = hua_nothing();
                if ((v.flags & HUA_IMMORTAL) || v.tag == HUA_NOTHING || v.tag == HUA_INT || v.tag == HUA_FLOAT || v.tag == HUA_BOOL) return v;
                v.flags |= HUA_MOVED;
                return v;
            }
        }
    }
    return hua_field_get(*rec, fname);
}

/* The value in a place goes to a callee that will return its replacement: the place holds Nothing meanwhile (see _take_slot_arg). */
HuaVal hua_take_slot(HuaVal* slot) {
    HuaVal v = *slot;
    if ((v.flags & HUA_IMMORTAL) || v.tag == HUA_NOTHING || v.tag == HUA_INT || v.tag == HUA_FLOAT || v.tag == HUA_BOOL) return v;
    *slot = hua_nothing();
    v.flags |= HUA_MOVED;
    return v;
}

/* `out = b` where b is dead afterwards: b keeps Nothing and the temporary list owns the reference until the statement ends. */
HuaVal hua_take_var(HuaVal* v) {
    HuaVal t = *v;
    if ((t.flags & HUA_IMMORTAL) || t.tag == HUA_NOTHING || t.tag == HUA_INT || t.tag == HUA_FLOAT || t.tag == HUA_BOOL) return t;
    if (t.tag == HUA_OPT && !t.as.opt.has) return t;   /* hua_track does not keep an Absent */
    *v = hua_nothing();
    return hua_track(t);
}

HuaVal hua_index_get(HuaVal base, HuaVal idx) {
    if (base.tag == HUA_MAP) return hua_map_at(base, idx);
    if (base.tag == HUA_TEXT) { NEED_INT(idx); return hua_text_at(base, idx.as.i); }
    if (base.tag == HUA_BYTES) { NEED_INT(idx); return hua_bytes_at(base, idx.as.i); }
    if (base.tag == HUA_BUFFER) { NEED_INT(idx); return hua_int(huaT_buffer_at(base, idx.as.i)); }
    NEED_LIST(base);
    NEED_INT(idx);
    return hua_list_at(base, idx.as.i);
}

HuaVal hua_slice_get(HuaVal base, int64_t a, int64_t b, bool has_b) {
    if (base.tag == HUA_TEXT) {
        int64_t end = has_b ? b : hua_text_len(base);
        return hua_text_slice(base, a, end);
    }
    if (base.tag == HUA_BYTES) return hua_bytes_slice(base, a, has_b ? b : (base.as.y ? base.as.y->len : 0));
    if (base.tag == HUA_BUFFER) {
        int64_t end = has_b ? b : base.as.y->len;
        if (a < 0 || end < a || end > base.as.y->len) hua_fault("R803", "buffer slice out of range");
        return hua_bytes_n(base.as.y->data + a, (size_t)(end - a));
    }
    NEED_LIST(base);
    int64_t len = base.as.l->len;
    int64_t end = has_b ? b : len;
    if (a < 0 || end < a || end > len) hua_fault("R803", "list slice out of range");
    HuaVal out = hua_list_new();
    for (int64_t i = a; i < end; i++) hua_list_add(&out, base.as.l->items[i]);
    return out;
}

int64_t hua_any_len(HuaVal v) {
    NOT_WRAPPED(v, "a list, map or Text");
    if (v.tag == HUA_TEXT) return hua_text_len(v);
    if (v.tag == HUA_MAP) return hua_map_len(v);
    if (v.tag == HUA_LIST && v.as.l) return hua_list_len(v);
    if (v.tag == HUA_BYTES || v.tag == HUA_BUFFER) return v.as.y ? v.as.y->len : 0;
    if (v.tag == HUA_INT || v.tag == HUA_FLOAT || v.tag == HUA_BOOL) hua_tag_fault("a list, map or Text", v);
    return 0;
}

bool hua_any_empty(HuaVal v) { return hua_any_len(v) == 0; }

bool hua_any_contains(HuaVal c, HuaVal x) {
    NOT_WRAPPED(c, "a list, map or Text");
    if (c.tag == HUA_TEXT) return hua_text_contains(c, x);
    if (c.tag == HUA_MAP) return hua_map_contains(c, x);
    return hua_list_contains(c, x);
}

HuaVal hua_any_get(HuaVal c, HuaVal k) {
    NOT_WRAPPED(c, "a list or a map");
    if (c.tag == HUA_CAP && c.as.cap && c.as.cap->kind == CAP_HTTP) return hua_http_get(c, k);
    if (c.tag == HUA_MAP) return hua_map_get(c, k);
    NEED_INT(k);
    if (c.tag == HUA_BYTES) return hua_bytes_get(c, k.as.i);
    return hua_list_get(c, k.as.i);
}

HuaVal hua_any_or(HuaVal c, HuaVal def) {
    if (c.tag == HUA_OPT) return c.as.opt.has ? hua_clone(*c.as.opt.inner) : def;
    if (c.tag == HUA_RES) return c.as.res.ok ? hua_clone(*c.as.res.val) : def;
    return def;
}

/* Lazy `.or(default)`: the generated code is (hua_or_test(v) ? hua_or_val() : default), so the default runs only when v is absent or failed.
   hua_or_test keeps v in a one-slot holder that hua_or_val reads straight away (nothing runs in between). */
static HuaVal g_or_slot;
bool hua_or_test(HuaVal c) {
    g_or_slot = c;
    if (c.tag == HUA_OPT) return c.as.opt.has != 0;
    if (c.tag == HUA_RES) return c.as.res.ok != 0;
    return false;
}
HuaVal hua_or_val(void) {
    HuaVal c = g_or_slot;
    if (c.tag == HUA_OPT) return hua_clone(*c.as.opt.inner);
    return hua_clone(*c.as.res.val);
}

double hua_as_float(HuaVal v) {
    if (v.tag == HUA_INT) return (double)v.as.i;
    if (v.tag == HUA_FLOAT) return v.as.f;
    {
        char msg[160];
        snprintf(msg, sizeof msg, "value is not a number (expected Float, found %s)", tag_kind_name(v));
        hua_fault("R813", msg);
    }
    return 0.0;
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

/* One copy of each record's names (the type name and its field names), shared by every record that has it and kept for the whole run.
   The names all come from the program's text, so there are only so many. Plain malloc: bookkeeping, not a program value (not counted
   in g_live_allocs, not freed after a caught fault). Only the program's own thread makes records. */
typedef struct {
    uint64_t hash;
    int64_t count;
    const char* name;       /* NULL = an empty slot */
    const char** fields;    /* count entries, an entry may be NULL; NULL when count is 0 */
} RecNames;
static RecNames* g_recs = NULL;
static size_t g_rec_cap = 0, g_rec_n = 0;

static uint64_t rec_names_hash(uint64_t h, const char* s) {
    if (!s) return (h ^ 0xFF) * 0x100000001B3ULL;
    for (; ; s++) {
        h = (h ^ (unsigned char)*s) * 0x100000001B3ULL;
        if (!*s) return h;
    }
}

static const RecNames* rec_names(const char* name, int64_t count, const char** fnames) {
    if (!name) name = "";
    uint64_t h = rec_names_hash(0xCBF29CE484222325ULL ^ (uint64_t)count, name);
    for (int64_t i = 0; i < count; i++) h = rec_names_hash(h, fnames ? fnames[i] : NULL);
    if (g_rec_cap) {
        for (size_t i = (size_t)h & (g_rec_cap - 1); g_recs[i].name; i = (i + 1) & (g_rec_cap - 1)) {
            const RecNames* e = &g_recs[i];
            if (e->hash != h || e->count != count || strcmp(e->name, name) != 0) continue;
            int64_t k = 0;
            for (; k < count; k++) {
                const char* a = e->fields[k];
                const char* b = fnames ? fnames[k] : NULL;
                if (a != b && (!a || !b || strcmp(a, b) != 0)) break;
            }
            if (k == count) return e;
        }
    }
    if ((g_rec_n + 1) * 2 > g_rec_cap) {
        size_t nc = g_rec_cap ? g_rec_cap * 2 : 64;
        RecNames* nt = (RecNames*)calloc(nc, sizeof(RecNames));
        if (!nt) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
        for (size_t i = 0; i < g_rec_cap; i++) {
            if (!g_recs[i].name) continue;
            size_t j = (size_t)g_recs[i].hash & (nc - 1);
            while (nt[j].name) j = (j + 1) & (nc - 1);
            nt[j] = g_recs[i];
        }
        free(g_recs);
        g_recs = nt;
        g_rec_cap = nc;
    }
    /* one block: the array of field names, then the texts */
    size_t bytes = (size_t)count * sizeof(char*) + strlen(name) + 1;
    for (int64_t i = 0; i < count; i++) if (fnames && fnames[i]) bytes += strlen(fnames[i]) + 1;
    char* block = (char*)malloc(bytes);
    if (!block) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
    const char** fields = (const char**)block;
    char* at = block + (size_t)count * sizeof(char*);
    size_t len = strlen(name) + 1;
    memcpy(at, name, len);
    const char* kept_name = at;
    at += len;
    for (int64_t i = 0; i < count; i++) {
        fields[i] = NULL;
        if (!fnames || !fnames[i]) continue;
        len = strlen(fnames[i]) + 1;
        memcpy(at, fnames[i], len);
        fields[i] = at;
        at += len;
    }
    size_t i = (size_t)h & (g_rec_cap - 1);
    while (g_recs[i].name) i = (i + 1) & (g_rec_cap - 1);
    g_recs[i].hash = h;
    g_recs[i].count = count;
    g_recs[i].name = kept_name;
    g_recs[i].fields = count > 0 ? fields : NULL;
    g_rec_n++;
    return &g_recs[i];
}

/* A record is one block: the header, then its `count` fields. d->fields points into the block (NULL when there are none), so it is
   never freed or reallocated by itself. */
static HuaData* data_alloc(int64_t count) {
    HuaData* d = (HuaData*)xmalloc(sizeof(HuaData) + (count > 0 ? (size_t)count * sizeof(HuaVal) : 0));
    d->fields = count > 0 ? (HuaVal*)(d + 1) : NULL;
    return d;
}

HuaVal hua_data(const char* name, int64_t tag, int64_t count, const char** fnames, HuaVal* fvals, const char* msg) {
    const RecNames* names = rec_names(name, count > 0 ? count : 0, fnames);
    HuaData* d = data_alloc(count);
    d->rc = 1;
    d->name = names->name;
    d->field_names = names->fields;
    d->variant_tag = tag;
    d->is_variant = 0;
    d->count = count;
    d->msg = msg ? xstrdup(msg) : NULL;
    for (int64_t i = 0; i < count; i++) d->fields[i] = hua_own(fvals[i]);
    HuaVal v = {0};
    v.tag = HUA_DATA;
    v.as.d = d;
    return hua_track(v);
}

HuaVal hua_move(HuaVal* v) {
    HuaVal t = *v;
    if ((t.flags & HUA_IMMORTAL) || t.tag == HUA_NOTHING || t.tag == HUA_INT || t.tag == HUA_FLOAT || t.tag == HUA_BOOL) return t;
    *v = hua_nothing();
    t.flags |= HUA_MOVED;
    return t;
}
void hua_adopt(HuaVal* v) {
    if (v->flags & HUA_MOVED) { v->flags &= (uint8_t)~HUA_MOVED; return; }
    (void)hua_own(*v);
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
        case HUA_BYTES:
        case HUA_BUFFER:
            if (v.as.y && v.as.y->rc > 0) v.as.y->rc++;
            return v;
        case HUA_RULE:   /* a plain rule is a C function: nothing to count */
            if ((v.flags & HUA_CLO) && v.as.clo.c->rc > 0) v.as.clo.c->rc++;
            return v;
        case HUA_CELL:
            if (v.as.cell->rc > 0) v.as.cell->rc++;
            return v;
    }
    return v;
}

static void rt_hp_pins_drop(void* p);
static void ev_loop_gone(HuaCap* c);
static int g_end_code = 1;   /* the exit code when a plugin's thread does not stop and the program is ended by force */
static void rt_stop_point(void);
static bool rt_nap(int64_t ms);
static void drop_cap_box(HuaVal* p) {
    if (!p) return;
    HuaBox* bx = (HuaBox*)p;
    if (bx->rc > 0 && --bx->rc == 0) {
        hua_drop(bx->val);
        xfree(bx);
    }
}

/* Small cursor ring for interleaved Unicode scans. Borrowed keys are invalidated
   on last drop and before append/reallocation. Only long strings occupy slots. */
typedef struct {
    const char *key;
    int64_t chars, cur_c;
    size_t bytes, cur_b;
    bool clean;
} TextCursor;
static TextCursor text_cursors[4];
static unsigned next_cursor;
static TextCursor *text_cursor(const char *s) {
    for (unsigned i=0; i<4; ++i)
        if (text_cursors[i].key == s) return &text_cursors[i];
    return NULL;
}
static void case_forget_texts(void) { memset(text_cursors, 0, sizeof text_cursors); }
static void forget_text(const char *s) {
    TextCursor *cursor=text_cursor(s);
    if (cursor) cursor->key=NULL;
}

/* Dropping a very deep value (a long linked chain) must not recurse without end: past a small depth the values still to be
   dropped wait in a list that the outermost call empties, so the C stack stays flat. */
static void drop_one(HuaVal v);
static int g_drop_depth = 0;
static HuaVal* g_drop_q = NULL;
static size_t g_drop_q_len = 0, g_drop_q_cap = 0;

static void ns_release_world(int64_t world);   /* defined with the net code below */
static void px_fake_gone(HuaCap* cap);          /* defined with the window code below */
void hua_drop(HuaVal v) {
    if (v.flags & HUA_IMMORTAL) return;
    switch (v.tag) { case HUA_NOTHING: case HUA_INT: case HUA_FLOAT: case HUA_BOOL: return; default: break; }
    if (g_drop_depth >= 256) {
        if (g_drop_q_len >= g_drop_q_cap) {
            size_t nc = g_drop_q_cap ? g_drop_q_cap * 2 : 1024;
            HuaVal* nq = (HuaVal*)realloc(g_drop_q, nc * sizeof(HuaVal));
            if (!nq) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
            g_drop_q = nq;
            g_drop_q_cap = nc;
        }
        g_drop_q[g_drop_q_len++] = v;
        return;
    }
    g_drop_depth++;
    drop_one(v);
    if (g_drop_depth == 1) {
        while (g_drop_q_len > 0) drop_one(g_drop_q[--g_drop_q_len]);
    }
    g_drop_depth--;
}

static void drop_one(HuaVal v) {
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
                if (hs->rc > 0 && --hs->rc == 0) { forget_text(v.as.t); xfree(hs); }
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
                for (int64_t i = 0; i < m->top; i++) {   /* a tombstone holds Nothing: dropping it does nothing */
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
                for (int64_t i = 0; i < d->count; i++) hua_drop(d->fields[i]);
                xfree((void*)d->msg);
                xfree(d);
            }
            return;
        }
        case HUA_CAP: {
            HuaCap* c = v.as.cap;
            if (c && c->rc > 0 && --c->rc == 0) {
                if (c->kind == CAP_NET && c->is_fake) ns_release_world(c->world);   /* a fake network's sockets go with it */
                if (c->kind == CAP_UI && c->is_fake) px_fake_gone(c);
                if (c->kind == CAP_EVENTS) ev_loop_gone(c);
                if (c->kind == CAP_PLUGIN) case_cap_gone(c);
                if (c->kind == CAP_PLUGIN && c->close_fn && c->ptr) hp_handle_close(c);   /* a native handle: its plugin frees it, once */
                if (c->pins) rt_hp_pins_drop(c->pins);
                xfree(c->root_dir);
                xfree(c->sub_dir);
                drop_cap_box(c->narrowed);
                drop_cap_box(c->fake_files);
                drop_cap_box(c->fake_printed);
                drop_cap_box(c->fake_written);
                drop_cap_box(c->fake_replies);
                drop_cap_box(c->fake_http);
                drop_cap_box(c->fake_procs);
                drop_cap_box(c->proc_env);
                drop_cap_box(c->fake_codes);
                drop_cap_box(c->fake_headers);
                drop_cap_box(c->fake_env);
                drop_cap_box(c->fake_jobs);
                drop_cap_box(c->fake_dialogs);
                xfree(c);
            }
            return;
        }
        case HUA_BYTES:
        case HUA_BUFFER:
            if (v.as.y && v.as.y->rc > 0 && --v.as.y->rc == 0) xfree(v.as.y);
            return;
        case HUA_RULE:
            if ((v.flags & HUA_CLO) && v.as.clo.c->rc > 0 && --v.as.clo.c->rc == 0) {
                for (int64_t i = 0; i < v.as.clo.c->n; i++) hua_drop(v.as.clo.c->caps[i]);
                xfree(v.as.clo.c);
            }
            return;
        case HUA_CELL:
            if (v.as.cell->rc > 0 && --v.as.cell->rc == 0) {
                hua_drop(v.as.cell->val);
                xfree(v.as.cell);
            }
            return;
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
    STACK_GUARD();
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
                if (hs->rc > 0) { hs->rc = -1; g_immortal_allocs += 1; if (g_case_n) case_del(hs); }   /* a long literal, built the first time it is read */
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
                MAP_FLAT(v->as.m);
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
                g_immortal_allocs += 1 + (d->msg ? 1 : 0);
                for (int64_t i = 0; i < d->count; i++) mark_immortal_inner(&d->fields[i]);
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_CAP:
            if (v->as.cap && v->as.cap->rc > 0) {
                HuaCap* c = v->as.cap;
                c->rc = -1;
                g_immortal_allocs += 1 + (c->root_dir ? 1 : 0) + (c->sub_dir ? 1 : 0);
                mark_cap_box(c->narrowed);
                mark_cap_box(c->fake_files);
                mark_cap_box(c->fake_printed);
                mark_cap_box(c->fake_written);
                mark_cap_box(c->fake_replies);
                mark_cap_box(c->fake_http);
                mark_cap_box(c->fake_procs);
                mark_cap_box(c->proc_env);
                mark_cap_box(c->fake_codes);
                mark_cap_box(c->fake_headers);
                mark_cap_box(c->fake_env);
                mark_cap_box(c->fake_jobs);
                mark_cap_box(c->fake_dialogs);
            }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_BYTES:
            if (v->as.y && v->as.y->rc > 0) { v->as.y->rc = -1; g_immortal_allocs += 1; }
            v->flags |= HUA_IMMORTAL;
            return;
        case HUA_RULE:
            if ((v->flags & HUA_CLO) && v->as.clo.c->rc > 0) {
                v->as.clo.c->rc = -1;
                g_immortal_allocs += 1;
                for (int64_t i = 0; i < v->as.clo.c->n; i++) mark_immortal_inner(&v->as.clo.c->caps[i]);
            }
            return;
        case HUA_CELL: return;   /* no constant holds one, and what it holds may still change */
        case HUA_BUFFER: return;   /* the same */
    }
}

/* Every immortal value is also kept in this table, so a global constant that no rule reads (and that the C compiler therefore drops)
   is still reachable at exit and a leak checker does not report it. */
static HuaVal* g_immortal_roots = NULL;
static size_t g_immortal_n = 0, g_immortal_cap = 0;

HuaVal hua_immortal(HuaVal v) {
    HuaVal out = hua_own(v);
    mark_immortal_inner(&out);
    if (g_immortal_n == g_immortal_cap) {
        g_immortal_cap = g_immortal_cap ? g_immortal_cap * 2 : 64;
        /* plain realloc, not xrealloc: this table is bookkeeping, not a program value, so it must not count in g_live_allocs */
        HuaVal* nr = (HuaVal*)realloc(g_immortal_roots, g_immortal_cap * sizeof(HuaVal));
        if (!nr) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
        g_immortal_roots = nr;
    }
    g_immortal_roots[g_immortal_n++] = out;
    return out;
}

HuaVal hua_clone(HuaVal v) {
    return hua_track(hua_own(v));
}

/* Copies made because a value being changed was shared. HUA_COPY_STATS=1 prints them at the end of the program (tests of what is
   changed in place count copies instead of timing them). */
static int64_t g_cow_lists = 0, g_cow_items = 0, g_cow_maps = 0, g_cow_entries = 0, g_cow_records = 0;

static void cow_list(HuaVal* l) {
    if (!l || l->tag != HUA_LIST || !l->as.l || l->as.l->rc == 1) return;
    HuaList* old = l->as.l;
    g_cow_lists++;
    g_cow_items += old->len;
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
    g_cow_maps++;
    g_cow_entries += old->len;
    MAP_FLAT(old);
    HuaMap* nm = (HuaMap*)xmalloc(sizeof(HuaMap));
    nm->rc = 1;
    nm->len = old->len;
    nm->top = old->len;
    nm->cap = old->len > 0 ? old->len : 8;
    nm->is_set = old->is_set;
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

static void copy_stats(void) {
    const char* v = getenv("HUA_COPY_STATS");
    if (!v || strcmp(v, "1") != 0) return;
    fprintf(stderr, "copies: lists=%lld items=%lld maps=%lld entries=%lld records=%lld\n", (long long)g_cow_lists, (long long)g_cow_items,
            (long long)g_cow_maps, (long long)g_cow_entries, (long long)g_cow_records);
}

static void cow_data(HuaVal* rec) {
    if (!rec || rec->tag != HUA_DATA || !rec->as.d || rec->as.d->rc == 1) return;
    HuaData* old = rec->as.d;
    g_cow_records++;
    HuaData* nd = data_alloc(old->count);
    nd->rc = 1;
    nd->name = old->name;
    nd->field_names = old->field_names;
    nd->variant_tag = old->variant_tag;
    nd->is_variant = old->is_variant;
    nd->count = old->count;
    nd->msg = old->msg ? xstrdup(old->msg) : NULL;
    for (int64_t i = 0; i < old->count; i++) nd->fields[i] = hua_own(old->fields[i]);
    if (old->rc > 0) old->rc--;
    rec->flags &= (uint8_t)~HUA_IMMORTAL;
    rec->as.d = nd;
}

/* `out = b` where only the n named fields of b are read afterwards: when nothing else holds the record, it goes to `out` (the temporary
   list owns the reference until the statement ends) and b keeps a record of its own with those fields, Nothing in the others. So a later
   change of any other field of `out` works in place. A record that is shared stays shared. */
HuaVal hua_take_rest(HuaVal* v, int n, ...) {
    HuaVal t = *v;
    if (t.tag != HUA_DATA || !t.as.d || t.as.d->rc != 1 || (t.flags & HUA_IMMORTAL)) return hua_clone(t);
    HuaData* old = t.as.d;
    HuaData* nd = data_alloc(old->count);
    nd->rc = 1;
    nd->name = old->name;
    nd->field_names = old->field_names;
    nd->variant_tag = old->variant_tag;
    nd->is_variant = old->is_variant;
    nd->count = old->count;
    nd->msg = old->msg ? xstrdup(old->msg) : NULL;
    for (int64_t i = 0; i < old->count; i++) {
        const char* fname = old->field_names[i];
        nd->fields[i] = hua_nothing();
        va_list ap;
        va_start(ap, n);
        for (int k = 0; k < n; k++) {
            const char* want = va_arg(ap, const char*);
            if (fname && strcmp(want, fname) == 0) { nd->fields[i] = hua_own(old->fields[i]); break; }
        }
        va_end(ap);
    }
    v->as.d = nd;
    return hua_track(t);
}

/* Exact Int/Float comparison (no rounding of the Int to double), so == is transitive above 2^53:
   9007199254740993 == 9007199254740992.0 is false. Returns -1, 0, 1 for i < f, i == f, i > f; 2 when f is NaN. */
static int cmp_int_float(int64_t i, double f) {
    if (f != f) return 2;
    if (f >= 9223372036854775808.0) return -1;
    if (f < -9223372036854775808.0) return 1;
    double fl = floor(f);
    int64_t fi = (int64_t)fl;
    if (i < fi) return -1;
    if (i > fi) return 1;
    return f > fl ? -1 : 0;
}

bool hua_eq(HuaVal a, HuaVal b) {
    STACK_GUARD();
    if (a.tag != b.tag) {
        if (a.tag == HUA_OPT) return a.as.opt.has && hua_eq(*a.as.opt.inner, b);
        if (b.tag == HUA_OPT) return b.as.opt.has && hua_eq(a, *b.as.opt.inner);
        if (a.tag == HUA_INT && b.tag == HUA_FLOAT) return cmp_int_float(a.as.i, b.as.f) == 0;
        if (a.tag == HUA_FLOAT && b.tag == HUA_INT) return cmp_int_float(b.as.i, a.as.f) == 0;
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
            MAP_FLAT(a.as.m);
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
        case HUA_BYTES:
            return a.as.y->len == b.as.y->len && memcmp(a.as.y->data, b.as.y->data, (size_t)a.as.y->len) == 0;
        case HUA_RULE:
            return a.as.rule.fn == b.as.rule.fn;
        case HUA_CELL:
            return a.as.cell == b.as.cell;
        case HUA_BUFFER:
            return a.as.y == b.as.y;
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

/* An address as an http.Error prints it, without what may be a secret: the values after `?` and a user name and password before the host
   become ***, and what follows `#` is left out. The `url` of the error itself is whole. Quoted like any Text in a record. */
static void sb_quoted(SB* sb, const char* p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '"' || p[i] == '\\') sb_append(sb, "\\", 1);
        if (p[i] == '\n') sb_str(sb, "\\n"); else sb_append(sb, p + i, 1);
    }
}
static void show_url(SB* sb, const char* u) {
    const char* host = strstr(u, "://");
    host = host ? host + 3 : u;
    const char* at = NULL;
    for (size_t i = 0, n = strcspn(host, "/?#"); i < n; i++) if (host[i] == '@') at = host + i;
    sb_str(sb, "\"");
    if (at) { sb_quoted(sb, u, (size_t)(host - u)); sb_str(sb, "***"); u = at; }
    size_t n = strcspn(u, "?#");
    sb_quoted(sb, u, n);
    for (u += n; *u == '?' || *u == '&'; u += n) {   /* one name=value at a time; a part with no name is all value */
        sb_append(sb, u++, 1);
        n = strcspn(u, "&#");
        const char* eq = (const char*)memchr(u, '=', n);
        size_t name = eq ? (size_t)(eq - u) + 1 : 0;
        sb_quoted(sb, u, name);
        if (n > name) sb_str(sb, "***");
    }
    sb_str(sb, "\"");
}

static void h_state_show(SB* sb, HuaVal v);
static void show_val(SB* sb, HuaVal v, bool top_level) {
    STACK_GUARD();
    char tmp[128];
    switch (v.tag) {
        case HUA_NOTHING: sb_str(sb, "Nothing"); break;
        case HUA_INT: snprintf(tmp, sizeof(tmp), "%lld", (long long)v.as.i); sb_str(sb, tmp); break;
        case HUA_FLOAT: {
            /* B15: the shortest text that parses back to the same Float, the same text json.emit writes (0.1 + 0.2 shows 0.30000000000000004) */
            for (int prec = (v.as.f != 0.0 && fabs(v.as.f) < 2.2250738585072014e-308) ? 1 : 15; prec <= 17; prec++) {   /* a subnormal has fewer significant digits, so 15 is not always the shortest */
                snprintf(tmp, sizeof(tmp), "%.*g", prec, v.as.f);
                if (strtod(tmp, NULL) == v.as.f) break;
            }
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
            MAP_FLAT(v.as.m);
            for (int64_t i = 0; i < v.as.m->len; i++) {
                if (i > 0) sb_str(sb, ", ");
                show_val(sb, v.as.m->entries[i].key, false);
                if (v.as.m->is_set) continue;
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
            if (!v.as.d->is_variant && strcmp(v.as.d->name, "hash.State") == 0) {
                h_state_show(sb, v);
                break;
            }
            sb_str(sb, v.as.d->name);
            if (v.as.d->count > 0) {
                sb_str(sb, "(");
                for (int64_t i = 0; i < v.as.d->count; i++) {
                    if (i > 0) sb_str(sb, ", ");
                    /* a choice variant prints its payload by position, Gray(4); the names are kept for json.emit only */
                    if (!v.as.d->is_variant && v.as.d->field_names[i] && v.as.d->field_names[i][0]) {
                        sb_str(sb, v.as.d->field_names[i]);
                        sb_str(sb, ": ");
                    }
                    if (i == 0 && v.as.d->fields[0].tag == HUA_TEXT && strncmp(v.as.d->name, "http.", 5) == 0 && v.as.d->field_names[0] && strcmp(v.as.d->field_names[0], "url") == 0)
                        show_url(sb, v.as.d->fields[0].as.t);
                    else show_val(sb, v.as.d->fields[i], false);
                }
                sb_str(sb, ")");
            }
            break;
        case HUA_CAP:
            sb_str(sb, "<capability>");
            break;
        case HUA_RULE:
            sb_str(sb, v.as.rule.ty ? v.as.rule.ty : "a rule");
            break;
        case HUA_CELL:
            sb_str(sb, "<Cell>");
            break;
        case HUA_BUFFER:
            sb_str(sb, "<Buffer>");
            break;
        case HUA_BYTES: {
            static const char HX[] = "0123456789abcdef";
            sb_str(sb, "Bytes(");
            if (v.as.y) {
                for (int64_t i = 0; i < v.as.y->len; i++) {
                    char two[2] = { HX[v.as.y->data[i] >> 4], HX[v.as.y->data[i] & 15] };
                    sb_append(sb, two, 2);
                }
            }
            sb_str(sb, ")");
            break;
        }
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

double hua_fdiv(double a, double b) {
    if (b == 0.0) hua_fault("R802", "division by zero");
    return hua_fcheck(a / b);
}

/* Decimal tie-away-from-zero rounding on shortest decimal representation */
static void format_decimal_rounded(double val, int64_t digits, char* out, size_t out_sz) {
    hua_fcheck(val);
    /* a literal count outside 0..15 is a compile error; a count computed at run time is a domain error, never silently clamped */
    if (digits < 0 || digits > 15) hua_fault("R814", "digit count outside 0..15");
    char raw[64];
    /* shortest decimal that round-trips to the same double (15, 16, then 17 significant digits) */
    for (int prec = 15; prec <= 17; prec++) {
        snprintf(raw, sizeof(raw), "%.*g", prec, fabs(val));
        if (strtod(raw, NULL) == fabs(val)) break;
    }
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

/* Float -> Int: range-checked before the cast (NaN and infinities fail the test too) */
static int64_t hua_f2i_checked(double v) {
    if (!(v >= -9223372036854775808.0 && v < 9223372036854775808.0)) hua_fault("R801", "integer overflow");
    return (int64_t)v;
}

int64_t hua_floor_i(double val) {
    return hua_f2i_checked(floor(val));
}

int64_t hua_ceil_i(double val) {
    return hua_f2i_checked(ceil(val));
}

int64_t hua_to_int_val(HuaVal v) {
    if (v.tag == HUA_FLOAT) return hua_f2i_checked(trunc(v.as.f));
    if (v.tag == HUA_BOOL) return v.as.b ? 1 : 0;
    if (v.tag != HUA_INT) hua_tag_fault("Int", v);
    return v.as.i;
}

HuaVal hua_parse_int(HuaVal txt) {
    const char* s = txt.as.t;
    if (!s || !*s || hua_isspace_a((unsigned char)*s)) return hua_absent();
    char* end = NULL;
    errno = 0;
    long long v = strtoll(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0') return hua_absent();
    return hua_hold(hua_int((int64_t)v));
}

HuaVal hua_parse_float(HuaVal txt) {
    const char* s = txt.as.t;
    if (!s || !*s) return hua_absent();
    {   /* plain decimal only: no leading space, no hex floats, no inf/nan words */
        const char* q = s;
        if (*q == '+' || *q == '-') q++;
        if (!(hua_isdigit_a((unsigned char)*q) || (*q == '.' && hua_isdigit_a((unsigned char)q[1])))) return hua_absent();
        if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) return hua_absent();
    }
    char* end = NULL;
    double v = strtod(s, &end);   /* errno is not looked at: ERANGE also marks a valid subnormal (2.2e-308) on some libcs; only infinity is refused */
    if (end == s || *end != '\0' || !isfinite(v)) return hua_absent();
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

static size_t utf8_step(const char* s, size_t i) {
    size_t n = (size_t)utf8_cp_bytes((unsigned char)s[i]);
    size_t k = 1;
    while (k < n && s[i + k] && (((unsigned char)s[i + k]) & 0xC0) == 0x80) k++;
    return k;
}

static size_t utf8_byte_offset(const char* s, int64_t char_idx, int64_t* total_chars) {
    int64_t count = 0;
    size_t i = 0;
    size_t target = (size_t)-1;
    while (s[i]) {
        if (count == char_idx) target = i;
        i += utf8_step(s, i);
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
    hs->cap = (int64_t)(la + lb);
    hs->len = (int64_t)(la + lb);
    memcpy(hs->data, a.as.t, la);
    memcpy(hs->data + la, b.as.t, lb + 1);
    HuaVal v = {0};
    v.tag = HUA_TEXT;
    v.as.t = hs->data;
    return hua_track(v);
}

/* `x += y` on a Text: when the variable holds the only reference, the text grows in place (capacity doubles), so building a long
   text piece by piece costs time in proportion to its length, not its length squared. Otherwise it is a new text, as before. */
void hua_text_append(HuaVal* dst, HuaVal b) {
    NEED_TEXT(*dst);
    NEED_TEXT(b);
    if ((dst->flags & HUA_IMMORTAL) || b.as.t == dst->as.t || HUA_STR_HDR(dst->as.t)->rc != 1) {
        hua_set(dst, hua_text_cat(*dst, b));
        return;
    }
    HuaStr* hs = HUA_STR_HDR(dst->as.t);
    size_t la = (size_t)hs->len, lb = strlen(b.as.t);
    if (lb == 0) return;
    size_t need = la + lb;
    forget_text(dst->as.t);
    if ((size_t)hs->cap < need) {
        size_t nc = (size_t)hs->cap * 2;
        if (nc < need) nc = need;
        HuaStr* nh = (HuaStr*)xrealloc(hs, sizeof(HuaStr) + nc + 1);
        nh->cap = (int64_t)nc;
        hs = nh;
        dst->as.t = hs->data;
    }
    memcpy(hs->data + la, b.as.t, lb + 1);
    hs->len = (int64_t)need;
}

/* Fills the cache for t and returns the character count. */
static int64_t text_info(const char* s, size_t* bytes) {
    TextCursor *cursor=text_cursor(s);
    if (cursor) { *bytes=cursor->bytes; return cursor->chars; }
    size_t i = 0;
    int64_t count = 0;
    bool clean = true;
    while (s[i]) {
        size_t k = utf8_step(s, i);
        unsigned char lead = (unsigned char)s[i];
        if ((lead & 0xC0) == 0x80 || k != (size_t)utf8_cp_bytes(lead)) clean = false;
        i += k;
        count++;
    }
    if (i >= 64) text_cursors[next_cursor++ % 4] = (TextCursor){s,count,0,i,0,clean};
    *bytes = i;
    return count;
}

/* Byte offset of character idx (0 <= idx <= number of characters). Long texts remember where the last
   lookup ended, so a loop over the characters costs a few steps per lookup instead of a walk from the start. */
static size_t text_offset(const char* s, int64_t idx) {
    int64_t c = 0;
    size_t b = 0;
    TextCursor *cached = text_cursor(s);
    if (cached) {
        if (idx >= cached->cur_c) { c = cached->cur_c; b = cached->cur_b; }
        else if (cached->clean && cached->cur_c - idx < idx) {
            c = cached->cur_c; b = cached->cur_b;
            while (c > idx) {
                b--;
                while (b > 0 && (((unsigned char)s[b]) & 0xC0) == 0x80) b--;
                c--;
            }
        }
    }
    while (c < idx && s[b]) { b += utf8_step(s, b); c++; }
    if (cached) { cached->cur_c = c; cached->cur_b = b; }
    return b;
}

int64_t hua_text_len(HuaVal t) {
    NEED_TEXT(t);
    size_t b;
    return text_info(t.as.t, &b);
}

HuaVal hua_text_at(HuaVal t, int64_t idx) {
    NEED_TEXT(t);
    if (idx < 0) hua_fault("R803", "text index out of range");
    const char* s = t.as.t;
    size_t i = 0;
    int64_t count = 0;
    {
        size_t nb;
        int64_t nc = text_info(s, &nb);
        if (idx >= nc) hua_fault("R803", "text index out of range");
        if ((size_t)nc == nb) return hua_text_n(s + idx, 1);
    }
    i = text_offset(s, idx);
    (void)count;
    if (!s[i]) hua_fault("R803", "text index out of range");
    return hua_text_n(s + i, utf8_step(s, i));
}

HuaVal hua_text_slice(HuaVal t, int64_t a, int64_t b) {
    NEED_TEXT(t);
    if (a < 0 || b < a) hua_fault("R803", "text slice out of range");
    const char* s = t.as.t;
    {
        size_t nb;
        int64_t nc = text_info(s, &nb);
        if (b > nc) hua_fault("R803", "text slice out of range");
        if ((size_t)nc == nb) return hua_text_n(s + a, (size_t)(b - a));
    }
    size_t ba = text_offset(s, a);
    size_t bb = text_offset(s, b);
    return hua_text_n(s + ba, bb - ba);
}

HuaVal hua_text_trim(HuaVal t) {
    NEED_TEXT(t);
    const char* s = t.as.t;
    while (*s && hua_isspace_a((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && hua_isspace_a((unsigned char)s[len - 1])) len--;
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

#ifdef HUA_CASE_TABLE
#include "hua_case_table.h"
#endif
static uint32_t unicode_cp_lower(uint32_t cp) {
#ifdef HUA_CASE_TABLE
    return hua_case_lookup(cp, 0);
#endif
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
    /* extended Cyrillic pairs (Ukrainian Ґ, Kazakh, Tatar and others): an even code point is the capital of the next one */
    if ((cp >= 0x0460 && cp <= 0x0480) || (cp >= 0x048A && cp <= 0x04BE) || (cp >= 0x04D0 && cp <= 0x052E)) return (cp & 1) == 0 ? cp + 1 : cp;
    return cp;
}

static uint32_t unicode_cp_upper(uint32_t cp) {
#ifdef HUA_CASE_TABLE
    return hua_case_lookup(cp, 1);
#endif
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
    if ((cp >= 0x0461 && cp <= 0x0481) || (cp >= 0x048B && cp <= 0x04BF) || (cp >= 0x04D1 && cp <= 0x052F)) return (cp & 1) == 1 ? cp - 1 : cp;
    return cp;
}

static HuaVal hua_text_case_conv(HuaVal t, bool to_upper) {
    NEED_TEXT(t);
    const char* s = t.as.t;
    size_t n = 0;
    while (s[n] && ((unsigned char)s[n]) < 0x80) n++;
    if (!s[n]) {
        HuaStr* hs = (HuaStr*)xmalloc(sizeof(HuaStr) + n + 1);
        hs->rc = 1;
        hs->cap = (int64_t)n;
        hs->len = (int64_t)n;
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

bool hua_text_contains(HuaVal t, HuaVal part) { NEED_TEXT(t); NEED_TEXT(part); return strstr(t.as.t, part.as.t) != NULL; }
bool hua_text_starts_with(HuaVal t, HuaVal p) {
    NEED_TEXT(t);
    NEED_TEXT(p);
    size_t lp = strlen(p.as.t);
    return strncmp(t.as.t, p.as.t, lp) == 0;
}
bool hua_text_ends_with(HuaVal t, HuaVal s) {
    NEED_TEXT(t);
    NEED_TEXT(s);
    size_t lt = strlen(t.as.t), ls = strlen(s.as.t);
    return lt >= ls && strcmp(t.as.t + (lt - ls), s.as.t) == 0;
}

HuaVal hua_text_replace(HuaVal t, HuaVal old_s, HuaVal new_s) {
    NEED_TEXT(t);
    NEED_TEXT(old_s);
    NEED_TEXT(new_s);
    const char* s = t.as.t;
    const char* o = old_s.as.t;
    const char* nw = new_s.as.t;
    size_t lo = strlen(o);
    if (lo == 0) return hua_clone(t);
    const char* first = strstr(s, o);
    if (!first) return hua_clone(t);
    size_t ln = strlen(nw);
    size_t ls = strlen(s);
    size_t count = 1;
    const char* p = first + lo;
    while ((p = strstr(p, o)) != NULL) { count++; p += lo; }
    /* the result may be longer than the text by at most HUA_MAX_TEXT: a large text can still be edited, a small one cannot blow up */
    if (ln > lo && count > (size_t)HUA_MAX_TEXT / (ln - lo)) hua_fault("R809", "text too long (replace adds more than 134217728 bytes)");
    size_t out_len = ls - count * lo + count * ln;
    HuaStr* hs = (HuaStr*)xmalloc(sizeof(HuaStr) + out_len + 1);
    hs->rc = 1;
    hs->cap = (int64_t)out_len;
    hs->len = (int64_t)out_len;
    char* dst = hs->data;
    const char* cur = s;
    const char* hit = first;
    while (hit) {
        size_t chunk = (size_t)(hit - cur);
        if (chunk) { memcpy(dst, cur, chunk); dst += chunk; }
        if (ln) { memcpy(dst, nw, ln); dst += ln; }
        cur = hit + lo;
        hit = strstr(cur, o);
    }
    size_t tail = ls - (size_t)(cur - s);
    if (tail) { memcpy(dst, cur, tail); dst += tail; }
    *dst = '\0';
    HuaVal out = {0};
    out.tag = HUA_TEXT;
    out.as.t = hs->data;
    return hua_track(out);
}

HuaVal hua_text_split(HuaVal t, HuaVal sep) {
    NEED_TEXT(t);
    NEED_TEXT(sep);
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    const char* sp = sep.as.t;
    size_t ls = strlen(sp);
    if (ls == 0) {
        size_t i = 0;
        while (s[i]) {
            size_t b = utf8_step(s, i);
            hua_list_add(&list, hua_text_n(s + i, b));
            i += b;
        }
        return list;
    }
    const char* cur = s;
    if (ls == 1) {
        char ch = sp[0];
        const char* hit;
        while ((hit = strchr(cur, ch)) != NULL) {
            hua_list_add(&list, hua_text_n(cur, (size_t)(hit - cur)));
            cur = hit + 1;
        }
        hua_list_add(&list, hua_text(cur));
        return list;
    }
    const char* hit;
    while ((hit = strstr(cur, sp)) != NULL) {
        hua_list_add(&list, hua_text_n(cur, (size_t)(hit - cur)));
        cur = hit + ls;
    }
    hua_list_add(&list, hua_text(cur));
    return list;
}

HuaVal hua_text_words(HuaVal t) {
    NEED_TEXT(t);
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    while (*s) {
        while (*s && hua_isspace_a((unsigned char)*s)) s++;
        if (!*s) break;
        const char* start = s;
        while (*s && !hua_isspace_a((unsigned char)*s)) s++;
        hua_list_add(&list, hua_text_n(start, (size_t)(s - start)));
    }
    return list;
}

HuaVal hua_text_lines(HuaVal t) {
    NEED_TEXT(t);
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
    NEED_TEXT(t);
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
    size_t i = 0;
    while (s[i]) {
        size_t b = utf8_step(s, i);
        hua_list_add(&list, hua_text_n(s + i, b));
        i += b;
    }
    return list;
}

// The Unicode code point of each character, as a list of Int (text is valid UTF-8 already).
HuaVal hua_text_codes(HuaVal t) {
    NEED_TEXT(t);
    HuaVal list = hua_list_new();
    const unsigned char* s = (const unsigned char*)t.as.t;
    size_t i = 0;
    while (s[i]) {
        size_t b = utf8_step((const char*)s, i);
        int64_t cp = s[i];
        if (b == 2) cp = ((s[i] & 0x1F) << 6) | (s[i + 1] & 0x3F);
        else if (b == 3) cp = ((s[i] & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F);
        else if (b == 4) cp = ((int64_t)(s[i] & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F);
        hua_list_add(&list, hua_int(cp));
        i += b;
    }
    return list;
}

// xs.as_text on [Int]: the text of those code points; Absent when any is 0 or below, a surrogate or past U+10FFFF.
HuaVal hua_list_as_text(HuaVal list) {
    int64_t n = hua_list_len(list);
    char* buf = (char*)xmalloc((size_t)n * 4 + 1);
    size_t k = 0;
    for (int64_t i = 0; i < n; i++) {
        HuaVal it = hua_list_at(list, i);
        if (it.tag != HUA_INT) hua_tag_fault("Int", it);
        int64_t c = it.as.i;
        if (c <= 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) { xfree(buf); return hua_absent(); }
        if (c < 0x80) { buf[k++] = (char)c; }
        else if (c < 0x800) { buf[k++] = (char)(0xC0 | (c >> 6)); buf[k++] = (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { buf[k++] = (char)(0xE0 | (c >> 12)); buf[k++] = (char)(0x80 | ((c >> 6) & 0x3F)); buf[k++] = (char)(0x80 | (c & 0x3F)); }
        else { buf[k++] = (char)(0xF0 | (c >> 18)); buf[k++] = (char)(0x80 | ((c >> 12) & 0x3F)); buf[k++] = (char)(0x80 | ((c >> 6) & 0x3F)); buf[k++] = (char)(0x80 | (c & 0x3F)); }
    }
    HuaVal r = hua_hold(hua_text_n(buf, k));
    xfree(buf);
    return r;
}

// The one-character text for a code point; Absent for 0, surrogates and values past U+10FFFF.
HuaVal hua_int_char(HuaVal n) {
    if (n.tag != HUA_INT) hua_tag_fault("Int", n);
    int64_t c = n.as.i;
    if (c <= 0 || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) return hua_absent();
    char buf[5];
    size_t k = 0;
    if (c < 0x80) { buf[k++] = (char)c; }
    else if (c < 0x800) { buf[k++] = (char)(0xC0 | (c >> 6)); buf[k++] = (char)(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { buf[k++] = (char)(0xE0 | (c >> 12)); buf[k++] = (char)(0x80 | ((c >> 6) & 0x3F)); buf[k++] = (char)(0x80 | (c & 0x3F)); }
    else { buf[k++] = (char)(0xF0 | (c >> 18)); buf[k++] = (char)(0x80 | ((c >> 12) & 0x3F)); buf[k++] = (char)(0x80 | ((c >> 6) & 0x3F)); buf[k++] = (char)(0x80 | (c & 0x3F)); }
    return hua_hold(hua_text_n(buf, k));
}

HuaVal hua_text_index_of(HuaVal t, HuaVal part) {
    NEED_TEXT(t);
    NEED_TEXT(part);
    const char* hit = strstr(t.as.t, part.as.t);
    if (!hit) return hua_absent();
    int64_t chars = 0;
    const char* p = t.as.t;
    while (p < hit) {
        p += utf8_step(p, 0);
        chars++;
    }
    return hua_hold(hua_int(chars));
}

HuaVal hua_text_after(HuaVal t, HuaVal part) {
    NEED_TEXT(t);
    NEED_TEXT(part);
    const char* hit = strstr(t.as.t, part.as.t);
    if (!hit) return hua_text("");
    return hua_text(hit + strlen(part.as.t));
}

bool hua_text_is_digits(HuaVal t) {
    NEED_TEXT(t);
    const char* s = t.as.t;
    if (!s || !*s) return false;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
    }
    return true;
}

bool hua_text_is_letters(HuaVal t) {
    NEED_TEXT(t);
    const char* s = t.as.t;
    if (!s || !*s) return false;
    const unsigned char* us = (const unsigned char*)s;
    size_t pos = 0;
    while (us[pos]) {
        uint32_t cp = 0;
        if (!utf8_decode_one(us, &pos, &cp)) return false;
        if (cp < 0x80) { if (!hua_isalpha_a((int)cp)) return false; continue; }
        /* non-ASCII: letters of Latin, Greek, Cyrillic, Hebrew, Arabic, kana, CJK, Hangul; symbols and emoji are not letters */
        bool letter = (cp >= 0xC0 && cp <= 0x24F && cp != 0xD7 && cp != 0xF7) || cp == 0xAA || cp == 0xB5 || cp == 0xBA
            || (cp >= 0x250 && cp <= 0x2AF) || (cp >= 0x370 && cp <= 0x3FF && cp != 0x375 && cp != 0x37E && cp != 0x384 && cp != 0x385 && cp != 0x387)
            || (cp >= 0x400 && cp <= 0x481) || (cp >= 0x48A && cp <= 0x52F)
            || (cp >= 0x5D0 && cp <= 0x5EA) || (cp >= 0x620 && cp <= 0x64A)
            || (cp >= 0x1E00 && cp <= 0x1FFF)
            || (cp >= 0x3041 && cp <= 0x3096) || (cp >= 0x30A1 && cp <= 0x30FA)
            || (cp >= 0x3400 && cp <= 0x4DBF) || (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7A3);
        if (!letter) return false;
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
    if (base->tag != HUA_LIST) hua_tag_fault("a list or map", *base);
    NEED_INT(idx);
    return hua_list_ptr(base, idx.as.i);
}

void hua_index_set_ptr(HuaVal* base, HuaVal idx, HuaVal val) {
    if (!base) return;
    if (base->tag == HUA_MAP) hua_map_set(base, idx, val);
    else {
        if (base->tag != HUA_LIST) hua_tag_fault("a list or map", *base);
        NEED_INT(idx);
        hua_list_set(base, idx.as.i, val);
    }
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

/* Pending arguments of in-place calls (xs.add(v), xs.remove_at(i), m.remove(k)).
   The generated code runs (hua_pend_push(arg), hua_list_add_pend(place_pointer)): the comma operator makes the argument
   run first and be owned (a tracked reference) before the place pointer is taken, so an argument that aliases the place
   (t.kids.add(t)) makes the pointer step copy the shared value instead of storing a value into itself.
   Pushes and pops nest like a stack: an argument or an index that contains another in-place call finishes it first. */
static HuaVal* g_pend = NULL;
static size_t g_pend_len = 0;
static size_t test_pend_len(void) { return g_pend_len; }
static void test_pend_reset(size_t n) { if (n <= g_pend_len) g_pend_len = n; }
static size_t g_pend_cap = 0;

void hua_pend_push(HuaVal v) {
    HuaVal own = hua_clone(v);
    if (g_pend_len >= g_pend_cap) {
        size_t nc = g_pend_cap ? g_pend_cap * 2 : 16;
        HuaVal* np = (HuaVal*)realloc(g_pend, nc * sizeof(HuaVal));
        if (!np) hua_fault("R809", "out of memory");
        g_pend = np;
        g_pend_cap = nc;
    }
    g_pend[g_pend_len++] = own;
}

static HuaVal pend_pop(void) {
    if (g_pend_len == 0) hua_fault("R809", "internal error: no pending argument");
    return g_pend[--g_pend_len];
}

HuaVal hua_list_add_pend(HuaVal* l) {
    HuaVal v = pend_pop();
    return hua_list_add_val(l, v);
}

HuaVal hua_list_remove_at_pend(HuaVal* l) {
    HuaVal i = pend_pop();
    return hua_list_remove_at(l, i.as.i);
}

HuaVal hua_map_remove_pend(HuaVal* m) {
    HuaVal k = pend_pop();
    return hua_map_remove(m, k);
}

HuaVal hua_set_add_pend(HuaVal* s) {
    HuaVal k = pend_pop();
    set_put(s, k);
    return hua_nothing();
}

HuaVal hua_set_remove_pend(HuaVal* s) {
    HuaVal k = pend_pop();
    (void)hua_map_remove(s, k);
    return hua_nothing();
}

/* List ops */
int64_t hua_list_len(HuaVal l) { NOT_WRAPPED(l, "a list"); return (l.tag == HUA_LIST && l.as.l) ? l.as.l->len : 0; }

void hua_list_add(HuaVal* l, HuaVal v) {
    if (l && (l->tag == HUA_INT || l->tag == HUA_FLOAT || l->tag == HUA_BOOL || l->tag == HUA_TEXT || l->tag == HUA_MAP || l->tag == HUA_DATA || l->tag == HUA_OPT || l->tag == HUA_RES))
        hua_tag_fault("a list", *l);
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
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l || idx < 0 || idx >= l.as.l->len) return hua_absent();
    return hua_hold(l.as.l->items[idx]);
}

HuaVal hua_list_at(HuaVal l, int64_t idx) {
    if (l.tag != HUA_LIST || !l.as.l || idx < 0 || idx >= l.as.l->len) hua_fault("R803", "list index out of range");
    return hua_clone(l.as.l->items[idx]);
}

void hua_list_set(HuaVal* l, int64_t idx, HuaVal v) {
    NEED_LIST(*l);
    if (idx < 0 || idx >= l->as.l->len) hua_fault("R803", "list index out of range");
    HuaVal nv = hua_own(v);
    cow_list(l);
    HuaVal old = l->as.l->items[idx];
    l->as.l->items[idx] = nv;
    hua_drop(old);
}

HuaVal hua_list_pop(HuaVal* l) {
    NEED_LIST(*l);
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
    NEED_LIST(l);
    NEED_TEXT(sep);
    int64_t n = l.as.l->len;
    if (n == 0) return hua_text_lit("");
    size_t lsep = strlen(sep.as.t);
    bool all_text = true;
    size_t tot = (size_t)(n - 1) * lsep;
    for (int64_t i = 0; i < n; i++) {
        HuaVal it = l.as.l->items[i];
        if (it.tag == HUA_TEXT && it.as.t) {
            tot += strlen(it.as.t);
        } else {
            all_text = false;
            break;
        }
    }
    if (all_text) {
        if (tot > (size_t)HUA_MAX_TEXT * 8) hua_fault("R809", "text too long (join makes more than 1073741824 bytes)");
        HuaStr* hs = (HuaStr*)xmalloc(sizeof(HuaStr) + tot + 1);
        hs->rc = 1;
        hs->cap = (int64_t)tot;
        hs->len = (int64_t)tot;
        char* dst = hs->data;
        for (int64_t i = 0; i < n; i++) {
            if (i > 0 && lsep) { memcpy(dst, sep.as.t, lsep); dst += lsep; }
            const char* p = l.as.l->items[i].as.t;
            size_t lp = strlen(p);
            if (lp) { memcpy(dst, p, lp); dst += lp; }
        }
        *dst = '\0';
        HuaVal out = {0};
        out.tag = HUA_TEXT;
        out.as.t = hs->data;
        return hua_track(out);
    }
    SB sb = {0};
    sb_str(&sb, "");
    for (int64_t i = 0; i < n; i++) {
        if (i > 0) sb_str(&sb, sep.as.t);
        HuaVal s = hua_to_text(l.as.l->items[i]);
        sb_str(&sb, s.as.t);
    }
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}

bool hua_list_contains(HuaVal l, HuaVal item) {
    NEED_LIST(l);
    for (int64_t i = 0; i < l.as.l->len; i++) {
        if (hua_eq(l.as.l->items[i], item)) return true;
    }
    return false;
}

/* Map ops */
int64_t hua_map_len(HuaVal m) { NEED_MAP(m); return m.as.m->len; }

HuaVal hua_map_get(HuaVal m, HuaVal k) {
    NEED_MAP(m);
    int64_t i = map_find_idx(m.as.m, k);
    if (i >= 0) return hua_hold(m.as.m->entries[i].val);
    return hua_absent();
}

HuaVal hua_map_at(HuaVal m, HuaVal k) {
    NEED_MAP(m);
    int64_t i = map_find_idx(m.as.m, k);
    if (i >= 0) return hua_clone(m.as.m->entries[i].val);
    hua_fault("R804", "key is not in the map");
    return hua_nothing();
}

void hua_map_set(HuaVal* m, HuaVal k, HuaVal v) {
    if (m->tag != HUA_MAP || !m->as.m) hua_tag_fault("a map", *m);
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
    if (mp->top >= mp->cap) {
        int64_t nc = mp->cap ? mp->cap * 2 : 8;
        mp->entries = (HuaMapEntry*)xrealloc(mp->entries, (size_t)nc * sizeof(HuaMapEntry));
        mp->cap = nc;
    }
    int64_t new_idx = mp->top;
    mp->entries[new_idx].key = hua_own(k);
    mp->entries[new_idx].val = nv;
    mp->len++;
    mp->top++;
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
    NEED_MAP(m);
    return map_find_idx(m.as.m, k) >= 0;
}

HuaVal hua_map_keys(HuaVal m) {
    NEED_MAP(m);
    HuaVal list = hua_list_new();
    MAP_FLAT(m.as.m);
    for (int64_t i = 0; i < m.as.m->len; i++) hua_list_add(&list, m.as.m->entries[i].key);
    return list;
}

HuaVal hua_map_values(HuaVal m) {
    NEED_MAP(m);
    HuaVal list = hua_list_new();
    MAP_FLAT(m.as.m);
    for (int64_t i = 0; i < m.as.m->len; i++) hua_list_add(&list, m.as.m->entries[i].val);
    return list;
}

/* Windows paths, names and arguments are UTF-8 inside Hooah and UTF-16 for the system: widen before every path call. */
#ifdef _WIN32
static wchar_t* fs_wide(const char* s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s ? s : "", -1, w, n);
    return w;
}

/* A file path for the system. Windows stops at 260 characters unless the full path carries the \\?\ prefix, so a long one is
   made absolute and prefixed (\\?\UNC\ for a share). Short paths are passed on unchanged. */
static wchar_t* path_wide(const char* s) {
    wchar_t* w = fs_wide(s);
    DWORD n = GetFullPathNameW(w, 0, NULL, NULL);
    if (n < 248 || wcsncmp(w, L"\\\\?\\", 4) == 0) return w;
    wchar_t* full = (wchar_t*)xmalloc(((size_t)n + 8) * sizeof(wchar_t));
    DWORD got = GetFullPathNameW(w, n, full + 8, NULL);
    if (got == 0 || got >= n) { xfree(full); return w; }
    bool unc = full[8] == L'\\' && full[9] == L'\\';
    const wchar_t* head = unc ? L"\\\\?\\UNC" : L"\\\\?\\";
    size_t hl = wcslen(head), skip = unc ? 1 : 0;
    wchar_t* out = (wchar_t*)xmalloc((hl + got + 8) * sizeof(wchar_t));
    wcscpy(out, head);
    wcscpy(out + hl, full + 8 + skip);
    xfree(full);
    xfree(w);
    return out;
}

/* UTF-16 to a UTF-8 string from plain malloc (never freed: used for the arguments); NULL on failure. */
static char* rt_utf8_malloc(const wchar_t* w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    char* b = (char*)malloc((size_t)n);
    if (!b) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, b, n, NULL, NULL);
    return b;
}
#endif

/* fopen with a UTF-8 path: on Windows widen it and use _wfopen; elsewhere plain fopen. */
static FILE* rt_fopen(const char* path, const char* mode) {
#ifdef _WIN32
    wchar_t* wp = path_wide(path);
    wchar_t wm[8] = { 0 };
    for (int i = 0; i < 7 && mode[i]; i++) wm[i] = (wchar_t)mode[i];
    FILE* f = _wfopen(wp, wm);
    xfree(wp);
    return f;
#else
    return fopen(path, mode);
#endif
}

/* For writing: `append` adds to the end, else the file becomes empty. A file that is not there is made, but never through a link that leads
   nowhere: that would make a file at whatever place the link names, which may be outside the folder the program checked. NULL on failure,
   with *dangling set when that was the reason. */
static FILE* rt_fopen_put(const char* path, bool append, bool* dangling) {
    *dangling = false;
#ifdef _WIN32
    wchar_t* w = path_wide(path);
    DWORD a = GetFileAttributesW(w);   /* looks at the link itself */
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT)) {
        HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        else if (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND) *dangling = true;
    }
    FILE* f = *dangling ? NULL : _wfopen(w, append ? L"ab" : L"wb");
    xfree(w);
    return f;
#else
    int how = O_WRONLY | (append ? O_APPEND : O_TRUNC);
    int fd = open(path, how);
    if (fd < 0 && errno == ENOENT) {
        fd = open(path, how | O_CREAT | O_EXCL, 0666);   /* O_EXCL never goes through a link */
        if (fd < 0 && errno == EEXIST) {
            struct stat st;
            fd = open(path, how);   /* made by someone else in between */
            if (fd < 0 && errno == ENOENT && lstat(path, &st) == 0 && S_ISLNK(st.st_mode)) *dangling = true;
        }
    }
    if (fd < 0) return NULL;
    FILE* f = fdopen(fd, append ? "ab" : "wb");
    if (!f) close(fd);
    return f;
#endif
}
#define DANGLING_WHY "it is a link to a file that does not exist"

/* System */
static int g_argc = 0;
static char** g_argv = NULL;

/* Standard output is a pipe: another program is reading it, so every print is handed over at once (C07). A file is handed over
   about ten times a second by a thread started at the first print, so what was printed is there to read while the program
   works or waits, and stays if it is killed; a flush at every print made 300,000 prints 4.6x slower. A console keeps the C
   library's own buffering. */
static bool g_out_pipe = false, g_out_file = false, g_out_flushing = false;
#ifdef _WIN32
static DWORD WINAPI out_flusher(LPVOID arg) {
    (void)arg;
    for (;;) { Sleep(100); fflush(stdout); }
}
#else
static void* out_flusher(void* arg) {
    (void)arg;
    for (;;) {
        struct timespec t = { 0, 100 * 1000 * 1000 };
        nanosleep(&t, NULL);
        fflush(stdout);
    }
    return NULL;
}
#endif
static void out_sent(void) {
    if (g_out_pipe) { fflush(stdout); return; }
    if (!g_out_file || g_out_flushing) return;
    g_out_flushing = true;
#ifdef _WIN32
    HANDLE th = CreateThread(NULL, 0, out_flusher, NULL, 0, NULL);
    if (th) CloseHandle(th); else g_out_pipe = true;   /* no thread: flush at every print instead */
#else
    sigset_t all, was;   /* signals stay with the program's own thread */
    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, &was);
    pthread_t th;
    if (pthread_create(&th, NULL, out_flusher, NULL) == 0) pthread_detach(th); else g_out_pipe = true;
    pthread_sigmask(SIG_SETMASK, &was, NULL);
#endif
}

#ifdef _WIN32
static UINT g_old_out_cp = 0, g_old_in_cp = 0;
static void rt_restore_console_cp(void) {
    if (g_old_out_cp) SetConsoleOutputCP(g_old_out_cp);
    if (g_old_in_cp) SetConsoleCP(g_old_in_cp);
}
#endif

#ifndef _WIN32
static void rt_on_xfsz(int sig) { (void)sig; }
#endif

void hua_sys_init(int argc, char** argv) {
    hua_stack_init();
    g_argc = argc;
    g_argv = argv;
#ifndef _WIN32
    /* A write past the file-size limit must answer an error, not end the program (B98). A handler, not SIG_IGN: exec puts a
       caught signal back to its default, so every program started from here gets the default. Already ignored: left so. */
    {
        struct sigaction was, sa;
        if (sigaction(SIGXFSZ, NULL, &was) == 0 && was.sa_handler == SIG_DFL) {
            memset(&sa, 0, sizeof sa);
            sa.sa_handler = rt_on_xfsz;
            sa.sa_flags = SA_RESTART;
            sigaction(SIGXFSZ, &sa, NULL);
        }
    }
#endif
#ifdef _WIN32
    /* Bytes in, bytes out: text mode would turn every "\n" into "\r\n" and read Ctrl-Z as end of input, so redirected output
       was not byte-exact. Binary mode also keeps UTF-8 text untouched. */
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    DWORD out_kind = GetFileType(GetStdHandle(STD_OUTPUT_HANDLE));
    g_out_pipe = out_kind == FILE_TYPE_PIPE;
    g_out_file = out_kind == FILE_TYPE_DISK;
    /* On a console, show and read UTF-8 (all Hooah Text is UTF-8). Both calls fail harmlessly when there is no console
       (output redirected); the old code pages are put back when the program ends so the user's shell is left as it was. */
    {
        UINT oo = GetConsoleOutputCP(), oi = GetConsoleCP();
        if (oo != 0 && oo != CP_UTF8 && SetConsoleOutputCP(CP_UTF8)) g_old_out_cp = oo;
        if (oi != 0 && oi != CP_UTF8 && SetConsoleCP(CP_UTF8)) g_old_in_cp = oi;
        if (g_old_out_cp || g_old_in_cp) atexit(rt_restore_console_cp);
    }
    /* the C runtime hands main() the arguments in the ANSI code page: rebuild them as UTF-8 from the command line */
    int wn = 0;
    LPWSTR* wa = CommandLineToArgvW(GetCommandLineW(), &wn);
    if (wa && wn > 0) {
        char** u = (char**)malloc(((size_t)wn + 1) * sizeof(char*));
        bool ok = u != NULL;
        for (int i = 0; ok && i < wn; i++) {
            u[i] = rt_utf8_malloc(wa[i]);
            if (!u[i]) ok = false;
        }
        if (ok) {
            u[wn] = NULL;
            g_argc = wn;
            g_argv = u;
        }
    }
    if (wa) LocalFree(wa);
#else
    struct stat out_st;
    if (fstat(STDOUT_FILENO, &out_st) == 0) {
        g_out_pipe = S_ISFIFO(out_st.st_mode) || S_ISSOCK(out_st.st_mode);
        g_out_file = S_ISREG(out_st.st_mode);
    }
#endif
}

static HuaVal text_of_raw(const char* p, size_t n);

HuaVal hua_sys_args(void) {
    HuaVal list = hua_list_new();
    for (int i = 1; i < g_argc; i++) hua_list_add(&list, text_of_raw(g_argv[i], strlen(g_argv[i])));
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
            out_sent();
            return;
        }
    }
    HuaVal s = hua_to_text(v);
    printf("%s\n", s.as.t);
    out_sent();
}

/* sys.exit(n): the program ends at once with exit code n (0..255, else fault R814). Output already printed is flushed by exit(). */
void hua_sys_exit(HuaVal code) {
    int64_t n = code.as.i;
    if (n < 0 || n > 255) hua_fault("R814", "exit code outside 0..255");
    fflush(stdout);
    fflush(stderr);
    if (n) g_end_code = (int)n;
    exit((int)n);
}

void hua_sys_warn(HuaVal v) {
    HuaVal s = hua_to_text(v);
    size_t n = strlen(s.as.t);
    char* line = (char*)xmalloc(n + 1);   /* the line in one write: stderr has no buffer, and fprintf there wrote each character by itself on Windows */
    memcpy(line, s.as.t, n);
    line[n] = '\n';
    fwrite(line, 1, n + 1, stderr);
    xfree(line);
}

/* Everything from here to the end of the file. `sz` is what the system says it holds and is only a first guess: /proc and /sys report 0
   or a whole page for files with other contents (B78). A NUL is put after the bytes. NULL when there is more than `max`. */
static char* read_to_end(FILE* f, size_t sz, size_t max, size_t* n) {
    size_t cap = sz + 1, len = 0;   /* one more than the size: a file that holds what it says ends in the first read */
    char* buf = (char*)xmalloc(cap + 1);
    for (;;) {
        len += fread(buf + len, 1, cap - len, f);
        if (len > max) { xfree(buf); return NULL; }
        if (len < cap) break;
        cap = cap < 65536 ? 65536 : cap * 2;
        buf = (char*)xrealloc(buf, cap + 1);
    }
    buf[len] = '\0';
    *n = len;
    return buf;
}

/* `orig` is the path the program gave (what an error names); `path` is where the bytes really are */
/* The length of the UTF-8 sequence that starts at p (of n bytes left), 0 when p does not start a whole and valid one. */
static size_t u8_seq(const unsigned char* p, size_t n) {
    unsigned char c = p[0];
    if (c < 0x80) return 1;
    size_t len = c >= 0xC2 && c <= 0xDF ? 2 : (c >= 0xE0 && c <= 0xEF ? 3 : (c >= 0xF0 && c <= 0xF4 ? 4 : 0));
    if (!len || len > n) return 0;
    for (size_t i = 1; i < len; i++)
        if ((p[i] & 0xC0) != 0x80) return 0;
    if (c == 0xE0 && p[1] < 0xA0) return 0;   /* overlong */
    if (c == 0xED && p[1] > 0x9F) return 0;   /* a surrogate */
    if (c == 0xF0 && p[1] < 0x90) return 0;
    if (c == 0xF4 && p[1] > 0x8F) return 0;   /* past U+10FFFF */
    return len;
}

static bool u8_all(const char* s, size_t n) {
    const unsigned char* p = (const unsigned char*)s;
    for (size_t i = 0; i < n; ) {
        while (n - i >= 8) {   /* eight ASCII bytes at a time: most text is nothing else */
            uint64_t w;
            memcpy(&w, p + i, 8);
            if (w & UINT64_C(0x8080808080808080)) break;
            i += 8;
        }
        if (i >= n) break;
        size_t k = u8_seq(p + i, n - i);
        if (!k) return false;
        i += k;
    }
    return true;
}

#define NOT_UTF8_WHY "the file is not valid UTF-8 text; read it with read_bytes"

/* the whole of an open file, which this closes, as Text or as Bytes */
static HuaVal read_stream(FILE* f, HuaVal orig, bool as_bytes) {
    size_t max = (size_t)SIZE_MAX / 4;
#ifndef _WIN32
    struct stat st0;
    if (fstat(fileno(f), &st0) == 0 && !S_ISREG(st0.st_mode)) max = (size_t)1 << 30;   /* /dev/zero has no end */
#endif
#ifdef _WIN32
    _fseeki64(f, 0, SEEK_END);
    int64_t sz = (int64_t)_ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
#else
    fseeko(f, 0, SEEK_END);
    int64_t sz = (int64_t)ftello(f);
    fseeko(f, 0, SEEK_SET);
#endif
    size_t rd = 0;
    char* buf = sz < 0 || (uint64_t)sz >= (uint64_t)max ? NULL : read_to_end(f, (size_t)sz, max, &rd);
    if (!buf) {
        fclose(f);
        HuaVal fv[2] = { orig, hua_text("the file is too large to read") };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    bool read_bad = ferror(f) != 0;
    fclose(f);
    if (read_bad) {
        xfree(buf);
        HuaVal fv[2] = { orig, hua_text("cannot read the whole file") };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    if (as_bytes) {   /* the file as it is: no BOM removal, NUL bytes kept */
        HuaVal ob = hua_pass(hua_bytes_n(buf, rd));
        xfree(buf);
        return ob;
    }
    const char* text_start = buf;
    if (rd >= 3 && (unsigned char)buf[0] == 0xEF && (unsigned char)buf[1] == 0xBB && (unsigned char)buf[2] == 0xBF) {
        text_start = buf + 3;
    }
    /* Text is NUL-terminated: a file with a NUL byte would be silently cut at the first one, so refuse it */
    if (strlen(text_start) != rd - (size_t)(text_start - buf)) {
        xfree(buf);
        HuaVal fv[2] = { orig, hua_text("the file contains a NUL byte") };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    if (!u8_all(text_start, rd - (size_t)(text_start - buf))) {
        xfree(buf);
        HuaVal fv[2] = { orig, hua_text(NOT_UTF8_WHY) };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    HuaVal out = hua_pass(hua_text(text_start));
    xfree(buf);
    return out;
}

static HuaVal sys_read_impl(HuaVal path, HuaVal orig, bool as_bytes) {
#ifndef _WIN32
    {   /* a folder is not a file: the same NotFound that Windows gives */
        struct stat st0;
        if (stat(path.as.t, &st0) == 0 && S_ISDIR(st0.st_mode)) {
            HuaVal fv0[1] = { orig };
            const char* fn0[1] = { "path" };
            return hua_fail(hua_data("fs.NotFound", 0, 1, fn0, fv0, NULL));
        }
    }
#endif
    FILE* f = rt_fopen(path.as.t, "rb");
    if (!f) {
        HuaVal fv[1] = { orig };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.NotFound", 0, 1, fn, fv, NULL));
    }
    return read_stream(f, orig, as_bytes);
}

static HuaVal sys_read_as(HuaVal path, HuaVal orig) { return sys_read_impl(path, orig, false); }

HuaVal hua_sys_read(HuaVal path) { return sys_read_as(path, path); }

/* these bytes into an open file, which this closes */
static HuaVal write_stream(FILE* f, const void* data, size_t want, HuaVal orig) {
    bool wok = (want == 0 || fwrite(data, 1, want, f) == want) && fflush(f) == 0 && !ferror(f);
    if (fclose(f) != 0) wok = false;
    if (!wok) {   /* a write has truncated the file by now; it is left as it is, nothing else is touched */
        HuaVal fv[2] = { orig, hua_text("cannot write to the file (disk full?)") };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    return hua_pass(hua_nothing());
}

/* The file becomes these bytes, or with `append` they go on the end (what the file holds is not read or rewritten). */
static HuaVal sys_put_raw(HuaVal path, const void* data, size_t want, HuaVal orig, bool append) {
    bool dangling = false;
    FILE* f = rt_fopen_put(path.as.t, append, &dangling);
    if (!f) {
        HuaVal fv[2] = { orig, hua_text(dangling ? DANGLING_WHY : "cannot write file") };
        const char* fn[2] = { "path", "reason" };
        return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
    }
    return write_stream(f, data, want, orig);
}

static HuaVal sys_write_raw(HuaVal path, const void* data, size_t want, HuaVal orig) {
    return sys_put_raw(path, data, want, orig, false);
}

static HuaVal sys_write_as(HuaVal path, HuaVal content, HuaVal orig) {
    return sys_write_raw(path, content.as.t, strlen(content.as.t), orig);
}

HuaVal hua_sys_write(HuaVal path, HuaVal content) { return sys_write_as(path, content, path); }

HuaVal hua_fs_exists(HuaVal path) {
#ifdef _WIN32
    /* a file, as before (a folder was never "exists" here); wide so a non-ASCII name is found */
    wchar_t* w = path_wide(path.as.t);
    DWORD a = GetFileAttributesW(w);
    xfree(w);
    return hua_bool(a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY));
#else
    /* a file, like on Windows: a folder is not "exists" here */
    struct stat st;
    return hua_bool(stat(path.as.t, &st) == 0 && !S_ISDIR(st.st_mode));
#endif
}

static int g_test_pass = 0;
static int g_test_fail = 0;
/* `hua test` prints a failing example and the summary line; a PASS line per example only when HUA_TEST_VERBOSE is set (hua test -v, and hua patch). */
static bool test_verbose(void) {
    const char* v = getenv("HUA_TEST_VERBOSE");
    return v != NULL && v[0] != '\0' && v[0] != '0';
}

/* A label may carry a second line after '\n' (the first body line of the rule under the example, 1.8): PASS lines show only the first,
   a FAIL line is followed by the second, indented. */
static int test_head_len(const char* label) {
    const char* nl = strchr(label, '\n');
    return nl ? (int)(nl - label) : (int)strlen(label);
}
static void test_snippet(const char* label) {
    const char* nl = strchr(label, '\n');
    if (nl && nl[1] && nl[1] != '\n') {
        const char* nl2 = strchr(nl + 1, '\n');   /* a third line (the example, group 14) is printed only for a fault */
        printf("  %.*s\n", nl2 ? (int)(nl2 - nl - 1) : (int)strlen(nl + 1), nl + 1);
    }
}
/* the example as written (the label's third line), or NULL */
static const char* test_example(const char* label) {
    const char* nl = strchr(label, '\n');
    if (!nl) return NULL;
    const char* nl2 = strchr(nl + 1, '\n');
    return (nl2 && nl2[1]) ? nl2 + 1 : NULL;
}

void hua_test_assert(bool ok, const char* label) {
    if (ok) {
        g_test_pass++;
        if (test_verbose()) printf("PASS %.*s\n", test_head_len(label), label);
    } else {
        g_test_fail++;
        printf("FAIL %.*s\n", test_head_len(label), label);
        test_snippet(label);
    }
}

void hua_test_assert_eq(HuaVal got, HuaVal want, const char* label) {
    bool ok = hua_eq(got, want);
    if (ok) {
        g_test_pass++;
        if (test_verbose()) printf("PASS %.*s\n", test_head_len(label), label);
        return;
    }
    g_test_fail++;
    HuaVal g = hua_to_text(got), w = hua_to_text(want);
    printf("FAIL %.*s: got %s, expected %s\n", test_head_len(label), label,
           (g.tag == HUA_TEXT && g.as.t) ? g.as.t : "?",
           (w.tag == HUA_TEXT && w.as.t) ? w.as.t : "?");
    test_snippet(label);
}

static int64_t g_test_depth0 = 0;
static size_t g_test_pend0 = 0;
static size_t g_test_temp0 = 0;
static size_t test_pend_len(void);
static void test_pend_reset(size_t n);

/* Per-example watchdog for `hua test` / `hua patch` (HUA_TEST_TIMEOUT seconds, default 30, 0 = none). */
static const char* g_tw_file = NULL;
static int g_tw_line = 0;
static int g_tw_active = 0;
static int64_t g_tw_start_ms = 0;
static int64_t g_tw_limit_ms = -1;
static char g_tw_limit_str[32] = "30";
static int g_tw_inited = 0;
#ifdef _WIN32
static CRITICAL_SECTION g_tw_lock;
static int64_t tw_now_ms(void) { return (int64_t)GetTickCount64(); }
static DWORD WINAPI tw_thread(LPVOID arg) {
    (void)arg;
    for (;;) {
        Sleep(50);
        EnterCriticalSection(&g_tw_lock);
        if (g_tw_active && (tw_now_ms() - g_tw_start_ms) >= g_tw_limit_ms) {
            const char* f = g_tw_file ? g_tw_file : "entry";
            int ln = g_tw_line;
            LeaveCriticalSection(&g_tw_lock);
            fflush(stdout);
            fprintf(stderr, "hua: example at %s:%d did not finish in %ss (a loop or recursion that does not end?); set HUA_TEST_TIMEOUT=<seconds> to change the limit, 0 = none\n", f, ln, g_tw_limit_str);
            fflush(stderr);
            ExitProcess(124);
        }
        LeaveCriticalSection(&g_tw_lock);
    }
    return 0;
}
#else
static pthread_mutex_t g_tw_lock = PTHREAD_MUTEX_INITIALIZER;
static int64_t tw_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000LL + (int64_t)(ts.tv_nsec / 1000000LL);
}
static void* tw_thread(void* arg) {
    (void)arg;
    struct timespec req;
    req.tv_sec = 0;
    req.tv_nsec = 50000000L;
    for (;;) {
        nanosleep(&req, NULL);
        pthread_mutex_lock(&g_tw_lock);
        if (g_tw_active && (tw_now_ms() - g_tw_start_ms) >= g_tw_limit_ms) {
            const char* f = g_tw_file ? g_tw_file : "entry";
            int ln = g_tw_line;
            pthread_mutex_unlock(&g_tw_lock);
            fflush(stdout);
            fprintf(stderr, "hua: example at %s:%d did not finish in %ss (a loop or recursion that does not end?); set HUA_TEST_TIMEOUT=<seconds> to change the limit, 0 = none\n", f, ln, g_tw_limit_str);
            fflush(stderr);
            _exit(124);
        }
        pthread_mutex_unlock(&g_tw_lock);
    }
    return NULL;
}
#endif
static void tw_lock(void) {
#ifdef _WIN32
    EnterCriticalSection(&g_tw_lock);
#else
    pthread_mutex_lock(&g_tw_lock);
#endif
}
static void tw_unlock(void) {
#ifdef _WIN32
    LeaveCriticalSection(&g_tw_lock);
#else
    pthread_mutex_unlock(&g_tw_lock);
#endif
}
static void tw_init(void) {
    if (g_tw_inited) return;
    g_tw_inited = 1;
    const char* s = getenv("HUA_TEST_TIMEOUT");
    if (!s || !*s) s = getenv("HUA_FUZZ_TIMEOUT");
    if (!s || !*s) s = "30";
    char* end = NULL;
    double sec = strtod(s, &end);
    if (end == s || sec <= 0.0) {
        g_tw_limit_ms = 0;
        return;
    }
    g_tw_limit_ms = (int64_t)(sec * 1000.0 + 0.5);
    if (g_tw_limit_ms < 1) g_tw_limit_ms = 1;
    snprintf(g_tw_limit_str, sizeof(g_tw_limit_str), "%s", s);
#ifdef _WIN32
    InitializeCriticalSection(&g_tw_lock);
    HANDLE th = CreateThread(NULL, 0, tw_thread, NULL, 0, NULL);
    if (th) CloseHandle(th);
#else
    pthread_t th;
    if (pthread_create(&th, NULL, tw_thread, NULL) == 0) pthread_detach(th);
#endif
}
void hua_test_watch(const char* file, int line) {
    tw_init();
    if (g_tw_limit_ms <= 0) return;
    tw_lock();
    g_tw_file = file;
    g_tw_line = line;
    g_tw_start_ms = tw_now_ms();
    g_tw_active = 1;
    tw_unlock();
}
void hua_test_begin(jmp_buf* jb) {
    g_test_depth0 = hua_depth;
    g_test_pend0 = test_pend_len();
    hua_test_err[0] = '\0';
    hua_test_loc[0] = '\0';
    rt_handles_mark();
    g_test_temp0 = hua_temp_mark();
    case_begin();
    hua_test_jmp = jb;
}
void hua_test_end(void) {
    hua_test_jmp = NULL;
    g_case_on = false;
    if (g_tw_limit_ms > 0) { tw_lock(); g_tw_active = 0; tw_unlock(); }
}
/* the example `label` faulted: one FAIL line with the fault, then where it happened */
void hua_test_faulted(const char* label) {
    hua_test_jmp = NULL;
    if (g_tw_limit_ms > 0) { tw_lock(); g_tw_active = 0; tw_unlock(); }
    hua_depth = g_test_depth0;
    rt_handles_close_new();
    test_pend_reset(g_test_pend0);
    case_free(g_test_temp0);
    g_test_fail++;
    const char* ex = test_example(label);
    if (ex) printf("FAIL %.*s: %s: %s\n", test_head_len(label), label, ex, hua_test_err[0] ? hua_test_err : "fault");
    else printf("FAIL %.*s: %s\n", test_head_len(label), label, hua_test_err[0] ? hua_test_err : "fault");
    if (hua_test_loc[0]) printf("  %s\n", hua_test_loc);
    test_snippet(label);
}

int hua_test_summary(void) {
    if (g_test_pass + g_test_fail > 0 || (g_fuzz_cases == 0 && g_diff_total == 0)) {
        printf("%d examples: %d passed, %d failed\n", g_test_pass + g_test_fail, g_test_pass, g_test_fail);
        if (g_test_pass + g_test_fail == 0) {
            /* group 23 (audit F15): on stderr. Exit stays 0: decision D5 (exit 1) is held, 7 manifest `pass` fixtures have no examples (docs/AUDIT-silent-ignore.md, Group 23) */
            fflush(stdout);
            fprintf(stderr, "note: no `>>` examples ran, so `hua test` checked nothing here\n");
        }
    }
    if (g_test_fail > 0) {   /* group 15c: tells hua.sh / hua.ps1 an example failed, so `hua test` can end with the `hua diagnose` hint */
        const char* ff = getenv("HUA_TEST_FAILS_FILE");
        if (ff && *ff) { FILE* fp = fopen(ff, "w"); if (fp) { fprintf(fp, "%d\n", g_test_fail); fclose(fp); } }
    }
    if (g_fuzz_cases > 0) {
        if (g_fuzz_warn > 0) {
            printf("fuzz: %d cases, %d failed, %d warnings\n", g_fuzz_cases, g_fuzz_fail, g_fuzz_warn);
        } else {
            printf("fuzz: %d cases, %d failed\n", g_fuzz_cases, g_fuzz_fail);
        }
    }
    if (g_diff_total > 0) {
        if (g_diff_changed == 0)
            printf("diff %s: no change on %d sampled boundary inputs (not a proof)\n", g_diff_rule, g_diff_total);
        else
            printf("diff %s: %d of %d sampled inputs now give a different result (expected when the rule's behavior changed)\n", g_diff_rule, g_diff_changed, g_diff_total);
        for (int i = 0; i < g_diff_sample_count; i++) {
            printf("%s\n", g_diff_samples[i]);
        }
    }
    return (g_test_fail == 0 && g_fuzz_fail == 0) ? 0 : 1;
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

/* one more holder of a box made by make_cap_box (NULL stays NULL) */
static HuaVal* keep_cap_box(HuaVal* box) {
    if (box && ((HuaBox*)box)->rc > 0) ((HuaBox*)box)->rc++;
    return box;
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
    v.as.cap->rng_real = true;   /* every draw comes straight from the operating system (rand_u64) */
    return v;
}

HuaVal hua_io_fake_out(void) {
    HuaVal v = make_cap(CAP_OUT);
    v.as.cap->fake_printed = make_cap_box(hua_list_new());
    v.as.cap->fake_written = make_cap_box(hua_bytes_n("", 0));
    return v;
}

/* out.write_bytes(b): the bytes go to standard output exactly as they are (no newline added, no text conversion; Windows
   standard output is already in binary mode, see hua_sys_init). On a fake, they are kept for out.written. */
void hua_cap_out_write_bytes(HuaVal cap, HuaVal b) {
    NEED_BYTES(b);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_written) {
        HuaVal joined = hua_bytes_concat(*cap.as.cap->fake_written, b);
        HuaVal old = *cap.as.cap->fake_written;
        *cap.as.cap->fake_written = hua_own(joined);
        hua_drop(old);
        return;
    }
    if (b.as.y->len > 0) fwrite(b.as.y->data, 1, (size_t)b.as.y->len, stdout);
    out_sent();
}

HuaVal hua_cap_written(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_written) return *cap.as.cap->fake_written;
    return hua_bytes_n("", 0);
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

/* ---- fs.fake: an in-memory disk that answers like the real one.
   The map holds files under canonical names ("a/b.txt") and every folder as a marker key ending in "/" ("a/", "a/b/"),
   so an empty folder exists and a folder stays after its last file is removed, as on a real disk. The paths the
   program gives are made canonical first: "." and "//" vanish, ".." is resolved (the folder before it must exist),
   a trailing slash means "must be a folder". A path that climbs above the start folder never exists. */
#define FFS_SEP(c) ((c) == '/' || (c) == '\\')

typedef struct { char* p; bool slash; bool bad; } FfsPath;

static bool ffs_root(const char* c) { return c[0] == '\0' || (c[0] == '/' && c[1] == '\0'); }

static bool ffs_has_key(HuaVal mp, const char* key) { return hua_map_contains(mp, hua_text(key)); }

static char* ffs_marker(const char* c) {
    size_t n = strlen(c);
    char* m = (char*)xmalloc(n + 2);
    memcpy(m, c, n);
    m[n] = '/';
    m[n + 1] = '\0';
    return m;
}

static bool ffs_dir(HuaVal mp, const char* c) {
    if (ffs_root(c)) return true;
    char* m = ffs_marker(c);
    bool r = ffs_has_key(mp, m);
    xfree(m);
    return r;
}

static bool ffs_file(HuaVal mp, const char* c) { return !ffs_root(c) && ffs_has_key(mp, c); }

static FfsPath ffs_canon(HuaVal mp, const char* raw, bool check_dd) {
    FfsPath r;
    size_t n = strlen(raw);
    r.slash = n > 0 && FFS_SEP(raw[n - 1]);
    r.bad = (n == 0);
    char* acc = (char*)xmalloc(n + 2);
    size_t al = 0;
    acc[0] = '\0';
    if (n > 0 && FFS_SEP(raw[0])) { acc[0] = '/'; acc[1] = '\0'; al = 1; }
    const char* p = raw;
    while (*p) {
        while (FFS_SEP(*p)) p++;
        if (!*p) break;
        const char* st = p;
        while (*p && !FFS_SEP(*p)) p++;
        size_t cl = (size_t)(p - st);
        if (cl == 1 && st[0] == '.') continue;
        if (cl == 2 && st[0] == '.' && st[1] == '.') {
            if (al == 0) { r.bad = true; continue; }
            if (al == 1 && acc[0] == '/') continue;
            if (check_dd && !ffs_dir(mp, acc)) r.bad = true;
            long i = (long)al - 1;
            while (i >= 0 && acc[i] != '/') i--;
            al = (i < 0) ? 0 : (i == 0 ? 1 : (size_t)i);
            acc[al] = '\0';
            continue;
        }
        if (al > 0 && acc[al - 1] != '/') acc[al++] = '/';
        memcpy(acc + al, st, cl);
        al += cl;
        acc[al] = '\0';
    }
    r.p = acc;
    return r;
}

static char* ffs_parent(const char* c) {
    const char* sl = strrchr(c, '/');
    if (!sl) return xstrdup("");
    if (sl == c) return xstrdup("/");
    size_t n = (size_t)(sl - c);
    char* o = (char*)xmalloc(n + 1);
    memcpy(o, c, n);
    o[n] = '\0';
    return o;
}

static const char* ffs_base(const char* c) {
    const char* sl = strrchr(c, '/');
    return sl ? sl + 1 : c;
}

static char* ffs_cat3(const char* a, const char* b, const char* c) {
    size_t la = strlen(a), lb = strlen(b), lc = strlen(c);
    char* o = (char*)xmalloc(la + lb + lc + 1);
    memcpy(o, a, la);
    memcpy(o + la, b, lb);
    memcpy(o + la + lb, c, lc);
    o[la + lb + lc] = '\0';
    return o;
}

static void ffs_put_marker(HuaVal* mp, const char* c) {
    if (ffs_root(c)) return;
    char* m = ffs_marker(c);
    hua_map_set(mp, hua_text(m), hua_text(""));
    xfree(m);
}

/* the folders for every part of c (c itself only when `self`); false when a file is in the way */
static bool ffs_mkdirs(HuaVal* mp, const char* c, bool self) {
    size_t n = strlen(c);
    for (size_t i = 1; i <= n; i++) {
        if (c[i] == '/' || c[i] == '\0') {
            if (c[i] == '\0' && !self) break;
            char* pre = (char*)xmalloc(i + 1);
            memcpy(pre, c, i);
            pre[i] = '\0';
            if (!ffs_root(pre)) {
                if (ffs_file(*mp, pre)) { xfree(pre); return false; }
                if (!ffs_dir(*mp, pre)) ffs_put_marker(mp, pre);
            }
            xfree(pre);
        }
    }
    return true;
}

/* any key below folder c (its own marker does not count) */
static bool ffs_has_children(HuaVal mp, const char* c) {
    char* pre = ffs_marker(c);
    if (c[0] == '/' && c[1] == '\0') pre[1] = '\0';
    size_t pl = strlen(pre);
    bool found = false;
    MAP_FLAT(mp.as.m);
    for (int64_t i = 0; i < mp.as.m->len && !found; i++) {
        const char* k = mp.as.m->entries[i].key.as.t;
        if (k && strncmp(k, pre, pl) == 0 && k[pl] != '\0') found = true;
    }
    xfree(pre);
    return found;
}

/* Modification stamps of the fake disk: a counter that rises with every write, so only the ORDER of two stamps means
   something (a file that was seeded and never written has stamp 0). They are kept in a map under the key "" (never a path,
   and ffs_list skips it), so a read_only handle on the same disk shares them. */
/* the stamp map, OWNED by the caller (hua_drop it when done) */
static HuaVal ffs_stamps(HuaVal mp) {
    HuaVal o = hua_map_get(mp, hua_text(""));
    if (o.as.opt.has && o.as.opt.inner->tag == HUA_MAP) return hua_own(*o.as.opt.inner);
    return hua_own(hua_map_new());   /* a new map is also held by the temporary list: take our own reference */
}

static int64_t ffs_mtime(HuaVal mp, const char* c) {
    HuaVal sm = ffs_stamps(mp);
    HuaVal o = hua_map_get(sm, hua_text(c));
    int64_t t = (o.as.opt.has && o.as.opt.inner->tag == HUA_INT) ? o.as.opt.inner->as.i : 0;
    hua_drop(sm);
    return t;
}

/* t <= 0 removes the stamp of c; the counter itself is the entry "" of the stamp map */
static void ffs_set_stamp(HuaVal* mpp, const char* c, int64_t t) {
    HuaVal sm = ffs_stamps(*mpp);
    if (t > 0) hua_map_set(&sm, hua_text(c), hua_int(t));
    else if (hua_map_get(sm, hua_text(c)).as.opt.has) hua_map_remove(&sm, hua_text(c));
    hua_map_set(mpp, hua_text(""), sm);
    hua_drop(sm);
}

static void ffs_stamp(HuaVal* mpp, const char* c) {
    HuaVal sm = ffs_stamps(*mpp);
    HuaVal cur = hua_map_get(sm, hua_text(""));
    int64_t n = ((cur.as.opt.has && cur.as.opt.inner->tag == HUA_INT) ? cur.as.opt.inner->as.i : 0) + 1;
    hua_map_set(&sm, hua_text(""), hua_int(n));
    hua_map_set(&sm, hua_text(c), hua_int(n));
    hua_map_set(mpp, hua_text(""), sm);
    hua_drop(sm);
}

HuaVal hua_fs_fake(HuaVal files) {
    HuaVal v = make_cap(CAP_FILES);
    HuaVal mp = hua_map_new();
    if (files.tag == HUA_MAP && files.as.m) {
        MAP_FLAT(files.as.m);
        for (int64_t i = 0; i < files.as.m->len; i++) {
            const char* k = files.as.m->entries[i].key.as.t;
            if (!k) continue;
            FfsPath cp = ffs_canon(mp, k, false);
            if (!cp.bad && !ffs_root(cp.p)) {
                ffs_mkdirs(&mp, cp.p, cp.slash);
                if (!cp.slash) hua_map_set(&mp, hua_text(cp.p), files.as.m->entries[i].val);
            }
            xfree(cp.p);
        }
    }
    v.as.cap->fake_files = make_cap_box(mp);
    v.as.cap->root_dir = xstrdup(".");
    return v;
}

static HuaVal ffs_fail_path(const char* tag, HuaVal path) {
    HuaVal fv[1] = { path };
    const char* fn[1] = { "path" };
    return hua_fail(hua_data(tag, 0, 1, fn, fv, NULL));
}

static HuaVal ffs_failed(HuaVal path, const char* why) {
    HuaVal fv[2] = { path, hua_text(why) };
    const char* fn[2] = { "path", "reason" };
    return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
}

static HuaVal ffs_read(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    if (c.bad || c.slash || !ffs_file(*mpp, c.p)) r = ffs_fail_path("fs.NotFound", orig);
    else {
        HuaVal stored = *hua_map_get(*mpp, hua_text(c.p)).as.opt.inner;
        if (stored.tag == HUA_BYTES) {   /* written with write_bytes: text only when it has no NUL byte (as on the real disk) */
            const unsigned char* d = stored.as.y ? stored.as.y->data : (const unsigned char*)"";
            size_t n = stored.as.y ? (size_t)stored.as.y->len : 0;
            if (n > 0 && memchr(d, 0, n)) r = ffs_failed(orig, "the file contains a NUL byte");
            else {
                if (n >= 3 && d[0] == 0xEF && d[1] == 0xBB && d[2] == 0xBF) { d += 3; n -= 3; }
                r = u8_all((const char*)d, n) ? hua_pass(hua_text_n((const char*)d, n)) : ffs_failed(orig, NOT_UTF8_WHY);
            }
        } else r = hua_pass(stored);
    }
    xfree(c.p);
    return r;
}

static HuaVal ffs_read_bytes(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    if (c.bad || c.slash || !ffs_file(*mpp, c.p)) r = ffs_fail_path("fs.NotFound", orig);
    else {
        HuaVal stored = *hua_map_get(*mpp, hua_text(c.p)).as.opt.inner;
        if (stored.tag == HUA_BYTES) r = hua_pass(stored);
        else r = hua_pass(hua_bytes_of_text(stored));
    }
    xfree(c.p);
    return r;
}

static HuaVal ffs_write(HuaVal* mpp, const char* full, HuaVal content, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    bool ok = !c.bad && !c.slash && !ffs_root(c.p) && !ffs_dir(*mpp, c.p);
    if (ok) {
        char* par = ffs_parent(c.p);
        ok = ffs_dir(*mpp, par);
        xfree(par);
    }
    if (ok) { hua_map_set(mpp, hua_text(c.p), content); ffs_stamp(mpp, c.p); }
    xfree(c.p);
    return ok ? hua_pass(hua_nothing()) : ffs_failed(orig, "cannot write file");
}

/* The text goes on the end of what the fake file holds, Text or Bytes (as on the real disk); a new file is a write. */
static HuaVal ffs_append(HuaVal* mpp, const char* full, HuaVal content, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    if (c.bad || c.slash || !ffs_file(*mpp, c.p)) { xfree(c.p); return ffs_write(mpp, full, content, orig); }
    HuaVal* at = hua_index_ptr(mpp, hua_text(c.p));
    if (at->tag == HUA_BYTES) hua_set(at, hua_bytes_concat(*at, hua_bytes_of_text(content)));
    else hua_text_append(at, content);
    ffs_stamp(mpp, c.p);
    xfree(c.p);
    return hua_pass(hua_nothing());
}

static bool ffs_exists(HuaVal* mpp, const char* full) {
    FfsPath c = ffs_canon(*mpp, full, true);
    bool r = !c.bad && !c.slash && ffs_file(*mpp, c.p);
    xfree(c.p);
    return r;
}

static HuaVal ffs_list(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full[0] ? full : ".", true);
    if (c.bad || !ffs_dir(*mpp, c.p)) { xfree(c.p); return ffs_fail_path("fs.NotFound", orig); }
    HuaVal names = hua_list_new();
    HuaVal mp = *mpp;
    MAP_FLAT(mp.as.m);
    for (int64_t i = 0; i < mp.as.m->len; i++) {
        const char* k = mp.as.m->entries[i].key.as.t;
        if (!k || !k[0]) continue;
        size_t kl = strlen(k);
        char* kc = xstrdup(k);
        if (kc[kl - 1] == '/' && kl > 1) kc[kl - 1] = '\0';
        char* par = ffs_parent(kc);
        if (strcmp(par, c.p) == 0) {
            HuaVal child = hua_text(ffs_base(kc));
            if (!hua_list_contains(names, child)) hua_list_add(&names, child);
        }
        xfree(par);
        xfree(kc);
    }
    xfree(c.p);
    return hua_pass(hua_list_sorted(names, false));
}

static HuaVal ffs_make_dir(HuaVal* mpp, const char* full, HuaVal orig) {
    if (full[0] == '\0') return hua_pass(hua_nothing());
    /* The real call makes every folder on the way, even ones a later `..` walks back out of
       ("d/../a" creates d and a), so make each raw prefix first. */
    bool ok = true;
    size_t fl = strlen(full);
    for (size_t i = 1; i <= fl && ok; i++) {
        if (!(FFS_SEP(full[i]) || full[i] == '\0')) continue;
        char* pre = (char*)xmalloc(i + 1);
        memcpy(pre, full, i);
        pre[i] = '\0';
        FfsPath pc = ffs_canon(*mpp, pre, false);
        ok = !pc.bad && ffs_mkdirs(mpp, pc.p, true);
        xfree(pc.p);
        xfree(pre);
    }
    return ok ? hua_pass(hua_nothing()) : ffs_failed(orig, "cannot create folder");
}

static HuaVal ffs_remove(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    const char* why = "cannot remove (in use, protected, or a folder that is not empty)";
    if (c.bad) r = ffs_fail_path("fs.NotFound", orig);
    else if (ffs_root(c.p)) r = ffs_failed(orig, why);
    else if (ffs_file(*mpp, c.p)) {
        if (c.slash) r = ffs_fail_path("fs.NotFound", orig);
        else { hua_map_remove(mpp, hua_text(c.p)); ffs_set_stamp(mpp, c.p, 0); r = hua_pass(hua_nothing()); }
    } else if (ffs_dir(*mpp, c.p)) {
        if (ffs_has_children(*mpp, c.p)) r = ffs_failed(orig, why);
        else {
            char* m = ffs_marker(c.p);
            hua_map_remove(mpp, hua_text(m));
            xfree(m);
            r = hua_pass(hua_nothing());
        }
    } else r = ffs_fail_path("fs.NotFound", orig);
    xfree(c.p);
    return r;
}

/* move a file, or a folder with everything in it, from s to d (both canonical, checks already made) */
static void ffs_rename(HuaVal* mpp, const char* s, const char* d, bool is_dir) {
    if (!is_dir) {
        HuaVal val = *hua_map_get(*mpp, hua_text(s)).as.opt.inner;
        int64_t st = ffs_mtime(*mpp, s);
        hua_map_remove(mpp, hua_text(s));
        hua_map_set(mpp, hua_text(d), val);
        ffs_set_stamp(mpp, s, 0);
        ffs_set_stamp(mpp, d, st);
        return;
    }
    char* spre = ffs_marker(s);
    size_t sl = strlen(spre);
    HuaVal keys = hua_list_new();
    MAP_FLAT((*mpp).as.m);
    for (int64_t i = 0; i < (*mpp).as.m->len; i++) {
        const char* k = (*mpp).as.m->entries[i].key.as.t;
        if (k && strncmp(k, spre, sl) == 0) hua_list_add(&keys, hua_text(k));
    }
    for (int64_t i = 0; i < keys.as.l->len; i++) {
        const char* k = keys.as.l->items[i].as.t;
        HuaVal val = *hua_map_get(*mpp, hua_text(k)).as.opt.inner;
        int64_t st = ffs_mtime(*mpp, k);
        hua_map_remove(mpp, hua_text(k));
        char* nk = ffs_cat3(d, "/", k + sl);
        hua_map_set(mpp, hua_text(nk), val);
        ffs_set_stamp(mpp, k, 0);
        ffs_set_stamp(mpp, nk, st);
        xfree(nk);
    }
    ffs_put_marker(mpp, d);
    xfree(spre);
}

/* replace: also a file already at d is replaced (never a folder). move: nothing is replaced. */
static HuaVal ffs_move(HuaVal* mpp, const char* sfull, const char* dfull, HuaVal orig, bool replace) {
    FfsPath s = ffs_canon(*mpp, sfull, true);
    FfsPath d = ffs_canon(*mpp, dfull, true);
    HuaVal r = hua_pass(hua_nothing());
    bool s_file = !s.bad && ffs_file(*mpp, s.p);
    bool s_dir = !s.bad && ffs_dir(*mpp, s.p);
    bool d_file = !d.bad && ffs_file(*mpp, d.p);   /* with or without a trailing slash: the real move says "already exists" too */
    bool d_dir = !d.bad && ffs_dir(*mpp, d.p);
    const char* mv = replace ? "cannot replace (is the destination folder there?)" : "cannot move (is the destination folder there?)";
    if (!s_dir && !(s_file && !s.slash)) r = ffs_fail_path("fs.NotFound", orig);
    else if (replace && strcmp(sfull, dfull) == 0) r = hua_pass(hua_nothing());   /* the same text twice is a no-op, file or folder (as on the real disk) */
    else if (replace && d_dir) r = ffs_failed(orig, "the destination is a folder");
    else if (replace && s_dir) r = ffs_failed(orig, "replace moves files, not folders");
    else if (!replace && (d_file || d_dir)) r = ffs_failed(orig, "the destination already exists");
    else {
        bool ok = !d.bad && !ffs_root(s.p) && !ffs_root(d.p);
        if (ok) {
            char* par = ffs_parent(d.p);
            ok = ffs_dir(*mpp, par);
            xfree(par);
        }
        if (ok && !s_dir && d.slash) ok = false;
        if (ok && s_dir) {
            char* pre = ffs_marker(s.p);
            if (strncmp(d.p, pre, strlen(pre)) == 0) ok = false;
            xfree(pre);
        }
        if (!ok) r = ffs_failed(orig, mv);
        else ffs_rename(mpp, s.p, d.p, s_dir);
    }
    xfree(s.p);
    xfree(d.p);
    return r;
}

/* append_text on a fake disk: parent folders are made, then the text goes on the end (like the real one) */
static HuaVal ffs_append_text(HuaVal* mpp, const char* full, HuaVal content, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    const char* opn = "cannot open the file to append";
    if (c.bad || ffs_root(c.p)) { r = ffs_failed(orig, opn); xfree(c.p); return r; }
    char* par = c.slash ? xstrdup(c.p) : ffs_parent(c.p);
    bool ok = ffs_mkdirs(mpp, par, true);
    xfree(par);
    if (!ok) r = ffs_failed(orig, "cannot create folder");
    else if (c.slash || ffs_dir(*mpp, c.p)) r = ffs_failed(orig, opn);
    else {
        HuaVal prev = ffs_file(*mpp, c.p) ? *hua_map_get(*mpp, hua_text(c.p)).as.opt.inner : hua_text("");
        hua_map_set(mpp, hua_text(c.p), hua_text_cat(prev, content));
        ffs_stamp(mpp, c.p);
        r = hua_pass(hua_nothing());
    }
    xfree(c.p);
    return r;
}

HuaVal hua_fs_fake_read(HuaVal files) {
    HuaVal v = hua_fs_fake(files);
    v.as.cap->read_only = true;
    return v;
}

/* A capability scoped to a folder may not leave it: no `..` that climbs out, no symlink or junction that points outside, and an
   absolute path only when it is inside the folder (abs_in_root turns it into the path from the folder first). */
static bool rel_leaves_root(const char* rel) {
    if (!rel) return false;
    if (rel[0] == '/' || rel[0] == '\\') return true;
    if (rel[0] && rel[1] == ':') return true;
    int depth = 0;
    const char* p = rel;
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        const char* start = p;
        while (*p && *p != '/' && *p != '\\') p++;
        size_t n = (size_t)(p - start);
        if (n == 2 && start[0] == '.' && start[1] == '.') {
            depth--;
            if (depth < 0) return true;
        } else if (!(n == 1 && start[0] == '.')) {
            depth++;
        }
    }
    return false;
}

#ifdef _WIN32
/* The real, final path of an existing file or folder (junctions and symlinks followed). NULL when it does not exist. */
static wchar_t* win_final_path(const wchar_t* w) {
    HANDLE h = CreateFileW(w, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, VOLUME_NAME_DOS);
    wchar_t* out = NULL;
    if (n > 0) {
        out = (wchar_t*)malloc(((size_t)n + 2) * sizeof(wchar_t));
        if (out && GetFinalPathNameByHandleW(h, out, n + 1, VOLUME_NAME_DOS) == 0) { free(out); out = NULL; }
    }
    CloseHandle(h);
    return out;
}

/* False when `full` (or, for a file not made yet, the nearest folder above it that exists) resolves outside `root`.
   This is what stops a junction or symlink inside the folder from pointing out of it. It fails closed: a root that exists
   but cannot be opened, or a path with no existing part that can be resolved, is a fault. A root that does not exist at
   all has nothing below it to reach through a link, so access to it is left to the file operation (NotFound, or created). */
static bool win_confine(const char* root, const char* full) {
    wchar_t* wr = path_wide(root);
    wchar_t* rr = win_final_path(wr);
    if (!rr) {
        DWORD a = GetFileAttributesW(wr);
        xfree(wr);
        if (a == INVALID_FILE_ATTRIBUTES) return true;
        return false;
    }
    xfree(wr);
    wchar_t* wf = path_wide(full);
    size_t n = wcslen(wf);
    wchar_t* rf = win_final_path(wf);
    while (!rf && n > 0) {   /* a file not made yet: resolve the nearest folder above it that exists */
        while (n > 0 && (wf[n - 1] == L'/' || wf[n - 1] == L'\\')) n--;
        while (n > 0 && wf[n - 1] != L'/' && wf[n - 1] != L'\\') n--;
        while (n > 0 && (wf[n - 1] == L'/' || wf[n - 1] == L'\\')) n--;
        if (n == 0) break;
        wf[n] = L'\0';
        rf = win_final_path(wf);
    }
    xfree(wf);
    bool ok = false;
    if (rf) {
        size_t m = wcslen(rr);
        while (m > 0 && rr[m - 1] == L'\\') m--;
        ok = _wcsnicmp(rf, rr, m) == 0 && (rf[m] == L'\0' || rf[m] == L'\\');
        free(rf);
    }
    free(rr);
    return ok;
}
#endif

/* What is left of `p` below the folder `dir`, both absolute and compared name by name ("." and doubled separators skipped, `..` kept as it
   is); NULL when `p` does not start with `dir`. `back` says whether `\\` separates names too. */
static const char* path_below(const char* dir, const char* p, bool back) {
#define PB_SEP(c) ((c) == '/' || (back && (c) == '\\'))
    const char* q[2] = { dir, p };
    for (;;) {
        size_t n[2];
        for (int k = 0; k < 2; k++) {
            while (PB_SEP(*q[k]) || (*q[k] == '.' && (q[k][1] == '\0' || PB_SEP(q[k][1])))) q[k]++;
            n[k] = 0;
            while (q[k][n[k]] && !PB_SEP(q[k][n[k]])) n[k]++;
        }
        if (n[0] == 0) return q[1];
        if (n[0] != n[1] || strncmp(q[0], q[1], n[0]) != 0) return NULL;
        q[0] += n[0];
        q[1] += n[1];
    }
#undef PB_SEP
}

#ifdef _WIN32
/* A resolved path without its \\?\ prefix (\\?\UNC\server\x becomes \\server\x), in place. */
static void win_plain(wchar_t* w) {
    if (wcsncmp(w, L"\\\\?\\UNC\\", 8) == 0) { w[6] = L'\\'; memmove(w, w + 6, (wcslen(w + 6) + 1) * sizeof(wchar_t)); }
    else if (wcsncmp(w, L"\\\\?\\", 4) == 0 && w[4] && w[5] == L':') memmove(w, w + 4, (wcslen(w + 4) + 1) * sizeof(wchar_t));
}

/* The full path as Windows reads it (`..` and `.` taken out, `\` between names); nothing on disk is looked at. */
static wchar_t* win_full(const char* s) {
    wchar_t* w = fs_wide(s);
    for (wchar_t* c = w; *c; c++) if (*c == L'/') *c = L'\\';
    win_plain(w);
    DWORD n = GetFullPathNameW(w, 0, NULL, NULL);
    wchar_t* out = (wchar_t*)xmalloc(((size_t)n + 2) * sizeof(wchar_t));
    DWORD got = n ? GetFullPathNameW(w, n + 1, out, NULL) : 0;
    if (got == 0 || got > n) out[0] = L'\0';
    xfree(w);
    return out;
}

static const wchar_t* win_below(const wchar_t* dir, const wchar_t* p) {
    size_t m = wcslen(dir);
    while (m > 0 && dir[m - 1] == L'\\') m--;
    if (m == 0 || _wcsnicmp(dir, p, m) != 0 || (p[m] != L'\0' && p[m] != L'\\')) return NULL;
    p += m;
    while (*p == L'\\') p++;
    return p;
}
#endif

/* An absolute path given to a capability limited to `root`: the path from `root` (malloc'd by xmalloc, "." for the folder itself), or NULL when it is
   not inside. First as written, then with the links in the folder part resolved (never the last name, so info still sees a link). The
   caller checks the answer like any relative path, so this can only name something below `root`. */
static char* abs_in_root(const char* root, const char* p, bool fake) {
    char* out = NULL;
    const char* rest;
    if (fake) {
        rest = path_below(root, p, true);
        if (!FFS_SEP(root[0]) || !FFS_SEP(p[0]) || !rest) return NULL;
        return xstrdup(*rest ? rest : ".");
    }
#ifdef _WIN32
    wchar_t* wp = win_full(p);
    wchar_t* wr = win_full(root);
    const wchar_t* wrest = win_below(wr, wp);
    wchar_t* joined = NULL;
    if (!wrest) {
        wchar_t* t = path_wide(root);
        wchar_t* rr = win_final_path(t);
        xfree(t);
        if (rr) {
            win_plain(rr);
            wrest = win_below(rr, wp);
            /* resolving looks at the disk, so only on a drive the folder is on: never a share or a device that the path names */
            if (!wrest && wp[0] && wp[1] == L':' && wp[2] == L'\\' && (_wcsnicmp(wp, wr, 2) == 0 || _wcsnicmp(wp, rr, 2) == 0)) {
                size_t e = wcslen(wp);
                while (e > 3 && wp[e - 1] == L'\\') e--;
                size_t b = e;
                while (b > 3 && wp[b - 1] != L'\\') b--;
                wchar_t* par;
                for (;;) {   /* the folder part, or the nearest folder above it that exists */
                    wchar_t keep = wp[b];
                    wp[b] = L'\0';
                    par = win_final_path(wp);
                    wp[b] = keep;
                    if (par || b <= 3) break;
                    b--;
                    while (b > 3 && wp[b - 1] != L'\\') b--;
                }
                if (par) {
                    win_plain(par);
                    size_t pl = wcslen(par);
                    joined = (wchar_t*)xmalloc((pl + wcslen(wp + b) + 2) * sizeof(wchar_t));
                    wcscpy(joined, par);
                    if (pl > 0 && joined[pl - 1] != L'\\') wcscat(joined, L"\\");
                    wcscat(joined, wp + b);
                    free(par);
                    wrest = win_below(rr, joined);
                }
                if (!wrest) {
                    wchar_t* all = win_final_path(wp);
                    if (all) {
                        win_plain(all);
                        const wchar_t* same = win_below(rr, all);
                        if (same && !*same) wrest = L"";
                        free(all);
                    }
                }
            }
            if (wrest) {
                char* u = rt_utf8_malloc(*wrest ? wrest : L".");
                if (u) { out = xstrdup(u); free(u); }
                wrest = NULL;
            }
            free(rr);
        }
    }
    if (wrest) {
        char* u = rt_utf8_malloc(*wrest ? wrest : L".");
        if (u) { out = xstrdup(u); free(u); }
    }
    if (joined) xfree(joined);
    xfree(wp);
    xfree(wr);
    return out;
#else
    if (p[0] != '/') return NULL;
    char cwd[4096], rr[4096], rp[4096];
    if (root[0] == '/') rest = path_below(root, p, false);
    else {
        rest = getcwd(cwd, sizeof cwd) ? path_below(cwd, p, false) : NULL;
        if (rest) rest = path_below(root, rest, false);
    }
    if (rest && !rel_leaves_root(rest)) return xstrdup(*rest ? rest : ".");
    if (!realpath(root, rr)) return NULL;
    size_t e = strlen(p);
    while (e > 1 && p[e - 1] == '/') e--;
    size_t b = e;
    while (b > 0 && p[b - 1] != '/') b--;
    bool dots = (e - b == 1 && p[b] == '.') || (e - b == 2 && p[b] == '.' && p[b + 1] == '.');
    if (!dots) {
        char* par = xstrdup(p);
        par[b] = '\0';
        bool have = realpath(par, rp) != NULL;
        while (!have && errno == ENOENT && b > 1) {   /* the nearest folder above it that exists */
            b--;
            while (b > 0 && p[b - 1] != '/') b--;
            par[b] = '\0';
            have = realpath(par, rp) != NULL;
        }
        if (have) {
            size_t rl = strlen(rp);
            char* joined = (char*)xmalloc(rl + strlen(p + b) + 2);
            sprintf(joined, "%s/%s", rp, p + b);
            rest = path_below(rr, joined, false);
            if (rest) out = xstrdup(*rest ? rest : ".");
            xfree(joined);
        }
        xfree(par);
        if (out) return out;
    }
    if (!realpath(p, rp)) return NULL;
    rest = path_below(rr, rp, false);
    if (rest && (dots || !*rest)) out = xstrdup(*rest ? rest : ".");
    return out;
#endif
}

/* A path that leaves the folder a capability was limited to is never a fault: *denied is set, the result is "" and the
   file call answers Fail(fs.Denied(path)) (or false for exists). */
static HuaVal join_rel_try(const char* root, const char* rel, bool fake, bool* denied) {
    if (!root || strcmp(root, ".") == 0 || root[0] == '\0') return hua_text(rel);
    char* below = NULL;
    if (rel[0] == '/' || rel[0] == '\\' || (rel[0] && rel[1] == ':' && (rel[2] == '/' || rel[2] == '\\'))) {
        below = abs_in_root(root, rel, fake);
        if (!below) { *denied = true; return hua_text(""); }
        rel = below;
    }
    if (rel_leaves_root(rel)) { if (below) xfree(below); *denied = true; return hua_text(""); }
    HuaVal full = hua_path_join(hua_text(root), hua_text(rel));
    if (below) xfree(below);
    if (fake) return full;   /* a fake disk has no links, and what is on the real one does not matter to it */
#ifndef _WIN32
    {
        char rr[4096], rf[4096], parent[4096];
        bool have = false;
        if (realpath(full.as.t, rf)) have = true;
        else {
            /* target does not exist: check the nearest folder above it that does (a link there decides where it would be) */
            size_t fl = strlen(full.as.t);
            if (fl >= sizeof parent) { *denied = true; return hua_text(""); }   /* too long to follow */
            memcpy(parent, full.as.t, fl + 1);
            for (char* slash = strrchr(parent, '/'); !have && slash && slash != parent; slash = strrchr(parent, '/')) {
                *slash = '\0';
                have = realpath(parent, rf) != NULL;
            }
        }
        if (have && realpath(root, rr)) {
            size_t n = strlen(rr);
            if (strncmp(rf, rr, n) != 0 || (rf[n] != '\0' && rf[n] != '/' && n > 1)) {   /* n is 1 for "/" only */
                *denied = true;
                return hua_text("");
            }
        }
    }
#else
    if (!win_confine(root, full.as.t)) { *denied = true; return hua_text(""); }
#endif
    return full;
}

/* the capability's own root, or a root that nothing is inside (a read_only("../x") that left its folder) */
static HuaVal cap_join(HuaVal cap, const char* rel, bool* denied) {
    if (cap.as.cap->deny_all) { *denied = true; return hua_text(""); }
    return join_rel_try(cap.as.cap->root_dir, rel, cap.as.cap->fake_files != NULL, denied);
}

#ifdef _WIN32
typedef HANDLE Dh;
#define DH_NONE INVALID_HANDLE_VALUE
#define CF_SEP(c) ((c) == '/' || (c) == '\\')
#else
typedef int Dh;
#define DH_NONE (-1)
#define CF_SEP(c) ((c) == '/')
#endif

/* a place: a name in an open folder ("." is the folder itself). slash: the path ended in a separator, so only a folder fits. via_link: the
   last name was reached through a link. */
typedef struct { Dh dir; char* name; bool slash, via_link; } CfAt;
typedef struct { bool there, dir, link, regular; int64_t size, ms; } CfSt;
typedef enum { CF_FOLLOW, CF_SELF, CF_NOLINK } CfHow;   /* a link as the last name: walk it, or stop at the link itself; CF_NOLINK refuses every link */
typedef enum { CF_R, CF_W, CF_A, CF_NEW } CfMode;
#define CF_OUT 1     /* the path leads out of the folder */
#define CF_BAD (-1)  /* errno says why */
#define CF_MAX_LINKS 40

static void dh_close(Dh d);
static Dh cf_open_folder(const char* path);
static void cf_done(CfAt* a);
static void cf_stat(const CfAt* a, CfSt* st);
static FILE* cf_fopen(const CfAt* a, CfMode mode, int perm);
static int cf_place(Dh folder, const char* text, const char* rel, CfHow how, CfAt* out);
static int cf_enter(const CfAt* a, Dh* out);
static int cf_mkdirs(Dh root, const char* text, const char* rel, CfHow how);
static int cf_find(HuaVal cap, const char* p, CfHow how, CfAt* out);
static char* cf_rel(HuaVal cap, const char* p);
static bool cf_leads_out(HuaVal cap, const char* p);
static bool cf_what(HuaVal cap, const char* p, CfSt* st);
static FILE* cf_reader(HuaVal cap, HuaVal path, HuaVal* fail);
static HuaVal cf_read(HuaVal cap, HuaVal path, bool as_bytes);
static HuaVal cf_write(HuaVal cap, HuaVal path, const void* data, size_t n, bool append);
static HuaVal cf_names(HuaVal cap, HuaVal dir);
static HuaVal cf_make_dir(HuaVal cap, HuaVal dir);
static HuaVal cf_remove(HuaVal cap, HuaVal path);
static HuaVal cf_move(HuaVal cap, HuaVal src, HuaVal dst, bool replace);
static HuaVal cf_copy(HuaVal cap, HuaVal src, HuaVal dst);
static HuaVal cf_info(HuaVal cap, HuaVal path);
static HuaVal cf_sync(HuaVal cap, HuaVal path);
static HuaVal cf_realpath(HuaVal cap, HuaVal path);

/* true for a capability limited to a folder of the real disk: it goes through the cf_ functions (files inside one folder) */
static bool cap_confined(HuaVal cap) {
    return cap.tag == HUA_CAP && cap.as.cap->limited && !cap.as.cap->fake_files;
}

/* Windows only: a name that is not an ordinary file there. A part ending in a dot or a space lands on the name without it, "a:b" is a hidden
   stream of "a", and NUL, CON, COM1 and the rest are devices ("con" waits for the keyboard). Such a path is fs.BadPath, so a program cannot
   write one file and hit another. With an extension ("con.txt") the name is an ordinary file. Other systems and fs.fake take every name. */
static bool win_device_name(const char* p, size_t n) {
    char w[8];
    if (n < 3 || n > 7) return false;
    for (size_t i = 0; i < n; i++) w[i] = (p[i] >= 'A' && p[i] <= 'Z') ? (char)(p[i] + 32) : p[i];
    w[n] = '\0';
    if (!strcmp(w, "nul") || !strcmp(w, "con") || !strcmp(w, "aux") || !strcmp(w, "prn") || !strcmp(w, "conin$") || !strcmp(w, "conout$")) return true;
    if (strncmp(w, "com", 3) && strncmp(w, "lpt", 3)) return false;
    if (n == 4) return w[3] >= '1' && w[3] <= '9';
    return n == 5 && w[3] == '\xC2' && (w[4] == '\xB9' || w[4] == '\xB2' || w[4] == '\xB3');   /* COM with a superscript 1, 2 or 3 */
}
#ifdef _WIN32
static bool win_bad_name(const char* p) {
    if (!p) return false;
    if ((p[0] == '\\' || p[0] == '/') && (p[1] == '\\' || p[1] == '/') && (p[2] == '.' || p[2] == '?') && (p[3] == '\\' || p[3] == '/')) {
        if (p[2] == '.') return true;   /* \\.\ names a device */
        p += 4;
    }
    if (((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':') p += 2;   /* the drive */
    while (*p) {
        size_t n = strcspn(p, "/\\");
        if (n) {
            bool dots = p[0] == '.' && (n == 1 || (n == 2 && p[1] == '.'));
            if (memchr(p, ':', n) || (!dots && (p[n - 1] == '.' || p[n - 1] == ' ')) || win_device_name(p, n)) return true;
        }
        p += n;
        if (*p) p++;
    }
    return false;
}
#endif
static bool fs_bad_name(HuaVal cap, HuaVal p) {
#ifdef _WIN32
    if (cap.tag == HUA_CAP && cap.as.cap && cap.as.cap->fake_files) return false;
    return p.tag == HUA_TEXT && win_bad_name(p.as.t);
#else
    (void)cap; (void)p;
    return false;
#endif
}
static HuaVal fs_badpath(HuaVal path) {
    HuaVal fv[1] = { path };
    const char* fn[1] = { "path" };
    return hua_fail(hua_data("fs.BadPath", 2, 1, fn, fv, NULL));
}
#define WIN_NAME(cap, p) do { if (fs_bad_name(cap, p)) return fs_badpath(p); } while (0)

static HuaVal fs_denied(HuaVal path) {
    HuaVal fv[1] = { path };
    const char* fn[1] = { "path" };
    return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
}

HuaVal hua_cap_read(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (cap.tag != HUA_CAP) return hua_sys_read(path);
    if (cap_confined(cap)) return cf_read(cap, path, false);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    if (cap.as.cap->fake_files) return ffs_read(cap.as.cap->fake_files, full.as.t, path);
    return sys_read_as(full, path);
}

HuaVal hua_cap_write(HuaVal cap, HuaVal path, HuaVal content) {
    WIN_NAME(cap, path);
    if (cap.tag != HUA_CAP) return hua_sys_write(path, content);
    if (cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap_confined(cap)) return cf_write(cap, path, content.as.t, strlen(content.as.t), false);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    if (cap.as.cap->fake_files) return ffs_write(cap.as.cap->fake_files, full.as.t, content, path);
    return sys_write_as(full, content, path);
}

HuaVal hua_cap_read_bytes(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (cap.tag != HUA_CAP) return sys_read_impl(path, path, true);
    if (cap_confined(cap)) return cf_read(cap, path, true);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    if (cap.as.cap->fake_files) return ffs_read_bytes(cap.as.cap->fake_files, full.as.t, path);
    return sys_read_impl(full, path, true);
}

HuaVal hua_cap_write_bytes(HuaVal cap, HuaVal path, HuaVal content) {
    WIN_NAME(cap, path);
    NEED_BYTES(content);
    if (cap.tag != HUA_CAP) return sys_write_raw(path, content.as.y->data, (size_t)content.as.y->len, path);
    if (cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap_confined(cap)) return cf_write(cap, path, content.as.y->data, (size_t)content.as.y->len, false);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    if (cap.as.cap->fake_files) return ffs_write(cap.as.cap->fake_files, full.as.t, content, path);
    return sys_write_raw(full, content.as.y->data, (size_t)content.as.y->len, path);
}

HuaVal hua_cap_exists(HuaVal cap, HuaVal path) {
    if (fs_bad_name(cap, path)) return hua_bool(false);
    if (cap.tag != HUA_CAP) return hua_fs_exists(path);
    if (cap_confined(cap)) {
        CfSt st;
        return hua_bool(cf_what(cap, path.as.t, &st) && !st.dir);
    }
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return hua_bool(false);
    if (cap.as.cap->fake_files) return hua_bool(ffs_exists(cap.as.cap->fake_files, full.as.t));
    return hua_fs_exists(full);
}

/* files.read_only(dir) and files.within(dir): the same files, limited to one folder. A limited one keeps the capability it was made from, so
   what it reaches is always inside that one too (cf_base). */
static HuaVal cap_narrow(HuaVal cap, HuaVal dir, bool read_only) {
    HuaVal v = make_cap(CAP_FILES);
    HuaCap* c = v.as.cap;
    c->limited = true;
    c->read_only = read_only || (cap.tag == HUA_CAP && cap.as.cap->read_only);
    bool den = false;
    if (cap_confined(cap)) {
        char* rel = cf_rel(cap, dir.as.t);
        if (rel) {
            c->root_dir = xstrdup(hua_path_join(hua_text(cap.as.cap->root_dir), hua_text(rel)).as.t);
            c->sub_dir = rel;
            c->narrowed = make_cap_box(cap);
        } else den = true;
    } else {
        HuaVal joined = (cap.tag == HUA_CAP) ? cap_join(cap, dir.as.t, &den) : dir;
        const char* jr = joined.as.t;
        /* "." or "" would mean "no folder limit" to cap_join; "./" keeps the limit */
        if (!den) c->root_dir = xstrdup(jr[0] == '\0' || strcmp(jr, ".") == 0 ? "./" : jr);
        if (cap.tag == HUA_CAP && cap.as.cap->fake_files) {
            HuaBox* bx = (HuaBox*)cap.as.cap->fake_files;
            if (bx->rc > 0) bx->rc++;
            c->fake_files = cap.as.cap->fake_files;
        }
    }
    if (fs_bad_name(cap, dir)) den = true;   /* "sub." would be "sub": every call on the new handle answers Denied */
    if (den) {   /* the folder is outside this one: every call on the new handle answers Denied */
        c->deny_all = true;
        c->root_dir = xstrdup("./");
    }
    return v;
}

HuaVal hua_cap_read_only(HuaVal cap, HuaVal dir) { return cap_narrow(cap, dir, true); }
HuaVal hua_cap_within(HuaVal cap, HuaVal dir) { return cap_narrow(cap, dir, false); }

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
    char* pat8 = rt_utf8_malloc(w);
    wchar_t* lw = path_wide(pat8 ? pat8 : "*");
    free(pat8);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(lw, &fd);
    DWORD fe = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    xfree(lw);
    xfree(w);
    if (h == INVALID_HANDLE_VALUE) {
        if (fe == ERROR_ACCESS_DENIED) return fs_denied(orig);   /* it is there: we may not look */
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
        if (errno == EACCES || errno == EPERM) return fs_denied(orig);   /* EPERM: macOS privacy protection */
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
    WIN_NAME(cap, dir);
    HuaVal names = hua_list_new();
    if (cap_confined(cap)) return cf_names(cap, dir);
    if (cap.tag == HUA_CAP && !cap.as.cap->fake_files) {
        bool den = false;
        HuaVal real = cap_join(cap, dir.as.t, &den);
        if (den) return fs_denied(dir);
        return list_real_dir(real.as.t ? real.as.t : "", dir);
    }
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) return hua_pass(hua_list_sorted(names, false));
    bool den = false;
    HuaVal full = cap_join(cap, dir.as.t, &den);
    if (den) return fs_denied(dir);
    return ffs_list(cap.as.cap->fake_files, full.as.t ? full.as.t : "", dir);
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
static HuaVal fs_win_error(HuaVal path, DWORD e, const char* fallback) {
    if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || e == ERROR_INVALID_NAME || e == ERROR_BAD_PATHNAME || e == ERROR_DIRECTORY)
        return fs_notfound(path);
    return fs_failed(path, fallback);
}
#endif

static bool fs_dir_exists(const char* d) {
#ifdef _WIN32
    wchar_t* w = path_wide(d);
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
    wchar_t* w = path_wide(p);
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
    wchar_t* w = path_wide(d);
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
#ifdef _WIN32
        bool sep = buf[i] == '/' || buf[i] == '\\';
#else
        bool sep = buf[i] == '/';   /* a backslash is an ordinary character in a name, as for every other call */
#endif
        if (sep || buf[i] == '\0') {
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
    wchar_t* w = path_wide(p);
    BOOL ok = fs_dir_exists(p) ? RemoveDirectoryW(w) : DeleteFileW(w);
    DWORD e = ok ? 0 : GetLastError();
    xfree(w);
    if (!ok) return fs_win_error(orig, e, "cannot remove (in use, protected, or a folder that is not empty)");
#else
    if (remove(p) != 0) return fs_failed(orig, "cannot remove (in use, protected, or a folder that is not empty)");
#endif
    return hua_pass(hua_nothing());
}

#ifdef _WIN32
/* Windows folds "d/.." and a trailing "/" away by itself. Linux does not, and the language has one rule for
   both: a `..` needs the folder before it to exist, and a destination may end in a separator only when a folder is being moved (as rename does). */
static bool fs_win_path_strict(const char* p, bool dest) {
    size_t n = strlen(p);
    if (dest && n > 0 && (p[n - 1] == '/' || p[n - 1] == '\\')) return false;
    size_t i = 0;
    while (i < n) {
        while (i < n && (p[i] == '/' || p[i] == '\\')) i++;
        size_t st = i;
        while (i < n && p[i] != '/' && p[i] != '\\') i++;
        if (i - st == 2 && p[st] == '.' && p[st + 1] == '.' && st > 0) {
            size_t e = st;
            while (e > 0 && (p[e - 1] == '/' || p[e - 1] == '\\')) e--;
            if (e > 0) {
                char* pre = (char*)xmalloc(e + 1);
                memcpy(pre, p, e);
                pre[e] = '\0';
                bool ok = fs_dir_exists(pre);
                xfree(pre);
                if (!ok) return false;
            }
        }
    }
    return true;
}
#endif

#ifndef _WIN32
/* the permissions of a new file: 0666 without the umask, which can only be read by setting it */
static int new_file_mode(void) {
    static int plain = -1;
    if (plain < 0) { mode_t um = umask(077); umask(um); plain = 0666 & ~(int)um; }
    return plain;
}

/* "Write a new file, then replace the old one" must not open a private file to everyone or stop a program from running: a source with the
   permissions every new file gets takes those of the file it replaces, before the rename. One that was given others (chmod, files.copy of
   such a file) keeps its own. Returns whether the source was changed; `was` is how it was. */
static bool replace_keeps_mode(const char* s, const char* d, struct stat* was) {
    struct stat old;
    if (lstat(d, &old) != 0 || !S_ISREG(old.st_mode) || lstat(s, was) != 0 || !S_ISREG(was->st_mode)) return false;
    if ((int)(was->st_mode & 07777) != new_file_mode() || (old.st_mode & 0777) == (was->st_mode & 0777)) return false;
    return chmod(s, old.st_mode & 0777) == 0;
}
#endif

/* replace: like move, but a file already at the destination is replaced. A folder at the destination is refused,
   and so is a folder as the source. Same-path replace leaves the file alone. */
static HuaVal real_replace(const char* s, const char* d, HuaVal orig) {
    if (!fs_path_exists(s)) return fs_notfound(orig);
    if (fs_dir_exists(d)) return fs_failed(orig, "the destination is a folder");
    if (fs_dir_exists(s)) return fs_failed(orig, "replace moves files, not folders");
#ifdef _WIN32
    if (!fs_win_path_strict(s, false) || !fs_win_path_strict(d, !fs_dir_exists(s)))
        return fs_failed(orig, "cannot replace (is the destination folder there?)");
    wchar_t* ws = path_wide(s);
    wchar_t* wd = path_wide(d);
    BOOL ok = MoveFileExW(ws, wd, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
    DWORD e = ok ? 0 : GetLastError();
    xfree(ws);
    xfree(wd);
    if (!ok) return fs_win_error(orig, e, "cannot replace (in use, protected, or is the destination folder there?)");
#else
    struct stat was;
    bool changed = replace_keeps_mode(s, d, &was);
    if (rename(s, d) != 0) {
        if (changed) (void)chmod(s, was.st_mode & 07777);
        return fs_failed(orig, "cannot replace (is the destination folder there?)");
    }
#endif
    return hua_pass(hua_nothing());
}

#ifndef _WIN32
/* rename that fails with EEXIST instead of replacing: renameat2(RENAME_NOREPLACE) on Linux, renamex_np(RENAME_EXCL) on
   macOS; where the kernel or file system lacks it, link()+unlink() for a file, and the checked rename for the rest. */
static int hua_rename_noreplace(const char* s, const char* d) {
#if defined(__linux__) && defined(SYS_renameat2)
    if (syscall(SYS_renameat2, AT_FDCWD, s, AT_FDCWD, d, 1u /* RENAME_NOREPLACE */) == 0) return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != ENOTSUP) return -1;
#elif defined(__APPLE__) && defined(RENAME_EXCL)
    if (renamex_np(s, d, RENAME_EXCL) == 0) return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != ENOTSUP) return -1;
#endif
    struct stat st;
    if (lstat(s, &st) == 0 && !S_ISDIR(st.st_mode)) {
        if (link(s, d) == 0) {
            if (unlink(s) != 0 && errno != ENOENT) { /* both names exist now: undo ours */ (void)unlink(d); return -1; }
            return 0;
        }
        if (errno == EEXIST) return -1;
        if (errno != EPERM && errno != EOPNOTSUPP && errno != ENOTSUP && errno != EXDEV && errno != EMLINK) return -1;
    }
    {   struct stat st2;
        if (lstat(d, &st2) == 0) { errno = EEXIST; return -1; }
    }
    return rename(s, d);
}
#endif

/* True when `d` names something that exists, also when it is written with a trailing slash behind a file
   ("a.txt/"): the same answer on every system, so the fake disk can match it. */
static bool fs_path_exists_noslash(const char* d) {
    if (fs_path_exists(d)) return true;
    size_t n = strlen(d);
    if (n < 2 || (d[n - 1] != '/' && d[n - 1] != '\\')) return false;
    while (n > 1 && (d[n - 1] == '/' || d[n - 1] == '\\')) n--;
    char* t = (char*)xmalloc(n + 1);
    memcpy(t, d, n);
    t[n] = '\0';
    bool r = fs_path_exists(t);
    xfree(t);
    return r;
}

static HuaVal real_move(const char* s, const char* d, HuaVal orig) {
    if (!fs_path_exists(s)) return fs_notfound(orig);
    if (fs_path_exists_noslash(d)) return fs_failed(orig, "the destination already exists");
#ifdef _WIN32
    if (!fs_win_path_strict(s, false) || !fs_win_path_strict(d, !fs_dir_exists(s)))
        return fs_failed(orig, "cannot move (is the destination folder there?)");
    wchar_t* ws = path_wide(s);
    wchar_t* wd = path_wide(d);
    BOOL ok = MoveFileExW(ws, wd, MOVEFILE_COPY_ALLOWED);
    DWORD e = ok ? 0 : GetLastError();
    xfree(ws);
    xfree(wd);
    if (!ok) return fs_win_error(orig, e, "cannot move (is the destination folder there?)");
#else
    {   /* never replace a destination that appeared after the check above */
        int rc = hua_rename_noreplace(s, d);
        if (rc != 0) {
            if (errno == EEXIST || errno == ENOTEMPTY) return fs_failed(orig, "the destination already exists");
            return fs_failed(orig, "cannot move (is the destination folder there?)");
        }
    }
#endif
    return hua_pass(hua_nothing());
}

HuaVal hua_cap_append(HuaVal cap, HuaVal path, HuaVal content) {
    WIN_NAME(cap, path);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    NEED_TEXT(content);
    size_t n = strlen(content.as.t);
    if (cap.tag != HUA_CAP) return sys_put_raw(path, content.as.t, n, path, true);
    if (cap_confined(cap)) return cf_write(cap, path, content.as.t, n, true);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    if (cap.as.cap->fake_files) return ffs_append(cap.as.cap->fake_files, full.as.t, content, path);
    return sys_put_raw(full, content.as.t, n, path, true);
}

/* append_text: real append (never rewrites the file), parent folders are made, flushed to the OS on every call so a crash
   loses nothing already written. A fake disk behaves like append. */
HuaVal hua_cap_append_text(HuaVal cap, HuaVal path, HuaVal content) {
    WIN_NAME(cap, path);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag != HUA_CAP) return hua_cap_append(cap, path, content);
    if (cap_confined(cap)) return hua_cap_append(cap, path, content);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    if (cap.as.cap->fake_files) return ffs_append_text(cap.as.cap->fake_files, full.as.t ? full.as.t : "", content, path);
    const char* fp = full.as.t ? full.as.t : "";
    const char* slash = NULL;
    for (const char* q = fp; *q; q++) if (*q == '/' || *q == '\\') slash = q;
    if (slash && slash > fp) {
        char* dir = xstrdup(fp);
        dir[slash - fp] = 0;
        HuaVal r = real_make_dir(dir, path);
        xfree(dir);
        if (r.tag == HUA_RES && !r.as.res.ok) return r;
    }
    bool dangling = false;
    FILE* f = rt_fopen_put(fp, true, &dangling);
    if (dangling) return fs_failed(path, DANGLING_WHY);
    if (!f) {
#ifdef _WIN32
        return fs_win_error(path, GetLastError(), "cannot open the file to append");
#else
        return fs_failed(path, "cannot open the file to append");
#endif
    }
    const char* t = (content.tag == HUA_TEXT && content.as.t) ? content.as.t : "";
    size_t n = strlen(t);
    bool ok = fwrite(t, 1, n, f) == n && fflush(f) == 0;
    if (fclose(f) != 0) ok = false;
    if (!ok) return fs_failed(path, "cannot write to the file");
    return hua_pass(hua_nothing());
}

HuaVal hua_cap_remove(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { path };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap_confined(cap)) return cf_remove(cap, path);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) {
        bool den = false;
        HuaVal full = cap_join(cap, path.as.t, &den);
        if (den) return fs_denied(path);
        return ffs_remove(cap.as.cap->fake_files, full.as.t ? full.as.t : "", path);
    }
    bool den = false;
    HuaVal real = (cap.tag == HUA_CAP) ? cap_join(cap, path.as.t, &den) : path;
    if (den) return fs_denied(path);
    return real_remove(real.as.t ? real.as.t : "", path);
}

HuaVal hua_cap_move(HuaVal cap, HuaVal src, HuaVal dst) {
    WIN_NAME(cap, src);
    WIN_NAME(cap, dst);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { src };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap_confined(cap)) return cf_move(cap, src, dst, false);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) {
        bool den = false, den2 = false;
        HuaVal rs = (cap.tag == HUA_CAP) ? cap_join(cap, src.as.t, &den) : src;
        HuaVal rd = (cap.tag == HUA_CAP) ? cap_join(cap, dst.as.t, &den2) : dst;
        if (den) return fs_denied(src);
        if (den2) return fs_denied(dst);
        return real_move(rs.as.t ? rs.as.t : "", rd.as.t ? rd.as.t : "", src);
    }
    /* fake disk: the same answers as the real move (never replaces what is already there) */
    bool den = false, den2 = false;
    HuaVal fs0 = cap_join(cap, src.as.t, &den);
    HuaVal fd0 = cap_join(cap, dst.as.t, &den2);
    if (den) return fs_denied(src);
    if (den2) return fs_denied(dst);
    return ffs_move(cap.as.cap->fake_files, fs0.as.t ? fs0.as.t : "", fd0.as.t ? fd0.as.t : "", src, false);
}

HuaVal hua_cap_replace(HuaVal cap, HuaVal src, HuaVal dst) {
    WIN_NAME(cap, src);
    WIN_NAME(cap, dst);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { src };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap_confined(cap)) return cf_move(cap, src, dst, true);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) {
        bool den = false, den2 = false;
        HuaVal rs = (cap.tag == HUA_CAP) ? cap_join(cap, src.as.t, &den) : src;
        HuaVal rd = (cap.tag == HUA_CAP) ? cap_join(cap, dst.as.t, &den2) : dst;
        if (den) return fs_denied(src);
        if (den2) return fs_denied(dst);
        const char* cs = rs.as.t ? rs.as.t : "";
        const char* cd = rd.as.t ? rd.as.t : "";
        if (!fs_path_exists(cs)) return fs_notfound(src);
        if (strcmp(cs, cd) == 0) return hua_pass(hua_nothing());
        return real_replace(cs, cd, src);
    }
    bool den = false, den2 = false;
    HuaVal fs0 = cap_join(cap, src.as.t, &den);
    HuaVal fd0 = cap_join(cap, dst.as.t, &den2);
    if (den) return fs_denied(src);
    if (den2) return fs_denied(dst);
    return ffs_move(cap.as.cap->fake_files, fs0.as.t ? fs0.as.t : "", fd0.as.t ? fd0.as.t : "", src, true);
}

HuaVal hua_cap_make_dir(HuaVal cap, HuaVal dir) {
    WIN_NAME(cap, dir);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { dir };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap_confined(cap)) return cf_make_dir(cap, dir);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) {
        bool den = false;
        HuaVal real = (cap.tag == HUA_CAP) ? cap_join(cap, dir.as.t, &den) : dir;
        if (den) return fs_denied(dir);
        return real_make_dir(real.as.t ? real.as.t : "", dir);
    }
    bool den = false;
    HuaVal full = cap_join(cap, dir.as.t, &den);
    if (den) return fs_denied(dir);
    return ffs_make_dir(cap.as.cap->fake_files, full.as.t ? full.as.t : "", dir);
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

HuaVal hua_path_is_absolute(HuaVal p) {
    NEED_TEXT(p);
    const char* s = (p.tag == HUA_TEXT && p.as.t) ? p.as.t : "";
    bool drive = ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z')) && s[1] == ':' && (s[2] == '/' || s[2] == '\\');
    return hua_bool(s[0] == '/' || s[0] == '\\' || drive);
}

/* A file name every system takes: no separator or character Windows refuses, no dot or space at the end, not a device, at most 255 bytes. */
HuaVal hua_path_safe_name(HuaVal t) {
    NEED_TEXT(t);
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    size_t n = strlen(s);
    if (n > 255) {
        n = 255;
        while (n > 0 && (((unsigned char)s[n]) & 0xC0) == 0x80) n--;   /* not inside a character */
    }
    char out[258];
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        out[i] = (c < 32 || c == 127 || strchr("/\\:*?\"<>|", c)) ? '_' : (char)c;
    }
    while (n > 0 && (out[n - 1] == '.' || out[n - 1] == ' ')) n--;
    out[n] = '\0';
    if (n == 0) return hua_text("_");
    if (win_device_name(out, n)) {
        memmove(out + 1, out, n + 1);
        out[0] = '_';
    }
    return hua_text(out);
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
#define FAKE_MONO_ZERO 5000000LL   /* not the fake wall time, so code that mixes the two clocks fails its tests */
HuaVal hua_time_fake_clock(int64_t ms) {
    HuaVal v = make_cap(CAP_CLOCK);
    v.as.cap->has_fake_ms = true;
    v.as.cap->fake_ms = ms;
    v.as.cap->fake_mono = FAKE_MONO_ZERO;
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

/* clock.mono_ms(): milliseconds on a clock that only moves forward (never set back by a clock change); the zero point is
   unspecified, so only differences mean something. A fake clock starts at FAKE_MONO_ZERO and moves with clock.sleep. */
/* Microseconds on that clock (clock.mono_us; the event loop's timers use it too). */
static int64_t rt_mono_us(void) {
#ifdef _WIN32
    static int64_t freq = 0;   /* fixed while the system runs */
    LARGE_INTEGER q;
    if (freq == 0) freq = QueryPerformanceFrequency(&q) ? (int64_t)q.QuadPart : 0;
    if (freq > 0 && QueryPerformanceCounter(&q)) {
        int64_t cnt = (int64_t)q.QuadPart;
        return cnt / freq * 1000000LL + cnt % freq * 1000000LL / freq;
    }
    return (int64_t)GetTickCount64() * 1000LL;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000);
#endif
}
int64_t hua_clock_mono_ms(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->has_fake_ms) return cap.as.cap->fake_mono;
    return rt_mono_us() / 1000;
}
int64_t hua_clock_mono_us(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->has_fake_ms) return hua_imul(cap.as.cap->fake_mono, 1000);
    return rt_mono_us();
}

/* clock.sleep(ms): a real clock waits (console and Joe programs only, never inside a window loop); a fake clock
   moves its time forward and returns at once. Negative values count as 0. */
void hua_clock_sleep(HuaVal cap, int64_t ms) {
    if (ms < 0) ms = 0;
    if (cap.tag == HUA_CAP && cap.as.cap->has_fake_ms) { cap.as.cap->fake_ms = hua_iadd(cap.as.cap->fake_ms, ms); cap.as.cap->fake_mono = hua_iadd(cap.as.cap->fake_mono, ms); return; }
    if (ms == 0 || rt_nap(ms)) return;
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
    if (cap.as.cap->rng_real) {
        /* there is nothing to fall back to: no OS randomness is a fault, not a weaker random */
        uint64_t r = 0;
        if (os_random_bytes(&r, sizeof r)) return r;
        hua_fault("R811", "the operating system random source is not available");
    }
    return splitmix64(&cap.as.cap->rng_state);
}

int64_t hua_rand_int(HuaVal cap, int64_t lo, int64_t hi) {
    if (lo > hi) hua_fault("R809", "invalid random range");
    /* all arithmetic in unsigned values: hi - lo can exceed the signed range (full-range rng.int is not UB) */
    uint64_t span = (uint64_t)hi - (uint64_t)lo + 1ULL;
    if (span == 0) return (int64_t)((uint64_t)lo + rand_u64(cap));
    /* throw away the uneven tail so every value is equally likely */
    uint64_t limit = UINT64_MAX - (UINT64_MAX % span);
    uint64_t r = rand_u64(cap);
    while (r >= limit) r = rand_u64(cap);
    return (int64_t)((uint64_t)lo + (r % span));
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

/* rng.bytes(n): a real source takes every byte from the operating system (no fallback, R811); a fake takes the next
   draws of its seeded stream, 8 bytes each, low byte first, so the same seed gives the same bytes on every system. */
#define HUA_RAND_BYTES_MAX 67108864
HuaVal hua_rand_bytes(HuaVal cap, int64_t n) {
    if (n < 0) hua_fault("R814", "rng.bytes needs n of 0 or more");
    if (n > HUA_RAND_BYTES_MAX) hua_fault("R809", "too many random bytes (rng.bytes above 67108864)");
    uint8_t* buf = (uint8_t*)xmalloc((size_t)n + 1);
    if (cap.as.cap->rng_real) {
        for (size_t off = 0; off < (size_t)n; ) {
            size_t k = (size_t)n - off > 1048576 ? 1048576 : (size_t)n - off;
            if (!os_random_bytes(buf + off, k)) hua_fault("R811", "the operating system random source is not available");
            off += k;
        }
    } else {
        uint64_t r = 0;
        for (size_t i = 0; i < (size_t)n; i++) {
            if (i % 8 == 0) r = splitmix64(&cap.as.cap->rng_state);
            buf[i] = (uint8_t)(r >> (8 * (i % 8)));
        }
    }
    HuaVal v = hua_bytes_n(buf, (size_t)n);
    xfree(buf);
    return v;
}

/* json.emit */
static void emit_json_val(SB* sb, HuaVal v) {
    STACK_GUARD();
    char tmp[128];
    switch (v.tag) {
        case HUA_NOTHING: sb_str(sb, "null"); break;
        case HUA_INT: snprintf(tmp, sizeof(tmp), "%lld", (long long)v.as.i); sb_str(sb, tmp); break;
        case HUA_FLOAT:
            for (int prec = (v.as.f != 0.0 && fabs(v.as.f) < 2.2250738585072014e-308) ? 1 : 15; prec <= 17; prec++) {   /* shortest text that parses back to the same double (a subnormal can need fewer than 15 digits) */
                snprintf(tmp, sizeof(tmp), "%.*g", prec, v.as.f);
                if (strtod(tmp, NULL) == v.as.f) break;
            }
            /* a whole float keeps its ".0" so an untyped json.parse reads it back as a Float, not an Int */
            if (!strpbrk(tmp, ".eEnN")) strcat(tmp, ".0");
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
                else if ((unsigned char)*p < 0x20) {
                    char esc[8];
                    snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)(unsigned char)*p);
                    sb_str(sb, esc);
                }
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
            if (v.as.m) MAP_FLAT(v.as.m);
            if (v.as.m && v.as.m->is_set) {   /* a set is a JSON array of its items */
                sb_str(sb, "[");
                for (int64_t i = 0; i < v.as.m->len; i++) {
                    if (i > 0) sb_str(sb, ",");
                    emit_json_val(sb, v.as.m->entries[i].key);
                }
                sb_str(sb, "]");
                break;
            }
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
                if (v.as.d->is_variant) { sb_str(sb, "{"); emit_json_val(sb, hua_text(v.as.d->name)); sb_str(sb, ":"); }
                sb_str(sb, "{");
                for (int64_t i = 0; i < v.as.d->count; i++) {
                    if (i > 0) sb_str(sb, ",");
                    const char* fn = (v.as.d->field_names && v.as.d->field_names[i] && v.as.d->field_names[i][0]) ? v.as.d->field_names[i] : "v";
                    emit_json_val(sb, hua_text(fn));
                    sb_str(sb, ":");
                    emit_json_val(sb, v.as.d->fields[i]);
                }
                sb_str(sb, "}");
                if (v.as.d->is_variant) sb_str(sb, "}");
            }
            break;
        case HUA_BYTES: hua_fault("R813", "json.emit cannot encode Bytes; encode it first with base64.encode(b)"); break;
        case HUA_RULE: hua_fault("R813", "json.emit cannot encode a rule"); break;
        case HUA_CELL: hua_fault("R813", "json.emit cannot encode a Cell"); break;
        case HUA_BUFFER: hua_fault("R813", "json.emit cannot encode a Buffer"); break;
        default: sb_str(sb, "null"); break;
    }
}

static void emit_json_indent(SB* sb, int depth) {
    for (int i = 0; i < depth; i++) sb_str(sb, "  ");
}

static void emit_json_pretty_val(SB* sb, HuaVal v, int depth) {
    STACK_GUARD();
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
            if (v.as.m) MAP_FLAT(v.as.m);
            if (v.as.m && v.as.m->is_set) {
                if (v.as.m->len == 0) { sb_str(sb, "[]"); break; }
                sb_str(sb, "[\n");
                for (int64_t i = 0; i < v.as.m->len; i++) {
                    if (i > 0) sb_str(sb, ",\n");
                    emit_json_indent(sb, depth + 1);
                    emit_json_val(sb, v.as.m->entries[i].key);
                }
                sb_str(sb, "\n");
                emit_json_indent(sb, depth);
                sb_str(sb, "]");
                break;
            }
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
            if (v.as.d->is_variant) {
                sb_str(sb, "{\n");
                emit_json_indent(sb, depth + 1);
                emit_json_val(sb, hua_text(v.as.d->name));
                sb_str(sb, ": ");
                HuaData pd = *v.as.d; pd.is_variant = 0;
                HuaVal pv = v; pv.as.d = &pd;
                emit_json_pretty_val(sb, pv, depth + 1);
                sb_str(sb, "\n");
                emit_json_indent(sb, depth);
                sb_str(sb, "}");
                break;
            }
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
        if (a.tag == HUA_INT && b.tag == HUA_FLOAT) { int c = cmp_int_float(a.as.i, b.as.f); return c == 2 ? 0 : c; }
        if (a.tag == HUA_FLOAT && b.tag == HUA_INT) { int c = cmp_int_float(b.as.i, a.as.f); return c == 2 ? 0 : -c; }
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
    if (a.tag == HUA_BYTES && b.tag == HUA_BYTES) {
        int64_t n = a.as.y->len < b.as.y->len ? a.as.y->len : b.as.y->len;
        int r = n > 0 ? memcmp(a.as.y->data, b.as.y->data, (size_t)n) : 0;
        if (r != 0) return r < 0 ? -1 : 1;
        return a.as.y->len < b.as.y->len ? -1 : (a.as.y->len > b.as.y->len ? 1 : 0);
    }
    return 0;
}

int hua_cmp(HuaVal a, HuaVal b) {
    STACK_GUARD();
    /* < and > between two kinds that cannot be ordered against each other (an untyped value of the wrong kind) */
    bool an = a.tag == HUA_INT || a.tag == HUA_FLOAT, bn = b.tag == HUA_INT || b.tag == HUA_FLOAT;
    if (a.tag != b.tag && !(an && bn) && (a.tag == HUA_TEXT || b.tag == HUA_TEXT || an || bn)
        && (a.tag == HUA_TEXT || a.tag == HUA_BOOL || an) && (b.tag == HUA_TEXT || b.tag == HUA_BOOL || bn)) {
        if (an) hua_tag_fault(a.tag == HUA_INT ? "Int" : "Float", b);
        if (bn) hua_tag_fault(b.tag == HUA_INT ? "Int" : "Float", a);
        hua_tag_fault(tag_kind_name(a), b);
    }
    return cmp_hua_val(a, b);
}

HuaVal hua_add(HuaVal a, HuaVal b) {
    if (a.tag == HUA_TEXT || b.tag == HUA_TEXT) {
        /* Text + a number is not Text arithmetic: name the kind the Text side should have been */
        if (a.tag == HUA_INT || a.tag == HUA_FLOAT) hua_tag_fault(a.tag == HUA_INT ? "Int" : "Float", b);
        if (b.tag == HUA_INT || b.tag == HUA_FLOAT) hua_tag_fault(b.tag == HUA_INT ? "Int" : "Float", a);
        NEED_TEXT(a); NEED_TEXT(b);
        return hua_text_cat(a, b);
    }
    if (a.tag == HUA_FLOAT || b.tag == HUA_FLOAT) return hua_float(hua_as_float(a) + hua_as_float(b));
    NEED_INT(a); NEED_INT(b);
    return hua_int(hua_iadd(a.as.i, b.as.i));
}

HuaVal hua_sub(HuaVal a, HuaVal b) {
    if (a.tag == HUA_FLOAT || b.tag == HUA_FLOAT) return hua_float(hua_as_float(a) - hua_as_float(b));
    NEED_INT(a); NEED_INT(b);
    return hua_int(hua_isub(a.as.i, b.as.i));
}

HuaVal hua_is_pass(HuaVal v) { return hua_bool(v.tag == HUA_RES && v.as.res.ok); }
HuaVal hua_is_fail(HuaVal v) { return hua_bool(v.tag == HUA_RES && !v.as.res.ok); }
HuaVal hua_is_hold(HuaVal v) { return hua_bool(v.tag == HUA_OPT && v.as.opt.has); }
HuaVal hua_is_absent(HuaVal v) { return hua_bool(v.tag == HUA_OPT && !v.as.opt.has); }
HuaVal hua_to_float_val(HuaVal v) { return hua_float(v.tag == HUA_INT ? (double)v.as.i : v.as.f); }

HuaVal hua_mul(HuaVal a, HuaVal b) {
    if (a.tag == HUA_FLOAT || b.tag == HUA_FLOAT) return hua_float(hua_as_float(a) * hua_as_float(b));
    NEED_INT(a); NEED_INT(b);
    return hua_int(hua_imul(a.as.i, b.as.i));
}

HuaVal hua_neg(HuaVal a) {
    if (a.tag == HUA_FLOAT) return hua_float(-a.as.f);
    NEED_INT(a);
    return hua_int(hua_ineg(a.as.i));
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
    return (a->idx > b->idx) - (a->idx < b->idx);
}

static int cmp_sort_desc(const void* pa, const void* pb) {
    const SortEntry* a = (const SortEntry*)pa;
    const SortEntry* b = (const SortEntry*)pb;
    int c = cmp_hua_val(a->key, b->key);
    if (c != 0) return -c;
    return (a->idx > b->idx) - (a->idx < b->idx);
}

HuaVal hua_list_sorted_field(HuaVal l, const char* fname, bool desc) {
    NOT_WRAPPED(l, "a list");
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
    NOT_WRAPPED(l, "a list");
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

/* xs.map(rule), xs.keep(rule), xs.any(rule), xs.all(rule): the rule takes the item (it adopts its own reference, like any rule call)
   and returns a tracked value; the result list owns what it keeps, the temp sweep drops the rule's result. */
HuaVal hua_list_map_fn(HuaVal l, HuaVal (*fn)(HuaVal)) {
    NOT_WRAPPED(l, "a list");
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal r = fn(l.as.l->items[i]);
        hua_list_add(&out, r);
    }
    return out;
}

HuaVal hua_list_keep_fn(HuaVal l, HuaVal (*fn)(HuaVal)) {
    NOT_WRAPPED(l, "a list");
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal item = l.as.l->items[i];
        HuaVal r = fn(item);
        if (r.tag != HUA_BOOL) hua_tag_fault("Bool", r);
        if (r.as.b) hua_list_add(&out, item);
    }
    return out;
}

HuaVal hua_list_any_fn(HuaVal l, HuaVal (*fn)(HuaVal)) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l) return hua_bool(false);
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal r = fn(l.as.l->items[i]);
        if (r.tag != HUA_BOOL) hua_tag_fault("Bool", r);
        if (r.as.b) return hua_bool(true);
    }
    return hua_bool(false);
}

HuaVal hua_list_all_fn(HuaVal l, HuaVal (*fn)(HuaVal)) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l) return hua_bool(true);
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal r = fn(l.as.l->items[i]);
        if (r.tag != HUA_BOOL) hua_tag_fault("Bool", r);
        if (!r.as.b) return hua_bool(false);
    }
    return hua_bool(true);
}

/* The same with a rule value: an inline rule that captures, or a variable or field that holds a rule. */
HuaVal hua_list_sorted_by_rv(HuaVal l, HuaVal f, bool desc) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l) return hua_list_new();
    int64_t n = l.as.l->len;
    HuaVal out = hua_list_new();
    if (n == 0) return out;
    SortEntry* arr = (SortEntry*)xmalloc((size_t)n * sizeof(SortEntry));
    for (int64_t i = 0; i < n; i++) {
        arr[i].item = l.as.l->items[i];
        arr[i].key = hua_rv1(f, arr[i].item);
        arr[i].idx = i;
    }
    qsort(arr, (size_t)n, sizeof(SortEntry), desc ? cmp_sort_desc : cmp_sort_asc);
    for (int64_t i = 0; i < n; i++) hua_list_add(&out, arr[i].item);
    xfree(arr);
    return out;
}

HuaVal hua_list_map_rv(HuaVal l, HuaVal f) {
    NOT_WRAPPED(l, "a list");
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal r = hua_rv1(f, l.as.l->items[i]);
        hua_list_add(&out, r);
    }
    return out;
}

HuaVal hua_list_keep_rv(HuaVal l, HuaVal f) {
    NOT_WRAPPED(l, "a list");
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal item = l.as.l->items[i];
        HuaVal r = hua_rv1(f, item);
        if (r.tag != HUA_BOOL) hua_tag_fault("Bool", r);
        if (r.as.b) hua_list_add(&out, item);
    }
    return out;
}

HuaVal hua_list_any_rv(HuaVal l, HuaVal f) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l) return hua_bool(false);
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal r = hua_rv1(f, l.as.l->items[i]);
        if (r.tag != HUA_BOOL) hua_tag_fault("Bool", r);
        if (r.as.b) return hua_bool(true);
    }
    return hua_bool(false);
}

HuaVal hua_list_all_rv(HuaVal l, HuaVal f) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l) return hua_bool(true);
    int64_t n = l.as.l->len;
    for (int64_t i = 0; i < n && i < l.as.l->len; i++) {
        HuaVal r = hua_rv1(f, l.as.l->items[i]);
        if (r.tag != HUA_BOOL) hua_tag_fault("Bool", r);
        if (!r.as.b) return hua_bool(false);
    }
    return hua_bool(true);
}

/* xs.fold(start, rule): the value so far moves into each call, so a rule that adds to it works in place; what a call leaves behind is freed
   before the next one. An Int, Float or Bool value so far has nothing to own, and is passed as it is: moving and owning it anyway made the
   loop about twice as slow (the copies in between stall the processor). */
#define FOLD_PLAIN(v) ((v).tag == HUA_INT || (v).tag == HUA_FLOAT || (v).tag == HUA_BOOL)
#define FOLD_BODY(CALL) \
    NOT_WRAPPED(l, "a list"); \
    HuaVal acc = hua_own(start); \
    if (l.tag == HUA_LIST && l.as.l) { \
        int64_t n = l.as.l->len; \
        for (int64_t i = 0; i < n && i < l.as.l->len; i++) { \
            size_t mark = hua_temp_mark(); \
            if (FOLD_PLAIN(acc)) { \
                HuaVal a = acc; \
                HuaVal r = CALL; \
                if (FOLD_PLAIN(r)) acc = r; else acc = hua_own(r); \
            } else { \
                HuaVal a = hua_move(&acc); \
                acc = hua_own(CALL); \
            } \
            hua_temp_sweep(mark); \
        } \
    } \
    return hua_track(acc);
HuaVal hua_list_fold_fn(HuaVal l, HuaVal start, HuaVal (*fn)(HuaVal, HuaVal)) { FOLD_BODY(fn(a, l.as.l->items[i])) }
HuaVal hua_list_fold_rv(HuaVal l, HuaVal start, HuaVal f) { FOLD_BODY(hua_rv2(f, a, l.as.l->items[i])) }
/* `f` is the rule value (it keeps the captured Ints), `fn` the same rule over unboxed Ints: no value is built for an item. */
HuaVal hua_list_fold_ii(HuaVal l, HuaVal start, HuaVal f, int64_t (*fn)(const HuaVal*, int64_t, int64_t)) {
    if (l.tag != HUA_LIST || !l.as.l || start.tag != HUA_INT) return hua_list_fold_rv(l, start, f);
    const HuaVal* env = (f.flags & HUA_CLO) ? f.as.clo.c->caps : NULL;
    int64_t acc = start.as.i;
    for (int64_t i = 0; i < l.as.l->len; i++) {
        HuaVal item = l.as.l->items[i];
        if (item.tag != HUA_INT) hua_tag_fault("an Int", item);
        acc = fn(env, acc, item.as.i);
    }
    return hua_int(acc);
}

HuaVal hua_list_reversed(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    if (l.tag == HUA_TEXT) {
        const char* src = l.as.t;
        size_t n = strlen(src), pos = n;
        HuaVal out = hua_text_n(NULL, n);
        for (size_t i = 0; i < n; ) {
            size_t step = utf8_step(src, i);
            pos -= step;
            memcpy(out.as.t + pos, src + i, step);
            i += step;
        }
        return out;
    }
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    for (int64_t i = l.as.l->len - 1; i >= 0; i--) hua_list_add(&out, l.as.l->items[i]);
    return out;
}

HuaVal hua_list_first(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    return hua_hold(l.as.l->items[0]);
}

HuaVal hua_list_last(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    return hua_hold(l.as.l->items[l.as.l->len - 1]);
}

HuaVal hua_list_min(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    HuaVal best = l.as.l->items[0];
    for (int64_t i = 1; i < l.as.l->len; i++) {
        if (cmp_hua_val(l.as.l->items[i], best) < 0) best = l.as.l->items[i];
    }
    return hua_hold(best);
}

HuaVal hua_list_max(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    if (l.tag != HUA_LIST || !l.as.l || l.as.l->len == 0) return hua_absent();
    HuaVal best = l.as.l->items[0];
    for (int64_t i = 1; i < l.as.l->len; i++) {
        if (cmp_hua_val(l.as.l->items[i], best) > 0) best = l.as.l->items[i];
    }
    return hua_hold(best);
}

HuaVal hua_list_sum(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    if (l.tag == HUA_INT || l.tag == HUA_FLOAT || l.tag == HUA_BOOL || l.tag == HUA_TEXT || l.tag == HUA_MAP) hua_tag_fault("a list", l);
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
    for (int64_t i = 0; i < l.as.l->len; i++) { NEED_INT(l.as.l->items[i]); acc = hua_iadd(acc, l.as.l->items[i].as.i); }
    return hua_int(acc);
}

HuaVal hua_list_unique(HuaVal l) {
    NOT_WRAPPED(l, "a list");
    HuaVal out = hua_list_new();
    if (l.tag != HUA_LIST || !l.as.l) return out;
    int64_t n = l.as.l->len;
    /* Homogeneous Int, Float or Text: preserve first occurrence with the internal hash table. */
    bool fast = n > 32;
    for (int64_t i = 0; fast && i < n; i++) {
        HuaTag tg = l.as.l->items[i].tag;
        if (tg != l.as.l->items[0].tag || (tg != HUA_INT && tg != HUA_FLOAT && tg != HUA_TEXT)) fast = false;
    }
    if (fast) {
        HuaVal seen = hua_map_new();
        for (int64_t i = 0; i < n; i++) {
            HuaVal it = l.as.l->items[i];
            if (!hua_map_contains(seen, it)) {
                hua_map_set(&seen, it, hua_int(1));
                hua_list_add(&out, it);
            }
        }
        return out;
    }
    for (int64_t i = 0; i < n; i++) {
        if (!hua_list_contains(out, l.as.l->items[i])) hua_list_add(&out, l.as.l->items[i]);
    }
    return out;
}

/* The items of b onto the end of l, which nothing else holds; room is made once. */
static void list_put_all(HuaList* l, HuaVal b) {
    if (b.tag != HUA_LIST || !b.as.l || b.as.l->len == 0) return;
    const HuaList* src = b.as.l;
    int64_t need = l->len + src->len;
    if (need > l->cap) {
        int64_t nc = l->cap * 2 > need ? l->cap * 2 : need;
        l->items = (HuaVal*)xrealloc(l->items, (size_t)nc * sizeof(HuaVal));
        l->cap = nc;
    }
    for (int64_t i = 0; i < src->len; i++) l->items[l->len++] = hua_own(src->items[i]);
}

HuaVal hua_list_concat(HuaVal a, HuaVal b) {
    NOT_WRAPPED(a, "a list"); NOT_WRAPPED(b, "a list");
    HuaVal out = hua_list_new();
    if (a.tag == HUA_LIST && a.as.l) { g_cow_lists++; g_cow_items += a.as.l->len; }   /* a copy too: HUA_COPY_STATS counts it */
    list_put_all(out.as.l, a);
    list_put_all(out.as.l, b);
    return out;
}

/* `x = x.concat(b)`: in place when x holds the only reference to its list (then b is another list), as `add` does; else a new list. */
void hua_list_extend(HuaVal* l, HuaVal b) {
    NOT_WRAPPED(*l, "a list"); NOT_WRAPPED(b, "a list");
    if (l->tag == HUA_LIST && l->as.l && l->as.l->rc == 1 && !(l->flags & HUA_IMMORTAL) && !(b.tag == HUA_LIST && b.as.l == l->as.l)) {
        list_put_all(l->as.l, b);
        return;
    }
    hua_set(l, hua_list_concat(*l, b));
}

HuaVal hua_any_index_of(HuaVal c, HuaVal x) {
    NOT_WRAPPED(c, "a list");
    if (c.tag == HUA_TEXT) return hua_text_index_of(c, x);
    if (c.tag == HUA_LIST && c.as.l) {
        for (int64_t i = 0; i < c.as.l->len; i++) {
            if (hua_eq(c.as.l->items[i], x)) return hua_hold(hua_int(i));
        }
    }
    return hua_absent();
}

int64_t hua_list_count(HuaVal l, HuaVal item) {
    NOT_WRAPPED(l, "a list");
    if (l.tag == HUA_TEXT && l.as.t) {
        if (item.tag != HUA_TEXT || !item.as.t || !item.as.t[0]) return 0;
        int64_t cnt = 0;
        size_t nl = strlen(item.as.t);
        const char* p = l.as.t;
        while ((p = strstr(p, item.as.t)) != NULL) { cnt++; p += nl; }
        return cnt;
    }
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

/* n.pow(k): an Int gives an Int. A negative power has no Int result (fault R814), one that does not fit is fault R801 like `*`. */
HuaVal hua_num_pow(HuaVal a, HuaVal b) {
    if (a.tag == HUA_FLOAT) return hua_math_pow(a, b);
    int64_t base = hua_want_int(a).as.i, k = hua_want_int(b).as.i, r = 1;
    if (k < 0) hua_fault("R814", "math domain error: Int pow with a negative power (use Float(n).pow(k))");
    if (base == 0 || base == 1) return hua_int(k == 0 ? 1 : base);
    if (base == -1) return hua_int(k % 2 == 0 ? 1 : -1);
    /* |base| >= 2 here, so more than 63 steps always overflow and stop in hua_imul */
    for (; k > 0; k--) r = hua_imul(r, base);
    return hua_int(r);
}

HuaVal hua_num_sqrt(HuaVal v) {
    double x = hua_as_float(v);
    if (x < 0) hua_fault("R814", "math domain error: sqrt of a negative number");
    return hua_float(sqrt(x));
}

HuaVal hua_text_words_of(HuaVal t, HuaVal seps) {
    NEED_TEXT(t);
    HuaVal list = hua_list_new();
    const char* s = t.as.t;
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
    NEED_TEXT(t);
    const char* s = t.as.t;
    const char* cs = (chars.tag == HUA_TEXT && chars.as.t) ? chars.as.t : " \t\n\r";
    size_t len = strlen(s);
    size_t a = 0;
    while (a < len && strchr(cs, s[a])) a++;
    size_t b = len;
    while (b > a && strchr(cs, s[b - 1])) b--;
    return hua_text_n(s + a, b - a);
}

static HuaVal text_pad(HuaVal t, int64_t width, HuaVal fill, bool after) {
    NEED_TEXT(t);
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    const char* f = (fill.tag == HUA_TEXT && fill.as.t && fill.as.t[0]) ? fill.as.t : " ";
    int64_t slen = hua_text_len(t);
    if (slen >= width) return hua_clone(t);
    if (width > HUA_MAX_TEXT) hua_fault("R809", "text too long (pad width above 134217728)");
    /* pad with whole characters of f, cycling, until exactly width characters */
    size_t flen = strlen(f);
    SB sb = {0};
    sb_str(&sb, "");
    if (after) sb_str(&sb, s);
    size_t fi = 0;
    for (int64_t i = slen; i < width; i++) {
        size_t start = fi;
        fi++;
        while (fi < flen && (((unsigned char)f[fi]) & 0xC0) == 0x80) fi++;
        char piece[8];
        size_t pl = fi - start;
        if (pl >= sizeof piece) pl = sizeof piece - 1;
        memcpy(piece, f + start, pl);
        piece[pl] = 0;
        sb_str(&sb, piece);
        if (fi >= flen) fi = 0;
    }
    if (!after) sb_str(&sb, s);
    HuaVal out = hua_text(sb.buf);
    xfree(sb.buf);
    return out;
}
HuaVal hua_text_pad_start(HuaVal t, int64_t width, HuaVal fill) { return text_pad(t, width, fill, false); }
HuaVal hua_text_pad_end(HuaVal t, int64_t width, HuaVal fill) { return text_pad(t, width, fill, true); }

HuaVal hua_text_repeat(HuaVal t, int64_t n) {
    NEED_TEXT(t);
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    size_t len = strlen(s);
    if (n < 0) hua_fault("R814", "repeat: the count cannot be negative");
    if (len == 0 || n == 0) return hua_text("");
    if ((uint64_t)n > (uint64_t)HUA_MAX_TEXT / len) hua_fault("R809", "text too long (repeat makes more than 134217728 bytes)");
    size_t total = len * (size_t)n;
    char* buf = (char*)xmalloc(total + 1);
    for (size_t at = 0; at < total; at += len) memcpy(buf + at, s, len);
    buf[total] = '\0';
    HuaVal out = hua_text(buf);
    xfree(buf);
    return out;
}

/* ---- hex: lower case out, either case in */
static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
HuaVal hua_hex_encode(HuaVal b) {
    NEED_BYTES(b);
    size_t n = (size_t)b.as.y->len;
    if (n > (size_t)HUA_MAX_TEXT / 2) hua_fault("R809", "text too long (hex of more than 67108864 bytes)");
    char* out = (char*)xmalloc(n * 2 + 1);
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)b.as.y->data[i];
        out[2 * i] = "0123456789abcdef"[c >> 4];
        out[2 * i + 1] = "0123456789abcdef"[c & 15];
    }
    out[2 * n] = '\0';
    HuaVal r = hua_text(out);
    xfree(out);
    return r;
}
HuaVal hua_hex_decode(HuaVal t) {
    NEED_TEXT(t);
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    size_t n = strlen(s);
    if (n % 2) return hua_absent();
    char* out = (char*)xmalloc(n / 2 + 1);
    for (size_t i = 0; i < n; i += 2) {
        int hi = hex_digit(s[i]), lo = hex_digit(s[i + 1]);
        if (hi < 0 || lo < 0) { xfree(out); return hua_absent(); }
        out[i / 2] = (char)(hi * 16 + lo);
    }
    HuaVal r = hua_hold(hua_bytes_n(out, n / 2));
    xfree(out);
    return r;
}
/* 1 to 16 hex digits, read as the 64 bits of an Int (as `bits` counts): "ffffffffffffffff" is -1. No sign, no 0x, no spaces. */
HuaVal hua_hex_int(HuaVal t) {
    NEED_TEXT(t);
    const char* s = (t.tag == HUA_TEXT && t.as.t) ? t.as.t : "";
    size_t n = strlen(s);
    if (n < 1 || n > 16) return hua_absent();
    uint64_t v = 0;
    for (size_t i = 0; i < n; i++) {
        int d = hex_digit(s[i]);
        if (d < 0) return hua_absent();
        v = v * 16 + (uint64_t)d;
    }
    return hua_hold(hua_int((int64_t)v));
}
/* the other way: at least `width` digits (never cut), a negative number as its 64 bits */
HuaVal hua_hex_text(HuaVal n, HuaVal width) {
    int64_t w = width.as.i;
    if (w < 0 || w > 1000) hua_fault("R814", "hex.text: the width is from 0 to 1000");
    uint64_t m = (uint64_t)n.as.i;
    char digits[17];
    int k = 0;
    do { digits[k++] = "0123456789abcdef"[m & 15]; m >>= 4; } while (m);
    char out[1024];
    int o = 0;
    for (int64_t i = k; i < w; i++) out[o++] = '0';
    while (k) out[o++] = digits[--k];
    out[o] = '\0';
    return hua_text(out);
}

/* remove: O(1). The entry becomes a tombstone (the slot of the hash table is cleared, order of the others is untouched);
   the tombstones are squeezed out when something walks the entries (MAP_FLAT) or when they outnumber the live ones. A map
   still small enough to have no hash table shifts its few entries down instead. */
HuaVal hua_map_remove(HuaVal* m, HuaVal k) {
    if (!m || m->tag != HUA_MAP || !m->as.m) return hua_absent();
    if (map_find_idx(m->as.m, k) < 0) return hua_absent();
    cow_map(m);
    HuaMap* mp = m->as.m;
    if (!mp->buckets || mp->bucket_cap <= 0) {
        int64_t i = map_find_idx(mp, k);
        if (i < 0) return hua_absent();
        HuaVal oldk = mp->entries[i].key;
        HuaVal oldv = mp->entries[i].val;
        for (int64_t j = i; j + 1 < mp->top; j++) mp->entries[j] = mp->entries[j + 1];
        mp->len--;
        mp->top--;
        HuaVal res = hua_hold(oldv);
        hua_drop(oldk);
        hua_drop(oldv);
        return res;
    }
    uint64_t mask = (uint64_t)(mp->bucket_cap - 1);
    uint64_t slot = hua_val_hash(k) & mask;
    int64_t i = -1;
    for (;;) {
        int64_t idx = mp->buckets[slot];
        if (idx == -1) return hua_absent();
        if (idx >= 0 && hua_eq(mp->entries[idx].key, k)) { i = idx; break; }
        slot = (slot + 1) & mask;
    }
    HuaVal oldk = mp->entries[i].key;
    HuaVal oldv = mp->entries[i].val;
    mp->buckets[slot] = -2;
    HuaVal tomb = {0};
    tomb.tag = HUA_NOTHING;
    tomb.flags = HUA_TOMB;
    mp->entries[i].key = tomb;
    mp->entries[i].val = hua_nothing();
    mp->len--;
    HuaVal res = hua_hold(oldv);
    hua_drop(oldk);
    hua_drop(oldv);
    if (mp->top - mp->len > 16 && mp->top - mp->len > mp->len) map_compact(mp);
    return res;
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
    v.as.cap->fake_printed = make_cap_box(hua_list_new());   /* the prompts asked, in order (model.asked) */
    v.as.cap->reply_idx = 0;
    return v;
}

static void ai_record_prompt(HuaVal cap, HuaVal prompt) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_printed) hua_list_add(cap.as.cap->fake_printed, prompt.tag == HUA_TEXT ? prompt : hua_to_text(prompt));
}

static HuaVal ai_bad_reply(const char* why, HuaVal raw) {
    HuaVal fv[2] = { hua_text(why), raw };
    const char* fn[2] = { "reason", "reply" };
    return hua_fail(hua_data("ai.BadReply", 1, 2, fn, fv, why));
}

static HuaVal json_read(HuaVal txt, bool keep_big);
static bool json_is_big(HuaVal v);
static bool json_has_big(HuaVal v);
static HuaVal ai_big_reply(HuaVal v, const char* tn, HuaVal raw);

/* model.ask<T>(prompt). A fake model (ai.fake(replies)) answers with the next reply and treats it the way a real
   model's text would be read:
     Text      the reply as it is; a JSON string ("hi" with its quotes) is unquoted
     a choice  the variant's name, bare (Happy) or as a JSON string ("Happy"), spaces around it ignored
     Int, Float, Bool, [T], {K: V}, a data type   the reply must be JSON of that kind
   anything else is ai.BadReply(reason, reply), never a crash; no reply left is ai.Unavailable. */
HuaVal hua_ai_ask(HuaVal cap, HuaVal prompt, const char* expect_kind, int64_t nvariants, ...) {
    ai_record_prompt(cap, prompt);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_replies ||
        cap.as.cap->reply_idx >= hua_list_len(*cap.as.cap->fake_replies)) {
        HuaVal fv[1] = { hua_text("no model reply") };
        const char* fn[1] = { "reason" };
        return hua_fail(hua_data("ai.Unavailable", 0, 1, fn, fv, "no model reply"));
    }
    HuaVal raw = hua_list_at(*cap.as.cap->fake_replies, cap.as.cap->reply_idx++);
    if (raw.tag != HUA_TEXT || !raw.as.t) raw = hua_to_text(raw);
    const char* tn = expect_kind ? expect_kind : "";
    HuaVal parsed = json_read(raw, true);
    bool json_ok = !(parsed.tag == HUA_RES && !parsed.as.res.ok);
    HuaVal pv = json_ok ? *parsed.as.res.val : hua_nothing();
    if (nvariants > 0) {
        HuaVal name = hua_nothing();
        if (json_ok && pv.tag == HUA_TEXT && pv.as.t) name = pv;
        else if (!json_ok || json_is_big(pv)) name = hua_text_trim(raw);
        if (name.tag != HUA_TEXT) return ai_bad_reply("reply is not a variant name", raw);
        va_list ap;
        va_start(ap, nvariants);
        for (int64_t i = 0; i < nvariants; i++) {
            const char* vn = va_arg(ap, const char*);
            if (strcmp(vn, name.as.t) == 0) {
                va_end(ap);
                return hua_pass(hua_choice_of(vn, i, 0));
            }
        }
        va_end(ap);
        return ai_bad_reply("unexpected choice variant", raw);
    }
    if (strcmp(tn, "Text") == 0) {
        if (json_ok && pv.tag == HUA_TEXT) return hua_pass(pv);
        return hua_pass(raw);
    }
    if (!json_ok) return ai_bad_reply("invalid json reply", raw);
    if (json_has_big(pv)) return ai_big_reply(pv, tn, raw);
    bool shape_ok = true;
    if (strcmp(tn, "Int") == 0) shape_ok = pv.tag == HUA_INT;
    else if (strcmp(tn, "Float") == 0) {
        shape_ok = pv.tag == HUA_INT || pv.tag == HUA_FLOAT;
        if (shape_ok && pv.tag == HUA_INT) pv = hua_float((double)pv.as.i);
    }
    else if (strcmp(tn, "Bool") == 0) shape_ok = pv.tag == HUA_BOOL;
    else if (tn[0] == '[') shape_ok = pv.tag == HUA_LIST;
    else if (tn[0] == '{') shape_ok = pv.tag == HUA_MAP;
    else if (tn[0] && !strchr(tn, '?') && !strchr(tn, ' ') && strcmp(tn, "Nothing") != 0) shape_ok = pv.tag == HUA_MAP;
    if (!shape_ok) return ai_bad_reply("reply has the wrong shape", raw);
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
    int depth;
    bool keep_big;      /* a typed reader: keep an integer outside 64 bits for the type to decide (json_is_big) */
    char big[160];      /* the message about an integer that does not fit in 64 bits; err points at it */
} JsonP;

/* the parser never makes a data value, so one stands for an integer outside 64 bits: its one field is the digits */
static HuaVal json_big(const char* digits) {
    const char* fn[1] = { "digits" };
    HuaVal fv[1] = { hua_text(digits) };
    return hua_data("json.big", 0, 1, fn, fv, NULL);
}

static bool json_is_big(HuaVal v) { return v.tag == HUA_DATA; }

static void json_big_msg(char* out, size_t cap, const char* num) {
    int sign = num[0] == '-', digits = (int)(strlen(num) - (size_t)sign);
    if (digits <= 60) snprintf(out, cap, "the integer %s does not fit in 64 bits", num);
    else snprintf(out, cap, "the integer %.*s... (%d digits) does not fit in 64 bits", 60 + sign, num, digits);
}

#define JSON_MAX_DEPTH 256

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
                    if (!hua_isxdigit_a((unsigned char)h)) { xfree(sb.buf); jp->err = "bad \\u escape"; return hua_nothing(); }
                    cp <<= 4;
                    if (h >= '0' && h <= '9') cp |= (unsigned int)(h - '0');
                    else if (h >= 'a' && h <= 'f') cp |= (unsigned int)(h - 'a' + 10);
                    else cp |= (unsigned int)(h - 'A' + 10);
                }
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    /* high surrogate: must be followed by \uDC00..\uDFFF, together one code point */
                    unsigned int lo = 0;
                    bool okp = jp->p[1] == '\\' && jp->p[2] == 'u';
                    if (okp) {
                        for (int i = 0; i < 4; i++) {
                            char h = jp->p[3 + i];
                            if (!hua_isxdigit_a((unsigned char)h)) { okp = false; break; }
                            lo <<= 4;
                            if (h >= '0' && h <= '9') lo |= (unsigned int)(h - '0');
                            else if (h >= 'a' && h <= 'f') lo |= (unsigned int)(h - 'a' + 10);
                            else lo |= (unsigned int)(h - 'A' + 10);
                        }
                    }
                    if (!okp || lo < 0xDC00 || lo > 0xDFFF) { xfree(sb.buf); jp->err = "lone surrogate in \\u escape"; return hua_nothing(); }
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    jp->p += 6;
                } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                    xfree(sb.buf); jp->err = "lone surrogate in \\u escape"; return hua_nothing();
                }
                if (cp == 0) { xfree(sb.buf); jp->err = "NUL character in string"; return hua_nothing(); }
                if (cp < 0x80) { char ch = (char)cp; sb_append(&sb, &ch, 1); }
                else if (cp < 0x800) {
                    char u[2] = { (char)(0xC0 | (cp >> 6)), (char)(0x80 | (cp & 0x3F)) };
                    sb_append(&sb, u, 2);
                } else if (cp < 0x10000) {
                    char u[3] = { (char)(0xE0 | (cp >> 12)), (char)(0x80 | ((cp >> 6) & 0x3F)), (char)(0x80 | (cp & 0x3F)) };
                    sb_append(&sb, u, 3);
                } else {
                    char u[4] = { (char)(0xF0 | (cp >> 18)), (char)(0x80 | ((cp >> 12) & 0x3F)), (char)(0x80 | ((cp >> 6) & 0x3F)), (char)(0x80 | (cp & 0x3F)) };
                    sb_append(&sb, u, 4);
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
    if ((c == '[' || c == '{') && jp->depth >= JSON_MAX_DEPTH) { jp->err = "nesting too deep"; return hua_nothing(); }
    if (c == '[') {
        jp->p++;
        HuaVal arr = hua_list_new();
        jp_ws(jp);
        if (*jp->p == ']') { jp->p++; return arr; }
        while (true) {
            jp->depth++;
            HuaVal el = jp_val(jp);
            jp->depth--;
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
            jp->depth++;
            HuaVal v = jp_val(jp);
            jp->depth--;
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
        HuaVal out;
        double dv = strtod(buf, NULL);
        errno = 0;
        long long iv = is_f ? 0 : strtoll(buf, NULL, 10);
        if (!is_f && errno == ERANGE) {   /* reading it as a Float would change its last digits without a word */
            if (jp->keep_big) {
                out = json_big(buf);
                xfree(buf);
                return out;
            }
            json_big_msg(jp->big, sizeof jp->big, buf);
            xfree(buf);
            jp->err = jp->big;
            return hua_nothing();
        }
        xfree(buf);
        if (is_f && !isfinite(dv)) { jp->err = "number out of range"; return hua_nothing(); }
        out = is_f ? hua_float(dv) : hua_int((int64_t)iv);
        return out;
    }
    jp->err = "unexpected token";
    return hua_nothing();
}

/* A json.Value is the parsed value itself (no wrapper): these read it as one kind, or step into it, giving an Option. */
HuaVal hua_json_as(HuaVal v, HuaTag want) {
    if (v.tag == want) return hua_hold(v);
    if (want == HUA_FLOAT && v.tag == HUA_INT) return hua_hold(hua_float((double)v.as.i));
    return hua_absent();
}

HuaVal hua_json_get(HuaVal v, HuaVal key) {
    if (v.tag == HUA_MAP && v.as.m && key.tag == HUA_TEXT) return hua_map_get(v, key);
    if (v.tag == HUA_LIST && v.as.l && key.tag == HUA_INT) return hua_list_get(v, key.as.i);
    return hua_absent();
}

static HuaVal json_read(HuaVal txt, bool keep_big) {
    JsonP jp;
    jp.p = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    jp.err = NULL;
    jp.depth = 0;
    jp.keep_big = keep_big;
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

HuaVal hua_json_parse(HuaVal txt) { return json_read(txt, false); }

/* the first integer outside 64 bits kept anywhere in a parsed value */
static const HuaVal* json_find_big(const HuaVal* v) {
    const HuaVal* hit = NULL;
    if (json_is_big(*v)) return v;
    if (v->tag == HUA_LIST && v->as.l) {
        for (int64_t i = 0; i < v->as.l->len && !hit; i++) hit = json_find_big(&v->as.l->items[i]);
    } else if (v->tag == HUA_MAP && v->as.m) {
        MAP_FLAT(v->as.m);
        for (int64_t i = 0; i < v->as.m->len && !hit; i++) hit = json_find_big(&v->as.m->entries[i].val);
    }
    return hit;
}

static bool json_has_big(HuaVal v) { return json_find_big(&v) != NULL; }

/* ---------------------------------------------------------------- typed json.parse<T> and csv.recs<T>
   The compiler passes the type text of T, the module it was written in, and a descriptor of every data type and choice
   variant T can reach: records joined by ';', fields by '|':  D|mod.Name|Name|field|type|...  and
   V|mod.Choice|Choice|Variant|field|type|...  A parsed JSON value is checked against T and rebuilt as a real T. */
typedef struct {
    const char* defs;
    SB path;            /* where we are, e.g. items[2].price */
    char* err;          /* first error, malloc'd; NULL while all is well */
} Shape;

typedef struct { const char* p; size_t n; } Tk;

static bool utf8_valid_at(const char* s, size_t* bad) {
    const unsigned char* p = (const unsigned char*)s;
    while (*p) {
        unsigned char c = *p;
        int need = 0;
        unsigned int cp = 0, minv = 0;
        if (c < 0x80) { p++; continue; }
        else if (c >= 0xC2 && c <= 0xDF) { need = 1; cp = c & 0x1F; minv = 0x80; }
        else if (c >= 0xE0 && c <= 0xEF) { need = 2; cp = c & 0x0F; minv = 0x800; }
        else if (c >= 0xF0 && c <= 0xF4) { need = 3; cp = c & 0x07; minv = 0x10000; }
        else { *bad = (size_t)(p - (const unsigned char*)s); return false; }
        for (int i = 1; i <= need; i++) {
            if ((p[i] & 0xC0) != 0x80) { *bad = (size_t)(p - (const unsigned char*)s); return false; }
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        if (cp < minv || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { *bad = (size_t)(p - (const unsigned char*)s); return false; }
        p += need + 1;
    }
    return true;
}

static void shape_fail(Shape* sh, const char* fmt, ...) {
    if (sh->err) return;
    char body[700];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);
    size_t n = strlen(body) + (sh->path.buf ? sh->path.len : 0) + 32;
    sh->err = (char*)xmalloc(n);
    if (sh->path.buf && sh->path.len > 0) snprintf(sh->err, n, "field `%s`: %s", sh->path.buf, body);
    else snprintf(sh->err, n, "%s", body);
}

static char* shape_dup_n(const char* p, size_t n) {
    char* o = (char*)xmalloc(n + 1);
    memcpy(o, p, n);
    o[n] = '\0';
    return o;
}

static void tk_trim(Tk* t) {
    while (t->n > 0 && (t->p[0] == ' ' || t->p[0] == '\t')) { t->p++; t->n--; }
    while (t->n > 0 && (t->p[t->n - 1] == ' ' || t->p[t->n - 1] == '\t')) t->n--;
}

static bool tk_is(Tk t, const char* s) { return strlen(s) == t.n && strncmp(t.p, s, t.n) == 0; }
static bool tk_is_option(Tk t) { return t.n > 1 && t.p[t.n - 1] == '?'; }

static const char* shape_rec_end(const char* p) {
    const char* e = strchr(p, ';');
    return e ? e : p + strlen(p);
}

static bool shape_rec_is(const char* p, char kind, const char* key, size_t kl) {
    return p[0] == kind && p[1] == '|' && strncmp(p + 2, key, kl) == 0 && p[2 + kl] == '|';
}

/* Finds a record `kind|key|...` (for kind 'V' also the one whose variant is `variant`, and its index among the
   variants of that choice in *index); returns its token count and tokens (caller frees), 0 if there is none. */
static int shape_rec(const char* defs, char kind, const char* key, const char* variant, Tk** toks, int* index) {
    size_t kl = strlen(key);
    int idx = 0;
    const char* p = defs;
    while (*p) {
        const char* e = shape_rec_end(p);
        if (shape_rec_is(p, kind, key, kl)) {
            int cnt = 1;
            for (const char* q = p; q < e; q++) if (*q == '|') cnt++;
            Tk* tk = (Tk*)xmalloc((size_t)cnt * sizeof(Tk));
            int k = 0;
            const char* s = p;
            for (const char* q = p; q <= e; q++) {
                if (q == e || *q == '|') { tk[k].p = s; tk[k].n = (size_t)(q - s); k++; s = q + 1; }
            }
            if (!variant || (cnt > 3 && tk_is(tk[3], variant))) { *toks = tk; if (index) *index = idx; return cnt; }
            xfree(tk);
            idx++;
        }
        p = *e ? e + 1 : e;
    }
    return 0;
}

static char* shape_key(Tk name, const char* scope) {
    bool dotted = memchr(name.p, '.', name.n) != NULL;
    size_t sl = strlen(scope);
    char* k = (char*)xmalloc(name.n + sl + 2);
    if (dotted) { memcpy(k, name.p, name.n); k[name.n] = '\0'; }
    else { memcpy(k, scope, sl); k[sl] = '.'; memcpy(k + sl + 1, name.p, name.n); k[sl + 1 + name.n] = '\0'; }
    return k;
}

static const char* shape_kind(HuaVal v) {
    switch (v.tag) {
        case HUA_NOTHING: return "null";
        case HUA_INT: return "Int";
        case HUA_FLOAT: return "Float";
        case HUA_BOOL: return "Bool";
        case HUA_TEXT: return "Text";
        case HUA_LIST: return "a list";
        case HUA_MAP: return "an object";
        case HUA_BYTES: return "Bytes";
        default: return "another kind of value";
    }
}

static HuaVal shape_val(Shape* sh, HuaVal v, Tk ty, const char* scope);

/* an integer outside 64 bits where only a Float could take it: the error names the number, as the parser's does */
static void shape_fail_big(Shape* sh, HuaVal big) {
    if (sh->err) return;
    char m[160];
    json_big_msg(m, sizeof m, big.as.d->fields[0].as.t);
    sh->err = shape_dup_n(m, strlen(m));
}

/* a part of the value that no type describes is kept as parsed, so it may not hold such a number */
static HuaVal shape_open(Shape* sh, HuaVal v) {
    const HuaVal* big = json_find_big(&v);
    if (!big) return v;
    shape_fail_big(sh, *big);
    return hua_nothing();
}

static size_t path_push(Shape* sh, const char* name, size_t n, bool idx) {
    size_t mark = sh->path.buf ? sh->path.len : 0;
    if (!sh->path.buf) sb_str(&sh->path, "");
    if (!idx && sh->path.len > 0) sb_str(&sh->path, ".");
    sb_append(&sh->path, name, n);
    return mark;
}
static void path_pop(Shape* sh, size_t mark) {
    if (sh->path.buf) { sh->path.len = mark; sh->path.buf[mark] = '\0'; }
}

/* Builds the fields (tokens first.. are name,type pairs) of a data type or variant from the JSON object `obj`. */
static bool shape_fields(Shape* sh, HuaVal obj, Tk* toks, int first, int ntok, const char* scope, HuaVal** out_vals, const char*** out_names, int* out_n) {
    int nf = (ntok - first) / 2;
    HuaVal* vals = nf > 0 ? (HuaVal*)xmalloc((size_t)nf * sizeof(HuaVal)) : NULL;
    const char** names = nf > 0 ? (const char**)xmalloc((size_t)nf * sizeof(char*)) : NULL;
    bool ok = true;
    int made = 0;
    for (int i = 0; i < nf && ok; i++) {
        Tk fname = toks[first + 2 * i], fty = toks[first + 2 * i + 1];
        tk_trim(&fty);
        char* fn = shape_dup_n(fname.p, fname.n);
        names[i] = fn;
        made = i + 1;
        int64_t idx = obj.tag == HUA_MAP && obj.as.m ? map_find_idx(obj.as.m, hua_text(fn)) : -1;
        size_t mark = path_push(sh, fname.p, fname.n, false);
        if (idx < 0) {
            if (tk_is_option(fty)) vals[i] = hua_absent();
            else {
                char* tn = shape_dup_n(fty.p, fty.n);
                shape_fail(sh, "missing (expected %s)", tn);
                xfree(tn);
                ok = false;
            }
        } else {
            vals[i] = shape_val(sh, obj.as.m->entries[idx].val, fty, scope);
            if (sh->err) ok = false;
        }
        path_pop(sh, mark);
    }
    if (!ok) {
        for (int i = 0; i < made; i++) xfree((void*)names[i]);
        xfree(vals); xfree((void*)names);
        return false;
    }
    *out_vals = vals; *out_names = names; *out_n = nf;
    return true;
}

static void shape_free_names(const char** names, int n) {
    for (int i = 0; i < n; i++) xfree((void*)names[i]);
    xfree((void*)names);
}

static HuaVal shape_choice(Shape* sh, HuaVal v, Tk ty, const char* key, const char* newscope) {
    const char* want = NULL;
    HuaVal body = hua_nothing();
    bool has_body = false;
    if (v.tag == HUA_TEXT && v.as.t) want = v.as.t;
    else if (v.tag == HUA_MAP && v.as.m && v.as.m->len == 1) {
        MAP_FLAT(v.as.m);
        HuaVal k = v.as.m->entries[0].key;
        want = k.tag == HUA_TEXT ? k.as.t : NULL;
        body = v.as.m->entries[0].val; has_body = true;
    }
    Tk* vtk = NULL; int tag = 0;
    int nvt = want ? shape_rec(sh->defs, 'V', key, want, &vtk, &tag) : 0;
    char* tn = shape_dup_n(ty.p, ty.n);
    if (nvt == 0) {
        SB names = {0}; sb_str(&names, "");
        size_t kl = strlen(key); int cnt = 0;
        for (const char* p = sh->defs; *p; ) {
            const char* e = shape_rec_end(p);
            if (shape_rec_is(p, 'V', key, kl)) {
                const char* q = p + 2 + kl + 1;
                q = strchr(q, '|');
                if (q && q < e) {
                    q++;
                    const char* r = q; while (r < e && *r != '|') r++;
                    if (cnt++) sb_str(&names, ", ");
                    sb_append(&names, q, (size_t)(r - q));
                }
            }
            p = *e ? e + 1 : e;
        }
        if (want) shape_fail(sh, "expected %s (one of %s), found \"%.60s\"", tn, names.buf, want);
        else shape_fail(sh, "expected %s (one of %s), found %s", tn, names.buf, shape_kind(v));
        xfree(names.buf); xfree(tn);
        return hua_nothing();
    }
    xfree(tn);
    char* vn = shape_dup_n(vtk[3].p, vtk[3].n);
    int nf0 = (nvt - 4) / 2;
    HuaVal result = hua_nothing();
    if (nf0 == 0) {
        bool body_ok = !has_body || body.tag == HUA_NOTHING || (body.tag == HUA_MAP && body.as.m && body.as.m->len == 0);
        if (!body_ok) shape_fail(sh, "variant %s takes no fields", vn);
        else result = hua_choice_of(vn, tag, 0);
    } else if (!has_body) {
        shape_fail(sh, "variant %s needs fields: write {\"%s\": {...}}", vn, vn);
    } else {
        size_t mark = path_push(sh, vn, strlen(vn), false);
        HuaVal* vals = NULL; const char** names = NULL; int nf = 0;
        if (json_is_big(body)) shape_fail_big(sh, body);
        else if (body.tag != HUA_MAP) shape_fail(sh, "expected an object, found %s", shape_kind(body));
        else if (shape_fields(sh, body, vtk, 4, nvt, newscope, &vals, &names, &nf)) {
            result = hua_data(vn, tag, nf, names, vals, NULL);
            if (nf > 0) result.as.d->is_variant = 1;
            xfree(vals); shape_free_names(names, nf);
        }
        path_pop(sh, mark);
    }
    xfree(vn); xfree(vtk);
    return result;
}

static HuaVal shape_val(Shape* sh, HuaVal v, Tk ty, const char* scope) {
    tk_trim(&ty);
    char* tn = NULL;
#define SHAPE_MISMATCH() do { tn = shape_dup_n(ty.p, ty.n); shape_fail(sh, "expected %s, found %s", tn, shape_kind(v)); xfree(tn); return hua_nothing(); } while (0)
    if (ty.n == 0) return shape_open(sh, v);
    if (tk_is_option(ty)) {
        if (v.tag == HUA_NOTHING) return hua_absent();
        Tk in = { ty.p, ty.n - 1 };
        HuaVal r = shape_val(sh, v, in, scope);
        return sh->err ? hua_nothing() : hua_hold(r);
    }
    if (json_is_big(v)) {
        if (!tk_is(ty, "Float")) { shape_fail_big(sh, v); return hua_nothing(); }
        double dv = strtod(v.as.d->fields[0].as.t, NULL);   /* the nearest Float, as for the digits with ".0" */
        if (!isfinite(dv)) { sh->err = shape_dup_n("number out of range", 19); return hua_nothing(); }
        return hua_float(dv);
    }
    if (tk_is(ty, "Int")) { if (v.tag != HUA_INT) SHAPE_MISMATCH(); return v; }
    if (tk_is(ty, "Float")) {
        if (v.tag == HUA_INT) return hua_float((double)v.as.i);
        if (v.tag != HUA_FLOAT) SHAPE_MISMATCH();
        if (!isfinite(v.as.f)) { shape_fail(sh, "expected Float, found a number out of range"); return hua_nothing(); }
        return v;
    }
    if (tk_is(ty, "Text")) { if (v.tag != HUA_TEXT) SHAPE_MISMATCH(); return v; }
    if (tk_is(ty, "Bool")) { if (v.tag != HUA_BOOL) SHAPE_MISMATCH(); return v; }
    if (tk_is(ty, "Nothing")) { if (v.tag != HUA_NOTHING) SHAPE_MISMATCH(); return v; }
    if (tk_is(ty, "json.Value")) return shape_open(sh, v); /* the open part of a typed shape: kept as parsed */
    if (ty.p[0] == '[' && ty.p[ty.n - 1] == ']') {
        if (v.tag != HUA_LIST || !v.as.l) SHAPE_MISMATCH();
        Tk in = { ty.p + 1, ty.n - 2 };
        HuaVal out = hua_list_new();
        for (int64_t i = 0; i < v.as.l->len; i++) {
            char nb[32];
            snprintf(nb, sizeof nb, "[%lld]", (long long)i);
            size_t mark = path_push(sh, nb, strlen(nb), true);
            HuaVal el = shape_val(sh, v.as.l->items[i], in, scope);
            path_pop(sh, mark);
            if (sh->err) return hua_nothing();
            hua_list_add(&out, el);
        }
        return out;
    }
    if (ty.p[0] == '{' && ty.p[ty.n - 1] == '}') {
        int depth = 0; size_t colon = 0; bool found = false;
        for (size_t i = 1; i + 1 < ty.n; i++) {
            char c = ty.p[i];
            if (c == '[' || c == '{') depth++;
            else if (c == ']' || c == '}') depth--;
            else if (c == ':' && depth == 0) { colon = i; found = true; break; }
        }
        if (found && (v.tag != HUA_MAP || !v.as.m)) SHAPE_MISMATCH();
        if (!found) {   /* a set {T}: a JSON array; a repeated item is kept once */
            if (v.tag != HUA_LIST || !v.as.l) { tn = shape_dup_n(ty.p, ty.n); shape_fail(sh, "expected %s (an array), found %s", tn, shape_kind(v)); xfree(tn); return hua_nothing(); }
            Tk in = { ty.p + 1, ty.n - 2 };
            HuaVal out = hua_set_new();
            for (int64_t i = 0; i < v.as.l->len; i++) {
                char nb[32];
                snprintf(nb, sizeof nb, "[%lld]", (long long)i);
                size_t mark = path_push(sh, nb, strlen(nb), true);
                HuaVal el = shape_val(sh, v.as.l->items[i], in, scope);
                path_pop(sh, mark);
                if (sh->err) return hua_nothing();
                set_put(&out, el);
            }
            return out;
        }
        Tk kt = { ty.p + 1, colon - 1 }, vt = { ty.p + colon + 1, ty.n - colon - 2 };
        tk_trim(&kt);
        bool int_keys = tk_is(kt, "Int");
        if (!int_keys && !tk_is(kt, "Text")) { tn = shape_dup_n(ty.p, ty.n); shape_fail(sh, "unsupported map key type in %s (use Text or Int)", tn); xfree(tn); return hua_nothing(); }
        HuaVal out = hua_map_new();
        MAP_FLAT(v.as.m);
        for (int64_t i = 0; i < v.as.m->len; i++) {
            HuaVal k = v.as.m->entries[i].key;
            const char* ks = k.tag == HUA_TEXT && k.as.t ? k.as.t : "";
            size_t mark = path_push(sh, ks, strlen(ks), false);
            HuaVal key = k;
            if (int_keys) {
                char* end = NULL;
                errno = 0;
                long long iv = strtoll(ks, &end, 10);
                if (!*ks || *end || errno == ERANGE) { shape_fail(sh, "expected an Int key, found \"%.60s\"", ks); path_pop(sh, mark); return hua_nothing(); }
                key = hua_int((int64_t)iv);
            }
            HuaVal el = shape_val(sh, v.as.m->entries[i].val, vt, scope);
            path_pop(sh, mark);
            if (sh->err) return hua_nothing();
            hua_map_set(&out, key, el);
        }
        return out;
    }
    /* a data type or a choice */
    char* key = shape_key(ty, scope);
    const char* kdot = strrchr(key, '.');
    char* newscope = shape_dup_n(key, kdot ? (size_t)(kdot - key) : 0);
    Tk* toks = NULL;
    int nt = shape_rec(sh->defs, 'D', key, NULL, &toks, NULL);
    HuaVal result = hua_nothing();
    if (nt > 0) {
        if (v.tag != HUA_MAP || !v.as.m) {
            tn = shape_dup_n(ty.p, ty.n);
            shape_fail(sh, "expected %s (an object), found %s", tn, shape_kind(v));
            xfree(tn);
        } else {
            HuaVal* vals = NULL; const char** names = NULL; int nf = 0;
            if (shape_fields(sh, v, toks, 3, nt, newscope, &vals, &names, &nf)) {
                char* dn = shape_dup_n(toks[2].p, toks[2].n);
                result = hua_data(dn, 0, nf, names, vals, NULL);
                xfree(dn); xfree(vals); shape_free_names(names, nf);
            }
        }
        xfree(toks);
    } else {
        Tk* vt0 = NULL;
        int nv = shape_rec(sh->defs, 'V', key, NULL, &vt0, NULL);
        if (nv > 0) { xfree(vt0); result = shape_choice(sh, v, ty, key, newscope); }
        else result = shape_open(sh, v); /* a type the compiler gave no shape for: keep the value as parsed */
    }
    xfree(key); xfree(newscope);
    return result;
#undef SHAPE_MISMATCH
}

static HuaVal shape_error(const char* kind, const char* msg) {
    HuaVal fv[2] = { hua_text(msg), hua_text(msg) };
    const char* fn[2] = { "message", "reason" };
    return hua_fail(hua_data(kind, 0, 2, fn, fv, msg));
}

HuaVal hua_json_parse_as(HuaVal txt, const char* type_text, const char* scope, const char* defs) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    size_t bad = 0;
    if (!utf8_valid_at(s, &bad)) {
        char m[80];
        snprintf(m, sizeof m, "invalid UTF-8 at byte %zu", bad);
        return shape_error("json.Error", m);
    }
    HuaVal parsed = json_read(txt, true);
    if (parsed.tag != HUA_RES || !parsed.as.res.ok) return parsed;
    Shape sh = { defs, {0}, NULL };
    Tk ty = { type_text, strlen(type_text) };
    HuaVal r = shape_val(&sh, *parsed.as.res.val, ty, scope);
    xfree(sh.path.buf);
    if (sh.err) {
        HuaVal out = shape_error("json.Error", sh.err);
        xfree(sh.err);
        return out;
    }
    return hua_pass(r);
}

/* a reply to ask<T> that holds an integer outside 64 bits, T not a data type: only a Float may take one. A list or a
   map is checked against T here; one of data types or choices has no shape here, so the number stays an error. */
static HuaVal ai_big_reply(HuaVal v, const char* tn, HuaVal raw) {
    Shape sh = { "", {0}, NULL };
    Tk ty = { tn, strlen(tn) };
    if (tk_is_option(ty)) ty.n--;   /* ask<T?> gives the value itself, not an Option */
    HuaVal r = hua_nothing();
    if (tn[0] == '[' || tn[0] == '{' || tk_is(ty, "Float")) r = shape_val(&sh, v, ty, "");
    else shape_fail_big(&sh, *json_find_big(&v));
    xfree(sh.path.buf);
    if (!sh.err) return hua_pass(r);
    HuaVal out = ai_bad_reply(strcmp(sh.err, "number out of range") == 0 ? "invalid json reply" : sh.err, raw);
    xfree(sh.err);
    return out;
}

/* model.ask<Record>: the (fake) reply is JSON and is checked against the record exactly like json.parse<T>. */
HuaVal hua_ai_ask_as(HuaVal cap, HuaVal prompt, const char* type_text, const char* scope, const char* defs) {
    ai_record_prompt(cap, prompt);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_replies ||
        cap.as.cap->reply_idx >= hua_list_len(*cap.as.cap->fake_replies)) {
        HuaVal fv[1] = { hua_text("no model reply") };
        const char* fn[1] = { "reason" };
        return hua_fail(hua_data("ai.Unavailable", 0, 1, fn, fv, "no model reply"));
    }
    HuaVal raw = hua_list_at(*cap.as.cap->fake_replies, cap.as.cap->reply_idx++);
    if (raw.tag != HUA_TEXT || !raw.as.t) raw = hua_to_text(raw);
    HuaVal r = hua_json_parse_as(raw, type_text, scope, defs);
    if (r.tag == HUA_RES && !r.as.res.ok) {
        const char* why = "reply has the wrong shape";
        HuaVal* pl = r.as.res.val;
        if (pl && pl->tag == HUA_DATA && pl->as.d && pl->as.d->count > 0 &&
            pl->as.d->fields[0].tag == HUA_TEXT && pl->as.d->fields[0].as.t)
            why = pl->as.d->fields[0].as.t;
        return ai_bad_reply(why, raw);
    }
    return r;
}

/* csv.recs<T>: the first row names the columns; every later row becomes a T, each cell converted to its field's type. */
static bool csv_ieq(const char* a, const char* b) {
    for (; *a && *b; a++, b++) if (hua_tolower_a((unsigned char)*a) != hua_tolower_a((unsigned char)*b)) return false;
    return *a == *b;
}

static bool csv_number_ok(const char* s, bool want_float) {
    const char* p = s;
    if (*p == '+' || *p == '-') p++;
    const char* d = p;
    while (*p >= '0' && *p <= '9') p++;
    size_t intd = (size_t)(p - d), fracd = 0;
    if (want_float) {
        if (*p == '.') { p++; const char* f = p; while (*p >= '0' && *p <= '9') p++; fracd = (size_t)(p - f); }
        if (intd + fracd == 0) return false;
        if (*p == 'e' || *p == 'E') {
            p++;
            if (*p == '+' || *p == '-') p++;
            const char* x = p;
            while (*p >= '0' && *p <= '9') p++;
            if (p == x) return false;
        }
    } else if (intd == 0) return false;
    return *p == '\0';
}

HuaVal hua_csv_recs(HuaVal txt, const char* type_text, const char* scope, const char* defs) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    size_t bad = 0;
    if (!utf8_valid_at(s, &bad)) {
        char m[80];
        snprintf(m, sizeof m, "invalid UTF-8 at byte %zu", bad);
        return shape_error("csv.Error", m);
    }
    if ((unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) txt = hua_text(s + 3);
    HuaVal parsed = hua_csv_parse(txt);
    if (parsed.tag != HUA_RES || !parsed.as.res.ok) return parsed;
    HuaVal rows = *parsed.as.res.val;
    HuaVal out = hua_list_new();
    if (!rows.as.l || rows.as.l->len == 0) return hua_pass(out);

    Tk ty = { type_text, strlen(type_text) };
    tk_trim(&ty);
    char* key = shape_key(ty, scope);
    const char* kdot = strrchr(key, '.');
    char* newscope = shape_dup_n(key, kdot ? (size_t)(kdot - key) : 0);
    Tk* toks = NULL;
    int nt = shape_rec(defs, 'D', key, NULL, &toks, NULL);
    xfree(key);
    if (nt == 0) {
        xfree(newscope);
        char* tn = shape_dup_n(ty.p, ty.n);
        char m[300];
        snprintf(m, sizeof m, "csv.recs needs a data type, found %.200s", tn);
        xfree(tn);
        return shape_error("csv.Error", m);
    }
    int nf = (nt - 3) / 2;
    HuaVal hdr = rows.as.l->items[0];
    int64_t ncols = hdr.as.l->len;
    int64_t* col = (int64_t*)xmalloc((size_t)(nf > 0 ? nf : 1) * sizeof(int64_t));
    Shape sh = { defs, {0}, NULL };
    bool ok = true;
    for (int i = 0; i < nf && ok; i++) {
        Tk fname = toks[3 + 2 * i], fty = toks[3 + 2 * i + 1];
        tk_trim(&fty);
        col[i] = -1;
        for (int64_t c = 0; c < ncols && col[i] < 0; c++) {
            const char* h = hdr.as.l->items[c].as.t;
            Tk ht = { h, strlen(h) };
            tk_trim(&ht);
            if (ht.n == fname.n && strncmp(ht.p, fname.p, ht.n) == 0) col[i] = c;
        }
        if (col[i] < 0 && !tk_is_option(fty)) {
            char m[500];
            snprintf(m, sizeof m, "missing column `%.*s` (expected %.*s)", (int)fname.n, fname.p, (int)fty.n, fty.p);
            sh.err = shape_dup_n(m, strlen(m));
            ok = false;
        }
    }
    for (int64_t r = 1; ok && r < rows.as.l->len; r++) {
        HuaVal row = rows.as.l->items[r];
        int64_t nc = row.as.l->len;
        if (nc == 1 && ncols > 1 && row.as.l->items[0].as.t[0] == '\0') continue; /* blank line */
        if (nc != ncols) {
            char m[160];
            snprintf(m, sizeof m, "row %lld: expected %lld cells, found %lld", (long long)r + 1, (long long)ncols, (long long)nc);
            sh.err = shape_dup_n(m, strlen(m));
            ok = false;
            break;
        }
        HuaVal* vals = nf > 0 ? (HuaVal*)xmalloc((size_t)nf * sizeof(HuaVal)) : NULL;
        const char** names = nf > 0 ? (const char**)xmalloc((size_t)nf * sizeof(char*)) : NULL;
        int made = 0;
        for (int i = 0; i < nf && ok; i++) {
            Tk fname = toks[3 + 2 * i], fty = toks[3 + 2 * i + 1];
            tk_trim(&fty);
            names[i] = shape_dup_n(fname.p, fname.n);
            made = i + 1;
            bool opt = tk_is_option(fty);
            Tk base = fty;
            if (opt) base.n--;
            tk_trim(&base);
            bool is_text = tk_is(base, "Text");
            const char* cell = col[i] >= 0 ? row.as.l->items[col[i]].as.t : "";
            Tk ct = { cell, strlen(cell) };
            if (!is_text) tk_trim(&ct);
            char* cs = shape_dup_n(ct.p, ct.n);
            HuaVal v = hua_nothing();
            bool bad_cell = false;
            if (cs[0] == '\0' && opt) {
                v = hua_absent();
            } else if (is_text) {
                v = hua_text(cs);
                if (opt) v = hua_hold(v);
            } else if (tk_is(base, "Int")) {
                if (!csv_number_ok(cs, false)) bad_cell = true;
                else {
                    errno = 0;
                    long long iv = strtoll(cs, NULL, 10);
                    if (errno == ERANGE) bad_cell = true; else v = hua_int((int64_t)iv);
                }
                if (!bad_cell && opt) v = hua_hold(v);
            } else if (tk_is(base, "Float")) {
                if (!csv_number_ok(cs, true)) bad_cell = true;
                else {
                    double dv = strtod(cs, NULL);
                    if (!isfinite(dv)) bad_cell = true; else v = hua_float(dv);
                }
                if (!bad_cell && opt) v = hua_hold(v);
            } else if (tk_is(base, "Bool")) {
                if (csv_ieq(cs, "true")) v = hua_bool(true);
                else if (csv_ieq(cs, "false")) v = hua_bool(false);
                else bad_cell = true;
                if (!bad_cell && opt) v = hua_hold(v);
            } else {
                /* lists, maps, nested data, choices: the cell holds JSON (or, for a choice, a variant name) */
                HuaVal pj = json_read(hua_text(cs), true);
                HuaVal jv = (pj.tag == HUA_RES && pj.as.res.ok) ? *pj.as.res.val : hua_text(cs);
                v = shape_val(&sh, jv, base, newscope);
                if (sh.err) {
                    char m[900];
                    snprintf(m, sizeof m, "row %lld, column `%.*s`: %.700s", (long long)r + 1, (int)fname.n, fname.p, sh.err);
                    xfree(sh.err);
                    sh.err = shape_dup_n(m, strlen(m));
                    ok = false;
                } else if (opt) v = hua_hold(v);
            }
            if (bad_cell) {
                char m[700];
                snprintf(m, sizeof m, "row %lld, column `%.*s`: expected %.*s, found \"%.100s\"", (long long)r + 1, (int)fname.n, fname.p, (int)base.n, base.p, cs);
                sh.err = shape_dup_n(m, strlen(m));
                ok = false;
            }
            vals[i] = v;
            xfree(cs);
        }
        if (ok) {
            char* dn = shape_dup_n(toks[2].p, toks[2].n);
            hua_list_add(&out, hua_data(dn, 0, nf, names, vals, NULL));
            xfree(dn);
        }
        for (int i = 0; i < made; i++) xfree((void*)names[i]);
        xfree(vals); xfree((void*)names);
    }
    xfree(toks); xfree(col); xfree(newscope); xfree(sh.path.buf);
    if (!ok) {
        HuaVal e = shape_error("csv.Error", sh.err ? sh.err : "bad row");
        xfree(sh.err);
        return e;
    }
    return hua_pass(out);
}

/* ---------------------------------------------------------------- window events, geometry, clipboard (portable part)
   Events from the window (and, in fake mode, from ui.fake_event) wait in one ring of 512 slots of 1100 bytes, so a
   "drop:<path>" for a full-length Windows path always fits and a drop of many files is not cut. An event that is too
   long is dropped whole, never cut. ui.fake(screens) turns on a fake window for tests: no real window, clipboard,
   geometry or screens are touched, ui.step answers only what ui.fake_event queued. */
#define PX_EV_SLOTS 512
#define PX_EV_LEN 1100
static char g_px_ev[PX_EV_SLOTS][PX_EV_LEN];
static int g_px_evm[PX_EV_SLOTS];          /* modifier keys of each queued event (1 shift, 2 ctrl, 4 alt) */
static int g_px_head = 0, g_px_tail = 0;
static int g_px_cur_mods = 0;              /* mods of the event ui.step popped last: what ui.mods() answers */
static int g_px_fake_mods = 0;             /* what events pushed without explicit mods carry (ui.fake_mods) */

/* On Windows a thread of the runtime owns the windows, so that dragging one never stops the program (see "the window
   thread"). It and the program share, under this lock: this ring, the held keys, the pointer positions, the front
   pictures and the last geometry. The thread calls nothing else of the runtime: no Hooah value, no xmalloc, no fault. */
#ifdef _WIN32
static CRITICAL_SECTION g_px_cs;
static DWORD g_px_tid = 0;                 /* the window thread, 0 = none was needed yet */
static HANDLE g_px_new = NULL;             /* set when the thread has something for the program; ui_pump resets it */
static void px_lock(void) { if (g_px_tid) EnterCriticalSection(&g_px_cs); }
static void px_unlock(void) { if (g_px_tid) LeaveCriticalSection(&g_px_cs); }
static void px_news(void) { if (g_px_new) SetEvent(g_px_new); }
static bool g_px_fake;
#elif defined(HUA_PX_THREAD_TEST)          /* compiler/tests/events/ring_race.c, under the thread sanitizer */
#include <pthread.h>
static pthread_mutex_t g_px_cs;
static void px_lock(void) { pthread_mutex_lock(&g_px_cs); }
static void px_unlock(void) { pthread_mutex_unlock(&g_px_cs); }
static void px_news(void) {}
#else
static void px_lock(void) {}
static void px_unlock(void) {}
static void px_news(void) {}
#endif

void hua_px_event_push_m(const char* ev, int mods) {
    if (!ev) return;
    size_t n = strlen(ev);
    if (n >= PX_EV_LEN) return;
#ifdef _WIN32
    if (g_px_fake && g_px_tid && GetCurrentThreadId() == g_px_tid) return;      /* a real window's events are not the fake's */
#endif
    px_lock();
    int nxt = (g_px_tail + 1) % PX_EV_SLOTS;
    if (nxt != g_px_head) {
        memcpy(g_px_ev[g_px_tail], ev, n + 1);
        g_px_evm[g_px_tail] = mods & 7;
        g_px_tail = nxt;
        px_news();
    }
    px_unlock();
}

void hua_px_event_push(const char* ev) { hua_px_event_push_m(ev, g_px_fake_mods); }

void hua_px_event_put_latest(const char* prefix, const char* ev, int mods) {
    size_t pl = strlen(prefix);
    px_lock();
    int w = g_px_head;                       /* write index of the kept events, stable order */
    for (int r = g_px_head; r != g_px_tail; r = (r + 1) % PX_EV_SLOTS) {
        if (strncmp(g_px_ev[r], prefix, pl) == 0) continue;
        if (r != w) { memcpy(g_px_ev[w], g_px_ev[r], PX_EV_LEN); g_px_evm[w] = g_px_evm[r]; }
        w = (w + 1) % PX_EV_SLOTS;
    }
    g_px_tail = w;
    hua_px_event_push_m(ev, mods);
    px_unlock();
}

/* Dragging a sizing edge or corner (hit 10 left, 11 right, 12 top, 13 top-left, 14 top-right, 15 bottom, 16 bottom-left,
   17 bottom-right): the moved edges follow the pointer, but never closer to the opposite edge than the minimum size. */
void hua_px_size_rect(int hit, int l, int t, int r, int b, int dx, int dy, int minw, int minh, int* out) {
    int left = hit == 10 || hit == 13 || hit == 16, right = hit == 11 || hit == 14 || hit == 17;
    int top = hit == 12 || hit == 13 || hit == 14, bottom = hit == 15 || hit == 16 || hit == 17;
    if (left) { l += dx; if (r - l < minw) l = r - minw; }
    if (right) { r += dx; if (r - l < minw) r = l + minw; }
    if (top) { t += dy; if (b - t < minh) t = b - minh; }
    if (bottom) { b += dy; if (b - t < minh) b = t + minh; }
    out[0] = l; out[1] = t; out[2] = r; out[3] = b;
}

int hua_px_event_pop(char* out, size_t cap) {
    px_lock();
    bool any = g_px_head != g_px_tail;
    if (any) {
        snprintf(out, cap, "%s", g_px_ev[g_px_head]);
        g_px_cur_mods = g_px_evm[g_px_head];
        g_px_head = (g_px_head + 1) % PX_EV_SLOTS;
    }
    px_unlock();
    return any;
}

int hua_px_last_mods(void) { return g_px_cur_mods; }
void hua_px_set_fake_mods(int mods) { g_px_fake_mods = mods & 7; }
int64_t hua_ui_mods(void) { return g_px_cur_mods; }
void hua_ui_fake_mods(int64_t mods) { g_px_fake_mods = (int)(mods & 7); }

/* A left press is a double-click when the one before it was within max_ms and within max_dx/max_dy (both inclusive).
   After a double the next press starts over (so a third press is a single one), and a press that is not a double
   becomes the first press of the next pair. A clock that went backwards never makes a double. */
int hua_px_dclick_note(PxClick* c, int x, int y, int64_t now_ms, int max_ms, int max_dx, int max_dy) {
    if (c->armed) {
        int64_t dt = now_ms - c->t;
        int dx = x - c->x, dy = y - c->y;
        if (dx < 0) dx = -dx;
        if (dy < 0) dy = -dy;
        if (dt >= 0 && dt <= max_ms && dx <= max_dx && dy <= max_dy) { c->armed = 0; return 1; }
    }
    c->armed = 1; c->t = now_ms; c->x = x; c->y = y;
    return 0;
}

void hua_px_dclick_reset(PxClick* c) { memset(c, 0, sizeof(*c)); }

int64_t hua_px_event_count(void) {
    px_lock();
    int64_t n = (g_px_tail - g_px_head + PX_EV_SLOTS) % PX_EV_SLOTS;
    px_unlock();
    return n;
}

/* Put a saved window rectangle r = {x, y, w, h} back where a person can reach it. screens = work areas, 4 integers
   (x, y, w, h) per screen, the main screen first. Rules: no screens known = nothing changes. Size is at least 320 x 240.
   A rectangle is reachable when some screen shows at least min(w, 100) x min(h, 40) pixels of it and its top edge is
   not more than 8 pixels above that screen's top and not lower than 40 pixels above its bottom (so the title bar can
   be grabbed): a reachable rectangle keeps its position. Anything else (off every screen) is shrunk to fit the main
   screen and centred on it. */
#define PX_MIN_W 320
#define PX_MIN_H 240
#define PX_FAR 1000000000LL
static int64_t px_clampi(int64_t v, int64_t lo, int64_t hi) { return v < lo ? lo : (v > hi ? hi : v); }

void hua_px_fit_rect(int64_t r[4], const int64_t* scr, int64_t nints) {
    int64_t n = nints / 4;
    int64_t first = -1;
    for (int64_t i = 0; i < n; i++) if (scr[i * 4 + 2] > 0 && scr[i * 4 + 3] > 0) { first = i; break; }
    if (first < 0) return;
    int64_t x = px_clampi(r[0], -PX_FAR, PX_FAR), y = px_clampi(r[1], -PX_FAR, PX_FAR);
    int64_t w = px_clampi(r[2], 0, PX_FAR), h = px_clampi(r[3], 0, PX_FAR);
    if (w < PX_MIN_W) w = PX_MIN_W;
    if (h < PX_MIN_H) h = PX_MIN_H;
    for (int64_t i = 0; i < n; i++) {
        int64_t sx = scr[i * 4], sy = scr[i * 4 + 1], sw = scr[i * 4 + 2], sh = scr[i * 4 + 3];
        if (sw <= 0 || sh <= 0) continue;
        int64_t ox = (x + w < sx + sw ? x + w : sx + sw) - (x > sx ? x : sx);
        int64_t oy = (y + h < sy + sh ? y + h : sy + sh) - (y > sy ? y : sy);
        if (ox >= (w < 100 ? w : 100) && oy >= (h < 40 ? h : 40) && y >= sy - 8 && y <= sy + sh - 40) {
            r[0] = x; r[1] = y; r[2] = w; r[3] = h;
            return;
        }
    }
    int64_t sx = scr[first * 4], sy = scr[first * 4 + 1], sw = scr[first * 4 + 2], sh = scr[first * 4 + 3];
    if (w > sw) w = sw;
    if (h > sh) h = sh;
    r[0] = sx + (sw - w) / 2; r[1] = sy + (sh - h) / 2; r[2] = w; r[3] = h;
}

/* Where on the window frame is the point (x, y) (screen pixels) for a window rectangle left/top/right/bottom?
   Returns the Windows hit-test code for a sizing grab (HTLEFT 10, HTRIGHT 11, HTTOP 12, HTTOPLEFT 13, HTTOPRIGHT 14,
   HTBOTTOM 15, HTBOTTOMLEFT 16, HTBOTTOMRIGHT 17) or 0 for "no opinion, let the system decide". The grab zone is `border`
   pixels deep on every edge, inside the rectangle; a corner reaches 2 x border along each edge. A maximized window (or a
   border of 0) never resizes. */
int hua_px_hit_test(int64_t x, int64_t y, int64_t left, int64_t top, int64_t right, int64_t bottom, int64_t border, int maximized) {
    if (maximized || border <= 0 || right <= left || bottom <= top) return 0;
    if (x < left || x >= right || y < top || y >= bottom) return 0;
    int64_t corner = border * 2;
    bool l = x < left + border, r = x >= right - border, t = y < top + border, b = y >= bottom - border;
    bool lc = x < left + corner, rc = x >= right - corner, tc = y < top + corner, bc = y >= bottom - corner;
    if ((l && tc) || (t && lc)) return 13;
    if ((r && tc) || (t && rc)) return 14;
    if ((l && bc) || (b && lc)) return 16;
    if ((r && bc) || (b && rc)) return 17;
    if (l) return 10;
    if (r) return 11;
    if (t) return 12;
    if (b) return 15;
    return 0;
}

/* the event text for the Enter key: key:CTRL_ENTER (Ctrl wins), key:SHIFT_ENTER, else key:ENTER */
int hua_px_enter_event(int shift, int ctrl, char* out, size_t cap) {
    snprintf(out, cap, "%s", ctrl ? "key:CTRL_ENTER" : (shift ? "key:SHIFT_ENTER" : "key:ENTER"));
    return 1;
}

/* ---- keys: one table for every window system (B71, B104, B105). The backends say which physical key moved and what it is
   called on the current layout; the event texts, their mods and the keyup pairs are made here.
   Named keys, never with a CTRL_ or ALT_ prefix (ui.fake_event accepts these names; tools/fm_audit checks each is in docs/FM.md): */
static const char* const px_named_keys[] = {
    "TAB", "ENTER", "ESC", "SPACE", "BACKSPACE", "DELETE", "INSERT", "UP", "DOWN", "LEFT", "RIGHT", "HOME", "END", "PGUP", "PGDN",
    "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "SHIFT", "CTRL", "ALT" };
static const char* const px_combined_keys[] = { "SHIFT_TAB", "SHIFT_ENTER", "CTRL_ENTER" };   /* no other will be added */

static bool px_name_in(const char* n, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; i++) if (strcmp(n, list[i]) == 0) return true;
    return false;
}
static int px_mod_bit(const char* name) { return !strcmp(name, "SHIFT") ? 1 : (!strcmp(name, "CTRL") ? 2 : (!strcmp(name, "ALT") ? 4 : 0)); }

/* the "key:" text for a pressed key: name is a named key or one character (a letter in lower case), typed says the press
   typed a character. Returns the mods the event carries: a press with Alt held that types (AltGr, the Mac's Option) is
   typing, so it shows neither Ctrl nor Alt. */
int hua_px_key_event(const char* name, int mods, int typed, char* out, size_t cap) {
    if (typed && (mods & 4)) mods &= 1;
    if (name[0] && !name[1]) {
        char c = name[0];
        const char* pre = (mods & 6) == 6 ? "CTRL_ALT_" : ((mods & 2) ? "CTRL_" : ((mods & 4) ? "ALT_" : ""));
        if (*pre && c >= 'a' && c <= 'z') c = (char)(c - 32);
        snprintf(out, cap, "key:%s%c", pre, c);
    } else if (!strcmp(name, "ENTER")) hua_px_enter_event(mods & 1, mods & 2, out, cap);
    else if (!strcmp(name, "TAB") && (mods & 1)) snprintf(out, cap, "key:SHIFT_TAB");
    else snprintf(out, cap, "key:%s", name);
    return mods;
}

/* The keys held down now, with the window that got the press (0 = the main one) and the name it was sent under, so a
   release always pairs with its press, whatever the modifiers or the layout are by then. */
#define PX_KEYS_HELD 32
typedef struct { int win, code; char name[12]; } PxHeld;
static PxHeld g_px_held[PX_KEYS_HELD];
static int g_px_held_n = 0;

static void px_push_win(int win, const char* ev, int mods) {
    char b[PX_EV_LEN];
    if (win <= 0) { hua_px_event_push_m(ev, mods); return; }
    snprintf(b, sizeof(b), "w%d:%.900s", win, ev);
    hua_px_event_push_m(b, mods);
}

static bool px_held_name(int win, const char* name) {
    for (int i = 0; i < g_px_held_n; i++) if (g_px_held[i].win == win && !strcmp(g_px_held[i].name, name)) return true;
    return false;
}

/* a key went down or repeats. Returns the mods its "text:" events carry. SHIFT, CTRL and ALT do not repeat, and left and
   right count as one key. */
int hua_px_key_down(int win, int code, const char* name, int mods, int typed) {
    char ev[32];
    int bit = px_mod_bit(name), at = -1;
    bool again = bit && px_held_name(win, name);
    for (int i = 0; i < g_px_held_n; i++) if (g_px_held[i].win == win && g_px_held[i].code == code) at = i;
    if (at < 0 && g_px_held_n < PX_KEYS_HELD) {
        at = g_px_held_n++;
        g_px_held[at].win = win; g_px_held[at].code = code;
        snprintf(g_px_held[at].name, sizeof(g_px_held[at].name), "%s", name);
    }
    if (again) return mods;
    mods = hua_px_key_event(name, mods | bit, typed, ev, sizeof(ev));
    px_push_win(win, ev, mods);
    return mods;
}

/* a key came up: "keyup:<name>" with the bare name. A key whose press sent no "key:" sends nothing. */
void hua_px_key_up(int win, int code, int mods) {
    for (int i = 0; i < g_px_held_n; i++) {
        if (g_px_held[i].win != win || g_px_held[i].code != code) continue;
        PxHeld k = g_px_held[i];
        g_px_held_n--;
        memmove(&g_px_held[i], &g_px_held[i + 1], (size_t)(g_px_held_n - i) * sizeof(PxHeld));
        int bit = px_mod_bit(k.name);
        if (bit && px_held_name(win, k.name)) return;      /* the other Shift (Ctrl, Alt) is still down */
        char ev[32];
        snprintf(ev, sizeof(ev), "keyup:%s", k.name);
        px_push_win(win, ev, mods & ~bit);
        return;
    }
}

/* the window lost the keyboard: every key still down is released, the modifiers last */
void hua_px_keys_release(int win, int mods) {
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < g_px_held_n;) {
            int bit = px_mod_bit(g_px_held[i].name);
            if (g_px_held[i].win != win || (pass == 0 && bit)) { i++; continue; }
            hua_px_key_up(win, g_px_held[i].code, mods);
            mods &= ~bit;
        }
    }
}

/* the window is gone: its keys are forgotten without events (win < 0 = every window's) */
void hua_px_keys_forget(int win) {
    int w = 0;
    px_lock();
    for (int i = 0; i < g_px_held_n; i++) if (win >= 0 && g_px_held[i].win != win) g_px_held[w++] = g_px_held[i];
    g_px_held_n = w;
    px_unlock();
}

/* what ui.fake says about an event no real window sends: 1 and the reason, or 0 when a real window can send it */
int hua_px_key_refused(const char* ev, int mods, char* why, size_t cap) {
    if (ev[0] == 'w' && ev[1] >= '0' && ev[1] <= '9') {   /* a second window's event: w<id>: */
        const char* p = ev + 1;
        while (*p >= '0' && *p <= '9') p++;
        if (*p == ':') ev = p + 1;
    }
    bool up = strncmp(ev, "keyup:", 6) == 0;
    if (!up && strncmp(ev, "key:", 4) != 0) return 0;
    const char* n = ev + (up ? 6 : 4);
    if (px_name_in(n, px_named_keys, sizeof(px_named_keys) / sizeof(px_named_keys[0]))) return 0;
    if (!up && px_name_in(n, px_combined_keys, sizeof(px_combined_keys) / sizeof(px_combined_keys[0]))) return 0;
    const char* c = n;
    bool pre = false;
    if (!up) {
        if (strncmp(c, "CTRL_", 5) == 0) { c += 5; pre = true; }
        if (strncmp(c, "ALT_", 4) == 0) { c += 4; pre = true; }
    }
    bool one = c[0] > ' ' && c[0] < 127 && !c[1] && !(pre ? (c[0] >= 'a' && c[0] <= 'z') : (c[0] >= 'A' && c[0] <= 'Z'));
    if (!one) { snprintf(why, cap, "ui.fake: no real window sends %.60s", ev); return 1; }
    if (!up && !pre && (mods & 6)) {
        char want[32];
        hua_px_key_event(c, mods, 0, want, sizeof(want));
        snprintf(why, cap, "ui.fake: with %s held a real window sends %s", (mods & 6) == 6 ? "Ctrl and Alt" : ((mods & 2) ? "Ctrl" : "Alt"), want);
        return 1;
    }
    return 0;
}

/* a letter of a script with no Latin letters (Greek, Cyrillic, Hebrew, Arabic, kana ..): its key is named by a Latin layout */
#ifndef _WIN32
static bool px_other_script(unsigned long cp) { return (cp >= 0x370 && cp < 0x2000) || (cp >= 0x2C00 && cp < 0xE000); }
#endif

/* Pointer moves (P3-20). Events: "move:x,y" (no button), "drag:x,y" (left button held), "up:x,y" (left button released),
   "leave" (pointer left the window), next to the old "click:x,y" (left button went down). x, y are window pixels. At most
   one move/drag every PX_MOVE_MS (16 ms, about 60 a second); the newest position is never lost: it waits in `pend` and is
   sent by the next step after the interval, or just before an up / click / leave. The same position twice in a row is
   not sent twice. */
#define PX_MOVE_MS 16

static void px_move_fmt(char* out, size_t cap, int kind, int x, int y) {
    snprintf(out, cap, "%s:%d,%d", kind == 2 ? "drag" : "move", x, y);
}

/* a new pointer position: returns 1 and the event text when it should go out now, else keeps it pending (returns 0) */
int hua_px_move_note(PxMove* m, int x, int y, int down, int64_t now_ms, char* out, size_t cap) {
    int kind = down ? 2 : 1;
    if (m->lkind == kind && m->lx == x && m->ly == y && !m->pend) return 0;
    if (m->last_ms != 0 && now_ms - m->last_ms < PX_MOVE_MS) { m->pend = 1; m->px = x; m->py = y; m->pkind = kind; return 0; }
    m->pend = 0; m->last_ms = now_ms ? now_ms : 1; m->lx = x; m->ly = y; m->lkind = kind;
    px_move_fmt(out, cap, kind, x, y);
    return 1;
}

/* the waiting position, if the interval has passed (force = 1: whatever the time, used before up / click / leave) */
int hua_px_move_flush(PxMove* m, int64_t now_ms, int force, char* out, size_t cap) {
    if (!m->pend) return 0;
    if (!force && now_ms - m->last_ms < PX_MOVE_MS) return 0;
    m->pend = 0; m->last_ms = now_ms ? now_ms : 1; m->lx = m->px; m->ly = m->py; m->lkind = m->pkind;
    px_move_fmt(out, cap, m->pkind, m->px, m->py);
    return 1;
}

/* microseconds until something of the window falls due by itself, -1 = nothing: the smaller of `best` and this pointer's waiting position */
static int64_t ui_move_due(const PxMove* m, int64_t now_ms, int64_t best) {
    if (!m->pend) return best;
    int64_t left = (PX_MOVE_MS - (now_ms - m->last_ms)) * 1000;
    if (left < 0) left = 0;
    return best < 0 || left < best ? left : best;
}
static int64_t ui_tick_due(void) {
    if (g_ui_tick_ms <= 0) return -1;
    int64_t left = (g_ui_tick_next - hua_clock_now_ms(hua_nothing())) * 1000;
    return left < 0 ? 0 : left;
}

/* forget the old position (pointer left the window or a new window opened) */
void hua_px_move_reset(PxMove* m) { memset(m, 0, sizeof(*m)); }

static bool g_px_fake = false;
static int64_t g_px_fgeo[5] = { 100, 100, 800, 600, 0 };
static int64_t g_px_fscr[64];
static int64_t g_px_fscr_n = 0;
static char* g_px_fclip = NULL;

static void px_fb_reset(void);
static void px_win_reset_all(void);
void hua_ui_fake(HuaVal screens) {
    g_px_fake = true;
    g_px_fscr_n = 0;
    if (screens.tag == HUA_LIST) {
        for (int64_t i = 0; i + 3 < screens.as.l->len && g_px_fscr_n + 4 <= 64; i += 4) {
            for (int k = 0; k < 4; k++) {
                HuaVal v = screens.as.l->items[i + k];
                g_px_fscr[g_px_fscr_n++] = v.tag == HUA_INT ? v.as.i : 0;
            }
        }
    }
    g_px_fgeo[0] = 100; g_px_fgeo[1] = 100; g_px_fgeo[2] = 800; g_px_fgeo[3] = 600; g_px_fgeo[4] = 0;
    free(g_px_fclip);
    g_px_fclip = NULL;
    g_px_head = g_px_tail = 0;
    g_px_cur_mods = 0;
    g_px_fake_mods = 0;
    px_fb_reset();
    px_win_reset_all();
}

/* sys.ui: the capability for windows, drawing and the clipboard (type ui.Ui); ui.fake(screens) turns the program's ui into the in-memory fake and returns the fake. */
static void px_new_fake(HuaCap* cap);
HuaVal hua_sys_ui(void) { return make_cap(CAP_UI); }
HuaVal hua_ui_fake_cap(HuaVal screens) {
    HuaVal v = make_cap(CAP_UI);
    v.as.cap->is_fake = true;
    px_new_fake(v.as.cap);   /* parks the older fake's pixels first, so the reset below does not wipe them */
    hua_ui_fake(screens);
    return v;
}

void hua_ui_fake_event(HuaVal ev) {
    const char* e = ev.tag == HUA_TEXT && ev.as.t ? ev.as.t : "";
    static char why[120];
    if (g_px_fake && hua_px_key_refused(e, g_px_fake_mods, why, sizeof(why))) hua_fault("R814", why);
    hua_px_event_push(e);
}

/* The folder part of a file path, without a trailing separator ("/" and "C:\\" keep theirs; no separator = ".").
   Both / and \\ separate, so it also works on a Windows path produced elsewhere. */
void hua_px_dirname(const char* path, char* out, size_t cap) {
    size_t n = strlen(path), k = n;
    while (k > 0 && path[k - 1] != '/' && path[k - 1] != '\\') k--;
    if (k == 0) { snprintf(out, cap, "."); return; }
    size_t e = k;                                   /* the directory is path[0..e) minus trailing separators */
    while (e > 1 && (path[e - 1] == '/' || path[e - 1] == '\\')) e--;
    if (e == 1 && (path[0] == '/' || path[0] == '\\')) e = 1;
    else if (e == 2 && path[1] == ':') e = 3 <= n ? 3 : 2;   /* "C:\\" keeps its separator */
    if (e + 1 > cap) e = cap - 1;
    memcpy(out, path, e);
    out[e] = 0;
}

/* sys.app_dir(): the folder holding the running program (UTF-8, no trailing separator); "" if the system will not say.
   With the fake window on (ui.fake) it answers "/fake/app", so tests of app code get a known folder. */
HuaVal hua_sys_os(void) {
#if defined(_WIN32)
    return hua_text("windows");
#elif defined(__APPLE__)
    return hua_text("macos");
#else
    return hua_text("linux");
#endif
}

HuaVal hua_sys_app_dir(void) {
    if (g_px_fake) return hua_text("/fake/app");
    char* full = NULL;
#ifdef _WIN32
    DWORD cap = 512;
    wchar_t* w = NULL;
    for (;;) {
        w = (wchar_t*)xmalloc(cap * sizeof(wchar_t));
        DWORD got = GetModuleFileNameW(NULL, w, cap);
        if (got == 0) { xfree(w); return hua_text(""); }
        if (got < cap) break;
        xfree(w);
        if (cap >= 32768) return hua_text("");
        cap *= 4;
    }
    full = rt_utf8_malloc(w);
    xfree(w);
#elif defined(__APPLE__)
    uint32_t sz = 0;
    _NSGetExecutablePath(NULL, &sz);
    char* raw = (char*)xmalloc((size_t)sz + 1);
    if (_NSGetExecutablePath(raw, &sz) == 0) {
        char* rp = realpath(raw, NULL);
        full = rp ? rp : strdup(raw);
    }
    xfree(raw);
#else
    size_t cap = 512;
    for (;;) {
        char* b = (char*)xmalloc(cap + 1);
        ssize_t r = readlink("/proc/self/exe", b, cap);
        if (r < 0) { xfree(b); return hua_text(""); }
        if ((size_t)r < cap) { b[r] = 0; full = strdup(b); xfree(b); break; }
        xfree(b);
        cap *= 4;
    }
#endif
    if (!full) return hua_text("");
    char* dir = (char*)xmalloc(strlen(full) + 3);
    hua_px_dirname(full, dir, strlen(full) + 3);
    HuaVal out = hua_text(dir);
    xfree(dir);
    free(full);
    return out;
}

static HuaVal px_int_list(const int64_t* v, int64_t n) {
    HuaVal l = hua_list_new();
    for (int64_t i = 0; i < n; i++) hua_list_add(&l, hua_int(v[i]));
    return l;
}


/* ---------------------------------------------------------------- scalable text (stb_truetype + embedded Inter)
   ui.text_width, ui.font_metrics, ui.text_fit, ui.draw_text, ui.fake_pixel. Inter Regular and SemiBold (SIL OFL 1.1, see
   fonts/OFL-Inter.txt) are embedded as hua_font_data.h and rasterized with stb_truetype.h (public domain). Sizes are CSS
   style pixel sizes (em height). A run is rendered into a software buffer: the caller gives the text colour AND the flat
   background colour behind it, each glyph's coverage mixes the two (integer, deterministic), and the finished block is
   copied to the window in one call. The old 8x16 ui.text / ui.glyph stay as they were (code, logs, fallback).
   Compile with -DHUA_NO_FONT to leave all of this out (the calls then measure and draw nothing). */
#ifndef HUA_NO_FONT
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#include "hua_font_data.h"

static stbtt_fontinfo g_ft[2];
static bool g_ft_ready[2] = { false, false };

static stbtt_fontinfo* ft_get(bool bold) {
    int k = bold ? 1 : 0;
    if (!g_ft_ready[k]) {
        const unsigned char* d = bold ? hua_font_bold : hua_font_regular;
        if (!stbtt_InitFont(&g_ft[k], d, stbtt_GetFontOffsetForIndex(d, 0))) return NULL;
        g_ft_ready[k] = true;
    }
    return &g_ft[k];
}

typedef struct { int font; int px; int glyph; unsigned char* bmp; int w, h, xoff, yoff; bool used; } FtGlyph;
#define FT_CACHE 2048
static FtGlyph g_ftc[FT_CACHE];
static int g_ftc_n = 0;

static void ft_cache_clear(void) {
    for (int i = 0; i < FT_CACHE; i++) {
        if (g_ftc[i].used && g_ftc[i].bmp) stbtt_FreeBitmap(g_ftc[i].bmp, NULL);
        g_ftc[i].used = false;
        g_ftc[i].bmp = NULL;
    }
    g_ftc_n = 0;
}

static FtGlyph* ft_glyph(bool bold, int px, int glyph, float scale) {
    if (g_ftc_n * 4 >= FT_CACHE * 3) ft_cache_clear();
    unsigned h = ((unsigned)glyph * 2654435761u) ^ ((unsigned)px * 40503u) ^ (bold ? 0x9e3779b1u : 0);
    for (unsigned i = 0; i < FT_CACHE; i++) {
        FtGlyph* g = &g_ftc[(h + i) % FT_CACHE];
        if (!g->used) {
            stbtt_fontinfo* f = ft_get(bold);
            g->used = true; g->font = bold ? 1 : 0; g->px = px; g->glyph = glyph;
            g->bmp = stbtt_GetGlyphBitmap(f, scale, scale, glyph, &g->w, &g->h, &g->xoff, &g->yoff);
            if (!g->bmp) { g->w = 0; g->h = 0; }
            g_ftc_n++;
            return g;
        }
        if (g->font == (bold ? 1 : 0) && g->px == px && g->glyph == glyph) return g;
    }
    return NULL;
}

static int ft_clamp_px(int64_t px) { return px < 4 ? 4 : (px > 200 ? 200 : (int)px); }

/* next UTF-8 code point; bad bytes give U+FFFD and advance one byte */
static int ft_next(const char** pp) {
    const unsigned char* p = (const unsigned char*)*pp;
    int c = p[0], n = 0, cp = 0xFFFD;
    if (c < 0x80) { cp = c; n = 1; }
    else if (c >= 0xC2 && c < 0xE0 && (p[1] & 0xC0) == 0x80) { cp = ((c & 0x1F) << 6) | (p[1] & 0x3F); n = 2; }
    else if (c >= 0xE0 && c < 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) { cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); n = 3; }
    else if (c >= 0xF0 && c < 0xF5 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) { cp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F); n = 4; }
    else n = 1;
    *pp += n;
    return cp;
}

/* Lay out a run: pen positions (rounded, pixels) of each glyph into gx[] (cap entries), returns the glyph count, and the
   total width in *w. Tabs and newlines count as a space. */
#define FT_MAXG 4096
static int g_ft_end[FT_MAXG];   /* pixel position after each laid-out glyph (the single UI thread owns it) */
static int ft_layout(const char* s, bool bold, int px, int* gid, int* gx, int* w) {
    stbtt_fontinfo* f = ft_get(bold);
    *w = 0;
    if (!f) return 0;
    float scale = stbtt_ScaleForMappingEmToPixels(f, (float)px);
    float pen = 0;
    int n = 0, prev = 0;
    while (*s && n < FT_MAXG) {
        int cp = ft_next(&s);
        if (cp == '\t' || cp == '\n' || cp == '\r') cp = ' ';
        int g = stbtt_FindGlyphIndex(f, cp);
        if (prev && g) pen += scale * (float)stbtt_GetGlyphKernAdvance(f, prev, g);
        int adv = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(f, g, &adv, &lsb);
        gid[n] = g;
        gx[n] = (int)floorf(pen + 0.5f);
        pen += scale * (float)adv;
        g_ft_end[n] = (int)floorf(pen + 0.5f);
        prev = g;
        n++;
    }
    *w = (int)floorf(pen + 0.5f);
    return n;
}

HuaVal hua_ui_text_width(HuaVal txt, int64_t px, bool bold) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    int gid[FT_MAXG], gx[FT_MAXG], w;
    ft_layout(s, bold, ft_clamp_px(px), gid, gx, &w);
    return hua_int(w);
}

/* [ascent, descent, line height] in pixels, all positive */
HuaVal hua_ui_font_metrics(int64_t px, bool bold) {
    HuaVal l = hua_list_new();
    stbtt_fontinfo* f = ft_get(bold);
    int a = 0, d = 0, g = 0;
    if (f) {
        float scale = stbtt_ScaleForMappingEmToPixels(f, (float)ft_clamp_px(px));
        stbtt_GetFontVMetrics(f, &a, &d, &g);
        int asc = (int)ceilf(scale * (float)a), des = (int)ceilf(scale * (float)(-d)), gap = (int)floorf(scale * (float)g + 0.5f);
        hua_list_add(&l, hua_int(asc));
        hua_list_add(&l, hua_int(des));
        hua_list_add(&l, hua_int(asc + des + gap));
    } else {
        hua_list_add(&l, hua_int(0)); hua_list_add(&l, hua_int(0)); hua_list_add(&l, hua_int(0));
    }
    return l;
}

/* how many characters (code points) of txt fit in max_w pixels */
HuaVal hua_ui_text_fit(HuaVal txt, int64_t px, bool bold, int64_t max_w) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    int gid[FT_MAXG], gx[FT_MAXG], w;
    int p = ft_clamp_px(px);
    int n = ft_layout(s, bold, p, gid, gx, &w);
    stbtt_fontinfo* f = ft_get(bold);
    if (!f || n == 0) return hua_int(0);
    int fit = 0;
    for (int i = 0; i < n; i++) {
        if (g_ft_end[i] > max_w) break;
        fit = i + 1;
    }
    return hua_int(fit);
}

/* ui.clip: a stack of rectangles, each already cut to the one under it; every paint call draws only inside the top one. */
#define PX_CLIPS 32
static int64_t g_clip[PX_CLIPS][4];
static int g_clip_n = 0, g_clip_over = 0;

static void px_clip_apply(void);
static void px_clip_cut(int64_t* x0, int64_t* y0, int64_t* x1, int64_t* y1);
static void px_clip_reset(void) { g_clip_n = 0; g_clip_over = 0; px_clip_apply(); }

void hua_ui_clip(int64_t x, int64_t y, int64_t w, int64_t h) {
    if (g_clip_n >= PX_CLIPS) { g_clip_over++; return; }
    int64_t lim = 1000000;
    if (x < -lim) x = -lim;
    if (x > lim) x = lim;
    if (y < -lim) y = -lim;
    if (y > lim) y = lim;
    if (w < 0) w = 0;
    if (w > 2 * lim) w = 2 * lim;
    if (h < 0) h = 0;
    if (h > 2 * lim) h = 2 * lim;
    int64_t x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    px_clip_cut(&x0, &y0, &x1, &y1);
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    int64_t* c = g_clip[g_clip_n++];
    c[0] = x0; c[1] = y0; c[2] = x1; c[3] = y1;
    px_clip_apply();
}

void hua_ui_unclip(void) {
    if (g_clip_over) { g_clip_over--; return; }
    if (g_clip_n) g_clip_n--;
    px_clip_apply();
}

static void px_clip_cut(int64_t* x0, int64_t* y0, int64_t* x1, int64_t* y1) {
    if (!g_clip_n) return;
    const int64_t* c = g_clip[g_clip_n - 1];
    if (*x0 < c[0]) *x0 = c[0];
    if (*y0 < c[1]) *y0 = c[1];
    if (*x1 > c[2]) *x1 = c[2];
    if (*y1 > c[3]) *y1 = c[3];
}

static bool px_clipped(int64_t x, int64_t y) {
    if (!g_clip_n) return false;
    const int64_t* c = g_clip[g_clip_n - 1];
    return x < c[0] || y < c[1] || x >= c[2] || y >= c[3];
}

/* A smooth shape: how much of the pixel (x, y) it covers, 0 to 1. kind 0 = the circle of a rounded corner, centre (a, b),
   radius r; kind 1 = a line with round ends from the centre of pixel (a, b) to that of pixel (c, d), r = half its thickness. */
typedef struct { int kind; double a, b, c, d, r; } PxShape;

static double px_cover(const PxShape* s, int64_t x, int64_t y) {
    double px = (double)x + 0.5, py = (double)y + 0.5, dx, dy;
    if (s->kind == 0) {
        dx = px - s->a; dy = py - s->b;
    } else {
        double ax = s->a + 0.5, ay = s->b + 0.5, vx = s->c - s->a, vy = s->d - s->b, len = vx * vx + vy * vy;
        double t = len > 0 ? ((px - ax) * vx + (py - ay) * vy) / len : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        dx = px - (ax + t * vx); dy = py - (ay + t * vy);
    }
    double v = s->r + 0.5 - sqrt(dx * dx + dy * dy);
    return v <= 0 ? 0 : (v >= 1 ? 1 : v);
}

static uint32_t px_mix_cover(uint32_t cur, uint32_t rgb, double v) {
    int a = (int)(v * 255.0 + 0.5);
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int c = (int)((cur >> sh) & 255), f = (int)((rgb >> sh) & 255);
        out |= (uint32_t)((f * a + c * (255 - a) + 127) / 255) << sh;
    }
    return out;
}

/* ui.box as three filled bands and four smooth corners, the same on every surface. r is the corner ellipse's width and
   height (as Windows RoundRect takes it), so the radius is r / 2. */
typedef void (*PxFillFn)(int64_t x0, int64_t y0, int64_t x1, int64_t y1, uint32_t rgb);
typedef void (*PxShapeFn)(int64_t x0, int64_t y0, int64_t x1, int64_t y1, const PxShape* s, uint32_t rgb);

static void px_box_parts(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, uint32_t rgb, PxFillFn fill, PxShapeFn shape) {
    if (w <= 0 || h <= 0 || w > 100000 || h > 100000 || x < -100000 || y < -100000 || x > 100000 || y > 100000) return;
    int64_t k = r / 2;
    if (k > w / 2) k = w / 2;
    if (k > h / 2) k = h / 2;
    if (k > 4096) k = 4096;
    if (k <= 0) { fill(x, y, x + w, y + h, rgb); return; }
    fill(x + k, y, x + w - k, y + k, rgb);
    fill(x, y + k, x + w, y + h - k, rgb);
    fill(x + k, y + h - k, x + w - k, y + h, rgb);
    for (int i = 0; i < 4; i++) {
        int64_t x0 = (i & 1) ? x + w - k : x, y0 = (i & 2) ? y + h - k : y;
        PxShape s = { 0, (double)((i & 1) ? x + w - k : x + k), (double)((i & 2) ? y + h - k : y + k), 0, 0, (double)k };
        shape(x0, y0, x0 + k, y0 + k, &s, rgb);
    }
}

/* ui.line: the box that holds it, and the shape */
static void px_line_parts(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t t, uint32_t rgb, PxShapeFn shape) {
    int64_t lim = 100000;
    if (t <= 0 || t > 1000 || x1 < -lim || x1 > lim || y1 < -lim || y1 > lim || x2 < -lim || x2 > lim || y2 < -lim || y2 > lim) return;
    int64_t m = t / 2 + 2;
    PxShape s = { 1, (double)x1, (double)y1, (double)x2, (double)y2, (double)t / 2.0 };
    shape((x1 < x2 ? x1 : x2) - m, (y1 < y2 ? y1 : y2) - m, (x1 > x2 ? x1 : x2) + m + 1, (y1 > y2 ? y1 : y2) + m + 1, &s, rgb);
}

#define PX_FAKE_W 1024
#define PX_FAKE_H 768
static uint32_t* g_px_fb = NULL;
static void px_blit(int64_t x, int64_t y, int w, int h, const uint32_t* rgb);

/* ui.fake: a filled rectangle (rect, box rows, glyph runs, clear) lands in the buffer ui.fake_pixel reads, like draw_text and draw_image */
static void px_fake_fill(int64_t x0, int64_t y0, int64_t x1, int64_t y1, uint32_t rgb) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PX_FAKE_W) x1 = PX_FAKE_W;
    if (y1 > PX_FAKE_H) y1 = PX_FAKE_H;
    px_clip_cut(&x0, &y0, &x1, &y1);
    if (x0 >= x1 || y0 >= y1) return;
    if (!g_px_fb) g_px_fb = (uint32_t*)calloc((size_t)PX_FAKE_W * PX_FAKE_H, sizeof(uint32_t));
    if (!g_px_fb) return;
    for (int64_t yy = y0; yy < y1; yy++)
        for (int64_t xx = x0; xx < x1; xx++) g_px_fb[yy * PX_FAKE_W + xx] = (rgb & 0xFFFFFFu) | 0x1000000u;
}

static void px_fake_shape(int64_t x0, int64_t y0, int64_t x1, int64_t y1, const PxShape* sh, uint32_t rgb) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PX_FAKE_W) x1 = PX_FAKE_W;
    if (y1 > PX_FAKE_H) y1 = PX_FAKE_H;
    px_clip_cut(&x0, &y0, &x1, &y1);
    if (x0 >= x1 || y0 >= y1) return;
    if (!g_px_fb) g_px_fb = (uint32_t*)calloc((size_t)PX_FAKE_W * PX_FAKE_H, sizeof(uint32_t));
    if (!g_px_fb) return;
    for (int64_t yy = y0; yy < y1; yy++)
        for (int64_t xx = x0; xx < x1; xx++) {
            double v = px_cover(sh, xx, yy);
            uint32_t* p = &g_px_fb[yy * PX_FAKE_W + xx];
            if (*p & 0x1000000u) { if (v > 0) *p = px_mix_cover(*p & 0xFFFFFFu, rgb, v) | 0x1000000u; }
            else if (v >= 0.5) *p = (rgb & 0xFFFFFFu) | 0x1000000u;
        }
}

static void px_fake_box(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, uint32_t rgb) {
    px_box_parts(x, y, w, h, r, rgb, px_fake_fill, px_fake_shape);
}

static void px_fake_glyph(int64_t x, int64_t y, int64_t scale, uint32_t rgb, HuaVal rows) {
    if (scale < 1 || scale > 16 || x < -1000000 || x > 1000000 || y < -1000000 || y > 1000000) return;
    const char* t = (rows.tag == HUA_TEXT && rows.as.t) ? rows.as.t : "";
    if (strlen(t) < 32) return;
    for (int row = 0; row < 16; row++) {
        char a = t[row * 2], b = t[row * 2 + 1];
        int hi = a >= '0' && a <= '9' ? a - '0' : (a >= 'a' && a <= 'f' ? a - 'a' + 10 : (a >= 'A' && a <= 'F' ? a - 'A' + 10 : -1));
        int lo = b >= '0' && b <= '9' ? b - '0' : (b >= 'a' && b <= 'f' ? b - 'a' + 10 : (b >= 'A' && b <= 'F' ? b - 'A' + 10 : -1));
        if (hi < 0 || lo < 0) continue;
        int bits = hi * 16 + lo, col = 0;
        while (col < 8) {
            if (!(bits & (0x80 >> col))) { col++; continue; }
            int start = col;
            while (col < 8 && (bits & (0x80 >> col))) col++;
            px_fake_fill(x + start * scale, y + row * scale, x + col * scale, y + (row + 1) * scale, rgb);
        }
    }
}

void hua_ui_draw_text(int64_t x, int64_t y, int64_t px, int64_t fg, int64_t bg, bool bold, HuaVal txt) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    int p = ft_clamp_px(px);
    stbtt_fontinfo* f = ft_get(bold);
    if (!f || !*s) return;
    int* gid = (int*)xmalloc(sizeof(int) * FT_MAXG);
    int* gx = (int*)xmalloc(sizeof(int) * FT_MAXG);
    int w = 0;
    int n = ft_layout(s, bold, p, gid, gx, &w);
    HuaVal m = hua_ui_font_metrics(p, bold);
    int asc = (int)m.as.l->items[0].as.i, lh = (int)m.as.l->items[2].as.i;
    int bh = lh > 0 ? lh : p;
    if (w > 8192) w = 8192;
    if (w <= 0 || bh <= 0) { xfree(gid); xfree(gx); return; }
    uint32_t* buf = (uint32_t*)xmalloc(sizeof(uint32_t) * (size_t)w * (size_t)bh);
    uint32_t bgc = (uint32_t)(bg & 0xFFFFFF), fgc = (uint32_t)(fg & 0xFFFFFF);
    for (size_t i = 0; i < (size_t)w * (size_t)bh; i++) buf[i] = bgc;
    float scale = stbtt_ScaleForMappingEmToPixels(f, (float)p);
    int fr = (fgc >> 16) & 255, fgg = (fgc >> 8) & 255, fb = fgc & 255;
    int br = (bgc >> 16) & 255, bgg = (bgc >> 8) & 255, bb = bgc & 255;
    for (int i = 0; i < n; i++) {
        FtGlyph* g = ft_glyph(bold, p, gid[i], scale);
        if (!g || !g->bmp) continue;
        for (int row = 0; row < g->h; row++) {
            int yy = asc + g->yoff + row;
            if (yy < 0 || yy >= bh) continue;
            for (int col = 0; col < g->w; col++) {
                int xx = gx[i] + g->xoff + col;
                if (xx < 0 || xx >= w) continue;
                int c = g->bmp[row * g->w + col];
                if (!c) continue;
                uint32_t cur = buf[(size_t)yy * w + xx];
                int cr = (cur >> 16) & 255, cg = (cur >> 8) & 255, cb = cur & 255;
                /* glyphs that overlap add their coverage on top of what is there */
                cr += ((fr - cr) * c + (fr >= cr ? 127 : -127)) / 255;
                cg += ((fgg - cg) * c + (fgg >= cg ? 127 : -127)) / 255;
                cb += ((fb - cb) * c + (fb >= cb ? 127 : -127)) / 255;
                (void)br; (void)bgg; (void)bb;
                buf[(size_t)yy * w + xx] = ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
            }
        }
    }
    if (g_px_fake) {
        if (!g_px_fb) { g_px_fb = (uint32_t*)calloc((size_t)PX_FAKE_W * PX_FAKE_H, sizeof(uint32_t)); }
        if (g_px_fb) {
            for (int row = 0; row < bh; row++) {
                int64_t yy = y + row;
                if (yy < 0 || yy >= PX_FAKE_H) continue;
                for (int col = 0; col < w; col++) {
                    int64_t xx = x + col;
                    if (xx < 0 || xx >= PX_FAKE_W || px_clipped(xx, yy)) continue;
                    g_px_fb[yy * PX_FAKE_W + xx] = buf[(size_t)row * w + col] | 0x1000000u;
                }
            }
        }
    } else {
        px_blit(x, y, w, bh, buf);
    }
    xfree(buf); xfree(gid); xfree(gx);
}

/* 0xRRGGBB of a pixel drawn by ui.draw_text on the fake window, -1 when nothing was drawn there (or outside) */
HuaVal hua_ui_fake_pixel(int64_t x, int64_t y) {
    if (!g_px_fb || x < 0 || y < 0 || x >= PX_FAKE_W || y >= PX_FAKE_H) return hua_int(-1);
    uint32_t v = g_px_fb[y * PX_FAKE_W + x];
    return hua_int((v & 0x1000000u) ? (int64_t)(v & 0xFFFFFF) : -1);
}
#else
HuaVal hua_ui_text_width(HuaVal txt, int64_t px, bool bold) { (void)txt; (void)px; (void)bold; return hua_int(0); }
HuaVal hua_ui_font_metrics(int64_t px, bool bold) { (void)px; (void)bold; return hua_list_new(); }
HuaVal hua_ui_text_fit(HuaVal txt, int64_t px, bool bold, int64_t max_w) { (void)txt; (void)px; (void)bold; (void)max_w; return hua_int(0); }
void hua_ui_draw_text(int64_t x, int64_t y, int64_t px, int64_t fg, int64_t bg, bool bold, HuaVal txt) { (void)x; (void)y; (void)px; (void)fg; (void)bg; (void)bold; (void)txt; }
HuaVal hua_ui_fake_pixel(int64_t x, int64_t y) { (void)x; (void)y; return hua_int(-1); }
static void px_blit(int64_t x, int64_t y, int w, int h, const uint32_t* rgb) { (void)x; (void)y; (void)w; (void)h; (void)rgb; }
static void px_fake_fill(int64_t x0, int64_t y0, int64_t x1, int64_t y1, uint32_t rgb) { (void)x0; (void)y0; (void)x1; (void)y1; (void)rgb; }
static void px_fake_box(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, uint32_t rgb) { (void)x; (void)y; (void)w; (void)h; (void)r; (void)rgb; }
static void px_fake_shape(int64_t x0, int64_t y0, int64_t x1, int64_t y1, const PxShape* sh, uint32_t rgb) { (void)x0; (void)y0; (void)x1; (void)y1; (void)sh; (void)rgb; }
static void px_fake_glyph(int64_t x, int64_t y, int64_t scale, uint32_t rgb, HuaVal rows) { (void)x; (void)y; (void)scale; (void)rgb; (void)rows; }
#endif

#ifndef HUA_NO_FONT
static void px_fb_reset(void) { free(g_px_fb); g_px_fb = NULL; }
#else
static void px_fb_reset(void) {}
#endif

/* ---------------------------------------------------------------- second windows (portable part)
   Up to 8 more top-level windows next to the main one. ui.win_open gives each an id (1, 2, 3 ... never reused);
   ui.target(id) chooses which window the paint calls (clear, rect, box, text, glyph, draw_text, present) draw into
   (0 = the main window, the default); ui.win_close(id) closes one. Events of a second window come through ui.step
   like the main window's, with "w<id>:" in front ("w2:click:10,20", "w2:close"). Under ui.fake the windows are
   bookkeeping only, with one fake_pixel buffer each. */
#define PX_MAXWIN 8
static int g_px_wid_next = 1;
static int g_px_wslot[PX_MAXWIN];       /* id of the window in this slot, 0 = free */
static int g_px_tgt = 0;                /* id of the draw target, 0 = main */
static int64_t g_px_resets = 0;         /* how often every window was reset (ui.fake): ids start again at 1 then */
#ifndef HUA_NO_FONT
static uint32_t* g_px_fbs[PX_MAXWIN + 1];   /* fake pixel buffers parked while their window is not the target (0 = main) */
#endif
static bool px_real_win_open(int slot, int id, HuaVal title, int64_t w, int64_t h);
static void px_real_win_close(int slot);

static int px_wslot(int id) {
    if (id <= 0) return -1;
    for (int i = 0; i < PX_MAXWIN; i++) if (g_px_wslot[i] == id) return i;
    return -1;
}

static bool px_target_select(int id) {
    if (id == g_px_tgt) return true;
    if (id != 0 && px_wslot(id) < 0) return false;
#ifndef HUA_NO_FONT
    int oi = g_px_tgt ? px_wslot(g_px_tgt) + 1 : 0, ni = id ? px_wslot(id) + 1 : 0;
    if (g_px_tgt == 0 || oi > 0) { g_px_fbs[oi] = g_px_fb; g_px_fb = g_px_fbs[ni]; g_px_fbs[ni] = NULL; }
#endif
    g_px_tgt = id;
    return true;
}

static void px_win_reset_all(void) {
#ifndef HUA_NO_FONT
    for (int i = 0; i <= PX_MAXWIN; i++) { free(g_px_fbs[i]); g_px_fbs[i] = NULL; }
#endif
    for (int i = 0; i < PX_MAXWIN; i++) g_px_wslot[i] = 0;
    g_px_tgt = 0;
    g_px_wid_next = 1;
    g_px_resets++;
}

HuaVal hua_ui_win_open(HuaVal title, int64_t w, int64_t h) {
    if (w < 1 || h < 1 || w > 16384 || h > 16384) return hua_int(0);
    int slot = -1;
    for (int i = 0; i < PX_MAXWIN; i++) if (g_px_wslot[i] == 0) { slot = i; break; }
    if (slot < 0) return hua_int(0);
    if (g_px_fake) {
        (void)title;
        g_px_wslot[slot] = g_px_wid_next++;
        return hua_int(g_px_wslot[slot]);
    }
    int id = g_px_wid_next;
    if (px_real_win_open(slot, id, title, w, h)) { g_px_wid_next++; g_px_wslot[slot] = id; return hua_int(id); }
    return hua_int(0);
}

void hua_ui_win_close(int64_t id64) {
    int id = (int)id64, slot = px_wslot(id);
    if (slot < 0) return;
    if (g_px_tgt == id) px_target_select(0);
    if (!g_px_fake) px_real_win_close(slot);
#ifndef HUA_NO_FONT
    free(g_px_fbs[slot + 1]);
    g_px_fbs[slot + 1] = NULL;
#endif
    g_px_wslot[slot] = 0;
}

HuaVal hua_ui_target(int64_t id) {
    if (id < 0 || id > 1000000) return hua_bool(false);
    px_clip_reset();
    return hua_bool(px_target_select((int)id));
}

/* ---- one set of pixels, windows and clip per ui.fake (B80). The globals above belong to g_px_owner; another fake's call
   parks them in its PxFake and loads that one's. sys.ui after ui.fake draws where the newest fake does. */
typedef struct {
#ifndef HUA_NO_FONT
    uint32_t* fb;
    uint32_t* fbs[PX_MAXWIN + 1];
#endif
    int wslot[PX_MAXWIN];
    int tgt, wid_next, clip_n, clip_over;
    int64_t clip[PX_CLIPS][4];
} PxFake;
static PxFake* g_px_owner = NULL;
static PxFake* g_px_newest = NULL;

/* moves the globals into s, leaving them empty */
static void px_park(PxFake* s) {
#ifndef HUA_NO_FONT
    s->fb = g_px_fb; g_px_fb = NULL;
    memcpy(s->fbs, g_px_fbs, sizeof(g_px_fbs)); memset(g_px_fbs, 0, sizeof(g_px_fbs));
#endif
    memcpy(s->wslot, g_px_wslot, sizeof(g_px_wslot)); memset(g_px_wslot, 0, sizeof(g_px_wslot));
    s->tgt = g_px_tgt; g_px_tgt = 0;
    s->wid_next = g_px_wid_next; g_px_wid_next = 1;
    s->clip_n = g_clip_n; s->clip_over = g_clip_over; g_clip_n = 0; g_clip_over = 0;
    memcpy(s->clip, g_clip, sizeof(g_clip));
}

static void px_load(PxFake* s) {
#ifndef HUA_NO_FONT
    g_px_fb = s->fb; s->fb = NULL;
    memcpy(g_px_fbs, s->fbs, sizeof(g_px_fbs)); memset(s->fbs, 0, sizeof(s->fbs));
#endif
    memcpy(g_px_wslot, s->wslot, sizeof(g_px_wslot));
    g_px_tgt = s->tgt; g_px_wid_next = s->wid_next;
    g_clip_n = s->clip_n; g_clip_over = s->clip_over;
    memcpy(g_clip, s->clip, sizeof(g_clip));
}

static void px_new_fake(HuaCap* cap) {
    if (g_px_owner) px_park(g_px_owner);
    g_px_owner = g_px_newest = (PxFake*)calloc(1, sizeof(PxFake));
    cap->ptr = g_px_owner;
}

static void px_use(HuaVal ui) {
    if (!g_px_fake || ui.tag != HUA_CAP) return;
    PxFake* s = ui.as.cap->is_fake ? (PxFake*)ui.as.cap->ptr : g_px_newest;
    if (!s || s == g_px_owner) return;
    if (g_px_owner) px_park(g_px_owner);
    px_load(s);
    g_px_owner = s;
}

static void px_fake_gone(HuaCap* cap) {
    PxFake* s = (PxFake*)cap->ptr;
    if (!s) return;
    if (s == g_px_owner) { px_park(s); g_px_owner = NULL; }
    if (s == g_px_newest) g_px_newest = NULL;
#ifndef HUA_NO_FONT
    free(s->fb);
    for (int i = 0; i <= PX_MAXWIN; i++) free(s->fbs[i]);
#endif
    free(s);
    cap->ptr = NULL;
}

void hua_ui_on_clear(HuaVal ui, int64_t color) { px_use(ui); hua_ui_clear(color); }
void hua_ui_on_rect(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, int64_t color) { px_use(ui); hua_ui_rect(x, y, w, h, color); }
void hua_ui_on_box(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t color) { px_use(ui); hua_ui_box(x, y, w, h, r, color); }
void hua_ui_on_line(HuaVal ui, int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t t, int64_t color) { px_use(ui); hua_ui_line(x1, y1, x2, y2, t, color); }
void hua_ui_on_clip(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h) { px_use(ui); hua_ui_clip(x, y, w, h); }
void hua_ui_on_unclip(HuaVal ui) { px_use(ui); hua_ui_unclip(); }
void hua_ui_on_glyph(HuaVal ui, int64_t x, int64_t y, int64_t scale, int64_t color, HuaVal rows) { px_use(ui); hua_ui_glyph(x, y, scale, color, rows); }
void hua_ui_on_draw_text(HuaVal ui, int64_t x, int64_t y, int64_t px, int64_t fg, int64_t bg, bool bold, HuaVal txt) { px_use(ui); hua_ui_draw_text(x, y, px, fg, bg, bold, txt); }
void hua_ui_on_draw_image(HuaVal ui, int64_t x, int64_t y, int64_t w, int64_t h, HuaVal pixels) { px_use(ui); hua_ui_draw_image(x, y, w, h, pixels); }
HuaVal hua_ui_on_fake_pixel(HuaVal ui, int64_t x, int64_t y) { px_use(ui); return hua_ui_fake_pixel(x, y); }
HuaVal hua_ui_on_win_open(HuaVal ui, HuaVal title, int64_t w, int64_t h) { px_use(ui); return hua_ui_win_open(title, w, h); }
void hua_ui_on_win_close(HuaVal ui, int64_t id) { px_use(ui); hua_ui_win_close(id); }
HuaVal hua_ui_on_target(HuaVal ui, int64_t id) { px_use(ui); return hua_ui_target(id); }

/* the main screen's work area first, then the others (Windows lists them; elsewhere unknown = empty) */
static int64_t px_real_screens(int64_t* out, int64_t cap);

static int64_t px_screens_now(int64_t* out, int64_t cap) {
    if (g_px_fake) {
        int64_t n = g_px_fscr_n < cap ? g_px_fscr_n : cap;
        for (int64_t i = 0; i < n; i++) out[i] = g_px_fscr[i];
        return n;
    }
    return px_real_screens(out, cap);
}

HuaVal hua_ui_screens(void) {
    int64_t s[64];
    int64_t n = px_screens_now(s, 64);
    return px_int_list(s, n);
}

HuaVal hua_ui_fit(int64_t x, int64_t y, int64_t w, int64_t h) {
    int64_t s[64], r[4] = { x, y, w, h };
    int64_t n = px_screens_now(s, 64);
    hua_px_fit_rect(r, s, n);
    return px_int_list(r, 4);
}

/* ---- the picture of a window: a software surface (0x00RRGGBB, one uint32 per pixel) the paint calls draw into and
   be_present copies to the window, so it is the same on every system */
typedef struct {
    bool open;
    uint32_t* px;                 /* cw * ch pixels, the window uses the top-left w * h */
    int w, h, cw, ch;
    uint32_t bg;                  /* the last ui.clear colour: fills what a resize exposes */
    PxMove mv;
    PxClick dc;
    unsigned long xwin;           /* X11: the window */
    void* xgc;                    /* X11: its graphics context */
    void* nat;                    /* Cocoa: the NSWindow */
} SwWin;
static SwWin g_sw[PX_MAXWIN + 1];     /* 0 = the main window, slot + 1 = a second window */
static void be_present(int idx);

static void sw_fill(SwWin* s, int x0, int y0, int x1, int y1, uint32_t c) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (g_clip_n) {
        const int64_t* k = g_clip[g_clip_n - 1];
        if (x0 < k[0]) x0 = (int)k[0];
        if (y0 < k[1]) y0 = (int)k[1];
        if (x1 > k[2]) x1 = (int)k[2];
        if (y1 > k[3]) y1 = (int)k[3];
    }
    for (int y = y0; y < y1; y++) {
        uint32_t* row = s->px + (size_t)y * s->cw;
        for (int x = x0; x < x1; x++) row[x] = c;
    }
}

static bool sw_surface(SwWin* s, int w, int h) {
    s->px = (uint32_t*)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    if (!s->px) return false;
    s->w = s->cw = w; s->h = s->ch = h;
    sw_fill(s, 0, 0, w, h, s->bg);
    return true;
}

/* the surface follows the window size like on Windows: the picture is kept, the buffer only grows (with slack), and
   what a resize exposes is painted in the last clear colour */
static void sw_set_size(SwWin* s, int nw, int nh) {
    int ow = s->w, oh = s->h;
    if (nw > s->cw || nh > s->ch) {
        int cw = nw > s->cw ? nw + 128 : s->cw, ch = nh > s->ch ? nh + 128 : s->ch;
        uint32_t* np = (uint32_t*)malloc((size_t)cw * (size_t)ch * sizeof(uint32_t));
        if (!np) return;
        for (size_t i = 0; i < (size_t)cw * (size_t)ch; i++) np[i] = s->bg;
        int cwid = ow < cw ? ow : cw, chgt = oh < ch ? oh : ch;
        for (int y = 0; y < chgt; y++) memcpy(np + (size_t)y * cw, s->px + (size_t)y * s->cw, (size_t)cwid * sizeof(uint32_t));
        free(s->px);
        s->px = np; s->cw = cw; s->ch = ch;
        s->w = nw; s->h = nh;
        return;
    }
    s->w = nw; s->h = nh;
    if (nw > ow) sw_fill(s, ow, 0, nw, nh, s->bg);
    if (nh > oh) sw_fill(s, 0, oh, nw, nh, s->bg);
}

static void sw_free_win(int idx) {
    SwWin* s = &g_sw[idx];
    free(s->px);
    memset(s, 0, sizeof(*s));
}

/* the window the paint calls draw into, NULL when it is gone */
static SwWin* sw_cur(void) {
    int idx = 0;
    if (g_px_tgt) { idx = px_wslot(g_px_tgt) + 1; if (idx <= 0) return NULL; }
    return g_sw[idx].open ? &g_sw[idx] : NULL;
}

#ifdef _WIN32
/* ---- the window thread
   Windows stops the thread that owns a window while a person drags it or holds its menu open. So the runtime makes one
   thread, at the first ui.open, that owns every window: it handles the messages, queues the event texts and shows the
   front picture. The program draws in g_sw, which is its own; be_present copies that to the front picture. What the thread
   notes of a window (its size, that it was closed) the program takes over in ui_pump, so for a program nothing moves while
   it works. Window calls that belong to the owning thread go there with win_call, never with the lock held. */
static HWND g_ui_hwnd = NULL;
typedef struct {
    int id;                 /* what its events say: 0 = the main window */
    bool live, gone;        /* it can be resized; a person closed it and the program has not taken note yet */
    int w, h;               /* the size it has now */
    uint32_t* front;        /* the picture shown last: fw * fh pixels */
    int fw, fh;
    size_t room;
    uint32_t bg;
} WinT;
static WinT g_wt[PX_MAXWIN + 1];
static HWND g_px_helper = NULL;
#define WM_HUA_CALL (WM_APP + 7)

/* what a window procedure leaves to Windows may be a drag that lasts for minutes: never with the lock held */
static LRESULT win_def(HWND h, UINT m, WPARAM w, LPARAM l) {
    px_unlock();
    LRESULT r = DefWindowProcW(h, m, w, l);
    px_lock();
    return r;
}
static LRESULT CALLBACK win_helper_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_HUA_CALL) return ((LRESULT (*)(void*))w)((void*)l);
    return DefWindowProcW(h, m, w, l);
}
static DWORD WINAPI win_thread(LPVOID ready) {
    WNDCLASSW wc = {0};
    MSG msg;
    wc.lpfnWndProc = win_helper_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"HooahUIHelper";
    RegisterClassW(&wc);
    g_px_helper = CreateWindowExW(0, L"HooahUIHelper", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, NULL, wc.hInstance, NULL);
    SetEvent((HANDLE)ready);
    if (!g_px_helper) return 1;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}
static bool win_thread_start(void) {
    static bool tried = false;
    if (tried) return g_px_helper != NULL;
    tried = true;
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    g_px_new = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!ready || !g_px_new) return false;
    InitializeCriticalSection(&g_px_cs);
    DWORD tid = 0;
    HANDLE th = CreateThread(NULL, 0, win_thread, ready, CREATE_SUSPENDED, &tid);
    if (th) {
        g_px_tid = tid;                 /* from here on the lock works */
        ResumeThread(th);
        WaitForSingleObject(ready, INFINITE);
        CloseHandle(th);
    }
    CloseHandle(ready);
    return g_px_helper != NULL;
}
static LRESULT win_call(LRESULT (*fn)(void*), void* arg) { return SendMessageW(g_px_helper, WM_HUA_CALL, (WPARAM)fn, (LPARAM)arg); }
static int g_rs_hit = 0;                        /* sizing edge being dragged by us (10..17) or 0 */
static RECT g_rs_rect;
static POINT g_rs_pt;
static int g_ui_resizable = 0;
static PxMove g_px_mv;
static int g_px_mvm = 0;                        /* the modifier keys of the last pointer move */
static PxClick g_px_dc;
static bool g_px_tracking = false;
static wchar_t g_ui_hi = 0;

/* the modifier keys as Windows sees them while it handles the message being processed */
static int ui_mods_live(void) {
    return ((GetKeyState(VK_SHIFT) & 0x8000) ? 1 : 0) | ((GetKeyState(VK_CONTROL) & 0x8000) ? 2 : 0) | ((GetKeyState(VK_MENU) & 0x8000) ? 4 : 0);
}
static void ui_push_event(const char* ev) { hua_px_event_push_m(ev, ui_mods_live()); }
static void ui_push_w(int id, const char* ev) { px_push_win(id, ev, ui_mods_live()); }

/* the window's last normal (not maximized, not minimized) rectangle in screen pixels, and whether it is maximized;
   kept up to date as the window moves, so it is still known after the window has closed */
static int64_t g_px_norm[4];
static bool g_px_have = false, g_px_max = false;
static void px_win_note(HWND h) {
    if (!h) return;
    if (IsZoomed(h)) { g_px_max = true; return; }
    if (IsIconic(h)) return;
    RECT r;
    if (!GetWindowRect(h, &r)) return;
    g_px_norm[0] = r.left; g_px_norm[1] = r.top;
    g_px_norm[2] = r.right - r.left; g_px_norm[3] = r.bottom - r.top;
    g_px_have = true;
    g_px_max = false;
}

static wchar_t* ui_utf8_to_wide(const char* s) {
    if (!s) s = "";
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    if (n <= 0) n = 1;
    wchar_t* w = (wchar_t*)xmalloc((size_t)n * sizeof(wchar_t));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

/* Clipboard text goes out as one or more "paste:<utf8>" events of at most 200 bytes each,
   cut at character boundaries, so a long paste still fits the 256-byte event slots. */
static void ui_push_clipboard(int id) {
    bool got = false;
    for (int i = 0; i < 6 && !got; i++) { if (i) Sleep(10); got = OpenClipboard(g_ui_hwnd); }   /* the program may just be using it */
    if (!got) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    if (h) {
        const wchar_t* w = (const wchar_t*)GlobalLock(h);
        if (w) {
            int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
            if (n > 1) {
                char* u = (char*)malloc((size_t)n);
                if (u) WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, NULL, NULL);
                size_t len = u ? (size_t)n - 1 : 0, pos = 0;
                while (pos < len) {
                    size_t take = (len - pos > 200) ? 200 : (len - pos);
                    while (take > 0 && pos + take < len && (((unsigned char)u[pos + take]) & 0xC0) == 0x80) take--;
                    if (take == 0) break;
                    char ev[256];
                    memcpy(ev, "paste:", 6);
                    memcpy(ev + 6, u + pos, take);
                    ev[6 + take] = 0;
                    ui_push_w(id, ev);
                    pos += take;
                }
                free(u);
            }
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
}

/* typed characters, one UTF-16 unit at a time, as "text:" */
static void ui_push_char(int id, wchar_t ch, int mods) {
    wchar_t pair[2];
    int cnt = 0;
    if (ch < 32 || ch == 127) return;
    if (ch >= 0xD800 && ch <= 0xDBFF) { g_ui_hi = ch; return; }
    if (ch >= 0xDC00 && ch <= 0xDFFF) {
        if (!g_ui_hi) return;
        pair[cnt++] = g_ui_hi;
    }
    pair[cnt++] = ch;
    g_ui_hi = 0;
    char ev[24] = "text:";
    int k = WideCharToMultiByte(CP_UTF8, 0, pair, cnt, ev + 5, (int)sizeof(ev) - 6, NULL, NULL);
    if (k <= 0) return;
    ev[5 + k] = 0;
    px_push_win(id, ev, mods);
}

/* the name of a virtual key on the current layout, NULL when it has none. Letters and the top row by position, everything
   else that types by the ASCII character it types with no modifier; one holds a one-character name. */
static const char* ui_key_name(WPARAM vk, char one[4]) {
    switch (vk) {
        case VK_TAB: return "TAB";
        case VK_RETURN: return "ENTER";
        case VK_ESCAPE: return "ESC";
        case VK_SPACE: return "SPACE";
        case VK_BACK: return "BACKSPACE";
        case VK_DELETE: return "DELETE";
        case VK_INSERT: return "INSERT";
        case VK_UP: return "UP";
        case VK_DOWN: return "DOWN";
        case VK_LEFT: return "LEFT";
        case VK_RIGHT: return "RIGHT";
        case VK_HOME: return "HOME";
        case VK_END: return "END";
        case VK_PRIOR: return "PGUP";
        case VK_NEXT: return "PGDN";
        case VK_SHIFT: return "SHIFT";
        case VK_CONTROL: return "CTRL";
        case VK_MENU: return "ALT";
        default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F12) { snprintf(one, 4, "F%d", (int)(vk - VK_F1 + 1)); return one; }
    one[1] = 0;
    if (vk >= 'A' && vk <= 'Z') { one[0] = (char)(vk + 32); return one; }
    if (vk >= '0' && vk <= '9') { one[0] = (char)vk; return one; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { one[0] = (char)('0' + (vk - VK_NUMPAD0)); return one; }
    if ((vk >= VK_MULTIPLY && vk <= VK_DIVIDE) || (vk >= 0xBA && vk < 0xE5)) {
        UINT c = MapVirtualKeyExW((UINT)vk, 2 /* MAPVK_VK_TO_CHAR */, GetKeyboardLayout(0));   /* a dead key has the top bit set */
        if (c >= 'A' && c <= 'Z') c += 32;
        if (c > 32 && c < 127) { one[0] = (char)c; return one; }
    }
    return NULL;
}

/* The keyboard messages of the main window (id 0) and the second ones. True when the message was used up. */
static bool ui_key_msg(int id, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            char one[4];
            wchar_t chs[8];
            int n = 0, mods = ui_mods_live(), typed = 0;
            bool sys = msg == WM_SYSKEYDOWN;
            if (sys && (wp == VK_F4 || wp == VK_SPACE) && (mods & 4)) return false;    /* Alt+F4 closes, Alt+Space opens the window's menu */
            if (sys && !(lp & (1L << 29)) && wp != VK_F10) return false;               /* no window has the keyboard (minimized) */
            /* what this press types is in the queue already (TranslateMessage ran before): it is taken here, so the
               key: event knows whether Ctrl+Alt is AltGr typing, and text: follows it with the same mods */
            MSG m;
            while (PeekMessageW(&m, hwnd, sys ? WM_SYSCHAR : WM_CHAR, sys ? WM_SYSDEADCHAR : WM_DEADCHAR, PM_REMOVE)) {
                if (m.message == WM_CHAR && n < 8) chs[n++] = (wchar_t)m.wParam;
            }
            for (int i = 0; i < n; i++) if (chs[i] >= 32 && chs[i] != 127) typed = (mods & 6) == 6;
            const char* name = ui_key_name(wp, one);
            if (typed) mods &= 1;
            if (name) {
                int code = (int)((lp >> 16) & 0x1FF);
                if (!code || px_mod_bit(name)) code = 0x1000 | (int)wp;                /* Windows reports the last Shift up only: one key */
                hua_px_key_down(id, code, name, mods, typed);
                if (!strcmp(name, "v") && (mods & 6) == 2) ui_push_clipboard(id);
            }
            if (!(mods & 6)) for (int i = 0; i < n; i++) ui_push_char(id, chs[i], mods);
            return true;
        }
        case WM_KEYUP:
        case WM_SYSKEYUP: {
            int code = (int)((lp >> 16) & 0x1FF);
            if (wp == VK_SHIFT || wp == VK_CONTROL || wp == VK_MENU) {
                if (GetKeyState((int)wp) & 0x8000) return true;                        /* the other one is still down */
                code = 0;
            }
            hua_px_key_up(id, code ? code : (0x1000 | (int)wp), ui_mods_live());
            return true;                                                               /* Alt or F10 alone must not start the menu */
        }
        case WM_CHAR:                                                                  /* no key press of its own: input methods, Alt+0233 */
            ui_push_char(id, (wchar_t)wp, ui_mods_live());
            return true;
        case WM_KILLFOCUS:
        case WM_ENTERMENULOOP:                                                         /* the menu takes the key releases */
            hua_px_keys_release(id, ui_mods_live());
            return false;
        default:
            return false;
    }
}

static int ui_dpi_percent(HWND hwnd) {
    typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
    HMODULE u = GetModuleHandleW(L"user32.dll");
    GetDpiForWindowFn fn = u ? (GetDpiForWindowFn)(void*)GetProcAddress(u, "GetDpiForWindow") : NULL;
    UINT dpi = fn ? fn(hwnd) : 96;
    if (dpi < 48) dpi = 96;
    return (int)((dpi * 100) / 96);
}

static void win_pixels(HDC hdc, const uint32_t* px, int w, int h, int row) {
    BITMAPINFO bi;
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = row;
    bi.bmiHeader.biHeight = -h;           /* top-down */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    SetDIBitsToDevice(hdc, 0, 0, (DWORD)w, (DWORD)h, 0, 0, 0, (UINT)h, px, &bi, DIB_RGB_COLORS);
}
static HWND win_of(int idx);
/* the program's picture is finished: keep a copy for the window thread and show it */
static void be_present(int idx) {
    SwWin* s = &g_sw[idx];
    WinT* t = &g_wt[idx];
    if (!s->open || s->w < 1 || s->h < 1) return;
    size_t need = (size_t)s->w * (size_t)s->h;
    px_lock();
    HWND h = win_of(idx);
    if (need > t->room) {
        uint32_t* more = (uint32_t*)malloc(need * sizeof(uint32_t));
        if (more) { free(t->front); t->front = more; t->room = need; }
    }
    if (need <= t->room) {
        for (int y = 0; y < s->h; y++) memcpy(t->front + (size_t)y * s->w, s->px + (size_t)y * s->cw, (size_t)s->w * sizeof(uint32_t));
        t->fw = s->w; t->fh = s->h; t->bg = s->bg;
    }
    px_unlock();
    HDC hdc = h ? GetDC(h) : NULL;
    if (!hdc) return;
    win_pixels(hdc, s->px, s->w, s->h, s->cw);
    ReleaseDC(h, hdc);
}

/* ---- on the window thread, with the lock held */
/* the front picture, and the last clear colour where the window is larger: never a black box while the program catches up */
static void win_show(HDC hdc, int idx) {
    WinT* t = &g_wt[idx];
    if (!t->live) return;
    int fw = t->front ? t->fw : 0, fh = t->front ? t->fh : 0;
    if (fw > 0 && fh > 0) win_pixels(hdc, t->front, fw, fh, fw);
    if (t->w <= fw && t->h <= fh) return;
    HBRUSH br = CreateSolidBrush(RGB((t->bg >> 16) & 255, (t->bg >> 8) & 255, t->bg & 255));
    RECT right = { fw, 0, t->w, t->h }, below = { 0, fh, fw < t->w ? fw : t->w, t->h };
    if (t->w > fw) FillRect(hdc, &right, br);
    if (t->h > fh) FillRect(hdc, &below, br);
    DeleteObject(br);
}
static bool win_resized(int idx, int nw, int nh) {
    WinT* t = &g_wt[idx];
    if (nw <= 0 || nh <= 0 || (nw == t->w && nh == t->h)) return false;
    t->w = nw; t->h = nh;
    HWND h = win_of(idx);
    HDC hdc = GetDC(h);
    win_show(hdc, idx);
    ReleaseDC(h, hdc);
    return true;
}
static void win_t_free(int idx) {
    free(g_wt[idx].front);
    memset(&g_wt[idx], 0, sizeof(WinT));
}

static void ui_close_all_wins(void);
static LRESULT CALLBACK ui_wndproc_main(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_DROPFILES: {
            /* one "drop:<path>" event per dropped file or folder, in the order Windows lists them, any path length */
            HDROP hd = (HDROP)wp;
            UINT cnt = DragQueryFileW(hd, 0xFFFFFFFFu, NULL, 0);
            for (UINT i = 0; i < cnt; i++) {
                UINT need = DragQueryFileW(hd, i, NULL, 0);
                if (need == 0) continue;
                wchar_t* w = (wchar_t*)malloc(((size_t)need + 1) * sizeof(wchar_t));
                if (!w) continue;
                DragQueryFileW(hd, i, w, need + 1);
                int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
                if (k > 1) {
                    char* ev = (char*)malloc((size_t)k + 8);
                    if (!ev) { free(w); continue; }
                    memcpy(ev, "drop:", 5);
                    WideCharToMultiByte(CP_UTF8, 0, w, -1, ev + 5, k, NULL, NULL);
                    ui_push_event(ev);
                    free(ev);
                }
                free(w);
            }
            DragFinish(hd);
            return 0;
        }
        case WM_MOVE:
            px_win_note(hwnd);
            return 0;
        case WM_NCHITTEST: {
            /* a comfortable sizing border (8 px at 100%, scaled with the screen) even where Windows 11 draws a thin one */
            if (g_ui_resizable && !IsIconic(hwnd)) {
                RECT wr;
                if (GetWindowRect(hwnd, &wr)) {
                    int64_t border = (8 * (int64_t)ui_dpi_percent(hwnd)) / 100;
                    int hit = hua_px_hit_test((int)(short)LOWORD(lp), (int)(short)HIWORD(lp), wr.left, wr.top, wr.right, wr.bottom, border, IsZoomed(hwnd) ? 1 : 0);
                    if (hit) return hit;
                }
            }
            return win_def(hwnd, msg, wp, lp);
        }
        case WM_MOUSEMOVE: {
            char buf[64];
            int x = (int)(short)LOWORD(lp), y = (int)(short)HIWORD(lp);
            if (g_rs_hit) {
                POINT p;
                int rc[4];
                GetCursorPos(&p);
                hua_px_size_rect(g_rs_hit, (int)g_rs_rect.left, (int)g_rs_rect.top, (int)g_rs_rect.right, (int)g_rs_rect.bottom,
                                 (int)(p.x - g_rs_pt.x), (int)(p.y - g_rs_pt.y), GetSystemMetrics(SM_CXMINTRACK), GetSystemMetrics(SM_CYMINTRACK), rc);
                SetWindowPos(hwnd, NULL, rc[0], rc[1], rc[2] - rc[0], rc[3] - rc[1], SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            if (!g_px_tracking) {
                TRACKMOUSEEVENT te;
                memset(&te, 0, sizeof(te));
                te.cbSize = sizeof(te); te.dwFlags = TME_LEAVE; te.hwndTrack = hwnd;
                if (TrackMouseEvent(&te)) g_px_tracking = true;
            }
            if (hua_px_move_note(&g_px_mv, x, y, (wp & MK_LBUTTON) != 0, (int64_t)GetTickCount64(), buf, sizeof(buf))) ui_push_event(buf);
            g_px_mvm = ui_mods_live();
            return 0;
        }
        case WM_MOUSELEAVE: {
            char buf[64];
            g_px_tracking = false;
            if (hua_px_move_flush(&g_px_mv, 0, 1, buf, sizeof(buf))) ui_push_event(buf);
            hua_px_move_reset(&g_px_mv);
            ui_push_event("leave");
            return 0;
        }
        case WM_LBUTTONDOWN: {
            char buf[64];
            if (hua_px_move_flush(&g_px_mv, 0, 1, buf, sizeof(buf))) ui_push_event(buf);
            SetCapture(hwnd);   /* a drag that leaves the window keeps reporting, and its up arrives */
            snprintf(buf, sizeof(buf), "click:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
            ui_push_event(buf);
            /* a second press close in time and place also sends dclick, after its (normal) click */
            if (hua_px_dclick_note(&g_px_dc, (int)(short)LOWORD(lp), (int)(short)HIWORD(lp), (int64_t)GetTickCount64(),
                                   (int)GetDoubleClickTime(), GetSystemMetrics(SM_CXDOUBLECLK) / 2, GetSystemMetrics(SM_CYDOUBLECLK) / 2)) {
                snprintf(buf, sizeof(buf), "dclick:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
                ui_push_event(buf);
            }
            return 0;
        }
        case WM_RBUTTONDOWN: {
            char buf[64];
            if (hua_px_move_flush(&g_px_mv, 0, 1, buf, sizeof(buf))) ui_push_event(buf);
            snprintf(buf, sizeof(buf), "rclick:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
            ui_push_event(buf);
            return 0;
        }
        case WM_LBUTTONUP: {
            char buf[64];
            if (g_rs_hit) { g_rs_hit = 0; if (GetCapture() == hwnd) ReleaseCapture(); return 0; }
            if (hua_px_move_flush(&g_px_mv, 0, 1, buf, sizeof(buf))) ui_push_event(buf);
            if (GetCapture() == hwnd) ReleaseCapture();
            snprintf(buf, sizeof(buf), "up:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
            ui_push_event(buf);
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
            px_win_note(hwnd);
            if (!g_wt[0].live || wp == SIZE_MINIMIZED) return win_def(hwnd, msg, wp, lp);
            int nw = (int)LOWORD(lp), nh = (int)HIWORD(lp);
            if (win_resized(0, nw, nh)) {
                char buf[48];
                snprintf(buf, sizeof(buf), "resize:%d,%d", nw, nh);
                hua_px_event_put_latest("resize:", buf, ui_mods_live());   /* only the newest size is worth a redraw */
            }
            return 0;
        }
        case WM_NCLBUTTONDOWN:
            /* Sizing is done here and not in Windows' own modal loop: that loop stops the app, so nothing could be
               redrawn until the button was released. With our own, ui.step keeps running and the app draws live. */
            if (g_ui_resizable && wp >= 10 && wp <= 17 && !IsZoomed(hwnd) && !IsIconic(hwnd)) {
                GetWindowRect(hwnd, &g_rs_rect);
                GetCursorPos(&g_rs_pt);
                g_rs_hit = (int)wp;
                SetCapture(hwnd);
                return 0;
            }
            return win_def(hwnd, msg, wp, lp);
        case WM_CAPTURECHANGED:
            g_rs_hit = 0;
            return 0;
        case WM_CANCELMODE:
            if (g_rs_hit) { g_rs_hit = 0; if (GetCapture() == hwnd) ReleaseCapture(); }
            return win_def(hwnd, msg, wp, lp);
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
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            win_show(hdc, 0);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            px_win_note(hwnd);
            hua_px_keys_release(0, ui_mods_live());
            DestroyWindow(hwnd);     /* its WM_DESTROY says quit, once */
            g_ui_hwnd = NULL;
            return 0;
        case WM_DESTROY:
            g_ui_hwnd = NULL;
            win_t_free(0);
            g_wt[0].gone = true;
            ui_close_all_wins();   /* closing the main window closes every second window with it */
            ui_push_event("quit");
            return 0;
        default:
            return win_def(hwnd, msg, wp, lp);
    }
}


/* ---- second windows (Windows part) */
static HWND g_whwnd[PX_MAXWIN];
static PxMove g_wmv[PX_MAXWIN];
static PxClick g_wdc[PX_MAXWIN];
static bool g_wtrack[PX_MAXWIN];
static bool g_w2_registered = false;

static HWND win_of(int idx) { return idx == 0 ? g_ui_hwnd : g_whwnd[idx - 1]; }

static void ui_win_free(int slot) {       /* on the window thread */
    win_t_free(slot + 1);
    g_whwnd[slot] = NULL;
    memset(&g_wmv[slot], 0, sizeof(PxMove));
    memset(&g_wdc[slot], 0, sizeof(PxClick));
    g_wtrack[slot] = false;
}

static LRESULT win_do_close(void* arg) {
    int slot = *(int*)arg;
    px_lock();
    HWND h = g_whwnd[slot];
    hua_px_keys_forget(g_wt[slot + 1].id);
    g_whwnd[slot] = NULL;           /* its WM_DESTROY finds no slot and does nothing */
    if (h) DestroyWindow(h);
    ui_win_free(slot);
    px_unlock();
    return 0;
}

static void px_real_win_close(int slot) {
    win_call(win_do_close, &slot);
    sw_free_win(slot + 1);
}

static void ui_close_all_wins(void) {
    for (int i = 0; i < PX_MAXWIN; i++) if (g_whwnd[i]) win_do_close(&i);
}

static LRESULT ui_win2_proc(int slot, int id, HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    char buf[64];
    switch (msg) {
        case WM_MOUSEMOVE: {
            int x = (int)(short)LOWORD(lp), y = (int)(short)HIWORD(lp);
            if (!g_wtrack[slot]) {
                TRACKMOUSEEVENT te;
                memset(&te, 0, sizeof(te));
                te.cbSize = sizeof(te); te.dwFlags = TME_LEAVE; te.hwndTrack = hwnd;
                if (TrackMouseEvent(&te)) g_wtrack[slot] = true;
            }
            if (hua_px_move_note(&g_wmv[slot], x, y, (wp & MK_LBUTTON) != 0, (int64_t)GetTickCount64(), buf, sizeof(buf))) ui_push_w(id, buf);
            g_px_mvm = ui_mods_live();
            return 0;
        }
        case WM_MOUSELEAVE:
            g_wtrack[slot] = false;
            if (hua_px_move_flush(&g_wmv[slot], 0, 1, buf, sizeof(buf))) ui_push_w(id, buf);
            hua_px_move_reset(&g_wmv[slot]);
            ui_push_w(id, "leave");
            return 0;
        case WM_LBUTTONDOWN: {
            int x = (int)(short)LOWORD(lp), y = (int)(short)HIWORD(lp);
            if (hua_px_move_flush(&g_wmv[slot], 0, 1, buf, sizeof(buf))) ui_push_w(id, buf);
            SetCapture(hwnd);
            snprintf(buf, sizeof(buf), "click:%d,%d", x, y);
            ui_push_w(id, buf);
            if (hua_px_dclick_note(&g_wdc[slot], x, y, (int64_t)GetTickCount64(), (int)GetDoubleClickTime(),
                                   GetSystemMetrics(SM_CXDOUBLECLK) / 2, GetSystemMetrics(SM_CYDOUBLECLK) / 2)) {
                snprintf(buf, sizeof(buf), "dclick:%d,%d", x, y);
                ui_push_w(id, buf);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (hua_px_move_flush(&g_wmv[slot], 0, 1, buf, sizeof(buf))) ui_push_w(id, buf);
            if (GetCapture() == hwnd) ReleaseCapture();
            snprintf(buf, sizeof(buf), "up:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
            ui_push_w(id, buf);
            return 0;
        case WM_RBUTTONDOWN:
            if (hua_px_move_flush(&g_wmv[slot], 0, 1, buf, sizeof(buf))) ui_push_w(id, buf);
            snprintf(buf, sizeof(buf), "rclick:%d,%d", (int)(short)LOWORD(lp), (int)(short)HIWORD(lp));
            ui_push_w(id, buf);
            return 0;
        case WM_MOUSEWHEEL: {
            int d = GET_WHEEL_DELTA_WPARAM(wp) / 120;
            if (d != 0) { snprintf(buf, sizeof(buf), "scroll:%d", -d); ui_push_w(id, buf); }
            return 0;
        }
        case WM_SIZE: {
            if (wp == SIZE_MINIMIZED) return win_def(hwnd, msg, wp, lp);
            int nw = (int)LOWORD(lp), nh = (int)HIWORD(lp);
            if (g_wt[slot + 1].live && win_resized(slot + 1, nw, nh)) {
                char pre[24], ev[64];
                snprintf(pre, sizeof(pre), "w%d:resize:", id);
                snprintf(ev, sizeof(ev), "w%d:resize:%d,%d", id, nw, nh);
                hua_px_event_put_latest(pre, ev, ui_mods_live());
            }
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            win_show(hdc, slot + 1);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            hua_px_keys_release(id, ui_mods_live());
            ui_push_w(id, "close");
            g_whwnd[slot] = NULL;
            DestroyWindow(hwnd);
            ui_win_free(slot);
            g_wt[slot + 1].gone = true;
            return 0;
        default:
            return win_def(hwnd, msg, wp, lp);
    }
}

static LRESULT CALLBACK hua_ui_wndproc2(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    int slot = -1;
    LRESULT r;
    px_lock();
    for (int i = 0; i < PX_MAXWIN; i++) if (g_whwnd[i] == hwnd) { slot = i; break; }
    if (slot < 0) r = win_def(hwnd, msg, wp, lp);
    else {
        int id = g_wt[slot + 1].id;
        r = ui_key_msg(id, hwnd, msg, wp, lp) ? 0 : ui_win2_proc(slot, id, hwnd, msg, wp, lp);
        if (g_wmv[slot].pend) px_news();        /* a position that falls due by itself: the program's wait must know */
    }
    px_unlock();
    return r;
}

static LRESULT CALLBACK hua_ui_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    px_lock();
    LRESULT r = ui_key_msg(0, hwnd, msg, wp, lp) ? 0 : ui_wndproc_main(hwnd, msg, wp, lp);
    if (g_px_mv.pend) px_news();
    px_unlock();
    return r;
}

typedef struct { int slot, id, w, h; const wchar_t* title; } WinOpen;
static LRESULT win_do_open2(void* arg) {
    WinOpen* o = (WinOpen*)arg;
    int slot = o->slot;
    if (!g_ui_hwnd) return 0;               /* a second window needs the main one */
    HINSTANCE hi = GetModuleHandleW(NULL);
    if (!g_w2_registered) {
        WNDCLASSW wc = {0};
        wc.lpfnWndProc = hua_ui_wndproc2;
        wc.hInstance = hi;
        wc.lpszClassName = L"HooahUIClass2";
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        if (!RegisterClassW(&wc)) return 0;
        g_w2_registered = true;
    }
    RECT rc = {0, 0, o->w, o->h};
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hw = CreateWindowExW(0, L"HooahUIClass2", o->title, WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hi, NULL);
    if (!hw) return 0;
    px_lock();
    ui_win_free(slot);
    WinT* t = &g_wt[slot + 1];
    t->id = o->id; t->w = o->w; t->h = o->h; t->bg = 0x202020; t->live = true;
    g_whwnd[slot] = hw;
    px_unlock();
    ShowWindow(hw, SW_SHOWNOACTIVATE);   /* a pop-out must not steal the main window's focus */
    UpdateWindow(hw);
    return 1;
}

static bool px_real_win_open(int slot, int id, HuaVal title, int64_t w, int64_t h) {
    SwWin* sf = &g_sw[slot + 1];
    if (!g_sw[0].open) return false;
    sw_free_win(slot + 1);
    sf->bg = 0x202020;
    if (!sw_surface(sf, (int)w, (int)h)) return false;
    wchar_t* wt = ui_utf8_to_wide(title.tag == HUA_TEXT ? title.as.t : "Hooah");
    WinOpen o = { slot, id, (int)w, (int)h, wt };
    bool ok = win_call(win_do_open2, &o) != 0;
    xfree(wt);
    if (!ok) { sw_free_win(slot + 1); return false; }
    sf->open = true;
    return true;
}

static LRESULT win_do_open(void* arg) {
    WinOpen* o = (WinOpen*)arg;
    HINSTANCE hi = GetModuleHandleW(NULL);
    WNDCLASSW wc = {0};
    wc.lpfnWndProc = hua_ui_wndproc;
    wc.hInstance = hi;
    wc.lpszClassName = L"HooahUIClass";
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassW(&wc);
    RECT rc = {0, 0, o->w, o->h};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    if (g_ui_resizable) style = WS_OVERLAPPEDWINDOW;
    AdjustWindowRect(&rc, style, FALSE);
    px_lock();
    g_px_head = g_px_tail = 0;
    hua_px_move_reset(&g_px_mv);
    hua_px_dclick_reset(&g_px_dc);
    hua_px_keys_forget(-1);
    g_px_tracking = false;
    g_ui_hi = 0;
    g_px_have = false;
    g_px_max = false;
    g_rs_hit = 0;
    win_t_free(0);
    px_unlock();
    HWND hw = CreateWindowExW(0, L"HooahUIClass", o->title, style | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top, NULL, NULL, hi, NULL);
    if (!hw) return 0;
    px_lock();
    g_ui_hwnd = hw;
    g_wt[0].w = o->w; g_wt[0].h = o->h; g_wt[0].bg = 0x202020; g_wt[0].live = true;
    px_win_note(hw);
    px_unlock();
    DragAcceptFiles(hw, TRUE);
    ShowWindow(hw, SW_SHOW);
    UpdateWindow(hw);
    if (g_ui_resizable) {
        char buf[32];
        snprintf(buf, sizeof(buf), "scale:%d", ui_dpi_percent(hw));
        ui_push_event(buf);
    }
    return 1;
}

void hua_ui_resizable(void) { g_ui_resizable = 1; }

static void ui_pump(void);
HuaVal hua_ui_open(HuaVal title, int64_t w, int64_t h) {
    if (g_px_fake) return hua_bool(false);          /* the fake window never opens a real one */
    if (g_ui_resizable) {
        /* Per-monitor DPI awareness (v2), looked up at run time so old Windows still starts. */
        typedef BOOL (WINAPI *SetDpiCtxFn)(HANDLE);
        HMODULE u = GetModuleHandleW(L"user32.dll");
        SetDpiCtxFn fn = u ? (SetDpiCtxFn)(void*)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
        if (fn) fn((HANDLE)(intptr_t)-4);
    }
    if (w < 1 || h < 1 || w > 16384 || h > 16384 || !win_thread_start()) return hua_bool(false);
    ui_pump();                                      /* a window closed since the last step makes room */
    if (g_sw[0].open) return hua_bool(false);
    sw_free_win(0);
    g_sw[0].bg = 0x202020;
    if (!sw_surface(&g_sw[0], (int)w, (int)h)) return hua_bool(false);
    g_px_cur_mods = 0;
    wchar_t* wt = ui_utf8_to_wide(title.tag == HUA_TEXT ? title.as.t : "Hooah");
    WinOpen o = { 0, 0, (int)w, (int)h, wt };
    bool ok = win_call(win_do_open, &o) != 0;
    xfree(wt);
    if (!ok) { sw_free_win(0); return hua_bool(false); }
    g_sw[0].open = true;
    return hua_bool(true);
}

static HuaVal px_fake_step(void) {
    char ev[PX_EV_LEN];
    if (hua_px_event_pop(ev, sizeof(ev))) return hua_text(ev);
    return hua_text("");
}

/* a timer that ends `us` microseconds from now, for a wait (the milliseconds of the wait calls can be 15 late) */
static HANDLE rt_tick_in(int64_t us) {
    static HANDLE tick = NULL;
    LARGE_INTEGER t;
    if (!tick) tick = CreateWaitableTimerExW(NULL, NULL, 0x2 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, Windows 10 1803 */, TIMER_ALL_ACCESS);
    if (!tick) tick = CreateWaitableTimerExW(NULL, NULL, 0, TIMER_ALL_ACCESS);
    t.QuadPart = -(us < 1 ? 1 : us) * 10;
    if (!tick || !SetWaitableTimer(tick, &t, 0, NULL, NULL, FALSE)) return NULL;
    return tick;
}

/* the window of this program that has the keyboard: the window thread's, or a console program's own */
static HWND ui_active_window(void) {
    GUITHREADINFO gi;
    memset(&gi, 0, sizeof gi);
    gi.cbSize = sizeof gi;
    if (g_px_tid && GetGUIThreadInfo(g_px_tid, &gi)) return gi.hwndActive;
    return GetActiveWindow();
}

static bool ui_is_open(void) { return g_sw[0].open; }
/* takes over what the window thread noted since the last time: closed windows and new sizes */
static void ui_pump(void) {
    bool gone[PX_MAXWIN + 1];
    int w[PX_MAXWIN + 1], h[PX_MAXWIN + 1];
    if (!g_px_tid) return;
    px_lock();
    ResetEvent(g_px_new);
    for (int i = 0; i <= PX_MAXWIN; i++) {
        gone[i] = g_wt[i].gone || (i > 0 && g_wt[0].gone);
        w[i] = g_wt[i].live ? g_wt[i].w : 0; h[i] = g_wt[i].h;
    }
    for (int i = 0; i <= PX_MAXWIN; i++) g_wt[i].gone = false;
    px_unlock();
    for (int i = PX_MAXWIN; i >= 0; i--) {
        SwWin* s = &g_sw[i];
        if (!s->open) continue;
        if (gone[i]) {
            if (i == 0 || g_px_tgt == g_px_wslot[i - 1]) px_target_select(0);
            if (i > 0) g_px_wslot[i - 1] = 0;           /* the id is gone: ui.target(id) answers false from now on */
            sw_free_win(i);
        } else if (w[i] > 0 && (w[i] != s->w || h[i] != s->h)) sw_set_size(s, w[i], h[i]);
    }
}
static int64_t ui_due_us(void) {
    px_lock();
    int64_t now = (int64_t)GetTickCount64(), d = ui_move_due(&g_px_mv, now, ui_tick_due());
    for (int i = 0; i < PX_MAXWIN; i++) if (g_whwnd[i]) d = ui_move_due(&g_wmv[i], now, d);
    px_unlock();
    return d;
}
static void ui_wait(int64_t us) {
    HANDLE on[2] = { g_px_new, rt_tick_in(us) };
    WaitForMultipleObjects(on[1] ? 2 : 1, on, FALSE, on[1] ? INFINITE : (DWORD)((us + 999) / 1000));
}

/* the next event of a window that was just pumped; false when there is none */
static bool ui_take(char ev[PX_EV_LEN]) {
    px_lock();
    if (hua_px_event_count() == 0 && hua_px_move_flush(&g_px_mv, (int64_t)GetTickCount64(), 0, ev, PX_EV_LEN)) px_push_win(0, ev, g_px_mvm);
    for (int i = 0; i < PX_MAXWIN; i++) {
        if (g_whwnd[i] && hua_px_event_count() == 0 && hua_px_move_flush(&g_wmv[i], (int64_t)GetTickCount64(), 0, ev, PX_EV_LEN)) px_push_win(g_wt[i + 1].id, ev, g_px_mvm);
    }
    px_unlock();
    if (hua_px_event_pop(ev, PX_EV_LEN)) return true;
    if (hua_ui_tick_poll(hua_clock_now_ms(hua_nothing()), 1)) { strcpy(ev, "tick"); return true; }
    return false;
}

/* waits for exactly as long as asked, or until there is an event: the window's own, or a pointer position or tick that falls due */
HuaVal hua_ui_step(int64_t timeout_ms) {
    if (g_px_fake) return px_fake_step();
    int64_t end = timeout_ms > 0 ? rt_mono_us() + (timeout_ms > 1000000000LL ? 1000000000LL : timeout_ms) * 1000 : 0;
    for (;;) {
        char ev[PX_EV_LEN];
        rt_stop_point();
        ui_pump();
        if (!ui_is_open() && hua_px_event_count() == 0) return hua_text("quit");
        if (ui_take(ev)) return hua_text(ev);
        int64_t left = timeout_ms > 0 ? end - rt_mono_us() : 0, due = ui_due_us();
        if (left <= 0) return hua_text("");
        ui_wait(due >= 0 && due < left ? due : left);
    }
}

HuaVal hua_ui_copy(HuaVal txt) {
    if (g_px_fake) {
        free(g_px_fclip);
        g_px_fclip = _strdup(txt.tag == HUA_TEXT && txt.as.t ? txt.as.t : "");
        return hua_bool(true);
    }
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

/* the clipboard's text, "" when there is none (or it is not text) */
HuaVal hua_ui_clip_get(void) {
    if (g_px_fake) return hua_text(g_px_fclip ? g_px_fclip : "");
    HuaVal out = hua_text("");
    for (int tries = 0; tries < 5; tries++) {
        if (OpenClipboard(g_ui_hwnd)) {
            HANDLE h = GetClipboardData(CF_UNICODETEXT);
            if (h) {
                const wchar_t* w = (const wchar_t*)GlobalLock(h);
                if (w) {
                    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
                    if (n > 1) {
                        char* u = (char*)xmalloc((size_t)n);
                        WideCharToMultiByte(CP_UTF8, 0, w, -1, u, n, NULL, NULL);
                        out = hua_text(u);
                        xfree(u);
                    }
                    GlobalUnlock(h);
                }
            }
            CloseClipboard();
            break;
        }
        Sleep(10);
    }
    return out;
}

static BOOL CALLBACK px_monitor_cb(HMONITOR m, HDC dc, LPRECT rc, LPARAM lp) {
    (void)dc; (void)rc;
    int64_t* a = (int64_t*)lp;   /* a[0] = count of integers so far, a[1..] = the work areas */
    MONITORINFO mi;
    memset(&mi, 0, sizeof(mi));
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(m, &mi) || a[0] + 4 > 60) return TRUE;
    int64_t at = a[0];
    bool primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    if (primary) {                       /* the main screen goes first */
        for (int64_t i = at - 1; i >= 0; i--) a[1 + i + 4] = a[1 + i];
        at = 0;
    }
    a[1 + at] = mi.rcWork.left; a[2 + at] = mi.rcWork.top;
    a[3 + at] = mi.rcWork.right - mi.rcWork.left; a[4 + at] = mi.rcWork.bottom - mi.rcWork.top;
    a[0] += 4;
    return TRUE;
}

static int64_t px_real_screens(int64_t* out, int64_t cap) {
    int64_t a[65];
    memset(a, 0, sizeof(a));
    EnumDisplayMonitors(NULL, NULL, px_monitor_cb, (LPARAM)a);
    int64_t n = a[0] < cap ? a[0] : cap;
    for (int64_t i = 0; i < n; i++) out[i] = a[1 + i];
    return n;
}

/* [x, y, w, h, maximized (0 or 1)] of the window in screen pixels (x, y, w, h = the normal rectangle, also while it is
   maximized); still answers after the window has closed; [] when no window was ever opened */
HuaVal hua_ui_geometry(void) {
    if (g_px_fake) { int64_t v[5]; for (int i = 0; i < 5; i++) v[i] = g_px_fgeo[i]; return px_int_list(v, 5); }
    px_lock();
    if (g_ui_hwnd) px_win_note(g_ui_hwnd);
    bool have = g_px_have;
    int64_t v[5] = { g_px_norm[0], g_px_norm[1], g_px_norm[2], g_px_norm[3], g_px_max ? 1 : 0 };
    px_unlock();
    if (!have) return hua_list_new();
    return px_int_list(v, 5);
}

/* move and size the window, clamped by hua_px_fit_rect first; true when a window was there to move */
HuaVal hua_ui_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized) {
    int64_t s[64], r[4] = { x, y, w, h };
    int64_t n = px_screens_now(s, 64);
    hua_px_fit_rect(r, s, n);
    if (g_px_fake) {
        for (int i = 0; i < 4; i++) g_px_fgeo[i] = r[i];
        g_px_fgeo[4] = maximized ? 1 : 0;
        return hua_bool(true);
    }
    HWND hw = g_sw[0].open ? g_ui_hwnd : NULL;
    if (!hw) return hua_bool(false);
    if (IsIconic(hw) || IsZoomed(hw)) ShowWindow(hw, SW_RESTORE);
    SetWindowPos(hw, NULL, (int)r[0], (int)r[1], (int)r[2], (int)r[3], SWP_NOZORDER | SWP_NOACTIVATE);
    if (maximized) ShowWindow(hw, SW_MAXIMIZE);
    px_lock();
    px_win_note(hw);
    if (maximized) g_px_max = true;
    px_unlock();
    ui_pump();
    return hua_bool(true);
}

#else
/* ---------------------------------------------------------------- real windows on Linux (X11) and macOS (Cocoa)
   The events, the
   throttled pointer moves, double-clicks, the paste chunks and the key names are shared with Windows (the same
   hua_px_* helpers); only the backend differs: X11 through libX11 loaded with dlopen at run time (a machine without it
   gets ui.open == false and a reason on stderr, never a link failure; Wayland desktops work through XWayland), Cocoa
   through the Objective-C runtime, AppKit and CoreGraphics, also loaded at run time (no -framework flags). */
static int g_sw_resizable = 0;
static int g_sw_mods = 0;             /* modifier keys of the native event handled last */
static char g_sw_err[300];
static int64_t g_sw_norm[4];
static bool g_sw_have = false, g_sw_max = false;

static int64_t sw_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 + 1;
}

/* the backend (X11 or Cocoa), below */
static bool be_start(void);
static bool be_create(int idx, const char* title, int w, int h);
static void be_destroy(int idx);
static void be_present(int idx);
static void be_pump(int wait_ms);
struct pollfd;
static void be_wait(struct pollfd* pf, int n, int64_t us);   /* until the window has something, one of pf[0..n-1] is ready or `us` is up (-1: no limit); pf has room for one more */
static bool be_clip_set(const char* utf8);
static char* be_clip_get(void);
static int64_t be_screens(int64_t* out, int64_t cap);
static bool be_geometry(int64_t out[5]);      /* the outer rectangle in screen pixels and maximized (0 or 1) of the main window */
static bool be_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized);
static int be_scale(void);                    /* percent: 100 = 96 dpi */

/* ---- events from the backends (the same texts as the Windows window procedures send) */
static int sw_id(int idx) { return idx <= 0 ? 0 : g_px_wslot[idx - 1]; }
static void sw_push(int idx, const char* ev, int mods) { px_push_win(sw_id(idx), ev, mods); }

static void sw_flush_move(int idx, int mods) {
    char b[64];
    if (hua_px_move_flush(&g_sw[idx].mv, 0, 1, b, sizeof(b))) sw_push(idx, b, mods);
}

static void sw_ev_move(int idx, int x, int y, bool down, int mods) {
    char b[64];
    if (hua_px_move_note(&g_sw[idx].mv, x, y, down, sw_now_ms(), b, sizeof(b))) sw_push(idx, b, mods);
}

static void sw_ev_leave(int idx, int mods) {
    sw_flush_move(idx, mods);
    hua_px_move_reset(&g_sw[idx].mv);
    sw_push(idx, "leave", mods);
}

/* btn 1 = left, 3 = right */
static void sw_ev_press(int idx, int btn, int x, int y, int mods) {
    char b[64];
    sw_flush_move(idx, mods);
    if (btn == 3) {
        snprintf(b, sizeof(b), "rclick:%d,%d", x, y);
        sw_push(idx, b, mods);
        return;
    }
    snprintf(b, sizeof(b), "click:%d,%d", x, y);
    sw_push(idx, b, mods);
    if (hua_px_dclick_note(&g_sw[idx].dc, x, y, sw_now_ms(), 500, 2, 2)) {
        snprintf(b, sizeof(b), "dclick:%d,%d", x, y);
        sw_push(idx, b, mods);
    }
}

static void sw_ev_release(int idx, int x, int y, int mods) {
    char b[64];
    sw_flush_move(idx, mods);
    snprintf(b, sizeof(b), "up:%d,%d", x, y);
    sw_push(idx, b, mods);
}

/* dir > 0 = the wheel turned up (scroll:-1 like Windows), dir < 0 = down */
static void sw_ev_wheel(int idx, int dir, int mods) {
    char b[32];
    snprintf(b, sizeof(b), "scroll:%d", -dir);
    sw_push(idx, b, mods);
}

/* Clipboard text goes out as one or more "paste:<utf8>" events of at most 200 bytes each, cut at character boundaries */
static void sw_push_paste(int idx, const char* u, int mods) {
    size_t len = strlen(u), pos = 0;
    while (pos < len) {
        size_t take = (len - pos > 200) ? 200 : (len - pos);
        while (take > 0 && pos + take < len && (((unsigned char)u[pos + take]) & 0xC0) == 0x80) take--;
        if (take == 0) break;
        char ev[256];
        memcpy(ev, "paste:", 6);
        memcpy(ev + 6, u + pos, take);
        ev[6 + take] = 0;
        sw_push(idx, ev, mods);
        pos += take;
    }
}

/* a key press: code tells the physical key, name is what hua_px_key_event takes (NULL = the key has none), text is what
   it types ("" = nothing): the key: event, the clipboard after Ctrl+V, the text: event */
static void sw_ev_key(int idx, int code, const char* name, const char* text, int mods) {
    int typed = text[0] && (mods & 4);
    if (typed) mods &= 1;
    if (name) {
        hua_px_key_down(sw_id(idx), code, name, mods, typed);
        if (!strcmp(name, "v") && (mods & 6) == 2) {
            char* t = be_clip_get();                       /* handles other events while it waits */
            if (t && g_sw[idx].open) sw_push_paste(idx, t, mods);
            free(t);
        }
    }
    if (text[0] && !(mods & 6)) {
        char b[48];
        snprintf(b, sizeof(b), "text:%s", text);
        sw_push(idx, b, mods);
    }
}

static void sw_blit_window(int idx) { if (g_sw[idx].open) be_present(idx); }

static void sw_ev_resized(int idx, int nw, int nh, int mods) {
    SwWin* s = &g_sw[idx];
    char pre[24], ev[64];
    if (!s->open || nw <= 0 || nh <= 0 || (nw == s->w && nh == s->h)) return;
    sw_set_size(s, nw, nh);
    sw_blit_window(idx);
    if (idx == 0) { snprintf(pre, sizeof(pre), "resize:"); snprintf(ev, sizeof(ev), "resize:%d,%d", nw, nh); }
    else { snprintf(pre, sizeof(pre), "w%d:resize:", g_px_wslot[idx - 1]); snprintf(ev, sizeof(ev), "w%d:resize:%d,%d", g_px_wslot[idx - 1], nw, nh); }
    hua_px_event_put_latest(pre, ev, mods);   /* only the newest size is worth a redraw */
}

static void sw_note_geometry(const int64_t g[5]) {
    if (g[4]) { g_sw_max = true; return; }
    for (int i = 0; i < 4; i++) g_sw_norm[i] = g[i];
    g_sw_have = true;
    g_sw_max = false;
}

/* closing the main window closes every second window with it; the geometry stays known */
static void sw_close_main(bool push_quit) {
    int64_t g[5];
    if (!g_sw[0].open) return;
    if (be_geometry(g)) sw_note_geometry(g);
    px_target_select(0);
    for (int i = 1; i <= PX_MAXWIN; i++) {
        if (g_sw[i].open) { be_destroy(i); sw_free_win(i); }
        g_px_wslot[i - 1] = 0;
    }
    be_destroy(0);
    sw_free_win(0);
    if (push_quit) hua_px_keys_release(0, g_sw_mods);
    hua_px_keys_forget(-1);
    if (push_quit) hua_px_event_push_m("quit", g_sw_mods);
}

/* the user closed a second window: "w<id>:close", then its id is gone */
static void sw_close_second(int idx) {
    hua_px_keys_release(sw_id(idx), g_sw_mods);
    sw_push(idx, "close", g_sw_mods);
    if (g_px_tgt == g_px_wslot[idx - 1]) px_target_select(0);
    g_px_wslot[idx - 1] = 0;
    be_destroy(idx);
    sw_free_win(idx);
}

static bool px_real_win_open(int slot, int id, HuaVal title, int64_t w, int64_t h) {
    (void)id;
    SwWin* s = &g_sw[slot + 1];
    if (!g_sw[0].open || s->open) return false;   /* a second window needs the main one */
    memset(s, 0, sizeof(*s));
    s->bg = 0x202020;
    if (!sw_surface(s, (int)w, (int)h)) return false;
    if (!be_create(slot + 1, title.tag == HUA_TEXT && title.as.t ? title.as.t : "Hooah", (int)w, (int)h)) { free(s->px); memset(s, 0, sizeof(*s)); return false; }
    s->open = true;
    return true;
}

static void px_real_win_close(int slot) {
    if (!g_sw[slot + 1].open) return;
    hua_px_keys_forget(g_px_wslot[slot]);
    be_destroy(slot + 1);
    sw_free_win(slot + 1);
}

/* ---- the window calls */
void hua_ui_resizable(void) { g_sw_resizable = 1; }

HuaVal hua_ui_open(HuaVal title, int64_t w, int64_t h) {
    if (g_px_fake) return hua_bool(false);          /* the fake window never opens a real one */
    if (w < 1 || h < 1 || w > 16384 || h > 16384) return hua_bool(false);
    if (g_sw[0].open) return hua_bool(false);
    if (!be_start()) {
        fprintf(stderr, "hua: ui window not opened: %s\n", g_sw_err[0] ? g_sw_err : "no window system is available");
        return hua_bool(false);
    }
    g_px_head = g_px_tail = 0;
    g_px_cur_mods = 0;
    hua_px_keys_forget(-1);
    g_sw_mods = 0;
    g_sw_have = false;
    g_sw_max = false;
    SwWin* s = &g_sw[0];
    memset(s, 0, sizeof(*s));
    s->bg = 0x202020;
    if (!sw_surface(s, (int)w, (int)h)) return hua_bool(false);
    if (!be_create(0, title.tag == HUA_TEXT && title.as.t ? title.as.t : "Hooah", (int)w, (int)h)) {
        free(s->px);
        memset(s, 0, sizeof(*s));
        fprintf(stderr, "hua: ui window not opened: %s\n", g_sw_err[0] ? g_sw_err : "the window system refused the window");
        return hua_bool(false);
    }
    s->open = true;
    if (g_sw_resizable) {
        char buf[32];
        snprintf(buf, sizeof(buf), "scale:%d", be_scale());
        hua_px_event_push_m(buf, 0);
    }
    return hua_bool(true);
}

static HuaVal px_fake_step(void) {
    char ev[PX_EV_LEN];
    if (hua_px_event_pop(ev, sizeof(ev))) return hua_text(ev);
    return hua_text("");
}

static bool ui_is_open(void) { return g_sw[0].open; }
static void ui_pump(void) { if (g_sw[0].open) be_pump(0); }
static int64_t ui_due_us(void) {
    int64_t now = sw_now_ms(), d = ui_tick_due();
    for (int i = 0; i <= PX_MAXWIN; i++) if (g_sw[i].open) d = ui_move_due(&g_sw[i].mv, now, d);
    return d;
}
static void ui_wait(int64_t us) { be_wait(NULL, 0, us); }

/* the next event of a window that was just pumped; false when there is none */
static bool ui_take(char ev[PX_EV_LEN]) {
    int64_t now = sw_now_ms();
    for (int i = 0; i <= PX_MAXWIN; i++) {
        if (g_sw[i].open && hua_px_event_count() == 0 && hua_px_move_flush(&g_sw[i].mv, now, 0, ev, PX_EV_LEN)) sw_push(i, ev, g_sw_mods);
    }
    if (hua_px_event_pop(ev, PX_EV_LEN)) return true;
    if (hua_ui_tick_poll(hua_clock_now_ms(hua_nothing()), 1)) { strcpy(ev, "tick"); return true; }
    return false;
}

/* waits for exactly as long as asked, or until there is an event: the window's own, or a pointer position or tick that falls due */
HuaVal hua_ui_step(int64_t timeout_ms) {
    if (g_px_fake) return px_fake_step();
    int64_t end = timeout_ms > 0 ? rt_mono_us() + (timeout_ms > 1000000000LL ? 1000000000LL : timeout_ms) * 1000 : 0;
    for (;;) {
        char ev[PX_EV_LEN];
        rt_stop_point();
        ui_pump();
        if (!ui_is_open() && hua_px_event_count() == 0) return hua_text("quit");
        if (ui_take(ev)) return hua_text(ev);
        int64_t left = timeout_ms > 0 ? end - rt_mono_us() : 0, due = ui_due_us();
        if (left <= 0) return hua_text("");
        ui_wait(due >= 0 && due < left ? due : left);
    }
}

#endif

/* ---- the paint calls, the same on every system */
void hua_ui_clear(int64_t hex) {
    px_clip_reset();
    if (g_px_fake) { px_fake_fill(0, 0, PX_FAKE_W, PX_FAKE_H, (uint32_t)(hex & 0xFFFFFF)); return; }
    SwWin* s = sw_cur();
    if (!s) return;
    s->bg = (uint32_t)(hex & 0xFFFFFF);
    sw_fill(s, 0, 0, s->w, s->h, s->bg);
}

void hua_ui_rect(int64_t x, int64_t y, int64_t w, int64_t h, int64_t hex) {
    if (g_px_fake) { if (w > 0 && h > 0) px_fake_fill(x, y, x + w, y + h, (uint32_t)(hex & 0xFFFFFF)); return; }
    SwWin* s = sw_cur();
    if (!s || w <= 0 || h <= 0) return;
    int64_t x1 = x + w, y1 = y + h;
    if (x < -1000000) x = -1000000;
    if (y < -1000000) y = -1000000;
    if (x1 > 1000000) x1 = 1000000;
    if (y1 > 1000000) y1 = 1000000;
    sw_fill(s, (int)x, (int)y, (int)x1, (int)y1, (uint32_t)(hex & 0xFFFFFF));
}

static void sw_fill64(int64_t x0, int64_t y0, int64_t x1, int64_t y1, uint32_t rgb) {
    SwWin* s = sw_cur();
    if (!s) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    if (x0 >= x1 || y0 >= y1) return;
    sw_fill(s, (int)x0, (int)y0, (int)x1, (int)y1, rgb);
}

static void sw_shape(int64_t x0, int64_t y0, int64_t x1, int64_t y1, const PxShape* sh, uint32_t rgb) {
    SwWin* s = sw_cur();
    if (!s) return;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s->w) x1 = s->w;
    if (y1 > s->h) y1 = s->h;
    px_clip_cut(&x0, &y0, &x1, &y1);
    for (int64_t y = y0; y < y1; y++)
        for (int64_t x = x0; x < x1; x++) {
            double v = px_cover(sh, x, y);
            uint32_t* p = &s->px[(size_t)y * s->cw + (size_t)x];
            if (v > 0) *p = px_mix_cover(*p, rgb, v);
        }
}

static void px_clip_apply(void) {}   /* every software paint loop asks the clip stack itself */

void hua_ui_line(int64_t x1, int64_t y1, int64_t x2, int64_t y2, int64_t t, int64_t hex) {
    uint32_t c = (uint32_t)(hex & 0xFFFFFF);
    px_line_parts(x1, y1, x2, y2, t, c, g_px_fake ? px_fake_shape : sw_shape);
}

void hua_ui_box(int64_t x, int64_t y, int64_t w, int64_t h, int64_t r, int64_t hex) {
    if (g_px_fake) { px_fake_box(x, y, w, h, r, (uint32_t)(hex & 0xFFFFFF)); return; }
    px_box_parts(x, y, w, h, r, (uint32_t)(hex & 0xFFFFFF), sw_fill64, sw_shape);
}

#ifndef HUA_NO_FONT
/* glyph coverage c (0..255) of colour (fr, fg, fb) over the pixel: the same rounding as ui.draw_text */
static uint32_t sw_mix(uint32_t cur, int fr, int fg, int fb, int c) {
    int cr = (cur >> 16) & 255, cg = (cur >> 8) & 255, cb = cur & 255;
    cr += ((fr - cr) * c + (fr >= cr ? 127 : -127)) / 255;
    cg += ((fg - cg) * c + (fg >= cg ? 127 : -127)) / 255;
    cb += ((fb - cb) * c + (fb >= cb ? 127 : -127)) / 255;
    return ((uint32_t)cr << 16) | ((uint32_t)cg << 8) | (uint32_t)cb;
}

/* ascent and line height in pixels, as ui.font_metrics gives them, without building a list */
static void sw_metrics(int px, bool bold, int* asc, int* lh) {
    stbtt_fontinfo* f = ft_get(bold);
    *asc = 0; *lh = 0;
    if (!f) return;
    float scale = stbtt_ScaleForMappingEmToPixels(f, (float)px);
    int a = 0, d = 0, g = 0;
    stbtt_GetFontVMetrics(f, &a, &d, &g);
    int as = (int)ceilf(scale * (float)a), de = (int)ceilf(scale * (float)(-d)), gap = (int)floorf(scale * (float)g + 0.5f);
    *asc = as;
    *lh = as + de + gap;
}

/* one line of text with a transparent background; (x, y) is its top-left */
static void sw_text_line(SwWin* s, int64_t x, int64_t y, int px, bool bold, uint32_t fg, const char* str) {
    stbtt_fontinfo* f = ft_get(bold);
    if (!f || !*str) return;
    int* gid = (int*)xmalloc(sizeof(int) * FT_MAXG);
    int* gx = (int*)xmalloc(sizeof(int) * FT_MAXG);
    int w = 0;
    int n = ft_layout(str, bold, px, gid, gx, &w);
    int asc = 0, lhx = 0;
    sw_metrics(px, bold, &asc, &lhx);
    float scale = stbtt_ScaleForMappingEmToPixels(f, (float)px);
    int fr = (fg >> 16) & 255, fgg = (fg >> 8) & 255, fb = fg & 255;
    for (int i = 0; i < n; i++) {
        FtGlyph* g = ft_glyph(bold, px, gid[i], scale);
        if (!g || !g->bmp) continue;
        for (int row = 0; row < g->h; row++) {
            int64_t yy = y + asc + g->yoff + row;
            if (yy < 0 || yy >= s->h) continue;
            for (int col = 0; col < g->w; col++) {
                int64_t xx = x + gx[i] + g->xoff + col;
                if (xx < 0 || xx >= s->w || px_clipped(xx, yy)) continue;
                int c = g->bmp[row * g->w + col];
                if (!c) continue;
                uint32_t* p = &s->px[(size_t)yy * s->cw + (size_t)xx];
                *p = sw_mix(*p, fr, fgg, fb, c);
            }
        }
    }
    xfree(gid); xfree(gx);
}

/* how many bytes of str fit in maxw pixels (at least one character, never more than the line) */
static size_t sw_fit_bytes(const char* str, int px, bool bold, int maxw) {
    int gid[FT_MAXG], gx[FT_MAXG], w;
    int n = ft_layout(str, bold, px, gid, gx, &w);
    int fit = 0;
    for (int i = 0; i < n; i++) { if (g_ft_end[i] > maxw) break; fit = i + 1; }
    if (fit == 0 && n > 0) fit = 1;
    const char* p = str;
    for (int i = 0; i < fit; i++) ft_next(&p);
    return (size_t)(p - str);
}

static int sw_text_w(const char* str, int px, bool bold) {
    int gid[FT_MAXG], gx[FT_MAXG], w;
    ft_layout(str, bold, px, gid, gx, &w);
    return w;
}
#endif

/* the system-font text of Windows (Segoe UI semibold) is the embedded Inter SemiBold here; w > 0 wraps at words inside w pixels */
void hua_ui_text(int64_t x, int64_t y, int64_t w, int64_t size, int64_t hex, HuaVal txt) {
#ifndef HUA_NO_FONT
    SwWin* s = sw_cur();
    const char* src = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    if (!s || !*src) return;
    int px = ft_clamp_px(size);
    uint32_t fg = (uint32_t)(hex & 0xFFFFFF);
    int asc0 = 0, lh = 0;
    sw_metrics(px, true, &asc0, &lh);
    if (lh <= 0) return;
    size_t cap = strlen(src) + 1;
    char* buf = (char*)xmalloc(cap);
    if (w <= 0) {
        size_t k = 0;
        for (const char* p = src; *p && k < 8000; p++) buf[k++] = (*p == '\n' || *p == '\r' || *p == '\t') ? ' ' : *p;
        buf[k] = 0;
        sw_text_line(s, x, y, px, true, fg, buf);
        xfree(buf);
        return;
    }
    int maxw = w > 100000 ? 100000 : (int)w;
    int64_t ly = y;
    const char* p = src;
    while (*p && ly < s->h) {
        const char* e = strchr(p, '\n');
        size_t plen = e ? (size_t)(e - p) : strlen(p);
        if (plen && p[plen - 1] == '\r') plen--;
        const char* q = p;
        const char* pend = p + plen;
        if (plen == 0) ly += lh;
        while (q < pend && ly < s->h) {
            size_t rem = (size_t)(pend - q);
            if (rem > 4000) rem = 4000;
            memcpy(buf, q, rem);
            buf[rem] = 0;
            size_t take = rem;
            if (sw_text_w(buf, px, true) > maxw) {
                size_t fit = sw_fit_bytes(buf, px, true, maxw);
                size_t brk = fit;
                if (buf[fit] != ' ') { while (brk > 0 && buf[brk - 1] != ' ') brk--; }   /* back to the last space that fits */
                take = brk > 0 ? brk : fit;
            }
            char sv = buf[take];
            buf[take] = 0;
            size_t shown = take;
            while (shown > 0 && buf[shown - 1] == ' ') shown--;
            buf[shown] = 0;
            sw_text_line(s, x, ly, px, true, fg, buf);
            buf[take] = sv;
            q += take;
            while (q < pend && *q == ' ' && take < rem) q++;
            ly += lh;
        }
        if (!e) break;
        p = e + 1;
    }
    xfree(buf);
#else
    (void)x; (void)y; (void)w; (void)size; (void)hex; (void)txt;
#endif
}

/* One 8x16 bitmap glyph: rows is 32 hex digits (16 rows, leftmost pixel = high bit), scaled by a whole number */
void hua_ui_glyph(int64_t x, int64_t y, int64_t scale, int64_t hex, HuaVal rows) {
    if (g_px_fake) { px_fake_glyph(x, y, scale, (uint32_t)(hex & 0xFFFFFF), rows); return; }
    SwWin* s = sw_cur();
    if (!s || scale < 1 || scale > 16) return;
    const char* t = (rows.tag == HUA_TEXT && rows.as.t) ? rows.as.t : "";
    if (strlen(t) < 32) return;
    for (int row = 0; row < 16; row++) {
        int hi = -1, lo = -1;
        char a = t[row * 2], b = t[row * 2 + 1];
        hi = a >= '0' && a <= '9' ? a - '0' : (a >= 'a' && a <= 'f' ? a - 'a' + 10 : (a >= 'A' && a <= 'F' ? a - 'A' + 10 : -1));
        lo = b >= '0' && b <= '9' ? b - '0' : (b >= 'a' && b <= 'f' ? b - 'a' + 10 : (b >= 'A' && b <= 'F' ? b - 'A' + 10 : -1));
        if (hi < 0 || lo < 0) continue;
        int bits = hi * 16 + lo, col = 0;
        while (col < 8) {
            if (!(bits & (0x80 >> col))) { col++; continue; }
            int start = col;
            while (col < 8 && (bits & (0x80 >> col))) col++;
            if (x > -1000000 && x < 1000000 && y > -1000000 && y < 1000000)
                sw_fill(s, (int)(x + start * scale), (int)(y + row * scale), (int)(x + col * scale), (int)(y + (row + 1) * scale), (uint32_t)(hex & 0xFFFFFF));
        }
    }
}

/* straight-alpha RGBA over a pixel */
static uint32_t sw_over(uint32_t dst, int r, int g, int b, int a) {
    if (a >= 255) return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
    int dr = (dst >> 16) & 255, dg = (dst >> 8) & 255, db = dst & 255;
    dr = (r * a + dr * (255 - a) + 127) / 255;
    dg = (g * a + dg * (255 - a) + 127) / 255;
    db = (b * a + db * (255 - a) + 127) / 255;
    return ((uint32_t)dr << 16) | ((uint32_t)dg << 8) | (uint32_t)db;
}

/* ui.draw_image(x, y, w, h, pixels): w * h pixels of 4 bytes (red, green, blue, alpha), rows from the top, alpha 0 = clear.
   A buffer shorter than w * h * 4 draws nothing. On the fake window the picture lands in the buffer ui.fake_pixel reads. */
void hua_ui_draw_image(int64_t x, int64_t y, int64_t w, int64_t h, HuaVal pixels) {
    if (pixels.tag != HUA_BYTES || w <= 0 || h <= 0 || w > 16384 || h > 16384) return;
    if ((int64_t)w * h * 4 > pixels.as.y->len) return;
    const unsigned char* d = pixels.as.y->data;
    if (g_px_fake) {
#ifndef HUA_NO_FONT
        if (!g_px_fb) g_px_fb = (uint32_t*)calloc((size_t)PX_FAKE_W * PX_FAKE_H, sizeof(uint32_t));
        if (!g_px_fb) return;
        for (int64_t row = 0; row < h; row++) {
            int64_t yy = y + row;
            if (yy < 0 || yy >= PX_FAKE_H) continue;
            for (int64_t col = 0; col < w; col++) {
                int64_t xx = x + col;
                if (xx < 0 || xx >= PX_FAKE_W || px_clipped(xx, yy)) continue;
                const unsigned char* q = d + ((size_t)row * (size_t)w + (size_t)col) * 4;
                if (q[3] == 0) continue;
                uint32_t cur = g_px_fb[yy * PX_FAKE_W + xx];
                uint32_t v = (cur & 0x1000000u) ? sw_over(cur & 0xFFFFFF, q[0], q[1], q[2], q[3]) : (((uint32_t)q[0] << 16) | ((uint32_t)q[1] << 8) | q[2]);
                g_px_fb[yy * PX_FAKE_W + xx] = v | 0x1000000u;
            }
        }
#endif
        return;
    }
    SwWin* s = sw_cur();
    if (!s) return;
    for (int64_t row = 0; row < h; row++) {
        int64_t yy = y + row;
        if (yy < 0 || yy >= s->h) continue;
        for (int64_t col = 0; col < w; col++) {
            int64_t xx = x + col;
            if (xx < 0 || xx >= s->w || px_clipped(xx, yy)) continue;
            const unsigned char* q = d + ((size_t)row * (size_t)w + (size_t)col) * 4;
            if (q[3] == 0) continue;
            uint32_t* p = &s->px[(size_t)yy * s->cw + (size_t)xx];
            *p = sw_over(*p, q[0], q[1], q[2], q[3]);
        }
    }
}

void hua_ui_present(void) {
    SwWin* s = sw_cur();
    if (!s) return;
    int idx = g_px_tgt ? px_wslot(g_px_tgt) + 1 : 0;
    be_present(idx);
}

#ifndef HUA_NO_FONT
static void px_blit(int64_t x, int64_t y, int w, int h, const uint32_t* rgb) {
    SwWin* s = sw_cur();
    if (!s) return;
    for (int row = 0; row < h; row++) {
        int64_t yy = y + row;
        if (yy < 0 || yy >= s->h) continue;
        for (int col = 0; col < w; col++) {
            int64_t xx = x + col;
            if (xx < 0 || xx >= s->w || px_clipped(xx, yy)) continue;
            s->px[(size_t)yy * s->cw + (size_t)xx] = rgb[(size_t)row * w + col] & 0xFFFFFF;
        }
    }
}
#endif

#ifndef _WIN32
HuaVal hua_ui_copy(HuaVal txt) {
    const char* t = txt.tag == HUA_TEXT && txt.as.t ? txt.as.t : "";
    if (g_px_fake) {
        free(g_px_fclip);
        g_px_fclip = strdup(t);
        return hua_bool(true);
    }
    if (!be_start()) return hua_bool(false);
    return hua_bool(be_clip_set(t));
}

HuaVal hua_ui_clip_get(void) {
    if (g_px_fake) return hua_text(g_px_fclip ? g_px_fclip : "");
    if (!be_start()) return hua_text("");
    char* t = be_clip_get();
    HuaVal out = hua_text(t ? t : "");
    free(t);
    return out;
}

static int64_t px_real_screens(int64_t* out, int64_t cap) {
    if (!be_start()) return 0;
    return be_screens(out, cap);
}

HuaVal hua_ui_geometry(void) {
    if (g_px_fake) { int64_t v[5]; for (int i = 0; i < 5; i++) v[i] = g_px_fgeo[i]; return px_int_list(v, 5); }
    if (g_sw[0].open) {
        int64_t g[5];
        if (be_geometry(g)) sw_note_geometry(g);
    }
    if (!g_sw_have) return hua_list_new();
    int64_t v[5] = { g_sw_norm[0], g_sw_norm[1], g_sw_norm[2], g_sw_norm[3], g_sw_max ? 1 : 0 };
    return px_int_list(v, 5);
}

HuaVal hua_ui_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized) {
    int64_t s[64], r[4] = { x, y, w, h };
    int64_t n = px_screens_now(s, 64);
    hua_px_fit_rect(r, s, n);
    if (g_px_fake) {
        for (int i = 0; i < 4; i++) g_px_fgeo[i] = r[i];
        g_px_fgeo[4] = maximized ? 1 : 0;
        return hua_bool(true);
    }
    if (!g_sw[0].open) return hua_bool(false);
    if (!be_place(r[0], r[1], r[2], r[3], maximized)) return hua_bool(false);
    int64_t g[5];
    if (be_geometry(g)) sw_note_geometry(g);
    if (maximized) g_sw_max = true;
    return hua_bool(true);
}

#include <limits.h>
#if defined(__linux__) && ULONG_MAX > 0xffffffffUL && !defined(HUA_NO_X11)
/* ---------------------------------------------------------------- X11 backend
   libX11 is loaded with dlopen when a window, the clipboard or the screens are first asked for. The few Xlib types used
   are declared here (their layouts are fixed by the X protocol on 64-bit systems), so building needs no X11 headers. */
extern void* dlopen(const char* file, int mode) __attribute__((weak));
extern void* dlsym(void* handle, const char* name) __attribute__((weak));

typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long window; } XAnyE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long window, root, subwindow, time;
                 int x, y, x_root, y_root; unsigned state, detail; int same_screen; } XPtrE;   /* key, button and motion events */
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long window, root, subwindow, time;
                 int x, y, x_root, y_root; int mode, detail, same_screen, focus; unsigned state; } XCrossE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long window;
                 int x, y, width, height, count; } XExposeE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long event, window;
                 int x, y, width, height, border_width; unsigned long above; int override_redirect; } XConfigE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long window, message_type;
                 int format; long l[5]; } XClientE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long owner, requestor, selection, target, property, time; } XSelReqE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long requestor, selection, target, property, time; } XSelE;
typedef struct { int type; unsigned long serial; int send_event; void* display; unsigned long window, selection, time; } XSelClrE;
typedef union { int type; XAnyE any; XPtrE ptr; XCrossE cross; XExposeE expose; XConfigE cfg; XClientE client; XSelReqE sreq; XSelE sel; XSelClrE sclr; long pad[24]; } XEv;
typedef struct { int width, height, xoffset, format; char* data; int byte_order, bitmap_unit, bitmap_bit_order, bitmap_pad, depth,
                 bytes_per_line, bits_per_pixel; unsigned long red_mask, green_mask, blue_mask; void* obdata; void* f[6]; } XImg;
typedef struct { long flags; int x, y, width, height, min_width, min_height, max_width, max_height, width_inc, height_inc;
                 int min_ax, min_ay, max_ax, max_ay, base_width, base_height, win_gravity; } XSizeH;
typedef struct { void* ext_data; unsigned long visualid; int cls; unsigned long red_mask, green_mask, blue_mask; int bits_per_rgb, map_entries; } XVis;

static struct {
    void* (*OpenDisplay)(const char*);
    int (*DefaultScreen)(void*);
    unsigned long (*RootWindow)(void*, int);
    int (*DisplayWidth)(void*, int);
    int (*DisplayHeight)(void*, int);
    XVis* (*DefaultVisual)(void*, int);
    int (*DefaultDepth)(void*, int);
    int (*ImageByteOrder)(void*);
    unsigned long (*CreateSimpleWindow)(void*, unsigned long, int, int, unsigned, unsigned, unsigned, unsigned long, unsigned long);
    int (*DestroyWindow)(void*, unsigned long);
    int (*MapWindow)(void*, unsigned long);
    int (*StoreName)(void*, unsigned long, const char*);
    int (*SelectInput)(void*, unsigned long, long);
    unsigned long (*InternAtom)(void*, const char*, int);
    int (*SetWMProtocols)(void*, unsigned long, unsigned long*, int);
    int (*Pending)(void*);
    int (*NextEvent)(void*, XEv*);
    int (*Flush)(void*);
    int (*Sync)(void*, int);
    int (*ConnectionNumber)(void*);
    int (*PutImage)(void*, unsigned long, void*, XImg*, int, int, int, int, unsigned, unsigned);
    void* (*CreateGC)(void*, unsigned long, unsigned long, void*);
    int (*FreeGC)(void*, void*);
    int (*InitImage)(XImg*);
    unsigned long (*LookupKeysym)(XPtrE*, int);
    int (*LookupString)(XPtrE*, char*, int, unsigned long*, void*);
    unsigned long (*KeycodeToKeysym)(void*, unsigned char, int, int);
    int (*ChangeProperty)(void*, unsigned long, unsigned long, unsigned long, int, int, const unsigned char*, int);
    int (*GetWindowProperty)(void*, unsigned long, unsigned long, long, long, int, unsigned long, unsigned long*, int*, unsigned long*, unsigned long*, unsigned char**);
    int (*Free)(void*);
    int (*MoveResizeWindow)(void*, unsigned long, int, int, unsigned, unsigned);
    int (*SetSelectionOwner)(void*, unsigned long, unsigned long, unsigned long);
    unsigned long (*GetSelectionOwner)(void*, unsigned long);
    int (*ConvertSelection)(void*, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long);
    int (*SendEvent)(void*, unsigned long, int, long, XEv*);
    int (*DeleteProperty)(void*, unsigned long, unsigned long);
    int (*TranslateCoordinates)(void*, unsigned long, unsigned long, int, int, int*, int*, unsigned long*);
    char* (*ResourceManagerString)(void*);
    void (*SetWMNormalHints)(void*, unsigned long, XSizeH*);
    long (*MaxRequestSize)(void*);
    void* (*SetErrorHandler)(int (*)(void*, void*));
    int (*SetDetectableAutoRepeat)(void*, int, int*);
    int (*RefreshKeyboardMapping)(XEv*);
} X;

static void* g_xdpy = NULL;
static bool g_x_failed = false;
static int g_x_scr = 0, g_x_depth = 24;
static unsigned long g_x_root = 0, g_x_clipwin = 0;
static int g_x_rshift = 16, g_x_gshift = 8, g_x_bshift = 0, g_x_rbits = 8, g_x_gbits = 8, g_x_bbits = 8;
static bool g_x_plain = true;                 /* the display's pixel layout is 0x00RRGGBB, so the surface is sent as it is */
static unsigned long A_PROTOCOLS, A_DELETE, A_NETNAME, A_UTF8, A_EXTENTS, A_STATE, A_MAXV, A_MAXH, A_WORKAREA, A_CLIPBOARD, A_TARGETS, A_TEXT, A_HUACLIP, A_INCR;
static char* g_x_clip = NULL;                 /* the text this program offers as the clipboard */
static int g_x_sel = 0;                       /* 0 = waiting, 1 = the answer is in the property, 2 = refused */
static bool g_x_geo_dirty = false;

#define XA_ATOM_ 4UL
#define XA_CARDINAL_ 6UL
#define XA_STRING_ 31UL
#define X_ANYPROP 0UL

static int x_error_handler(void* d, void* e) { (void)d; (void)e; return 0; }   /* a BadWindow after a close must not end the program */

#define XSYM(field, name) do { void* p_ = dlsym(h, name); if (!p_) { missing = name; goto fail_syms; } *(void**)(void*)&X.field = p_; } while (0)

static bool be_start(void) {
    if (g_xdpy) return true;
    if (g_x_failed) return false;
    const char* missing = NULL;
    void* h = NULL;
    g_x_failed = true;
    if (!dlopen || !dlsym) { snprintf(g_sw_err, sizeof(g_sw_err), "ui needs the dynamic loader (dlopen) to reach X11, and this build has none"); return false; }
    h = dlopen("libX11.so.6", 2);
    if (!h) h = dlopen("libX11.so", 2);
    if (!h) { snprintf(g_sw_err, sizeof(g_sw_err), "ui on Linux needs the X11 library (libX11.so.6) and it is not installed; install it (package libx11-6) and run on an X11 or XWayland desktop"); return false; }
    XSYM(OpenDisplay, "XOpenDisplay"); XSYM(DefaultScreen, "XDefaultScreen"); XSYM(RootWindow, "XRootWindow");
    XSYM(DisplayWidth, "XDisplayWidth"); XSYM(DisplayHeight, "XDisplayHeight"); XSYM(DefaultVisual, "XDefaultVisual");
    XSYM(DefaultDepth, "XDefaultDepth"); XSYM(ImageByteOrder, "XImageByteOrder"); XSYM(CreateSimpleWindow, "XCreateSimpleWindow");
    XSYM(DestroyWindow, "XDestroyWindow"); XSYM(MapWindow, "XMapWindow"); XSYM(StoreName, "XStoreName"); XSYM(SelectInput, "XSelectInput");
    XSYM(InternAtom, "XInternAtom"); XSYM(SetWMProtocols, "XSetWMProtocols"); XSYM(Pending, "XPending"); XSYM(NextEvent, "XNextEvent");
    XSYM(Flush, "XFlush"); XSYM(Sync, "XSync"); XSYM(ConnectionNumber, "XConnectionNumber"); XSYM(PutImage, "XPutImage");
    XSYM(CreateGC, "XCreateGC"); XSYM(FreeGC, "XFreeGC"); XSYM(InitImage, "XInitImage"); XSYM(LookupKeysym, "XLookupKeysym");
    XSYM(LookupString, "XLookupString"); XSYM(ChangeProperty, "XChangeProperty"); XSYM(GetWindowProperty, "XGetWindowProperty");
    XSYM(Free, "XFree"); XSYM(MoveResizeWindow, "XMoveResizeWindow"); XSYM(SetSelectionOwner, "XSetSelectionOwner");
    XSYM(GetSelectionOwner, "XGetSelectionOwner"); XSYM(ConvertSelection, "XConvertSelection"); XSYM(SendEvent, "XSendEvent");
    XSYM(DeleteProperty, "XDeleteProperty"); XSYM(TranslateCoordinates, "XTranslateCoordinates"); XSYM(ResourceManagerString, "XResourceManagerString");
    XSYM(SetWMNormalHints, "XSetWMNormalHints"); XSYM(MaxRequestSize, "XMaxRequestSize"); XSYM(SetErrorHandler, "XSetErrorHandler");
    XSYM(RefreshKeyboardMapping, "XRefreshKeyboardMapping");
    X.SetDetectableAutoRepeat = (int (*)(void*, int, int*))dlsym(h, "XkbSetDetectableAutoRepeat");   /* optional */
    *(void**)(void*)&X.KeycodeToKeysym = dlsym(h, "XkbKeycodeToKeysym");                          /* optional */
    goto syms_ok;
fail_syms:
    snprintf(g_sw_err, sizeof(g_sw_err), "ui on Linux found libX11 but it lacks %s", missing);
    return false;
syms_ok:
    g_xdpy = X.OpenDisplay(NULL);
    if (!g_xdpy) {
        const char* d = getenv("DISPLAY");
        snprintf(g_sw_err, sizeof(g_sw_err), d && *d ? "cannot open the X display \"%s\" (is the X server or XWayland running?)" : "no display: DISPLAY is not set (ui on Linux needs an X11 or XWayland desktop)", d ? d : "");
        return false;
    }
    X.SetErrorHandler(x_error_handler);
    g_x_scr = X.DefaultScreen(g_xdpy);
    g_x_root = X.RootWindow(g_xdpy, g_x_scr);
    g_x_depth = X.DefaultDepth(g_xdpy, g_x_scr);
    XVis* v = X.DefaultVisual(g_xdpy, g_x_scr);
    if ((g_x_depth != 24 && g_x_depth != 32) || !v || X.ImageByteOrder(g_xdpy) != 0) {
        snprintf(g_sw_err, sizeof(g_sw_err), "this X display has a %d-bit colour layout; ui needs a 24 or 32 bit little-endian one", g_x_depth);
        g_xdpy = NULL;
        return false;
    }
    /* where the colour bits sit: usually 0xff0000 / 0xff00 / 0xff, the layout of the surface, which then goes out untouched */
    unsigned long rm = v->red_mask, gm = v->green_mask, bm = v->blue_mask;
    g_x_plain = rm == 0xff0000UL && gm == 0xff00UL && bm == 0xffUL;
    if (rm && gm && bm) {
        g_x_rshift = 0; while (!((rm >> g_x_rshift) & 1)) g_x_rshift++;
        g_x_gshift = 0; while (!((gm >> g_x_gshift) & 1)) g_x_gshift++;
        g_x_bshift = 0; while (!((bm >> g_x_bshift) & 1)) g_x_bshift++;
        g_x_rbits = 0; while ((rm >> (g_x_rshift + g_x_rbits)) & 1) g_x_rbits++;
        g_x_gbits = 0; while ((gm >> (g_x_gshift + g_x_gbits)) & 1) g_x_gbits++;
        g_x_bbits = 0; while ((bm >> (g_x_bshift + g_x_bbits)) & 1) g_x_bbits++;
    }
    A_PROTOCOLS = X.InternAtom(g_xdpy, "WM_PROTOCOLS", 0); A_DELETE = X.InternAtom(g_xdpy, "WM_DELETE_WINDOW", 0);
    A_NETNAME = X.InternAtom(g_xdpy, "_NET_WM_NAME", 0); A_UTF8 = X.InternAtom(g_xdpy, "UTF8_STRING", 0);
    A_EXTENTS = X.InternAtom(g_xdpy, "_NET_FRAME_EXTENTS", 0); A_STATE = X.InternAtom(g_xdpy, "_NET_WM_STATE", 0);
    A_MAXV = X.InternAtom(g_xdpy, "_NET_WM_STATE_MAXIMIZED_VERT", 0); A_MAXH = X.InternAtom(g_xdpy, "_NET_WM_STATE_MAXIMIZED_HORZ", 0);
    A_WORKAREA = X.InternAtom(g_xdpy, "_NET_WORKAREA", 0); A_CLIPBOARD = X.InternAtom(g_xdpy, "CLIPBOARD", 0);
    A_TARGETS = X.InternAtom(g_xdpy, "TARGETS", 0); A_TEXT = X.InternAtom(g_xdpy, "TEXT", 0);
    A_HUACLIP = X.InternAtom(g_xdpy, "HUA_CLIPBOARD", 0); A_INCR = X.InternAtom(g_xdpy, "INCR", 0);
    g_x_clipwin = X.CreateSimpleWindow(g_xdpy, g_x_root, -10, -10, 1, 1, 0, 0, 0);   /* never mapped: owns the clipboard and receives its answers */
    if (X.SetDetectableAutoRepeat) X.SetDetectableAutoRepeat(g_xdpy, 1, NULL);
    g_x_failed = false;
    return true;
}

static int x_win_idx(unsigned long w) {
    for (int i = 0; i <= PX_MAXWIN; i++) if (g_sw[i].open && g_sw[i].xwin == w) return i;
    return -1;
}

static bool be_create(int idx, const char* title, int w, int h) {
    SwWin* s = &g_sw[idx];
    unsigned long win = X.CreateSimpleWindow(g_xdpy, g_x_root, 0, 0, (unsigned)w, (unsigned)h, 0, 0, 0);
    if (!win) { snprintf(g_sw_err, sizeof(g_sw_err), "the X server did not create a window"); return false; }
    /* KeyPress, KeyRelease, ButtonPress, ButtonRelease, EnterWindow, LeaveWindow, PointerMotion, Exposure, StructureNotify, FocusChange, PropertyChange */
    X.SelectInput(g_xdpy, win, 0x1L | 0x2L | 0x200000L | 0x4L | 0x8L | 0x10L | 0x20L | 0x40L | 0x8000L | 0x20000L | 0x400000L);
    X.StoreName(g_xdpy, win, title);
    X.ChangeProperty(g_xdpy, win, A_NETNAME, A_UTF8, 8, 0, (const unsigned char*)title, (int)strlen(title));
    unsigned long prot = A_DELETE;
    X.SetWMProtocols(g_xdpy, win, &prot, 1);
    XSizeH hints;
    memset(&hints, 0, sizeof(hints));
    if (!g_sw_resizable) { hints.flags = 16 | 32; hints.min_width = hints.max_width = w; hints.min_height = hints.max_height = h; }   /* PMinSize | PMaxSize */
    else { hints.flags = 16; hints.min_width = 160; hints.min_height = 100; }
    X.SetWMNormalHints(g_xdpy, win, &hints);
    s->xwin = win;
    s->xgc = X.CreateGC(g_xdpy, win, 0, NULL);
    X.MapWindow(g_xdpy, win);
    X.Flush(g_xdpy);
    return true;
}

static void be_destroy(int idx) {
    SwWin* s = &g_sw[idx];
    if (s->xgc) X.FreeGC(g_xdpy, s->xgc);
    if (s->xwin) X.DestroyWindow(g_xdpy, s->xwin);
    s->xgc = NULL;
    s->xwin = 0;
    X.Flush(g_xdpy);
}

static void be_present(int idx) {
    SwWin* s = &g_sw[idx];
    if (!g_xdpy || !s->open || !s->xwin) return;
    XImg img;
    memset(&img, 0, sizeof(img));
    uint32_t* conv = NULL;
    img.xoffset = 0; img.format = 2 /* ZPixmap */; img.byte_order = 0; img.bitmap_unit = 32; img.bitmap_bit_order = 0; img.bitmap_pad = 32;
    img.depth = g_x_depth; img.bits_per_pixel = 32;
    img.red_mask = 0xff0000UL; img.green_mask = 0xff00UL; img.blue_mask = 0xffUL;
    if (g_x_plain) {
        img.width = s->cw; img.height = s->ch; img.data = (char*)s->px; img.bytes_per_line = s->cw * 4;
    } else {
        conv = (uint32_t*)xmalloc((size_t)s->w * (size_t)s->h * 4);
        for (int y = 0; y < s->h; y++)
            for (int x = 0; x < s->w; x++) {
                uint32_t c = s->px[(size_t)y * s->cw + x];
                uint32_t r = ((c >> 16) & 255) >> (8 - g_x_rbits), g = ((c >> 8) & 255) >> (8 - g_x_gbits), b = (c & 255) >> (8 - g_x_bbits);
                conv[(size_t)y * s->w + x] = (r << g_x_rshift) | (g << g_x_gshift) | (b << g_x_bshift);
            }
        img.width = s->w; img.height = s->h; img.data = (char*)conv; img.bytes_per_line = s->w * 4;
    }
    if (X.InitImage(&img)) X.PutImage(g_xdpy, s->xwin, s->xgc, &img, 0, 0, 0, 0, (unsigned)s->w, (unsigned)s->h);
    X.Flush(g_xdpy);
    if (conv) xfree(conv);
}

static int x_mods(unsigned st) { return ((st & 1u) ? 1 : 0) | ((st & 4u) ? 2 : 0) | ((st & 8u) ? 4 : 0); }

/* the old keysyms (Latin 2 to 4 and 9, Cyrillic, Greek, Arabic, Hebrew, Thai ..) in Unicode: first keysym, first code point,
   how many follow in step. From X11/keysymdef.h, sorted. */
static const struct { unsigned short ks, cp, n; } x_old_keysyms[] = {
    {0x1a1,0x104,1}, {0x1a2,0x2d8,1}, {0x1a3,0x141,1}, {0x1a5,0x13d,1}, {0x1a6,0x15a,1}, {0x1a9,0x160,1},
    {0x1aa,0x15e,1}, {0x1ab,0x164,1}, {0x1ac,0x179,1}, {0x1ae,0x17d,1}, {0x1af,0x17b,1}, {0x1b1,0x105,1},
    {0x1b2,0x2db,1}, {0x1b3,0x142,1}, {0x1b5,0x13e,1}, {0x1b6,0x15b,1}, {0x1b7,0x2c7,1}, {0x1b9,0x161,1},
    {0x1ba,0x15f,1}, {0x1bb,0x165,1}, {0x1bc,0x17a,1}, {0x1bd,0x2dd,1}, {0x1be,0x17e,1}, {0x1bf,0x17c,1},
    {0x1c0,0x154,1}, {0x1c3,0x102,1}, {0x1c5,0x139,1}, {0x1c6,0x106,1}, {0x1c8,0x10c,1}, {0x1ca,0x118,1},
    {0x1cc,0x11a,1}, {0x1cf,0x10e,1}, {0x1d0,0x110,1}, {0x1d1,0x143,1}, {0x1d2,0x147,1}, {0x1d5,0x150,1},
    {0x1d8,0x158,1}, {0x1d9,0x16e,1}, {0x1db,0x170,1}, {0x1de,0x162,1}, {0x1e0,0x155,1}, {0x1e3,0x103,1},
    {0x1e5,0x13a,1}, {0x1e6,0x107,1}, {0x1e8,0x10d,1}, {0x1ea,0x119,1}, {0x1ec,0x11b,1}, {0x1ef,0x10f,1},
    {0x1f0,0x111,1}, {0x1f1,0x144,1}, {0x1f2,0x148,1}, {0x1f5,0x151,1}, {0x1f8,0x159,1}, {0x1f9,0x16f,1},
    {0x1fb,0x171,1}, {0x1fe,0x163,1}, {0x1ff,0x2d9,1}, {0x2a1,0x126,1}, {0x2a6,0x124,1}, {0x2a9,0x130,1},
    {0x2ab,0x11e,1}, {0x2ac,0x134,1}, {0x2b1,0x127,1}, {0x2b6,0x125,1}, {0x2b9,0x131,1}, {0x2bb,0x11f,1},
    {0x2bc,0x135,1}, {0x2c5,0x10a,1}, {0x2c6,0x108,1}, {0x2d5,0x120,1}, {0x2d8,0x11c,1}, {0x2dd,0x16c,1},
    {0x2de,0x15c,1}, {0x2e5,0x10b,1}, {0x2e6,0x109,1}, {0x2f5,0x121,1}, {0x2f8,0x11d,1}, {0x2fd,0x16d,1},
    {0x2fe,0x15d,1}, {0x3a2,0x138,1}, {0x3a3,0x156,1}, {0x3a5,0x128,1}, {0x3a6,0x13b,1}, {0x3aa,0x112,1},
    {0x3ab,0x122,1}, {0x3ac,0x166,1}, {0x3b3,0x157,1}, {0x3b5,0x129,1}, {0x3b6,0x13c,1}, {0x3ba,0x113,1},
    {0x3bb,0x123,1}, {0x3bc,0x167,1}, {0x3bd,0x14a,1}, {0x3bf,0x14b,1}, {0x3c0,0x100,1}, {0x3c7,0x12e,1},
    {0x3cc,0x116,1}, {0x3cf,0x12a,1}, {0x3d1,0x145,1}, {0x3d2,0x14c,1}, {0x3d3,0x136,1}, {0x3d9,0x172,1},
    {0x3dd,0x168,1}, {0x3de,0x16a,1}, {0x3e0,0x101,1}, {0x3e7,0x12f,1}, {0x3ec,0x117,1}, {0x3ef,0x12b,1},
    {0x3f1,0x146,1}, {0x3f2,0x14d,1}, {0x3f3,0x137,1}, {0x3f9,0x173,1}, {0x3fd,0x169,1}, {0x3fe,0x16b,1},
    {0x47e,0x203e,1}, {0x4a1,0x3002,1}, {0x4a2,0x300c,2}, {0x4a4,0x3001,1}, {0x4a5,0x30fb,1}, {0x4a6,0x30f2,1},
    {0x4a7,0x30a1,1}, {0x4a8,0x30a3,1}, {0x4a9,0x30a5,1}, {0x4aa,0x30a7,1}, {0x4ab,0x30a9,1}, {0x4ac,0x30e3,1},
    {0x4ad,0x30e5,1}, {0x4ae,0x30e7,1}, {0x4af,0x30c3,1}, {0x4b0,0x30fc,1}, {0x4b1,0x30a2,1}, {0x4b2,0x30a4,1},
    {0x4b3,0x30a6,1}, {0x4b4,0x30a8,1}, {0x4b5,0x30aa,2}, {0x4b7,0x30ad,1}, {0x4b8,0x30af,1}, {0x4b9,0x30b1,1},
    {0x4ba,0x30b3,1}, {0x4bb,0x30b5,1}, {0x4bc,0x30b7,1}, {0x4bd,0x30b9,1}, {0x4be,0x30bb,1}, {0x4bf,0x30bd,1},
    {0x4c0,0x30bf,1}, {0x4c1,0x30c1,1}, {0x4c2,0x30c4,1}, {0x4c3,0x30c6,1}, {0x4c4,0x30c8,1}, {0x4c5,0x30ca,6},
    {0x4cb,0x30d2,1}, {0x4cc,0x30d5,1}, {0x4cd,0x30d8,1}, {0x4ce,0x30db,1}, {0x4cf,0x30de,5}, {0x4d4,0x30e4,1},
    {0x4d5,0x30e6,1}, {0x4d6,0x30e8,6}, {0x4dc,0x30ef,1}, {0x4dd,0x30f3,1}, {0x4de,0x309b,2}, {0x5ac,0x60c,1},
    {0x5bb,0x61b,1}, {0x5bf,0x61f,1}, {0x5c1,0x621,26}, {0x5e0,0x640,19}, {0x6a1,0x452,2}, {0x6a3,0x451,1},
    {0x6a4,0x454,9}, {0x6ad,0x491,1}, {0x6ae,0x45e,2}, {0x6b0,0x2116,1}, {0x6b1,0x402,2}, {0x6b3,0x401,1},
    {0x6b4,0x404,9}, {0x6bd,0x490,1}, {0x6be,0x40e,2}, {0x6c0,0x44e,1}, {0x6c1,0x430,2}, {0x6c3,0x446,1},
    {0x6c4,0x434,2}, {0x6c6,0x444,1}, {0x6c7,0x433,1}, {0x6c8,0x445,1}, {0x6c9,0x438,8}, {0x6d1,0x44f,1},
    {0x6d2,0x440,4}, {0x6d6,0x436,1}, {0x6d7,0x432,1}, {0x6d8,0x44c,1}, {0x6d9,0x44b,1}, {0x6da,0x437,1},
    {0x6db,0x448,1}, {0x6dc,0x44d,1}, {0x6dd,0x449,1}, {0x6de,0x447,1}, {0x6df,0x44a,1}, {0x6e0,0x42e,1},
    {0x6e1,0x410,2}, {0x6e3,0x426,1}, {0x6e4,0x414,2}, {0x6e6,0x424,1}, {0x6e7,0x413,1}, {0x6e8,0x425,1},
    {0x6e9,0x418,8}, {0x6f1,0x42f,1}, {0x6f2,0x420,4}, {0x6f6,0x416,1}, {0x6f7,0x412,1}, {0x6f8,0x42c,1},
    {0x6f9,0x42b,1}, {0x6fa,0x417,1}, {0x6fb,0x428,1}, {0x6fc,0x42d,1}, {0x6fd,0x429,1}, {0x6fe,0x427,1},
    {0x6ff,0x42a,1}, {0x7a1,0x386,1}, {0x7a2,0x388,3}, {0x7a5,0x3aa,1}, {0x7a7,0x38c,1}, {0x7a8,0x38e,1},
    {0x7a9,0x3ab,1}, {0x7ab,0x38f,1}, {0x7ae,0x385,1}, {0x7af,0x2015,1}, {0x7b1,0x3ac,4}, {0x7b5,0x3ca,1},
    {0x7b6,0x390,1}, {0x7b7,0x3cc,2}, {0x7b9,0x3cb,1}, {0x7ba,0x3b0,1}, {0x7bb,0x3ce,1}, {0x7c1,0x391,17},
    {0x7d2,0x3a3,1}, {0x7d4,0x3a4,6}, {0x7e1,0x3b1,17}, {0x7f2,0x3c3,1}, {0x7f3,0x3c2,1}, {0x7f4,0x3c4,6},
    {0x8a1,0x23b7,1}, {0x8a4,0x2320,2}, {0x8a7,0x23a1,1}, {0x8a8,0x23a3,2}, {0x8aa,0x23a6,1}, {0x8ab,0x239b,1},
    {0x8ac,0x239d,2}, {0x8ae,0x23a0,1}, {0x8af,0x23a8,1}, {0x8b0,0x23ac,1}, {0x8bc,0x2264,1}, {0x8bd,0x2260,1},
    {0x8be,0x2265,1}, {0x8bf,0x222b,1}, {0x8c0,0x2234,1}, {0x8c1,0x221d,2}, {0x8c5,0x2207,1}, {0x8c8,0x223c,1},
    {0x8c9,0x2243,1}, {0x8cd,0x21d4,1}, {0x8ce,0x21d2,1}, {0x8cf,0x2261,1}, {0x8d6,0x221a,1}, {0x8da,0x2282,2},
    {0x8dc,0x2229,2}, {0x8de,0x2227,2}, {0x8ef,0x2202,1}, {0x8f6,0x192,1}, {0x8fb,0x2190,4}, {0x9e0,0x25c6,1},
    {0x9e1,0x2592,1}, {0x9e2,0x2409,1}, {0x9e3,0x240c,2}, {0x9e5,0x240a,1}, {0x9e8,0x2424,1}, {0x9e9,0x240b,1},
    {0x9ea,0x2518,1}, {0x9eb,0x2510,1}, {0x9ec,0x250c,1}, {0x9ed,0x2514,1}, {0x9ee,0x253c,1}, {0x9ef,0x23ba,2},
    {0x9f1,0x2500,1}, {0x9f2,0x23bc,2}, {0x9f4,0x251c,1}, {0x9f5,0x2524,1}, {0x9f6,0x2534,1}, {0x9f7,0x252c,1},
    {0x9f8,0x2502,1}, {0xaa1,0x2003,1}, {0xaa2,0x2002,1}, {0xaa3,0x2004,2}, {0xaa5,0x2007,4}, {0xaa9,0x2014,1},
    {0xaaa,0x2013,1}, {0xaae,0x2026,1}, {0xaaf,0x2025,1}, {0xab0,0x2153,8}, {0xab8,0x2105,1}, {0xabb,0x2012,1},
    {0xac3,0x215b,4}, {0xac9,0x2122,1}, {0xad0,0x2018,2}, {0xad2,0x201c,2}, {0xad4,0x211e,1}, {0xad5,0x2030,1},
    {0xad6,0x2032,2}, {0xad9,0x271d,1}, {0xaec,0x2663,1}, {0xaed,0x2666,1}, {0xaee,0x2665,1}, {0xaf0,0x2720,1},
    {0xaf1,0x2020,2}, {0xaf3,0x2713,1}, {0xaf4,0x2717,1}, {0xaf5,0x266f,1}, {0xaf6,0x266d,1}, {0xaf7,0x2642,1},
    {0xaf8,0x2640,1}, {0xaf9,0x260e,1}, {0xafa,0x2315,1}, {0xafb,0x2117,1}, {0xafc,0x2038,1}, {0xafd,0x201a,1},
    {0xafe,0x201e,1}, {0xbc2,0x22a4,1}, {0xbc4,0x230a,1}, {0xbca,0x2218,1}, {0xbcc,0x2395,1}, {0xbce,0x22a5,1},
    {0xbcf,0x25cb,1}, {0xbd3,0x2308,1}, {0xbdc,0x22a3,1}, {0xbfc,0x22a2,1}, {0xcdf,0x2017,1}, {0xce0,0x5d0,27},
    {0xda1,0xe01,58}, {0xddf,0xe3f,15}, {0xdf0,0xe50,10}, {0xea1,0x3131,51}, {0xed4,0x11a8,27}, {0xeef,0x316d,1},
    {0xef0,0x3171,1}, {0xef1,0x3178,1}, {0xef2,0x317f,1}, {0xef3,0x3181,1}, {0xef4,0x3184,1}, {0xef5,0x3186,1},
    {0xef6,0x318d,2}, {0xef8,0x11eb,1}, {0xef9,0x11f0,1}, {0xefa,0x11f9,1}, {0x13bc,0x152,2}, {0x13be,0x178,1},
    {0x20ac,0x20ac,1}, {0xff08,0x8,4}, {0xff0d,0xd,1}, {0xff1b,0x1b,1}, {0xffff,0x7f,1},
};
static unsigned long x_keysym_cp(unsigned long ks) {
    int lo = 0, hi = (int)(sizeof(x_old_keysyms) / sizeof(x_old_keysyms[0])) - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (ks < x_old_keysyms[m].ks) hi = m - 1;
        else if (ks >= (unsigned long)x_old_keysyms[m].ks + x_old_keysyms[m].n) lo = m + 1;
        else return x_old_keysyms[m].cp + (ks - x_old_keysyms[m].ks);
    }
    return 0;
}

/* the text a key types, as UTF-8; 0 when it types nothing */
static int x_key_text(unsigned long ks, char* out) {
    unsigned long cp = 0;
    if (ks >= 0x20 && ks <= 0x7e) cp = ks;
    else if (ks >= 0xa0 && ks <= 0xff) cp = ks;
    else if (ks >= 0x1000100UL && ks <= 0x110ffffUL) cp = ks - 0x1000000UL;
    else if (ks >= 0xffb0 && ks <= 0xffb9) cp = '0' + (ks - 0xffb0);
    else if (ks >= 0x100 && ks < 0xfd00) cp = x_keysym_cp(ks);
    else if (ks == 0xffac) cp = ',';
    else if (ks == 0xffaa) cp = '*'; else if (ks == 0xffab) cp = '+'; else if (ks == 0xffad) cp = '-';
    else if (ks == 0xffae) cp = '.'; else if (ks == 0xffaf) cp = '/'; else if (ks == 0xffbd) cp = '=';
    if (!cp || (cp >= 0xD800 && cp <= 0xDFFF)) return 0;
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F)); out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* the keysym of a key with no modifier, in layout group g (a key with fewer groups uses its last one) */
static unsigned long x_plain_keysym(XPtrE* e, int g) {
    if (!X.KeycodeToKeysym) { unsigned long k = g == 1 ? X.LookupKeysym(e, 2) : 0; return k ? k : X.LookupKeysym(e, 0); }
    for (; g > 0; g--) {
        unsigned long k = X.KeycodeToKeysym(g_xdpy, (unsigned char)e->detail, g, 0);
        if (k) return k;
    }
    return X.KeycodeToKeysym(g_xdpy, (unsigned char)e->detail, 0, 0);
}

/* the name of the key in a press event, NULL when it has none; now is the keysym with the modifiers and NumLock applied */
static const char* x_key_name(XPtrE* e, unsigned long now, char one[4]) {
    int group = (int)((e->state >> 13) & 3);
    unsigned long ks = x_plain_keysym(e, group);
    if (ks >= 0xff80 && ks <= 0xffbd) ks = now;           /* the number pad: what NumLock makes of it */
    one[1] = 0;
    switch (ks) {
        case 0xff09: case 0xfe20: return "TAB";
        case 0xff08: return "BACKSPACE";
        case 0xffff: case 0xff9f: return "DELETE";
        case 0xff63: case 0xff9e: return "INSERT";
        case 0xff52: case 0xff97: return "UP";
        case 0xff54: case 0xff99: return "DOWN";
        case 0xff51: case 0xff96: return "LEFT";
        case 0xff53: case 0xff98: return "RIGHT";
        case 0xff50: case 0xff95: return "HOME";
        case 0xff57: case 0xff9c: return "END";
        case 0xff55: case 0xff9a: return "PGUP";
        case 0xff56: case 0xff9b: return "PGDN";
        case 0x20: return "SPACE";
        case 0xff0d: case 0xff8d: return "ENTER";
        case 0xff1b: return "ESC";
        case 0xffe1: case 0xffe2: return "SHIFT";
        case 0xffe3: case 0xffe4: return "CTRL";
        case 0xffe9: case 0xffea: return "ALT";
        case 0xffaa: case 0xffab: case 0xffac: case 0xffad: case 0xffae: case 0xffaf: one[0] = (char)(ks - 0xff80); return one;   /* * + , - . / */
        case 0xffbd: one[0] = '='; return one;
        default: break;
    }
    if (ks >= 0xffbe && ks <= 0xffc9) { snprintf(one, 4, "F%d", (int)(ks - 0xffbe + 1)); return one; }
    if (ks >= 0xffb0 && ks <= 0xffb9) { one[0] = (char)('0' + (ks - 0xffb0)); return one; }
    /* the top row by position (PC keycodes, told by the space bar), whatever the layout types there */
    if (e->detail >= 10 && e->detail <= 19 && X.KeycodeToKeysym && X.KeycodeToKeysym(g_xdpy, 65, 0, 0) == 0x20) { one[0] = (char)('0' + (e->detail - 9) % 10); return one; }
    if (px_other_script(ks >= 0x1000100UL ? ks - 0x1000000UL : x_keysym_cp(ks))) {
        for (int g = 0; g < 4 && X.KeycodeToKeysym; g++) {
            unsigned long k = X.KeycodeToKeysym(g_xdpy, (unsigned char)e->detail, g, 0);
            if (k >= 'a' && k <= 'z') { one[0] = (char)k; return one; }
        }
        return NULL;
    }
    if (ks >= 'A' && ks <= 'Z') ks += 32;
    if (ks > 0x20 && ks < 0x7f) { one[0] = (char)ks; return one; }
    return NULL;
}

static void x_selection_request(XSelReqE* rq) {
    XEv ans;
    memset(&ans, 0, sizeof(ans));
    ans.sel.type = 31;                                  /* SelectionNotify */
    ans.sel.requestor = rq->requestor; ans.sel.selection = rq->selection; ans.sel.target = rq->target; ans.sel.time = rq->time;
    unsigned long prop = rq->property ? rq->property : rq->target;
    ans.sel.property = 0;                               /* None = refused */
    if (rq->selection == A_CLIPBOARD && g_x_clip) {
        if (rq->target == A_TARGETS) {
            unsigned long list[4] = { A_TARGETS, A_UTF8, XA_STRING_, A_TEXT };
            X.ChangeProperty(g_xdpy, rq->requestor, prop, XA_ATOM_, 32, 0, (const unsigned char*)list, 4);
            ans.sel.property = prop;
        } else if (rq->target == A_UTF8 || rq->target == A_TEXT || rq->target == XA_STRING_) {
            X.ChangeProperty(g_xdpy, rq->requestor, prop, rq->target == XA_STRING_ ? XA_STRING_ : A_UTF8, 8, 0, (const unsigned char*)g_x_clip, (int)strlen(g_x_clip));
            ans.sel.property = prop;
        }
    }
    X.SendEvent(g_xdpy, rq->requestor, 0, 0, &ans);
    X.Flush(g_xdpy);
}

static void x_note_geo_dirty(void) { g_x_geo_dirty = true; }

static void x_handle(XEv* ev) {
    int idx;
    switch (ev->type) {
        case 2: {   /* KeyPress */
            idx = x_win_idx(ev->ptr.window);
            if (idx < 0) return;
            int mods = x_mods(ev->ptr.state);
            g_sw_mods = mods;
            unsigned long ks = 0;
            char tmp[16], one[4], u8[8];
            X.LookupString(&ev->ptr, tmp, (int)sizeof(tmp), &ks, NULL);
            u8[(mods & 6) ? 0 : x_key_text(ks, u8)] = 0;          /* AltGr is not Alt here: with Ctrl or Alt held nothing is typed */
            sw_ev_key(idx, (int)ev->ptr.detail, x_key_name(&ev->ptr, ks, one), u8, mods);
            return;
        }
        case 3:     /* KeyRelease */
            idx = x_win_idx(ev->ptr.window);
            if (idx >= 0) { g_sw_mods = x_mods(ev->ptr.state); hua_px_key_up(sw_id(idx), (int)ev->ptr.detail, g_sw_mods); }
            return;
        case 10:    /* FocusOut (the X event also comes when another program grabs the keyboard) */
            idx = x_win_idx(ev->any.window);
            if (idx >= 0) hua_px_keys_release(sw_id(idx), g_sw_mods);
            return;
        case 4: {   /* ButtonPress */
            idx = x_win_idx(ev->ptr.window);
            if (idx < 0) return;
            int mods = x_mods(ev->ptr.state);
            g_sw_mods = mods;
            unsigned b = ev->ptr.detail;
            if (b == 1 || b == 3) sw_ev_press(idx, (int)b, ev->ptr.x, ev->ptr.y, mods);
            else if (b == 4) sw_ev_wheel(idx, 1, mods);
            else if (b == 5) sw_ev_wheel(idx, -1, mods);
            return;
        }
        case 5:     /* ButtonRelease */
            idx = x_win_idx(ev->ptr.window);
            if (idx >= 0 && ev->ptr.detail == 1) { g_sw_mods = x_mods(ev->ptr.state); sw_ev_release(idx, ev->ptr.x, ev->ptr.y, g_sw_mods); }
            return;
        case 6:     /* MotionNotify */
            idx = x_win_idx(ev->ptr.window);
            if (idx >= 0) { g_sw_mods = x_mods(ev->ptr.state); sw_ev_move(idx, ev->ptr.x, ev->ptr.y, (ev->ptr.state & 0x100u) != 0, g_sw_mods); }
            return;
        case 8:     /* LeaveNotify (not the ones a grab makes) */
            idx = x_win_idx(ev->cross.window);
            if (idx >= 0 && ev->cross.mode == 0) { g_sw_mods = x_mods(ev->cross.state); sw_ev_leave(idx, g_sw_mods); }
            return;
        case 12:    /* Expose: paint the surface again */
            idx = x_win_idx(ev->expose.window);
            if (idx >= 0 && ev->expose.count == 0) be_present(idx);
            return;
        case 22:    /* ConfigureNotify */
            idx = x_win_idx(ev->cfg.window);
            if (idx >= 0) { sw_ev_resized(idx, ev->cfg.width, ev->cfg.height, g_sw_mods); if (idx == 0) x_note_geo_dirty(); }
            return;
        case 33:    /* ClientMessage: the window manager asks the window to close */
            idx = x_win_idx(ev->client.window);
            if (idx >= 0 && ev->client.message_type == A_PROTOCOLS && (unsigned long)ev->client.l[0] == A_DELETE) {
                if (idx == 0) sw_close_main(true);
                else sw_close_second(idx);
            }
            return;
        case 30: x_selection_request(&ev->sreq); return;
        case 29: if (ev->sclr.selection == A_CLIPBOARD) { free(g_x_clip); g_x_clip = NULL; } return;
        case 31: g_x_sel = ev->sel.property ? 1 : 2; return;
        case 34: X.RefreshKeyboardMapping(ev); return;
        default: return;
    }
}

static int ev_poll_ms(int64_t us) { return us < 0 ? -1 : us > 2000000000LL ? 2000000 : (int)((us + 999) / 1000); }
static void be_wait(struct pollfd* pf, int n, int64_t us) {
    struct pollfd own;
    if (!pf) pf = &own;
    if (g_xdpy) {
        if (X.Pending(g_xdpy)) return;          /* also sends what was drawn */
        pf[n].fd = X.ConnectionNumber(g_xdpy); pf[n].events = POLLIN; pf[n].revents = 0;
        n++;
    }
    poll(pf, (nfds_t)n, ev_poll_ms(us));
}

static bool x_outer_rect(int64_t out[5]);
static void be_pump(int wait_ms) {
    if (!g_xdpy) return;
    if (wait_ms > 0 && !X.Pending(g_xdpy)) {
        struct pollfd p;
        p.fd = X.ConnectionNumber(g_xdpy); p.events = POLLIN; p.revents = 0;
        poll(&p, 1, wait_ms);
    }
    while (X.Pending(g_xdpy)) {
        XEv ev;
        X.NextEvent(g_xdpy, &ev);
        x_handle(&ev);
    }
    if (g_x_geo_dirty && g_sw[0].open) {
        int64_t g[5];
        g_x_geo_dirty = false;
        if (x_outer_rect(g)) sw_note_geometry(g);
    }
}

static bool be_clip_set(const char* t) {
    if (!g_x_clipwin) return false;
    if ((long)strlen(t) > X.MaxRequestSize(g_xdpy) * 4 - 1024) return false;      /* the INCR transfer of huge text is not supported */
    free(g_x_clip);
    g_x_clip = strdup(t);
    X.SetSelectionOwner(g_xdpy, A_CLIPBOARD, g_x_clipwin, 0);
    X.Flush(g_xdpy);
    bool ok = X.GetSelectionOwner(g_xdpy, A_CLIPBOARD) == g_x_clipwin;
    if (!ok) { free(g_x_clip); g_x_clip = NULL; }
    return ok;
}

static char* x_clip_ask(unsigned long target) {
    X.DeleteProperty(g_xdpy, g_x_clipwin, A_HUACLIP);
    g_x_sel = 0;
    X.ConvertSelection(g_xdpy, A_CLIPBOARD, target, A_HUACLIP, g_x_clipwin, 0);
    X.Flush(g_xdpy);
    int64_t until = sw_now_ms() + 500;
    while (g_x_sel == 0 && sw_now_ms() < until) be_pump(10);
    if (g_x_sel != 1) return NULL;
    unsigned long type = 0, n = 0, after = 0;
    int fmt = 0;
    unsigned char* data = NULL;
    char* res = NULL;
    if (X.GetWindowProperty(g_xdpy, g_x_clipwin, A_HUACLIP, 0, 1L << 20, 1, X_ANYPROP, &type, &fmt, &n, &after, &data) == 0 && data) {
        if (type != A_INCR && fmt == 8) {
            if (type == XA_STRING_) {          /* Latin-1 to UTF-8 */
                res = (char*)xmalloc(n * 2 + 1);
                size_t k = 0;
                for (unsigned long i = 0; i < n; i++) {
                    unsigned char c = data[i];
                    if (c < 0x80) res[k++] = (char)c; else { res[k++] = (char)(0xC0 | (c >> 6)); res[k++] = (char)(0x80 | (c & 0x3F)); }
                }
                res[k] = 0;
            } else { res = (char*)xmalloc(n + 1); memcpy(res, data, n); res[n] = 0; }
        }
        X.Free(data);
    }
    return res;
}

static char* be_clip_get(void) {
    if (!g_x_clipwin) return NULL;
    if (g_x_clip && X.GetSelectionOwner(g_xdpy, A_CLIPBOARD) == g_x_clipwin) { char* c = (char*)xmalloc(strlen(g_x_clip) + 1); strcpy(c, g_x_clip); return c; }
    if (X.GetSelectionOwner(g_xdpy, A_CLIPBOARD) == 0) return NULL;
    char* r = x_clip_ask(A_UTF8);
    if (!r) r = x_clip_ask(XA_STRING_);
    return r;
}

/* the work area: _NET_WORKAREA when the desktop says it, else the whole screen */
static int64_t be_screens(int64_t* out, int64_t cap) {
    if (cap < 4) return 0;
    unsigned long type = 0, n = 0, after = 0;
    int fmt = 0;
    unsigned char* data = NULL;
    out[0] = 0; out[1] = 0; out[2] = X.DisplayWidth(g_xdpy, g_x_scr); out[3] = X.DisplayHeight(g_xdpy, g_x_scr);
    if (X.GetWindowProperty(g_xdpy, g_x_root, A_WORKAREA, 0, 4, 0, X_ANYPROP, &type, &fmt, &n, &after, &data) == 0 && data) {
        if (fmt == 32 && n >= 4) {
            long* a = (long*)data;
            if (a[2] > 0 && a[3] > 0) { out[0] = a[0]; out[1] = a[1]; out[2] = a[2]; out[3] = a[3]; }
        }
        X.Free(data);
    }
    return 4;
}

static bool x_is_max(unsigned long win) {
    unsigned long type = 0, n = 0, after = 0;
    int fmt = 0;
    unsigned char* data = NULL;
    bool v = false, hz = false;
    if (X.GetWindowProperty(g_xdpy, win, A_STATE, 0, 32, 0, X_ANYPROP, &type, &fmt, &n, &after, &data) == 0 && data) {
        if (fmt == 32) for (unsigned long i = 0; i < n; i++) { unsigned long a = (unsigned long)((long*)data)[i]; if (a == A_MAXV) v = true; if (a == A_MAXH) hz = true; }
        X.Free(data);
    }
    return v && hz;
}

static void x_extents(unsigned long win, long e[4]) {
    unsigned long type = 0, n = 0, after = 0;
    int fmt = 0;
    unsigned char* data = NULL;
    e[0] = e[1] = e[2] = e[3] = 0;
    if (X.GetWindowProperty(g_xdpy, win, A_EXTENTS, 0, 4, 0, X_ANYPROP, &type, &fmt, &n, &after, &data) == 0 && data) {
        if (fmt == 32 && n >= 4) for (int i = 0; i < 4; i++) e[i] = ((long*)data)[i];   /* left, right, top, bottom */
        X.Free(data);
    }
}

/* the outer rectangle (with the window manager's frame) in screen pixels and whether the window is maximized */
static bool x_outer_rect(int64_t out[5]) {
    SwWin* s = &g_sw[0];
    if (!s->open) return false;
    int rx = 0, ry = 0;
    unsigned long child = 0;
    X.TranslateCoordinates(g_xdpy, s->xwin, g_x_root, 0, 0, &rx, &ry, &child);
    long e[4];
    x_extents(s->xwin, e);
    out[0] = rx - e[0]; out[1] = ry - e[2]; out[2] = s->w + e[0] + e[1]; out[3] = s->h + e[2] + e[3];
    out[4] = x_is_max(s->xwin) ? 1 : 0;
    return true;
}

static bool be_geometry(int64_t out[5]) { return g_xdpy && x_outer_rect(out); }

static void x_set_max(bool on) {
    XEv m;
    memset(&m, 0, sizeof(m));
    m.client.type = 33; m.client.window = g_sw[0].xwin; m.client.message_type = A_STATE; m.client.format = 32;
    m.client.l[0] = on ? 1 : 0; m.client.l[1] = (long)A_MAXV; m.client.l[2] = (long)A_MAXH; m.client.l[3] = 1;
    X.SendEvent(g_xdpy, g_x_root, 0, 0x180000L, &m);     /* SubstructureNotify | SubstructureRedirect */
    X.Flush(g_xdpy);
}

static bool be_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized) {
    SwWin* s = &g_sw[0];
    if (!s->open) return false;
    if (x_is_max(s->xwin)) x_set_max(false);
    long e[4];
    x_extents(s->xwin, e);
    int64_t cw = w - e[0] - e[1], ch = h - e[2] - e[3];
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    X.MoveResizeWindow(g_xdpy, s->xwin, (int)x, (int)y, (unsigned)cw, (unsigned)ch);
    X.Sync(g_xdpy, 0);
    int64_t until = sw_now_ms() + 150;
    be_pump(0);
    while ((s->w != cw || s->h != ch) && sw_now_ms() < until) be_pump(10);     /* a window manager answers a little later */
    if (maximized) { x_set_max(true); X.Sync(g_xdpy, 0); be_pump(0); }
    return true;
}

static int be_scale(void) {
    const char* rm = X.ResourceManagerString(g_xdpy);
    const char* p = rm ? strstr(rm, "Xft.dpi:") : NULL;
    if (!p) return 100;
    p += 8;
    while (*p == ' ' || *p == '\t') p++;
    int dpi = atoi(p);
    if (dpi < 48) return 100;
    int pc = (dpi * 100) / 96;
    return pc > 400 ? 400 : pc;
}

#elif defined(__APPLE__)
/* ---------------------------------------------------------------- Cocoa backend (UNTESTED-MAC)
   AppKit is driven through the Objective-C runtime (objc_msgSend), found with dlopen/dlsym at run time: no frameworks
   to link, no Objective-C compiler. The window shows the software surface as the contents of its content view's layer.
   Events are taken from the application's queue and read straight from the NSEvent objects, so no class is subclassed. */
#include <dlfcn.h>
typedef void* id;
typedef void* SEL;
typedef struct { double x, y; } MPt;
typedef struct { double w, h; } MSz;
typedef struct { MPt o; MSz s; } MRect;

static void* (*mc_getClass)(const char*);
static SEL (*mc_sel)(const char*);
static void* mc_msg;
static void* mc_msg_stret;
static id g_mapp = NULL;
static id g_mpool = NULL;
static void* (*cg_colorspace)(void);
static void* (*cg_provider)(void*, const void*, size_t, void (*)(void*, const void*, size_t));
static void* (*cg_image)(size_t, size_t, size_t, size_t, size_t, void*, uint32_t, void*, const double*, bool, int);
static void (*cg_image_release)(void*);
static void (*cg_provider_release)(void*);
static void* g_mcs = NULL;
static bool g_m_failed = false;
static bool g_m_down[PX_MAXWIN + 1];      /* the left button went down inside this window: its drags and its release belong to the program */

#define MS(s) mc_sel(s)
static id mc_cls(const char* n) { return (id)mc_getClass(n); }
static id mo0(id o, const char* s) { return ((id (*)(id, SEL))mc_msg)(o, MS(s)); }
static id mo1(id o, const char* s, id a) { return ((id (*)(id, SEL, id))mc_msg)(o, MS(s), a); }
static id mo_u(id o, const char* s, unsigned long a) { return ((id (*)(id, SEL, unsigned long))mc_msg)(o, MS(s), a); }
static id mo_d(id o, const char* s, double a) { return ((id (*)(id, SEL, double))mc_msg)(o, MS(s), a); }
static long ml0(id o, const char* s) { return ((long (*)(id, SEL))mc_msg)(o, MS(s)); }
static long mus0(id o, const char* s) { return (long)((unsigned short (*)(id, SEL))mc_msg)(o, MS(s)); }   /* a 16-bit result (keyCode): only its low bits are defined */
static int mb0(id o, const char* s) { return ((unsigned char (*)(id, SEL))mc_msg)(o, MS(s)) != 0; }
static double md0(id o, const char* s) { return ((double (*)(id, SEL))mc_msg)(o, MS(s)); }
static void mv0(id o, const char* s) { ((void (*)(id, SEL))mc_msg)(o, MS(s)); }
static void mv1(id o, const char* s, id a) { ((void (*)(id, SEL, id))mc_msg)(o, MS(s), a); }
static void mv_b(id o, const char* s, int a) { ((void (*)(id, SEL, signed char))mc_msg)(o, MS(s), (signed char)a); }
static MPt mp0(id o, const char* s) { return ((MPt (*)(id, SEL))mc_msg)(o, MS(s)); }
static MRect mr0(id o, const char* s) {
#if defined(__x86_64__)
    MRect r;
    ((void (*)(MRect*, id, SEL))mc_msg_stret)(&r, o, MS(s));
    return r;
#else
    return ((MRect (*)(id, SEL))mc_msg)(o, MS(s));
#endif
}
static id m_str(const char* u) { return ((id (*)(id, SEL, const char*))mc_msg)(mc_cls("NSString"), MS("stringWithUTF8String:"), u); }
static const char* m_utf8(id s) { return s ? ((const char* (*)(id, SEL))mc_msg)(s, MS("UTF8String")) : NULL; }

static bool be_start(void) {
    if (g_mapp) return true;
    if (g_m_failed) return false;
    g_m_failed = true;
    void* objc = dlopen("/usr/lib/libobjc.A.dylib", 2);
    void* appkit = dlopen("/System/Library/Frameworks/AppKit.framework/AppKit", 2);
    void* cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", 2);
    dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", 2);
    if (!objc || !appkit || !cg) { snprintf(g_sw_err, sizeof(g_sw_err), "ui on macOS could not load AppKit and CoreGraphics"); return false; }
    *(void**)(void*)&mc_getClass = dlsym(objc, "objc_getClass");
    *(void**)(void*)&mc_sel = dlsym(objc, "sel_registerName");
    mc_msg = dlsym(objc, "objc_msgSend");
    mc_msg_stret = dlsym(objc, "objc_msgSend_stret");
    *(void**)(void*)&cg_colorspace = dlsym(cg, "CGColorSpaceCreateDeviceRGB");
    *(void**)(void*)&cg_provider = dlsym(cg, "CGDataProviderCreateWithData");
    *(void**)(void*)&cg_image = dlsym(cg, "CGImageCreate");
    *(void**)(void*)&cg_image_release = dlsym(cg, "CGImageRelease");
    *(void**)(void*)&cg_provider_release = dlsym(cg, "CGDataProviderRelease");
    bool stret_ok = true;
#if defined(__x86_64__)
    stret_ok = mc_msg_stret != NULL;
#endif
    if (!mc_getClass || !mc_sel || !mc_msg || !stret_ok || !cg_colorspace || !cg_provider || !cg_image || !cg_image_release || !cg_provider_release) {
        snprintf(g_sw_err, sizeof(g_sw_err), "ui on macOS could not find the Objective-C runtime calls it needs");
        return false;
    }
    g_mpool = mo0(mo0(mc_cls("NSAutoreleasePool"), "alloc"), "init");
    id app = mo0(mc_cls("NSApplication"), "sharedApplication");
    if (!app) { snprintf(g_sw_err, sizeof(g_sw_err), "ui on macOS could not start the application object"); return false; }
    mo_u(app, "setActivationPolicy:", 0);              /* NSApplicationActivationPolicyRegular */
    mv0(app, "finishLaunching");
    mv_b(app, "activateIgnoringOtherApps:", 1);
    g_mcs = cg_colorspace();
    g_mapp = app;
    g_m_failed = false;
    return true;
}

static int m_win_idx(id w) {
    for (int i = 0; i <= PX_MAXWIN; i++) if (g_sw[i].open && g_sw[i].nat == w) return i;
    return -1;
}

static bool be_create(int idx, const char* title, int w, int h) {
    SwWin* s = &g_sw[idx];
    unsigned long style = 1 | 2 | 4 | (g_sw_resizable ? 8 : 0);     /* titled, closable, miniaturizable, resizable */
    MRect r = { { 200, 200 }, { (double)w, (double)h } };
    id win = mo0(mc_cls("NSWindow"), "alloc");
    win = ((id (*)(id, SEL, MRect, unsigned long, unsigned long, signed char))mc_msg)(win, MS("initWithContentRect:styleMask:backing:defer:"), r, style, 2, 0);
    if (!win) { snprintf(g_sw_err, sizeof(g_sw_err), "AppKit did not create a window"); return false; }
    mv_b(win, "setReleasedWhenClosed:", 0);
    mv1(win, "setTitle:", m_str(title));
    mv_b(win, "setAcceptsMouseMovedEvents:", 1);
    id view = mo0(win, "contentView");
    mv_b(view, "setWantsLayer:", 1);
    /* mouse entered / exited events for "leave": a tracking area over the whole content view */
    MRect z = { { 0, 0 }, { (double)w, (double)h } };
    id ta = mo0(mc_cls("NSTrackingArea"), "alloc");
    ta = ((id (*)(id, SEL, MRect, unsigned long, id, id))mc_msg)(ta, MS("initWithRect:options:owner:userInfo:"), z, 0x1UL | 0x80UL | 0x200UL, view, NULL);
    if (ta) mv1(view, "addTrackingArea:", ta);
    mv0(win, "center");
    s->nat = win;
    g_m_down[idx] = false;
    mv1(win, "makeKeyAndOrderFront:", NULL);
    return true;
}

static void be_destroy(int idx) {
    SwWin* s = &g_sw[idx];
    if (!s->nat) return;
    mv0((id)s->nat, "close");
    mv0((id)s->nat, "release");
    s->nat = NULL;
}

static void m_free_cb(void* info, const void* data, size_t size) { (void)info; (void)size; free((void*)data); }

static void be_present(int idx) {
    SwWin* s = &g_sw[idx];
    if (!s->open || !s->nat || s->w < 1 || s->h < 1) return;
    uint32_t* cp = (uint32_t*)malloc((size_t)s->w * (size_t)s->h * 4);
    if (!cp) return;
    for (int y = 0; y < s->h; y++) memcpy(cp + (size_t)y * s->w, s->px + (size_t)y * s->cw, (size_t)s->w * 4);
    void* prov = cg_provider(NULL, cp, (size_t)s->w * (size_t)s->h * 4, m_free_cb);
    /* little-endian 32 bit, the first byte (the top byte of our 0x00RRGGBB) skipped: kCGBitmapByteOrder32Little | kCGImageAlphaNoneSkipFirst */
    void* img = prov ? cg_image((size_t)s->w, (size_t)s->h, 8, 32, (size_t)s->w * 4, g_mcs, 8192u | 6u, prov, NULL, false, 0) : NULL;
    if (img) {
        id layer = mo0(mo0((id)s->nat, "contentView"), "layer");
        if (layer) mv1(layer, "setContents:", (id)img);
        cg_image_release(img);
    } else free(cp);
    if (prov) cg_provider_release(prov);
}

static int m_mods(unsigned long f) { return ((f & (1UL << 17)) ? 1 : 0) | ((f & ((1UL << 18) | (1UL << 20))) ? 2 : 0) | ((f & (1UL << 19)) ? 4 : 0); }

/* what the key types on a US keyboard, by key code: names a key where the layout has no Latin letter for it */
static const char m_us_keys[] = "asdfhgzxcv\0bqweryt123465=97-80]ou[ip\0lj'k;\\,/nm.\0\0`";

/* the first code point of s and its length in bytes, 0 at the end */
static unsigned long m_cp(const char* s, int* len) {
    const unsigned char* u = (const unsigned char*)s;
    int n = u[0] < 0x80 ? 1 : (u[0] < 0xE0 ? 2 : (u[0] < 0xF0 ? 3 : 4));
    unsigned long cp = n == 1 ? u[0] : (unsigned long)(u[0] & (0xFF >> (n + 1)));
    for (int k = 1; k < n; k++) { if (!u[k]) { *len = k; return cp; } cp = (cp << 6) | (u[k] & 0x3F); }
    *len = n;
    return cp;
}

/* the name of a key, NULL when it has none; one holds a one-character name */
static const char* m_key_name(long code, id ev, char one[4]) {
    static const struct { unsigned char code; char name[10]; } named[] = {
        { 48, "TAB" }, { 36, "ENTER" }, { 76, "ENTER" }, { 53, "ESC" }, { 49, "SPACE" }, { 51, "BACKSPACE" }, { 117, "DELETE" }, { 114, "INSERT" },
        { 126, "UP" }, { 125, "DOWN" }, { 123, "LEFT" }, { 124, "RIGHT" }, { 115, "HOME" }, { 119, "END" }, { 116, "PGUP" }, { 121, "PGDN" },
        { 122, "F1" }, { 120, "F2" }, { 99, "F3" }, { 118, "F4" }, { 96, "F5" }, { 97, "F6" }, { 98, "F7" }, { 100, "F8" }, { 101, "F9" },
        { 109, "F10" }, { 103, "F11" }, { 111, "F12" } };
    for (size_t i = 0; i < sizeof(named) / sizeof(named[0]); i++) if (named[i].code == code) return named[i].name;
    char us = code >= 0 && code < (long)sizeof(m_us_keys) ? m_us_keys[code] : 0;
    one[0] = us; one[1] = 0;
    if (us >= '0' && us <= '9') return one;                  /* the top row by position */
    const char* c = NULL;
    if (((signed char (*)(id, SEL, SEL))mc_msg)(ev, MS("respondsToSelector:"), MS("charactersByApplyingModifiers:")))
        c = m_utf8(mo_u(ev, "charactersByApplyingModifiers:", 0));        /* macOS 10.15 */
    else if (code >= 65 && code <= 92) c = m_utf8(mo0(ev, "charactersIgnoringModifiers"));   /* the number pad: Shift changes nothing there */
    else return us ? one : NULL;
    int n = 0;
    unsigned long cp = c && *c ? m_cp(c, &n) : 0;
    if (px_other_script(cp) && us >= 'a' && us <= 'z') return one;
    if (cp >= 'A' && cp <= 'Z') cp += 32;
    if (cp <= 32 || cp >= 127) return NULL;
    one[0] = (char)cp;
    return one;
}

/* key down: the character Option types is typing; with Command or Control held nothing is typed */
static void m_key(int idx, id ev, int mods) {
    char one[4], b[40];
    size_t len = 0;
    const char* t = (mods & 2) ? NULL : m_utf8(mo0(ev, "characters"));
    while (t && *t) {                                    /* no function-key private-use characters, no controls */
        int n = 0;
        unsigned long cp = m_cp(t, &n);
        if (cp >= 32 && cp != 127 && !(cp >= 0xF700 && cp <= 0xF8FF) && len + (size_t)n < sizeof(b)) { memcpy(b + len, t, (size_t)n); len += (size_t)n; }
        t += n;
    }
    b[len] = 0;
    long code = mus0(ev, "keyCode");
    sw_ev_key(idx, (int)code, m_key_name(code, ev, one), b, mods);
}

/* Shift, Control, Command and Option send flagsChanged: the flags have one bit for each kind and one for each key */
static void m_flags(int idx, long code, unsigned long f, int mods) {
    static const struct { unsigned char code; char name[6]; unsigned long kind, key, both; } ks[] = {
        { 56, "SHIFT", 1UL << 17, 0x2, 0x6 }, { 60, "SHIFT", 1UL << 17, 0x4, 0x6 },
        { 59, "CTRL", 1UL << 18, 0x1, 0x2001 }, { 62, "CTRL", 1UL << 18, 0x2000, 0x2001 },
        { 55, "CTRL", 1UL << 20, 0x8, 0x18 }, { 54, "CTRL", 1UL << 20, 0x10, 0x18 },
        { 58, "ALT", 1UL << 19, 0x20, 0x60 }, { 61, "ALT", 1UL << 19, 0x40, 0x60 } };
    for (size_t i = 0; i < sizeof(ks) / sizeof(ks[0]); i++) {
        if (ks[i].code != code) continue;
        bool down = (f & ks[i].kind) && ((f & ks[i].key) || !(f & ks[i].both));    /* some sources leave the bits of the single keys out */
        if (down) hua_px_key_down(sw_id(idx), (int)code, ks[i].name, mods, 0);
        else hua_px_key_up(sw_id(idx), (int)code, mods);
    }
}

static double g_m_scroll = 0;

/* returns true when the event should still go to AppKit (window frame, title bar, buttons) */
static bool m_handle(id ev) {
    long type = ml0(ev, "type");
    id win = mo0(ev, "window");
    int idx = win ? m_win_idx(win) : -1;
    if (idx < 0) return true;
    SwWin* s = &g_sw[idx];
    int mods = m_mods((unsigned long)ml0(ev, "modifierFlags"));
    g_sw_mods = mods;
    MPt p = mp0(ev, "locationInWindow");
    int x = (int)floor(p.x), y = (int)floor((double)s->h - p.y);
    bool inside = x >= 0 && y >= 0 && x < s->w && y < s->h;
    switch (type) {
        case 1: if (inside) { g_m_down[idx] = true; sw_ev_press(idx, 1, x, y, mods); } return true;   /* left mouse down */
        case 3: if (inside) sw_ev_press(idx, 3, x, y, mods); return true;                        /* right mouse down */
        case 2: if (g_m_down[idx]) { g_m_down[idx] = false; sw_ev_release(idx, x, y, mods); } return true;   /* left mouse up */
        case 5: if (inside) sw_ev_move(idx, x, y, false, mods); return true;                     /* mouse moved */
        case 6: if (g_m_down[idx]) sw_ev_move(idx, x, y, true, mods); return true;               /* left mouse dragged */
        case 9: sw_ev_leave(idx, mods); return true;                                             /* mouse exited */
        case 10: m_key(idx, ev, mods); return false;                                             /* key down: not passed on, so nothing beeps */
        case 11: hua_px_key_up(sw_id(idx), (int)mus0(ev, "keyCode"), mods); return false;        /* key up */
        case 12: m_flags(idx, mus0(ev, "keyCode"), (unsigned long)ml0(ev, "modifierFlags"), mods); return true;   /* a modifier key */
        case 22: {                                                                               /* scroll wheel */
            double dy = md0(ev, "scrollingDeltaY");
            if (mb0(ev, "hasPreciseScrollingDeltas")) {
                g_m_scroll += dy;
                while (g_m_scroll >= 10) { sw_ev_wheel(idx, 1, mods); g_m_scroll -= 10; }
                while (g_m_scroll <= -10) { sw_ev_wheel(idx, -1, mods); g_m_scroll += 10; }
            } else if (dy > 0) sw_ev_wheel(idx, 1, mods);
            else if (dy < 0) sw_ev_wheel(idx, -1, mods);
            return false;
        }
        default: return true;
    }
}

/* after an event: windows the user closed, and size changes */
static void m_after(void) {
    for (int i = PX_MAXWIN; i >= 0; i--) {
        SwWin* s = &g_sw[i];
        if (!s->open || !s->nat) continue;
        id win = (id)s->nat;
        if (!mb0(win, "isVisible") && !mb0(win, "isMiniaturized")) {
            if (i == 0) { sw_close_main(true); return; }
            sw_close_second(i);
            continue;
        }
        if (!mb0(win, "isKeyWindow")) hua_px_keys_release(sw_id(i), g_sw_mods);                  /* it lost the keyboard */
        MRect f = mr0(mo0(win, "contentView"), "frame");
        sw_ev_resized(i, (int)f.s.w, (int)f.s.h, g_sw_mods);
    }
}

static void be_pump(int wait_ms) {
    if (!g_mapp) return;
    id pool = mo0(mo0(mc_cls("NSAutoreleasePool"), "alloc"), "init");
    id mode = m_str("kCFRunLoopDefaultMode");
    bool first = true;
    for (;;) {
        id until = (first && wait_ms > 0) ? mo_d(mc_cls("NSDate"), "dateWithTimeIntervalSinceNow:", (double)wait_ms / 1000.0) : mo0(mc_cls("NSDate"), "distantPast");
        id ev = ((id (*)(id, SEL, unsigned long, id, id, signed char))mc_msg)(g_mapp, MS("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0UL, until, mode, 1);
        if (!ev) break;
        first = false;
        bool pass = m_handle(ev);
        if (pass) mv1(g_mapp, "sendEvent:", ev);
        m_after();
        if (!g_sw[0].open) break;
    }
    m_after();
    mv0(pool, "release");
}

/* The window's events come from the run loop, so the other descriptors are put into it: one kqueue holds them all, a
   CFFileDescriptor makes the run loop watch the kqueue, and its callback posts an empty event, which ends the wait. */
#include <sys/event.h>
static void* g_m_cffd = NULL;
static void (*cf_arm)(void*, unsigned long);
static void m_fd_ready(void* f, unsigned long what, void* info) {
    (void)f; (void)what; (void)info;
    MPt z = { 0, 0 };
    id e = ((id (*)(id, SEL, unsigned long, MPt, unsigned long, double, long, id, short, long, long))mc_msg)(mc_cls("NSEvent"),
        MS("otherEventWithType:location:modifierFlags:timestamp:windowNumber:context:subtype:data1:data2:"), 15, z, 0, 0.0, 0, NULL, 0, 0, 0);
    if (e) ((void (*)(id, SEL, id, signed char))mc_msg)(g_mapp, MS("postEvent:atStart:"), e, 1);
}
static int m_kq(void) {
    static int kq = -1;
    static bool tried = false;
    if (tried) return kq;
    tried = true;
    void* cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", 2);
    if (!cf) return -1;
    void* (*make)(void*, int, unsigned char, void (*)(void*, unsigned long, void*), const void*);
    void* (*source)(void*, void*, long);
    void* (*loop)(void);
    void (*add)(void*, void*, void*);
    *(void**)(void*)&make = dlsym(cf, "CFFileDescriptorCreate");
    *(void**)(void*)&source = dlsym(cf, "CFFileDescriptorCreateRunLoopSource");
    *(void**)(void*)&loop = dlsym(cf, "CFRunLoopGetMain");
    *(void**)(void*)&add = dlsym(cf, "CFRunLoopAddSource");
    *(void**)(void*)&cf_arm = dlsym(cf, "CFFileDescriptorEnableCallBacks");
    void** modes = (void**)dlsym(cf, "kCFRunLoopCommonModes");
    if (!make || !source || !loop || !add || !cf_arm || !modes) return -1;
    int fd = kqueue();
    if (fd < 0) return -1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    g_m_cffd = make(NULL, fd, 0, m_fd_ready, NULL);
    void* src = g_m_cffd ? source(NULL, g_m_cffd, 0) : NULL;
    if (!src) { close(fd); return -1; }
    add(loop(), src, *modes);
    kq = fd;
    return kq;
}
static void be_wait(struct pollfd* pf, int n, int64_t us) {
    int kq = n > 0 && g_mapp ? m_kq() : -1;
    if (!g_mapp) { poll(pf, (nfds_t)n, us < 0 ? -1 : us > 2000000000LL ? 2000000 : (int)((us + 999) / 1000)); return; }
    if (n > 0 && kq < 0 && (us < 0 || us > 20000)) us = 20000;      /* no way to put them into the run loop: look again soon */
    struct kevent k;
    struct timespec now = { 0, 0 };
    for (int i = 0; kq >= 0 && i < n; i++) {
        EV_SET(&k, (uintptr_t)pf[i].fd, (pf[i].events & POLLOUT) ? EVFILT_WRITE : EVFILT_READ, EV_ADD, 0, 0, NULL);
        if (kevent(kq, &k, 1, NULL, 0, &now) < 0 && (us < 0 || us > 20000)) us = 20000;
    }
    if (kq >= 0) cf_arm(g_m_cffd, 1);
    id pool = mo0(mo0(mc_cls("NSAutoreleasePool"), "alloc"), "init");
    id until = us < 0 ? mo0(mc_cls("NSDate"), "distantFuture") : mo_d(mc_cls("NSDate"), "dateWithTimeIntervalSinceNow:", (double)us / 1000000.0);
    ((id (*)(id, SEL, unsigned long, id, id, signed char))mc_msg)(g_mapp, MS("nextEventMatchingMask:untilDate:inMode:dequeue:"), ~0UL, until, m_str("kCFRunLoopDefaultMode"), 0);
    mv0(pool, "release");
    for (int i = 0; kq >= 0 && i < n; i++) {
        EV_SET(&k, (uintptr_t)pf[i].fd, (pf[i].events & POLLOUT) ? EVFILT_WRITE : EVFILT_READ, EV_DELETE, 0, 0, NULL);
        kevent(kq, &k, 1, NULL, 0, &now);
    }
}

static bool be_clip_set(const char* t) {
    id pb = mo0(mc_cls("NSPasteboard"), "generalPasteboard");
    if (!pb) return false;
    mo0(pb, "clearContents");
    return ((signed char (*)(id, SEL, id, id))mc_msg)(pb, MS("setString:forType:"), m_str(t), m_str("public.utf8-plain-text")) != 0;
}

static char* be_clip_get(void) {
    id pb = mo0(mc_cls("NSPasteboard"), "generalPasteboard");
    if (!pb) return NULL;
    const char* u = m_utf8(mo1(pb, "stringForType:", m_str("public.utf8-plain-text")));
    if (!u) return NULL;
    char* c = (char*)xmalloc(strlen(u) + 1);
    strcpy(c, u);
    return c;
}

/* Cocoa's origin is the bottom-left of the main screen; ours is the top-left */
static double m_main_h(void) {
    id screens = mo0(mc_cls("NSScreen"), "screens");
    if (!screens || ml0(screens, "count") < 1) return 0;
    return mr0(mo_u(screens, "objectAtIndex:", 0), "frame").s.h;
}

static int64_t be_screens(int64_t* out, int64_t cap) {
    id screens = mo0(mc_cls("NSScreen"), "screens");
    if (!screens) return 0;
    long n = ml0(screens, "count");
    double mh = m_main_h();
    int64_t k = 0;
    for (long i = 0; i < n && k + 4 <= cap; i++) {
        MRect r = mr0(mo_u(screens, "objectAtIndex:", (unsigned long)i), "visibleFrame");
        out[k++] = (int64_t)r.o.x; out[k++] = (int64_t)(mh - (r.o.y + r.s.h)); out[k++] = (int64_t)r.s.w; out[k++] = (int64_t)r.s.h;
    }
    return k;
}

static bool be_geometry(int64_t out[5]) {
    if (!g_sw[0].open || !g_sw[0].nat) return false;
    MRect f = mr0((id)g_sw[0].nat, "frame");
    double mh = m_main_h();
    out[0] = (int64_t)f.o.x; out[1] = (int64_t)(mh - (f.o.y + f.s.h)); out[2] = (int64_t)f.s.w; out[3] = (int64_t)f.s.h;
    out[4] = mb0((id)g_sw[0].nat, "isZoomed") ? 1 : 0;
    return true;
}

static bool be_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized) {
    if (!g_sw[0].open || !g_sw[0].nat) return false;
    id win = (id)g_sw[0].nat;
    if (mb0(win, "isZoomed")) mv1(win, "zoom:", NULL);
    double mh = m_main_h();
    MRect r = { { (double)x, mh - (double)(y + h) }, { (double)w, (double)h } };
    ((void (*)(id, SEL, MRect, signed char))mc_msg)(win, MS("setFrame:display:"), r, 1);
    if (maximized && !mb0(win, "isZoomed")) mv1(win, "zoom:", NULL);
    be_pump(0);
    return true;
}

static int be_scale(void) { return 100; }     /* the surface is in points; AppKit scales it on a Retina screen */

#else
/* no window system for this platform: ui.open answers false with a reason */
static bool be_start(void) { snprintf(g_sw_err, sizeof(g_sw_err), "ui has no window system on this platform (Windows, Linux with X11 and macOS are supported)"); return false; }
static bool be_create(int idx, const char* title, int w, int h) { (void)idx; (void)title; (void)w; (void)h; return false; }
static void be_destroy(int idx) { (void)idx; }
static void be_present(int idx) { (void)idx; }
static void be_pump(int wait_ms) { (void)wait_ms; }
static void be_wait(struct pollfd* pf, int n, int64_t us) { poll(pf, (nfds_t)n, us < 0 ? -1 : us > 2000000000LL ? 2000000 : (int)((us + 999) / 1000)); }
static bool be_clip_set(const char* t) { (void)t; return false; }
static char* be_clip_get(void) { return NULL; }
static int64_t be_screens(int64_t* out, int64_t cap) { (void)out; (void)cap; return 0; }
static bool be_geometry(int64_t out[5]) { (void)out; return false; }
static bool be_place(int64_t x, int64_t y, int64_t w, int64_t h, bool maximized) { (void)x; (void)y; (void)w; (void)h; (void)maximized; return false; }
static int be_scale(void) { return 100; }
#endif
#endif

/* ---------------------------------------------------------------- env & stdin */

HuaVal hua_sys_env(HuaVal name) {
    const char* k = (name.tag == HUA_TEXT && name.as.t) ? name.as.t : "";
    if (!k[0]) return hua_absent();
#ifdef _WIN32
    /* the environment is UTF-16: look the name up wide and hand back UTF-8 */
    wchar_t* wk = fs_wide(k);
    DWORD need = GetEnvironmentVariableW(wk, NULL, 0);
    if (need == 0) {
        DWORD err = GetLastError();
        xfree(wk);
        return err == ERROR_ENVVAR_NOT_FOUND ? hua_absent() : hua_hold(hua_text(""));
    }
    wchar_t* wv = (wchar_t*)xmalloc(((size_t)need + 1) * sizeof(wchar_t));
    DWORD got = GetEnvironmentVariableW(wk, wv, need + 1);
    xfree(wk);
    if (got == 0 || got > need) { xfree(wv); return hua_hold(hua_text("")); }
    char* u8 = rt_utf8_malloc(wv);
    xfree(wv);
    if (!u8) return hua_absent();
    HuaVal out = hua_hold(hua_text(u8));
    free(u8);
    return out;
#else
    const char* v = getenv(k);
    if (!v) return hua_absent();
    return hua_hold(text_of_raw(v, strlen(v)));
#endif
}

/* keyring.Keyring: the right to use the system's secret store, nothing more; the `secrets` plugin does the work. The fake never
   reaches a plugin's C (hua_hp_keyring_arg). */
HuaVal hua_sys_secrets(void) { return make_cap(CAP_KEYRING); }

HuaVal hua_keyring_fake(void) {
    HuaVal v = make_cap(CAP_KEYRING);
    v.as.cap->is_fake = true;
    return v;
}

/* env.Env: `sys.vars` reads the real environment (same answers as sys.env); env.fake(map) is a read-only map of names -> values
   that never touches the process. `v.get(name)` is Hold(value) or Absent. */
HuaVal hua_sys_vars(void) { return make_cap(CAP_ENV); }

HuaVal hua_env_fake(HuaVal vars) {
    HuaVal v = make_cap(CAP_ENV);
    v.as.cap->fake_env = make_cap_box(vars);
    return v;
}

HuaVal hua_env_get(HuaVal cap, HuaVal name) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_env) {
        HuaVal o = hua_map_get(*cap.as.cap->fake_env, name);
        if (o.as.opt.has) return hua_hold(hua_to_text(*o.as.opt.inner));
        return hua_absent();
    }
    return hua_sys_env(name);
}

/* Bytes from outside as Text where the call has no way to fail (sys.read_line, runner.poll, runner.read_line): Text cannot hold a zero byte and
   would end there, and it is always valid UTF-8, so each zero byte and each bad byte becomes U+FFFD and nothing after it is lost. */
static HuaVal text_of_raw(const char* p, size_t n) {
    if (n == 0 || (!memchr(p, 0, n) && u8_all(p, n))) return hua_text_n(p, n);
    SB sb = {0};
    for (size_t i = 0; i < n; ) {
        size_t k = u8_seq((const unsigned char*)p + i, n - i);
        if (k && p[i]) { sb_append(&sb, p + i, k); i += k; }
        else { sb_append(&sb, "\xEF\xBF\xBD", 3); i++; }
    }
    HuaVal t = hua_text_n(sb.buf, sb.len);
    xfree(sb.buf);
    return t;
}

HuaVal hua_sys_read_line(void) {
    fflush(stdout);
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
    HuaVal out = text_of_raw(sb.buf ? sb.buf : "", sb.len);
    xfree(sb.buf);
    return hua_hold(out);
}

/* sys.stdin_bytes(): everything left on standard input up to the end, as Bytes (empty Bytes when nothing is left). It reads
   through the same stdin stream as sys.read_line, so the two can be mixed (read_line first, then the rest as bytes).
   Windows stdin is already in binary mode (hua_sys_init): no newline change, Ctrl-Z is not the end. */
HuaVal hua_sys_stdin_bytes(void) {
    fflush(stdout);
    size_t cap = 65536, len = 0;
    unsigned char* buf = (unsigned char*)xmalloc(cap);
    for (;;) {
        if (len == cap) {
            if (cap > (size_t)INT64_MAX / 4) { xfree(buf); hua_fault("R809", "input too long"); }
            cap *= 2;
            buf = (unsigned char*)xrealloc(buf, cap);
        }
        size_t got = fread(buf + len, 1, cap - len, stdin);
        if (got == 0) break;
        len += got;
    }
    HuaVal r = hua_bytes_n(buf, len);
    xfree(buf);
    return r;
}

/* ---------------------------------------------------------------- proc */

/* proc.Result(code, stdout, ok, stdout_bytes, stderr): `stdout` is the output as Text up to its first NUL byte, `stdout_bytes` is every
   byte, `stderr` is what run_args caught of the error output ("" for run, whose child writes to our own stderr, and for a fake) */
static HuaVal make_proc_result_err(int64_t code, const char* out_s, size_t n, const char* err_s, size_t en) {
    const char* fn[5] = { "code", "stdout", "ok", "stdout_bytes", "stderr" };
    HuaVal fv[5] = { hua_int(code), text_of_raw(out_s ? out_s : "", out_s ? strnlen(out_s, n) : 0), hua_bool(code == 0), hua_bytes_n(out_s ? out_s : "", out_s ? n : 0),
                     text_of_raw(err_s ? err_s : "", err_s ? en : 0) };
    return hua_data("proc.Result", 0, 5, fn, fv, NULL);
}
static HuaVal make_proc_result_n(int64_t code, const char* out_s, size_t n) { return make_proc_result_err(code, out_s, n, "", 0); }

/* the bytes of a fake's answer: Bytes as they are, Text as its UTF-8 */
static HuaVal make_proc_result_val(int64_t code, HuaVal v) {
    if (v.tag == HUA_BYTES && v.as.y) return make_proc_result_n(code, (const char*)v.as.y->data, (size_t)v.as.y->len);
    HuaVal s = hua_to_text(v);
    const char* t = (s.tag == HUA_TEXT && s.as.t) ? s.as.t : "";
    return make_proc_result_n(code, t, strlen(t));
}

HuaVal hua_sys_proc(void) {
    HuaVal v = make_cap(CAP_PROC);
    v.as.cap->fake_procs = NULL;
    return v;
}

static int64_t g_pf_ids = 0;   /* each proc.fake has its own running places (B117) */
HuaVal hua_proc_fake(HuaVal cmds) {
    HuaVal v = make_cap(CAP_PROC);
    v.as.cap->fake_seq = ++g_pf_ids;
    v.as.cap->fake_procs = make_cap_box(cmds);
    return v;
}

/* proc.fake(routes, codes): the exit code a fake command ends with (0 when its key is not in codes) */
HuaVal hua_proc_fake_codes(HuaVal cmds, HuaVal codes) {
    HuaVal v = hua_proc_fake(cmds);
    v.as.cap->fake_codes = make_cap_box(codes);
    return v;
}

static int64_t proc_fake_code(HuaVal cap, HuaVal key) {
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_codes) return 0;
    HuaVal o = hua_map_get(*cap.as.cap->fake_codes, key);
    return (o.as.opt.has && o.as.opt.inner->tag == HUA_INT) ? o.as.opt.inner->as.i : 0;
}

/* ---- proc.Runner.with_env({name: value}): a narrowed runner whose children get the parent's environment plus these names.
   Overrides pile up (r.with_env(a).with_env(b) has both, the later one wins). A fake runner keeps its routes and records the
   names (runner.env), nothing is launched. A name that is empty or holds "=" makes every call on that runner fail
   (run / run_args: Fail("proc: bad environment name"), start / start_rw: id 0). */
HuaVal hua_proc_with_env(HuaVal cap, HuaVal over) {
    HuaVal v = make_cap(CAP_PROC);
    if (cap.tag == HUA_CAP) {
        HuaCap* c = cap.as.cap;
        if (c->fake_procs) { HuaBox* bx = (HuaBox*)c->fake_procs; if (bx->rc > 0) bx->rc++; v.as.cap->fake_procs = c->fake_procs; v.as.cap->fake_seq = c->fake_seq; }
        if (c->fake_codes) { HuaBox* bx = (HuaBox*)c->fake_codes; if (bx->rc > 0) bx->rc++; v.as.cap->fake_codes = c->fake_codes; }
    }
    HuaVal merged = hua_map_new();
    if (cap.tag == HUA_CAP && cap.as.cap->proc_env) {
        HuaVal ks = hua_map_keys(*cap.as.cap->proc_env);
        for (int64_t i = 0; i < ks.as.l->len; i++) {
            HuaVal o = hua_map_get(*cap.as.cap->proc_env, ks.as.l->items[i]);
            hua_map_set(&merged, ks.as.l->items[i], *o.as.opt.inner);
        }
    }
    if (over.tag == HUA_MAP) {
        HuaVal ks = hua_map_keys(over);
        for (int64_t i = 0; i < ks.as.l->len; i++) {
            HuaVal o = hua_map_get(over, ks.as.l->items[i]);
            hua_map_set(&merged, ks.as.l->items[i], *o.as.opt.inner);
        }
    }
    v.as.cap->proc_env = make_cap_box(merged);
    return v;
}

/* runner.env -> {Text: Text}: the names this runner adds to its children's environment (empty for a plain runner) */
HuaVal hua_proc_env(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->proc_env) return hua_clone(*cap.as.cap->proc_env);
    return hua_map_new();
}

static bool proc_has_env(HuaVal cap) {
    return cap.tag == HUA_CAP && cap.as.cap->proc_env && cap.as.cap->proc_env->as.m->len > 0;
}

static bool proc_env_bad(HuaVal cap) {
    if (!proc_has_env(cap)) return false;
    HuaVal ks = hua_map_keys(*cap.as.cap->proc_env);
    for (int64_t i = 0; i < ks.as.l->len; i++) {
        HuaVal k = ks.as.l->items[i];
        if (k.tag != HUA_TEXT || !k.as.t[0] || strchr(k.as.t, '=')) return true;
        HuaVal o = hua_map_get(*cap.as.cap->proc_env, k);
        if (o.as.opt.inner->tag != HUA_TEXT) return true;
    }
    return false;
}

#ifdef _WIN32
static wchar_t* proc_wide(const char* s);
/* the environment block for CreateProcessW (UTF-16, sorted by name, double NUL); NULL when the runner adds nothing */
static int proc_env_cmp(const void* a, const void* b) { return _wcsicmp(*(wchar_t* const*)a, *(wchar_t* const*)b); }
static wchar_t* proc_env_block(HuaVal cap) {
    if (!proc_has_env(cap)) return NULL;
    HuaVal ks = hua_map_keys(*cap.as.cap->proc_env);
    size_t cnt = 0, capn = 64;
    wchar_t** ent = (wchar_t**)xmalloc(capn * sizeof(wchar_t*));
    LPWCH env = GetEnvironmentStringsW();
    for (LPWCH p = env; p && *p; p += wcslen(p) + 1) {
        const wchar_t* eq = wcschr(p[0] == L'=' ? p + 1 : p, L'=');
        size_t nl = eq ? (size_t)(eq - p) : wcslen(p);
        bool replaced = false;
        for (int64_t i = 0; i < ks.as.l->len && !replaced; i++) {
            wchar_t* wk = proc_wide(ks.as.l->items[i].as.t);
            if (wcslen(wk) == nl && _wcsnicmp(wk, p, nl) == 0) replaced = true;
            xfree(wk);
        }
        if (replaced) continue;
        if (cnt == capn) { capn *= 2; ent = (wchar_t**)xrealloc(ent, capn * sizeof(wchar_t*)); }
        size_t l = wcslen(p) + 1;
        ent[cnt] = (wchar_t*)xmalloc(l * sizeof(wchar_t));
        memcpy(ent[cnt], p, l * sizeof(wchar_t));
        cnt++;
    }
    if (env) FreeEnvironmentStringsW(env);
    for (int64_t i = 0; i < ks.as.l->len; i++) {
        HuaVal o = hua_map_get(*cap.as.cap->proc_env, ks.as.l->items[i]);
        SB kv = {0};
        sb_str(&kv, ks.as.l->items[i].as.t);
        sb_append(&kv, "=", 1);
        sb_str(&kv, o.as.opt.inner->as.t);
        if (cnt == capn) { capn *= 2; ent = (wchar_t**)xrealloc(ent, capn * sizeof(wchar_t*)); }
        ent[cnt++] = proc_wide(kv.buf ? kv.buf : "");
        xfree(kv.buf);
    }
    qsort(ent, cnt, sizeof(wchar_t*), proc_env_cmp);
    size_t total = 1;
    for (size_t i = 0; i < cnt; i++) total += wcslen(ent[i]) + 1;
    wchar_t* blk = (wchar_t*)xmalloc(total * sizeof(wchar_t));
    size_t at = 0;
    for (size_t i = 0; i < cnt; i++) { size_t l = wcslen(ent[i]) + 1; memcpy(blk + at, ent[i], l * sizeof(wchar_t)); at += l; xfree(ent[i]); }
    blk[at] = 0;
    xfree(ent);
    return blk;
}
#else
extern char** environ;
/* a new environment array for the child (the parent's entries minus the overridden names, plus NAME=value); NULL when the runner
   adds nothing. Free with proc_envp_free in the parent; the child sets `environ` to it just before exec (no setenv after fork). */
static char** proc_envp(HuaVal cap) {
    if (!proc_has_env(cap)) return NULL;
    HuaVal ks = hua_map_keys(*cap.as.cap->proc_env);
    size_t n = 0;
    for (char** e = environ; e && *e; e++) n++;
    char** out = (char**)xmalloc((n + (size_t)ks.as.l->len + 1) * sizeof(char*));
    size_t k = 0;
    for (char** e = environ; e && *e; e++) {
        const char* eq = strchr(*e, '=');
        size_t nl = eq ? (size_t)(eq - *e) : strlen(*e);
        bool replaced = false;
        for (int64_t i = 0; i < ks.as.l->len && !replaced; i++) {
            const char* kn = ks.as.l->items[i].as.t;
            if (strlen(kn) == nl && strncmp(kn, *e, nl) == 0) replaced = true;
        }
        if (!replaced) out[k++] = xstrdup(*e);
    }
    for (int64_t i = 0; i < ks.as.l->len; i++) {
        HuaVal o = hua_map_get(*cap.as.cap->proc_env, ks.as.l->items[i]);
        SB kv = {0};
        sb_str(&kv, ks.as.l->items[i].as.t);
        sb_append(&kv, "=", 1);
        sb_str(&kv, o.as.opt.inner->as.t);
        out[k++] = xstrdup(kv.buf ? kv.buf : "");
        xfree(kv.buf);
    }
    out[k] = NULL;
    return out;
}
static void proc_envp_free(char** envp) {
    if (!envp) return;
    for (char** e = envp; *e; e++) xfree(*e);
    xfree(envp);
}
#endif

HuaVal hua_proc_run(HuaVal cap, HuaVal cmd) {
    const char* cstr = (cmd.tag == HUA_TEXT && cmd.as.t) ? cmd.as.t : "";
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, cmd);
        if (opt.as.opt.has) {
            return hua_pass(make_proc_result_val(proc_fake_code(cap, cmd), *opt.as.opt.inner));
        }
        return hua_fail(hua_text("proc: no fake command matched"));
    }
    if (!cstr[0]) return hua_fail(hua_text("proc: empty command"));
    if (proc_env_bad(cap)) return hua_fail(hua_text("proc: bad environment name"));
#ifdef _WIN32
    /* the command is UTF-8 in Hooah: hand it to the shell wide, or a non-ASCII path in it would be read in the ANSI code page */
    wchar_t* wcmd = fs_wide(cstr);
    /* with_env: _wpopen cannot take an environment, so the shell is started here with its own block; ours is never changed */
    FILE* fp = NULL;
    HANDLE shell_proc = NULL;
    if (proc_has_env(cap)) {
        wchar_t comspec[1024];
        DWORD cn = GetEnvironmentVariableW(L"COMSPEC", comspec, 1024);
        if (cn == 0 || cn >= 1024) wcscpy(comspec, L"cmd.exe");
        size_t len = wcslen(comspec) + wcslen(wcmd) + 8;
        wchar_t* line = (wchar_t*)xmalloc(len * sizeof(wchar_t));
        swprintf(line, len, L"\"%ls\" /c %ls", comspec, wcmd);
        SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
        HANDLE rd = NULL, wr = NULL;
        if (CreatePipe(&rd, &wr, &sa, 0)) {
            SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
            STARTUPINFOW si; PROCESS_INFORMATION pi;
            memset(&si, 0, sizeof si); memset(&pi, 0, sizeof pi);
            si.cb = sizeof si;
            si.dwFlags = STARTF_USESTDHANDLES;
            si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
            si.hStdOutput = wr;
            si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
            wchar_t* wenv = proc_env_block(cap);
            BOOL ok = CreateProcessW(NULL, line, NULL, NULL, TRUE, wenv ? CREATE_UNICODE_ENVIRONMENT : 0, wenv, NULL, &si, &pi);
            xfree(wenv);
            CloseHandle(wr);
            if (ok) {
                CloseHandle(pi.hThread);
                shell_proc = pi.hProcess;
                int fd = _open_osfhandle((intptr_t)rd, _O_RDONLY | _O_BINARY);
                fp = fd >= 0 ? _fdopen(fd, "rb") : NULL;
            } else CloseHandle(rd);
        }
        xfree(line);
    } else {
        fp = _wpopen(wcmd, L"rb");
    }
    xfree(wcmd);
#else
    FILE* fp = NULL;
    int shell_pid = -1;
    char** shenv = proc_envp(cap);
    if (shenv) {   /* with_env: run the shell ourselves so the child gets the new environment (popen would pass ours) */
        int spf[2];
        if (pipe(spf) == 0) {
            pid_t sp = fork();
            if (sp == 0) {
                dup2(spf[1], 1);
                close(spf[0]); close(spf[1]);
                environ = shenv;
                execl("/bin/sh", "sh", "-c", cstr, (char*)NULL);
                _exit(127);
            }
            close(spf[1]);
            if (sp < 0) close(spf[0]);
            else { fp = fdopen(spf[0], "r"); shell_pid = (int)sp; }
        }
        proc_envp_free(shenv);
    } else {
        fp = popen(cstr, "r");
    }
#endif
    if (!fp) return hua_fail(hua_text("proc: failed to start command"));
    SB sb = {0};
    char buf[4096];
    size_t nr;
    while ((nr = fread(buf, 1, sizeof(buf), fp)) > 0) {
        sb_append(&sb, buf, nr);
    }
#ifdef _WIN32
    int rc;
    if (shell_proc) {
        DWORD code = 1;
        fclose(fp);
        WaitForSingleObject(shell_proc, INFINITE);
        GetExitCodeProcess(shell_proc, &code);
        CloseHandle(shell_proc);
        rc = (int)code;
    } else rc = _pclose(fp);
#else
    int st = 0;
    if (shell_pid >= 0) { fclose(fp); while (waitpid((pid_t)shell_pid, &st, 0) < 0 && errno == EINTR) {} }
    else st = pclose(fp);
    int rc = WIFEXITED(st) ? WEXITSTATUS(st) : st;
#endif
    HuaVal out = hua_pass(make_proc_result_n((int64_t)rc, sb.buf ? sb.buf : "", sb.len));
    xfree(sb.buf);
    return out;
}

/* Why a program could not be started, for run_args: "proc: failed to start program: `x` ..." */
static HuaVal proc_no_start(const char* ex, const char* why) {
    SB m = {0};
    sb_str(&m, "proc: failed to start program: `");
    sb_str(&m, ex);
    sb_str(&m, "` ");
    sb_str(&m, why);
    HuaVal r = hua_fail(hua_text(m.buf));
    xfree(m.buf);
    return r;
}

/* proc.run_args(exe, args, timeout_ms): no shell, argv array, optional timeout and kill (0 = no timeout).
   Output (stdout and stderr, each caught by itself, together) is capped at PROC_OUT_CAP bytes. Windows children run in a Job Object that
   kills the whole tree on timeout or when the program ends. POSIX children get their own process group. */
#define PROC_OUT_CAP ((size_t)64 * 1024 * 1024)
#define PROC_AFTER_MAX ((size_t)1024 * 1024)   /* read after the program ended: more than a pipe holds */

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

static bool proc_is_sep(wchar_t c) { return c == L'/' || c == L'\\'; }

static wchar_t* proc_full_path(const wchar_t* w) {
    DWORD need = GetFullPathNameW(w, 0, NULL, NULL);
    wchar_t* out = (wchar_t*)xmalloc(((size_t)need + 1) * sizeof(wchar_t));
    DWORD got = need ? GetFullPathNameW(w, need, out, NULL) : 0;
    out[got < need ? got : 0] = 0;
    return out;
}

static bool proc_is_file(const wchar_t* w) {
    DWORD at = GetFileAttributesW(w);
    return at != INVALID_FILE_ATTRIBUTES && !(at & FILE_ATTRIBUTE_DIRECTORY);
}

/* A script named without a folder: our program's folder, the current one (unless the system is told to leave it out), then the system's
   and PATH, as CreateProcessW looks. Its full path, or NULL. */
static wchar_t* proc_find_script(const wchar_t* name) {
    size_t nl = wcslen(name);
    for (int k = 0; k < 2; k++) {
        if (k == 1 && !NeedCurrentDirectoryForExePathW(name)) continue;
        DWORD room = 32768;
        wchar_t* at = (wchar_t*)xmalloc(((size_t)room + nl + 2) * sizeof(wchar_t));
        DWORD l = k == 0 ? GetModuleFileNameW(NULL, at, room) : GetCurrentDirectoryW(room, at);
        if (l > 0 && l < room) {
            if (k == 0) while (l > 0 && !proc_is_sep(at[l - 1])) l--;
            else if (!proc_is_sep(at[l - 1])) at[l++] = L'\\';
            memcpy(at + l, name, (nl + 1) * sizeof(wchar_t));
            if (proc_is_file(at)) return at;
        }
        xfree(at);
    }
    for (int k = 0; k < 2; k++) {   /* the system folder, then PATH */
        wchar_t sys[MAX_PATH + 1];
        wchar_t* path = NULL;
        if (k == 0) { UINT l = GetSystemDirectoryW(sys, MAX_PATH); if (l == 0 || l >= MAX_PATH) continue; }
        else {
            DWORD need = GetEnvironmentVariableW(L"PATH", NULL, 0);
            if (need == 0) continue;
            path = (wchar_t*)xmalloc((size_t)need * sizeof(wchar_t));
            GetEnvironmentVariableW(L"PATH", path, need);
        }
        wchar_t* out = NULL;
        DWORD need = SearchPathW(path ? path : sys, name, NULL, 0, NULL, NULL);
        if (need > 0) {
            out = (wchar_t*)xmalloc(((size_t)need + 1) * sizeof(wchar_t));
            DWORD got = SearchPathW(path ? path : sys, name, NULL, need + 1, out, NULL);
            if (got == 0 || got > need || !proc_is_file(out)) { xfree(out); out = NULL; }
        }
        xfree(path);
        if (out) return out;
    }
    return NULL;
}

/* One word of the command line cmd.exe reads. In quotes nothing but `%` means anything to it (`"` is refused before this); a `%` is written
   `%%cd:~,%`: the first `%` has no partner and stays, the rest is a variable's empty slice. */
static void proc_cmd_word(SB* sb, const char* a, bool quote) {
    if (quote) sb_append(sb, "\"", 1);
    for (; *a; a++) { if (*a == '%') sb_str(sb, "%%cd:~,%"); else sb_append(sb, a, 1); }
    if (quote) sb_append(sb, "\"", 1);
}

#define PROC_CMD_MAX 8191   /* characters cmd.exe takes in one command line */

/* What CreateProcessW is given for a program and its arguments (*app NULL: the first word of *line names the program). NULL when all is
   well, else why it cannot be started, as the rest of "`x` ..", and nothing to free.
   - A relative path (`./x`, `bin/x`) is made a full one here, from our current folder: CreateProcessW would try our program's folder first.
   - A .cmd or .bat file is run by cmd.exe, which reads the line by rules of its own, so the quoting of proc_quote_arg let an argument
     run a command or name a variable. We call cmd.exe ourselves, and an argument it cannot hand on as it is is refused: a `"` (the script
     would see two), a line break (ends the command), a last `\` before a closing quote (a script reads one, a program it calls none). */
static const char* proc_win_line(const char* ex, HuaVal args, wchar_t** app, wchar_t** line) {
    int64_t n = (args.tag == HUA_LIST && args.as.l) ? args.as.l->len : 0;
    *app = NULL; *line = NULL;
    if (strchr(ex, '"')) return "is not found";   /* no file name holds one, and it would end the name early */
    wchar_t* w = proc_wide(ex);
    bool has_dir = wcspbrk(w, L"/\\:") != NULL;
    bool absolute = proc_is_sep(w[0]) || (w[0] && w[1] == L':' && proc_is_sep(w[2]));
    wchar_t* full = proc_full_path(w);   /* also without the dots and spaces at the end that the system ignores */
    size_t fl = wcslen(full);
    bool script = fl > 4 && (_wcsicmp(full + fl - 4, L".cmd") == 0 || _wcsicmp(full + fl - 4, L".bat") == 0);
    if (script && !has_dir) {
        const wchar_t* name = full + fl;
        while (name > full && !proc_is_sep(name[-1])) name--;
        wchar_t* at = proc_find_script(name);
        xfree(full);
        full = at;
    } else if (script && !proc_is_file(full)) { xfree(full); full = NULL; }
    xfree(w);
    if (!full) return "is not found";
    char* fu = NULL;
    if (script || (has_dir && !absolute && fl > 0)) {
        int need = WideCharToMultiByte(CP_UTF8, 0, full, -1, NULL, 0, NULL, NULL);
        fu = (char*)xmalloc((size_t)need + 1);
        WideCharToMultiByte(CP_UTF8, 0, full, -1, fu, need, NULL, NULL);
        fu[need] = 0;
    }
    xfree(full);
    SB cl = {0};
    if (!script) {
        proc_quote_arg(&cl, fu ? fu : ex);
        for (int64_t i = 0; i < n; i++) { sb_append(&cl, " ", 1); proc_quote_arg(&cl, args.as.l->items[i].as.t ? args.as.l->items[i].as.t : ""); }
        xfree(fu);
        *line = proc_wide(cl.buf ? cl.buf : "");
        xfree(cl.buf);
        return NULL;
    }
    const char* why = NULL;
    sb_str(&cl, "cmd.exe /d /e:on /v:off /s /c \"");
    proc_cmd_word(&cl, fu, true);
    xfree(fu);
    for (int64_t i = 0; i < n && !why; i++) {
        const char* a = args.as.l->items[i].as.t ? args.as.l->items[i].as.t : "";
        bool quote = a[0] == 0;
        size_t al = strlen(a);
        for (const char* p = a; *p && !why; p++) {
            unsigned char c = (unsigned char)*p;
            if (c == '"') why = "is a .cmd or .bat file: an argument with a `\"` in it cannot reach one unchanged";
            else if (c < 32 && c != '\t') why = "is a .cmd or .bat file: an argument with a line break or another control character in it cannot reach one unchanged";
            else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("#$*+-./:?@\\_", c))) quote = true;
        }
        if (!why && quote && al > 0 && a[al - 1] == '\\')
            why = "is a .cmd or .bat file: an argument that ends in `\\` and has a space or a sign like `&` in it cannot reach one unchanged";
        sb_append(&cl, " ", 1);
        proc_cmd_word(&cl, a, quote);
    }
    sb_append(&cl, "\"", 1);
    wchar_t* wl = why ? NULL : proc_wide(cl.buf);
    xfree(cl.buf);
    if (wl && wcslen(wl) > PROC_CMD_MAX) why = "is a .cmd or .bat file: its arguments are too long for one (8191 characters in all, a `%` counts as 8)";
    if (!why) {
        wchar_t* cmd = (wchar_t*)xmalloc((MAX_PATH + 16) * sizeof(wchar_t));
        UINT l = GetSystemDirectoryW(cmd, MAX_PATH);
        if (l > 0 && l < MAX_PATH) { wcscpy(cmd + l, L"\\cmd.exe"); *app = cmd; *line = wl; return NULL; }
        xfree(cmd);
        why = "needs cmd.exe, which is not found";
    }
    xfree(wl);
    return why;
}

/* A pipe whose read end can be waited for together with other things (CreatePipe's cannot); `sa` makes the write end one a child gets. */
#define PROC_PIPE_SIZE 65536
static bool proc_wait_pipe(HANDLE* rd, HANDLE* wr, SECURITY_ATTRIBUTES* sa) {
    static volatile LONG made = 0;
    wchar_t name[80];
    swprintf(name, 80, L"\\\\.\\pipe\\hua-%lu-%ld-%llu", (unsigned long)GetCurrentProcessId(), (long)InterlockedIncrement(&made), (unsigned long long)GetTickCount64());
    *rd = CreateNamedPipeW(name, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                           PIPE_TYPE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, PROC_PIPE_SIZE, PROC_PIPE_SIZE, 0, NULL);
    if (*rd == INVALID_HANDLE_VALUE) { *rd = NULL; return false; }
    *wr = CreateFileW(name, GENERIC_WRITE | FILE_READ_ATTRIBUTES, 0, sa, OPEN_EXISTING, 0, NULL);
    if (*wr == INVALID_HANDLE_VALUE) { CloseHandle(*rd); *rd = *wr = NULL; return false; }
    return true;
}
#else
/* A relative program path is meant from our current folder, not from the `cwd` the child is about to change to: its full path then, else a
   copy of what was given (a name without a `/` is looked up in PATH). Free it with xfree; NULL when our folder has no path any more. */
static char* proc_program(const char* ex, const char* wd) {
    if (!wd[0] || ex[0] == '/' || !strchr(ex, '/')) return xstrdup(ex);
    char* here = getcwd(NULL, 0);
    if (!here) return NULL;
    SB sb = {0};
    sb_str(&sb, here);
    free(here);
    sb_append(&sb, "/", 1);
    sb_str(&sb, ex);
    return sb.buf;
}
#endif

/* Which programs end with ours (run_args, start, start_rw; the same rule on every system):
   - a program still running at its timeout, at kill or close, or when ours ends is ended with everything it started;
   - once it has ended by itself, what it started is left alone (a server or a background job goes on).
   Windows keeps each in a job object that ends its members when the last handle closes, which also covers ours being killed;
   proc_job_let_go drops that before the handle is closed after a normal end. Elsewhere each is its own process group, and a
   watcher process (proc_watch) ends the groups when ours is killed.
   - what start_detached started is in none of this: the job lets it leave (BREAKAWAY_OK, also once let go: a job around it asks too). */
#ifdef _WIN32
static HANDLE proc_job_for(HANDLE proc) {
    HANDLE job = CreateJobObjectW(NULL, NULL);
    if (!job) return NULL;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl;
    memset(&jl, 0, sizeof(jl));
    jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof(jl));
    if (!AssignProcessToJobObject(job, proc)) { CloseHandle(job); return NULL; }
    return job;
}
static void proc_job_let_go(HANDLE job) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl;
    memset(&jl, 0, sizeof(jl));
    jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof(jl));
    CloseHandle(job);
}
#endif

#ifndef _WIN32
/* Ends a running program we started and everything it started. Its own process group is not enough: a Hooah program puts each
   program it starts in a group of that one's own. So: stop it, then look for processes that are a child of one already found or
   in a group led by one, stopping each as it is found (a stopped one starts nothing new), until a pass finds none; then kill all.
   What had detached itself, or had left the group and lost its parent, is not reached. UNTESTED-MAC (the sysctl process list). */
typedef struct { pid_t* at; size_t n, cap; } PidSet;
static bool pid_in(const PidSet* s, pid_t p) {
    for (size_t i = 0; i < s->n; i++) if (s->at[i] == p) return true;
    return false;
}
static bool proc_tree_take(PidSet* s, pid_t pid, pid_t parent, pid_t group) {
    if (pid <= 1 || pid == getpid() || pid_in(s, pid) || (!pid_in(s, parent) && !pid_in(s, group))) return false;
    if (s->n == s->cap) {
        s->cap *= 2;
        s->at = (pid_t*)xrealloc(s->at, s->cap * sizeof(pid_t));
    }
    s->at[s->n++] = pid;
    kill(pid, SIGSTOP);
    return true;
}
static bool proc_tree_pass(PidSet* s) {
    bool more = false;
#ifdef __APPLE__
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
    size_t len = 0;
    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0) return false;
    len += len / 8 + 1024;   /* room for what starts in between */
    struct kinfo_proc* all = (struct kinfo_proc*)xmalloc(len);
    if (sysctl(mib, 3, all, &len, NULL, 0) == 0)
        for (size_t i = 0; i < len / sizeof(struct kinfo_proc); i++)
            if (proc_tree_take(s, all[i].kp_proc.p_pid, all[i].kp_eproc.e_ppid, all[i].kp_eproc.e_pgid)) more = true;
    xfree(all);
#else
    DIR* d = opendir("/proc");
    if (!d) return false;
    struct dirent* e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] < '1' || e->d_name[0] > '9') continue;
        char path[300], line[512];
        snprintf(path, sizeof path, "/proc/%s/stat", e->d_name);
        FILE* f = fopen(path, "r");
        if (!f) continue;
        size_t got = fread(line, 1, sizeof line - 1, f);
        fclose(f);
        line[got] = 0;
        char* after = strrchr(line, ')');   /* the name in brackets may hold anything */
        long parent = 0, group = 0;
        if (after && sscanf(after + 1, " %*c %ld %ld", &parent, &group) == 2
            && proc_tree_take(s, (pid_t)atol(e->d_name), (pid_t)parent, (pid_t)group)) more = true;
    }
    closedir(d);
#endif
    return more;
}
static void proc_tree_kill(pid_t root) {
    PidSet s = { (pid_t*)xmalloc(16 * sizeof(pid_t)), 1, 16 };
    s.at[0] = root;
    kill(-root, SIGSTOP);
    kill(root, SIGSTOP);
    while (proc_tree_pass(&s)) {}
    kill(-root, SIGKILL);
    for (size_t i = 0; i < s.n; i++) kill(s.at[i], SIGKILL);
    xfree(s.at);
}

/* When a running process started, which with its id names it for good: an id is given out again, never with the same start. 0: it is not
   running (a dead one nobody has waited for counts as ended) or this system does not tell; -1: cannot be read now (no file handle
   left). `pid` 0 is the calling process. Also called between fork and exec: system calls only. UNTESTED-MAC. */
static int64_t proc_born(pid_t pid) {
#ifdef __APPLE__
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid ? pid : getpid() };
    struct kinfo_proc kp;
    size_t len = sizeof kp;
    memset(&kp, 0, sizeof kp);
    if (sysctl(mib, 4, &kp, &len, NULL, 0) != 0) return errno == ENOMEM ? -1 : 0;
    if (len == 0 || kp.kp_proc.p_stat == SZOMB) return 0;
    return (int64_t)kp.kp_proc.p_starttime.tv_sec * 1000000 + kp.kp_proc.p_starttime.tv_usec;
#else
    char path[40] = "/proc/self/stat", num[12], buf[1024];
    if (pid) {
        int k = 0, at = 6;
        for (pid_t v = pid; v > 0; v /= 10) num[k++] = (char)('0' + v % 10);
        while (k > 0) path[at++] = num[--k];
        memcpy(path + at, "/stat", 6);
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return (errno == EMFILE || errno == ENFILE || errno == ENOMEM) ? -1 : 0;
    ssize_t got;
    do { got = read(fd, buf, sizeof buf - 1); } while (got < 0 && errno == EINTR);
    close(fd);
    if (got <= 0) return 0;
    buf[got] = 0;
    if (!pid) {   /* a /proc that counts processes from another point of view cannot name us */
        int64_t me = 0;
        for (const char* q = buf; *q >= '0' && *q <= '9'; q++) me = me * 10 + (*q - '0');
        if (me != (int64_t)getpid()) return 0;
    }
    const char* q = strrchr(buf, ')');   /* the name in brackets may hold anything */
    if (!q || q[1] != ' ' || q[2] == 'Z' || q[2] == 'X' || q[2] == 'x') return 0;
    q += 2;
    for (int i = 3; i < 22; i++) { q = strchr(q, ' '); if (!q) return 0; q++; }   /* field 22, the start in clock ticks since the system did */
    int64_t born = 0;
    for (; *q >= '0' && *q <= '9'; q++) born = born * 10 + (*q - '0');
    return born;
#endif
}

/* The watcher: one more process, made at the first start, start_rw or run_args, that ends what these started when our program is killed
   (kill -9, a crash, Ctrl-C). It holds nothing but the read end of a pipe whose write end is ours alone, so the pipe ends when we do.
   A child names itself on it before it becomes the program (it holds the pipe until then: no moment is left out), and we take it off once
   it has ended. In a session of its own and started by a process that is gone, so a Ctrl-C or a kill of our group does not reach it. We keep the
   read end too: writing to a watcher that somebody killed is then no signal for us. UNTESTED-MAC. */
typedef struct { int64_t pid, born; } PwMsg;   /* pid below 0: that one has ended */
#define PW_MAX 64                              /* more than can run at once (16 and one run_args) */
static int g_pw_rd = -1, g_pw_wr = -1;

static void pw_main(int rd, int top) {
    for (int sig = 1; sig < 32; sig++) signal(sig, SIG_IGN);   /* `pkill name` finds this process too */
    for (int fd = 0; fd <= top; fd++) if (fd != rd) close(fd);
    if (chdir("/") != 0) {}
    PwMsg on[PW_MAX], m;
    int n = 0;
    for (;;) {
        size_t have = 0;
        while (have < sizeof m) {
            ssize_t r = read(rd, (char*)&m + have, sizeof m - have);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) goto over;
            have += (size_t)r;
        }
        if (m.pid > 0) { if (n < PW_MAX) on[n++] = m; }
        else for (int i = 0; i < n; i++) if (on[i].pid == -m.pid) { on[i] = on[--n]; break; }
    }
over:
    for (int i = 0; i < n; i++) {
        if (on[i].born > 0) {   /* ended by itself, and we were killed before we saw it: what it started stays */
            int64_t now = proc_born((pid_t)on[i].pid);
            if (now != -1 && now != on[i].born) continue;
        }
        kill(-(pid_t)on[i].pid, SIGKILL);
    }
    _exit(0);
}

static int proc_top_fd(void) {
    int top = -1;
#ifdef __APPLE__
    DIR* d = opendir("/dev/fd");
#else
    DIR* d = opendir("/proc/self/fd");
#endif
    if (d) {
        struct dirent* e;
        while ((e = readdir(d)) != NULL) { int fd = atoi(e->d_name); if (fd > top) top = fd; }
        closedir(d);
    }
    if (top >= 0) return top;
    long most = sysconf(_SC_OPEN_MAX);
    return most > 0 && most < 65536 ? (int)most : 65536;
}

static void proc_watch(void) {
    if (g_pw_wr >= 0) return;
    int p[2];
    if (pipe(p) != 0) return;
    int rd = fcntl(p[0], F_DUPFD_CLOEXEC, 3), wr = fcntl(p[1], F_DUPFD_CLOEXEC, 3);   /* 0 to 2 may be free, and a child fills them */
    close(p[0]); close(p[1]);
    int top = proc_top_fd();
    pid_t one = rd < 0 || wr < 0 ? -1 : fork();
    if (one < 0) { if (rd >= 0) close(rd); if (wr >= 0) close(wr); return; }
    if (one == 0) {
        setsid();
        if (fork() == 0) pw_main(rd, top);
        _exit(0);
    }
    while (waitpid(one, NULL, 0) < 0 && errno == EINTR) {}
    fcntl(wr, F_SETFL, O_NONBLOCK);
    g_pw_rd = rd; g_pw_wr = wr;
}

static void pw_tell(int64_t pid, int64_t born) {
    if (g_pw_wr < 0) return;
    PwMsg m = { pid, born };
    for (int turn = 0; turn < 10; turn++) {
        ssize_t w = write(g_pw_wr, &m, sizeof m);   /* whole or not at all: far below what a pipe takes in one piece */
        if (w >= 0 || (errno != EAGAIN && errno != EINTR)) return;
        struct pollfd pf = { g_pw_wr, POLLOUT, 0 };
        poll(&pf, 1, 100);
    }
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
            return hua_pass(make_proc_result_val(proc_fake_code(cap, k), *opt.as.opt.inner));
        }
        return hua_fail(hua_text("proc: no fake command matched"));
    }
    if (!ex[0]) return hua_fail(hua_text("proc: empty program"));
    for (int64_t i = 0; i < n; i++) {
        HuaVal a = args.as.l->items[i];
        if (a.tag != HUA_TEXT) return hua_fail(hua_text("proc: every argument must be Text"));
    }
    if (proc_env_bad(cap)) return hua_fail(hua_text("proc: bad environment name"));
    SB sb[2] = {{0}, {0}};   /* what it wrote to stdout and to stderr */
    bool timed_out = false, capped = false;
    int64_t rc = 0;
#ifdef _WIN32
    wchar_t* wapp; wchar_t* wcl;
    const char* no_line = proc_win_line(ex, args, &wapp, &wcl);
    if (no_line) return proc_no_start(ex, no_line);
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = NULL; sa.bInheritHandle = TRUE;
    HANDLE rd[2] = { NULL, NULL }, wr[2] = { NULL, NULL };
    if (!proc_wait_pipe(&rd[0], &wr[0], &sa)) { xfree(wapp); xfree(wcl); return hua_fail(hua_text("proc: could not create a pipe")); }
    if (!proc_wait_pipe(&rd[1], &wr[1], &sa)) { CloseHandle(rd[0]); CloseHandle(wr[0]); xfree(wapp); xfree(wcl); return hua_fail(hua_text("proc: could not create a pipe")); }
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = (nul != INVALID_HANDLE_VALUE) ? nul : NULL;
    si.hStdOutput = wr[0];
    si.hStdError = wr[1];
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    wchar_t* wenv = proc_env_block(cap);
    BOOL ok = CreateProcessW(wapp, wcl, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | (wenv ? CREATE_UNICODE_ENVIRONMENT : 0), wenv, NULL, &si, &pi);
    DWORD start_err = ok ? 0 : GetLastError();
    xfree(wapp);
    xfree(wcl);
    xfree(wenv);
    CloseHandle(wr[0]); CloseHandle(wr[1]);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(rd[0]); CloseHandle(rd[1]);
        if (start_err == ERROR_FILE_NOT_FOUND || start_err == ERROR_PATH_NOT_FOUND) return proc_no_start(ex, "is not found");
        if (start_err == ERROR_BAD_EXE_FORMAT || start_err == ERROR_EXE_MACHINE_TYPE_MISMATCH) return proc_no_start(ex, "is not a program this system can run");
        if (start_err == ERROR_ACCESS_DENIED) return proc_no_start(ex, "may not be run (access denied)");
        char why[48];
        snprintf(why, sizeof why, "(Windows error %lu)", (unsigned long)start_err);
        return proc_no_start(ex, why);
    }
    HANDLE job = proc_job_for(pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    /* One read is under way on each pipe, and we wait for either or for the program's end: looking every few milliseconds instead cost a
       program that writes line by line about 1 ms a write (S7, Dec 2026). */
    ULONGLONG t0 = GetTickCount64();
    bool gone = false;       /* the program ended: take what is in the pipe, not what something it started goes on writing */
    size_t after = 0;
    char* buf[2];
    OVERLAPPED ov[2];
    bool shut[2] = { false, false }, reading[2] = { false, false };
    memset(ov, 0, sizeof(ov));
    for (int k = 0; k < 2; k++) {
        buf[k] = (char*)xmalloc(PROC_PIPE_SIZE);
        ov[k].hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
        if (!ov[k].hEvent) shut[k] = true;
    }
    while (!capped) {
        HANDLE on[3];
        DWORD cnt = 0, wait_ms = INFINITE;
        if (!gone) {
            on[cnt++] = pi.hProcess;
            if (tmo > 0) {
                int64_t el = (int64_t)(GetTickCount64() - t0);
                if (el >= tmo) {   /* also when it never stops writing */
                    if (WaitForSingleObject(pi.hProcess, 0) != WAIT_OBJECT_0) { timed_out = true; break; }
                    gone = true;
                    continue;
                }
                wait_ms = tmo - el < 0x7fffffff ? (DWORD)(tmo - el) : 0x7fffffff;
            }
        } else wait_ms = 0;
        for (int k = 0; k < 2; k++) {
            if (!shut[k] && !reading[k]) {
                if (ReadFile(rd[k], buf[k], PROC_PIPE_SIZE, NULL, &ov[k]) || GetLastError() == ERROR_IO_PENDING) reading[k] = true;
                else shut[k] = true;
            }
            if (reading[k]) on[cnt++] = ov[k].hEvent;
        }
        if (cnt == 0) break;
        DWORD woke = WaitForMultipleObjects(cnt, on, FALSE, wait_ms);
        if (woke == WAIT_TIMEOUT || woke == WAIT_FAILED) { if (gone) break; if (woke == WAIT_FAILED) Sleep(5); continue; }
        if (!gone && woke == WAIT_OBJECT_0) gone = true;
        for (int k = 0; k < 2 && !capped; k++) {
            if (!reading[k] || WaitForSingleObject(ov[k].hEvent, 0) != WAIT_OBJECT_0) continue;
            DWORD got = 0;
            reading[k] = false;
            if (!GetOverlappedResult(rd[k], &ov[k], &got, FALSE)) { shut[k] = true; continue; }
            if (sb[0].len + sb[1].len + got <= PROC_OUT_CAP) sb_append(&sb[k], buf[k], got);
            else capped = true;
            if (gone) after += got;
        }
        if (after > PROC_AFTER_MAX) break;
    }
    for (int k = 0; k < 2; k++) {
        DWORD got = 0;
        if (reading[k]) { CancelIo(rd[k]); GetOverlappedResult(rd[k], &ov[k], &got, TRUE); }   /* the buffer is the system's until then */
        if (ov[k].hEvent) CloseHandle(ov[k].hEvent);
        xfree(buf[k]);
    }
    if (timed_out || capped) {
        if (job) TerminateJobObject(job, 1); else TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
    }
    DWORD ec = 0;
    GetExitCodeProcess(pi.hProcess, &ec);
    rc = (int64_t)ec;
    CloseHandle(rd[0]); CloseHandle(rd[1]);
    CloseHandle(pi.hProcess);
    if (job) { if (timed_out || capped) CloseHandle(job); else proc_job_let_go(job); }
#else
    proc_watch();
    int pfd[3][2];   /* its stdout, its stderr, and why it could not be started: nothing comes on that one when it was */
    for (int k = 0; k < 3; k++) if (pipe(pfd[k]) != 0) {
        while (k-- > 0) { close(pfd[k][0]); close(pfd[k][1]); }
        return hua_fail(hua_text("proc: could not create a pipe"));
    }
    fcntl(pfd[2][1], F_SETFD, FD_CLOEXEC);
    char** argv = (char**)xmalloc((size_t)(n + 2) * sizeof(char*));
    argv[0] = (char*)ex;
    for (int64_t i = 0; i < n; i++) argv[i + 1] = (char*)args.as.l->items[i].as.t;
    argv[n + 1] = NULL;
    char** envp = proc_envp(cap);
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        pw_tell(getpid(), proc_born(0));
        /* our own stdin, stdout or stderr may be closed, so an end of a pipe can be 0, 1 or 2 itself: move them out of the way first */
        int o = fcntl(pfd[0][1], F_DUPFD, 3), e = fcntl(pfd[1][1], F_DUPFD, 3), w = fcntl(pfd[2][1], F_DUPFD_CLOEXEC, 3);
        for (int k = 0; k < 3; k++) { close(pfd[k][0]); close(pfd[k][1]); }
        int dn = open("/dev/null", O_RDONLY);
        if (dn >= 0) { dup2(dn, 0); if (dn > 2) close(dn); }
        dup2(o, 1); dup2(e, 2);
        close(o); close(e);
        if (envp) environ = envp;
        execvp(ex, argv);
        int why = errno;
        if (write(w, &why, sizeof why) < 0) {}
        _exit(127);
    }
    int start_err = pid < 0 ? errno : 0;
    if (pid > 0) setpgid(pid, pid);
    for (int k = 0; k < 3; k++) close(pfd[k][1]);
    xfree(argv);
    proc_envp_free(envp);
    if (pid > 0) {
        ssize_t er;
        do { er = read(pfd[2][0], &start_err, sizeof start_err); } while (er < 0 && errno == EINTR);
        if (er != (ssize_t)sizeof start_err) start_err = 0;
        else { while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {} pw_tell(-(int64_t)pid, 0); }
    }
    close(pfd[2][0]);
    if (start_err != 0) {   /* B94: this was Pass with exit code 127 and no text */
        close(pfd[0][0]); close(pfd[1][0]);
        struct stat st0;
        if (start_err == ENOENT && !(strchr(ex, '/') && stat(ex, &st0) == 0)) return proc_no_start(ex, "is not found");
        if (start_err == ENOENT) return proc_no_start(ex, "needs a program that is not found (the one its first line, `#!`, names?)");
        if (start_err == EACCES) return proc_no_start(ex, strchr(ex, '/') && stat(ex, &st0) == 0 && S_ISREG(st0.st_mode) && access(ex, X_OK) != 0
                                                      ? "is not marked as a program (no execute permission; `chmod +x` sets it)" : "may not be run (permission denied)");
        return proc_no_start(ex, strerror(start_err));
    }
    fcntl(pfd[0][0], F_SETFD, FD_CLOEXEC);
    fcntl(pfd[1][0], F_SETFD, FD_CLOEXEC);
    struct timespec ts0;
    clock_gettime(CLOCK_MONOTONIC, &ts0);
    bool reaped = false;     /* the program ended: take what is in the pipes, and do not wait for what it started to close them */
    int st = 0;
    size_t after = 0;
    struct pollfd pf[2];
    for (int k = 0; k < 2; k++) { pf[k].fd = pfd[k][0]; pf[k].events = POLLIN; }
    while (!capped) {
        bool shut = pf[0].fd < 0 && pf[1].fd < 0;
        int wait_ms = shut ? 1 : 100;   /* both closed: it is about to end, or goes on without output */
        if (!reaped && waitpid(pid, &st, WNOHANG) == pid) reaped = true;
        if (reaped) { if (shut) break; wait_ms = 0; }
        else if (tmo > 0) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            int64_t el = (int64_t)(ts.tv_sec - ts0.tv_sec) * 1000 + (ts.tv_nsec - ts0.tv_nsec) / 1000000;
            if (el >= tmo) { timed_out = true; break; }
            if (tmo - el < wait_ms) wait_ms = (int)(tmo - el);
        }
        pf[0].revents = pf[1].revents = 0;
        int pr = poll(pf, 2, wait_ms);
        if (pr <= 0) { if (reaped && pr == 0) break; continue; }
        for (int k = 0; k < 2 && !capped; k++) {
            if (pf[k].fd < 0 || pf[k].revents == 0) continue;
            char buf[4096];
            ssize_t got = read(pf[k].fd, buf, sizeof(buf));
            if (got > 0) {
                if (sb[0].len + sb[1].len + (size_t)got <= PROC_OUT_CAP) sb_append(&sb[k], buf, (size_t)got);
                else capped = true;
                if (reaped) after += (size_t)got;
            } else if (got == 0 || errno != EINTR) pf[k].fd = -1;   /* poll skips it from now on */
        }
        if (after > PROC_AFTER_MAX) break;
    }
    if (timed_out || capped) { if (reaped) kill(-pid, SIGKILL); else proc_tree_kill(pid); }
    close(pfd[0][0]); close(pfd[1][0]);
    if (!reaped) while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    pw_tell(-(int64_t)pid, 0);
    rc = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
#endif
    HuaVal out = timed_out ? hua_fail(hua_text("proc: timed out"))
               : capped ? hua_fail(hua_text("proc: output over 64 MB"))
               : hua_pass(make_proc_result_err(rc, sb[0].buf, sb[0].len, sb[1].buf, sb[1].len));
    xfree(sb[0].buf);
    xfree(sb[1].buf);
    return out;
}

/* ---------------------------------------------------------------- proc streaming (start / poll / state / kill / close)
   proc.start(program, [args], cwd) -> Int id (0 = could not start, or 16 are running; state(0) says which), no shell, stdout and
   stderr merged, stdin empty. A program that has ended does not count toward the 16: it keeps its id, its exit code and its unread
   output until close. proc.poll(id) -> Text: the COMPLETE new lines since the last poll ("\r\n" becomes "\n"; a last
   line without a newline is held back until it ends, the program exits or 8 MB of it are here). proc.state(id) -> "running" | "done:<exit
   code>" | "killed" | "failed:<why>". proc.kill(id) stops it and its children. proc.close(id) frees the slot (kills a
   program still running). Ids carry a generation, so a stale id answers "failed:no such process". Every program still
   running at exit is killed and freed. proc.fake({"echo hi": "hi\nthere\n"}) (key = program and arguments joined by
   spaces): start answers an id, the first poll gives the whole text, then state is "done:0". */
#define PS_RUNNING 16                 /* programs running at once */
#define PS_ID_BITS 20                 /* the low bits of an id are its place in the table + 1 */
#define PS_BUF_CAP ((size_t)8 * 1024 * 1024)
typedef struct {
    bool used, fake;
    int64_t gen;
    int state;                 /* 0 running, 1 done, 2 killed, 3 failed */
    int code;
    int fakecode;              /* a fake's exit code (proc.fake with codes) */
    char* base; size_t cap;    /* the block; buf points into it, at what was not read yet */
    char* buf; size_t len;
    char* fakeout; size_t fakelen, fakepos;   /* a fake's whole answer, and how much of it was already read */
    char err[120];
    int64_t owner;             /* the proc.fake that started it; 0 = a real program */
    bool rw, in_closed;        /* start_rw: the program's input is a pipe; in_closed once close_input ran (or the program ended) */
    bool adopted;              /* runner.adopt: a program that is not our child. No pipes, no exit code, and closing it does not end it */
    int64_t born; char* token; /* adopted: when it started (with its id: which one it is); a fake's token */
#ifdef _WIN32
    HANDLE rd, proc, job, wr_in;
    OVERLAPPED* told;          /* the event loop's empty read on rd: it ends when the program writes */
#else
    int end_fd;                /* the event loop: tells the program's end (see ad_watch); its descriptor + 1; 0 not made yet, -1 the system has none */
    int fd; pid_t pid; int infd;   /* adopted: fd tells its end (a pidfd or a kqueue), -1 when the system has none */
#endif
} PsSlot;
static PsSlot** g_ps = NULL;           /* grows as needed; a slot stays where it is */
static int g_ps_cap = 0;
static const char* g_ps_why = "no such process";   /* why the last start gave 0: what state(0) answers */
static int64_t g_ps_gen = 0;
static bool g_ps_atexit = false;

static PsSlot* ps_get(HuaVal id) {
    if (id.tag != HUA_INT || id.as.i <= 0) return NULL;
    int64_t slot = (id.as.i & ((1 << PS_ID_BITS) - 1)) - 1, gen = id.as.i >> PS_ID_BITS;
    if (slot < 0 || slot >= g_ps_cap) return NULL;
    PsSlot* s = g_ps[slot];
    return (s->used && s->gen == gen) ? s : NULL;
}

static HuaVal ps_no_start(const char* why) { g_ps_why = why; return hua_int(0); }
static void ps_pump(PsSlot* s);
static void ad_look(PsSlot* s, int64_t ms);

/* A free place in the table, which grows as needed; -1 when there is no memory for more. */
static int ps_slot(void) {
    int slot = -1;
    for (int i = 0; i < g_ps_cap; i++) if (!g_ps[i]->used) { slot = i; break; }
    if (slot < 0 && g_ps_cap < (1 << PS_ID_BITS) - 1) {
        /* not xmalloc: the table outlives the example that made it grow, whose memory is freed when it faults */
        PsSlot** more = (PsSlot**)realloc(g_ps, (size_t)(g_ps_cap + 1) * sizeof(PsSlot*));
        if (!more) return -1;
        g_ps = more;
        if (!(g_ps[g_ps_cap] = (PsSlot*)calloc(1, sizeof(PsSlot)))) return -1;
        slot = g_ps_cap++;
    }
    return slot;
}

/* A free place for one more running program, or -1 when 16 are running (one that ended without anybody asking is noticed here). */
static int ps_free_slot(int64_t owner) {
    int running = 0;
    for (int i = 0; i < g_ps_cap; i++) if (g_ps[i]->used && !g_ps[i]->adopted && g_ps[i]->state == 0 && g_ps[i]->owner == owner) running++;
    if (running >= PS_RUNNING) {
        running = 0;
        for (int i = 0; i < g_ps_cap; i++) if (g_ps[i]->used && !g_ps[i]->adopted && g_ps[i]->owner == owner) { if (g_ps[i]->state == 0) ps_pump(g_ps[i]); if (g_ps[i]->state == 0) running++; }
        if (running >= PS_RUNNING) return -1;
    }
    return ps_slot();
}

static void ps_stop(PsSlot* s) {
    if (s->fake || s->adopted || s->state != 0) return;
#ifdef _WIN32
    if (s->job) TerminateJobObject(s->job, 1); else if (s->proc) TerminateProcess(s->proc, 1);
    if (s->proc) WaitForSingleObject(s->proc, 2000);
#else
    proc_tree_kill(s->pid);
    int st; while (waitpid(s->pid, &st, 0) < 0 && errno == EINTR) {}
    pw_tell(-(int64_t)s->pid, 0);
#endif
    s->state = 2;
}

#ifdef _WIN32
static void ps_rd_close(PsSlot* s) {
    if (s->told) {   /* the system writes into it until the read is over */
        DWORD got;
        if (s->rd && (CancelIoEx(s->rd, s->told) || GetLastError() != ERROR_NOT_FOUND)) GetOverlappedResult(s->rd, s->told, &got, TRUE);
        free(s->told);
        s->told = NULL;
    }
    if (s->rd) CloseHandle(s->rd);
    s->rd = NULL;
}
#endif

static void ps_release(PsSlot* s) {
    if (!s->used) return;
    ps_pump(s);   /* a program that has ended is not stopped: what it started goes on */
    ps_stop(s);
#ifdef _WIN32
    if (!s->fake) { ps_rd_close(s); if (s->proc) CloseHandle(s->proc); if (s->job) CloseHandle(s->job); if (s->wr_in) CloseHandle(s->wr_in); }
#else
    if (!s->fake && s->fd >= 0) close(s->fd);
    if (s->end_fd > 0) close(s->end_fd - 1);
    if (!s->fake && s->rw && !s->in_closed && s->infd >= 0) close(s->infd);
#endif
    free(s->base); free(s->fakeout); free(s->token);
    memset(s, 0, sizeof(*s));
}

static void ps_cleanup(void) { for (int i = 0; i < g_ps_cap; i++) ps_release(g_ps[i]); }

static void ps_add(PsSlot* s, const char* p, size_t n) {
    size_t off = s->base ? (size_t)(s->buf - s->base) : 0;
    if (off + s->len + n + 1 > s->cap && off > 0 && off >= s->len) {   /* at least half was read: move the rest to the front, so a line read costs no move of its own */
        memmove(s->base, s->buf, s->len);
        s->buf = s->base;
        off = 0;
    }
    if (off + s->len + n + 1 > s->cap) {
        size_t nc = s->cap ? s->cap : 4096;
        while (nc < off + s->len + n + 1) nc *= 2;
        char* more = (char*)realloc(s->base, nc);
        if (!more) { free(s->base); s->base = s->buf = NULL; s->cap = 0; s->len = 0; return; }
        s->base = more;
        s->buf = more + off;
        s->cap = nc;
    }
    memcpy(s->buf + s->len, p, n);
    s->len += n;
    s->buf[s->len] = 0;
}

/* One read of what the program has written, at most `max` bytes, without waiting. False when there is nothing now or the pipe is at its end
   (then it is closed: an ended program that nobody closes holds no handle). */
static bool ps_read_some(PsSlot* s, size_t max) {
    char tmp[4096];
    if (max > sizeof(tmp)) max = sizeof(tmp);
#ifdef _WIN32
    DWORD avail = 0, got = 0;
    if (!s->rd) return false;
    if (!PeekNamedPipe(s->rd, NULL, 0, NULL, &avail, NULL)) { ps_rd_close(s); return false; }
    if (avail == 0) return false;
    static HANDLE done = NULL;   /* the pipe is one that can be waited for, so a read needs an event even when the bytes are there */
    if (!done && !(done = CreateEventW(NULL, TRUE, FALSE, NULL))) return false;
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = done;
    if (!ReadFile(s->rd, tmp, avail > max ? (DWORD)max : avail, NULL, &ov) && GetLastError() != ERROR_IO_PENDING) return false;
    if (!GetOverlappedResult(s->rd, &ov, &got, TRUE) || got == 0) return false;
    ps_add(s, tmp, got);
#else
    if (s->fd < 0) return false;
    ssize_t r;
    do { r = read(s->fd, tmp, max); } while (r < 0 && errno == EINTR);
    if (r == 0) { close(s->fd); s->fd = -1; }
    if (r <= 0) return false;
    ps_add(s, tmp, (size_t)r);
#endif
    return true;
}

/* pull whatever the program has written (never more than PS_BUF_CAP held while it runs), and notice its end */
static void ps_pump(PsSlot* s) {
    if (s->fake) return;
    if (s->adopted) { ad_look(s, 0); return; }
    while (s->len < PS_BUF_CAP && ps_read_some(s, PS_BUF_CAP - s->len)) {}
    if (s->state != 0) return;
#ifdef _WIN32
    if (WaitForSingleObject(s->proc, 0) != WAIT_OBJECT_0) return;
    DWORD ec = 0;
    GetExitCodeProcess(s->proc, &ec);
    s->code = (int)ec;
    CloseHandle(s->proc);
    s->proc = NULL;
    if (s->job) { proc_job_let_go(s->job); s->job = NULL; }
    if (s->wr_in) { CloseHandle(s->wr_in); s->wr_in = NULL; }
#else
    int st = 0;
    if (waitpid(s->pid, &st, WNOHANG) != s->pid) return;
    pw_tell(-(int64_t)s->pid, 0);
    s->code = WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
    if (s->rw && s->infd >= 0) { close(s->infd); s->infd = -1; }
#endif
    s->state = 1;
    size_t was = s->len;   /* the rest, after the program ended: what the pipe held, past the cap too */
    while (s->len - was < PROC_AFTER_MAX && ps_read_some(s, PROC_AFTER_MAX)) {}
}

/* How much of a full buffer without a newline to hand out: all of it, but never half a character. */
static size_t ps_piece(const PsSlot* s) {
    size_t n = s->len, k = 0;
    while (k < 3 && k < n && ((unsigned char)s->buf[n - 1 - k] & 0xC0) == 0x80) k++;
    if (k < n) {
        unsigned char c = (unsigned char)s->buf[n - 1 - k];
        size_t want = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        if (want > k + 1) return n - k - 1;
    }
    return n;
}

static void ps_used_up(PsSlot* s, size_t n) {
    s->buf += n;
    s->len -= n;
    if (s->len > 0) return;
    s->buf = s->base;
    if (s->state != 0) { free(s->base); s->base = s->buf = NULL; s->cap = 0; }
}

static HuaVal ps_take(PsSlot* s) {
    ps_pump(s);
    size_t upto = 0;
    if (s->state != 0) upto = s->len;                       /* ended: everything, even a last line with no newline */
    else for (size_t i = s->len; i > 0; i--) if (s->buf[i - 1] == '\n') { upto = i; break; }
    if (upto == 0 && s->state == 0 && s->len >= PS_BUF_CAP) upto = ps_piece(s);   /* a line longer than the buffer: in pieces, or the program would wait for ever */
    if (upto == 0) return hua_text("");
    char* out = (char*)xmalloc(upto + 1);
    size_t o = 0;
    for (size_t i = 0; i < upto; i++) {
        if (s->buf[i] == '\r' && i + 1 < upto && s->buf[i + 1] == '\n') continue;
        out[o++] = s->buf[i];
    }
    out[o] = 0;
    HuaVal t = text_of_raw(out, o);
    xfree(out);
    ps_used_up(s, upto);
    return t;
}

static HuaVal proc_start_impl(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd, bool rw) {
    const char* ex = (exe.tag == HUA_TEXT && exe.as.t) ? exe.as.t : "";
    const char* wd = (cwd.tag == HUA_TEXT && cwd.as.t) ? cwd.as.t : "";
    int64_t n = (args.tag == HUA_LIST && args.as.l) ? args.as.l->len : 0;
    if (!ex[0]) return ps_no_start("could not start the program");
    for (int64_t i = 0; i < n; i++) if (args.as.l->items[i].tag != HUA_TEXT) return ps_no_start("could not start the program");
    if (proc_env_bad(cap)) return ps_no_start("bad environment name");
    int64_t owner = (cap.tag == HUA_CAP && cap.as.cap->fake_procs) ? cap.as.cap->fake_seq : 0;
    int slot = ps_free_slot(owner);
    if (slot < 0) return ps_no_start("16 programs are already running");
    PsSlot* s = g_ps[slot];
    memset(s, 0, sizeof(*s));
    s->owner = owner;
    if (!g_ps_atexit) { atexit(ps_cleanup); g_ps_atexit = true; }
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        SB key = {0};
        sb_str(&key, ex);
        for (int64_t i = 0; i < n; i++) {
            HuaVal a = args.as.l->items[i];
            sb_append(&key, " ", 1);
            sb_str(&key, a.as.t ? a.as.t : "");
        }
        HuaVal fkey = hua_text(key.buf ? key.buf : "");
        HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, fkey);
        xfree(key.buf);
        if (!opt.as.opt.has) return ps_no_start("no fake command matched");
        s->fakecode = (int)proc_fake_code(cap, fkey);
        HuaVal fvv = *opt.as.opt.inner;
        HuaVal t = (fvv.tag == HUA_BYTES) ? fvv : hua_to_text(fvv);
        const char* ftx = (t.tag == HUA_BYTES && t.as.y) ? (const char*)t.as.y->data : (t.tag == HUA_TEXT && t.as.t ? t.as.t : "");
        size_t fln = (t.tag == HUA_BYTES) ? (t.as.y ? (size_t)t.as.y->len : 0) : strlen(ftx);
        s->fake = true; s->rw = rw;
        s->fakeout = (char*)malloc(fln + 1);
        if (fln) memcpy(s->fakeout, ftx, fln);
        s->fakeout[fln] = 0;
        s->fakelen = fln; s->fakepos = 0;
        s->used = true; s->gen = ++g_ps_gen; s->state = 0;
        return hua_int((s->gen << PS_ID_BITS) | (slot + 1));
    }
#ifdef _WIN32
    wchar_t* wapp; wchar_t* wcl;
    const char* no_line = proc_win_line(ex, args, &wapp, &wcl);
    if (no_line) {
        static char why[200];
        if (strcmp(no_line, "is not found") == 0) return ps_no_start("could not start the program");
        snprintf(why, sizeof why, "it %s", no_line);
        return ps_no_start(why);
    }
    wchar_t* wcwd = wd[0] ? proc_wide(wd) : NULL;
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa); sa.lpSecurityDescriptor = NULL; sa.bInheritHandle = TRUE;
    HANDLE rd = NULL, wr = NULL, in_rd = NULL, in_wr = NULL;
    if (!proc_wait_pipe(&rd, &wr, &sa)) { xfree(wapp); xfree(wcl); xfree(wcwd); return ps_no_start("could not start the program"); }
    if (rw) {   /* the program's input: a pipe whose write end stays with us */
        if (!CreatePipe(&in_rd, &in_wr, &sa, 65536)) { CloseHandle(rd); CloseHandle(wr); xfree(wapp); xfree(wcl); xfree(wcwd); return ps_no_start("could not start the program"); }
        SetHandleInformation(in_wr, HANDLE_FLAG_INHERIT, 0);
    }
    HANDLE nul = rw ? INVALID_HANDLE_VALUE : CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = rw ? in_rd : ((nul != INVALID_HANDLE_VALUE) ? nul : NULL);
    si.hStdOutput = wr; si.hStdError = wr;
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    wchar_t* wenv = proc_env_block(cap);
    BOOL ok = CreateProcessW(wapp, wcl, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | (wenv ? CREATE_UNICODE_ENVIRONMENT : 0), wenv, wcwd, &si, &pi);
    xfree(wapp); xfree(wcl); xfree(wcwd); xfree(wenv);
    CloseHandle(wr);
    if (rw) CloseHandle(in_rd);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) { CloseHandle(rd); if (rw) CloseHandle(in_wr); return ps_no_start("could not start the program"); }
    HANDLE job = proc_job_for(pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    s->rd = rd; s->proc = pi.hProcess; s->job = job;
    if (rw) { s->wr_in = in_wr; s->rw = true; }
#else
    char* prog = proc_program(ex, wd);
    if (!prog) return ps_no_start("could not start the program");
    proc_watch();
    char** av = (char**)xmalloc(sizeof(char*) * (size_t)(n + 2));
    av[0] = prog;
    for (int64_t i = 0; i < n; i++) av[i + 1] = args.as.l->items[i].as.t;
    av[n + 1] = NULL;
    int pfd[2], efd[2], ifd[2] = { -1, -1 };
    if (pipe(pfd) != 0) { xfree(av); xfree(prog); return ps_no_start("could not start the program"); }
    if (pipe(efd) != 0) { close(pfd[0]); close(pfd[1]); xfree(av); xfree(prog); return ps_no_start("could not start the program"); }
    if (rw && pipe(ifd) != 0) { close(pfd[0]); close(pfd[1]); close(efd[0]); close(efd[1]); xfree(av); xfree(prog); return ps_no_start("could not start the program"); }
    fcntl(efd[1], F_SETFD, FD_CLOEXEC);
    if (rw) { signal(SIGPIPE, SIG_IGN); fcntl(ifd[1], F_SETFD, FD_CLOEXEC); }
    char** envp = proc_envp(cap);
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); close(efd[0]); close(efd[1]); if (rw) { close(ifd[0]); close(ifd[1]); } xfree(av); xfree(prog); proc_envp_free(envp); return ps_no_start("could not start the program"); }
    if (pid == 0) {
        setpgid(0, 0);
        pw_tell(getpid(), proc_born(0));
        if (rw) { dup2(ifd[0], 0); close(ifd[0]); close(ifd[1]); }
        else {
            int nul = open("/dev/null", O_RDONLY);
            if (nul >= 0) { dup2(nul, 0); if (nul > 2) close(nul); }
        }
        dup2(pfd[1], 1); dup2(pfd[1], 2);
        close(pfd[0]); close(pfd[1]); close(efd[0]);
        if (wd[0] && chdir(wd) != 0) { char c = 1; if (write(efd[1], &c, 1) < 0) {} _exit(127); }
        if (envp) environ = envp;
        execvp(prog, av);
        { char c = 1; if (write(efd[1], &c, 1) < 0) {} }
        _exit(127);
    }
    xfree(av); xfree(prog);
    proc_envp_free(envp);
    close(pfd[1]); close(efd[1]);
    if (rw) close(ifd[0]);
    char c;
    ssize_t er;
    do { er = read(efd[0], &c, 1); } while (er < 0 && errno == EINTR);
    close(efd[0]);
    if (er > 0) {   /* exec or chdir failed in the child */
        int st; while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
        pw_tell(-(int64_t)pid, 0);
        close(pfd[0]);
        if (rw) close(ifd[1]);
        return ps_no_start("could not start the program");
    }
    fcntl(pfd[0], F_SETFL, fcntl(pfd[0], F_GETFL) | O_NONBLOCK);
    fcntl(pfd[0], F_SETFD, FD_CLOEXEC);
    s->fd = pfd[0]; s->pid = pid;
    s->infd = -1;
    if (rw) { fcntl(ifd[1], F_SETFL, fcntl(ifd[1], F_GETFL) | O_NONBLOCK); s->infd = ifd[1]; s->rw = true; }
#endif
    s->used = true; s->gen = ++g_ps_gen; s->state = 0;
    return hua_int((s->gen << PS_ID_BITS) | (slot + 1));
}

HuaVal hua_proc_start(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd) { return proc_start_impl(cap, exe, args, cwd, false); }
HuaVal hua_proc_start_rw(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd) { return proc_start_impl(cap, exe, args, cwd, true); }

/* ---------------------------------------------------------------- proc: programs that outlive ours (start_detached / adopt)
   start_detached gives a token that names the process for good: its id and when it started (Linux: and which start of the system).
   adopt(token) -> Int? takes it up again, also from another program or after a restart of ours: Absent when it has ended or may not be
   controlled, never when it merely cannot be looked at (that is a fault, or a server would start a second one). */
#define AD_OPEN 64        /* adopted ids at once */
#define TOKEN_ROOM 96
typedef struct { int64_t owner; char* token; bool started, over; } FdRec;   /* what a proc.fake knows of its detached programs */
static FdRec* g_fd = NULL;
static int g_fd_len = 0, g_fd_cap = 0;

static FdRec* fd_rec(int64_t owner, const char* token, bool make) {
    for (int i = g_fd_len - 1; i >= 0; i--) if (g_fd[i].owner == owner && strcmp(g_fd[i].token, token) == 0) return &g_fd[i];
    if (!make) return NULL;
    if (g_fd_len == g_fd_cap) {   /* not xmalloc: it outlives the example that made it grow */
        int nc = g_fd_cap ? g_fd_cap * 2 : 16;
        FdRec* more = (FdRec*)realloc(g_fd, (size_t)nc * sizeof(FdRec));
        if (!more) hua_fault("R809", "out of memory");
        g_fd = more; g_fd_cap = nc;
    }
    char* t = (char*)malloc(strlen(token) + 1);
    if (!t) hua_fault("R809", "out of memory");
    strcpy(t, token);
    FdRec r = { owner, t, false, false };
    g_fd[g_fd_len] = r;
    return &g_fd[g_fd_len++];
}

#ifdef _WIN32
static int64_t proc_born_win(HANDLE h) {
    FILETIME made, ended, kernel, user;
    if (!GetProcessTimes(h, &made, &ended, &kernel, &user)) return 0;
    return ((int64_t)made.dwHighDateTime << 32) | made.dwLowDateTime;
}
static void token_write(char* out, int64_t pid, int64_t born) { snprintf(out, TOKEN_ROOM, "w:%lld:%lld", (long long)pid, (long long)born); }

/* The job that lets a later program end this one with all it started. A job is found by its name only while somebody holds it open, so
   the program itself is given a handle, which goes with it. No limits: nothing ends when a handle closes, and what it detaches leaves. */
static void detached_job_name(wchar_t* out, size_t room, DWORD pid, int64_t born) {
    swprintf(out, room, L"Global\\hua-detached-%lu-%lld", (unsigned long)pid, (long long)born);
}
static void detached_job(HANDLE proc, DWORD pid, int64_t born) {
    wchar_t name[80];
    detached_job_name(name, 80, pid, born);
    HANDLE job = CreateJobObjectW(NULL, name);
    if (!job) return;
    if (GetLastError() != ERROR_ALREADY_EXISTS) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jl;
        memset(&jl, 0, sizeof(jl));
        jl.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_BREAKAWAY_OK;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jl, sizeof(jl));
        HANDLE theirs;
        if (AssignProcessToJobObject(job, proc)) DuplicateHandle(GetCurrentProcess(), job, proc, &theirs, JOB_OBJECT_QUERY, FALSE, 0);
    }
    CloseHandle(job);
}
#else
static char g_boot[64];   /* Linux: which start of the system this is; "none" when it does not say (then nothing can be adopted) */
/* false: it could not be read now, for lack of a file handle */
static bool token_boot(void) {
    if (g_boot[0]) return true;
#ifdef __linux__
    int fd = open("/proc/sys/kernel/random/boot_id", O_RDONLY | O_CLOEXEC);
    if (fd < 0 && (errno == EMFILE || errno == ENFILE || errno == ENOMEM)) return false;
    char b[64];
    ssize_t got = fd < 0 ? 0 : read(fd, b, 36);
    if (fd >= 0) close(fd);
    for (ssize_t i = 0; i < got; i++) if (!hua_isxdigit_a((unsigned char)b[i]) && b[i] != '-') got = 0;
    if (got == 36) { memcpy(g_boot, b, 36); g_boot[36] = 0; }
    else strcpy(g_boot, "none");
#else
    strcpy(g_boot, "mac");   /* a start time is a date there, so a restart needs no name */
#endif
    return true;
}
static void token_write(char* out, int64_t pid, int64_t born) {
    snprintf(out, TOKEN_ROOM, "p:%lld:%lld:%s", (long long)pid, (long long)born, g_boot);
}

/* What tells the end of a process that is not our child: a pidfd or a kqueue. -1: the system has none; -2: no such process. */
static int ad_watch(pid_t pid) {
#ifdef __APPLE__
    int kq = kqueue();
    if (kq < 0) return -1;
    struct kevent ev;
    EV_SET(&ev, pid, EVFILT_PROC, EV_ADD, NOTE_EXIT, 0, NULL);
    if (kevent(kq, &ev, 1, NULL, 0, NULL) == 0) return kq;
    int why = errno;
    close(kq);
    return why == ESRCH ? -2 : -1;
#elif defined(__linux__)
#ifndef SYS_pidfd_open
#define SYS_pidfd_open 434
#endif
    int fd = (int)syscall(SYS_pidfd_open, pid, 0);
    if (fd >= 0) return fd;
    return errno == ESRCH ? -2 : -1;
#else
    (void)pid;
    return -1;
#endif
}
#endif

static int64_t rt_mono_ms(void);
/* Notices the end of a real adopted program: now (ms 0), within `ms`, or whenever it comes (-1). */
static void ad_look(PsSlot* s, int64_t ms) {
    if (s->fake || s->state != 0) return;
#ifdef _WIN32
    if (WaitForSingleObject(s->proc, ms < 0 ? INFINITE : (DWORD)ms) == WAIT_OBJECT_0) s->state = 1;
#else
    int64_t t0 = rt_mono_ms();
    for (;;) {
        int64_t left = ms < 0 ? 1000 : ms - (rt_mono_ms() - t0);
        if (left < 0) left = 0;
        if (s->fd >= 0) {
#ifdef __APPLE__
            struct kevent ev;
            struct timespec ts = { (time_t)(left / 1000), (long)(left % 1000) * 1000000 };
            if (kevent(s->fd, NULL, 0, &ev, 1, &ts) > 0) { s->state = 1; return; }
#else
            struct pollfd pf = { s->fd, POLLIN, 0 };
            if (poll(&pf, 1, (int)left) > 0) { s->state = 1; return; }
#endif
        } else {
            int64_t now = proc_born(s->pid);
            if (now != -1 && now != s->born) { s->state = 1; return; }
            if (left > 0) usleep(left < 50 ? (useconds_t)left * 1000 : 50000);
        }
        if (ms >= 0 && rt_mono_ms() - t0 >= ms) return;
    }
#endif
}

/* The program of `s` is over (1 ended, 2 killed by us) for every id of ours; a fake one cannot be adopted again, as a real one. */
static void ad_over(PsSlot* s, int state) {
    if (s->fake) fd_rec(s->owner, s->token, true)->over = true;
    for (int i = 0; i < g_ps_cap; i++) {   /* every id of ours for the same program */
        PsSlot* o = g_ps[i];
        if (!o->used || !o->adopted || o->owner != s->owner || (o != s && o->state != 0)) continue;
#ifdef _WIN32
        bool same = s->fake ? strcmp(o->token, s->token) == 0 : o->born == s->born && GetProcessId(o->proc) == GetProcessId(s->proc);
#else
        bool same = s->fake ? strcmp(o->token, s->token) == 0 : o->born == s->born && o->pid == s->pid;
#endif
        if (same) o->state = state;
    }
}

/* Ends an adopted program and what it started: its job on Windows (the one process when it has none), elsewhere its process group. */
static void ad_kill(PsSlot* s) {
    ad_look(s, 0);
    if (s->state != 0) return;
    if (!s->fake) {
#ifdef _WIN32
        BOOL sent = s->job && TerminateJobObject(s->job, 1);
        if (!sent) sent = TerminateProcess(s->proc, 1);
        ad_look(s, sent ? 2000 : 0);
#else
        pid_t group = getpgid(s->pid);
        if (group > 1) kill(-group, SIGKILL);
        bool sent = kill(s->pid, SIGKILL) == 0 || errno == ESRCH;
        ad_look(s, sent ? 2000 : 0);
#endif
        if (!sent) return;   /* not ours to end any more: it is still "running", or was found "ended" */
    }
    ad_over(s, 2);
}

static bool ad_full(int64_t owner) {
    int open = 0;
    for (int i = 0; i < g_ps_cap; i++) if (g_ps[i]->used && g_ps[i]->adopted && g_ps[i]->owner == owner) open++;
    return open >= AD_OPEN;
}

/* A new id for an adopted program; *s is filled in by the caller. NULL when there is no room (the caller lets go of what it holds and faults). */
static PsSlot* ad_slot(int64_t owner, HuaVal* id) {
    int slot = ad_full(owner) ? -1 : ps_slot();
    if (slot < 0) return NULL;
    PsSlot* s = g_ps[slot];
    memset(s, 0, sizeof(*s));
    if (!g_ps_atexit) { atexit(ps_cleanup); g_ps_atexit = true; }
    s->used = s->adopted = true;
    s->owner = owner;
    s->gen = ++g_ps_gen;
#ifndef _WIN32
    s->fd = s->infd = -1;
#endif
    *id = hua_hold(hua_int((s->gen << PS_ID_BITS) | (slot + 1)));
    return s;
}
static void ad_no_room(int64_t owner) { hua_fault("R809", ad_full(owner) ? "proc: more than 64 adopted programs" : "out of memory"); }
static void ad_unknown(void) { hua_fault("R809", "proc: cannot tell whether the program runs (the system has no file handle or memory left)"); }

HuaVal hua_proc_adopt(HuaVal cap, HuaVal token) {
    const char* t = (token.tag == HUA_TEXT && token.as.t) ? token.as.t : "";
    HuaVal id;
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        int64_t owner = cap.as.cap->fake_seq;
        FdRec* r = fd_rec(owner, t, false);
        if (r && r->over) return hua_absent();
        if (!r || !r->started) {
            SB key = {0};
            sb_str(&key, "adopt:");
            sb_str(&key, t);
            HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, hua_text(key.buf));
            xfree(key.buf);
            if (!opt.as.opt.has) return hua_absent();
        }
        char* mine = (char*)malloc(strlen(t) + 1);
        PsSlot* s = mine ? ad_slot(owner, &id) : NULL;
        if (!s) { free(mine); ad_no_room(owner); }
        strcpy(mine, t);
        s->fake = true;
        s->token = mine;
        return id;
    }
    /* only the exact text token_write makes is a token */
    long long pid = 0, born = 0;
    char again[TOKEN_ROOM];
#ifdef _WIN32
    if (sscanf(t, "w:%10lld:%19lld", &pid, &born) != 2 || pid <= 0 || pid > 0xffffffffLL || born <= 0) return hua_absent();
    token_write(again, pid, born);
    if (strcmp(again, t) != 0) return hua_absent();
    HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
    if (!h) {
        DWORD why = GetLastError();
        if (why != ERROR_INVALID_PARAMETER && why != ERROR_ACCESS_DENIED) ad_unknown();
        return hua_absent();
    }
    if (proc_born_win(h) != born || WaitForSingleObject(h, 0) == WAIT_OBJECT_0) { CloseHandle(h); return hua_absent(); }
    wchar_t name[80];
    detached_job_name(name, 80, (DWORD)pid, born);
    HANDLE job = OpenJobObjectW(JOB_OBJECT_TERMINATE | JOB_OBJECT_QUERY, FALSE, name);
    BOOL in = FALSE;
    if (job && (!IsProcessInJob(h, job, &in) || !in)) { CloseHandle(job); job = NULL; }
    PsSlot* s = ad_slot(0, &id);
    if (!s) { CloseHandle(h); if (job) CloseHandle(job); ad_no_room(0); }
    s->proc = h; s->job = job;
#else
    if (sscanf(t, "p:%10lld:%19lld:", &pid, &born) != 2 || pid <= 1 || pid > 0x7fffffffLL || born <= 0) return hua_absent();
    if (!token_boot()) ad_unknown();
    if (strcmp(g_boot, "none") == 0) return hua_absent();
    token_write(again, pid, born);
    if (strcmp(again, t) != 0) return hua_absent();
    int fd = ad_watch((pid_t)pid);   /* first the watch, then which process it is: from here on the id cannot pass to another unseen */
    if (fd == -2) return hua_absent();
    int64_t now = proc_born((pid_t)pid);
    if (now != born || kill((pid_t)pid, 0) != 0) {
        if (fd >= 0) close(fd);
        if (now == -1) ad_unknown();
        return hua_absent();
    }
    PsSlot* s = ad_slot(0, &id);
    if (!s) { if (fd >= 0) close(fd); ad_no_room(0); }
    s->fd = fd; s->pid = (pid_t)pid;
#endif
    s->born = born;
    return id;
}

/* proc.start_detached(program, [args], cwd): a program that keeps running after this one ends. No pipes: its input and
   output go nowhere. Gives the token that adopt takes. Windows: its own process group, no console, and a job of its own that ends nothing
   (a job another tool put THIS program in still applies, unless that job allows breaking away; run_args and start's do). Elsewhere: its own
   session, forked twice so it is never a zombie of ours. UNTESTED-MAC. */
/* runner.open_default(target): a web or mail address, or a file or folder that is there, opened with the program the system uses for it.
   It never waits for that program. Anything else is refused, so a command line is not run as if it were a file. */
static bool open_is_address(const char* t) {
    return !strncmp(t, "http://", 7) || !strncmp(t, "https://", 8) || !strncmp(t, "mailto:", 7);
}
#ifdef _WIN32
/* Is there a program for this file? Asked before opening: for a type nothing handles Windows puts up a "how do you want to open this"
   box and the call waits for it, whatever the no-box flag says. */
static bool open_has_program(const wchar_t* w) {
    DWORD at = GetFileAttributesW(w);
    if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY)) return true;
    const wchar_t* dot = NULL;
    for (const wchar_t* q = w; *q; q++) { if (*q == L'\\') dot = NULL; else if (*q == L'.') dot = q; }
    if (!dot) return false;
    if (!_wcsicmp(dot, L".lnk") || !_wcsicmp(dot, L".url")) return true;
    wchar_t out[1024];
    DWORD n = 1024;
    if (AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_COMMAND, dot, NULL, out, &n) == S_OK) return true;
    n = 1024;
    return AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_APPID, dot, NULL, out, &n) == S_OK;
}
#endif
HuaVal hua_proc_open_default(HuaVal cap, HuaVal target) {
    NEED_TEXT(target);
    const char* t = (target.tag == HUA_TEXT && target.as.t) ? target.as.t : "";
    if (!t[0]) return hua_fail(hua_text("open: nothing named"));
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        SB key = {0};
        sb_str(&key, "open_default ");
        sb_str(&key, t);
        HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, hua_text(key.buf));
        xfree(key.buf);
        return opt.as.opt.has ? hua_pass(hua_nothing()) : hua_fail(hua_text("open: could not open it"));
    }
    if (proc_env_bad(cap)) return hua_fail(hua_text("proc: bad environment (an empty name, `=` in a name, or a NUL)"));
    bool address = open_is_address(t);
    if (!address) {
#ifdef _WIN32
        if (win_bad_name(t)) return hua_fail(hua_text("open: not a file name on Windows"));
#endif
        if (!fs_path_exists(t)) return hua_fail(hua_text("open: no such file or folder (a web address starts with http:// or https://)"));
    }
#ifdef _WIN32
    wchar_t* w = address ? proc_wide(t) : path_wide(t);
    if (!address) for (wchar_t* q = w; *q; q++) if (*q == L'/') *q = L'\\';
    if (!address && !open_has_program(w)) { xfree(w); return hua_fail(hua_text("open: the system has no program that opens it")); }
    HRESULT com = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SHELLEXECUTEINFOW info;
    memset(&info, 0, sizeof(info));
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;   /* no "choose a program" box: the failure comes back instead */
    info.lpFile = w;
    info.nShow = SW_SHOWNORMAL;
    BOOL ok = ShellExecuteExW(&info);
    if (SUCCEEDED(com)) CoUninitialize();
    xfree(w);
    return ok ? hua_pass(hua_nothing()) : hua_fail(hua_text("open: the system has no program that opens it"));
#else
#ifdef __APPLE__
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    char* arg = (char*)xmalloc(strlen(t) + 3);
    sprintf(arg, "%s%s", t[0] == '-' ? "./" : "", t);   /* never read as an option */
    int efd[2];
    if (pipe(efd) != 0) { xfree(arg); return hua_fail(hua_text("open: could not start the opener")); }
    fcntl(efd[1], F_SETFD, FD_CLOEXEC);
    char** envp = proc_envp(cap);
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        close(efd[0]);
        setsid();
        if (fork() != 0) _exit(0);   /* the opener belongs to init: nothing to wait for, no zombie */
        int none = open("/dev/null", O_RDWR);
        if (none >= 0) { dup2(none, 0); dup2(none, 1); dup2(none, 2); if (none > 2) close(none); }
        extern char** environ;
        if (envp) environ = envp;
        execlp(opener, opener, arg, (char*)NULL);
        char no = 1;
        if (write(efd[1], &no, 1) != 1) _exit(126);
        _exit(127);
    }
    close(efd[1]);
    char no = 0;
    ssize_t got = -1;
    if (pid > 0) {
        waitpid(pid, NULL, 0);
        do got = read(efd[0], &no, 1); while (got < 0 && errno == EINTR);
    }
    close(efd[0]);
    xfree(arg);
    if (pid < 0 || got != 0) return hua_fail(hua_text("open: no program that opens files is installed"));
    return hua_pass(hua_nothing());
#endif
}

HuaVal hua_proc_start_detached(HuaVal cap, HuaVal exe, HuaVal args, HuaVal cwd) {
    const char* ex = (exe.tag == HUA_TEXT && exe.as.t) ? exe.as.t : "";
    const char* wd = (cwd.tag == HUA_TEXT && cwd.as.t) ? cwd.as.t : "";
    int64_t n = (args.tag == HUA_LIST && args.as.l) ? args.as.l->len : 0;
    char token[TOKEN_ROOM];
    if (!ex[0]) return hua_fail(hua_text("proc: no program named"));
    for (int64_t i = 0; i < n; i++)
        if (args.as.l->items[i].tag != HUA_TEXT) return hua_fail(hua_text("proc: every argument must be Text"));
    if (proc_env_bad(cap)) return hua_fail(hua_text("proc: bad environment (an empty name, `=` in a name, or a NUL)"));
    if (cap.tag == HUA_CAP && cap.as.cap->fake_procs) {
        SB key = {0};
        sb_str(&key, ex);
        for (int64_t i = 0; i < n; i++) {
            HuaVal a = args.as.l->items[i];
            sb_append(&key, " ", 1);
            sb_str(&key, a.as.t ? a.as.t : "");
        }
        HuaVal fkey = hua_text(key.buf ? key.buf : "");
        HuaVal opt = hua_map_get(*cap.as.cap->fake_procs, fkey);
        xfree(key.buf);
        if (!opt.as.opt.has) return hua_fail(hua_text("proc: could not start the program"));
        int64_t owner = cap.as.cap->fake_seq, nth = 1;
        for (int i = 0; i < g_fd_len; i++) if (g_fd[i].owner == owner && g_fd[i].started) nth++;
        snprintf(token, sizeof token, "fake:%lld", (long long)nth);
        fd_rec(owner, token, true)->started = true;
        return hua_pass(hua_text(token));
    }
    bool started = false;
#ifdef _WIN32
    wchar_t* wapp; wchar_t* wcl;
    const char* no_line = proc_win_line(ex, args, &wapp, &wcl);
    if (no_line) return proc_no_start(ex, no_line);
    wchar_t* wcwd = wd[0] ? proc_wide(wd) : NULL;
    wchar_t* wenv = proc_env_block(cap);
    STARTUPINFOW si;
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof(pi));
    DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_SUSPENDED | (wenv ? CREATE_UNICODE_ENVIRONMENT : 0);
    BOOL ok = CreateProcessW(wapp, wcl, NULL, NULL, FALSE, flags | CREATE_BREAKAWAY_FROM_JOB, wenv, wcwd, &si, &pi);
    if (!ok && GetLastError() == ERROR_ACCESS_DENIED) ok = CreateProcessW(wapp, wcl, NULL, NULL, FALSE, flags, wenv, wcwd, &si, &pi);
    xfree(wapp); xfree(wcl); xfree(wcwd); xfree(wenv);
    if (ok) {
        int64_t born = proc_born_win(pi.hProcess);
        detached_job(pi.hProcess, pi.dwProcessId, born);
        ResumeThread(pi.hThread);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        token_write(token, (int64_t)pi.dwProcessId, born);
        started = true;
    }
#else
    if (!token_boot()) return hua_fail(hua_text("proc: could not start the program"));   /* no file handle left */
    char* prog = proc_program(ex, wd);
    if (!prog) return proc_no_start(ex, "cannot be looked up: the current folder is gone");
    char** av = (char**)xmalloc(sizeof(char*) * (size_t)(n + 2));
    av[0] = prog;
    for (int64_t i = 0; i < n; i++) av[i + 1] = args.as.l->items[i].as.t;
    av[n + 1] = NULL;
    int efd[2];
    if (pipe(efd) != 0) { xfree(av); xfree(prog); return hua_fail(hua_text("proc: could not start the program")); }
    fcntl(efd[1], F_SETFD, FD_CLOEXEC);
    if (efd[1] < 3) { int up = fcntl(efd[1], F_DUPFD_CLOEXEC, 3); if (up >= 0) { close(efd[1]); efd[1] = up; } }   /* the child fills 0 to 2 */
    char** envp = proc_envp(cap);
    PwMsg who = { 0, 0 };   /* the program says which process it is; a second message, with id 0, says that it could not be started */
    const PwMsg no = { 0, 0 };
    fflush(stdout);
    pid_t pid = fork();
    if (pid == 0) {
        close(efd[0]);
        setsid();
        pid_t two = fork();
        if (two != 0) { if (two < 0 && write(efd[1], &no, sizeof no) < 0) {} _exit(0); }
        who.pid = getpid();
        who.born = proc_born(0);
        if (who.born < 0) { if (write(efd[1], &no, sizeof no) < 0) {} _exit(127); }
        if (write(efd[1], &who, sizeof who) < 0) {}
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
        if (wd[0] && chdir(wd) != 0) { if (write(efd[1], &no, sizeof no) < 0) {} _exit(127); }
        if (envp) environ = envp;
        execvp(prog, av);
        if (write(efd[1], &no, sizeof no) < 0) {}
        _exit(127);
    }
    xfree(av); xfree(prog);
    proc_envp_free(envp);
    close(efd[1]);
    if (pid > 0) {
        PwMsg m;
        ssize_t er;
        for (;;) {
            er = read(efd[0], &m, sizeof m);
            if (er < 0 && errno == EINTR) continue;
            if (er != (ssize_t)sizeof m) break;
            started = m.pid > 0;
            if (!started) break;
            who = m;
        }
        if (started) token_write(token, who.pid, who.born);
        int st;
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    }
    close(efd[0]);
#endif
    if (!started) return hua_fail(hua_text("proc: could not start the program"));
    return hua_pass(hua_text(token));
}

HuaVal hua_proc_poll(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (!s || s->adopted) return hua_text("");
    if (s->fake) {
        if (s->state != 0) return hua_text("");
        if (!s->rw || s->in_closed) { s->state = 1; s->code = s->fakecode; }
        HuaVal rest = text_of_raw(s->fakeout ? s->fakeout + s->fakepos : "", s->fakeout ? s->fakelen - s->fakepos : 0);
        s->fakepos = s->fakelen;
        return rest;
    }
    return ps_take(s);
}

/* Wait a moment (at most about 100 ms) for the program to write or end, so a blocking read does not spin.
   UNTESTED-MAC (poll on the pipe, same as Linux). */
static void ps_wait_data(PsSlot* s) {
#ifdef _WIN32
    (void)s;
    Sleep(5);
#else
    struct pollfd pf;
    if (s->fd < 0) { usleep(2000); return; }   /* it closed its output and still runs */
    pf.fd = s->fd; pf.events = POLLIN; pf.revents = 0;
    int pr = poll(&pf, 1, 100);
    if (pr > 0 && (pf.revents & (POLLHUP | POLLERR)) && !(pf.revents & POLLIN)) usleep(2000);   /* closed, not reaped yet */
#endif
}

/* proc.read_line(id) -> Text?: waits until the program has written a whole line (the line without its "\n" or "\r\n"), or ended:
   then the last line that had no newline, and after that Absent for good. An unknown or closed id is Absent. A line longer than
   8 MB is given in 8 MB pieces. On a fake, the lines of its answer one at a time. */
HuaVal hua_proc_read_line(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (!s || s->adopted) return hua_absent();
    if (s->fake) {
        if (s->fakepos >= s->fakelen) { if (s->state == 0 && (!s->rw || s->in_closed)) { s->state = 1; s->code = s->fakecode; } return hua_absent(); }
        const char* st = s->fakeout + s->fakepos;
        size_t left = s->fakelen - s->fakepos;
        const char* nl = (const char*)memchr(st, '\n', left);
        size_t ln = nl ? (size_t)(nl - st) : left;
        s->fakepos += nl ? ln + 1 : ln;
        if (ln > 0 && st[ln - 1] == '\r') ln--;
        return hua_hold(text_of_raw(st, ln));
    }
    for (;;) {
        ps_pump(s);
        char* nl = s->len ? (char*)memchr(s->buf, '\n', s->len) : NULL;
        size_t ln = 0, used = 0;
        if (nl) { ln = (size_t)(nl - s->buf); used = ln + 1; }
        else if (s->state != 0) { ln = s->len; used = s->len; }
        else if (s->len >= PS_BUF_CAP) { ln = ps_piece(s); used = ln; }
        else { ps_wait_data(s); continue; }
        if (used == 0) return hua_absent();
        size_t tl = ln;
        if (tl > 0 && s->buf[tl - 1] == '\r' && nl) tl--;
        HuaVal t = text_of_raw(s->buf, tl);
        ps_used_up(s, used);
        return hua_hold(t);
    }
}

/* proc.wait(id) -> Int?: waits for the program to end and gives its exit code; Absent for an unknown id, a program that was
   killed and an adopted one (waited for all the same). Output nobody has read yet stays for read_line (up to 8 MB; beyond that it is dropped so the program never blocks). */
HuaVal hua_proc_wait(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (!s) return hua_absent();
    if (s->adopted) {
        if (s->fake) { if (s->state == 0) ad_over(s, 1); }
        else ad_look(s, -1);
        return hua_absent();
    }
    if (s->fake) {
        if (s->state == 0) { s->state = 1; s->code = s->fakecode; }
        return hua_hold(hua_int(s->state == 1 ? s->code : 0));
    }
    for (;;) {
        ps_pump(s);
        if (s->len >= PS_BUF_CAP) { s->len = 0; if (s->buf) s->buf[0] = 0; }
        if (s->state != 0) break;
        ps_wait_data(s);
    }
    if (s->state == 2) return hua_absent();
    return hua_hold(hua_int(s->code));
}

HuaVal hua_proc_state(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (!s) {
        char out[240];
        snprintf(out, sizeof(out), "failed:%s", (id.tag == HUA_INT && id.as.i == 0) ? g_ps_why : "no such process");
        return hua_text(out);
    }
    ps_pump(s);
    if (s->state == 0) return hua_text("running");
    if (s->state == 2) return hua_text("killed");
    if (s->adopted) return hua_text("ended");
    char out[40];
    snprintf(out, sizeof(out), "done:%d", s->code);
    return hua_text(out);
}

HuaVal hua_proc_kill(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (s && s->adopted) ad_kill(s);
    else if (s) { ps_pump(s); ps_stop(s); }
    return hua_nothing();
}

HuaVal hua_proc_close(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (s) ps_release(s);
    return hua_nothing();
}

/* ---------------------------------------------------------------- small time helpers for the blocking calls below */
static int64_t rt_mono_ms(void) {
#ifdef _WIN32
    return (int64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + (int64_t)(ts.tv_nsec / 1000000);
#endif
}

static void rt_sleep_ms(int ms) {
    if (ms <= 0) return;
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    usleep((useconds_t)ms * 1000u);
#endif
}

/* ---------------------------------------------------------------- proc: two-way pipes (start_rw / write / close_input)
   start_rw gives the program a pipe for its standard input. write puts bytes into it (draining the program's output while it
   waits, so neither side can block the other); close_input ends the program's input. On a fake the canned answer comes first and
   everything written is echoed after it. */
static void proc_data_of(HuaVal v, const char** p, size_t* n) {
    if (v.tag == HUA_BYTES && v.as.y) { *p = (const char*)v.as.y->data; *n = (size_t)v.as.y->len; return; }
    *p = (v.tag == HUA_TEXT && v.as.t) ? v.as.t : "";
    *n = strlen(*p);
}

HuaVal hua_proc_write(HuaVal cap, HuaVal id, HuaVal data) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (!s) return hua_fail(hua_text("proc: no such process"));
    if (s->adopted) return hua_fail(hua_text("proc: an adopted program has no pipes"));
    if (!s->rw) return hua_fail(hua_text("proc: the program was started with start, not start_rw: it has no input to write to"));
    if (s->in_closed) return hua_fail(hua_text("proc: the input is already closed"));
    const char* p; size_t n;
    proc_data_of(data, &p, &n);
    if (s->fake) {
        char* nb = (char*)realloc(s->fakeout, s->fakelen + n + 1);
        if (!nb) hua_fault("R809", "out of memory");
        s->fakeout = nb;
        if (n) memcpy(s->fakeout + s->fakelen, p, n);
        s->fakelen += n;
        s->fakeout[s->fakelen] = 0;
        return hua_pass(hua_nothing());
    }
    size_t off = 0;
    int64_t idle = rt_mono_ms();
    if (n > 0 && s->state != 0) return hua_fail(hua_text("proc: the program closed its input or ended"));   /* its input went with it */
#ifdef _WIN32
    while (off < n) {
        ps_pump(s);
        if (s->state != 0) return hua_fail(hua_text("proc: the program closed its input or ended"));
        DWORD chunk = (DWORD)((n - off) < 4096 ? (n - off) : 4096), w = 0;
        if (!WriteFile(s->wr_in, p + off, chunk, &w, NULL)) return hua_fail(hua_text("proc: the program closed its input or ended"));
        off += w;
    }
#else
    while (off < n) {
        ssize_t w = write(s->infd, p + off, n - off);
        if (w > 0) { off += (size_t)w; idle = rt_mono_ms(); continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            ps_pump(s);   /* take the program's output so it can go on reading ours */
            if (s->state != 0) return hua_fail(hua_text("proc: the program closed its input or ended"));
            if (rt_mono_ms() - idle > 30000) return hua_fail(hua_text("proc: the program does not read its input (waited 30 s)"));
            struct pollfd pf;
            pf.fd = s->infd; pf.events = POLLOUT; pf.revents = 0;
            poll(&pf, 1, 20);
            continue;
        }
        return hua_fail(hua_text("proc: the program closed its input or ended"));
    }
#endif
    (void)idle;
    return hua_pass(hua_nothing());
}

HuaVal hua_proc_close_input(HuaVal cap, HuaVal id) {
    (void)cap;
    PsSlot* s = ps_get(id);
    if (!s || !s->rw || s->in_closed) return hua_nothing();
    s->in_closed = true;
    if (s->fake) return hua_nothing();
#ifdef _WIN32
    if (s->wr_in) { CloseHandle(s->wr_in); s->wr_in = NULL; }
#else
    if (s->infd >= 0) { close(s->infd); s->infd = -1; }
#endif
    return hua_nothing();
}

/* ---------------------------------------------------------------- signals (sys.signals, signal.fake())
   A stop request (SIGINT, SIGTERM; Ctrl-C, Ctrl-Break, window close on Windows) only sets a flag; the program polls
   requested() or waits with wait(ms). Handlers are installed when a program evaluates `sys.signals`, never before. A second
   request while one is pending restores the default action and ends the program, so a stuck program can still be killed.
   A fake has its own flag; trigger(name) sets it (on the real one it is the program asking itself). */
static volatile sig_atomic_t g_sig_which = 0;   /* 0 none, 1 SIGINT, 2 SIGTERM, 3 CTRL_C, 4 CTRL_BREAK, 5 CLOSE, 6 STOP (from trigger) */
static bool g_sig_installed = false;
static const char* const g_sig_names[] = { "", "SIGINT", "SIGTERM", "CTRL_C", "CTRL_BREAK", "CLOSE", "STOP" };

/* What wakes the event loop from outside the program's own thread: a stop request. Made when a loop first watches one. */
#ifdef _WIN32
static HANDLE g_ev_wake = NULL;
static void ev_wake(void) { if (g_ev_wake) SetEvent(g_ev_wake); }
static BOOL WINAPI sig_ctrl(DWORD t) {
    if (t == CTRL_CLOSE_EVENT || t == CTRL_LOGOFF_EVENT || t == CTRL_SHUTDOWN_EVENT) {
        if (!g_sig_which) g_sig_which = 5;
        ev_wake();
        Sleep(4000);   /* the system ends the program when this returns: give it time to finish its work */
        return TRUE;
    }
    if (g_sig_which) return FALSE;   /* second request: the default action ends the program */
    g_sig_which = (t == CTRL_BREAK_EVENT) ? 4 : 3;
    ev_wake();
    return TRUE;
}
#else
static int g_ev_wake[2] = { -1, -1 };
static void ev_wake(void) {   /* also called in a signal handler: write only */
    int keep = errno;
    char c = 1;
    if (g_ev_wake[1] >= 0 && write(g_ev_wake[1], &c, 1) < 0) {}   /* full: it will wake anyway */
    errno = keep;
}
static void sig_handler(int sig) {
    if (g_sig_which) { signal(sig, SIG_DFL); raise(sig); return; }
    g_sig_which = (sig == SIGINT) ? 1 : 2;
    ev_wake();
}
#endif

static void ev_wake_make(void) {   /* before the first thread or signal that may use it */
#ifdef _WIN32
    if (!g_ev_wake) g_ev_wake = CreateEventW(NULL, FALSE, FALSE, NULL);
#else
    int fd[2];
    if (g_ev_wake[0] < 0 && pipe(fd) == 0) {
        for (int i = 0; i < 2; i++) { fcntl(fd[i], F_SETFD, FD_CLOEXEC); fcntl(fd[i], F_SETFL, fcntl(fd[i], F_GETFL) | O_NONBLOCK); }
        g_ev_wake[0] = fd[0];
        g_ev_wake[1] = fd[1];
    }
#endif
}

static void sig_install(void) {
    if (g_sig_installed) return;
    g_sig_installed = true;
#ifdef _WIN32
    SetConsoleCtrlHandler(sig_ctrl, TRUE);
#else
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
#endif
}

HuaVal hua_sys_signals(void) {
    sig_install();
    return make_cap(CAP_SIGNAL);
}

HuaVal hua_signal_fake(void) {
    HuaVal v = make_cap(CAP_SIGNAL);
    v.as.cap->is_fake = true;
    return v;
}

static int sig_get(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->is_fake) return cap.as.cap->sig_which;
    return (int)g_sig_which;
}

HuaVal hua_signal_requested(HuaVal cap) { return hua_bool(sig_get(cap) != 0); }

HuaVal hua_signal_reason(HuaVal cap) {
    int w = sig_get(cap);
    return hua_text(g_sig_names[(w >= 0 && w <= 6) ? w : 6]);
}

HuaVal hua_signal_wait(HuaVal cap, HuaVal ms) {
    int64_t t = (ms.tag == HUA_INT) ? ms.as.i : 0;
    int64_t t0 = rt_mono_ms();
    for (;;) {
        if (sig_get(cap) != 0) return hua_bool(true);
        if (cap.tag == HUA_CAP && cap.as.cap->is_fake) return hua_bool(false);   /* nothing outside can set it: do not really wait */
        if (t >= 0 && rt_mono_ms() - t0 >= t) return hua_bool(false);
        int64_t left = (t < 0) ? 20 : t - (rt_mono_ms() - t0);
        rt_sleep_ms((int)(left < 10 ? (left > 0 ? left : 1) : 10));
    }
}

HuaVal hua_signal_trigger(HuaVal cap, HuaVal name) {
    const char* nm = (name.tag == HUA_TEXT && name.as.t) ? name.as.t : "";
    int w = 6;
    for (int i = 1; i <= 5; i++) if (strcmp(nm, g_sig_names[i]) == 0) w = i;
    if (cap.tag == HUA_CAP && cap.as.cap->is_fake) { if (!cap.as.cap->sig_which) cap.as.cap->sig_which = w; }
    else if (!g_sig_which) g_sig_which = w;
    return hua_nothing();
}

/* ---------------------------------------------------------------- streaming file reads (files.open / read_chunk / read_line / close)
   A reader id works on one open file; memory use is the chunk or the line, never the file. Any number of readers at once. A fake opens a
   snapshot of the stored file. read_chunk(id, max) gives up to max bytes (exactly max unless the end came first; max is capped
   at 8 MB), Absent at the end. read_line(id) gives one line without its "\n" or "\r\n" (the last line even with no newline; a
   leading UTF-8 BOM is dropped; a line over 64 MB or with a NUL byte is fs.Failed). Ids carry a generation like proc ids. */
#define FR_BUF 65536
#define FR_ID_BITS 20   /* the slot part of an id: room for a million open readers, more than any system allows */
#define FR_LINE_CAP ((size_t)64 * 1024 * 1024)
typedef struct {
    bool used, at_start;
    int64_t gen;
    FILE* f;
    unsigned char* fdata; size_t flen, fpos;   /* a fake's snapshot, and the read position in it */
    unsigned char* buf; size_t bpos, blen;     /* read-ahead */
    char* path;
} FrSlot;
static FrSlot* g_fr = NULL;   /* grows as readers are opened; the system's own limit is the only one */
static int g_fr_cap = 0;
static int64_t g_fr_gen = 0;
static bool g_fr_atexit = false;

static FrSlot* fr_get(HuaVal id) {
    if (id.tag != HUA_INT || id.as.i <= 0) return NULL;
    int64_t slot = (id.as.i & ((1 << FR_ID_BITS) - 1)) - 1, gen = id.as.i >> FR_ID_BITS;
    if (slot < 0 || slot >= g_fr_cap) return NULL;
    FrSlot* s = &g_fr[slot];
    return (s->used && s->gen == gen) ? s : NULL;
}

static void fr_release(FrSlot* s) {
    if (!s->used) return;
    if (s->f) fclose(s->f);
    free(s->fdata); free(s->buf); free(s->path);
    memset(s, 0, sizeof(*s));
}

static void fr_cleanup(void) { for (int i = 0; i < g_fr_cap; i++) fr_release(&g_fr[i]); }

/* a free slot, growing the table when every one is in use; -1 when there is no memory for more */
static int fr_slot(void) {
    for (int i = 0; i < g_fr_cap; i++) if (!g_fr[i].used) return i;
    int cap = g_fr_cap ? g_fr_cap * 2 : 32;
    if (cap >= (1 << FR_ID_BITS)) return -1;
    FrSlot* more = (FrSlot*)realloc(g_fr, sizeof(FrSlot) * (size_t)cap);
    if (!more) return -1;
    memset(more + g_fr_cap, 0, sizeof(FrSlot) * (size_t)(cap - g_fr_cap));
#ifdef _WIN32
    if (cap > 256 && _getmaxstdio() < 8192) (void)_setmaxstdio(8192);   /* the C library stops at 512 streams unless told */
#endif
    int first = g_fr_cap;
    g_fr = more;
    g_fr_cap = cap;
    return first;
}

static HuaVal fr_failed(const char* path, const char* why) {
    HuaVal fv[2] = { hua_text(path ? path : ""), hua_text(why) };
    const char* fn[2] = { "path", "reason" };
    return hua_fail(hua_data("fs.Failed", 3, 2, fn, fv, NULL));
}

/* bytes the read-ahead holds after a refill: >0 some, 0 the end, -1 a read error */
static int64_t fr_fill(FrSlot* s) {
    if (s->bpos < s->blen) return (int64_t)(s->blen - s->bpos);
    s->bpos = s->blen = 0;
    if (s->f) {
        size_t got = fread(s->buf, 1, FR_BUF, s->f);
        if (got == 0 && ferror(s->f)) return -1;
        s->blen = got;
    } else {
        size_t left = s->flen - s->fpos;
        size_t got = left < FR_BUF ? left : FR_BUF;
        if (got) memcpy(s->buf, s->fdata + s->fpos, got);
        s->fpos += got;
        s->blen = got;
    }
    return (int64_t)s->blen;
}

HuaVal hua_cap_open(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    bool den = false;
    HuaVal full = (cap.tag == HUA_CAP && !cap_confined(cap)) ? cap_join(cap, path.as.t, &den) : path;
    if (den) return fs_denied(path);
    int slot = fr_slot();
    if (slot < 0) return fr_failed(path.as.t, "too many open files");
    FrSlot* s = &g_fr[slot];
    memset(s, 0, sizeof(*s));
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) {
        HuaVal r = ffs_read_bytes(cap.as.cap->fake_files, full.as.t, path);
        if (!r.as.res.ok) return r;
        HuaVal b = *r.as.res.val;
        s->flen = (b.tag == HUA_BYTES && b.as.y) ? (size_t)b.as.y->len : 0;
        s->fdata = (unsigned char*)malloc(s->flen + 1);
        if (!s->fdata) hua_fault("R809", "out of memory");
        if (s->flen) memcpy(s->fdata, b.as.y->data, s->flen);
    } else if (cap_confined(cap)) {
        HuaVal fail = hua_nothing();
        s->f = cf_reader(cap, path, &fail);
        if (!s->f) return fail;
    } else {
#ifndef _WIN32
        struct stat st0;
        if (stat(full.as.t, &st0) == 0 && S_ISDIR(st0.st_mode)) {
            HuaVal fv0[1] = { path };
            const char* fn0[1] = { "path" };
            return hua_fail(hua_data("fs.NotFound", 0, 1, fn0, fv0, NULL));
        }
#endif
        s->f = rt_fopen(full.as.t, "rb");
        if (!s->f) {
            HuaVal fv0[1] = { path };
            const char* fn0[1] = { "path" };
            return hua_fail(hua_data("fs.NotFound", 0, 1, fn0, fv0, NULL));
        }
    }
    s->buf = (unsigned char*)malloc(FR_BUF);
    if (!s->buf) hua_fault("R809", "out of memory");
    s->path = (char*)malloc(strlen(path.as.t) + 1);
    if (!s->path) hua_fault("R809", "out of memory");
    strcpy(s->path, path.as.t);
    s->used = true; s->at_start = true; s->gen = ++g_fr_gen;
    if (!g_fr_atexit) { atexit(fr_cleanup); g_fr_atexit = true; }
    return hua_pass(hua_int((s->gen << FR_ID_BITS) | (slot + 1)));
}

HuaVal hua_cap_read_at(HuaVal cap, HuaVal path, HuaVal offset, HuaVal max) {
    if (offset.as.i < 0 || max.as.i < 0) hua_fault("R814", "read_at: the offset and max cannot be negative");
    if (max.as.i > (int64_t)8 * 1024 * 1024) hua_fault("R814", "read_at: max is at most 8388608 bytes; read a longer stretch in parts");
    HuaVal opened = hua_cap_open(cap, path);
    if (opened.tag != HUA_RES || !opened.as.res.ok) return opened;
    HuaVal id = *opened.as.res.val;
    FrSlot* s = fr_get(id);
    if (!s) return fr_failed(path.as.t, "cannot read the file");
    uint64_t off = (uint64_t)offset.as.i, want = (uint64_t)max.as.i;
    bool ok = true;
    if (s->fdata) s->fpos = off < s->flen ? (size_t)off : s->flen;
#ifdef _WIN32
    else if (s->f) ok = _fseeki64(s->f, (long long)off, SEEK_SET) == 0;
#else
    else if (s->f) ok = fseeko(s->f, (off_t)off, SEEK_SET) == 0;
#endif
    SB sb = {0};
    sb_str(&sb, "");
    while (ok && (uint64_t)sb.len < want) {
        int64_t have = fr_fill(s);
        if (have < 0) ok = false;
        if (have <= 0) break;
        uint64_t left = want - sb.len;
        size_t take = (uint64_t)have < left ? (size_t)have : (size_t)left;
        sb_append(&sb, (const char*)s->buf + s->bpos, take);
        s->bpos += take;
    }
    (void)hua_cap_close_file(cap, id);
    HuaVal r = ok ? hua_pass(hua_bytes_n(sb.buf, sb.len)) : fs_failed(path, "cannot read the file");
    xfree(sb.buf);
    return r;
}

HuaVal hua_cap_read_chunk(HuaVal cap, HuaVal id, HuaVal max) {
    (void)cap;
    FrSlot* s = fr_get(id);
    if (!s) return fr_failed("", "no such open file");
    int64_t want = (max.tag == HUA_INT) ? max.as.i : 0;
    if (want < 1) return fr_failed(s->path, "the chunk size must be at least 1");
    if (want > (int64_t)8 * 1024 * 1024) want = (int64_t)8 * 1024 * 1024;
    s->at_start = false;
    unsigned char* out = (unsigned char*)malloc((size_t)want);
    if (!out) hua_fault("R809", "out of memory");
    size_t o = 0;
    while (o < (size_t)want) {
        int64_t have = fr_fill(s);
        if (have < 0) { free(out); return fr_failed(s->path, "cannot read the file"); }
        if (have == 0) break;
        size_t take = (size_t)have < (size_t)want - o ? (size_t)have : (size_t)want - o;
        memcpy(out + o, s->buf + s->bpos, take);
        s->bpos += take; o += take;
    }
    HuaVal r = o == 0 ? hua_pass(hua_absent()) : hua_pass(hua_hold(hua_bytes_n(out, o)));
    free(out);
    return r;
}

HuaVal hua_cap_read_line(HuaVal cap, HuaVal id) {
    (void)cap;
    FrSlot* s = fr_get(id);
    if (!s) return fr_failed("", "no such open file");
    SB sb = {0};
    bool got_any = false, ended_nl = false;
    for (;;) {
        int64_t have = fr_fill(s);
        if (have < 0) { xfree(sb.buf); return fr_failed(s->path, "cannot read the file"); }
        if (have == 0) break;
        got_any = true;
        unsigned char* st = s->buf + s->bpos;
        unsigned char* nl = (unsigned char*)memchr(st, '\n', (size_t)have);
        size_t take = nl ? (size_t)(nl - st) : (size_t)have;
        if (sb.len + take > FR_LINE_CAP) { xfree(sb.buf); return fr_failed(s->path, "a line is longer than 64 MB"); }
        sb_append(&sb, (const char*)st, take);
        s->bpos += take + (nl ? 1 : 0);
        if (nl) { ended_nl = true; break; }
    }
    (void)ended_nl;
    if (!got_any) { xfree(sb.buf); return hua_pass(hua_absent()); }
    const char* b = sb.buf ? sb.buf : "";
    size_t n = sb.len;
    if (s->at_start && n >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB && (unsigned char)b[2] == 0xBF) { b += 3; n -= 3; }
    s->at_start = false;
    if (n > 0 && b[n - 1] == '\r') n--;
    if (n && memchr(b, 0, n)) { xfree(sb.buf); return fr_failed(s->path, "the line contains a NUL byte"); }
    if (!u8_all(b, n)) { xfree(sb.buf); return fr_failed(s->path, "the line is not valid UTF-8 text"); }
    HuaVal t = hua_text_n(b, n);
    xfree(sb.buf);
    return hua_pass(hua_hold(t));
}

HuaVal hua_cap_close_file(HuaVal cap, HuaVal id) {
    (void)cap;
    FrSlot* s = fr_get(id);
    if (s) fr_release(s);
    return hua_nothing();
}

/* ---------------------------------------------------------------- sockets (sys.net, net.fake())
   See design/NET-DESIGN.md. Handles are Int ids (generation << 8 | slot + 1), 128 slots. Real code: POSIX sockets or Winsock2
   behind the ns_* helpers (every socket non-blocking; every wait is a poll with a deadline). The fake is an in-memory network
   private to one fake capability (`world`). Times: ms, 0 = do not wait, -1 = wait without limit (connect: 0 or less = no limit).
   UNTESTED-MAC (Darwin: SO_NOSIGPIPE). */
#ifdef _WIN32
typedef SOCKET ns_sock;
typedef WSAPOLLFD ns_pollfd;
#define NS_INVALID INVALID_SOCKET
#define NS_E_INTR WSAEINTR
#define NS_E_AGAIN WSAEWOULDBLOCK
#define NS_E_INPROGRESS WSAEWOULDBLOCK
#define NS_E_REFUSED WSAECONNREFUSED
#define NS_E_RESET WSAECONNRESET
#define NS_E_ABORTED WSAECONNABORTED
#define NS_E_PIPE WSAESHUTDOWN
#define NS_E_TIMEDOUT WSAETIMEDOUT
#define NS_E_ADDRINUSE WSAEADDRINUSE
#define NS_E_NETUNREACH WSAENETUNREACH
#define NS_E_HOSTUNREACH WSAEHOSTUNREACH
#define NS_E_MSGSIZE WSAEMSGSIZE
static int ns_err(void) { return WSAGetLastError(); }
static void ns_closesock(ns_sock s) { closesocket(s); }
static int ns_poll(ns_pollfd* f, int n, int ms) { return WSAPoll(f, (ULONG)n, ms); }
static void ns_nonblock(ns_sock s) { u_long m = 1; ioctlsocket(s, FIONBIO, &m); }
static void ns_cloexec(ns_sock s) { SetHandleInformation((HANDLE)s, HANDLE_FLAG_INHERIT, 0); }
static void ns_errtext(int e, char* out, size_t n) {
    char* msg = NULL;
    DWORD got = FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, (DWORD)e, 0, (LPSTR)&msg, 0, NULL);
    if (got && msg) {
        while (got > 0 && (msg[got - 1] == '\r' || msg[got - 1] == '\n' || msg[got - 1] == ' ' || msg[got - 1] == '.')) got--;
        snprintf(out, n, "%.*s", (int)got, msg);
        LocalFree(msg);
    } else snprintf(out, n, "socket error %d", e);
}
static bool g_ns_wsa = false;
static void ns_init(void) {
    if (g_ns_wsa) return;
    WSADATA wd;
    WSAStartup(MAKEWORD(2, 2), &wd);
    g_ns_wsa = true;
}
#else
typedef int ns_sock;
typedef struct pollfd ns_pollfd;
#define NS_INVALID (-1)
#define NS_E_INTR EINTR
#define NS_E_AGAIN EAGAIN
#define NS_E_INPROGRESS EINPROGRESS
#define NS_E_REFUSED ECONNREFUSED
#define NS_E_RESET ECONNRESET
#define NS_E_ABORTED ECONNABORTED
#define NS_E_PIPE EPIPE
#define NS_E_TIMEDOUT ETIMEDOUT
#define NS_E_ADDRINUSE EADDRINUSE
#define NS_E_NETUNREACH ENETUNREACH
#define NS_E_HOSTUNREACH EHOSTUNREACH
#define NS_E_MSGSIZE EMSGSIZE
static int ns_err(void) { return errno; }
static void ns_closesock(ns_sock s) { close(s); }
static int ns_poll(ns_pollfd* f, int n, int ms) { return poll(f, (nfds_t)n, ms); }
static void ns_nonblock(ns_sock s) { fcntl(s, F_SETFL, fcntl(s, F_GETFL) | O_NONBLOCK); }
static void ns_cloexec(ns_sock s) { fcntl(s, F_SETFD, FD_CLOEXEC); }
static void ns_errtext(int e, char* out, size_t n) { snprintf(out, n, "%s", strerror(e)); }
static void ns_init(void) {
    static bool done = false;
    if (done) return;
    done = true;
    signal(SIGPIPE, SIG_IGN);
}
#endif

#define NS_SLOTS 128
#define NS_PEND 64
typedef struct NsDgram { struct NsDgram* next; char from[100]; size_t n; unsigned char* data; } NsDgram;
typedef struct {
    bool used, fake, peer_closed;
    int64_t gen, world;
    int kind;                       /* 1 listener, 2 connection, 3 UDP socket */
    ns_sock sock;
    int family;
    char name[100];                 /* local address; a fake's registered name */
    char peer[100];
    unsigned char* in; size_t inlen, incap;   /* fake connection: bytes waiting to be read */
    int link; int64_t link_gen;               /* fake connection: the other end */
    int64_t pend[NS_PEND]; int npend;         /* fake listener: server ends waiting for accept */
    NsDgram *dq, *dq_tail;                    /* fake UDP socket: datagrams waiting */
    bool pending;                             /* connect_start: not connected yet */
    struct addrinfo *ai0, *ai;                /* the addresses of that name, and the next one to try */
} NsSlot;
static NsSlot g_ns[NS_SLOTS];
static int64_t g_ns_gen = 0;
static int64_t g_ns_world = 0;
static bool g_ns_atexit = false;

static int64_t ns_id_of(int slot) { return (g_ns[slot].gen << 8) | (slot + 1); }

static NsSlot* ns_get_raw(int64_t id, int* slot_out) {
    if (id <= 0) return NULL;
    int64_t slot = (id & 0xFF) - 1, gen = id >> 8;
    if (slot < 0 || slot >= NS_SLOTS) return NULL;
    NsSlot* s = &g_ns[slot];
    if (!s->used || s->gen != gen) return NULL;
    if (slot_out) *slot_out = (int)slot;
    return s;
}

static bool ns_cap_fake(HuaVal cap) { return cap.tag == HUA_CAP && cap.as.cap->is_fake; }

/* the slot of an id that belongs to this capability (a real id never answers a fake and the other way round) */
static NsSlot* ns_get(HuaVal cap, HuaVal id, int* slot_out) {
    if (id.tag != HUA_INT) return NULL;
    NsSlot* s = ns_get_raw(id.as.i, slot_out);
    if (!s) return NULL;
    if (s->fake != ns_cap_fake(cap)) return NULL;
    if (s->fake && s->world != cap.as.cap->world) return NULL;
    return s;
}

static void ns_dq_clear(NsSlot* s) {
    while (s->dq) { NsDgram* d = s->dq; s->dq = d->next; free(d->data); free(d); }
    s->dq_tail = NULL;
}

static void ns_release(int slot);

/* close a slot: a real socket is closed; a fake connection tells its other end; a fake listener drops what waited */
static void ns_release(int slot) {
    NsSlot* s = &g_ns[slot];
    if (!s->used) return;
    if (!s->fake) {
        if (s->sock != NS_INVALID) ns_closesock(s->sock);
    } else if (s->kind == 2) {
        if (s->link >= 0) {
            NsSlot* o = &g_ns[s->link];
            if (o->used && o->gen == s->link_gen) o->peer_closed = true;
        }
    } else if (s->kind == 1) {
        for (int i = 0; i < s->npend; i++) {
            int sl = -1;
            NsSlot* b = ns_get_raw(s->pend[i], &sl);
            if (b) {
                if (b->link >= 0) { NsSlot* a = &g_ns[b->link]; if (a->used && a->gen == b->link_gen) a->peer_closed = true; }
                free(b->in);
                memset(b, 0, sizeof(*b));
            }
        }
    }
    free(s->in);
    ns_dq_clear(s);
    if (s->ai0) freeaddrinfo(s->ai0);
    memset(s, 0, sizeof(*s));
}

/* free every socket slot that belongs to one fake network (its capability value is gone) */
static void ns_release_world(int64_t world) {
    for (int i = 0; i < NS_SLOTS; i++) if (g_ns[i].used && g_ns[i].fake && g_ns[i].world == world) ns_release(i);
}

static void ns_cleanup(void) { for (int i = 0; i < NS_SLOTS; i++) if (g_ns[i].used) ns_release(i); }

static int ns_alloc(bool fake, int64_t world, int kind) {
    for (int i = 0; i < NS_SLOTS; i++) {
        if (g_ns[i].used) continue;
        memset(&g_ns[i], 0, sizeof(NsSlot));
        g_ns[i].used = true; g_ns[i].fake = fake; g_ns[i].world = world; g_ns[i].kind = kind;
        g_ns[i].gen = ++g_ns_gen; g_ns[i].sock = NS_INVALID; g_ns[i].link = -1;
        if (!g_ns_atexit) { atexit(ns_cleanup); g_ns_atexit = true; }
        return i;
    }
    return -1;
}

/* the errors: net.BadAddress(addr), net.Unreachable(addr, reason), net.TimedOut(addr), net.Closed(addr), net.Failed(addr, reason) */
static HuaVal ns_fail1(const char* name, int64_t tag, const char* addr) {
    const char* fn[1] = { "addr" };
    HuaVal fv[1] = { hua_text(addr ? addr : "") };
    return hua_fail(hua_data(name, tag, 1, fn, fv, NULL));
}
static HuaVal ns_fail2(const char* name, int64_t tag, const char* addr, const char* why) {
    const char* fn[2] = { "addr", "reason" };
    HuaVal fv[2] = { hua_text(addr ? addr : ""), hua_text(why ? why : "") };
    return hua_fail(hua_data(name, tag, 2, fn, fv, NULL));
}
#define NS_BAD_ADDR(a)        ns_fail1("net.BadAddress", 0, (a))
#define NS_UNREACHABLE(a, w)  ns_fail2("net.Unreachable", 1, (a), (w))
#define NS_TIMED_OUT(a)       ns_fail1("net.TimedOut", 2, (a))
#define NS_CLOSED(a)          ns_fail1("net.Closed", 3, (a))
#define NS_FAILED(a, w)       ns_fail2("net.Failed", 4, (a), (w))

/* an error number to the error case it means */
static HuaVal ns_fail_errno(const char* addr, int e) {
    char why[160];
    ns_errtext(e, why, sizeof why);
    if (e == NS_E_REFUSED || e == NS_E_NETUNREACH || e == NS_E_HOSTUNREACH) return NS_UNREACHABLE(addr, why);
    if (e == NS_E_TIMEDOUT) return NS_TIMED_OUT(addr);
    if (e == NS_E_RESET || e == NS_E_PIPE || e == NS_E_ABORTED) return NS_CLOSED(addr);
    return NS_FAILED(addr, why);
}

/* "host:port", "[v6]:port", ":port": host (may be empty) and port number; false when it is not an address */
static bool ns_parse_addr(const char* a, char* host, size_t hn, int* port) {
    if (!a) return false;
    const char* colon = strrchr(a, ':');
    if (!colon) return false;
    size_t hl = (size_t)(colon - a);
    const char* h = a;
    if (hl >= 2 && a[0] == '[' && a[hl - 1] == ']') { h = a + 1; hl -= 2; }
    else if (memchr(a, ':', hl) != NULL) return false;   /* a bare IPv6 address needs brackets */
    if (hl >= hn) return false;
    memcpy(host, h, hl);
    host[hl] = 0;
    const char* p = colon + 1;
    if (!*p || strlen(p) > 5) return false;
    int v = 0;
    for (; *p; p++) { if (*p < '0' || *p > '9') return false; v = v * 10 + (*p - '0'); }
    if (v > 65535) return false;
    *port = v;
    return true;
}

/* wait until sock is ready for events, or the deadline passes (deadline < 0: no limit). 1 ready, 0 timed out, -1 error */
static int ns_wait_one(ns_sock sock, short events, int64_t deadline) {
    for (;;) {
        int64_t left = deadline < 0 ? 100 : deadline - rt_mono_ms();
        if (deadline >= 0 && left < 0) left = 0;
        if (left > 100) left = 100;
        ns_pollfd pf;
        memset(&pf, 0, sizeof pf);
        pf.fd = sock; pf.events = events;
        int r = ns_poll(&pf, 1, (int)left);
        if (r > 0) return 1;
        if (r < 0 && ns_err() != NS_E_INTR) return -1;
        if (deadline >= 0 && rt_mono_ms() >= deadline) return 0;
    }
}

static int64_t ns_deadline(int64_t timeout_ms) { return timeout_ms < 0 ? -1 : rt_mono_ms() + timeout_ms; }

static void ns_sockname(NsSlot* s, bool peer) {
    struct sockaddr_storage ss;
#ifdef _WIN32
    int sl = (int)sizeof ss;
#else
    socklen_t sl = (socklen_t)sizeof ss;
#endif
    char hb[80], pb[16];
    int r = peer ? getpeername(s->sock, (struct sockaddr*)&ss, &sl) : getsockname(s->sock, (struct sockaddr*)&ss, &sl);
    if (r != 0) return;
    if (getnameinfo((struct sockaddr*)&ss, sl, hb, sizeof hb, pb, sizeof pb, NI_NUMERICHOST | NI_NUMERICSERV) != 0) return;
    char* dst = peer ? s->peer : s->name;
    if (strchr(hb, ':')) snprintf(dst, 100, "[%s]:%s", hb, pb); else snprintf(dst, 100, "%s:%s", hb, pb);
}

static void ns_tune(ns_sock sock) {
    ns_nonblock(sock);
    ns_cloexec(sock);
#ifdef SO_NOSIGPIPE
    { int one = 1; setsockopt(sock, SOL_SOCKET, SO_NOSIGPIPE, (const char*)&one, sizeof one); }
#endif
}

static int ns_resolve(const char* host, int port, int socktype, bool passive, struct addrinfo** res, char* why, size_t wn) {
    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = socktype;
    if (passive) hints.ai_flags = AI_PASSIVE;
    char pb[16];
    snprintf(pb, sizeof pb, "%d", port);
    int r = getaddrinfo(host[0] ? host : NULL, pb, &hints, res);
    if (r != 0) {
#ifdef _WIN32
        snprintf(why, wn, "cannot resolve the host (error %d)", r);
#else
        snprintf(why, wn, "%s", gai_strerror(r));
#endif
        return r;
    }
    return 0;
}

/* ---- the fake network: names are "host:port"; a listener on "", "0.0.0.0" or "::" answers any host with its port */
static bool ns_host_any(const char* h) { return !h[0] || strcmp(h, "0.0.0.0") == 0 || strcmp(h, "::") == 0; }

static int ns_fake_find(int64_t world, int kind, const char* name, int skip) {
    char hh[100], h2[100];
    int pp = 0, p2 = 0;
    if (!ns_parse_addr(name, hh, sizeof hh, &pp)) return -1;
    for (int i = 0; i < NS_SLOTS; i++) {
        NsSlot* s = &g_ns[i];
        if (!s->used || !s->fake || s->world != world || s->kind != kind || i == skip) continue;
        if (strcmp(s->name, name) == 0) return i;
        if (ns_parse_addr(s->name, h2, sizeof h2, &p2) && p2 == pp && (ns_host_any(h2) || ns_host_any(hh))) return i;
    }
    return -1;
}

static void ns_fake_name(char* out, const char* host, int port) {
    if (strchr(host, ':')) snprintf(out, 100, "[%s]:%d", host, port); else snprintf(out, 100, "%s:%d", host, port);
}

static void ns_in_add(NsSlot* s, const void* p, size_t n) {
    if (s->inlen + n > s->incap) {
        size_t nc = s->incap ? s->incap : 256;
        while (nc < s->inlen + n) nc *= 2;
        unsigned char* nb = (unsigned char*)realloc(s->in, nc);
        if (!nb) hua_fault("R809", "out of memory");
        s->in = nb; s->incap = nc;
    }
    if (n) memcpy(s->in + s->inlen, p, n);
    s->inlen += n;
}

static void ns_data_of(HuaVal v, const char** p, size_t* n) { proc_data_of(v, p, n); }

static const char* ns_addr_text(HuaVal a) { return (a.tag == HUA_TEXT && a.as.t) ? a.as.t : ""; }

HuaVal hua_sys_net(void) { ns_init(); return make_cap(CAP_NET); }

HuaVal hua_net_fake(void) {
    HuaVal v = make_cap(CAP_NET);
    v.as.cap->is_fake = true;
    v.as.cap->world = ++g_ns_world;
    return v;
}

HuaVal hua_net_listen(HuaVal cap, HuaVal addr) {
    const char* a = ns_addr_text(addr);
    char host[100]; int port = 0;
    if (!ns_parse_addr(a, host, sizeof host, &port)) return NS_BAD_ADDR(a);
    if (ns_cap_fake(cap)) {
        int64_t w = cap.as.cap->world;
        if (port == 0) { port = (int)(40000 + cap.as.cap->fake_seq++); }
        char nm[100];
        ns_fake_name(nm, host, port);
        if (ns_fake_find(w, 1, nm, -1) >= 0) return NS_FAILED(a, "address already in use");
        int sl = ns_alloc(true, w, 1);
        if (sl < 0) return NS_FAILED(a, "too many open sockets (128)");
        strcpy(g_ns[sl].name, nm);
        return hua_pass(hua_int(ns_id_of(sl)));
    }
    ns_init();
    struct addrinfo* res = NULL;
    char why[160];
    if (ns_resolve(host, port, SOCK_STREAM, true, &res, why, sizeof why) != 0) return NS_UNREACHABLE(a, why);
    int sl = ns_alloc(false, 0, 1);
    if (sl < 0) { freeaddrinfo(res); return NS_FAILED(a, "too many open sockets (128)"); }
    int last = 0;
    ns_sock sock = NS_INVALID;
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
        sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock == NS_INVALID) { last = ns_err(); continue; }
#ifndef _WIN32
        { int one = 1; setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one); }
#else
        /* without this Windows lets the same port be listened on again under another address of this machine */
        { int one = 1; setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&one, sizeof one); }
#endif
        if (bind(sock, ai->ai_addr, (int)ai->ai_addrlen) == 0 && listen(sock, 64) == 0) { g_ns[sl].family = ai->ai_family; break; }
        last = ns_err();
        ns_closesock(sock);
        sock = NS_INVALID;
    }
    freeaddrinfo(res);
    if (sock == NS_INVALID) { g_ns[sl].used = false; memset(&g_ns[sl], 0, sizeof(NsSlot)); return ns_fail_errno(a, last ? last : NS_E_REFUSED); }
    ns_tune(sock);
    g_ns[sl].sock = sock;
    ns_sockname(&g_ns[sl], false);
    if (!g_ns[sl].name[0]) snprintf(g_ns[sl].name, sizeof g_ns[sl].name, "%s", a);
    return hua_pass(hua_int(ns_id_of(sl)));
}

HuaVal hua_net_local_port(HuaVal cap, HuaVal id) {
    NsSlot* s = ns_get(cap, id, NULL);
    if (!s) return hua_int(0);
    const char* c = strrchr(s->name, ':');
    return hua_int(c ? (int64_t)atoi(c + 1) : 0);
}

HuaVal hua_net_peer(HuaVal cap, HuaVal id) {
    NsSlot* s = ns_get(cap, id, NULL);
    return hua_text(s ? s->peer : "");
}

HuaVal hua_net_close(HuaVal cap, HuaVal id) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    if (s) ns_release(sl);
    return hua_nothing();
}

HuaVal hua_net_accept(HuaVal cap, HuaVal id, HuaVal timeout) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    if (!s || s->kind != 1) return NS_CLOSED("no such listener");
    if (s->fake) {
        if (s->npend == 0) return NS_TIMED_OUT(s->name);
        int64_t cid = s->pend[0];
        memmove(s->pend, s->pend + 1, (size_t)(s->npend - 1) * sizeof(int64_t));
        s->npend--;
        return hua_pass(hua_int(cid));
    }
    int64_t dl = ns_deadline(tmo);
    for (;;) {
        struct sockaddr_storage ss;
#ifdef _WIN32
        int sln = (int)sizeof ss;
#else
        socklen_t sln = (socklen_t)sizeof ss;
#endif
        ns_sock c = accept(s->sock, (struct sockaddr*)&ss, &sln);
        if (c != NS_INVALID) {
            int cs = ns_alloc(false, 0, 2);
            if (cs < 0) { ns_closesock(c); return NS_FAILED(s->name, "too many open sockets (128)"); }
#ifdef _WIN32
            WSAEventSelect(c, NULL, 0);   /* it took over the listener's event, if the event loop watches that */
#endif
            ns_tune(c);
#ifdef TCP_NODELAY
            { int one = 1; setsockopt(c, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one); }
#endif
            g_ns[cs].sock = c;
            g_ns[cs].family = ss.ss_family;
            ns_sockname(&g_ns[cs], false);
            ns_sockname(&g_ns[cs], true);
            return hua_pass(hua_int(ns_id_of(cs)));
        }
        int e = ns_err();
        if (e == NS_E_INTR || e == NS_E_ABORTED) continue;
        if (e != NS_E_AGAIN
#ifndef _WIN32
            && e != EWOULDBLOCK
#endif
            ) return ns_fail_errno(s->name, e);
        int w = ns_wait_one(s->sock, POLLIN, dl);
        if (w == 0) return NS_TIMED_OUT(s->name);
        if (w < 0) return ns_fail_errno(s->name, ns_err());
    }
}

HuaVal hua_net_connect(HuaVal cap, HuaVal addr, HuaVal timeout) {
    const char* a = ns_addr_text(addr);
    char host[100]; int port = 0;
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    if (!ns_parse_addr(a, host, sizeof host, &port) || !host[0] || port == 0) return NS_BAD_ADDR(a);
    if (ns_cap_fake(cap)) {
        int64_t w = cap.as.cap->world;
        char nm[100];
        ns_fake_name(nm, host, port);
        int ls = ns_fake_find(w, 1, nm, -1);
        if (ls < 0) return NS_UNREACHABLE(a, "connection refused");
        if (g_ns[ls].npend >= NS_PEND) return NS_UNREACHABLE(a, "connection refused (too many waiting)");
        int ca = ns_alloc(true, w, 2);
        int cb = ca >= 0 ? ns_alloc(true, w, 2) : -1;
        if (ca < 0 || cb < 0) { if (ca >= 0) { memset(&g_ns[ca], 0, sizeof(NsSlot)); } return NS_FAILED(a, "too many open sockets (128)"); }
        g_ns[ca].link = cb; g_ns[ca].link_gen = g_ns[cb].gen;
        g_ns[cb].link = ca; g_ns[cb].link_gen = g_ns[ca].gen;
        snprintf(g_ns[ca].name, sizeof g_ns[ca].name, "fake-client:%d", (int)(40000 + cap.as.cap->fake_seq));
        snprintf(g_ns[cb].peer, sizeof g_ns[cb].peer, "fake-client:%d", (int)(40000 + cap.as.cap->fake_seq));
        cap.as.cap->fake_seq++;
        snprintf(g_ns[ca].peer, sizeof g_ns[ca].peer, "%s", g_ns[ls].name);
        snprintf(g_ns[cb].name, sizeof g_ns[cb].name, "%s", g_ns[ls].name);
        g_ns[ls].pend[g_ns[ls].npend++] = ns_id_of(cb);
        return hua_pass(hua_int(ns_id_of(ca)));
    }
    ns_init();
    struct addrinfo* res = NULL;
    char why[160];
    if (ns_resolve(host, port, SOCK_STREAM, false, &res, why, sizeof why) != 0) return NS_UNREACHABLE(a, why);
    int sl = ns_alloc(false, 0, 2);
    if (sl < 0) { freeaddrinfo(res); return NS_FAILED(a, "too many open sockets (128)"); }
    int64_t dl = tmo > 0 ? ns_deadline(tmo) : -1;
    int last = 0;
    bool timed = false;
    ns_sock sock = NS_INVALID;
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
        sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock == NS_INVALID) { last = ns_err(); continue; }
        ns_tune(sock);
        int r = connect(sock, ai->ai_addr, (int)ai->ai_addrlen);
        if (r == 0) { g_ns[sl].family = ai->ai_family; break; }
        int e = ns_err();
        if (e == NS_E_INPROGRESS || e == NS_E_INTR || e == NS_E_AGAIN) {
            int w = ns_wait_one(sock, POLLOUT, dl);
            if (w == 0) { timed = true; ns_closesock(sock); sock = NS_INVALID; break; }
            if (w > 0) {
                int soerr = 0;
#ifdef _WIN32
                int sol = (int)sizeof soerr;
#else
                socklen_t sol = (socklen_t)sizeof soerr;
#endif
                getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&soerr, &sol);
                if (soerr == 0) { g_ns[sl].family = ai->ai_family; break; }
                e = soerr;
            }
        }
        last = e;
        ns_closesock(sock);
        sock = NS_INVALID;
    }
    freeaddrinfo(res);
    if (sock == NS_INVALID) {
        memset(&g_ns[sl], 0, sizeof(NsSlot));
        if (timed) return NS_TIMED_OUT(a);
        return ns_fail_errno(a, last ? last : NS_E_REFUSED);
    }
#ifdef TCP_NODELAY
    { int one = 1; setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one); }
#endif
    g_ns[sl].sock = sock;
    ns_sockname(&g_ns[sl], false);
    snprintf(g_ns[sl].peer, sizeof g_ns[sl].peer, "%s", a);
    ns_sockname(&g_ns[sl], true);
    return hua_pass(hua_int(ns_id_of(sl)));
}

/* start a connection to the next address of the name; false when none is left (*last says why the last one failed) */
static bool ns_try_next(NsSlot* s, int* last) {
    while (s->ai) {
        struct addrinfo* ai = s->ai;
        s->ai = ai->ai_next;
        ns_sock sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock == NS_INVALID) { *last = ns_err(); continue; }
        ns_tune(sock);
        int r = connect(sock, ai->ai_addr, (int)ai->ai_addrlen);
        int e = r == 0 ? 0 : ns_err();
        if (r == 0 || e == NS_E_INPROGRESS || e == NS_E_INTR || e == NS_E_AGAIN) {
            s->sock = sock;
            s->family = ai->ai_family;
            return true;
        }
        *last = e;
        ns_closesock(sock);
    }
    return false;
}

/* Like connect, but it does not wait: connect_poll says when the connection is open. Looking a host NAME up still waits. */
HuaVal hua_net_connect_start(HuaVal cap, HuaVal addr) {
    if (ns_cap_fake(cap)) return hua_net_connect(cap, addr, hua_int(0));
    const char* a = ns_addr_text(addr);
    char host[100]; int port = 0;
    if (!ns_parse_addr(a, host, sizeof host, &port) || !host[0] || port == 0) return NS_BAD_ADDR(a);
    ns_init();
    struct addrinfo* res = NULL;
    char why[160];
    if (ns_resolve(host, port, SOCK_STREAM, false, &res, why, sizeof why) != 0) return NS_UNREACHABLE(a, why);
    int sl = ns_alloc(false, 0, 2);
    if (sl < 0) { freeaddrinfo(res); return NS_FAILED(a, "too many open sockets (128)"); }
    NsSlot* s = &g_ns[sl];
    s->ai0 = s->ai = res;
    s->pending = true;
    snprintf(s->peer, sizeof s->peer, "%s", a);
    int last = 0;
    if (!ns_try_next(s, &last)) { ns_release(sl); return ns_fail_errno(a, last ? last : NS_E_REFUSED); }
    return hua_pass(hua_int(ns_id_of(sl)));
}

/* true: open. false: still trying after ms. A Fail closes the id. */
HuaVal hua_net_connect_poll(HuaVal cap, HuaVal id, HuaVal timeout) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    if (!s || s->kind != 2) return NS_CLOSED("no such connection");
    if (!s->pending) return hua_pass(hua_bool(true));
    int64_t dl = ns_deadline(tmo);
    for (;;) {
        int w = ns_wait_one(s->sock, POLLOUT, dl);
        if (w == 0) return hua_pass(hua_bool(false));
        int soerr = 0;
        if (w < 0) soerr = ns_err();
        else {
#ifdef _WIN32
            int sol = (int)sizeof soerr;
#else
            socklen_t sol = (socklen_t)sizeof soerr;
#endif
            getsockopt(s->sock, SOL_SOCKET, SO_ERROR, (char*)&soerr, &sol);
        }
        if (w > 0 && soerr == 0) {
#ifdef TCP_NODELAY
            { int one = 1; setsockopt(s->sock, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one); }
#endif
            ns_sockname(s, false);
            ns_sockname(s, true);
            freeaddrinfo(s->ai0);
            s->ai0 = s->ai = NULL;
            s->pending = false;
            return hua_pass(hua_bool(true));
        }
        ns_closesock(s->sock);
        s->sock = NS_INVALID;
        if (!ns_try_next(s, &soerr)) {
            char a[100];
            snprintf(a, sizeof a, "%s", s->peer);
            ns_release(sl);
            return ns_fail_errno(a, soerr ? soerr : NS_E_REFUSED);
        }
    }
}

#define NS_STILL_CONNECTING(s) NS_FAILED((s)->peer, "still connecting; call connect_poll first")

HuaVal hua_net_read(HuaVal cap, HuaVal id, HuaVal max, HuaVal timeout) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    int64_t mx = (max.tag == HUA_INT) ? max.as.i : 0;
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    if (!s || s->kind != 2) return NS_CLOSED("no such connection");
    if (s->pending) return NS_STILL_CONNECTING(s);
    if (mx < 1) return NS_FAILED(s->peer, "the read size must be at least 1");
    if (mx > 1024 * 1024) mx = 1024 * 1024;
    if (s->fake) {
        if (s->inlen > 0) {
            size_t take = s->inlen < (size_t)mx ? s->inlen : (size_t)mx;
            HuaVal b = hua_bytes_n(s->in, take);
            memmove(s->in, s->in + take, s->inlen - take);
            s->inlen -= take;
            return hua_pass(b);
        }
        if (s->peer_closed) return hua_pass(hua_bytes_n("", 0));
        return NS_TIMED_OUT(s->peer);
    }
    unsigned char* buf = (unsigned char*)malloc((size_t)mx);
    if (!buf) hua_fault("R809", "out of memory");
    int64_t dl = ns_deadline(tmo);
    for (;;) {
        int r = (int)recv(s->sock, (char*)buf, (int)mx, 0);
        if (r >= 0) {
            HuaVal b = hua_bytes_n(buf, (size_t)r);
            free(buf);
            return hua_pass(b);
        }
        int e = ns_err();
        if (e == NS_E_INTR) continue;
        if (e == NS_E_AGAIN
#ifndef _WIN32
            || e == EWOULDBLOCK
#endif
            ) {
            int w = ns_wait_one(s->sock, POLLIN, dl);
            if (w > 0) continue;
            free(buf);
            if (w == 0) return NS_TIMED_OUT(s->peer);
            return ns_fail_errno(s->peer, ns_err());
        }
        free(buf);
        return ns_fail_errno(s->peer, e);
    }
}

/* A write gives up when the peer has taken nothing for this long (as runner.write does). */
#define NS_WRITE_IDLE_MS 30000

#ifdef _WIN32
typedef struct {   /* TCP_INFO_v0 of mstcpip.h (Windows 10 1703), which not every compiler's headers have */
    int State; ULONG Mss; ULONG64 ConnectionTimeMs; BOOLEAN TimestampsEnabled;
    ULONG RttUs, MinRttUs, BytesInFlight, Cwnd, SndWnd, RcvWnd, RcvBuf;
    ULONG64 BytesOut, BytesIn;
    ULONG BytesReordered, BytesRetrans, FastRetrans, DupAcksIn, TimeoutEpisodes;
    UCHAR SynRetrans;
} NsTcpInfo;
#endif

/* A number that grows as the peer's system takes more of what was already sent; always 0 where the system does not say. A socket is
   reported writable only when a good part of its buffer is free (over 1 MB of it on a fast link), so a slow reader needs this. */
static int64_t ns_taken(ns_sock sock) {
#if defined(_WIN32)
    NsTcpInfo ti;
    DWORD ver = 0, got = 0;
    memset(&ti, 0, sizeof ti);
    if (WSAIoctl(sock, 0xD8000027u /* SIO_TCP_INFO */, &ver, sizeof ver, &ti, sizeof ti, &got, NULL, NULL) != 0) return 0;
    return (int64_t)ti.BytesOut - (int64_t)ti.BytesRetrans - (int64_t)ti.BytesInFlight;
#elif defined(__APPLE__) && defined(SO_NWRITE)
    int left = 0;
    socklen_t sl = (socklen_t)sizeof left;
    return getsockopt(sock, SOL_SOCKET, SO_NWRITE, &left, &sl) == 0 ? -(int64_t)left : 0;
#elif defined(__linux__) && defined(TIOCOUTQ)
    int left = 0;
    return ioctl(sock, TIOCOUTQ, &left) == 0 ? -(int64_t)left : 0;
#else
    (void)sock;
    return 0;
#endif
}

/* Wait until a write can go on. `idle` is when the last bytes went; the peer taking some moves it. 1 go on, 0 waited too long, -1 error */
static int ns_wait_write(ns_sock sock, int64_t* idle) {
    int64_t taken = ns_taken(sock);
    for (;;) {
        int64_t end = *idle + NS_WRITE_IDLE_MS, step = rt_mono_ms() + 500;
        int w = ns_wait_one(sock, POLLOUT, step < end ? step : end);
        if (w != 0) return w;
        int64_t t = ns_taken(sock);
        if (t > taken + 64) { taken = t; *idle = rt_mono_ms(); }   /* Windows counts the single bytes it sends to ask a peer that takes nothing (8 or so in 30 s) */
        else if (rt_mono_ms() >= end) return 0;
    }
}

HuaVal hua_net_write(HuaVal cap, HuaVal id, HuaVal data) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    if (!s || s->kind != 2) return NS_CLOSED("no such connection");
    if (s->pending) return NS_STILL_CONNECTING(s);
    const char* p; size_t n;
    ns_data_of(data, &p, &n);
    if (s->fake) {
        NsSlot* o = (s->link >= 0 && g_ns[s->link].used && g_ns[s->link].gen == s->link_gen) ? &g_ns[s->link] : NULL;
        if (!o || s->peer_closed) return NS_CLOSED(s->peer);
        ns_in_add(o, p, n);
        return hua_pass(hua_nothing());
    }
    size_t off = 0;
    int64_t idle = rt_mono_ms();
    while (off < n) {
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags = MSG_NOSIGNAL;
#endif
        int w = (int)send(s->sock, p + off, (int)(n - off > 1048576 ? 1048576 : n - off), flags);
        if (w >= 0) { off += (size_t)w; idle = rt_mono_ms(); continue; }
        int e = ns_err();
        if (e == NS_E_INTR) continue;
        if (e == NS_E_AGAIN
#ifndef _WIN32
            || e == EWOULDBLOCK
#endif
            ) {
            int wr = ns_wait_write(s->sock, &idle);
            if (wr < 0) return ns_fail_errno(s->peer, ns_err());
            if (wr == 0) return NS_TIMED_OUT(s->peer);
            continue;
        }
        return ns_fail_errno(s->peer, e);
    }
    return hua_pass(hua_nothing());
}

/* Send what the peer will take and say how many bytes went; 0 when nothing could go within ms. */
HuaVal hua_net_write_some(HuaVal cap, HuaVal id, HuaVal data, HuaVal timeout) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    if (!s || s->kind != 2) return NS_CLOSED("no such connection");
    if (s->pending) return NS_STILL_CONNECTING(s);
    const char* p; size_t n;
    ns_data_of(data, &p, &n);
    if (s->fake) {
        NsSlot* o = (s->link >= 0 && g_ns[s->link].used && g_ns[s->link].gen == s->link_gen) ? &g_ns[s->link] : NULL;
        if (!o || s->peer_closed) return NS_CLOSED(s->peer);
        ns_in_add(o, p, n);
        return hua_pass(hua_int((int64_t)n));
    }
    int64_t dl = ns_deadline(tmo);
    size_t off = 0;
    for (;;) {
        while (off < n) {
            int flags = 0;
#ifdef MSG_NOSIGNAL
            flags = MSG_NOSIGNAL;
#endif
            int w = (int)send(s->sock, p + off, (int)(n - off > 1048576 ? 1048576 : n - off), flags);
            if (w > 0) { off += (size_t)w; continue; }
            if (w == 0) break;
            int e = ns_err();
            if (e == NS_E_INTR) continue;
            if (e == NS_E_AGAIN
#ifndef _WIN32
                || e == EWOULDBLOCK
#endif
                ) break;
            if (off > 0) break;                    /* report what went; the next call reports the error */
            return ns_fail_errno(s->peer, e);
        }
        if (off > 0 || n == 0 || (dl >= 0 && rt_mono_ms() >= dl)) return hua_pass(hua_int((int64_t)off));
        /* try again soon: a socket is reported writable only once much room is free, so do not wait on that alone */
        int64_t step = rt_mono_ms() + 50;
        if (ns_wait_one(s->sock, POLLOUT, dl >= 0 && dl < step ? dl : step) < 0) return ns_fail_errno(s->peer, ns_err());
    }
}

HuaVal hua_net_udp_bind(HuaVal cap, HuaVal addr) {
    const char* a = ns_addr_text(addr);
    char host[100]; int port = 0;
    if (!ns_parse_addr(a, host, sizeof host, &port)) return NS_BAD_ADDR(a);
    if (ns_cap_fake(cap)) {
        int64_t w = cap.as.cap->world;
        if (port == 0) port = (int)(40000 + cap.as.cap->fake_seq++);
        char nm[100];
        ns_fake_name(nm, host, port);
        if (ns_fake_find(w, 3, nm, -1) >= 0) return NS_FAILED(a, "address already in use");
        int sl = ns_alloc(true, w, 3);
        if (sl < 0) return NS_FAILED(a, "too many open sockets (128)");
        strcpy(g_ns[sl].name, nm);
        return hua_pass(hua_int(ns_id_of(sl)));
    }
    ns_init();
    struct addrinfo* res = NULL;
    char why[160];
    if (ns_resolve(host, port, SOCK_DGRAM, true, &res, why, sizeof why) != 0) return NS_UNREACHABLE(a, why);
    int sl = ns_alloc(false, 0, 3);
    if (sl < 0) { freeaddrinfo(res); return NS_FAILED(a, "too many open sockets (128)"); }
    int last = 0;
    ns_sock sock = NS_INVALID;
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) {
        sock = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (sock == NS_INVALID) { last = ns_err(); continue; }
        if (bind(sock, ai->ai_addr, (int)ai->ai_addrlen) == 0) { g_ns[sl].family = ai->ai_family; break; }
        last = ns_err();
        ns_closesock(sock);
        sock = NS_INVALID;
    }
    freeaddrinfo(res);
    if (sock == NS_INVALID) { memset(&g_ns[sl], 0, sizeof(NsSlot)); return ns_fail_errno(a, last ? last : NS_E_REFUSED); }
    ns_tune(sock);
    g_ns[sl].sock = sock;
    ns_sockname(&g_ns[sl], false);
    if (!g_ns[sl].name[0]) snprintf(g_ns[sl].name, sizeof g_ns[sl].name, "%s", a);
    return hua_pass(hua_int(ns_id_of(sl)));
}

HuaVal hua_net_udp_send(HuaVal cap, HuaVal id, HuaVal addr, HuaVal data) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    const char* a = ns_addr_text(addr);
    if (!s || s->kind != 3) return NS_CLOSED("no such socket");
    char host[100]; int port = 0;
    if (!ns_parse_addr(a, host, sizeof host, &port) || !host[0] || port == 0) return NS_BAD_ADDR(a);
    const char* p; size_t n;
    ns_data_of(data, &p, &n);
    if (n > 65507) return NS_FAILED(a, "a datagram holds at most 65507 bytes");
    if (s->fake) {
        char nm[100];
        ns_fake_name(nm, host, port);
        int d = ns_fake_find(s->world, 3, nm, -1);
        if (d < 0) return hua_pass(hua_nothing());   /* nobody there: UDP drops it without a word */
        NsDgram* g = (NsDgram*)malloc(sizeof(NsDgram));
        if (!g) hua_fault("R809", "out of memory");
        g->next = NULL; g->n = n;
        g->data = (unsigned char*)malloc(n ? n : 1);
        if (!g->data) hua_fault("R809", "out of memory");
        if (n) memcpy(g->data, p, n);
        snprintf(g->from, sizeof g->from, "%s", s->name);
        if (g_ns[d].dq_tail) g_ns[d].dq_tail->next = g; else g_ns[d].dq = g;
        g_ns[d].dq_tail = g;
        return hua_pass(hua_nothing());
    }
    struct addrinfo* res = NULL;
    char why[160];
    if (ns_resolve(host, port, SOCK_DGRAM, false, &res, why, sizeof why) != 0) return NS_UNREACHABLE(a, why);
    struct addrinfo* pick = NULL;
    for (struct addrinfo* ai = res; ai; ai = ai->ai_next) if (ai->ai_family == s->family) { pick = ai; break; }
    if (!pick) { freeaddrinfo(res); return NS_FAILED(a, "the address is of another family than the socket"); }
    HuaVal out = hua_pass(hua_nothing());
    int64_t end = rt_mono_ms() + NS_WRITE_IDLE_MS;
    for (;;) {
        int w = (int)sendto(s->sock, p, (int)n, 0, pick->ai_addr, (int)pick->ai_addrlen);
        if (w >= 0) break;
        int e = ns_err();
        if (e == NS_E_INTR) continue;
        if (e == NS_E_AGAIN
#ifndef _WIN32
            || e == EWOULDBLOCK
#endif
            ) {
            int wr = ns_wait_one(s->sock, POLLOUT, end);
            if (wr > 0) continue;
            out = wr < 0 ? ns_fail_errno(a, ns_err()) : NS_TIMED_OUT(a);
            break;
        }
        out = (e == NS_E_MSGSIZE) ? NS_FAILED(a, "the datagram is too large") : ns_fail_errno(a, e);
        break;
    }
    freeaddrinfo(res);
    return out;
}

HuaVal hua_net_udp_recv(HuaVal cap, HuaVal id, HuaVal max, HuaVal timeout) {
    int sl = -1;
    NsSlot* s = ns_get(cap, id, &sl);
    int64_t mx = (max.tag == HUA_INT) ? max.as.i : 0;
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    if (!s || s->kind != 3) return NS_CLOSED("no such socket");
    if (mx < 1) return NS_FAILED(s->name, "the read size must be at least 1");
    if (mx > 65507) mx = 65507;
    const char* fn[2] = { "from", "data" };
    if (s->fake) {
        NsDgram* g = s->dq;
        if (!g) return NS_TIMED_OUT(s->name);
        s->dq = g->next;
        if (!s->dq) s->dq_tail = NULL;
        size_t take = g->n < (size_t)mx ? g->n : (size_t)mx;
        HuaVal fv[2] = { hua_text(g->from), hua_bytes_n(g->data, take) };
        free(g->data); free(g);
        return hua_pass(hua_data("net.Datagram", 0, 2, fn, fv, NULL));
    }
#ifdef _WIN32
    size_t rmax = 65507;
    unsigned char* buf = (unsigned char*)malloc(rmax);
#else
    size_t rmax = (size_t)mx;
    unsigned char* buf = (unsigned char*)malloc(rmax);
#endif
    if (!buf) hua_fault("R809", "out of memory");
    int64_t dl = ns_deadline(tmo);
    for (;;) {
        struct sockaddr_storage ss;
#ifdef _WIN32
        int sln = (int)sizeof ss;
#else
        socklen_t sln = (socklen_t)sizeof ss;
#endif
        int r = (int)recvfrom(s->sock, (char*)buf, (int)rmax, 0, (struct sockaddr*)&ss, &sln);
        if (r >= 0) {
            size_t take = ((int64_t)r > mx) ? (size_t)mx : (size_t)r;
            char hb[80] = "", pb[16] = "", from[100];
            if (getnameinfo((struct sockaddr*)&ss, sln, hb, sizeof hb, pb, sizeof pb, NI_NUMERICHOST | NI_NUMERICSERV) != 0) { hb[0] = 0; pb[0] = 0; }
            if (strchr(hb, ':')) snprintf(from, sizeof from, "[%s]:%s", hb, pb); else snprintf(from, sizeof from, "%s:%s", hb, pb);
            HuaVal fv[2] = { hua_text(from), hua_bytes_n(buf, take) };
            free(buf);
            return hua_pass(hua_data("net.Datagram", 0, 2, fn, fv, NULL));
        }
        int e = ns_err();
        if (e == NS_E_INTR) continue;
#ifdef _WIN32
        if (e == WSAECONNRESET) continue;   /* an earlier send was refused: not an error of this socket */
#endif
        if (e == NS_E_AGAIN
#ifndef _WIN32
            || e == EWOULDBLOCK
#endif
            ) {
            int w = ns_wait_one(s->sock, POLLIN, dl);
            if (w > 0) continue;
            free(buf);
            if (w == 0) return NS_TIMED_OUT(s->name);
            return ns_fail_errno(s->name, ns_err());
        }
        free(buf);
        return ns_fail_errno(s->name, e);
    }
}

/* net.wait(ids, timeout_ms) -> the ids ready now: a listener with a connection to accept, a connection with data or an end to
   read, a UDP socket with a datagram. Unknown ids are left out. Blocks until one is ready or the time is up. */
static bool ns_fake_ready(NsSlot* s) {
    if (s->kind == 1) return s->npend > 0;
    if (s->kind == 2) return s->inlen > 0 || s->peer_closed;
    return s->dq != NULL;
}

HuaVal hua_net_wait(HuaVal cap, HuaVal ids, HuaVal timeout) {
    int64_t tmo = (timeout.tag == HUA_INT) ? timeout.as.i : 0;
    HuaVal out = hua_list_new();
    int64_t n = (ids.tag == HUA_LIST && ids.as.l) ? ids.as.l->len : 0;
    if (n > NS_SLOTS) n = NS_SLOTS;
    int64_t dl = ns_deadline(tmo);
    for (;;) {
        ns_pollfd pf[NS_SLOTS];
        int64_t map[NS_SLOTS];
        int np = 0;
        bool any = false;
        for (int64_t i = 0; i < n; i++) {
            HuaVal iv = ids.as.l->items[i];
            NsSlot* s = ns_get(cap, iv, NULL);
            if (!s) continue;
            if (s->fake) { if (ns_fake_ready(s)) { hua_list_add(&out, iv); any = true; } continue; }
            memset(&pf[np], 0, sizeof(pf[np]));
            pf[np].fd = s->sock; pf[np].events = s->pending ? POLLOUT : POLLIN;
            map[np++] = i;
        }
        if (any) return out;
        if (np > 0) {
            int64_t left = dl < 0 ? 100 : dl - rt_mono_ms();
            if (left < 0) left = 0;
            if (left > 100) left = 100;
            int r = ns_poll(pf, np, (int)left);
            if (r > 0) {
                for (int i = 0; i < np; i++)
                    if (pf[i].revents & (POLLIN | POLLOUT | POLLHUP | POLLERR)) hua_list_add(&out, ids.as.l->items[map[i]]);
                return out;
            }
        } else {
            return out;   /* nothing real to wait for, and a fake never really waits */
        }
        if (dl >= 0 && rt_mono_ms() >= dl) return out;
    }
}


/* ---------------------------------------------------------------- the event loop (sys.events, event.fake(clock))
   next(ms) sleeps in ONE system wait until something watched is ready, a timer is due or the time is up, and gives one event.Event.
   A turn looks at every source without waiting (the sources take turns, so a busy one cannot starve the rest), and only when none is ready
   it waits: Linux and macOS in poll, Windows in WaitForMultipleObjects. Readiness is always looked at again after a wait, so what woke it
   never matters and a wake that finds nothing goes back to sleep. sys.events is one loop for the whole program; each fake has its own, moves its
   clock instead of waiting, and may only watch fakes (as a real one only real things). */
enum { EV_NET = 1, EV_PROC, EV_TIMER, EV_SIGNAL, EV_UI, EV_PLUGIN };
static HpSource* hp_source_of(int64_t id);
static int64_t hp_source_count(HpSource* s, bool take);
typedef struct {
    int kind;
    int64_t id;
    bool unknown;           /* the id was not open when it was given: reported once, so the program's next call says why */
    bool told;              /* a program's end, or a stop request, was reported: it is reported once */
    bool ready;             /* EV_NET, real: what the last look at the sockets said */
    int64_t every, due;     /* EV_TIMER, in microseconds */
    HuaVal* from;           /* a fake source: its capability, which must stay alive */
} EvSrc;
typedef struct { EvSrc* src; int n, room, at; int64_t timers; HuaVal* clock; } EvLoop;   /* clock: a fake's; NULL for the real loop */
static EvLoop g_ev;

HuaVal hua_sys_events(void) { return make_cap(CAP_EVENTS); }

HuaVal hua_event_fake(HuaVal clock) {
    if (clock.tag != HUA_CAP || !clock.as.cap->has_fake_ms) hua_fault("R814", "event.fake needs a fake clock: event.fake(time.fake_clock(0))");
    HuaVal v = make_cap(CAP_EVENTS);
    EvLoop* lp = (EvLoop*)xmalloc(sizeof *lp);
    memset(lp, 0, sizeof *lp);
    lp->clock = make_cap_box(clock);
    v.as.cap->ptr = lp;
    v.as.cap->is_fake = true;
    return v;
}

static void ev_loop_gone(HuaCap* c) {
    EvLoop* lp = (EvLoop*)c->ptr;
    if (!lp) return;
    c->ptr = NULL;
    for (int i = 0; i < lp->n; i++) drop_cap_box(lp->src[i].from);
    drop_cap_box(lp->clock);
    xfree(lp->src);
    xfree(lp);
}

static EvLoop* ev_loop(HuaVal cap) {
    if (cap.tag != HUA_CAP || cap.as.cap->kind != CAP_EVENTS) hua_tag_fault("an event loop", cap);
    return cap.as.cap->ptr ? (EvLoop*)cap.as.cap->ptr : &g_ev;
}

static EvSrc* ev_add(EvLoop* lp, int kind, int64_t id) {
    if (lp->n == lp->room) {
        int room = lp->room ? lp->room * 2 : 16;
        size_t was = (size_t)lp->n * sizeof(EvSrc);
        EvSrc* more = (EvSrc*)(lp->clock ? xmalloc((size_t)room * sizeof(EvSrc)) : malloc((size_t)room * sizeof(EvSrc)));   /* the real loop outlives every example */
        if (!more) hua_fault("R809", "out of memory");
        if (was) memcpy(more, lp->src, was);
        if (lp->clock) xfree(lp->src); else free(lp->src);
        lp->src = more;
        lp->room = room;
    }
    EvSrc* s = &lp->src[lp->n++];
    memset(s, 0, sizeof *s);
    s->kind = kind;
    s->id = id;
    return s;
}

static EvSrc* ev_find(EvLoop* lp, int kind, int64_t id) {
    for (int i = 0; i < lp->n; i++) if (lp->src[i].kind == kind && lp->src[i].id == id) return &lp->src[i];
    return NULL;
}

static void ev_same_kind(EvLoop* lp, bool fake, const char* what) {
    char why[160];
    if (fake == (lp->clock != NULL)) return;
    snprintf(why, sizeof why, fake ? "sys.events cannot watch a fake %s: use event.fake(clock)" : "event.fake cannot watch a real %s: use sys.events", what);
    hua_fault("R814", why);
}

HuaVal hua_event_watch_ui(HuaVal cap, HuaVal ui) {
    EvLoop* lp = ev_loop(cap);
    ev_same_kind(lp, g_px_fake, "window");
    if (ev_find(lp, EV_UI, 0)) return hua_nothing();
    EvSrc* s = ev_add(lp, EV_UI, 0);
    s->unknown = !lp->clock && !ui_is_open() && hua_px_event_count() == 0;
    if (lp->clock) s->from = make_cap_box(ui);
    return hua_nothing();
}

HuaVal hua_event_watch_net(HuaVal cap, HuaVal net, HuaVal id) {
    EvLoop* lp = ev_loop(cap);
    ev_same_kind(lp, ns_cap_fake(net), "network");
    if (ev_find(lp, EV_NET, id.as.i)) return hua_nothing();
    EvSrc* s = ev_add(lp, EV_NET, id.as.i);
    s->unknown = !ns_get(net, id, NULL);
    if (lp->clock) s->from = make_cap_box(net);
    return hua_nothing();
}

HuaVal hua_event_watch_proc(HuaVal cap, HuaVal runner, HuaVal id) {
    EvLoop* lp = ev_loop(cap);
    ev_same_kind(lp, runner.tag == HUA_CAP && runner.as.cap->fake_procs != NULL, "runner");
    if (ev_find(lp, EV_PROC, id.as.i)) return hua_nothing();
    EvSrc* s = ev_add(lp, EV_PROC, id.as.i);
    s->unknown = !ps_get(id);
    if (lp->clock) s->from = make_cap_box(runner);
    return hua_nothing();
}

HuaVal hua_event_watch_signal(HuaVal cap, HuaVal watch) {
    EvLoop* lp = ev_loop(cap);
    ev_same_kind(lp, watch.tag == HUA_CAP && watch.as.cap->is_fake, "stop signal");
    if (!lp->clock) {
        if (ev_find(lp, EV_SIGNAL, 0)) return hua_nothing();
        ev_wake_make();
    }
    EvSrc* s = ev_add(lp, EV_SIGNAL, 0);
    if (lp->clock) s->from = make_cap_box(watch);
    return hua_nothing();
}

/* A plugin's source (hp_source_new), by the id its plugin gives. It leaves the loop when the handle that owns it is closed. */
HuaVal hua_event_watch(HuaVal cap, HuaVal id) {
    EvLoop* lp = ev_loop(cap);
    ev_same_kind(lp, false, "plugin source");
    if (ev_find(lp, EV_PLUGIN, id.as.i)) return hua_nothing();
    if (!hp_source_of(id.as.i)) hua_fault("R814", "ev.watch: no open plugin handle has an event source with this id");
    ev_add(lp, EV_PLUGIN, id.as.i);
    return hua_nothing();
}

static int64_t ev_now(EvLoop* lp) { return lp->clock ? hua_clock_mono_us(*lp->clock) : rt_mono_us(); }

/* Every `ms` from now on, until the program ends. One that was missed is not made up for: the next is due at the next multiple. */
HuaVal hua_event_timer(HuaVal cap, HuaVal ms) {
    EvLoop* lp = ev_loop(cap);
    if (ms.as.i < 1 || ms.as.i > 1000LL * 60 * 60 * 24 * 366) hua_fault("R814", "a timer takes 1 millisecond to 366 days");
    EvSrc* s = ev_add(lp, EV_TIMER, ++lp->timers);
    s->every = ms.as.i * 1000;
    s->due = ev_now(lp) + s->every;
    return hua_int(s->id);
}

/* Is there something for the program to take from it now: a whole line, or anything once it has ended? */
static bool ev_proc_output(PsSlot* p) {
    if (p->fake) return !p->adopted && p->fakepos < p->fakelen;
    if (p->adopted || p->len == 0) return false;
    return p->state != 0 || p->len >= PS_BUF_CAP || memchr(p->buf, '\n', p->len) != NULL;
}
static bool ev_proc_ended(PsSlot* p) {
    if (p->state != 0) return true;
    return p->fake && !p->adopted && (!p->rw || p->in_closed);   /* a fake one ends when its output was taken */
}

/* Looks at every source without waiting. Drops what the program closed. */
static void ev_look(EvLoop* lp) {
    int keep = 0, at = 0;
    for (int i = 0; i < lp->n; i++) {
        EvSrc* s = &lp->src[i];
        bool gone = false;
        if (s->kind == EV_NET) gone = !s->unknown && !ns_get_raw(s->id, NULL);
        else if (s->kind == EV_PROC && !s->unknown) {
            PsSlot* p = ps_get(hua_int(s->id));
            if (p) ps_pump(p); else gone = true;
        } else if (s->kind == EV_PLUGIN) gone = !hp_source_of(s->id);
        else if (s->kind == EV_UI && !s->unknown && !lp->clock) {
            ui_pump();
            gone = !ui_is_open() && hua_px_event_count() == 0;
        }
        if (gone) { drop_cap_box(s->from); continue; }
        if (i < lp->at) at++;
        if (keep != i) lp->src[keep] = *s;
        keep++;
    }
    lp->n = keep;
    lp->at = at;
    if (lp->clock) return;
    ns_pollfd pf[NS_SLOTS];
    EvSrc* who[NS_SLOTS];
    int np = 0;
    for (int i = 0; i < lp->n; i++) {
        EvSrc* s = &lp->src[i];
        s->ready = false;
        NsSlot* n = s->kind == EV_NET && !s->unknown ? ns_get_raw(s->id, NULL) : NULL;
        if (!n || np == NS_SLOTS) continue;
        memset(&pf[np], 0, sizeof pf[np]);
        pf[np].fd = n->sock;
        pf[np].events = n->pending ? POLLOUT : POLLIN;
        who[np++] = s;
    }
    if (np > 0 && ns_poll(pf, np, 0) > 0)
        for (int i = 0; i < np; i++) who[i]->ready = pf[i].revents != 0;
}

static bool ev_ready(EvLoop* lp, EvSrc* s, int64_t now) {
    if (s->unknown) return true;
    if (s->kind == EV_NET) return lp->clock ? ns_fake_ready(ns_get_raw(s->id, NULL)) : s->ready;
    if (s->kind == EV_TIMER) return now >= s->due;
    if (s->kind == EV_PLUGIN) return hp_source_count(hp_source_of(s->id), false) > 0;
    if (s->kind == EV_SIGNAL) return !s->told && (s->from ? sig_get(*s->from) : (int)g_sig_which) != 0;
    if (s->kind == EV_UI) return hua_px_event_count() > 0 || (!lp->clock && ui_due_us() == 0);
    PsSlot* p = ps_get(hua_int(s->id));
    return ev_proc_output(p) || (!s->told && ev_proc_ended(p));
}

/* The event of a source that is ready, and what giving it changes. */
static HuaVal ev_give(EvLoop* lp, int i, int64_t now) {
    EvSrc* s = &lp->src[i];
    HuaVal id = hua_int(s->id);
    lp->at = i + 1;
    if (s->kind == EV_TIMER) {
        s->due += ((now - s->due) / s->every + 1) * s->every;
        return hua_choice_named("event.Timer", 3, "id", 1, id);
    }
    if (s->kind == EV_PLUGIN) return hua_choice_named("event.Plugin", 4, "id|count", 2, id, hua_int(hp_source_count(hp_source_of(s->id), true)));
    if (s->kind == EV_SIGNAL) { s->told = true; return hua_choice_of("event.Stop", 5, 0); }
    int kind = s->kind;
    char text[PX_EV_LEN] = "quit";      /* what u.step says of a window that is not open */
    if (kind == EV_UI && !s->unknown && !(lp->clock ? hua_px_event_pop(text, sizeof text) != 0 : ui_take(text))) text[0] = 0;
    if (s->unknown) {
        drop_cap_box(s->from);
        memmove(s, s + 1, (size_t)(lp->n - i - 1) * sizeof *s);
        lp->n--;
        lp->at = i;
    } else if (kind == EV_PROC && ev_proc_ended(ps_get(id))) s->told = true;
    if (kind == EV_UI) return hua_choice_named("event.Ui", 0, "text", 1, hua_text(text));
    if (kind == EV_NET) return hua_choice_named("event.Net", 1, "id", 1, id);
    return hua_choice_named("event.Proc", 2, "id", 1, id);
}

#ifdef HUA_EV_TRACE
static long g_ev_wakes = 0;   /* tests: how often the system wait came back */
static void ev_trace(void) { fprintf(stderr, "ev: wake %ld\n", ++g_ev_wakes); }
#else
#define ev_trace() ((void)0)
#endif

/* The one wait: until something watched may be ready, or `until` (microseconds on rt_mono_us; -1: no limit). */
#ifdef _WIN32
static void ev_wait(EvLoop* lp, int64_t until) {
    static HANDLE net = NULL, out = NULL;   /* one event for all sockets; one for all pipes */
    HANDLE on[MAXIMUM_WAIT_OBJECTS];
    DWORD n = 0;
    bool unseen = false;   /* something here cannot be waited for: look again soon */
    if (!net) { net = CreateEventW(NULL, TRUE, FALSE, NULL); out = CreateEventW(NULL, TRUE, FALSE, NULL); }
    if (!net || !out) { Sleep(5); return; }
    ResetEvent(net);
    ResetEvent(out);
    bool nets = false, outs = false;
    for (int i = 0; i < lp->n; i++) {
        EvSrc* s = &lp->src[i];
        if (s->kind == EV_NET) {
            /* asked anew each time: the system then says at once what is ready already, so nothing is lost since the look */
            NsSlot* k = ns_get_raw(s->id, NULL);
            if (WSAEventSelect(k->sock, net, k->pending ? FD_CONNECT : FD_ACCEPT | FD_READ | FD_CLOSE) == 0) nets = true; else unseen = true;
        } else if (s->kind == EV_PROC) {
            PsSlot* p = ps_get(hua_int(s->id));
            if (p->state == 0) { if (n < MAXIMUM_WAIT_OBJECTS - 5) on[n++] = p->proc; else unseen = true; }
            if (p->rd && !p->told) {
                char none;
                p->told = (OVERLAPPED*)calloc(1, sizeof(OVERLAPPED));
                if (!p->told) { unseen = true; continue; }
                p->told->hEvent = out;
                if (!ReadFile(p->rd, &none, 0, NULL, p->told) && GetLastError() != ERROR_IO_PENDING) { free(p->told); p->told = NULL; unseen = true; }
            }
            if (p->told) outs = true;
        }
    }
    /* starting a read clears `out`, also when an earlier one had just ended: see for each whether it is over */
    bool over = false;
    for (int i = 0; outs && i < lp->n; i++) {
        PsSlot* p = lp->src[i].kind == EV_PROC ? ps_get(hua_int(lp->src[i].id)) : NULL;
        if (p && p->told && HasOverlappedIoCompleted(p->told)) { free(p->told); p->told = NULL; over = true; }
    }
    if (over) return;
    if (nets) on[n++] = net;
    if (outs) on[n++] = out;
    if (g_ev_wake) on[n++] = g_ev_wake;
    if (g_px_new && ev_find(lp, EV_UI, 0)) on[n++] = g_px_new;
    int64_t left = until < 0 ? -1 : until - rt_mono_us();
    if (until >= 0 && left <= 0) return;
    if (unseen && (left < 0 || left > 20000)) left = 20000;
    if (left >= 0) {
        HANDLE t = rt_tick_in(left);
        if (!t) { Sleep(5); return; }
        on[n++] = t;
    }
    if (WaitForMultipleObjects(n, on, FALSE, INFINITE) == WAIT_FAILED) Sleep(5);
    ev_trace();
}
#else
static void ev_wait(EvLoop* lp, int64_t until) {
    static struct pollfd* pf = NULL;
    static int room = 0;
    int n = 0;
    bool unseen = false;   /* a program whose end the system cannot tell us: look again soon */
    if (lp->n * 2 + 2 > room) {
        room = lp->n * 2 + 32;
        pf = (struct pollfd*)realloc(pf, (size_t)room * sizeof *pf);
        if (!pf) hua_fault("R809", "out of memory");
    }
#define EV_FD(f, e) (pf[n].fd = (f), pf[n].events = (e), pf[n].revents = 0, n++)
    for (int i = 0; i < lp->n; i++) {
        EvSrc* s = &lp->src[i];
        if (s->kind == EV_NET) {
            NsSlot* k = ns_get_raw(s->id, NULL);
            EV_FD(k->sock, k->pending ? POLLOUT : POLLIN);
        } else if (s->kind == EV_PROC) {
            PsSlot* p = ps_get(hua_int(s->id));
            if (p->adopted) {
                if (p->state == 0) { if (p->fd >= 0) EV_FD(p->fd, POLLIN); else unseen = true; }
                continue;
            }
            if (p->fd >= 0) EV_FD(p->fd, POLLIN);
            if (p->state != 0) continue;
            if (p->end_fd == 0) {
                int fd = ad_watch(p->pid);
                if (fd == -2) return;   /* it has just ended: the next look finds it */
                if (fd >= 0) fcntl(fd, F_SETFD, FD_CLOEXEC);
                p->end_fd = fd < 0 ? -1 : fd + 1;
            }
            if (p->end_fd > 0) EV_FD(p->end_fd - 1, POLLIN); else unseen = true;
        }
    }
    if (g_ev_wake[0] >= 0) EV_FD(g_ev_wake[0], POLLIN);
#undef EV_FD
    int64_t left = until < 0 ? -1 : until - rt_mono_us();
    if (until >= 0 && left <= 0) return;
    if (unseen && (left < 0 || left > 20000)) left = 20000;
    if (ev_find(lp, EV_UI, 0)) be_wait(pf, n, left);
    else poll(pf, (nfds_t)n, left < 0 ? -1 : left > 2000000000LL ? 2000000 : (int)((left + 999) / 1000));
    ev_trace();
    char junk[64];
    while (g_ev_wake[0] >= 0 && read(g_ev_wake[0], junk, sizeof junk) > 0) {}
}
#endif

HuaVal hua_event_next(HuaVal cap, HuaVal ms) {
    EvLoop* lp = ev_loop(cap);
    int64_t now = ev_now(lp);
    int64_t until = ms.as.i < 0 ? -1 : now + (ms.as.i > 1000000000000LL ? 1000000000000LL : ms.as.i) * 1000;
    for (;;) {
        rt_stop_point();
        ev_look(lp);
        now = ev_now(lp);
        if (lp->at >= lp->n) lp->at = 0;
        int64_t first = until;
        for (int k = 0; k < lp->n; k++) {
            int i = (lp->at + k) % lp->n;
            if (ev_ready(lp, &lp->src[i], now)) return ev_give(lp, i, now);
            if (lp->src[i].kind == EV_TIMER && (first < 0 || lp->src[i].due < first)) first = lp->src[i].due;
            if (lp->src[i].kind == EV_UI && !lp->clock) {
                int64_t due = ui_due_us();
                if (due >= 0 && (first < 0 || now + due < first)) first = now + due;
            }
        }
        if (until >= 0 && now >= until) return hua_choice_of("event.Idle", 6, 0);
        if (until < 0 && lp->n == 0) hua_fault("R814", "event.next(-1) would wait for ever: nothing is watched (or all of it was closed) and there is no timer");
        if (!lp->clock) { ev_wait(lp, first); continue; }
        if (first < 0) return hua_choice_of("event.Idle", 6, 0);   /* nothing outside a fake can make anything ready */
        hua_clock_sleep(*lp->clock, (first - now + 999) / 1000);
    }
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

static const uint32_t H1IV[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
static void h_sha1_block(uint32_t h[5], const uint8_t* p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[4*i] << 24) | ((uint32_t)p[4*i+1] << 16) | ((uint32_t)p[4*i+2] << 8) | p[4*i+3];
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
static void h_sha1(const uint8_t* m, size_t n, uint8_t out[20]) {
    uint32_t h[5];
    memcpy(h, H1IV, sizeof(h));
    size_t tn; uint8_t* p = h_pad(m, n, 64, 8, &tn);
    for (size_t off = 0; off < tn; off += 64) h_sha1_block(h, p + off);
    xfree(p);
    for (int i = 0; i < 5; i++) { out[4*i] = (uint8_t)(h[i] >> 24); out[4*i+1] = (uint8_t)(h[i] >> 16); out[4*i+2] = (uint8_t)(h[i] >> 8); out[4*i+3] = (uint8_t)h[i]; }
}

static const uint32_t H256K[64] = {
0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2 };

static const uint32_t H256IV[8] = { 0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u };
#ifdef HUA_SHA_X86
/* Four rounds (number i of 16). m0 holds this group's message words; m1 (the next) and m3 (the last) are worked on early. */
#define H_SHA_Q(i, m0, m1, m3) \
    do { \
        __m128i msg = _mm_add_epi32(m0, _mm_loadu_si128((const __m128i*)&H256K[4 * (i)])); \
        cdgh = _mm_sha256rnds2_epu32(cdgh, abef, msg); \
        if ((i) >= 3 && (i) < 15) m1 = _mm_sha256msg2_epu32(_mm_add_epi32(m1, _mm_alignr_epi8(m0, m3, 4)), m0); \
        abef = _mm_sha256rnds2_epu32(abef, cdgh, _mm_shuffle_epi32(msg, 0x0E)); \
        if ((i) >= 1 && (i) < 13) m3 = _mm_sha256msg1_epu32(m3, m0); \
    } while (0)
HUA_SHA_TARGET static void h_sha256_block_hw(uint32_t h[8], const uint8_t* p) {
    const __m128i swap = _mm_set_epi64x(0x0c0d0e0f08090a0bLL, 0x0405060700010203LL);
    __m128i t = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i*)&h[0]), 0xB1);
    __m128i cdgh = _mm_shuffle_epi32(_mm_loadu_si128((const __m128i*)&h[4]), 0x1B);
    __m128i abef = _mm_alignr_epi8(t, cdgh, 8);
    cdgh = _mm_blend_epi16(cdgh, t, 0xF0);
    __m128i abef0 = abef, cdgh0 = cdgh;
    __m128i a = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 0)), swap);
    __m128i b = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 16)), swap);
    __m128i c = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 32)), swap);
    __m128i d = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i*)(p + 48)), swap);
    H_SHA_Q(0, a, b, d);  H_SHA_Q(1, b, c, a);  H_SHA_Q(2, c, d, b);  H_SHA_Q(3, d, a, c);
    H_SHA_Q(4, a, b, d);  H_SHA_Q(5, b, c, a);  H_SHA_Q(6, c, d, b);  H_SHA_Q(7, d, a, c);
    H_SHA_Q(8, a, b, d);  H_SHA_Q(9, b, c, a);  H_SHA_Q(10, c, d, b); H_SHA_Q(11, d, a, c);
    H_SHA_Q(12, a, b, d); H_SHA_Q(13, b, c, a); H_SHA_Q(14, c, d, b); H_SHA_Q(15, d, a, c);
    abef = _mm_add_epi32(abef, abef0);
    cdgh = _mm_add_epi32(cdgh, cdgh0);
    t = _mm_shuffle_epi32(abef, 0x1B);
    cdgh = _mm_shuffle_epi32(cdgh, 0xB1);
    _mm_storeu_si128((__m128i*)&h[0], _mm_blend_epi16(t, cdgh, 0xF0));
    _mm_storeu_si128((__m128i*)&h[4], _mm_alignr_epi8(cdgh, t, 8));
}
/* CPUID: SSSE3 and SSE4.1 (leaf 1), and the SHA instructions (leaf 7). */
static int h_sha_cpu(void) {
    unsigned c1, b7;
#if defined(__GNUC__) || defined(__clang__)
    unsigned a1, b1, d1, a7, c7, d7;
    if (__get_cpuid_max(0, NULL) < 7) return 0;
    __cpuid_count(1, 0, a1, b1, c1, d1);
    __cpuid_count(7, 0, a7, b7, c7, d7);
#else
    int r[4];
    __cpuid(r, 0);
    if (r[0] < 7) return 0;
    __cpuidex(r, 1, 0); c1 = (unsigned)r[2];
    __cpuidex(r, 7, 0); b7 = (unsigned)r[1];
#endif
    return (c1 & (1u << 9)) && (c1 & (1u << 19)) && (b7 & (1u << 29));
}
#elif defined(HUA_SHA_ARM)
static void h_sha256_block_hw(uint32_t h[8], const uint8_t* p) {
    uint32x4_t abcd = vld1q_u32(&h[0]), efgh = vld1q_u32(&h[4]), abcd0 = abcd, efgh0 = efgh;
    uint32x4_t m[4];
    for (int i = 0; i < 4; i++) m[i] = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 16 * i)));
    for (int i = 0; i < 16; i++) {
        uint32x4_t k = vaddq_u32(m[i & 3], vld1q_u32(&H256K[4 * i]));
        if (i < 12) m[i & 3] = vsha256su1q_u32(vsha256su0q_u32(m[i & 3], m[(i + 1) & 3]), m[(i + 2) & 3], m[(i + 3) & 3]);
        uint32x4_t t = abcd;
        abcd = vsha256hq_u32(abcd, efgh, k);
        efgh = vsha256h2q_u32(efgh, t, k);
    }
    vst1q_u32(&h[0], vaddq_u32(abcd, abcd0));
    vst1q_u32(&h[4], vaddq_u32(efgh, efgh0));
}
static int h_sha_cpu(void) { return 1; }   /* the build already targets a processor that has them */
#endif
#if defined(HUA_SHA_X86) || defined(HUA_SHA_ARM)
/* 1: use the instructions. Looked up once; HUA_SHA_PLAIN=1 keeps the plain C rounds (the tests run both). */
static int h_sha_use(void) {
    static volatile int use = -1;
    if (use < 0) {
        const char* e = getenv("HUA_SHA_PLAIN");
        use = (!(e && e[0] == '1') && h_sha_cpu()) ? 1 : 0;
    }
    return use;
}
#endif
/* One 64-byte block into the state h. */
static void h_sha256_block(uint32_t h[8], const uint8_t* p) {
#if defined(HUA_SHA_X86) || defined(HUA_SHA_ARM)
    if (h_sha_use()) { h_sha256_block_hw(h, p); return; }
#endif
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[4*i] << 24) | ((uint32_t)p[4*i+1] << 16) | ((uint32_t)p[4*i+2] << 8) | p[4*i+3];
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
static void h_sha256_out(const uint32_t h[8], uint8_t out[32]) {
    for (int i = 0; i < 8; i++) { out[4*i] = (uint8_t)(h[i] >> 24); out[4*i+1] = (uint8_t)(h[i] >> 16); out[4*i+2] = (uint8_t)(h[i] >> 8); out[4*i+3] = (uint8_t)h[i]; }
}
static void h_sha256(const uint8_t* m, size_t n, uint8_t out[32]) {
    uint32_t h[8];
    memcpy(h, H256IV, sizeof(h));
    size_t tn; uint8_t* p = h_pad(m, n, 64, 8, &tn);
    for (size_t off = 0; off < tn; off += 64) h_sha256_block(h, p + off);
    xfree(p);
    h_sha256_out(h, out);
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

static const uint64_t H512IV[8] = { 0x6a09e667f3bcc908ULL,0xbb67ae8584caa73bULL,0x3c6ef372fe94f82bULL,0xa54ff53a5f1d36f1ULL,
                                    0x510e527fade682d1ULL,0x9b05688c2b3e6c1fULL,0x1f83d9abfb41bd6bULL,0x5be0cd19137e2179ULL };
static const uint64_t H384IV[8] = { 0xcbbb9d5dc1059ed8ULL,0x629a292a367cd507ULL,0x9159015a3070dd17ULL,0x152fecd8f70e5939ULL,
                                    0x67332667ffc00b31ULL,0x8eb44a8768581511ULL,0xdb0c2e0d64f98fa7ULL,0x47b5481dbefa4fa4ULL };

/* SHA-512 compression with the given initial value; writes the full 64 bytes (SHA-384 keeps the first 48). */
static void h_sha512_block(uint64_t h[8], const uint8_t* p) {
    uint64_t w[80];
    for (int i = 0; i < 16; i++) {
        uint64_t v = 0;
        for (int j = 0; j < 8; j++) v = (v << 8) | p[8*i + j];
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
static void h_sha512_iv(const uint64_t* iv, const uint8_t* m, size_t n, uint8_t out[64]) {
    uint64_t h[8];
    memcpy(h, iv, sizeof(h));
    size_t tn; uint8_t* p = h_pad(m, n, 128, 16, &tn);
    for (size_t off = 0; off < tn; off += 128) h_sha512_block(h, p + off);
    xfree(p);
    for (int i = 0; i < 8; i++) for (int j = 0; j < 8; j++) out[8*i + j] = (uint8_t)(h[i] >> (56 - 8*j));
}
static void h_sha512(const uint8_t* m, size_t n, uint8_t out[64]) { h_sha512_iv(H512IV, m, n, out); }
static void h_sha384(const uint8_t* m, size_t n, uint8_t out[48]) { uint8_t d[64]; h_sha512_iv(H384IV, m, n, d); memcpy(out, d, 48); }

static HuaVal h_digest(HuaVal txt, int which) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    size_t n = strlen(s);
    if (txt.tag == HUA_BYTES && txt.as.y) { s = (const char*)txt.as.y->data; n = (size_t)txt.as.y->len; }
    uint8_t d[64]; size_t dn;
    if (which == 1) { h_sha1((const uint8_t*)s, n, d); dn = 20; }
    else if (which == 384) { h_sha384((const uint8_t*)s, n, d); dn = 48; }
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
HuaVal hua_hash_sha384(HuaVal txt) { return h_digest(txt, 384); }
HuaVal hua_hash_sha512(HuaVal txt) { return h_digest(txt, 512); }

/* The raw digest (Bytes) and HMAC-SHA256 (RFC 2104). Text and Bytes arguments are read as their bytes. */
static void h_arg(HuaVal v, const uint8_t** p, size_t* n) {
    if (v.tag == HUA_BYTES && v.as.y) { *p = v.as.y->data; *n = (size_t)v.as.y->len; return; }
    const char* s = (v.tag == HUA_TEXT && v.as.t) ? v.as.t : "";
    *p = (const uint8_t*)s; *n = strlen(s);
}

HuaVal hua_hash_sha1_raw(HuaVal txt) {
    const uint8_t* p; size_t n; uint8_t d[20];
    h_arg(txt, &p, &n); h_sha1(p, n, d);
    return hua_bytes_n(d, 20);
}
HuaVal hua_hash_sha256_raw(HuaVal txt) {
    const uint8_t* p; size_t n; uint8_t d[32];
    h_arg(txt, &p, &n); h_sha256(p, n, d);
    return hua_bytes_n(d, 32);
}
HuaVal hua_hash_sha384_raw(HuaVal txt) {
    const uint8_t* p; size_t n; uint8_t d[48];
    h_arg(txt, &p, &n); h_sha384(p, n, d);
    return hua_bytes_n(d, 48);
}
HuaVal hua_hash_sha512_raw(HuaVal txt) {
    const uint8_t* p; size_t n; uint8_t d[64];
    h_arg(txt, &p, &n); h_sha512(p, n, d);
    return hua_bytes_n(d, 64);
}

/* HMAC (RFC 2104) over SHA-1 (which 1, 64-byte block), SHA-256 (256, 64) or SHA-384 / SHA-512 (384 / 512, 128-byte block). */
static size_t h_dlen(int which) { return which == 1 ? 20 : which == 256 ? 32 : which == 384 ? 48 : 64; }
static void h_dig(int which, const uint8_t* m, size_t n, uint8_t* out) {
    if (which == 1) h_sha1(m, n, out);
    else if (which == 256) h_sha256(m, n, out);
    else if (which == 384) h_sha384(m, n, out);
    else h_sha512(m, n, out);
}
static void h_hmac(int which, const uint8_t* key, size_t kn, const uint8_t* msg, size_t mn, uint8_t* out) {
    size_t bs = (which == 384 || which == 512) ? 128 : 64, dl = h_dlen(which);
    uint8_t k[128];
    memset(k, 0, sizeof(k));
    if (kn > bs) h_dig(which, key, kn, k);
    else if (kn) memcpy(k, key, kn);
    uint8_t* buf = (uint8_t*)xmalloc(bs + mn + 1);
    for (size_t i = 0; i < bs; i++) buf[i] = k[i] ^ 0x36;
    if (mn) memcpy(buf + bs, msg, mn);
    uint8_t inner[64];
    h_dig(which, buf, bs + mn, inner);
    xfree(buf);
    uint8_t ob[128 + 64];
    for (size_t i = 0; i < bs; i++) ob[i] = k[i] ^ 0x5c;
    memcpy(ob + bs, inner, dl);
    h_dig(which, ob, bs + dl, out);
}
static void h_hmac_sha256(const uint8_t* key, size_t kn, const uint8_t* msg, size_t mn, uint8_t out[32]) { h_hmac(256, key, kn, msg, mn, out); }

static HuaVal h_hmac_hex(int which, HuaVal key, HuaVal msg) {
    const uint8_t *kp, *mp; size_t kn, mn; uint8_t d[64];
    h_arg(key, &kp, &kn); h_arg(msg, &mp, &mn);
    h_hmac(which, kp, kn, mp, mn, d);
    SB sb = {0};
    h_hex(&sb, d, h_dlen(which));
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}
static HuaVal h_hmac_raw(int which, HuaVal key, HuaVal msg) {
    const uint8_t *kp, *mp; size_t kn, mn; uint8_t d[64];
    h_arg(key, &kp, &kn); h_arg(msg, &mp, &mn);
    h_hmac(which, kp, kn, mp, mn, d);
    return hua_bytes_n(d, h_dlen(which));
}
HuaVal hua_hash_hmac_sha1(HuaVal key, HuaVal msg) { return h_hmac_hex(1, key, msg); }
HuaVal hua_hash_hmac_sha384(HuaVal key, HuaVal msg) { return h_hmac_hex(384, key, msg); }
HuaVal hua_hash_hmac_sha512(HuaVal key, HuaVal msg) { return h_hmac_hex(512, key, msg); }
HuaVal hua_hash_hmac_sha1_raw(HuaVal key, HuaVal msg) { return h_hmac_raw(1, key, msg); }
HuaVal hua_hash_hmac_sha384_raw(HuaVal key, HuaVal msg) { return h_hmac_raw(384, key, msg); }
HuaVal hua_hash_hmac_sha512_raw(HuaVal key, HuaVal msg) { return h_hmac_raw(512, key, msg); }

HuaVal hua_hash_hmac_sha256_raw(HuaVal key, HuaVal msg) {
    const uint8_t *kp, *mp; size_t kn, mn; uint8_t d[32];
    h_arg(key, &kp, &kn); h_arg(msg, &mp, &mn);
    h_hmac_sha256(kp, kn, mp, mn, d);
    return hua_bytes_n(d, 32);
}

HuaVal hua_hash_hmac_sha256(HuaVal key, HuaVal msg) {
    const uint8_t *kp, *mp; size_t kn, mn; uint8_t d[32];
    h_arg(key, &kp, &kn); h_arg(msg, &mp, &mn);
    h_hmac_sha256(kp, kn, mp, mn, d);
    SB sb = {0};
    h_hex(&sb, d, 32);
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}

/* hash.pbkdf2_sha256 (RFC 8018, HMAC-SHA256): `len` bytes of key from password and salt. The two HMAC pad states are worked
   out once, so each round is two compressions. rounds or len below 1 is R814; len above 1048576 is R809. */
#define HUA_PBKDF2_MAX 1048576
static uint8_t* h_pbkdf2(HuaVal password, HuaVal salt, HuaVal roundsv, HuaVal lenv) {
    const uint8_t *kp, *sp; size_t kn, sn;
    h_arg(password, &kp, &kn); h_arg(salt, &sp, &sn);
    int64_t rounds = roundsv.as.i, len = lenv.as.i;
    if (rounds < 1) hua_fault("R814", "hash.pbkdf2_sha256 needs rounds of 1 or more");
    if (len < 1) hua_fault("R814", "hash.pbkdf2_sha256 needs a len of 1 or more");
    if (len > HUA_PBKDF2_MAX) hua_fault("R809", "key too long (hash.pbkdf2_sha256 len above 1048576)");
    uint8_t k[64];
    memset(k, 0, sizeof(k));
    if (kn > 64) h_sha256(kp, kn, k);
    else if (kn) memcpy(k, kp, kn);
    uint8_t pad[64];
    uint32_t in0[8], out0[8];
    memcpy(in0, H256IV, sizeof(in0)); memcpy(out0, H256IV, sizeof(out0));
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    h_sha256_block(in0, pad);
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    h_sha256_block(out0, pad);
    uint8_t* out = (uint8_t*)xmalloc((size_t)len);
    uint8_t* first = (uint8_t*)xmalloc(sn + 4);
    if (sn) memcpy(first, sp, sn);
    uint8_t blk[64];   /* a 32-byte message after the 64-byte pad block: its padding and bit length are fixed */
    memset(blk, 0, sizeof(blk));
    blk[32] = 0x80; blk[62] = 0x03;
    size_t done = 0;
    for (uint32_t idx = 1; done < (size_t)len; idx++) {
        for (int i = 0; i < 4; i++) first[sn + i] = (uint8_t)(idx >> (24 - 8 * i));
        uint8_t u[32], t[32];
        h_hmac_sha256(kp, kn, first, sn + 4, u);
        memcpy(t, u, 32);
        for (int64_t r = 1; r < rounds; r++) {
            uint32_t h[8];
            if (r % 128 == 0) hua_fuzz_step();
            memcpy(blk, u, 32);
            memcpy(h, in0, sizeof(h)); h_sha256_block(h, blk); h_sha256_out(h, u);
            memcpy(blk, u, 32);
            memcpy(h, out0, sizeof(h)); h_sha256_block(h, blk); h_sha256_out(h, u);
            for (int i = 0; i < 32; i++) t[i] ^= u[i];
        }
        size_t take = (size_t)len - done < 32 ? (size_t)len - done : 32;
        memcpy(out + done, t, take);
        done += take;
    }
    xfree(first);
    return out;
}
HuaVal hua_hash_pbkdf2_sha256_raw(HuaVal password, HuaVal salt, HuaVal rounds, HuaVal len) {
    uint8_t* key = h_pbkdf2(password, salt, rounds, len);
    HuaVal r = hua_bytes_n(key, (size_t)len.as.i);
    xfree(key);
    return r;
}
HuaVal hua_hash_pbkdf2_sha256(HuaVal password, HuaVal salt, HuaVal rounds, HuaVal len) {
    uint8_t* key = h_pbkdf2(password, salt, rounds, len);
    SB sb = {0};
    h_hex(&sb, key, (size_t)len.as.i);
    xfree(key);
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}

/* hash.same(a, b): every byte of equal-length inputs is read whatever they hold, so the time does not say where they differ.
   Different lengths are false at once (the length is not kept secret). */
HuaVal hua_hash_same(HuaVal a, HuaVal b) {
    const uint8_t *ap, *bp; size_t an, bn;
    h_arg(a, &ap, &an); h_arg(b, &bp, &bn);
    if (an != bn) return hua_bool(false);
    volatile uint8_t diff = 0;
    for (size_t i = 0; i < an; i++) diff |= (uint8_t)(ap[i] ^ bp[i]);
    return hua_bool(diff == 0);
}

/* hash.State (hash.start / start_hmac / add / done): a record "hash.State" whose one field is Bytes holding this struct, so it
   copies, is freed and is shared like any value. add makes a new one; done works on a copy. The HMAC key pad is inside: nothing
   prints it (show_val) and the checker gives no way to the field. */
typedef struct {
    uint32_t which;          /* 1, 256, 384 or 512 */
    uint32_t hmac;
    uint32_t nbuf;
    uint64_t total;          /* bytes hashed, the HMAC inner key block included */
    union { uint32_t w[8]; uint64_t d[8]; } h;
    uint8_t buf[128];
    uint8_t okey[128];       /* key xor 0x5c, for HMAC */
} HState;

static size_t h_block(int which) { return (which == 384 || which == 512) ? 128 : 64; }
static void h_state_init(HState* s, int which) {
    memset(s, 0, sizeof(*s));
    s->which = (uint32_t)which;
    if (which == 1) memcpy(s->h.w, H1IV, sizeof(H1IV));
    else if (which == 256) memcpy(s->h.w, H256IV, sizeof(H256IV));
    else memcpy(s->h.d, which == 384 ? H384IV : H512IV, sizeof(s->h.d));
}
static void h_state_block(HState* s, const uint8_t* p) {
    if (s->which == 1) h_sha1_block(s->h.w, p);
    else if (s->which == 256) h_sha256_block(s->h.w, p);
    else h_sha512_block(s->h.d, p);
}
static void h_state_add(HState* s, const uint8_t* p, size_t n) {
    size_t bs = h_block((int)s->which);
    s->total += n;
    if (s->nbuf && n) {
        size_t k = bs - s->nbuf < n ? bs - s->nbuf : n;
        memcpy(s->buf + s->nbuf, p, k);
        s->nbuf += (uint32_t)k; p += k; n -= k;
        if (s->nbuf == bs) { h_state_block(s, s->buf); s->nbuf = 0; }
    }
    while (n >= bs) { h_state_block(s, p); p += bs; n -= bs; }
    if (n) { memcpy(s->buf, p, n); s->nbuf = (uint32_t)n; }
}
/* Pads and finishes a copy of the plain hash in s. */
static void h_state_digest(HState s, uint8_t* out) {
    size_t bs = h_block((int)s.which), lb = bs == 128 ? 16 : 8;
    uint8_t tail[256];
    memset(tail, 0, sizeof(tail));
    memcpy(tail, s.buf, s.nbuf);
    tail[s.nbuf] = 0x80;
    size_t tn = s.nbuf + 1 + lb > bs ? 2 * bs : bs;
    uint64_t bits = s.total * 8u;
    for (int i = 0; i < 8; i++) tail[tn - 1 - i] = (uint8_t)(bits >> (8 * i));
    for (size_t off = 0; off < tn; off += bs) h_state_block(&s, tail + off);
    if (s.which == 1 || s.which == 256) {
        for (size_t i = 0; i < h_dlen((int)s.which); i++) out[i] = (uint8_t)(s.h.w[i / 4] >> (24 - 8 * (i % 4)));
    } else {
        for (size_t i = 0; i < h_dlen((int)s.which); i++) out[i] = (uint8_t)(s.h.d[i / 8] >> (56 - 8 * (i % 8)));
    }
}
static int h_kind(HuaVal kind) {
    const char* k = (kind.tag == HUA_TEXT && kind.as.t) ? kind.as.t : "";
    if (strcmp(k, "sha1") == 0) return 1;
    if (strcmp(k, "sha256") == 0) return 256;
    if (strcmp(k, "sha384") == 0) return 384;
    if (strcmp(k, "sha512") == 0) return 512;
    char msg[96];
    snprintf(msg, sizeof(msg), "hash: unknown kind \"%.40s\"", k);
    hua_fault("R814", msg);
    return 0;
}
static HuaVal h_state_val(const HState* s) {
    return hua_data_of("hash.State", 0LL, 1LL, "state", hua_bytes_n((const uint8_t*)s, sizeof(*s)));
}
static HState h_state_of(HuaVal v) {
    HState s;
    if (v.tag != HUA_DATA || v.as.d->count != 1 || v.as.d->fields[0].tag != HUA_BYTES || (size_t)v.as.d->fields[0].as.y->len != sizeof(s))
        hua_fault("R809", "not a hash.State");
    memcpy(&s, v.as.d->fields[0].as.y->data, sizeof(s));
    return s;
}
HuaVal hua_hash_start(HuaVal kind) {
    HState s;
    h_state_init(&s, h_kind(kind));
    return h_state_val(&s);
}
HuaVal hua_hash_start_hmac(HuaVal kind, HuaVal key) {
    int which = h_kind(kind);
    size_t bs = h_block(which);
    const uint8_t* kp; size_t kn;
    h_arg(key, &kp, &kn);
    uint8_t k[128], pad[128];
    memset(k, 0, sizeof(k));
    if (kn > bs) h_dig(which, kp, kn, k);
    else if (kn) memcpy(k, kp, kn);
    HState s;
    h_state_init(&s, which);
    for (size_t i = 0; i < bs; i++) pad[i] = k[i] ^ 0x36;
    h_state_add(&s, pad, bs);
    s.hmac = 1;
    for (size_t i = 0; i < bs; i++) s.okey[i] = k[i] ^ 0x5c;
    return h_state_val(&s);
}
HuaVal hua_hash_add(HuaVal state, HuaVal data) {
    HState s = h_state_of(state);
    const uint8_t* p; size_t n;
    h_arg(data, &p, &n);
    h_state_add(&s, p, n);
    return h_state_val(&s);
}
static size_t h_state_final(HuaVal state, uint8_t out[64]) {
    HState s = h_state_of(state);
    int which = (int)s.which;
    h_state_digest(s, out);
    if (s.hmac) {
        HState o;
        h_state_init(&o, which);
        h_state_add(&o, s.okey, h_block(which));
        h_state_add(&o, out, h_dlen(which));
        h_state_digest(o, out);
    }
    return h_dlen(which);
}
HuaVal hua_hash_done(HuaVal state) {
    uint8_t d[64];
    size_t n = h_state_final(state, d);
    SB sb = {0};
    h_hex(&sb, d, n);
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    return out;
}
HuaVal hua_hash_done_raw(HuaVal state) {
    uint8_t d[64];
    size_t n = h_state_final(state, d);
    return hua_bytes_n(d, n);
}
/* Text(st): the kind and the number of bytes added, never the inner state or the key. */
static void h_state_show(SB* sb, HuaVal v) {
    HState s = h_state_of(v);
    uint64_t added = s.total - (s.hmac ? h_block((int)s.which) : 0);
    char msg[96];
    snprintf(msg, sizeof(msg), "hash.State(sha%u, %llu bytes)", (unsigned)s.which, (unsigned long long)added);
    sb_str(sb, msg);
}

/* ---------------------------------------------------------------- base64
   base64.encode(text): standard alphabet with = padding, of the text's UTF-8 bytes.
   base64.decode(text): the decoded text, or absent when the input is not valid base64 (whitespace is
   ignored) or the bytes are not valid UTF-8 text without a NUL byte. */
static const char B64A[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

HuaVal hua_base64_encode(HuaVal txt) {
    const unsigned char* s = (const unsigned char*)((txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "");
    size_t n = strlen((const char*)s);
    if (txt.tag == HUA_BYTES && txt.as.y) { s = txt.as.y->data; n = (size_t)txt.as.y->len; }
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

/* The bytes of a base64 text (whitespace ignored), or NULL when it is not valid base64. The caller frees *out (xfree). */
static unsigned char* b64_decode_raw(const char* s, size_t* out_n) {
    unsigned char* out = (unsigned char*)xmalloc(strlen(s) / 4 * 3 + 4);
    size_t on = 0;
    uint32_t acc = 0; int bits = 0, pad = 0;
    for (const char* p = s; *p; p++) {
        char c = *p;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        if (c == '=') { pad++; continue; }
        if (pad) { xfree(out); return NULL; }
        const char* q = strchr(B64A, c);
        if (!q || !c) { xfree(out); return NULL; }
        acc = (acc << 6) | (uint32_t)(q - B64A);
        bits += 6;
        if (bits >= 8) { bits -= 8; out[on++] = (unsigned char)((acc >> bits) & 0xFF); }
    }
    if (pad > 2 || (bits != 0 && (acc & ((1u << bits) - 1)) != 0) || (bits == 6)) { xfree(out); return NULL; }
    *out_n = on;
    return out;
}

HuaVal hua_base64_decode(HuaVal txt) {
    const char* s = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    size_t on = 0;
    unsigned char* out = b64_decode_raw(s, &on);
    if (!out) return hua_absent();
    if (!b64_valid_utf8(out, on)) { xfree(out); return hua_absent(); }
    out[on] = 0;
    HuaVal r = hua_hold(hua_text((const char*)out));
    xfree(out);
    return r;
}

/* base64.decode_bytes(text): the decoded Bytes (any byte values, NUL included), or Absent when the input is not valid base64 */
HuaVal hua_base64_decode_bytes(HuaVal txt) {
    NEED_TEXT(txt);
    size_t on = 0;
    unsigned char* out = b64_decode_raw(txt.as.t, &on);
    if (!out) return hua_absent();
    HuaVal r = hua_hold(hua_bytes_n(out, on));
    xfree(out);
    return r;
}

/* ---------------------------------------------------------------- math
   math.*: functions on Float, from hua_math.h (never the system library, whose last digit differs between systems; sqrt, floor,
   ceil, round and fabs are exact everywhere and stay). A result that is not a number is never returned: a domain error is fault R814,
   an infinite result is R806 (hua_fcheck), an Int that does not fit is R801. Int arguments are widened to Float. */
#define MATH_DOMAIN(cond, what) do { if (cond) hua_fault("R814", "math domain error: " what); } while (0)

/* hua_as_float with the usual case inline: a call would copy the whole HuaVal first, which costs more than the function itself */
static inline double math_arg(HuaVal v) { return v.tag == HUA_FLOAT ? v.as.f : hua_as_float(v); }
/* A checked Float result, written straight into the caller's HuaVal: gcc builds huaT_float's in pieces on the stack and then
   copies it 16 bytes at a time, which waits for the pieces. MSVC does the same with this form, but not with huaT_float. */
static inline HuaVal math_float(double f) {
#if defined(_MSC_VER) && !defined(__clang__)
    return huaT_float(hua_fcheck(f));
#else
    f = hua_fcheck(f);
    return (HuaVal){ .tag = HUA_FLOAT, .as = { .f = f } };
#endif
}
HuaVal hua_math_pi(void) { return hua_float(3.14159265358979323846); }
HuaVal hua_math_e(void) { return hua_float(2.71828182845904523536); }
HuaVal hua_math_pow(HuaVal x, HuaVal y) {
    double a = math_arg(x), b = math_arg(y);
    double r = hua_m_pow(a, b);
    if (!isfinite(r)) {   /* zero to a negative power is infinite */
        MATH_DOMAIN(isnan(r), "pow has no real result (negative base with a fractional exponent)");
        MATH_DOMAIN(a == 0.0 && b < 0.0, "pow of zero with a negative exponent");
    }
    return math_float(r);
}
HuaVal hua_math_sqrt(HuaVal x) {
    double a = math_arg(x);
    MATH_DOMAIN(a < 0.0, "sqrt of a negative number");
    return math_float(sqrt(a));
}
HuaVal hua_math_exp(HuaVal x) { return math_float(hua_m_exp(math_arg(x))); }
HuaVal hua_math_log(HuaVal x) {
    double a = math_arg(x);
    double r = hua_m_log(a);
    if (!isfinite(r)) MATH_DOMAIN(a <= 0.0, "log of a number that is not positive");   /* -infinity or not a number */
    return math_float(r);
}
HuaVal hua_math_log10(HuaVal x) {
    double a = math_arg(x);
    double r = hua_m_log10(a);
    if (!isfinite(r)) MATH_DOMAIN(a <= 0.0, "log10 of a number that is not positive");   /* -infinity or not a number */
    return math_float(r);
}
HuaVal hua_math_log2(HuaVal x) {
    double a = math_arg(x);
    double r = hua_m_log2(a);
    if (!isfinite(r)) MATH_DOMAIN(a <= 0.0, "log2 of a number that is not positive");   /* -infinity or not a number */
    return math_float(r);
}
HuaVal hua_math_sin(HuaVal x) { return math_float(hua_m_sin(math_arg(x))); }
HuaVal hua_math_cos(HuaVal x) { return math_float(hua_m_cos(math_arg(x))); }
HuaVal hua_math_tan(HuaVal x) { return math_float(hua_m_tan(math_arg(x))); }
HuaVal hua_math_asin(HuaVal x) {
    double a = math_arg(x);
    MATH_DOMAIN(a < -1.0 || a > 1.0, "asin outside -1..1");
    return math_float(hua_m_asin(a));
}
HuaVal hua_math_acos(HuaVal x) {
    double a = math_arg(x);
    MATH_DOMAIN(a < -1.0 || a > 1.0, "acos outside -1..1");
    return math_float(hua_m_acos(a));
}
HuaVal hua_math_atan(HuaVal x) { return math_float(hua_m_atan(math_arg(x))); }
HuaVal hua_math_atan2(HuaVal y, HuaVal x) { return math_float(hua_m_atan2(math_arg(y), math_arg(x))); }
HuaVal hua_math_floor(HuaVal x) { return hua_int(hua_floor_i(math_arg(x))); }
HuaVal hua_math_ceil(HuaVal x) { return hua_int(hua_ceil_i(math_arg(x))); }
HuaVal hua_math_round(HuaVal x) { return hua_int(hua_f2i_checked(round(math_arg(x)))); }
HuaVal hua_math_abs(HuaVal x) { return hua_float(hua_fcheck(fabs(math_arg(x)))); }
HuaVal hua_math_abs_int(HuaVal x) {
    int64_t a = x.as.i;
    if (a == INT64_MIN) hua_fault("R801", "integer overflow");
    return hua_int(a < 0 ? -a : a);
}
HuaVal hua_math_min_f(HuaVal x, HuaVal y) { double a = math_arg(x), b = math_arg(y); return hua_float(hua_fcheck(b < a ? b : a)); }
HuaVal hua_math_max_f(HuaVal x, HuaVal y) { double a = math_arg(x), b = math_arg(y); return hua_float(hua_fcheck(b > a ? b : a)); }
HuaVal hua_math_min_i(HuaVal x, HuaVal y) { return hua_int(y.as.i < x.as.i ? y.as.i : x.as.i); }
HuaVal hua_math_max_i(HuaVal x, HuaVal y) { return hua_int(y.as.i > x.as.i ? y.as.i : x.as.i); }
HuaVal hua_math_clamp_f(HuaVal x, HuaVal lo, HuaVal hi) {
    double a = math_arg(x), l = math_arg(lo), h = math_arg(hi);
    MATH_DOMAIN(l > h, "clamp_f with lo greater than hi");
    return hua_float(hua_fcheck(a < l ? l : (a > h ? h : a)));
}
HuaVal hua_math_clamp_i(HuaVal x, HuaVal lo, HuaVal hi) {
    int64_t a = x.as.i, l = lo.as.i, h = hi.as.i;
    MATH_DOMAIN(l > h, "clamp_i with lo greater than hi");
    return hua_int(a < l ? l : (a > h ? h : a));
}

/* bits module: the same helpers typed code calls (huaT_bits_* in hua_rt.h), on the Int payloads */
HuaVal hua_bits_and(HuaVal a, HuaVal b) { return hua_int(huaT_bits_and(a.as.i, b.as.i)); }
HuaVal hua_bits_or(HuaVal a, HuaVal b) { return hua_int(huaT_bits_or(a.as.i, b.as.i)); }
HuaVal hua_bits_xor(HuaVal a, HuaVal b) { return hua_int(huaT_bits_xor(a.as.i, b.as.i)); }
HuaVal hua_bits_not(HuaVal a) { return hua_int(huaT_bits_not(a.as.i)); }
HuaVal hua_bits_shl(HuaVal a, HuaVal n) { return hua_int(huaT_bits_shl(a.as.i, n.as.i)); }
HuaVal hua_bits_shr(HuaVal a, HuaVal n) { return hua_int(huaT_bits_shr(a.as.i, n.as.i)); }

/* ---------------------------------------------------------------- Bytes
   An immutable run of bytes (HuaBytes: rc, len, data). Never changed in place; every operation makes a new value. */
HuaVal hua_bytes_n(const void* p, size_t n) {
    HuaBytes* y = (HuaBytes*)xmalloc(sizeof(HuaBytes) + n + 1);
    y->rc = 1;
    y->len = (int64_t)n;
    if (n > 0 && p) memcpy(y->data, p, n);
    y->data[n] = 0;
    HuaVal v = {0};
    v.tag = HUA_BYTES;
    v.as.y = y;
    return hua_track(v);
}

HuaVal hua_bytes_of_text(HuaVal t) {
    NEED_TEXT(t);
    return hua_bytes_n(t.as.t, strlen(t.as.t));
}

/* Bytes(x) where the static type of x was unknown: a Text gives Bytes, a list gives Bytes? */
HuaVal hua_bytes_make(HuaVal v) {
    if (v.tag == HUA_TEXT) return hua_bytes_of_text(v);
    if (v.tag == HUA_LIST) return hua_bytes_of_list(v);
    hua_tag_fault("Text or a list", v);
    return hua_nothing();
}

HuaVal hua_bytes_of_list(HuaVal l) {
    NEED_LIST(l);
    int64_t n = l.as.l->len;
    unsigned char* buf = (unsigned char*)xmalloc((size_t)n + 1);
    for (int64_t i = 0; i < n; i++) {
        HuaVal it = l.as.l->items[i];
        if (it.tag != HUA_INT) { xfree(buf); hua_tag_fault("Int", it); }
        if (it.as.i < 0 || it.as.i > 255) { xfree(buf); return hua_absent(); }
        buf[i] = (unsigned char)it.as.i;
    }
    HuaVal r = hua_hold(hua_bytes_n(buf, (size_t)n));
    xfree(buf);
    return r;
}

/* Hold(text) when the bytes are valid UTF-8 with no NUL byte (Text cannot hold one), otherwise Absent */
HuaVal hua_bytes_as_text(HuaVal b) {
    NEED_BYTES(b);
    if (!b64_valid_utf8(b.as.y->data, (size_t)b.as.y->len)) return hua_absent();
    return hua_hold(hua_text_n((const char*)b.as.y->data, (size_t)b.as.y->len));
}

HuaVal hua_bytes_to_list(HuaVal b) {
    NEED_BYTES(b);
    HuaVal out = hua_list_new();
    for (int64_t i = 0; i < b.as.y->len; i++) hua_list_add(&out, hua_int(b.as.y->data[i]));
    return out;
}

HuaVal hua_bytes_concat(HuaVal a, HuaVal b) {
    NEED_BYTES(a); NEED_BYTES(b);
    size_t na = (size_t)a.as.y->len, nb = (size_t)b.as.y->len;
    HuaBytes* y = (HuaBytes*)xmalloc(sizeof(HuaBytes) + na + nb + 1);
    y->rc = 1;
    y->len = (int64_t)(na + nb);
    memcpy(y->data, a.as.y->data, na);
    memcpy(y->data + na, b.as.y->data, nb);
    y->data[na + nb] = 0;
    HuaVal v = {0};
    v.tag = HUA_BYTES;
    v.as.y = y;
    return hua_track(v);
}

/* [Bytes].join(sep): one pass to size the result, one to copy, so n pieces cost O(total bytes), never O(n * total). */
HuaVal hua_bytes_join(HuaVal l, HuaVal sep) {
    NEED_LIST(l);
    NEED_BYTES(sep);
    int64_t n = l.as.l->len;
    size_t total = 0, ns = (size_t)sep.as.y->len;
    for (int64_t i = 0; i < n; i++) {
        HuaVal it = l.as.l->items[i];
        NEED_BYTES(it);
        total += (size_t)it.as.y->len;
        if (i > 0) total += ns;
        if (total > (size_t)INT64_MAX / 2) hua_fault("R809", "bytes too long");
    }
    HuaBytes* y = (HuaBytes*)xmalloc(sizeof(HuaBytes) + total + 1);
    y->rc = 1;
    y->len = (int64_t)total;
    size_t at = 0;
    for (int64_t i = 0; i < n; i++) {
        if (i > 0 && ns > 0) { memcpy(y->data + at, sep.as.y->data, ns); at += ns; }
        size_t k = (size_t)l.as.l->items[i].as.y->len;
        if (k > 0) memcpy(y->data + at, l.as.l->items[i].as.y->data, k);
        at += k;
    }
    y->data[total] = 0;
    HuaVal v = {0};
    v.tag = HUA_BYTES;
    v.as.y = y;
    return hua_track(v);
}

HuaVal hua_bytes_at(HuaVal b, int64_t i) {
    NEED_BYTES(b);
    if (i < 0 || i >= b.as.y->len) hua_fault("R803", "bytes index out of range");
    return hua_int(b.as.y->data[i]);
}

HuaVal hua_bytes_get(HuaVal b, int64_t i) {
    NEED_BYTES(b);
    if (i < 0 || i >= b.as.y->len) return hua_absent();
    return hua_hold(hua_int(b.as.y->data[i]));
}

HuaVal hua_bytes_slice(HuaVal b, int64_t a, int64_t end) {
    NEED_BYTES(b);
    if (a < 0 || end < a || end > b.as.y->len) hua_fault("R803", "bytes slice out of range");
    return hua_bytes_n(b.as.y->data + a, (size_t)(end - a));
}

/* ---------------------------------------------------------------- Buffer
   D9: a block of bytes that changes in place. Every copy of the value counts the same block (HuaBytes, tag HUA_BUFFER), so all of them see a
   write. The length is fixed when it is made. The reads and writes of single bytes and numbers are the huaT_* helpers in hua_rt.h. */
#define HUA_BUFFER_MAX ((int64_t)1 << 46)
static HuaVal buffer_of(HuaBytes* y, int64_t n) {
    y->rc = 1;
    y->len = n;
    HuaVal v = {0};
    v.tag = HUA_BUFFER;
    v.as.y = y;
    return hua_track(v);
}

HuaVal hua_buffer_new(int64_t n) {
    char msg[120];
    if (n < 0) {
        snprintf(msg, sizeof msg, "Buffer(n) needs n of 0 or more, found %lld", (long long)n);
        hua_fault("R814", msg);
    }
    HuaBytes* y = n > HUA_BUFFER_MAX ? NULL : (HuaBytes*)xzalloc(sizeof(HuaBytes) + (size_t)n + 1);
    if (!y) {
        snprintf(msg, sizeof msg, "out of memory (a Buffer of %lld bytes)", (long long)n);
        hua_fault("R809", msg);
    }
    return buffer_of(y, n);
}

HuaVal hua_buffer_from(HuaVal b) {
    NEED_BYTES(b);
    size_t n = (size_t)b.as.y->len;
    HuaBytes* y = (HuaBytes*)xmalloc(sizeof(HuaBytes) + n + 1);
    memcpy(y->data, b.as.y->data, n);
    y->data[n] = 0;
    return buffer_of(y, (int64_t)n);
}

HuaVal hua_buffer_bytes(HuaVal b) {
    HUA_WANT_BUFFER(b);
    return hua_bytes_n(b.as.y->data, (size_t)b.as.y->len);
}

HuaVal hua_buffer_fill(HuaVal b, int64_t a, int64_t end, int64_t x) {
    HUA_WANT_BUFFER(b);
    if (a < 0 || end < a || end > b.as.y->len) hua_fault("R803", "buffer fill out of range");
    if (x < 0 || x > 255) hua_wire_int_fault("a Buffer byte", x, 0, 255);
    memset(b.as.y->data + a, (int)x, (size_t)(end - a));
    return hua_nothing();
}

HuaVal hua_buffer_write(HuaVal b, int64_t at, HuaVal bytes) {
    HUA_WANT_BUFFER(b);
    NEED_BYTES(bytes);
    if (at < 0 || at > b.as.y->len - bytes.as.y->len) hua_span_fault(b, at, bytes.as.y->len);
    memcpy(b.as.y->data + at, bytes.as.y->data, (size_t)bytes.as.y->len);
    return hua_nothing();
}

void hua_span_fault(HuaVal v, int64_t at, int64_t width) {
    if (v.tag != HUA_BUFFER && v.tag != HUA_BYTES) hua_tag_fault("a Buffer or Bytes", v);
    if (width == 1) hua_fault("R803", v.tag == HUA_BUFFER ? "buffer index out of range" : "bytes index out of range");
    char msg[160];
    snprintf(msg, sizeof msg, "%lld bytes at %lld do not fit in %s of %lld bytes", (long long)width, (long long)at,
             v.tag == HUA_BUFFER ? "a Buffer" : "Bytes", (long long)v.as.y->len);
    hua_fault("R803", msg);
}

void hua_wire_int_fault(const char* name, int64_t x, int64_t lo, int64_t hi) {
    char msg[160];
    snprintf(msg, sizeof msg, "%s takes %lld to %lld, found %lld", name, (long long)lo, (long long)hi, (long long)x);
    hua_fault("R814", msg);
}

void hua_wire_float_fault(const char* name, int64_t at, bool store) {
    char msg[160];
    if (store) snprintf(msg, sizeof msg, "%s: the value is too large for a 32-bit float", name);
    else snprintf(msg, sizeof msg, "%s(%lld): the bytes there are an infinity or not a number, which a Float cannot hold", name, (long long)at);
    hua_fault(store ? "R814" : "R806", msg);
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
/* Inflates into out[0..outlen). Returns 0 when the stream ended well (*produced bytes written, *used input bytes read),
   1 when the data is corrupt or cut short, 2 when it would not fit in outlen bytes. */
static int z_inflate_ex(const uint8_t* in, size_t inlen, uint8_t* out, size_t outlen, size_t* produced, size_t* used) {
    ZInf s;
    memset(&s, 0, sizeof(s));
    s.in = in; s.inlen = inlen; s.out = out; s.outlen = outlen;
    int last, err = 0;
    do {
        last = z_bits(&s, 1);
        int type = z_bits(&s, 2);
        if (last < 0 || type < 0) return 1;
        if (type == 0) {
            s.bitbuf = 0; s.bitcnt = 0;
            if (s.incnt + 4 > s.inlen) return 1;
            unsigned len = s.in[s.incnt] | (s.in[s.incnt + 1] << 8);
            unsigned nlen = s.in[s.incnt + 2] | (s.in[s.incnt + 3] << 8);
            s.incnt += 4;
            if (len != (~nlen & 0xFFFF)) return 1;
            if (s.incnt + len > s.inlen) return 1;
            if (s.outcnt + len > s.outlen) return 2;
            if (len) memcpy(s.out + s.outcnt, s.in + s.incnt, len);
            s.incnt += len; s.outcnt += len;
        } else if (type == 1) err = z_fixed(&s);
        else if (type == 2) err = z_dynamic(&s);
        else return 1;
        if (err == -2) return 2;
        if (err != 0) return 1;
    } while (!last);
    *produced = s.outcnt; *used = s.incnt;
    return 0;
}
/* Inflates exactly into out[0..outlen); returns true only if the stream ends having produced outlen bytes. */
static bool z_inflate(const uint8_t* in, size_t inlen, uint8_t* out, size_t outlen) {
    size_t produced = 0, used = 0;
    return z_inflate_ex(in, inlen, out, outlen, &produced, &used) == 0 && produced == outlen;
}

/* ---- gzip (RFC 1952) on Bytes: gzip.pack / gzip.unpack ----
   pack writes one member: fixed-Huffman deflate with a greedy 32 KiB-window matcher (stored blocks when that is smaller), no name, mtime 0,
   so the same input gives the same bytes on every system. unpack reads one or more members, checks CRC-32 and length, and never writes
   past max bytes: corrupt or cut-short data is gzip.BadData(reason), output over max is gzip.TooBig(reason). */
static uint32_t z_u32(const uint8_t* p);
typedef struct { uint8_t* p; size_t n, cap; uint32_t acc; int nb; } GzOut;
static void gz_put(GzOut* o, uint8_t c) {
    if (o->n >= o->cap) { o->cap = o->cap ? o->cap * 2 : 1024; o->p = (uint8_t*)xrealloc(o->p, o->cap); }
    o->p[o->n++] = c;
}
static void gz_bits_lsb(GzOut* o, uint32_t v, int n) {   /* extra bits and block headers: low bit first */
    o->acc |= v << o->nb; o->nb += n;
    while (o->nb >= 8) { gz_put(o, (uint8_t)(o->acc & 0xFF)); o->acc >>= 8; o->nb -= 8; }
}
static void gz_code(GzOut* o, uint32_t code, int n) {    /* Huffman codes: high bit first */
    uint32_t r = 0;
    for (int i = 0; i < n; i++) { r = (r << 1) | (code & 1); code >>= 1; }
    gz_bits_lsb(o, r, n);
}
static void gz_lit(GzOut* o, int sym) {
    if (sym < 144) gz_code(o, 0x30u + (uint32_t)sym, 8);
    else if (sym < 256) gz_code(o, 0x190u + (uint32_t)(sym - 144), 9);
    else if (sym < 280) gz_code(o, (uint32_t)(sym - 256), 7);
    else gz_code(o, 0xC0u + (uint32_t)(sym - 280), 8);
}
static void gz_match(GzOut* o, size_t len, size_t dist) {
    int ls = 28; while (Z_LBASE[ls] > (int)len) ls--;
    gz_lit(o, 257 + ls); gz_bits_lsb(o, (uint32_t)(len - (size_t)Z_LBASE[ls]), Z_LEXT[ls]);
    int ds = 29; while (Z_DBASE[ds] > (int)dist) ds--;
    gz_code(o, (uint32_t)ds, 5); gz_bits_lsb(o, (uint32_t)(dist - (size_t)Z_DBASE[ds]), Z_DEXT[ds]);
}
#define GZ_WIN 32768
static void gz_deflate_fixed(GzOut* o, const uint8_t* d, size_t n) {
    int64_t head[1 << 15], prev[GZ_WIN];
    for (int i = 0; i < (1 << 15); i++) head[i] = -1;
    gz_bits_lsb(o, 1, 1); gz_bits_lsb(o, 1, 2);   /* last block, fixed codes */
    size_t i = 0;
    while (i < n) {
        size_t best = 0, bdist = 0;
        if (i + 3 <= n) {
            uint32_t h = (((uint32_t)d[i] << 10) ^ ((uint32_t)d[i + 1] << 5) ^ d[i + 2]) & 0x7FFF;
            int64_t c = head[h]; int tries = 32;
            while (c >= 0 && (int64_t)i - c <= GZ_WIN && tries-- > 0) {
                size_t l = 0, mx = n - i < 258 ? n - i : 258;
                while (l < mx && d[(size_t)c + l] == d[i + l]) l++;
                if (l > best) { best = l; bdist = i - (size_t)c; if (l == mx) break; }
                c = prev[c & (GZ_WIN - 1)];
            }
        }
        size_t adv = 1;
        if (best >= 3) { gz_match(o, best, bdist); adv = best; } else gz_lit(o, d[i]);
        for (size_t k = 0; k < adv; k++, i++) {
            if (i + 3 <= n) {
                uint32_t h = (((uint32_t)d[i] << 10) ^ ((uint32_t)d[i + 1] << 5) ^ d[i + 2]) & 0x7FFF;
                prev[i & (GZ_WIN - 1)] = head[h]; head[h] = (int64_t)i;
            }
        }
    }
    gz_lit(o, 256);
    if (o->nb > 0) gz_bits_lsb(o, 0, 8 - o->nb);
}
static void gz_u32le(GzOut* o, uint32_t v) { for (int i = 0; i < 4; i++) gz_put(o, (uint8_t)(v >> (8 * i))); }

/* One whole raw deflate stream (RFC 1951) after whatever o already holds: fixed codes, stored blocks when that is smaller. */
static void gz_deflate(GzOut* o, const uint8_t* d, size_t n) {
    size_t start = o->n;
    gz_deflate_fixed(o, d, n);
    size_t stored = n + 5 * (n ? (n + 65534) / 65535 : 1);
    if (o->n - start > stored) {   /* did not shrink: store the bytes */
        o->n = start; o->acc = 0; o->nb = 0;
        size_t off = 0;
        do {
            size_t k = n - off > 65535 ? 65535 : n - off;
            gz_put(o, off + k >= n ? 1 : 0);
            gz_put(o, (uint8_t)(k & 0xFF)); gz_put(o, (uint8_t)(k >> 8));
            gz_put(o, (uint8_t)(~k & 0xFF)); gz_put(o, (uint8_t)((~k >> 8) & 0xFF));
            for (size_t j = 0; j < k; j++) gz_put(o, d[off + j]);
            off += k;
        } while (off < n);
    }
}
static HuaVal gz_done(GzOut* o) {
    HuaVal r = hua_bytes_n(o->p, o->n);
    xfree(o->p);
    return r;
}

HuaVal hua_gzip_pack(HuaVal b) {
    HUA_WANT_BYTES(b);
    const uint8_t* d = b.as.y->data; size_t n = (size_t)b.as.y->len;
    GzOut o = {0};
    static const uint8_t hdr[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff};
    for (int i = 0; i < 10; i++) gz_put(&o, hdr[i]);
    gz_deflate(&o, d, n);
    gz_u32le(&o, z_crc32(d, n)); gz_u32le(&o, (uint32_t)(n & 0xFFFFFFFFu));
    return gz_done(&o);
}

HuaVal hua_gzip_pack_deflate(HuaVal b) {
    HUA_WANT_BYTES(b);
    GzOut o = {0};
    gz_deflate(&o, b.as.y->data, (size_t)b.as.y->len);
    return gz_done(&o);
}

static uint32_t z_adler32(const uint8_t* d, size_t n) {
    uint32_t a = 1, b = 0;
    while (n) {
        size_t k = n > 5552 ? 5552 : n;   /* the most bytes before b can overflow 32 bits */
        n -= k;
        while (k--) { a += *d++; b += a; }
        a %= 65521; b %= 65521;
    }
    return (b << 16) | a;
}

/* zlib (RFC 1950): 0x78 0x9c, the deflate stream, Adler-32 big-endian. */
HuaVal hua_gzip_pack_zlib(HuaVal b) {
    HUA_WANT_BYTES(b);
    const uint8_t* d = b.as.y->data; size_t n = (size_t)b.as.y->len;
    GzOut o = {0};
    gz_put(&o, 0x78); gz_put(&o, 0x9c);
    gz_deflate(&o, d, n);
    uint32_t a = z_adler32(d, n);
    for (int i = 3; i >= 0; i--) gz_put(&o, (uint8_t)(a >> (8 * i)));
    return gz_done(&o);
}

static HuaVal gz_err(int64_t tag, const char* name, const char* why) {
    return hua_fail(hua_data_of(name, tag, 1, "reason", hua_text(why)));
}
HuaVal hua_gzip_unpack(HuaVal b, HuaVal maxv) {
    HUA_WANT_BYTES(b);
    const uint8_t* d = b.as.y->data; size_t n = (size_t)b.as.y->len;
    size_t limit = maxv.as.i < 0 ? 0 : (size_t)maxv.as.i;
    size_t cap = n * 4 + 4096; if (cap > limit) cap = limit;
    uint8_t* out = (uint8_t*)xmalloc(cap + 1);
    size_t total = 0, pos = 0;
    const char* bad = NULL;
    bool too_big = false;
    if (n == 0) bad = "not gzip data";
    while (!bad && pos < n) {
        if (n - pos < 18 || d[pos] != 0x1f || d[pos + 1] != 0x8b) { bad = pos == 0 ? "not gzip data" : (n - pos < 18 ? "cut short after a gzip member" : "unexpected bytes after the gzip data"); break; }
        if (d[pos + 2] != 8) { bad = "unsupported gzip compression method"; break; }
        unsigned flg = d[pos + 3];
        if (flg & 0xE0) { bad = "reserved gzip flag bits are set"; break; }
        size_t p = pos + 10;
        if (flg & 4) {
            if (p + 2 > n) { bad = "cut short in the gzip header"; break; }
            p += 2 + (size_t)(d[p] | (d[p + 1] << 8));
        }
        for (int f = 8; f <= 16 && !bad; f <<= 1) {
            if (flg & (unsigned)f) { while (p < n && d[p]) p++; p++; }
        }
        if (flg & 2) p += 2;
        if (p > n) { bad = "cut short in the gzip header"; break; }
        size_t prod = 0, used = 0; int r;
        for (;;) {
            r = z_inflate_ex(d + p, n - p, out + total, cap - total, &prod, &used);
            if (r != 2) break;
            if (cap >= limit) break;
            size_t nc = cap < 4096 ? 4096 : cap * 2; if (nc > limit) nc = limit;
            out = (uint8_t*)xrealloc(out, nc + 1); cap = nc;
        }
        if (r == 2) { too_big = true; break; }
        if (r != 0) { bad = "corrupt compressed data"; break; }
        p += used;
        if (p + 8 > n) { bad = "cut short before the gzip trailer"; break; }
        if (z_crc32(out + total, prod) != z_u32(d + p) || (uint32_t)(prod & 0xFFFFFFFFu) != z_u32(d + p + 4)) { bad = "checksum mismatch"; break; }
        total += prod; pos = p + 8;
    }
    HuaVal r;
    if (too_big) r = gz_err(1, "gzip.TooBig", "the unpacked data is larger than the limit");
    else if (bad) r = gz_err(0, "gzip.BadData", bad);
    else r = hua_pass(hua_bytes_n(out, total));
    xfree(out);
    return r;
}

/* gzip.unpack_deflate / unpack_zlib: one raw deflate stream, bare or inside a zlib wrapper, and nothing after it. The same
   errors as gzip.unpack. */
static HuaVal gz_unpack_one(HuaVal b, HuaVal maxv, bool zlib) {
    HUA_WANT_BYTES(b);
    const uint8_t* d = b.as.y->data; size_t n = (size_t)b.as.y->len;
    size_t limit = maxv.as.i < 0 ? 0 : (size_t)maxv.as.i;
    size_t p = 0;
    if (zlib) {
        if (n < 2 || (d[0] & 0x0F) != 8 || (d[0] >> 4) > 7 || ((unsigned)d[0] * 256u + d[1]) % 31u != 0)
            return gz_err(0, "gzip.BadData", "not zlib data");
        if (d[1] & 0x20) return gz_err(0, "gzip.BadData", "zlib data that needs a preset dictionary is not supported");
        p = 2;
    }
    size_t cap = n * 4 + 4096; if (cap > limit) cap = limit;
    uint8_t* out = (uint8_t*)xmalloc(cap + 1);
    size_t prod = 0, used = 0; int r;
    for (;;) {
        r = z_inflate_ex(d + p, n - p, out, cap, &prod, &used);
        if (r != 2 || cap >= limit) break;
        size_t nc = cap < 4096 ? 4096 : cap * 2; if (nc > limit) nc = limit;
        out = (uint8_t*)xrealloc(out, nc + 1); cap = nc;
    }
    const char* bad = NULL;
    if (r == 1) bad = "corrupt or cut-short compressed data";
    else if (r == 0) {
        p += used;
        if (zlib) {
            if (n - p < 4) bad = "cut short before the zlib checksum";
            else {
                uint32_t want = ((uint32_t)d[p] << 24) | ((uint32_t)d[p + 1] << 16) | ((uint32_t)d[p + 2] << 8) | d[p + 3];
                if (z_adler32(out, prod) != want) bad = "checksum mismatch";
                p += 4;
            }
        }
        if (!bad && p != n) bad = "unexpected bytes after the compressed data";
    }
    HuaVal res;
    if (r == 2) res = gz_err(1, "gzip.TooBig", "the unpacked data is larger than the limit");
    else if (bad) res = gz_err(0, "gzip.BadData", bad);
    else res = hua_pass(hua_bytes_n(out, prod));
    xfree(out);
    return res;
}
HuaVal hua_gzip_unpack_deflate(HuaVal b, HuaVal max) { return gz_unpack_one(b, max, false); }
HuaVal hua_gzip_unpack_zlib(HuaVal b, HuaVal max) { return gz_unpack_one(b, max, true); }

/* ---- zip container ---- */
static uint32_t z_u16(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8); }
static uint32_t z_u32(const uint8_t* p) { return z_u16(p) | (z_u16(p + 2) << 16); }

typedef struct { char* name; uint32_t method, crc, csize, usize, lho, flags; } ZEnt;

static FILE* z_fopen(const char* path, bool write) {
#ifdef _WIN32
    wchar_t* w = path_wide(path);
    FILE* f = _wfopen(w, write ? L"wb" : L"rb");
    xfree(w);
    return f;
#else
    return fopen(path, write ? "wb" : "rb");
#endif
}
static uint8_t* z_read_stream(FILE* f, size_t* n, const char** why) {
#ifdef _WIN32
    if (GetFileType((HANDLE)_get_osfhandle(_fileno(f))) != FILE_TYPE_DISK) { fclose(f); *why = "it is not a regular file"; return NULL; }
    _fseeki64(f, 0, SEEK_END);
    int64_t sz = (int64_t)_ftelli64(f);
    _fseeki64(f, 0, SEEK_SET);
#else
    fseeko(f, 0, SEEK_END);
    int64_t sz = (int64_t)ftello(f);
    fseeko(f, 0, SEEK_SET);
#endif
    char* buf = sz < 0 || (uint64_t)sz > (uint64_t)ZIP_MAX_TOTAL ? NULL : read_to_end(f, (size_t)sz, (size_t)ZIP_MAX_TOTAL, n);
    bool bad = ferror(f) != 0;
    fclose(f);
    if (!buf) { *why = "the file is too large"; return NULL; }
    if (bad) { xfree(buf); *why = "cannot read the file"; return NULL; }
    return (uint8_t*)buf;
}

/* the same for a path of a capability limited to a folder; NULL with *why, or with *fail set to the answer to give (it is not there, it is outside) */
static uint8_t* z_read_in(HuaVal cap, HuaVal path, size_t* n, const char** why, HuaVal* fail) {
    CfSt st;
    if (cf_what(cap, path.as.t, &st) && !st.regular) { *why = st.dir ? "it is a folder, not a file" : "it is not a regular file"; return NULL; }
    FILE* f = cf_reader(cap, path, fail);
    return f ? z_read_stream(f, n, why) : NULL;
}

static uint8_t* z_read_file(const char* path, size_t* n, const char** why) {
    /* only a regular file has a size and content to take: a folder opens on some systems and reports nonsense (huge on ext4,
       0 on tmpfs), and opening a named pipe would block */
#ifdef _WIN32
    wchar_t* wp = path_wide(path);
    DWORD at = GetFileAttributesW(wp);
    xfree(wp);
    if (at != INVALID_FILE_ATTRIBUTES && (at & FILE_ATTRIBUTE_DIRECTORY)) { *why = "it is a folder, not a file"; return NULL; }
#else
    struct stat st;
    if (stat(path, &st) == 0 && !S_ISREG(st.st_mode)) {
        *why = S_ISDIR(st.st_mode) ? "it is a folder, not a file" : "it is not a regular file";
        errno = 0;
        return NULL;
    }
#endif
    FILE* f = z_fopen(path, false);
    if (!f) { *why = "cannot open the file"; return NULL; }
    return z_read_stream(f, n, why);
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
/* why files.zip will not store a name it was given: the same names z_safe_name refuses, told apart */
static const char* z_name_fault(const char* nm) {
    if (z_safe_name(nm)) return (nm[strlen(nm) - 1] == '/' || nm[strlen(nm) - 1] == '\\') ? "it names a folder, not a file" : NULL;
    if (!nm[0]) return "the file name is empty";
    if (nm[0] == '/' || nm[0] == '\\' || (nm[1] == ':' && ((nm[0] | 32) >= 'a' && (nm[0] | 32) <= 'z')))
        return "an absolute path cannot be stored in a zip; use a path relative to the working folder";
    return "a zip name cannot have a '.' or '..' part, a ':' or a control character";
}
static bool z_is_dir_name(const char* nm) { size_t n = strlen(nm); return n > 0 && (nm[n - 1] == '/' || nm[n - 1] == '\\'); }

static HuaVal z_real_path(HuaVal cap, HuaVal p, bool* den) {
    return (cap.tag == HUA_CAP) ? cap_join(cap, p.as.t ? p.as.t : "", den) : p;
}

static HuaVal zfake_list(HuaVal cap, HuaVal zpath);
static HuaVal zfake_unzip(HuaVal cap, HuaVal zpath, HuaVal dest);
static HuaVal zfake_zip(HuaVal cap, HuaVal dest, HuaVal paths);

static uint8_t* z_read_archive(HuaVal cap, const char* rp, HuaVal zpath, size_t* n, HuaVal* err) {
    if (cap_confined(cap)) {
        const char* no = NULL;
        CfSt st;
        uint8_t* in = NULL;
        *err = fs_notfound(zpath);
        if (cf_what(cap, zpath.as.t, &st) && st.dir) return NULL;
        in = z_read_in(cap, zpath, n, &no, err);
        if (!in && no) *err = fs_failed(zpath, no);
        return in;
    }
    if (fs_dir_exists(rp)) { *err = fs_notfound(zpath); return NULL; }
    const char* why = "";
    uint8_t* d = z_read_file(rp, n, &why);
    if (!d) {
#ifdef _WIN32
        DWORD e = GetLastError();
        if (e == 0 && errno == ENOENT) e = ERROR_FILE_NOT_FOUND;
        *err = fs_win_error(zpath, e, why);
#else
        if (errno == ENOENT || errno == ENOTDIR || errno == ENAMETOOLONG) *err = fs_notfound(zpath);
        else *err = fs_failed(zpath, why);
#endif
        return NULL;
    }
    return d;
}

HuaVal hua_cap_zip_list(HuaVal cap, HuaVal zpath) {
    WIN_NAME(cap, zpath);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return zfake_list(cap, zpath);
    bool den = false;
    HuaVal rp = z_real_path(cap, zpath, &den);
    if (den) return fs_denied(zpath);
    size_t n = 0; const char* why = ""; HuaVal zerr = hua_nothing();
    uint8_t* d = z_read_archive(cap, rp.as.t ? rp.as.t : "", zpath, &n, &zerr);
    if (!d) return zerr;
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


/* ---- unzip safety: exclusive creation, no link or junction on the way, resolved parent inside the root ---- */
static bool z_is_link(const char* path) {
#ifdef _WIN32
    /* only a symbolic link or a junction (mount point) counts: other reparse points, such as a OneDrive placeholder,
       are ordinary files and folders for this purpose */
    if (strchr(path, '*') || strchr(path, '?')) return true;   /* not a real name; never let FindFirstFile glob it */
    wchar_t* w = path_wide(path);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(w, &fd);
    xfree(w);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    return fd.dwReserved0 == 0xA000000Cu /* IO_REPARSE_TAG_SYMLINK */ || fd.dwReserved0 == 0xA0000003u /* IO_REPARSE_TAG_MOUNT_POINT */;
#else
    struct stat st;
    return lstat(path, &st) == 0 && S_ISLNK(st.st_mode);
#endif
}

/* root + each leading part of rel (rel uses '/'): none of them may be a link/junction. Parts that do not exist yet are fine. */
static bool z_chain_clean(const char* root, const char* rel) {
    SB p = {0};
    sb_str(&p, root);
    for (const char* q = rel; *q; ) {
        const char* e = q;
        while (*e && *e != '/') e++;
        if (e > q) {
            if (p.len && p.buf[p.len - 1] != '/') sb_append(&p, "/", 1);
            sb_append(&p, q, (size_t)(e - q));
            if (z_is_link(p.buf)) { xfree(p.buf); return false; }
        }
        q = *e ? e + 1 : e;
    }
    xfree(p.buf);
    return true;
}

/* the real location of dir (links resolved) must be root itself or inside it */
static bool z_inside_root(const char* root, const char* dir) {
#ifdef _WIN32
    wchar_t* wr = path_wide(root); wchar_t* wd = path_wide(dir);
    HANDLE hr = CreateFileW(wr, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    HANDLE hd = CreateFileW(wd, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    xfree(wr); xfree(wd);
    bool ok = false;
    if (hr != INVALID_HANDLE_VALUE && hd != INVALID_HANDLE_VALUE) {
        wchar_t br[2048], bd[2048];
        DWORD nr = GetFinalPathNameByHandleW(hr, br, 2048, 0), nd = GetFinalPathNameByHandleW(hd, bd, 2048, 0);
        if (nr > 0 && nr < 2048 && nd > 0 && nd < 2048) {
            ok = nd >= nr && _wcsnicmp(br, bd, nr) == 0 && (nd == nr || bd[nr] == L'\\' || br[nr - 1] == L'\\');
        }
    }
    if (hr != INVALID_HANDLE_VALUE) CloseHandle(hr);
    if (hd != INVALID_HANDLE_VALUE) CloseHandle(hd);
    return ok;
#else
    char* r1 = realpath(root, NULL);
    char* r2 = realpath(dir, NULL);
    bool ok = false;
    if (r1 && r2) {
        size_t l1 = strlen(r1);
        ok = strncmp(r1, r2, l1) == 0 && (r2[l1] == '\0' || r2[l1] == '/' || (l1 == 1 && r1[0] == '/'));
    }
    free(r1); free(r2);
    return ok;
#endif
}

/* create path for writing, failing if anything is already there (and never through a final link); `mode` is what the umask takes from */
static FILE* fopen_excl_mode(const char* path, int mode) {
#ifdef _WIN32
    wchar_t* w = path_wide(path);
    FILE* f = _wfopen(w, L"wbx");
    xfree(w);
    return f;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, (mode_t)mode);
    if (fd < 0) return NULL;
    FILE* f = fdopen(fd, "wb");
    if (!f) close(fd);
    return f;
#endif
}
static FILE* z_fopen_excl(const char* path) { return fopen_excl_mode(path, 0666); }

/* The permission bits a copy of the open file `in` is made with (as cp does): a private file stays private from the first byte on, a program
   stays one. Windows: a new file takes the rights of its folder. */
static int copy_mode(FILE* in) {
#ifdef _WIN32
    (void)in;
#else
    struct stat st;
    if (fstat(fileno(in), &st) == 0) return (int)(st.st_mode & 0777);
#endif
    return 0666;
}

typedef struct { char* key; bool dir; } ZKey;
static int z_cmp_keys(const void* a, const void* b) {
    return strcmp(((const ZKey*)a)->key, ((const ZKey*)b)->key);
}

HuaVal hua_cap_unzip(HuaVal cap, HuaVal zpath, HuaVal dest) {
    WIN_NAME(cap, zpath);
    WIN_NAME(cap, dest);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { dest };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return zfake_unzip(cap, zpath, dest);
    bool den = false, den2 = false;
    HuaVal rp = z_real_path(cap, zpath, &den);
    HuaVal rd = z_real_path(cap, dest, &den2);
    if (den) return fs_denied(zpath);
    if (den2) return fs_denied(dest);
    size_t n = 0; const char* why = ""; HuaVal zerr = hua_nothing();
    Dh droot = DH_NONE;
    uint8_t* d = z_read_archive(cap, rp.as.t ? rp.as.t : "", zpath, &n, &zerr);
    if (!d) return zerr;
    ZEnt* ents = NULL;
    int cnt = z_parse(d, n, &ents, &why);
    if (cnt < 0) { xfree(d); return fs_failed(zpath, why); }
    /* pass 1: check everything before writing anything */
    uint64_t total = 0;
    for (int i = 0; i < cnt; i++) {
        ZEnt* e = &ents[i];
        if (!z_safe_name(e->name)) { why = "an entry has an unsafe name"; goto bad; }
#ifdef _WIN32
        if (win_bad_name(e->name)) { why = "an entry has an unsafe name"; goto bad; }
#endif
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
    /* pass 2: check every entry against the disk and against the other entries, still writing nothing: no link on the
       way, nothing already there, no name twice, no file that is also a folder, every entry unpacks and its CRC matches */
    {
        const char* rroot = rd.as.t ? rd.as.t : "";
        ZKey* keys = (ZKey*)xmalloc(((size_t)cnt + 1) * sizeof(ZKey));
        bool* is_dir = (bool*)xmalloc(((size_t)cnt + 1) * sizeof(bool));
        for (int i = 0; i < cnt; i++) {
            SB k = {0};
            sb_str(&k, "");
            for (const char* q = ents[i].name; *q; q++) {
                char c = (*q == '\\') ? '/' : *q;
#if defined(_WIN32) || defined(__APPLE__)
                if (c >= 'A' && c <= 'Z') c = (char)(c + 32);   /* these disks treat A.txt and a.txt as one file */
#endif
                sb_append(&k, &c, 1);
            }
            is_dir[i] = z_is_dir_name(ents[i].name);
            while (k.len > 0 && k.buf[k.len - 1] == '/') k.buf[--k.len] = '\0';
            keys[i].key = k.buf;
            keys[i].dir = is_dir[i];
        }
        ZKey* sorted = (ZKey*)xmalloc(((size_t)cnt + 1) * sizeof(ZKey));
        for (int i = 0; i < cnt; i++) sorted[i] = keys[i];
        qsort(sorted, (size_t)cnt, sizeof(ZKey), z_cmp_keys);
        const char* clash = NULL;
        for (int i = 1; i < cnt && !clash; i++) {
            if (strcmp(sorted[i - 1].key, sorted[i].key) == 0) clash = "the archive holds the same name twice";
        }
        for (int i = 0; i < cnt && !clash; i++) {   /* a file name that another entry uses as a folder */
            char* tmp = xstrdup(keys[i].key);
            for (size_t k = 0; tmp[k] && !clash; k++) {
                if (tmp[k] != '/') continue;
                tmp[k] = '\0';
                ZKey probe; probe.key = tmp; probe.dir = false;
                ZKey* hit = (ZKey*)bsearch(&probe, sorted, (size_t)cnt, sizeof(ZKey), z_cmp_keys);
                if (hit && !hit->dir) clash = "an entry is both a file and a folder";
                tmp[k] = '/';
            }
            xfree(tmp);
        }
        for (int i = 0; i < cnt && !clash; i++) {
            ZEnt* e = &ents[i];
            SB out = {0};
            sb_str(&out, rroot);
            size_t base = out.len;
            if (base && out.buf[base - 1] != '/' && out.buf[base - 1] != '\\') sb_append(&out, "/", 1);
            base = out.len;
            for (const char* q = e->name; *q; q++) { char c = (*q == '\\') ? '/' : *q; sb_append(&out, &c, 1); }
            if (!z_chain_clean(rroot, out.buf + base)) clash = "an entry goes through a link outside the folder";
            if (!clash && fs_path_exists(rroot)) {   /* the deepest folder that exists must resolve inside the root */
                size_t k = out.len;
                while (k > base && out.buf[k - 1] == '/') k--;
                char save = '\0';
                for (;;) {
                    save = out.buf[k]; out.buf[k] = '\0';
                    bool there = fs_path_exists(out.buf);
                    out.buf[k] = save;
                    if (there || k <= base) break;
                    size_t m = k;
                    while (m > base && out.buf[m - 1] != '/') m--;
                    while (m > base && out.buf[m - 1] == '/') m--;
                    k = m;
                }
                save = out.buf[k]; out.buf[k] = '\0';
                bool inside = (k <= base) ? z_inside_root(rroot, rroot) : z_inside_root(rroot, out.buf);
                out.buf[k] = save;
                if (!inside) clash = "an entry goes through a link outside the folder";
            }
            if (!clash && is_dir[i]) {
                if (fs_path_exists(out.buf) && !fs_dir_exists(out.buf)) clash = "a file already exists there";
            } else if (!clash) {
                if (fs_path_exists(out.buf)) clash = "a file already exists there";
            }
            xfree(out.buf);
            if (!clash && !is_dir[i]) {   /* the entry must unpack and match its CRC */
                size_t ds = (size_t)e->lho + 30 + z_u16(d + e->lho + 26) + z_u16(d + e->lho + 28);
                uint8_t* data = (uint8_t*)xmalloc((size_t)e->usize + 1);
                bool ok;
                if (e->method == 0) { if (e->usize) memcpy(data, d + ds, e->usize); ok = true; }
                else ok = z_inflate(d + ds, e->csize, data, e->usize);
                if (ok && z_crc32(data, e->usize) != e->crc) ok = false;
                xfree(data);
                if (!ok) clash = "an entry is damaged";
            }
        }
        for (int i = 0; i < cnt; i++) xfree(keys[i].key);
        xfree(keys); xfree(sorted); xfree(is_dir);
        if (clash) { why = clash; goto bad; }
    }
    /* From here on nothing is looked up by its path again: the folder is opened, and every entry is made from it, never through a link. */
    why = "cannot write a file";
    {
        const char* outside = "an entry goes through a link outside the folder";
        const char* rroot = rd.as.t ? rd.as.t : "";
        if (cap_confined(cap)) {
            HuaVal mk = cf_make_dir(cap, dest);
            if (!mk.as.res.ok) { z_free_ents(ents, cnt); xfree(d); return mk; }
            CfAt at;
            if (cf_find(cap, dest.as.t, CF_FOLLOW, &at) != 0 || cf_enter(&at, &droot) != 0) droot = DH_NONE;
            cf_done(&at);
        } else {
            (void)real_make_dir(rroot, dest);
            droot = cf_open_folder(rroot[0] ? rroot : ".");
        }
        if (droot == DH_NONE) goto bad;
        for (int i = 0; i < cnt; i++) {
            ZEnt* e = &ents[i];
            char* nm = xstrdup(e->name);
            char* cut = NULL;   /* the last separator */
            for (char* q = nm; *q; q++) { if (*q == '\\') *q = '/'; if (*q == '/') cut = q; }
            int rc = 0;
            if (cut) {   /* the folders on the way, or the entry itself when it is a folder */
                *cut = '\0';
                rc = cf_mkdirs(droot, rroot, nm, CF_NOLINK);
                *cut = '/';
            }
            if (rc != 0 || z_is_dir_name(e->name)) {
                xfree(nm);
                if (rc != 0) { if (rc == CF_OUT) why = outside; goto bad; }
                continue;
            }
            size_t ds = (size_t)e->lho + 30 + z_u16(d + e->lho + 26) + z_u16(d + e->lho + 28);
            uint8_t* data = (uint8_t*)xmalloc((size_t)e->usize + 1);
            bool ok;
            if (e->method == 0) { if (e->usize) memcpy(data, d + ds, e->usize); ok = true; }
            else ok = z_inflate(d + ds, e->csize, data, e->usize);
            if (ok && z_crc32(data, e->usize) != e->crc) ok = false;
            FILE* f = NULL;
            if (!ok) why = "an entry is damaged";
            else {
                CfAt at;
                rc = cf_place(droot, rroot, nm, CF_NOLINK, &at);
                if (rc == 0) f = cf_fopen(&at, CF_NEW, 0666);
                if (rc == CF_OUT) why = outside;
                else if (!f && rc == 0 && errno == EEXIST) why = "a file already exists there";
                cf_done(&at);
            }
            xfree(nm);
            if (!f) { xfree(data); goto bad; }
            size_t wr = e->usize ? fwrite(data, 1, e->usize, f) : 0;
            bool wok = (wr == e->usize) && fflush(f) == 0 && !ferror(f);
            if (fclose(f) != 0) wok = false;
            xfree(data);
            if (!wok) goto bad;
        }
        dh_close(droot);
    }
    z_free_ents(ents, cnt);
    xfree(d);
    return hua_pass(hua_nothing());
bad:
    dh_close(droot);
    z_free_ents(ents, cnt);
    xfree(d);
    return fs_failed(zpath, why);
}

static void z_put16(SB* sb, uint32_t v) { char c[2] = { (char)(v & 255), (char)((v >> 8) & 255) }; sb_append(sb, c, 2); }
static void z_put32(SB* sb, uint32_t v) { z_put16(sb, v & 0xFFFF); z_put16(sb, v >> 16); }

HuaVal hua_cap_zip(HuaVal cap, HuaVal dest, HuaVal paths) {
    WIN_NAME(cap, dest);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) {
        HuaVal fv[1] = { dest };
        const char* fn[1] = { "path" };
        return hua_fail(hua_data("fs.Denied", 1, 1, fn, fv, NULL));
    }
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return zfake_zip(cap, dest, paths);
    int64_t cnt = (paths.tag == HUA_LIST && paths.as.l) ? paths.as.l->len : 0;
    if (cnt > ZIP_MAX_ENTRIES) return fs_failed(dest, "too many files");
    bool den_d = false;
    HuaVal rdest = z_real_path(cap, dest, &den_d);
    if (den_d) return fs_denied(dest);
    if (!cap_confined(cap) && fs_path_exists(rdest.as.t ? rdest.as.t : "")) return fs_failed(dest, "the destination already exists");
    if (cap_confined(cap)) {
        CfAt at;
        CfSt st;
        memset(&st, 0, sizeof st);
        if (cf_find(cap, dest.as.t, CF_SELF, &at) == 0) cf_stat(&at, &st);
        cf_done(&at);
        if (st.there) return fs_failed(dest, "the destination already exists");
    }
    SB body = {0}, cd = {0};
    uint64_t total = 0;
    for (int64_t i = 0; i < cnt; i++) {
        HuaVal pv = paths.as.l->items[i];
        const char* nm = (pv.tag == HUA_TEXT && pv.as.t) ? pv.as.t : "";
        const char* bad = z_name_fault(nm);
        if (bad) { xfree(body.buf); xfree(cd.buf); return fs_failed(pv, bad); }
        if (fs_bad_name(cap, pv)) { xfree(body.buf); xfree(cd.buf); return fs_badpath(pv); }
        bool den_p = false;
        HuaVal rp = z_real_path(cap, pv, &den_p);
        if (den_p) { xfree(body.buf); xfree(cd.buf); return fs_denied(pv); }
        size_t n = 0; const char* why = "";
        HuaVal fail = hua_nothing();
        uint8_t* data = cap_confined(cap) ? z_read_in(cap, pv, &n, &why, &fail) : z_read_file(rp.as.t ? rp.as.t : "", &n, &why);
        if (!data) {
            xfree(body.buf); xfree(cd.buf);
            bool out = fail.tag == HUA_RES && fail.as.res.val->as.d->variant_tag == 1;   /* fs.Denied */
            if (out) return fail;
            if (!cap_confined(cap) && !fs_path_exists(rp.as.t ? rp.as.t : "")) return fs_notfound(pv);
            if (fail.tag == HUA_RES && fail.as.res.val->as.d->variant_tag == 0) return fail;   /* fs.NotFound */
            return fs_failed(pv, why[0] ? why : "cannot open the file");
        }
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
    FILE* f = NULL;
    if (cap_confined(cap)) {
        CfAt at;
        int rc = cf_find(cap, dest.as.t, CF_SELF, &at);
        if (rc == 0) f = cf_fopen(&at, CF_NEW, 0666);
        cf_done(&at);
        if (rc == CF_OUT) { xfree(all.buf); return fs_denied(dest); }
    } else f = z_fopen_excl(rdest.as.t ? rdest.as.t : "");
    if (!f) { xfree(all.buf); return fs_failed(dest, "cannot write the zip"); }
    size_t wr = fwrite(all.buf, 1, all.len, f);
    bool okw = (wr == all.len) && fflush(f) == 0 && !ferror(f);
    if (fclose(f) != 0) okw = false;
    xfree(all.buf);
    if (!okw) return fs_failed(dest, "cannot write the zip");
    return hua_pass(hua_nothing());
}

/* ---- zip on fs.fake: the archive is a file of the fake disk, written and read like the real one (stored entries, the same
   checks: safe names, no repeated name, no file that is also a folder, nothing already there, CRC), with no links to worry about. */
static uint8_t* zfake_read(HuaVal cap, HuaVal path, size_t* n, HuaVal* fail) {
    HuaVal r = hua_cap_read_bytes(cap, path);
    if (r.tag == HUA_RES && !r.as.res.ok) { *fail = r; return NULL; }
    HuaVal b = *r.as.res.val;
    *n = (b.tag == HUA_BYTES && b.as.y) ? (size_t)b.as.y->len : 0;
    uint8_t* d = (uint8_t*)xmalloc(*n + 1);
    if (*n) memcpy(d, b.as.y->data, *n);
    d[*n] = 0;
    return d;
}

static HuaVal zfake_join(HuaVal dest, const char* name) {
    SB out = {0};
    sb_str(&out, dest.tag == HUA_TEXT && dest.as.t ? dest.as.t : "");
    if (out.len && out.buf[out.len - 1] != '/' && out.buf[out.len - 1] != '\\') sb_append(&out, "/", 1);
    for (const char* q = name; *q; q++) { char c = (*q == '\\') ? '/' : *q; sb_append(&out, &c, 1); }
    HuaVal t = hua_text(out.buf ? out.buf : "");
    xfree(out.buf);
    return t;
}

static HuaVal zfake_list(HuaVal cap, HuaVal zpath) {
    size_t n = 0; HuaVal fail = hua_nothing(); const char* why = "";
    uint8_t* d = zfake_read(cap, zpath, &n, &fail);
    if (!d) return fail;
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

static HuaVal zfake_unzip(HuaVal cap, HuaVal zpath, HuaVal dest) {
    size_t n = 0; HuaVal fail = hua_nothing(); const char* why = "";
    uint8_t* d = zfake_read(cap, zpath, &n, &fail);
    if (!d) return fail;
    ZEnt* ents = NULL;
    int cnt = z_parse(d, n, &ents, &why);
    if (cnt < 0) { xfree(d); return fs_failed(zpath, why); }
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
    {
        ZKey* keys = (ZKey*)xmalloc(((size_t)cnt + 1) * sizeof(ZKey));
        for (int i = 0; i < cnt; i++) {
            SB k = {0};
            sb_str(&k, "");
            for (const char* q = ents[i].name; *q; q++) { char c = (*q == '\\') ? '/' : *q; sb_append(&k, &c, 1); }
            keys[i].dir = z_is_dir_name(ents[i].name);
            while (k.len > 0 && k.buf[k.len - 1] == '/') k.buf[--k.len] = '\0';
            keys[i].key = k.buf;
        }
        ZKey* sorted = (ZKey*)xmalloc(((size_t)cnt + 1) * sizeof(ZKey));
        for (int i = 0; i < cnt; i++) sorted[i] = keys[i];
        qsort(sorted, (size_t)cnt, sizeof(ZKey), z_cmp_keys);
        const char* clash = NULL;
        for (int i = 1; i < cnt && !clash; i++) if (strcmp(sorted[i - 1].key, sorted[i].key) == 0) clash = "the archive holds the same name twice";
        for (int i = 0; i < cnt && !clash; i++) {
            char* tmp = xstrdup(keys[i].key);
            for (size_t k = 0; tmp[k] && !clash; k++) {
                if (tmp[k] != '/') continue;
                tmp[k] = '\0';
                ZKey probe; probe.key = tmp; probe.dir = false;
                ZKey* hit = (ZKey*)bsearch(&probe, sorted, (size_t)cnt, sizeof(ZKey), z_cmp_keys);
                if (hit && !hit->dir) clash = "an entry is both a file and a folder";
                tmp[k] = '/';
            }
            xfree(tmp);
        }
        for (int i = 0; i < cnt && !clash; i++) {
            ZEnt* e = &ents[i];
            HuaVal target = zfake_join(dest, e->name);
            if (!keys[i].dir && hua_cap_exists(cap, target).as.b) clash = "a file already exists there";
            if (!clash && !keys[i].dir) {
                size_t ds = (size_t)e->lho + 30 + z_u16(d + e->lho + 26) + z_u16(d + e->lho + 28);
                uint8_t* data = (uint8_t*)xmalloc((size_t)e->usize + 1);
                bool ok;
                if (e->method == 0) { if (e->usize) memcpy(data, d + ds, e->usize); ok = true; }
                else ok = z_inflate(d + ds, e->csize, data, e->usize);
                if (ok && z_crc32(data, e->usize) != e->crc) ok = false;
                xfree(data);
                if (!ok) clash = "an entry is damaged";
            }
        }
        for (int i = 0; i < cnt; i++) xfree(keys[i].key);
        xfree(keys); xfree(sorted);
        if (clash) { why = clash; goto bad; }
    }
    {
        HuaVal mk = hua_cap_make_dir(cap, dest);
        if (mk.tag == HUA_RES && !mk.as.res.ok) { z_free_ents(ents, cnt); xfree(d); return mk; }
    }
    for (int i = 0; i < cnt; i++) {
        ZEnt* e = &ents[i];
        HuaVal target = zfake_join(dest, e->name);
        if (z_is_dir_name(e->name)) {
            HuaVal mk = hua_cap_make_dir(cap, target);
            if (mk.tag == HUA_RES && !mk.as.res.ok) { z_free_ents(ents, cnt); xfree(d); return mk; }
            continue;
        }
        const char* tp = target.as.t;
        size_t k = strlen(tp);
        while (k > 0 && tp[k - 1] != '/') k--;
        if (k > 1) {
            char* par = (char*)xmalloc(k);
            memcpy(par, tp, k - 1);
            par[k - 1] = '\0';
            HuaVal mk = hua_cap_make_dir(cap, hua_text(par));
            xfree(par);
            if (mk.tag == HUA_RES && !mk.as.res.ok) { z_free_ents(ents, cnt); xfree(d); return mk; }
        }
        size_t ds = (size_t)e->lho + 30 + z_u16(d + e->lho + 26) + z_u16(d + e->lho + 28);
        uint8_t* data = (uint8_t*)xmalloc((size_t)e->usize + 1);
        bool ok;
        if (e->method == 0) { if (e->usize) memcpy(data, d + ds, e->usize); ok = true; }
        else ok = z_inflate(d + ds, e->csize, data, e->usize);
        if (!ok) { xfree(data); why = "an entry is damaged"; goto bad; }
        HuaVal wr = hua_cap_write_bytes(cap, target, hua_bytes_n((const char*)data, e->usize));
        xfree(data);
        if (wr.tag == HUA_RES && !wr.as.res.ok) { z_free_ents(ents, cnt); xfree(d); return wr; }
    }
    z_free_ents(ents, cnt);
    xfree(d);
    return hua_pass(hua_nothing());
bad:
    z_free_ents(ents, cnt);
    xfree(d);
    return fs_failed(zpath, why);
}

static HuaVal zfake_zip(HuaVal cap, HuaVal dest, HuaVal paths) {
    int64_t cnt = (paths.tag == HUA_LIST && paths.as.l) ? paths.as.l->len : 0;
    if (cnt > ZIP_MAX_ENTRIES) return fs_failed(dest, "too many files");
    if (hua_cap_exists(cap, dest).as.b) return fs_failed(dest, "the destination already exists");
    SB body = {0}, cd = {0};
    uint64_t total = 0;
    for (int64_t i = 0; i < cnt; i++) {
        HuaVal pv = paths.as.l->items[i];
        const char* nm = (pv.tag == HUA_TEXT && pv.as.t) ? pv.as.t : "";
        const char* bad = z_name_fault(nm);
        if (bad) { xfree(body.buf); xfree(cd.buf); return fs_failed(pv, bad); }
        size_t n = 0; HuaVal fail = hua_nothing();
        uint8_t* data = zfake_read(cap, pv, &n, &fail);
        if (!data) { xfree(body.buf); xfree(cd.buf); return fail; }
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
    HuaVal wr = hua_cap_write_bytes(cap, dest, hua_bytes_n(all.buf ? all.buf : "", all.len));
    xfree(all.buf);
    return wr;
}

/* ---------------------------------------------------------------- fs info and copy
   files.info(p) -> fs.Info(size, modified, is_folder) fails fs.Error: size in bytes (0 for a folder), modified in milliseconds
   since 1970-01-01 UTC, is_folder. On the fake disk `modified` is a counter that rises with every write (0 for a file that was
   seeded and never written, 0 for a folder): only the order of two values means something there.
   files.copy(src, dst) -> Nothing fails fs.Error: copies one file's bytes to a new name. Never replaces what is there (Failed
   "the destination already exists"), the folder of dst must exist, a folder as src is refused. UNTESTED-MAC. */
static HuaVal make_fs_info(int64_t size, int64_t modified, bool is_folder, bool is_link) {
    const char* fn[4] = { "size", "modified", "is_folder", "is_link" };
    HuaVal fv[4] = { hua_int(size), hua_int(modified), hua_bool(is_folder), hua_bool(is_link) };
    return hua_data("fs.Info", 0, 4, fn, fv, NULL);
}

#ifdef _WIN32
/* Is this reparse point a link? A symbolic link and a junction stand for another name, which Windows marks with one bit of the tag; a OneDrive
   placeholder, a deduplicated or a compressed file does not. When the tag cannot be read the answer is yes, so a folder walk does not enter it. */
static bool win_reparse_is_link(const wchar_t* w) {
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) return true;
    FILE_ATTRIBUTE_TAG_INFO ti;
    BOOL ok = GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof ti);
    CloseHandle(h);
    return !ok || (ti.ReparseTag & 0x20000000u) != 0;
}
#endif

static HuaVal real_info(const char* p, HuaVal orig) {
#ifdef _WIN32
    wchar_t* w = path_wide(p);
    WIN32_FILE_ATTRIBUTE_DATA fa;
    BOOL ok = GetFileAttributesExW(w, GetFileExInfoStandard, &fa);
    DWORD e = ok ? 0 : GetLastError();
    bool lnk = ok && (fa.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && win_reparse_is_link(w);
    xfree(w);
    if (!ok) return fs_win_error(orig, e, "cannot read the file information");
    bool dir = (fa.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    uint64_t sz = ((uint64_t)fa.nFileSizeHigh << 32) | (uint64_t)fa.nFileSizeLow;
    uint64_t ft = ((uint64_t)fa.ftLastWriteTime.dwHighDateTime << 32) | (uint64_t)fa.ftLastWriteTime.dwLowDateTime;
    int64_t ms = ft >= 116444736000000000ULL ? (int64_t)((ft - 116444736000000000ULL) / 10000ULL) : 0;
    return hua_pass(make_fs_info(dir ? 0 : (int64_t)sz, ms, dir, lnk));
#else
    struct stat lst;
    bool lnk = (lstat(p, &lst) == 0 && S_ISLNK(lst.st_mode));
    struct stat st;
    if (stat(p, &st) != 0) {
        if (!lnk && (errno == ENOENT || errno == ENOTDIR || errno == ENAMETOOLONG)) return fs_notfound(orig);
        if (!lnk || (errno != ENOENT && errno != ENOTDIR && errno != ELOOP)) return fs_failed(orig, "cannot read the file information");
        st = lst;   /* a link that leads nowhere is there, and it is a link (the same answer as on Windows) */
        st.st_size = 0;
    }
    bool dir = S_ISDIR(st.st_mode);
#if defined(__APPLE__)
    int64_t ms = (int64_t)st.st_mtimespec.tv_sec * 1000 + (int64_t)(st.st_mtimespec.tv_nsec / 1000000);
#else
    int64_t ms = (int64_t)st.st_mtim.tv_sec * 1000 + (int64_t)(st.st_mtim.tv_nsec / 1000000);
#endif
    return hua_pass(make_fs_info(dir ? 0 : (int64_t)st.st_size, ms, dir, lnk));
#endif
}

static HuaVal ffs_info(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    if (c.bad) r = fs_notfound(orig);
    else if (ffs_dir(*mpp, c.p)) r = hua_pass(make_fs_info(0, 0, true, false));
    else if (!c.slash && ffs_file(*mpp, c.p)) {
        HuaVal stored = *hua_map_get(*mpp, hua_text(c.p)).as.opt.inner;
        int64_t n = 0;
        if (stored.tag == HUA_BYTES) n = stored.as.y ? stored.as.y->len : 0;
        else if (stored.tag == HUA_TEXT && stored.as.t) n = (int64_t)strlen(stored.as.t);
        r = hua_pass(make_fs_info(n, ffs_mtime(*mpp, c.p), false, false));
    } else r = fs_notfound(orig);
    xfree(c.p);
    return r;
}

HuaVal hua_cap_info(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (cap_confined(cap)) return cf_info(cap, path);
    bool den = false;
    HuaVal full = (cap.tag == HUA_CAP) ? cap_join(cap, path.as.t, &den) : path;
    if (den) return fs_denied(path);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return ffs_info(cap.as.cap->fake_files, full.as.t ? full.as.t : "", path);
    return real_info(full.as.t ? full.as.t : "", path);
}

static HuaVal real_realpath(const char* p, HuaVal orig) {
#ifdef _WIN32
    wchar_t* w = path_wide(p);
    wchar_t* fp = win_final_path(w);
    if (!fp) {
        DWORD a = GetFileAttributesW(w);
        DWORD e = (a == INVALID_FILE_ATTRIBUTES) ? GetLastError() : 0;
        xfree(w);
        if (a == INVALID_FILE_ATTRIBUTES) return fs_win_error(orig, e, "cannot resolve the path");
        return fs_failed(orig, "cannot resolve the path");
    }
    xfree(w);
    const wchar_t* s = fp;
    char* u8 = NULL;
    if (wcsncmp(s, L"\\\\?\\UNC\\", 8) == 0) {
        size_t rest_len = wcslen(s + 8);
        wchar_t* unc = (wchar_t*)malloc((rest_len + 3) * sizeof(wchar_t));
        if (unc) {
            unc[0] = L'\\'; unc[1] = L'\\';
            memcpy(unc + 2, s + 8, (rest_len + 1) * sizeof(wchar_t));
            u8 = rt_utf8_malloc(unc);
            free(unc);
        }
    } else {
        if (wcsncmp(s, L"\\\\?\\", 4) == 0) s += 4;
        u8 = rt_utf8_malloc(s);
    }
    free(fp);
    if (!u8) return fs_failed(orig, "cannot resolve the path");
    HuaVal res = hua_pass(hua_text(u8));
    free(u8);
    return res;
#else
    char* rp = realpath(p, NULL);
    if (!rp) {
        if (errno == ENOENT || errno == ENOTDIR || errno == ENAMETOOLONG) return fs_notfound(orig);
        if (errno == EACCES) return fs_denied(orig);
        return fs_failed(orig, "cannot resolve the path");
    }
    size_t plen = strlen(p);
    if (plen > 1 && p[plen - 1] == '/' && !fs_dir_exists(rp)) {
        free(rp);
        return fs_notfound(orig);
    }
    HuaVal res = hua_pass(hua_text(rp));
    free(rp);
    return res;
#endif
}

static HuaVal ffs_realpath(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    if (!c.bad && (ffs_dir(*mpp, c.p) || (!c.slash && ffs_file(*mpp, c.p)))) {
        r = hua_pass(hua_text(c.p));
    } else {
        r = fs_notfound(orig);
    }
    xfree(c.p);
    return r;
}

HuaVal hua_cap_realpath(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (cap_confined(cap)) return cf_realpath(cap, path);
    bool den = false;
    HuaVal full = (cap.tag == HUA_CAP) ? cap_join(cap, path.as.t, &den) : path;
    if (den) return fs_denied(path);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return ffs_realpath(cap.as.cap->fake_files, full.as.t ? full.as.t : "", path);
    return real_realpath(full.as.t ? full.as.t : "", path);
}

static void fs_unlink_path(const char* p) {
#ifdef _WIN32
    wchar_t* w = path_wide(p);
    _wremove(w);
    xfree(w);
#else
    unlink(p);
#endif
}

/* everything of one open file into another; both are closed */
static bool copy_stream(FILE* in, FILE* out) {
    char* buf = (char*)xmalloc(65536);
    bool ok = true;
    for (;;) {
        size_t got = fread(buf, 1, 65536, in);
        if (got > 0 && fwrite(buf, 1, got, out) != got) { ok = false; break; }
        if (got < 65536) { if (ferror(in)) ok = false; break; }
    }
    xfree(buf);
    fclose(in);
    if (fflush(out) != 0 || ferror(out)) ok = false;
    if (fclose(out) != 0) ok = false;
    return ok;
}

static HuaVal real_copy(const char* s, const char* d, HuaVal src) {
    if (!fs_path_exists(s)) return fs_notfound(src);
    if (fs_dir_exists(s)) return fs_failed(src, "copy copies files, not folders");
    if (fs_path_exists_noslash(d)) return fs_failed(src, "the destination already exists");
    const char* nodest = "cannot copy (is the destination folder there?)";
#ifdef _WIN32
    if (!fs_win_path_strict(s, false) || !fs_win_path_strict(d, true)) return fs_failed(src, nodest);
#endif
    FILE* in = rt_fopen(s, "rb");
    if (!in) {
#ifdef _WIN32
        return fs_win_error(src, GetLastError(), "cannot read the file");
#else
        return fs_failed(src, "cannot read the file");
#endif
    }
    FILE* out = fopen_excl_mode(d, copy_mode(in));
    if (!out) {
        fclose(in);
        if (fs_path_exists_noslash(d)) return fs_failed(src, "the destination already exists");
        return fs_failed(src, nodest);
    }
    if (!copy_stream(in, out)) { fs_unlink_path(d); return fs_failed(src, "cannot copy the file"); }
    return hua_pass(hua_nothing());
}

static HuaVal ffs_copy(HuaVal* mpp, const char* sfull, const char* dfull, HuaVal orig) {
    FfsPath s = ffs_canon(*mpp, sfull, true);
    FfsPath d = ffs_canon(*mpp, dfull, true);
    HuaVal r;
    bool s_file = !s.bad && !s.slash && ffs_file(*mpp, s.p);
    bool s_dir = !s.bad && ffs_dir(*mpp, s.p);
    bool d_any = !d.bad && (ffs_file(*mpp, d.p) || ffs_dir(*mpp, d.p));
    if (!s_file && s_dir) r = ffs_failed(orig, "copy copies files, not folders");
    else if (!s_file) r = ffs_fail_path("fs.NotFound", orig);
    else if (d_any) r = ffs_failed(orig, "the destination already exists");
    else {
        bool ok = !d.bad && !d.slash && !ffs_root(d.p);
        if (ok) {
            char* par = ffs_parent(d.p);
            ok = ffs_dir(*mpp, par);
            xfree(par);
        }
        if (!ok) r = ffs_failed(orig, "cannot copy (is the destination folder there?)");
        else {
            HuaVal val = *hua_map_get(*mpp, hua_text(s.p)).as.opt.inner;
            hua_map_set(mpp, hua_text(d.p), val);
            ffs_stamp(mpp, d.p);
            r = hua_pass(hua_nothing());
        }
    }
    xfree(s.p);
    xfree(d.p);
    return r;
}

HuaVal hua_cap_copy(HuaVal cap, HuaVal src, HuaVal dst) {
    WIN_NAME(cap, src);
    WIN_NAME(cap, dst);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) return fs_denied(src);
    if (cap_confined(cap)) return cf_copy(cap, src, dst);
    bool den = false, den2 = false;
    HuaVal rs = (cap.tag == HUA_CAP) ? cap_join(cap, src.as.t, &den) : src;
    HuaVal rd = (cap.tag == HUA_CAP) ? cap_join(cap, dst.as.t, &den2) : dst;
    if (den) return fs_denied(src);
    if (den2) return fs_denied(dst);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files)
        return ffs_copy(cap.as.cap->fake_files, rs.as.t ? rs.as.t : "", rd.as.t ? rd.as.t : "", src);
    return real_copy(rs.as.t ? rs.as.t : "", rd.as.t ? rd.as.t : "", src);
}

/* ---- files.sync(p): what the file holds, and its name, survive a power cut once this returned. Windows: FlushFileBuffers writes the file
   and, on NTFS, the log that holds its name (and an earlier rename). Linux and macOS: fsync the file and then the folder its name is in;
   on macOS only F_FULLFSYNC makes the drive empty its own cache. */
#define SYNC_FOLDER_WHY "sync takes a file, not a folder"

#ifndef _WIN32
/* 0, or -1 with errno */
static int fs_flush_path(const char* p, bool dir) {
    int flags = O_CLOEXEC | O_NONBLOCK;   /* O_NONBLOCK: a pipe put there after the check must not stop us */
    int fd = open(p, flags | O_RDONLY);
    if (fd < 0 && errno == EACCES && !dir) fd = open(p, flags | O_WRONLY);
    if (fd < 0) return -1;
    int r = -1;
#ifdef F_FULLFSYNC
    r = fcntl(fd, F_FULLFSYNC);   /* a file system without it (a network one) gets the fsync below */
#endif
    if (r != 0) do r = fsync(fd); while (r != 0 && errno == EINTR);
    int e = errno;
    close(fd);
    errno = e;
    return r;
}

/* the folder that holds the name p; a file system where a folder cannot be flushed (EINVAL) keeps names by itself */
static bool fs_flush_parent(const char* p) {
    char* d = xstrdup(p);
    char* slash = strrchr(d, '/');
    if (slash) slash[slash == d ? 1 : 0] = '\0';
    int r = fs_flush_path(slash ? d : ".", true);
    if (r != 0 && (errno == EINVAL || errno == ENOTSUP)) r = 0;
    xfree(d);
    return r == 0;
}
#endif

static HuaVal real_sync(const char* p, HuaVal orig) {
    const char* why = "cannot flush the file to the disk";
#ifdef _WIN32
    if (!fs_path_exists(p) || !fs_win_path_strict(p, false)) return fs_notfound(orig);
    if (fs_dir_exists(p)) return fs_failed(orig, SYNC_FOLDER_WHY);
    wchar_t* w = path_wide(p);
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD e = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    xfree(w);
    if (h == INVALID_HANDLE_VALUE) return fs_win_error(orig, e, "cannot open the file to flush it (in use or read-only?)");
    BOOL ok = FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) return fs_failed(orig, why);
#else
    struct stat st, ln;
    if (stat(p, &st) != 0) {
        if (errno == ENOENT || errno == ENOTDIR || errno == ENAMETOOLONG) return fs_notfound(orig);
        return fs_failed(orig, why);
    }
    if (S_ISDIR(st.st_mode)) return fs_failed(orig, SYNC_FOLDER_WHY);
    if (!S_ISREG(st.st_mode)) return fs_failed(orig, "not a regular file");
    if (fs_flush_path(p, false) != 0) return fs_failed(orig, why);
    if (!fs_flush_parent(p)) return fs_failed(orig, "cannot flush the folder of the file to the disk");
    if (lstat(p, &ln) == 0 && S_ISLNK(ln.st_mode)) {   /* through a link: also the folder the file itself is in */
        char* rp = realpath(p, NULL);
        bool ok = rp && fs_flush_parent(rp);
        free(rp);
        if (!ok) return fs_failed(orig, "cannot flush the folder of the file to the disk");
    }
#endif
    return hua_pass(hua_nothing());
}

/* a fake disk loses nothing: only the answer is the same */
static HuaVal ffs_sync(HuaVal* mpp, const char* full, HuaVal orig) {
    FfsPath c = ffs_canon(*mpp, full, true);
    HuaVal r;
    if (c.bad) r = fs_notfound(orig);
    else if (ffs_dir(*mpp, c.p)) r = fs_failed(orig, SYNC_FOLDER_WHY);
    else if (c.slash || !ffs_file(*mpp, c.p)) r = fs_notfound(orig);
    else r = hua_pass(hua_nothing());
    xfree(c.p);
    return r;
}

HuaVal hua_cap_sync(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (cap.tag == HUA_CAP && cap.as.cap->read_only) return fs_denied(path);
    if (cap_confined(cap)) return cf_sync(cap, path);
    bool den = false;
    HuaVal full = (cap.tag == HUA_CAP) ? cap_join(cap, path.as.t, &den) : path;
    if (den) return fs_denied(path);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_files) return ffs_sync(cap.as.cap->fake_files, full.as.t ? full.as.t : "", path);
    return real_sync(full.as.t ? full.as.t : "", path);
}

/* ---------------------------------------------------------------- files inside one folder
   A capability made by files.read_only(dir) or files.within(dir) reaches the disk only through this part. Checking a path and then using it
   are two steps, and whoever can write in the folder can put a link in its place in between. So nothing here is looked up twice: the folder
   is opened, every name on the way is opened from the folder before it without following a link, a link that is found is read and its
   names are walked the same way, and the last name is opened (made, renamed, removed) from the folder that is then held open, again without
   following a link. Linux and macOS: openat and its relatives with O_NOFOLLOW; Windows: NtCreateFile relative to a handle with
   OBJ_DONT_REPARSE. What this cannot see: a hard link to a file outside, another disk mounted inside the folder, and a
   subfolder that somebody moves out of the folder while a call is using it. Errors are kept in errno on every system. */
#ifdef _WIN32
/* ---- the system calls, Windows */
typedef struct { USHORT Length, MaximumLength; PWSTR Buffer; } CfStr;
typedef struct { ULONG Length; HANDLE RootDirectory; CfStr* ObjectName; ULONG Attributes; PVOID SecurityDescriptor, Qos; } CfObj;
typedef struct { union { LONG Status; PVOID Pointer; } u; ULONG_PTR Information; } CfIo;
typedef LONG (NTAPI *CfNtCreateFile)(PHANDLE, ACCESS_MASK, CfObj*, CfIo*, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
typedef LONG (NTAPI *CfNtSetInfo)(HANDLE, CfIo*, PVOID, ULONG, int);
typedef struct { ULONG Flags; HANDLE RootDirectory; ULONG FileNameLength; WCHAR FileName[1]; } CfRename;
static CfNtCreateFile g_nt_create = NULL;
static CfNtSetInfo g_nt_set_info = NULL;

static bool cf_nt_ready(void) {
    if (!g_nt_create) {
        HMODULE m = GetModuleHandleW(L"ntdll.dll");
        if (m) {
            g_nt_set_info = (CfNtSetInfo)(void*)GetProcAddress(m, "NtSetInformationFile");
            g_nt_create = (CfNtCreateFile)(void*)GetProcAddress(m, "NtCreateFile");
        }
    }
    return g_nt_create && g_nt_set_info;
}

static int cf_nt_errno(LONG st) {
    switch ((ULONG)st) {
        case 0xC0000034u: case 0xC000003Au: case 0xC000000Fu: return ENOENT;
        case 0xC0000103u: return ENOTDIR;
        case 0xC00000BAu: return EISDIR;
        case 0xC0000035u: return EEXIST;
        case 0xC000050Bu: return ELOOP;       /* a link where none may be */
        case 0xC0000101u: return ENOTEMPTY;
        case 0xC0000033u: return EINVAL;
        case 0xC00000D4u: return EXDEV;
        case 0xC000007Fu: return ENOSPC;
        case 0xC0000022u: case 0xC0000043u: case 0xC0000056u: case 0xC0000061u: return EACCES;
        default: return EIO;
    }
}

/* One name as Windows itself would read it (dots and spaces at the end dropped), NULL for one that names no file: a device such as NUL, a
   name with a ':' (another stream of a file) or a separator. "." is the empty name: the folder itself. */
static wchar_t* cf_name(const char* name) {
    if (strcmp(name, ".") == 0) return fs_wide("");
    wchar_t* w = fs_wide(name);
    size_t n = wcslen(w);
    while (n > 0 && (w[n - 1] == L'.' || w[n - 1] == L' ')) w[--n] = L'\0';
    static const wchar_t* dev[] = { L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$", NULL };
    bool bad = n == 0 || wcspbrk(w, L":/\\") != NULL;
    for (int i = 0; dev[i] && !bad; i++) bad = _wcsicmp(w, dev[i]) == 0;
    if (n == 4 && (_wcsnicmp(w, L"COM", 3) == 0 || _wcsnicmp(w, L"LPT", 3) == 0) && w[3] >= L'0' && w[3] <= L'9') bad = true;
    if (bad) { xfree(w); errno = EINVAL; return NULL; }
    return w;
}

/* disp: 1 open, 2 make new, 3 open or make, 5 open or make, empty. `self` opens a link itself, else a link is ELOOP. */
static HANDLE cf_nt(Dh dir, const char* name, DWORD access, ULONG disp, ULONG opts, bool self, PSECURITY_DESCRIPTOR sd) {
    if (!cf_nt_ready()) { errno = EIO; return DH_NONE; }
    wchar_t* w = cf_name(name);
    if (!w) return DH_NONE;
    CfStr us;
    us.Length = us.MaximumLength = (USHORT)(wcslen(w) * sizeof(wchar_t));
    us.Buffer = w;
    CfObj oa;
    memset(&oa, 0, sizeof oa);
    oa.Length = sizeof oa;
    oa.RootDirectory = dir;
    oa.ObjectName = &us;
    oa.Attributes = 0x40u /* OBJ_CASE_INSENSITIVE */ | (self ? 0u : 0x1000u /* OBJ_DONT_REPARSE */);
    oa.SecurityDescriptor = sd;
    CfIo io;
    memset(&io, 0, sizeof io);
    HANDLE h = DH_NONE;
    LONG st = g_nt_create(&h, access | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          disp, opts | 0x20u /* FILE_SYNCHRONOUS_IO_NONALERT */ | (self ? 0x200000u /* FILE_OPEN_REPARSE_POINT */ : 0u), NULL, 0);
    xfree(w);
    if (st < 0) { errno = cf_nt_errno(st); return DH_NONE; }
    return h;
}
#define CF_NT_DIR 0x1u
#define CF_NT_FILE 0x40u

static void dh_close(Dh d) { if (d != DH_NONE) CloseHandle(d); }

static int cf_dir(Dh dir, const char* name, Dh* out) {
    *out = cf_nt(dir, name, FILE_READ_ATTRIBUTES | FILE_TRAVERSE, 1, CF_NT_DIR, false, NULL);
    return *out == DH_NONE ? -1 : 0;
}

/* an ordinary path, links and all: the folder that the program itself named */
static Dh cf_open_folder(const char* path) {
    wchar_t* w = path_wide(path);
    HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES | FILE_TRAVERSE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    DWORD e = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    xfree(w);
    if (h == INVALID_HANDLE_VALUE) { errno = (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND || e == ERROR_INVALID_NAME) ? ENOENT : EACCES; return DH_NONE; }
    BY_HANDLE_FILE_INFORMATION fi;
    if (!GetFileInformationByHandle(h, &fi) || !(fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) { CloseHandle(h); errno = ENOTDIR; return DH_NONE; }
    return h;
}

static bool cf_is_link(HANDLE h) {
    FILE_ATTRIBUTE_TAG_INFO ti;
    if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof ti)) return true;
    return (ti.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (ti.ReparseTag & 0x20000000u);
}

/* 1: `name` is a link, and *target (xmalloc) is what it names; 0: it is not one, or not there; CF_OUT: a link of a kind that is not followed */
static int cf_link(Dh dir, const char* name, char** target) {
    HANDLE h = cf_nt(dir, name, FILE_READ_ATTRIBUTES, 1, 0, true, NULL);
    if (h == DH_NONE) return 0;
    if (!cf_is_link(h)) { CloseHandle(h); return 0; }
    unsigned char* b = (unsigned char*)xmalloc(16384);
    DWORD n = 0;
    int r = CF_OUT;
    if (DeviceIoControl(h, 0x000900A8 /* FSCTL_GET_REPARSE_POINT */, NULL, 0, b, 16384, &n, NULL) && n > 20) {
        ULONG tag, flags = 0;
        USHORT off, len;
        memcpy(&tag, b, 4);
        memcpy(&off, b + 8, 2);
        memcpy(&len, b + 10, 2);
        size_t at = 16;
        bool sym = tag == 0xA000000Cu;
        if (sym) { memcpy(&flags, b + 16, 4); at = 20; }
        if ((sym || tag == 0xA0000003u) && at + off + len <= n) {
            wchar_t* w = (wchar_t*)xmalloc((size_t)len + 2 * sizeof(wchar_t));
            memcpy(w, b + at + off, len);
            w[len / 2] = L'\0';
            if (wcsncmp(w, L"\\??\\", 4) == 0) w[1] = L'\\';   /* the kernel's spelling of the prefix that win_plain takes off */
            win_plain(w);
            bool rel = sym && (flags & 1u);
            if (!(rel && (w[0] == L'\\' || w[0] == L'/'))) {   /* a link from the top of the current drive is never one to a place in here */
                char* u = rt_utf8_malloc(w);
                if (u) { *target = xstrdup(u); free(u); r = 1; }
            }
            xfree(w);
        }
    }
    xfree(b);
    CloseHandle(h);
    return r;
}

static void cf_stat(const CfAt* a, CfSt* st) {
    memset(st, 0, sizeof *st);
    HANDLE h = cf_nt(a->dir, a->name, FILE_READ_ATTRIBUTES, 1, 0, true, NULL);
    if (h == DH_NONE) return;
    BY_HANDLE_FILE_INFORMATION fi;
    if (GetFileInformationByHandle(h, &fi)) {
        st->there = true;
        st->dir = (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        st->link = cf_is_link(h);
        st->regular = !st->dir && !st->link;
        st->size = st->dir ? 0 : (int64_t)(((uint64_t)fi.nFileSizeHigh << 32) | fi.nFileSizeLow);
        uint64_t ft = ((uint64_t)fi.ftLastWriteTime.dwHighDateTime << 32) | fi.ftLastWriteTime.dwLowDateTime;
        st->ms = ft >= 116444736000000000ULL ? (int64_t)((ft - 116444736000000000ULL) / 10000ULL) : 0;
    }
    CloseHandle(h);
}

static FILE* cf_stream(HANDLE h, CfMode mode) {
    int fd = _open_osfhandle((intptr_t)h, _O_BINARY | (mode == CF_R ? _O_RDONLY : mode == CF_A ? _O_WRONLY | _O_APPEND : _O_WRONLY));
    if (fd < 0) { CloseHandle(h); return NULL; }
    FILE* f = _fdopen(fd, mode == CF_R ? "rb" : mode == CF_A ? "ab" : "wb");
    if (!f) _close(fd);
    return f;
}

/* `perm` (Linux and macOS): what the umask takes from, for a file that is made */
static FILE* cf_fopen(const CfAt* a, CfMode mode, int perm) {
    (void)perm;
    if (a->slash) { errno = ENOTDIR; return NULL; }
    DWORD access = mode == CF_R ? FILE_GENERIC_READ : mode == CF_A ? (FILE_GENERIC_WRITE & ~(DWORD)FILE_WRITE_DATA) : FILE_GENERIC_WRITE;
    ULONG disp = mode == CF_R ? 1u : mode == CF_NEW ? 2u : mode == CF_A ? (a->via_link ? 1u : 3u) : (a->via_link ? 4u : 5u);
    HANDLE h = cf_nt(a->dir, a->name, access, disp, CF_NT_FILE, false, NULL);
    if (h == DH_NONE) { if (mode == CF_NEW && errno == ELOOP) errno = EEXIST; return NULL; }
    return cf_stream(h, mode);
}

static int cf_mkdir(const CfAt* a) {
    HANDLE h = cf_nt(a->dir, a->name, FILE_READ_ATTRIBUTES, 2, CF_NT_DIR, false, NULL);
    if (h == DH_NONE) return -1;
    CloseHandle(h);
    return 0;
}

/* a file, an empty folder, or a link (never what it names) */
static int cf_unlink(const CfAt* a) {
    HANDLE h = cf_nt(a->dir, a->name, DELETE | FILE_READ_ATTRIBUTES, 1, 0, true, NULL);
    if (h == DH_NONE) return -1;
    ULONG ex = 0x1u | 0x2u;   /* delete, and take the name away at once even if somebody still reads the file (as DeleteFile does) */
    CfIo io;
    LONG st = g_nt_set_info(h, &io, &ex, sizeof ex, 64 /* FileDispositionInformationEx */);
    if (st < 0 && (ULONG)st != 0xC0000101u && (ULONG)st != 0xC0000121u) {
        BOOLEAN del = TRUE;
        st = g_nt_set_info(h, &io, &del, sizeof del, 13 /* FileDispositionInformation */);
    }
    CloseHandle(h);
    if (st < 0) { errno = cf_nt_errno(st); return -1; }
    return 0;
}

static int cf_rename(const CfAt* s, const CfAt* d, bool replace) {
    wchar_t* w = cf_name(d->name);
    if (!w) return -1;
    size_t wl = wcslen(w) * sizeof(wchar_t);
    HANDLE h = cf_nt(s->dir, s->name, DELETE | FILE_READ_ATTRIBUTES, 1, 0, true, NULL);
    if (h == DH_NONE) { xfree(w); return -1; }
    size_t sz = sizeof(CfRename) + wl;
    CfRename* r = (CfRename*)xmalloc(sz);
    memset(r, 0, sz);
    r->Flags = (replace ? 0x1u : 0u) | 0x2u /* at once, even if somebody still reads the old file */;
    r->RootDirectory = d->dir;
    r->FileNameLength = (ULONG)wl;
    memcpy(r->FileName, w, wl);
    CfIo io;
    LONG st = g_nt_set_info(h, &io, r, (ULONG)sz, 65 /* FileRenameInformationEx */);
    if ((ULONG)st == 0xC000000Du || (ULONG)st == 0xC0000003u || (ULONG)st == 0xC00000BBu || (ULONG)st == 0xC0000010u) {
        r->Flags = replace ? 1u : 0u;   /* a file system without it: the old call, whose first field is the byte ReplaceIfExists */
        st = g_nt_set_info(h, &io, r, (ULONG)sz, 10 /* FileRenameInformation */);
    }
    xfree(r);
    xfree(w);
    CloseHandle(h);
    if (st < 0) { errno = cf_nt_errno(st); return -1; }
    return 0;
}

static int cf_list(const CfAt* a, HuaVal* names) {
    HANDLE h = cf_nt(a->dir, a->name, FILE_LIST_DIRECTORY, 1, CF_NT_DIR, false, NULL);
    if (h == DH_NONE) return -1;
    unsigned char* b = (unsigned char*)xmalloc(65536);
    int rc = 0;
    while (GetFileInformationByHandleEx(h, FileIdBothDirectoryInfo, b, 65536)) {
        for (unsigned char* p = b;;) {
            FILE_ID_BOTH_DIR_INFO* e = (FILE_ID_BOTH_DIR_INFO*)p;
            size_t n = e->FileNameLength / sizeof(wchar_t);
            wchar_t* w = (wchar_t*)xmalloc((n + 1) * sizeof(wchar_t));
            memcpy(w, e->FileName, n * sizeof(wchar_t));
            w[n] = L'\0';
            if (wcscmp(w, L".") != 0 && wcscmp(w, L"..") != 0) {
                char* u = rt_utf8_malloc(w);
                if (u) { hua_list_add(names, hua_text(u)); free(u); }
            }
            xfree(w);
            if (e->NextEntryOffset == 0) break;
            p += e->NextEntryOffset;
        }
    }
    if (GetLastError() != ERROR_NO_MORE_FILES) { errno = EACCES; rc = -1; }
    xfree(b);
    CloseHandle(h);
    return rc;
}

static int cf_flush(const CfAt* a) {
    HANDLE h = cf_nt(a->dir, a->name, FILE_GENERIC_WRITE, 1, CF_NT_FILE, false, NULL);
    if (h == DH_NONE) return -1;
    BOOL ok = FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { errno = EIO; return -1; }
    return 0;
}

/* An access list with one entry: this user, everything. It is protected, so nothing comes down from the folder above; for a folder it is
   handed on to what is made inside. */
typedef struct { SECURITY_DESCRIPTOR sd; void* user; ACL* acl; } CfOwn;
static void cf_own_free(CfOwn* o) { free(o->user); free(o->acl); }
static bool cf_own(CfOwn* o, bool folder) {
    memset(o, 0, sizeof *o);
    HANDLE tok = NULL;
    DWORD n = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return false;
    GetTokenInformation(tok, TokenUser, NULL, 0, &n);
    o->user = n ? malloc(n) : NULL;
    bool ok = o->user && GetTokenInformation(tok, TokenUser, o->user, n, &n);
    CloseHandle(tok);
    if (ok) {
        PSID sid = ((TOKEN_USER*)o->user)->User.Sid;
        DWORD al = (DWORD)(sizeof(ACL) + sizeof(ACCESS_ALLOWED_ACE) + GetLengthSid(sid));
        o->acl = (ACL*)malloc(al);
        ok = o->acl && InitializeAcl(o->acl, al, ACL_REVISION)
            && AddAccessAllowedAceEx(o->acl, ACL_REVISION, folder ? OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE : 0, FILE_ALL_ACCESS, sid)
            && InitializeSecurityDescriptor(&o->sd, SECURITY_DESCRIPTOR_REVISION)
            && SetSecurityDescriptorOwner(&o->sd, sid, FALSE)
            && SetSecurityDescriptorDacl(&o->sd, TRUE, o->acl, FALSE)
            && SetSecurityDescriptorControl(&o->sd, SE_DACL_PROTECTED, SE_DACL_PROTECTED);
    }
    if (!ok) cf_own_free(o);
    return ok;
}

/* does this disk keep access lists at all? FAT and exFAT take one without a word and drop it */
static bool cf_has_acl(HANDLE h) {
    DWORD flags = 0;
    return GetVolumeInformationByHandleW(h, NULL, 0, NULL, NULL, &flags, NULL, 0) && (flags & FILE_PERSISTENT_ACLS);
}

static int cf_private(const CfAt* a) {
    CfOwn own;
    CfSt st;
    cf_stat(a, &st);
    if (!st.there || (a->slash && !st.dir)) { errno = ENOENT; return -1; }
    HANDLE h = cf_nt(a->dir, a->name, READ_CONTROL | WRITE_DAC | WRITE_OWNER | FILE_READ_ATTRIBUTES, 1, st.dir ? CF_NT_DIR : CF_NT_FILE, false, NULL);
    SECURITY_INFORMATION what = OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION;
    if (h == DH_NONE && errno == EACCES) {   /* no right to take it over: fine when it is ours already */
        h = cf_nt(a->dir, a->name, READ_CONTROL | WRITE_DAC | FILE_READ_ATTRIBUTES, 1, st.dir ? CF_NT_DIR : CF_NT_FILE, false, NULL);
        what &= ~(SECURITY_INFORMATION)OWNER_SECURITY_INFORMATION;
    }
    if (h == DH_NONE) return -1;
    if (!cf_has_acl(h)) { CloseHandle(h); errno = ENOTSUP; return -1; }
    bool ok = cf_own(&own, st.dir);
    if (ok) {
        if (!(what & OWNER_SECURITY_INFORMATION)) {
            unsigned char b[256];   /* an owner id has at most 68 bytes */
            DWORD n = 0;
            PSID who = NULL;
            BOOL dflt;
            ok = GetKernelObjectSecurity(h, OWNER_SECURITY_INFORMATION, b, sizeof b, &n) && GetSecurityDescriptorOwner(b, &who, &dflt)
                && who && EqualSid(who, ((TOKEN_USER*)own.user)->User.Sid);
        }
        ok = ok && SetKernelObjectSecurity(h, what, &own.sd) != 0;
        cf_own_free(&own);
    }
    CloseHandle(h);
    if (!ok) { errno = EACCES; return -1; }
    return 0;
}

static int cf_runnable(const CfAt* a) {   /* every file may be run here: only the answers are those of the other systems */
    CfSt st;
    cf_stat(a, &st);
    if (!st.there || (a->slash && !st.dir)) { errno = ENOENT; return -1; }
    if (st.dir) { errno = EISDIR; return -1; }
    return 0;
}

/* a new file that has only its owner in its access list from the moment it is made; *sub: see the macOS twin */
static FILE* cf_new_private(CfAt* a, char** sub, Dh* up) {
    (void)sub; (void)up;
    CfOwn own;
    if (!cf_own(&own, false)) { errno = EACCES; return NULL; }
    HANDLE h = cf_nt(a->dir, a->name, FILE_GENERIC_WRITE, 2, CF_NT_FILE, false, &own.sd);
    cf_own_free(&own);
    if (h == DH_NONE) return NULL;
    if (!cf_has_acl(h)) { CloseHandle(h); (void)cf_unlink(a); errno = ENOTSUP; return NULL; }
    return cf_stream(h, CF_NEW);
}
#else
/* ---- the system calls, Linux and macOS */
#if defined(__linux__) && !defined(O_PATH)
#define O_PATH 010000000   /* glibc shows it with _GNU_SOURCE only; the same number on x86-64 and arm64 */
#endif

static void dh_close(Dh d) { if (d >= 0) { int e = errno; close(d); errno = e; } }

/* a folder to walk from: no right to list it is needed */
static int cf_dir(Dh dir, const char* name, Dh* out) {
#ifdef __linux__
    *out = openat(dir, name, O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
#else
    *out = openat(dir, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
#ifdef O_SEARCH
    if (*out < 0 && errno == EACCES) *out = openat(dir, name, O_SEARCH | O_NOFOLLOW | O_CLOEXEC);
#endif
#endif
    return *out < 0 ? -1 : 0;
}

/* an ordinary path, links and all: the folder that the program itself named */
static Dh cf_open_folder(const char* path) {
#ifdef __linux__
    return open(path, O_PATH | O_DIRECTORY | O_CLOEXEC);
#else
    int fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
#ifdef O_SEARCH
    if (fd < 0 && errno == EACCES) fd = open(path, O_SEARCH | O_CLOEXEC);
#endif
    return fd;
#endif
}

/* 1: `name` is a link, and *target (xmalloc) is what it names; 0: it is not one, or not there; CF_BAD: too long to follow */
static int cf_link(Dh dir, const char* name, char** target) {
    char b[4096];
    ssize_t n = readlinkat(dir, name, b, sizeof b);
    if (n < 0) return 0;
    if (n >= (ssize_t)sizeof b) { errno = ENAMETOOLONG; return CF_BAD; }
    b[n] = '\0';
    *target = xstrdup(b);
    return 1;
}

static void cf_stat_of(const struct stat* s, CfSt* st) {
    st->there = true;
    st->dir = S_ISDIR(s->st_mode);
    st->link = S_ISLNK(s->st_mode);
    st->regular = S_ISREG(s->st_mode);
    st->size = st->dir || st->link ? 0 : (int64_t)s->st_size;
#if defined(__APPLE__)
    st->ms = (int64_t)s->st_mtimespec.tv_sec * 1000 + (int64_t)(s->st_mtimespec.tv_nsec / 1000000);
#else
    st->ms = (int64_t)s->st_mtim.tv_sec * 1000 + (int64_t)(s->st_mtim.tv_nsec / 1000000);
#endif
}

static void cf_stat(const CfAt* a, CfSt* st) {
    struct stat s;
    memset(st, 0, sizeof *st);
    if (fstatat(a->dir, a->name, &s, AT_SYMLINK_NOFOLLOW) == 0) cf_stat_of(&s, st);
}

/* `perm`: what the umask takes from, for a file that is made */
static FILE* cf_fopen(const CfAt* a, CfMode mode, int perm) {
    if (a->slash) { errno = ENOTDIR; return NULL; }
    int how = O_NOFOLLOW | O_CLOEXEC;
    if (mode == CF_R) how |= O_RDONLY;
    else how |= O_WRONLY | (mode == CF_W ? O_TRUNC : mode == CF_A ? O_APPEND : O_EXCL) | (a->via_link ? 0 : O_CREAT);
    int fd = openat(a->dir, a->name, how, (mode_t)perm);
    if (fd < 0) { if (mode == CF_NEW && errno == ELOOP) errno = EEXIST; return NULL; }
    struct stat s;
    if (mode == CF_R && fstat(fd, &s) == 0 && S_ISDIR(s.st_mode)) { close(fd); errno = EISDIR; return NULL; }
    FILE* f = fdopen(fd, mode == CF_R ? "rb" : mode == CF_A ? "ab" : "wb");
    if (!f) close(fd);
    return f;
}

static int cf_mkdir(const CfAt* a) { return mkdirat(a->dir, a->name, 0777); }

/* a file, an empty folder, or a link (never what it names) */
static int cf_unlink(const CfAt* a) {
    if (strcmp(a->name, ".") == 0) { errno = EINVAL; return -1; }
    CfSt st;
    cf_stat(a, &st);
    if (a->slash && !st.dir) { errno = ENOTDIR; return -1; }
    return unlinkat(a->dir, a->name, st.dir ? AT_REMOVEDIR : 0);
}

static int cf_rename(const CfAt* s, const CfAt* d, bool replace) {
    if (replace) return renameat(s->dir, s->name, d->dir, d->name);
#if defined(__linux__) && defined(SYS_renameat2)
    if (syscall(SYS_renameat2, s->dir, s->name, d->dir, d->name, 1u /* RENAME_NOREPLACE */) == 0) return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != ENOTSUP) return -1;
#elif defined(__APPLE__) && defined(RENAME_EXCL)
    if (renameatx_np(s->dir, s->name, d->dir, d->name, RENAME_EXCL) == 0) return 0;
    if (errno != ENOSYS && errno != EINVAL && errno != ENOTSUP) return -1;
#endif
    /* a kernel or file system without it, as in hua_rename_noreplace */
    CfSt st;
    cf_stat(s, &st);
    if (st.there && !st.dir) {
        if (linkat(s->dir, s->name, d->dir, d->name, 0) == 0) {
            if (unlinkat(s->dir, s->name, 0) != 0 && errno != ENOENT) { (void)unlinkat(d->dir, d->name, 0); return -1; }
            return 0;
        }
        if (errno != EPERM && errno != EOPNOTSUPP && errno != ENOTSUP && errno != EMLINK) return -1;
    }
    cf_stat(d, &st);
    if (st.there) { errno = EEXIST; return -1; }
    return renameat(s->dir, s->name, d->dir, d->name);
}

static int cf_list(const CfAt* a, HuaVal* names) {
    int fd = openat(a->dir, a->name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    DIR* dp = fdopendir(fd);
    if (!dp) { dh_close(fd); return -1; }
    struct dirent* de;
    while ((de = readdir(dp)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        hua_list_add(names, hua_text(de->d_name));
    }
    closedir(dp);
    return 0;
}

/* The open file or folder itself, for what works on a descriptor (its permissions, a flush); O_NONBLOCK: a pipe put there must not stop us */
static int cf_fd(const CfAt* a) {
    int how = O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
    int fd = openat(a->dir, a->name, how | O_RDONLY);
    if (fd < 0 && errno == EACCES) fd = openat(a->dir, a->name, how | O_WRONLY);
    return fd;
}

static int cf_flush_fd(int fd) {
    int r = -1;
#ifdef F_FULLFSYNC
    r = fcntl(fd, F_FULLFSYNC);   /* a file system without it (a network one) gets the fsync below */
#endif
    if (r != 0) do r = fsync(fd); while (r != 0 && errno == EINTR);
    return r;
}

/* the file, then the folder that holds its name (a file system where a folder cannot be flushed keeps names by itself) */
static int cf_flush(const CfAt* a) {
    int fd = cf_fd(a);
    if (fd < 0) return -1;
    int r = cf_flush_fd(fd);
    dh_close(fd);
    if (r != 0) return -1;
    fd = openat(a->dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return -1;
    r = cf_flush_fd(fd);
    dh_close(fd);
    return r != 0 && errno != EINVAL && errno != ENOTSUP ? -1 : 0;
}

static int cf_chmod(const CfAt* a, int perm) {
    int fd = cf_fd(a);
    if (fd < 0) return errno == EACCES ? fchmodat(a->dir, a->name, (mode_t)perm, AT_SYMLINK_NOFOLLOW) : -1;   /* ours, but we may neither read nor write it */
    int r = fchmod(fd, (mode_t)perm);
    dh_close(fd);
    return r;
}

#ifdef __APPLE__
/* macOS: an access list may let others in whatever the permission bits say. True when the open file has none, or lost it. */
static bool cf_acl_any(int fd) {
    acl_t l = acl_get_fd_np(fd, ACL_TYPE_EXTENDED);
    if (!l) return false;
    acl_entry_t e;
    bool any = acl_get_entry(l, ACL_FIRST_ENTRY, &e) == 0;
    acl_free(l);
    return any;
}
static bool cf_acl_drop(int fd) {
    if (!cf_acl_any(fd)) return true;
    acl_t none = acl_init(1);
    if (!none) return false;
    (void)acl_set_fd_np(fd, none, ACL_TYPE_EXTENDED);
    acl_free(none);
    return !cf_acl_any(fd);
}
#endif

/* true when nobody but the owner has a right to the open file now; a disk without permissions (FAT, some shares) says yes to a chmod and drops it */
static bool cf_only_owner(int fd) {
    struct stat s;
#ifdef __APPLE__
    if (cf_acl_any(fd)) return false;
#endif
    return fstat(fd, &s) == 0 && (s.st_mode & 077) == 0;
}

static int cf_private(const CfAt* a) {
    struct stat s;
    if (fstatat(a->dir, a->name, &s, AT_SYMLINK_NOFOLLOW) != 0) return -1;
    if (a->slash && !S_ISDIR(s.st_mode)) { errno = ENOENT; return -1; }
    if (S_ISLNK(s.st_mode)) { errno = ELOOP; return -1; }
    if (!S_ISDIR(s.st_mode) && !S_ISREG(s.st_mode)) { errno = EINVAL; return -1; }
    int fd = cf_fd(a);
    if (fd < 0 && errno == EACCES && s.st_uid == geteuid()) {   /* ours, but we may neither read nor write it: the owner's bits first */
        if (fchmodat(a->dir, a->name, S_ISDIR(s.st_mode) ? 0700 : 0600, AT_SYMLINK_NOFOLLOW) == 0) fd = cf_fd(a);
        else errno = EACCES;
    }
    if (fd < 0) return -1;
    struct stat o;
    if (fstat(fd, &o) != 0 || o.st_dev != s.st_dev || o.st_ino != s.st_ino) { dh_close(fd); errno = ELOOP; return -1; }   /* swapped in between */
    int r = fchmod(fd, S_ISDIR(s.st_mode) ? 0700 : s.st_mode & 0700);
#ifdef __APPLE__
    if (r == 0 && !cf_acl_drop(fd)) { errno = EACCES; r = -1; }
#endif
    if (r == 0 && !cf_only_owner(fd)) { errno = ENOTSUP; r = -1; }
    dh_close(fd);
    return r;
}

/* whoever may read it may run it */
static int cf_runnable(const CfAt* a) {
    struct stat s;
    if (fstatat(a->dir, a->name, &s, AT_SYMLINK_NOFOLLOW) != 0) return -1;
    if (S_ISLNK(s.st_mode)) { errno = ELOOP; return -1; }
    if (S_ISDIR(s.st_mode)) { errno = EISDIR; return -1; }
    if (a->slash) { errno = ENOENT; return -1; }
    if (!S_ISREG(s.st_mode)) { errno = EINVAL; return -1; }
    int m = (int)(s.st_mode & 07777);
    m |= 0100 | ((m & 0444) >> 2);
    return cf_chmod(a, m);
}

/* A new file that only its owner can open from the moment it is made. macOS: a list on the folder above can be handed down to a new file, so
   there the file is made in a folder of its own (*sub, in *up) that has lost its list already. */
static FILE* cf_new_private(CfAt* a, char** sub, Dh* up) {
#ifdef __APPLE__
    Dh in = DH_NONE;
    if (mkdirat(a->dir, a->name, 0700) != 0) return NULL;
    *sub = a->name;
    *up = a->dir;
    a->name = xstrdup("f");
    a->dir = DH_NONE;
    if (cf_dir(*up, *sub, &in) != 0) return NULL;
    a->dir = in;
    if (fchmod(in, 0700) != 0 || !cf_acl_drop(in)) { errno = ENOTSUP; return NULL; }
#else
    (void)sub; (void)up;
#endif
    int fd = openat(a->dir, a->name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return NULL;
    struct stat s;
    if (fchmod(fd, 0600) != 0 || !cf_only_owner(fd) || fstat(fd, &s) != 0 || s.st_uid != geteuid()) {
        close(fd);
        (void)unlinkat(a->dir, a->name, 0);
        errno = ENOTSUP;
        return NULL;
    }
    FILE* f = fdopen(fd, "wb");
    if (!f) { dh_close(fd); (void)unlinkat(a->dir, a->name, 0); }
    return f;
}
#endif

/* ---- walking a path (the same on every system) */
static void cf_done(CfAt* a) {
    int e = errno;
    dh_close(a->dir);
    a->dir = DH_NONE;
    if (a->name) xfree(a->name);
    a->name = NULL;
    errno = e;
}

static char* cf_cat(const char* a, const char* sep, const char* b) {
    size_t la = strlen(a), ls = strlen(sep), lb = strlen(b);
    char* o = (char*)xmalloc(la + ls + lb + 1);
    memcpy(o, a, la);
    memcpy(o + la, sep, ls);
    memcpy(o + la + ls, b, lb + 1);
    return o;
}

/* the folder `root` by its real name, with `rest` behind it: a link that climbs out of the folder may come back into it */
static char* cf_climb(const char* root, const char* rest) {
#ifdef _WIN32
    wchar_t* w = path_wide(root);
    wchar_t* r = win_final_path(w);
    xfree(w);
    if (!r) return NULL;
    win_plain(r);
    char* u = rt_utf8_malloc(r);
    free(r);
#else
    char* u = realpath(root, NULL);
#endif
    if (!u) return NULL;
    char* o = cf_cat(u, "/../", rest);
    free(u);
    return o;
}

/* Walks `rel` from the open folder `root` (which this closes, or hands on in *out). `text` is the folder's path; it is only used to turn a link
   to an absolute path into one from the folder, and that one is then walked like any other. 0, CF_OUT or CF_BAD. */
static int cf_walk(Dh root, const char* text, const char* rel, CfHow how, CfAt* out) {
    Dh st0[32];
    Dh* st = st0;
    size_t n = 1, cap = 32;
    st[0] = root;
    char* rest = xstrdup(rel);
    char* cur = rest;
    int links = 0, rc = CF_BAD, err = 0;
    out->dir = DH_NONE; out->name = NULL; out->slash = false; out->via_link = false;
    for (;;) {
        while (CF_SEP(*cur)) cur++;
        if (!*cur) {   /* the path ended in a folder that is open already */
            out->name = xstrdup(".");
            out->slash = true;
            rc = 0;
            break;
        }
        size_t k = 0;
        while (cur[k] && !CF_SEP(cur[k])) k++;
        char* name = (char*)xmalloc(k + 1);
        memcpy(name, cur, k);
        name[k] = '\0';
        cur += k;
        bool sep = CF_SEP(*cur);
        const char* next = cur;
        while (CF_SEP(*next)) next++;
        bool last = *next == '\0';
        char* target = NULL;
        int lk = 0;
        if (strcmp(name, ".") == 0) { xfree(name); continue; }
        if (strcmp(name, "..") == 0) {
            xfree(name);
            if (n > 1) { dh_close(st[--n]); continue; }
            target = cf_climb(text, next);   /* only a link leads here: the caller refused a path that climbs out by itself */
            if (!target || how == CF_NOLINK) { if (target) xfree(target); rc = CF_OUT; break; }
            next += strlen(next);
            sep = false;
            lk = 1;
        } else if (last) {
            lk = how == CF_SELF ? 0 : cf_link(st[n - 1], name, &target);
            if (lk == 0) { out->name = name; out->slash = sep; rc = 0; break; }
            xfree(name);
            out->via_link = true;
        } else {
            Dh d;
            if (cf_dir(st[n - 1], name, &d) == 0) {
                xfree(name);
                if (n == cap) {
                    Dh* more = (Dh*)xmalloc(sizeof(Dh) * cap * 2);
                    memcpy(more, st, sizeof(Dh) * n);
                    if (st != st0) xfree(st);
                    st = more;
                    cap *= 2;
                }
                st[n++] = d;
                continue;
            }
            err = errno;
            lk = cf_link(st[n - 1], name, &target);
            xfree(name);
            if (lk == 0) { if (err == ELOOP) err = ENOENT; break; }
        }
        if (lk == CF_BAD) { err = ENOENT; break; }
#ifdef _WIN32
        if (lk == CF_OUT && !target) { rc = CF_OUT; break; }
#endif
        if (how == CF_NOLINK) { xfree(target); rc = CF_OUT; break; }
        if (++links > CF_MAX_LINKS) { xfree(target); err = ENOENT; break; }
        bool abs = CF_SEP(target[0]);
#ifdef _WIN32
        abs = abs || (target[0] && target[1] == ':');
#endif
        if (abs) {
            char* in = abs_in_root(text, target, false);
            xfree(target);
            if (!in || rel_leaves_root(in)) { if (in) xfree(in); rc = CF_OUT; break; }
            target = in;
            while (n > 1) dh_close(st[--n]);
        }
        char* joined = cf_cat(target, sep ? "/" : "", next);
        xfree(target);
        xfree(rest);
        rest = cur = joined;
    }
    out->dir = rc == 0 ? st[--n] : DH_NONE;
    while (n > 0) dh_close(st[--n]);
    if (st != st0) xfree(st);
    xfree(rest);
    errno = err;
    return rc;
}

/* the place as an open folder */
static int cf_enter(const CfAt* a, Dh* out) { return cf_dir(a->dir, a->name, out); }

/* cf_walk from an open folder that stays the caller's */
static int cf_place(Dh folder, const char* text, const char* rel, CfHow how, CfAt* out) {
    out->dir = DH_NONE; out->name = NULL; out->slash = out->via_link = false;
    Dh top;
    return cf_dir(folder, ".", &top) == 0 ? cf_walk(top, text, rel, how, out) : CF_BAD;
}

/* Makes every folder of `rel` that is not there (from the open folder `root`, which stays the caller's). */
static int cf_mkdirs(Dh root, const char* text, const char* rel, CfHow how) {
    size_t n = strlen(rel);
    char* buf = xstrdup(rel);
    int rc = 0;
    for (size_t i = 1; i <= n && rc == 0; i++) {
        if (!(CF_SEP(rel[i]) || rel[i] == '\0') || CF_SEP(rel[i - 1])) continue;
        buf[i] = '\0';
        CfAt at;
        rc = cf_place(root, text, buf, how, &at);
        if (rc == 0) {
            CfSt st;
            cf_stat(&at, &st);
            if (!st.there) {
                if (at.via_link) { errno = ENOENT; rc = CF_BAD; }
                else if (cf_mkdir(&at) != 0 && errno != EEXIST) rc = CF_BAD;
                cf_stat(&at, &st);
            }
            if (rc == 0 && (!st.dir || st.link)) { errno = ENOTDIR; rc = CF_BAD; }
        }
        cf_done(&at);
        buf[i] = rel[i];
    }
    xfree(buf);
    return rc;
}

/* The folder of a limited capability, opened. A folder narrowed from another is walked from that one, link by link, every time: a link put in its place
   later cannot make it wider than the one it came from. `make`: folders that are missing are made. */
static int cf_base(HuaVal cap, bool make, Dh* out) {
    HuaCap* c = cap.as.cap;
    if (!c->narrowed) {
        *out = cf_open_folder(c->root_dir);
        if (*out == DH_NONE && errno == ENOENT && make) {
            (void)real_make_dir(c->root_dir, hua_text(c->root_dir));
            *out = cf_open_folder(c->root_dir);
        }
        return *out == DH_NONE ? CF_BAD : 0;
    }
    Dh up;
    CfAt at;
    int rc = cf_base(*c->narrowed, make, &up);
    if (rc != 0) return rc;
    if (make) {
        rc = cf_mkdirs(up, c->narrowed->as.cap->root_dir, c->sub_dir, CF_FOLLOW);
        if (rc != 0) { dh_close(up); return rc; }
    }
    rc = cf_walk(up, c->narrowed->as.cap->root_dir, c->sub_dir, CF_FOLLOW, &at);
    if (rc != 0) return rc;
    rc = cf_enter(&at, out) == 0 ? 0 : errno == ELOOP ? CF_OUT : CF_BAD;
    cf_done(&at);
    return rc;
}

/* the path from the capability's folder (xmalloc), or NULL when it leaves the folder as it is written */
static char* cf_rel(HuaVal cap, const char* p) {
    if (cap.as.cap->deny_all) return NULL;
    char* rel;
    if (p[0] == '/' || p[0] == '\\' || (p[0] && p[1] == ':' && (p[2] == '/' || p[2] == '\\'))) rel = abs_in_root(cap.as.cap->root_dir, p, false);
    else rel = xstrdup(p);
    if (rel && rel_leaves_root(rel)) { xfree(rel); rel = NULL; }
    return rel;
}

static int cf_find(HuaVal cap, const char* p, CfHow how, CfAt* out) {
    out->dir = DH_NONE; out->name = NULL; out->slash = out->via_link = false;
    char* rel = cf_rel(cap, p);
    if (!rel) return CF_OUT;
    Dh base;
    int rc = cf_base(cap, false, &base);
    if (rc == 0) rc = cf_walk(base, cap.as.cap->root_dir, rel, how, out);
    int e = errno;
    xfree(rel);
    errno = e;
    return rc;
}

/* The same for a path of an unlimited capability: the folder part is opened as the system does it, links and all, and the last name is a place in it. */
static int cf_find_free(const char* p, CfHow how, CfAt* out) {
    out->dir = DH_NONE; out->name = NULL; out->slash = out->via_link = false;
    size_t n = strlen(p);
    if (n == 0) { errno = ENOENT; return CF_BAD; }
    char* full = NULL;
#ifdef _WIN32
    bool slash = p[n - 1] == '/' || p[n - 1] == '\\';
    if (!fs_win_path_strict(p, false)) { errno = ENOENT; return CF_BAD; }
    wchar_t* w = win_full(p);
    if (how == CF_FOLLOW) {
        char* u8 = rt_utf8_malloc(w);
        wchar_t* lw = path_wide(u8 ? u8 : "");
        free(u8);
        wchar_t* fin = win_final_path(lw);
        xfree(lw);
        if (!fin) { xfree(w); errno = ENOENT; return CF_BAD; }
        win_plain(fin);
        xfree(w);
        w = (wchar_t*)xmalloc((wcslen(fin) + 1) * sizeof(wchar_t));
        wcscpy(w, fin);
        free(fin);
    }
    char* u = rt_utf8_malloc(w);
    xfree(w);
    if (!u) { errno = ENOENT; return CF_BAD; }
    full = xstrdup(u);
    free(u);
#else
    bool slash = p[n - 1] == '/';
    if (how == CF_FOLLOW) {
        char* r = realpath(p, NULL);
        if (!r) return CF_BAD;
        full = xstrdup(r);
        free(r);
    } else full = xstrdup(p);
#endif
    n = strlen(full);
    while (n > 1 && CF_SEP(full[n - 1])) full[--n] = '\0';
    size_t b = n;
    while (b > 0 && !CF_SEP(full[b - 1])) b--;
    const char* name = full + b;
    int rc = CF_BAD;
#ifdef _WIN32
    bool whole = n <= 2 || !*name;   /* the top of a drive */
    if (n == 2 && full[1] == ':') { char* t = cf_cat(full, "\\", ""); xfree(full); full = t; name = full; }
#else
    bool whole = !*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
#endif
    if (whole) {
        out->dir = cf_open_folder(full);
        out->name = xstrdup(".");
        out->slash = true;
    } else {
        out->name = xstrdup(name);
        out->slash = slash;
        full[b] = '\0';
        out->dir = cf_open_folder(b ? full : ".");
    }
    if (out->dir != DH_NONE) rc = 0;
    int e = errno;
    xfree(full);
    if (rc != 0) cf_done(out);
    errno = e;
    return rc;
}

static int cf_at(HuaVal cap, const char* p, CfHow how, CfAt* out) {
    return cap_confined(cap) ? cf_find(cap, p, how, out) : cf_find_free(p, how, out);
}

/* a link that leads out is refused also where only the link itself would be touched */
static bool cf_leads_out(HuaVal cap, const char* p) {
    CfAt at;
    int rc = cf_find(cap, p, CF_FOLLOW, &at);
    cf_done(&at);
    return rc == CF_OUT;
}

/* what the path names in the end, links followed; false when that is nothing, or outside */
static bool cf_what(HuaVal cap, const char* p, CfSt* st) {
    CfAt at;
    memset(st, 0, sizeof *st);
    if (cf_find(cap, p, CF_FOLLOW, &at) == 0) {
        cf_stat(&at, st);
        if (st->link || (at.slash && !st->dir)) st->there = false;
    }
    cf_done(&at);
    return st->there;
}

/* ---- the calls of a capability limited to a folder of the real disk; the answers are those of the unlimited ones */
#define CF_READ_ONLY(cap) ((cap).tag == HUA_CAP && (cap).as.cap->read_only)

/* the open file, or NULL with *fail set: Denied when the path leads out, else NotFound */
static FILE* cf_reader(HuaVal cap, HuaVal path, HuaVal* fail) {
    CfAt at;
    int rc = cf_find(cap, path.as.t, CF_FOLLOW, &at);
    FILE* f = rc == 0 ? cf_fopen(&at, CF_R, 0) : NULL;
    if (!f) *fail = rc == CF_OUT || (rc == 0 && errno == ELOOP) ? fs_denied(path) : fs_notfound(path);
    cf_done(&at);
    return f;
}

static HuaVal cf_read(HuaVal cap, HuaVal path, bool as_bytes) {
    HuaVal fail = hua_nothing();
    FILE* f = cf_reader(cap, path, &fail);
    return f ? read_stream(f, path, as_bytes) : fail;
}

static HuaVal cf_write(HuaVal cap, HuaVal path, const void* data, size_t n, bool append) {
    CfAt at;
    int rc = cf_find(cap, path.as.t, CF_FOLLOW, &at);
    FILE* f = rc == 0 ? cf_fopen(&at, append ? CF_A : CF_W, 0666) : NULL;
    HuaVal r;
    if (f) r = write_stream(f, data, n, path);
    else if (rc == CF_OUT || (rc == 0 && errno == ELOOP)) r = fs_denied(path);
    else r = fs_failed(path, rc == 0 && at.via_link && errno == ENOENT ? DANGLING_WHY : "cannot write file");
    cf_done(&at);
    return r;
}

static HuaVal cf_names(HuaVal cap, HuaVal dir) {
    CfAt at;
    HuaVal names = hua_list_new();
    int rc = cf_find(cap, dir.as.t, CF_FOLLOW, &at);
    if (rc == 0) rc = cf_list(&at, &names);
    HuaVal r;
    if (rc == 0) r = hua_pass(hua_list_sorted(names, false));
    else if (rc == CF_OUT || errno == ELOOP || errno == EACCES || errno == EPERM) r = fs_denied(dir);
    else r = fs_notfound(dir);
    cf_done(&at);
    return r;
}

static HuaVal cf_make_dir(HuaVal cap, HuaVal dir) {
    char* rel = cf_rel(cap, dir.as.t);
    if (!rel) return fs_denied(dir);
    Dh base;
    int rc = cf_base(cap, true, &base);
    if (rc == 0) {
        rc = cf_mkdirs(base, cap.as.cap->root_dir, rel, CF_FOLLOW);
        dh_close(base);
    }
    xfree(rel);
    return rc == 0 ? hua_pass(hua_nothing()) : rc == CF_OUT ? fs_denied(dir) : fs_failed(dir, "cannot create folder");
}

static HuaVal cf_remove(HuaVal cap, HuaVal path) {
    CfAt at;
    CfSt st;
    HuaVal r;
    int rc = cf_find(cap, path.as.t, CF_SELF, &at);
    if (rc == 0) cf_stat(&at, &st);
    if (rc == CF_OUT || (rc == 0 && st.link && cf_leads_out(cap, path.as.t))) r = fs_denied(path);
    else if (rc != 0 || !st.there || (at.slash && !st.dir)) r = fs_notfound(path);
    else if (strcmp(at.name, ".") != 0 && cf_unlink(&at) == 0) r = hua_pass(hua_nothing());
    else r = fs_failed(path, "cannot remove (in use, protected, or a folder that is not empty)");
    cf_done(&at);
    return r;
}

#ifndef _WIN32
/* replace_keeps_mode, for two places: the permissions `s` must get before it takes the place of `d`, and what they were; false when it keeps its own */
static bool cf_keep_mode(const CfAt* s, const CfAt* d, int* now, int* was) {
    struct stat a, b;
    if (fstatat(d->dir, d->name, &b, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(b.st_mode)) return false;
    if (fstatat(s->dir, s->name, &a, AT_SYMLINK_NOFOLLOW) != 0 || !S_ISREG(a.st_mode)) return false;
    *was = (int)(a.st_mode & 07777);
    *now = (int)(b.st_mode & 0777);
    return *was == new_file_mode() && *now != (*was & 0777) && cf_chmod(s, *now) == 0;
}
#endif

/* move and replace */
static HuaVal cf_move(HuaVal cap, HuaVal src, HuaVal dst, bool replace) {
    CfAt s, d;
    CfSt ss, ds, sw, dw;
    int rs = cf_find(cap, src.as.t, CF_SELF, &s);
    int rd = cf_find(cap, dst.as.t, CF_SELF, &d);
    memset(&ss, 0, sizeof ss);
    memset(&ds, 0, sizeof ds);
    if (rs == 0) cf_stat(&s, &ss);
    if (rd == 0) cf_stat(&d, &ds);
    const char* no = replace ? "cannot replace (is the destination folder there?)" : "cannot move (is the destination folder there?)";
    HuaVal r;
    if (rs == CF_OUT || (ss.link && cf_leads_out(cap, src.as.t))) r = fs_denied(src);
    else if (rd == CF_OUT || (ds.link && cf_leads_out(cap, dst.as.t))) r = fs_denied(dst);
    else if (rs != 0 || !ss.there || (s.slash && !ss.dir)) r = fs_notfound(src);
    else if (replace && strcmp(src.as.t, dst.as.t) == 0) r = hua_pass(hua_nothing());
    else if (replace && (cf_what(cap, dst.as.t, &dw) && dw.dir)) r = fs_failed(src, "the destination is a folder");
    else if (replace && (ss.dir || (cf_what(cap, src.as.t, &sw) && sw.dir))) r = fs_failed(src, "replace moves files, not folders");
    else if (!replace && ds.there) r = fs_failed(src, "the destination already exists");
    else if (rd != 0 || (d.slash && !ss.dir) || strcmp(s.name, ".") == 0 || strcmp(d.name, ".") == 0) r = fs_failed(src, no);
    else {
        int rc;
#ifdef _WIN32
        rc = cf_rename(&s, &d, replace);
#else
        int now = 0, was = 0;
        bool changed = replace && cf_keep_mode(&s, &d, &now, &was);
        rc = cf_rename(&s, &d, replace);
        if (rc != 0 && changed) { int e = errno; (void)cf_chmod(&s, was); errno = e; }
#endif
        if (rc == 0) r = hua_pass(hua_nothing());
        else if (!replace && (errno == EEXIST || errno == ENOTEMPTY)) r = fs_failed(src, "the destination already exists");
        else r = fs_failed(src, no);
    }
    cf_done(&s);
    cf_done(&d);
    return r;
}

static HuaVal cf_copy(HuaVal cap, HuaVal src, HuaVal dst) {
    CfAt s, d;
    CfSt ss, ds;
    int rs = cf_find(cap, src.as.t, CF_FOLLOW, &s);
    int rd = cf_find(cap, dst.as.t, CF_SELF, &d);
    memset(&ss, 0, sizeof ss);
    memset(&ds, 0, sizeof ds);
    if (rs == 0) cf_stat(&s, &ss);
    if (rd == 0) cf_stat(&d, &ds);
    HuaVal r;
    if (rs == CF_OUT) r = fs_denied(src);
    else if (rd == CF_OUT || (ds.link && cf_leads_out(cap, dst.as.t))) r = fs_denied(dst);
    else if (rs != 0 || !ss.there || (s.slash && !ss.dir)) r = fs_notfound(src);
    else if (ss.dir) r = fs_failed(src, "copy copies files, not folders");
    else if (ds.there) r = fs_failed(src, "the destination already exists");
    else {
        FILE* in = cf_fopen(&s, CF_R, 0);
        if (!in) r = errno == ELOOP ? fs_denied(src) : fs_failed(src, "cannot read the file");
        else {
            FILE* out = rd == 0 ? cf_fopen(&d, CF_NEW, copy_mode(in)) : NULL;
            if (!out) {
                r = fs_failed(src, rd == 0 && errno == EEXIST ? "the destination already exists" : "cannot copy (is the destination folder there?)");
                fclose(in);
            } else if (!copy_stream(in, out)) {
                (void)cf_unlink(&d);
                r = fs_failed(src, "cannot copy the file");
            } else r = hua_pass(hua_nothing());
        }
    }
    cf_done(&s);
    cf_done(&d);
    return r;
}

static HuaVal cf_info(HuaVal cap, HuaVal path) {
    CfAt at;
    CfSt st, to;
    memset(&st, 0, sizeof st);
    int rc = cf_find(cap, path.as.t, CF_SELF, &at);
    if (rc == 0) cf_stat(&at, &st);
    bool slash = at.slash;
    cf_done(&at);
    if (rc == CF_OUT || (st.link && cf_leads_out(cap, path.as.t))) return fs_denied(path);
    if (rc == CF_BAD && errno == EACCES) return fs_failed(path, "cannot read the file information");
    if (rc != 0 || !st.there) return fs_notfound(path);
    bool lnk = st.link;
#ifndef _WIN32
    if (lnk && cf_what(cap, path.as.t, &to)) st = to;   /* a link that leads nowhere answers for itself */
#else
    (void)to;
#endif
    if (slash && !st.dir) return fs_notfound(path);
    return hua_pass(make_fs_info(st.size, st.ms, st.dir, lnk));
}

static HuaVal cf_sync(HuaVal cap, HuaVal path) {
    CfAt at;
    CfSt st;
    memset(&st, 0, sizeof st);
    int rc = cf_find(cap, path.as.t, CF_FOLLOW, &at);
    if (rc == 0) cf_stat(&at, &st);
    HuaVal r;
    if (rc == CF_OUT || (rc == 0 && st.link)) r = fs_denied(path);
    else if (rc != 0 || !st.there || (at.slash && !st.dir)) r = fs_notfound(path);
    else if (st.dir) r = fs_failed(path, SYNC_FOLDER_WHY);
    else if (!st.regular) r = fs_failed(path, "not a regular file");
    else {
        rc = cf_flush(&at);
#ifndef _WIN32
        if (rc == 0 && at.via_link) {   /* also the folder that the link itself is in */
            cf_done(&at);
            rc = cf_find(cap, path.as.t, CF_SELF, &at);
            int fd = rc == 0 ? openat(at.dir, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
            if (fd >= 0) { (void)cf_flush_fd(fd); dh_close(fd); }
        }
#endif
        r = rc == 0 ? hua_pass(hua_nothing()) : errno == ELOOP ? fs_denied(path) : fs_failed(path, "cannot flush the file to the disk");
    }
    cf_done(&at);
    return r;
}

/* The answer is only a text, so it is found the usual way and refused unless that very text lies in every folder of the capability. */
static HuaVal cf_realpath(HuaVal cap, HuaVal path) {
    if (cf_leads_out(cap, path.as.t)) return fs_denied(path);
    char* rel = cf_rel(cap, path.as.t);
    if (!rel) return fs_denied(path);
    HuaVal full = hua_path_join(hua_text(cap.as.cap->root_dir), hua_text(rel));
    xfree(rel);
    HuaVal r = real_realpath(full.as.t, path);
    if (r.tag != HUA_RES || !r.as.res.ok) return r;
    for (HuaVal c = cap;; c = *c.as.cap->narrowed) {
        char* in = abs_in_root(c.as.cap->root_dir, r.as.res.val->as.t, false);
        if (!in) return fs_denied(path);
        xfree(in);
        if (!c.as.cap->narrowed) return r;
    }
}

/* ---- write_private, write_new, make_private, make_runnable: every capability of the real disk */
#define CF_NO_RIGHTS_WHY "this disk cannot keep others from reading a file"

static void cf_data(HuaVal v, const void** p, size_t* n) {
    if (v.tag == HUA_BYTES) { *p = v.as.y ? (const void*)v.as.y->data : ""; *n = v.as.y ? (size_t)v.as.y->len : 0; return; }
    NEED_TEXT(v);
    *p = v.as.t;
    *n = strlen(v.as.t);
}

static HuaVal cf_write_new(HuaVal cap, HuaVal path, HuaVal data) {
    const void* p; size_t n;
    cf_data(data, &p, &n);
    CfAt at;
    CfSt st;
    memset(&st, 0, sizeof st);
    HuaVal r;
    int rc = cf_at(cap, path.as.t, CF_SELF, &at);
    if (rc == 0) cf_stat(&at, &st);
    if (rc == CF_OUT || (st.link && cap_confined(cap) && cf_leads_out(cap, path.as.t))) r = fs_denied(path);
    else if (st.there) r = fs_failed(path, "the destination already exists");
    else {
        FILE* f = rc == 0 ? cf_fopen(&at, CF_NEW, 0666) : NULL;
        if (!f) r = fs_failed(path, rc == 0 && errno == EEXIST ? "the destination already exists" : "cannot write file");
        else {
            r = write_stream(f, p, n, path);
            if (!r.as.res.ok) (void)cf_unlink(&at);
        }
    }
    cf_done(&at);
    return r;
}

/* The new file is made beside the old one, for its owner only, filled, and then takes the name in one step. So nobody can have the old file
   open and read the new text through it, and a link at `path` is replaced, not followed. */
static HuaVal cf_write_private(HuaVal cap, HuaVal path, HuaVal data) {
    const void* p; size_t n;
    cf_data(data, &p, &n);
    CfAt at, tmp;
    CfSt st;
    memset(&st, 0, sizeof st);
    int rc = cf_at(cap, path.as.t, CF_SELF, &at);
    if (rc == 0) cf_stat(&at, &st);
    if (rc == CF_OUT || (st.link && cap_confined(cap) && cf_leads_out(cap, path.as.t))) { cf_done(&at); return fs_denied(path); }
    if (rc != 0 || at.slash || (st.dir && !st.link)) { cf_done(&at); return fs_failed(path, "cannot write file"); }
    uint64_t rnd = 0;
    char name[40];
    if (!os_random_bytes(&rnd, sizeof rnd)) { cf_done(&at); return fs_failed(path, "cannot write file"); }
    snprintf(name, sizeof name, ".hua-%016llx.tmp", (unsigned long long)rnd);
    memset(&tmp, 0, sizeof tmp);
    tmp.name = xstrdup(name);
    char* sub = NULL;
    Dh up = DH_NONE;
    HuaVal r;
    FILE* f = cf_dir(at.dir, ".", &tmp.dir) == 0 ? cf_new_private(&tmp, &sub, &up) : NULL;
    if (!f) r = fs_failed(path, errno == ENOTSUP ? CF_NO_RIGHTS_WHY : "cannot write file");
    else {
        r = write_stream(f, p, n, path);
        if (r.as.res.ok && cf_rename(&tmp, &at, true) != 0) r = fs_failed(path, "cannot write file");
        if (!r.as.res.ok) (void)cf_unlink(&tmp);
    }
    if (sub) {
        CfAt box = { up, sub, false, false };
        (void)cf_unlink(&box);
        cf_done(&box);
    }
    cf_done(&tmp);
    cf_done(&at);
    return r;
}

static HuaVal cf_set_rights(HuaVal cap, HuaVal path, bool runnable) {
    CfAt at;
    int rc = cf_at(cap, path.as.t, CF_FOLLOW, &at);
    int e = errno;
    if (rc == 0) { rc = runnable ? cf_runnable(&at) : cf_private(&at); e = errno; }
    cf_done(&at);
    if (rc == 0) return hua_pass(hua_nothing());
    if (rc == CF_OUT || (cap_confined(cap) && e == ELOOP)) return fs_denied(path);
    if (e == ENOENT || e == ENOTDIR || e == ENAMETOOLONG) return fs_notfound(path);
    if (e == EISDIR && runnable) return fs_failed(path, "it is a folder, not a file");
    if (e == ENOTSUP) return fs_failed(path, CF_NO_RIGHTS_WHY);
    return fs_failed(path, "cannot change who may use it");
}

HuaVal hua_cap_write_new(HuaVal cap, HuaVal path, HuaVal data) {
    WIN_NAME(cap, path);
    if (CF_READ_ONLY(cap)) return fs_denied(path);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) return cf_write_new(cap, path, data);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    FfsPath c = ffs_canon(*cap.as.cap->fake_files, full.as.t, true);
    bool there = !c.bad && (ffs_file(*cap.as.cap->fake_files, c.p) || ffs_dir(*cap.as.cap->fake_files, c.p));
    xfree(c.p);
    return there ? fs_failed(path, "the destination already exists") : ffs_write(cap.as.cap->fake_files, full.as.t, data, path);
}

HuaVal hua_cap_write_private(HuaVal cap, HuaVal path, HuaVal data) {
    WIN_NAME(cap, path);
    if (CF_READ_ONLY(cap)) return fs_denied(path);
    if (cap.tag != HUA_CAP || !cap.as.cap->fake_files) return cf_write_private(cap, path, data);
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    return den ? fs_denied(path) : ffs_write(cap.as.cap->fake_files, full.as.t, data, path);
}

/* a fake disk has one user: only the answers are the same */
static HuaVal ffs_set_rights(HuaVal cap, HuaVal path, bool runnable) {
    bool den = false;
    HuaVal full = cap_join(cap, path.as.t, &den);
    if (den) return fs_denied(path);
    HuaVal mp = *cap.as.cap->fake_files;
    FfsPath c = ffs_canon(mp, full.as.t, true);
    HuaVal r;
    if (!c.bad && ffs_dir(mp, c.p)) r = runnable ? fs_failed(path, "it is a folder, not a file") : hua_pass(hua_nothing());
    else if (!c.bad && !c.slash && ffs_file(mp, c.p)) r = hua_pass(hua_nothing());
    else r = fs_notfound(path);
    xfree(c.p);
    return r;
}

HuaVal hua_cap_make_private(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (CF_READ_ONLY(cap)) return fs_denied(path);
    return cap.tag == HUA_CAP && cap.as.cap->fake_files ? ffs_set_rights(cap, path, false) : cf_set_rights(cap, path, false);
}

HuaVal hua_cap_make_runnable(HuaVal cap, HuaVal path) {
    WIN_NAME(cap, path);
    if (CF_READ_ONLY(cap)) return fs_denied(path);
    return cap.tag == HUA_CAP && cap.as.cap->fake_files ? ffs_set_rights(cap, path, true) : cf_set_rights(cap, path, true);
}

/* ---------------------------------------------------------------- http */

/* http.Response(status, body, ok, bytes, headers, url): `body` is the reply as Text up to its first NUL byte, `bytes` is every byte of it */
static HuaVal make_http_response(int64_t status, const char* body, size_t n, HuaVal headers, HuaVal url) {
    const char* fn[6] = { "status", "body", "ok", "bytes", "headers", "url" };
    const char* b = body ? body : "";
    HuaVal fv[6] = { hua_int(status), text_of_raw(b, body ? strnlen(b, n) : 0), hua_bool(status >= 200 && status < 300), hua_bytes_n(b, body ? n : 0), headers, url };
    return hua_data("http.Response", 0, 6, fn, fv, NULL);
}

/* ---- the headers of a reply: {lower-case name: [value, ..]}, names and values in the order they came */

/* A header name or value as Text: valid UTF-8 is kept, otherwise each byte is read as Latin-1; a control character other than a tab (legal in a value) becomes U+FFFD. */
static HuaVal http_header_text(const char* p, size_t n, bool lower) {
    SB sb = {0};
    bool utf8 = u8_all(p, n);
    for (size_t i = 0; i < n; ) {
        unsigned char c = (unsigned char)p[i];
        size_t k = utf8 ? u8_seq((const unsigned char*)p + i, n - i) : 1;
        if ((c < 0x20 && c != '\t') || c == 0x7f || (utf8 ? c == 0xC2 && (unsigned char)p[i + 1] < 0xA0 : c >= 0x80 && c < 0xA0)) sb_str(&sb, "\xEF\xBF\xBD");
        else if (c < 0x80) { char ch = (char)(lower && c >= 'A' && c <= 'Z' ? c + 32 : c); sb_append(&sb, &ch, 1); }
        else if (utf8) sb_append(&sb, p + i, k);
        else utf8_sb_cp(&sb, c);
        i += k;
    }
    HuaVal t = hua_text_n(sb.buf, sb.len);
    xfree(sb.buf);
    return t;
}

/* One header line (without its line end) into the map; a line that is no "Name: value" is left out. */
static void http_header_add(HuaVal* map, const char* line, size_t n) {
    const char* colon = (const char*)memchr(line, ':', n);
    if (!colon || colon == line) return;
    const char* v = colon + 1;
    size_t vn = n - (size_t)(v - line);
    while (vn > 0 && (*v == ' ' || *v == '\t')) { v++; vn--; }
    while (vn > 0 && (v[vn - 1] == ' ' || v[vn - 1] == '\t')) vn--;
    HuaVal name = http_header_text(line, (size_t)(colon - line), true);
    if (!hua_map_contains(*map, name)) hua_map_set(map, name, hua_list_new());
    hua_list_add(hua_index_ptr(map, name), http_header_text(v, vn, false));
}

/* The header lines of a reply, each ended by CR LF, without the status line. A line that starts with a space or tab goes on with the
   value before it (the old folding): the break becomes one space. */
static HuaVal http_headers_of(const char* p, size_t n) {
    HuaVal map = hua_map_new();
    SB line = {0};
    for (size_t i = 0; i < n; ) {
        size_t e = i;
        while (e < n && !(p[e] == '\r' && e + 1 < n && p[e + 1] == '\n')) e++;
        sb_append(&line, p + i, e - i);
        i = e + 2;
        if (i < n && line.len > 0 && (p[i] == ' ' || p[i] == '\t')) {
            while (i < n && (p[i] == ' ' || p[i] == '\t')) i++;
            sb_append(&line, " ", 1);
            continue;
        }
        if (line.len > 0) http_header_add(&map, line.buf, line.len);
        line.len = 0;
    }
    xfree(line.buf);
    return map;
}

/* resp.header(name) and client.header(id, name): the values under a name in any case, joined with ", " */
static HuaVal http_header_find(HuaVal map, HuaVal name) {
    if (map.tag != HUA_MAP || name.tag != HUA_TEXT || !name.as.t || !name.as.t[0]) return hua_absent();
    SB low = {0};
    for (const char* q = name.as.t; *q; q++) { char ch = (char)(*q >= 'A' && *q <= 'Z' ? *q + 32 : *q); sb_append(&low, &ch, 1); }
    HuaVal o = hua_map_get(map, hua_text_n(low.buf, low.len));
    xfree(low.buf);
    return o.as.opt.has ? hua_hold(hua_list_join(*o.as.opt.inner, hua_text(", "))) : hua_absent();
}

HuaVal hua_http_reply_header(HuaVal resp, HuaVal name) { return http_header_find(hua_field_get(resp, "headers"), name); }

/* An address without the user name and password and without what follows `#`: it may be logged. */
static HuaVal http_url_shown(const char* u) {
    const char* host = strstr(u, "://");
    host = host ? host + 3 : u;
    const char* from = host;
    for (size_t i = 0, n = strcspn(host, "/?#"); i < n; i++) if (host[i] == '@') from = host + i + 1;
    SB sb = {0};
    sb_append(&sb, u, (size_t)(host - u));
    sb_append(&sb, from, strcspn(from, "#"));
    HuaVal t = hua_text_n(sb.buf, sb.len);
    xfree(sb.buf);
    return t;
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

/* http.fake(routes, statuses): the status a fake url answers with (200 when it is not in statuses; kept with proc.fake's codes) */
HuaVal hua_http_fake_statuses(HuaVal routes, HuaVal statuses) {
    HuaVal v = hua_http_fake(routes);
    v.as.cap->fake_codes = make_cap_box(statuses);
    return v;
}

/* http.fake(routes, statuses, headers): the headers of a fake url's answers, given as "Name: value" lines. They are kept as the map a
   reply carries, {url: {name: [value]}}. */
HuaVal hua_http_fake_headers(HuaVal routes, HuaVal statuses, HuaVal headers) {
    HuaVal v = hua_http_fake_statuses(routes, statuses);
    HuaVal all = hua_map_new();
    HuaVal urls = hua_map_keys(headers);
    for (int64_t i = 0; i < urls.as.l->len; i++) {
        HuaVal lines = hua_map_at(headers, urls.as.l->items[i]);
        HuaVal one = hua_map_new();
        for (int64_t k = 0; lines.tag == HUA_LIST && k < lines.as.l->len; k++) {
            const char* t = lines.as.l->items[k].tag == HUA_TEXT ? lines.as.l->items[k].as.t : "";
            size_t name = strcspn(t, ":");
            if (!t[name] || name == 0 || strcspn(t, " \t") < name || strpbrk(t, "\r\n")) {
                static SB why;   /* kept until the next one: a fault does not come back here */
                why.len = 0;
                sb_str(&why, "http.fake: \"");
                for (const char* q = t; *q; q++) { if (*q == '\r') sb_str(&why, "\\r"); else if (*q == '\n') sb_str(&why, "\\n"); else sb_append(&why, q, 1); }
                sb_str(&why, "\" is not a \"Name: value\" header line");
                hua_fault("R814", why.buf);
            }
            http_header_add(&one, t, strlen(t));
        }
        hua_map_set(&all, urls.as.l->items[i], one);
    }
    v.as.cap->fake_headers = make_cap_box(all);
    return v;
}

static HuaVal http_fake_headers(HuaVal cap, HuaVal url) {
    HuaVal o = cap.as.cap->fake_headers ? hua_map_get(*cap.as.cap->fake_headers, url) : hua_absent();
    return o.as.opt.has ? *o.as.opt.inner : hua_map_new();
}

static int64_t http_fake_status(HuaVal cap, HuaVal url) {
    int64_t c = proc_fake_code(cap, url);
    return c ? c : 200;
}

static int64_t http_limit_of(HuaVal cap) { return cap.tag == HUA_CAP ? cap.as.cap->http_timeout_ms : 0; }
/* the moment a limit runs out (0 = never); a huge limit does not wrap */
static int64_t http_deadline(int64_t limit) { return limit > 0 ? rt_mono_ms() + (limit > (int64_t)1 << 50 ? (int64_t)1 << 50 : limit) : 0; }

/* The errors of a failed request: http.BadUrl(url), http.Unreachable(url, reason), http.TimedOut(url), http.Tls(url, reason),
   http.Failed(url, reason). A reply with any status (404, 500 ...) is not a failure: it is a Response with ok false. */
static HuaVal http_fail1(const char* name, int64_t tag, HuaVal url) {
    const char* fn[1] = { "url" };
    HuaVal fv[1] = { url };
    return hua_fail(hua_data(name, tag, 1, fn, fv, NULL));
}

static HuaVal http_fail2(const char* name, int64_t tag, HuaVal url, const char* reason) {
    const char* fn[2] = { "url", "reason" };
    HuaVal fv[2] = { url, hua_text(reason ? reason : "") };
    return hua_fail(hua_data(name, tag, 2, fn, fv, NULL));
}

#define HTTP_BAD_URL(u)          http_fail1("http.BadUrl", 0, (u))
#define HTTP_UNREACHABLE(u, why) http_fail2("http.Unreachable", 1, (u), (why))
#define HTTP_TIMED_OUT(u)        http_fail1("http.TimedOut", 2, (u))
#define HTTP_TLS(u, why)         http_fail2("http.Tls", 3, (u), (why))
#define HTTP_FAILED(u, why)      http_fail2("http.Failed", 4, (u), (why))

#define HTTP_OUT_CAP ((size_t)512 * 1024 * 1024)
#define HTTP_MAX_REDIRECTS 10

/* The most bytes of one reply and what a longer one fails with. `n` is with_max_bytes (0 = not set): a request has a ceiling of 512 MB
   that wins over a larger n, a stream has none of its own. most == 0: no limit. */
typedef struct { uint64_t most; char why[80]; } HttpCap;

static HttpCap http_cap_of(int64_t n, bool stream) {
    HttpCap c;
    bool own = n > 0 && (stream || (uint64_t)n <= HTTP_OUT_CAP);
    c.most = own ? (uint64_t)n : stream ? 0 : HTTP_OUT_CAP;
    if (own) snprintf(c.why, sizeof c.why, "the reply is larger than the limit of %lld bytes", (long long)n);
    else snprintf(c.why, sizeof c.why, "the response is larger than 512 MB");
    return c;
}

static int64_t http_max_of(HuaVal cap) { return cap.tag == HUA_CAP ? cap.as.cap->http_max_bytes : 0; }
static bool http_follows(HuaVal cap) { return !(cap.tag == HUA_CAP && cap.as.cap->http_no_redirects); }

/* a reply that sends the client on when it has a Location */
static bool http_sends_on(int64_t s) { return s == 301 || s == 302 || s == 303 || s == 307 || s == 308; }

/* A gzip reply unpacked: its bytes in *out, or why it failed. */
static const char* http_unpacked(const char* p, size_t n, const HttpCap* c, bool asked, HuaVal* out) {
    HuaVal un = hua_gzip_unpack(hua_bytes_n(p, n), hua_int((int64_t)c->most));
    if (un.tag == HUA_RES && un.as.res.ok) { *out = *un.as.res.val; return NULL; }
    bool big = un.tag == HUA_RES && un.as.res.val->tag == HUA_DATA && un.as.res.val->as.d->variant_tag == 1;   /* gzip.TooBig */
    return big && asked ? c->why : "the gzip-compressed reply could not be unpacked";
}

/* the bytes of a request body or a fake answer: Bytes as they are, Text as its UTF-8, anything else empty */
static void http_body_of(HuaVal v, const char** p, size_t* n) {
    if (v.tag == HUA_BYTES && v.as.y) { *p = (const char*)v.as.y->data; *n = (size_t)v.as.y->len; return; }
    *p = (v.tag == HUA_TEXT && v.as.t) ? v.as.t : "";
    *n = strlen(*p);
}

/* the request headers as "Name: value\r\n" lines; -1 when a name or value could add a header line of its own */
static int hc_headers_text(HuaVal headers, SB* out) {
    if (headers.tag != HUA_MAP || !headers.as.m) return 0;
    MAP_FLAT(headers.as.m);
    for (int64_t i = 0; i < headers.as.m->len; i++) {
        HuaVal hk = hua_to_text(headers.as.m->entries[i].key);
        HuaVal hv = hua_to_text(headers.as.m->entries[i].val);
        if (hk.tag == HUA_TEXT && hk.as.t && hv.tag == HUA_TEXT && hv.as.t) {
            if (!hk.as.t[0] || strpbrk(hk.as.t, "\r\n:") || strpbrk(hv.as.t, "\r\n")) return -1;
            if (strpbrk(hk.as.t, " \t")) return -2;
            sb_str(out, hk.as.t); sb_str(out, ": "); sb_str(out, hv.as.t); sb_str(out, "\r\n");
        }
    }
    return 0;
}

/* What every request (get, post, request, stream; every system) checks before anything is sent. The headers land in *hb;
   NULL when the request may go, else the reason it may not. */
static const char* http_refused(const char* method, HuaVal headers, SB* hb) {
    int bad = hc_headers_text(headers, hb);
    if (bad == -2) return "a header name holds a space";
    if (bad != 0) return "a header name or value holds a line break or a colon";
    for (const char* q = method; *q; q++) if (!(isalnum((unsigned char)*q) || *q == '-' || *q == '_')) return "the method is not a valid HTTP method";
    return NULL;
}

/* ---- addresses: used by the client of Linux and macOS, and on every system by the redirects of http.fake */
typedef struct {
    char scheme_https;
    char host[256];      /* without brackets */
    int port;
    char* path;          /* path and query, percent-encoded, starts with / */
    char* userinfo;      /* user:password, or NULL */
} HcTarget;

static void hc_target_free(HcTarget* t) { xfree(t->path); xfree(t->userinfo); t->path = NULL; t->userinfo = NULL; }

static int hc_pct_keep(unsigned char ch) {
    if (ch <= 0x20 || ch >= 0x7f) return 0;
    return strchr("\"<>\\^`{|}", ch) == NULL;
}

static int hc_hexv(int ch) { return ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1; }

/* http://[user:pass@]host[:port][/path][?query][#frag] -> t; 0 ok, -1 not a usable address */
static int hc_parse_url(const char* url, HcTarget* t) {
    memset(t, 0, sizeof *t);
    const char* p;
    if (strncmp(url, "http://", 7) == 0) { p = url + 7; t->scheme_https = 0; t->port = 80; }
    else if (strncmp(url, "https://", 8) == 0) { p = url + 8; t->scheme_https = 1; t->port = 443; }
    else return -1;
    const char* auth_end = p;
    while (*auth_end && *auth_end != '/' && *auth_end != '?' && *auth_end != '#') auth_end++;
    const char* at = NULL;
    for (const char* q = p; q < auth_end; q++) if (*q == '@') at = q;
    if (at) {
        size_t n = (size_t)(at - p);
        char* u = (char*)xmalloc(n + 1);
        size_t o = 0;
        for (size_t i = 0; i < n; i++) {   /* percent-decode */
            if (p[i] == '%' && i + 2 < n + 0 + 1 && hc_hexv(p[i + 1]) >= 0 && i + 2 < n && hc_hexv(p[i + 2]) >= 0) { u[o++] = (char)(hc_hexv(p[i + 1]) * 16 + hc_hexv(p[i + 2])); i += 2; }
            else u[o++] = p[i];
        }
        u[o] = 0;
        t->userinfo = u;
        p = at + 1;
    }
    const char* hs = p; const char* he;
    if (*p == '[') {
        he = strchr(p, ']');
        if (!he || he > auth_end) { hc_target_free(t); return -1; }
        hs = p + 1;
        p = he + 1;
    } else {
        he = p;
        while (he < auth_end && *he != ':') he++;
        p = he;
    }
    size_t hn = (size_t)(he - hs);
    if (hn == 0 || hn >= sizeof t->host) { hc_target_free(t); return -1; }
    for (size_t i = 0; i < hn; i++) {
        unsigned char ch = (unsigned char)hs[i];
        if (ch <= 0x20 || ch >= 0x7f || strchr("/?#@\\<>\"", ch)) { hc_target_free(t); return -1; }
    }
    memcpy(t->host, hs, hn); t->host[hn] = 0;
    if (p < auth_end) {
        if (*p != ':') { hc_target_free(t); return -1; }
        p++;
        if (p < auth_end) {
            int port = 0;
            for (const char* q = p; q < auth_end; q++) {
                if (*q < '0' || *q > '9' || port > 65535) { hc_target_free(t); return -1; }
                port = port * 10 + (*q - '0');
            }
            if (port < 1 || port > 65535) { hc_target_free(t); return -1; }
            t->port = port;
        }
    }
    p = auth_end;
    SB sb = {0};
    if (*p != '/') sb_append(&sb, "/", 1);
    for (; *p && *p != '#'; p++) {
        unsigned char ch = (unsigned char)*p;
        if (hc_pct_keep(ch)) sb_append(&sb, (const char*)&ch, 1);
        else { char e[4]; snprintf(e, sizeof e, "%%%02X", ch); sb_append(&sb, e, 3); }
    }
    t->path = sb.buf ? sb.buf : xstrdup("/");
    return 0;
}

static int hc_is_ip6(const char* h) { return strchr(h, ':') != NULL; }

/* the Host header / authority text */
static void hc_authority(const HcTarget* t, char* out, size_t n) {
    int dflt = t->scheme_https ? 443 : 80;
    const char* b1 = hc_is_ip6(t->host) ? "[" : "", *b2 = hc_is_ip6(t->host) ? "]" : "";
    if (t->port == dflt) snprintf(out, n, "%s%s%s", b1, t->host, b2);
    else snprintf(out, n, "%s%s%s:%d", b1, t->host, b2, t->port);
}

static int hc_ieq_n(const char* a, const char* b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)a[i]) != tolower((unsigned char)b[i])) return 0;
    }
    return 1;
}

/* scheme://host[:port]/path?query */
static HuaVal hc_target_text(const HcTarget* t) {
    char auth[300]; hc_authority(t, auth, sizeof auth);
    SB o = {0};
    sb_str(&o, t->scheme_https ? "https://" : "http://");
    sb_str(&o, auth);
    sb_str(&o, t->path);
    HuaVal v = hua_text_n(o.buf, o.len);
    xfree(o.buf);
    return v;
}

/* take the `.` and `..` steps out of a path, up to its query (wh_dots is the same for Windows) */
static void hc_dots(char* path) {
    char* in = path; char* out = path;
    while (*in && *in != '?') {   /* `in` is at a slash */
        char* e = in + 1;
        while (*e && *e != '/' && *e != '?') e++;
        size_t n = (size_t)(e - in);
        bool last = *e != '/';
        if (n == 2 && in[1] == '.') { if (last) *out++ = '/'; }
        else if (n == 3 && in[1] == '.' && in[2] == '.') {
            while (out > path && *--out != '/') {}
            if (last) *out++ = '/';
        } else { memmove(out, in, n); out += n; }
        in = e;
    }
    memmove(out, in, strlen(in) + 1);
}

/* The address a Location names, seen from `t`: NULL and *nt, or why the client does not go there. */
static const char* hc_location(const HcTarget* t, const char* loc, HcTarget* nt) {
    static const char* const other = "the redirect goes to an address that is not http or https";
    SB o = {0};
    size_t sch = strcspn(loc, ":/?#");   /* `file:`, `mailto:` ... is another scheme, not a path */
    if (loc[sch] == ':') {
        bool s = sch == 5 && hc_ieq_n(loc, "https", 5);
        if (!(s || (sch == 4 && hc_ieq_n(loc, "http", 4))) || loc[sch + 1] != '/' || loc[sch + 2] != '/') return other;
        sb_str(&o, s ? "https" : "http"); sb_str(&o, loc + sch);
    } else {
        sb_str(&o, t->scheme_https ? "https:" : "http:");
        if (!(loc[0] == '/' && loc[1] == '/')) {
            char auth[300]; hc_authority(t, auth, sizeof auth);
            sb_str(&o, "//"); sb_str(&o, auth);
            if (loc[0] != '/') {   /* seen from the path: `#a` keeps all of it, `?a` its path, a name its folder */
                size_t keep = loc[0] == '#' ? strlen(t->path) : strcspn(t->path, "?");
                if (loc[0] != '?' && loc[0] != '#') while (keep > 0 && t->path[keep - 1] != '/') keep--;
                sb_append(&o, t->path, keep);
            }
        }
        sb_str(&o, loc);
    }
    int bad = hc_parse_url(o.buf, nt);
    xfree(o.buf);
    if (bad) return other;
    hc_dots(nt->path);
    if (t->scheme_https && !nt->scheme_https) { hc_target_free(nt); return "the redirect goes from https to http"; }
    return NULL;
}

#ifdef _WIN32
/* WinHTTP error numbers -> the http.Error cases. */
static HuaVal http_win_error(HuaVal url, DWORD e) {
    char why[64];
    snprintf(why, sizeof(why), e ? "Windows error %lu" : "request failed", (unsigned long)e);
    if (e == 12002) return HTTP_TIMED_OUT(url);
    if (e == 12005 || e == 12006) return HTTP_BAD_URL(url);
    if (e == 12007 || e == 12029 || e == 12030 || e == 12163) return HTTP_UNREACHABLE(url, why);
    if (e == 12175 || e == 12037 || e == 12038 || e == 12045 || e == 12057 || e == 12157 || e == 12169 || e == 12170 || e == 12179) return HTTP_TLS(url, why);
    return HTTP_FAILED(url, why);
}
#endif

#ifndef _WIN32
/* UNTESTED-MAC: written and run on Linux only (the same POSIX calls exist on macOS).
   HTTP and HTTPS on Linux and macOS without any other program (finish plan G1). One non-blocking client per request:
   resolve, connect (10 s), optional proxy CONNECT, optional TLS (the `tls` plugin's engine, handed over by hua_http_tls_install),
   send, head, body (content-length, chunked, or until the peer closes). `client.get/post/request` pump it to the end and wait with
   poll; `client.stream` pumps it a little on every read/state call and never waits. No data for 30 s is TimedOut (curl's old
   --speed-time 30 --speed-limit 1). Up to 10 redirects are followed. */
static HuaTlsFns g_tls;
static const HuaVal* g_tls_roots = NULL;
static bool g_tls_on = false;

void hua_http_tls_install(const HuaTlsFns* f, const HuaVal* roots) { g_tls = *f; g_tls_roots = roots; g_tls_on = true; }

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#define HC_CONNECT_MS 10000
#define HC_IDLE_MS 30000
#define HC_HEAD_MAX 65536
#define HC_NO_TLS "https needs TLS and this program was built without it (the compiler found only http:// urls in it); build it with an https:// url in the source or `use tls`"

enum { HCS_RESOLVE, HCS_TRY, HCS_CONNECTING, HCS_CONNECTED, HCS_PROXY, HCS_TLS_INIT, HCS_TLS_HS, HCS_SEND, HCS_HEAD, HCS_BODY, HCS_DONE };
enum { HCW_NONE = 0, HCW_IN = 1, HCW_OUT = 2 };
enum { HCE_BADURL = 0, HCE_UNREACH, HCE_TIMEOUT, HCE_TLS, HCE_FAILED };

typedef struct {
    int st;
    int stream;                 /* 1: body goes to the stream's sink, no gzip */
    void* sink;                 /* the stream (RtStream*) */
    void (*sink_put)(void*, const char*, size_t);
    void (*sink_reset)(void*);
    int req_queued;
    char* method;
    char* body; size_t blen;
    char* hdrs;                 /* user headers, "Name: value\r\n" lines */
    char* url0;                 /* the url as the program wrote it (for errors) */
    HcTarget t;
    int nred;
    /* proxy */
    int via_proxy, tunnel;
    char phost[256]; int pport; char* pauth;
    /* socket */
    int fd;
    struct addrinfo *ai0, *ai;
    int64_t conn_deadline, idle_deadline;
    int64_t all_deadline;       /* with_timeout: the end of the whole request, 0 = none */
    char lasterr[200];
    /* buffers */
    char* wbuf; size_t wlen, woff, wcap;
    char* rbuf; size_t rlen, rpos, rcap;
    int eof, eof_clean, wfail;
    /* tls */
    void* tls; int tls_open;
    /* response */
    int status; int64_t clen; int chunked, gz, ask_gz, nobody, until_close;
    int cst; uint64_t cleft;
    char* loc;
    SB body_out;
    uint64_t got;
    HttpCap most;
    int stay;                   /* no_redirects: a redirect is an answer like any other */
    char* head; size_t headn;   /* the header lines of the final reply (plain malloc: a stream takes them over), NULL until they are here */
    /* result */
    int failed; int ekind; char ewhy[300];
} HttpC;

static void hc_fail(HttpC* c, int kind, const char* fmt, ...) {
    if (c->failed) return;
    va_list ap;
    c->failed = 1; c->ekind = kind;
    va_start(ap, fmt);
    vsnprintf(c->ewhy, sizeof c->ewhy, fmt, ap);
    va_end(ap);
    c->st = HCS_DONE;
}

static void hc_buf_add(char** b, size_t* len, size_t* cap, const void* d, size_t n) {
    if (*len + n + 1 > *cap) {
        size_t nc = *cap ? *cap : 4096;
        while (nc < *len + n + 1) nc *= 2;
        *b = (char*)xrealloc(*b, nc);
        *cap = nc;
    }
    if (n) memcpy(*b + *len, d, n);
    *len += n;
    (*b)[*len] = 0;
}

/* is there a header line `name:` in a "Name: value\r\n" list */
static int hc_has_header(const char* hdrs, const char* name) {
    size_t nl = strlen(name);
    const char* p = hdrs ? hdrs : "";
    while (*p) {
        const char* e = strstr(p, "\r\n");
        size_t ln = e ? (size_t)(e - p) : strlen(p);
        if (ln > nl && p[nl] == ':' && hc_ieq_n(p, name, nl)) return 1;
        p += ln + (e ? 2 : 0);
    }
    return 0;
}

/* a copy of the header list without the named headers (comma separated, lower case) */
static char* hc_drop_headers(const char* hdrs, const char* names) {
    SB out = {0};
    const char* p = hdrs ? hdrs : "";
    while (*p) {
        const char* e = strstr(p, "\r\n");
        size_t ln = e ? (size_t)(e - p) : strlen(p);
        const char* colon = (const char*)memchr(p, ':', ln);
        int drop = 0;
        if (colon) {
            size_t nl = (size_t)(colon - p);
            const char* q = names;
            while (*q) {
                const char* c2 = strchr(q, ',');
                size_t ql = c2 ? (size_t)(c2 - q) : strlen(q);
                if (ql == nl && hc_ieq_n(p, q, nl)) drop = 1;
                q += ql + (c2 ? 1 : 0);
            }
        }
        if (!drop) { sb_append(&out, p, ln); sb_append(&out, "\r\n", 2); }
        p += ln + (e ? 2 : 0);
    }
    return out.buf ? out.buf : xstrdup("");
}

static char* hc_b64(const char* s) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t n = strlen(s);
    char* o = (char*)xmalloc(n * 4 / 3 + 8);
    size_t k = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned char)s[i] << 16;
        if (i + 1 < n) v |= (unsigned char)s[i + 1] << 8;
        if (i + 2 < n) v |= (unsigned char)s[i + 2];
        o[k++] = T[(v >> 18) & 63]; o[k++] = T[(v >> 12) & 63];
        o[k++] = i + 1 < n ? T[(v >> 6) & 63] : '=';
        o[k++] = i + 2 < n ? T[v & 63] : '=';
    }
    o[k] = 0;
    return o;
}

/* ---- proxies from the environment (http_proxy, https_proxy, all_proxy, no_proxy; either case) */
static const char* hc_env2(const char* a, const char* b) {
    const char* v = getenv(a);
    if (v && v[0]) return v;
    v = getenv(b);
    return (v && v[0]) ? v : NULL;
}

static int hc_no_proxy(const char* host) {
    const char* np = hc_env2("no_proxy", "NO_PROXY");
    if (!np) return 0;
    size_t hl = strlen(host);
    const char* p = np;
    while (*p) {
        while (*p == ' ' || *p == ',') p++;
        const char* e = p;
        while (*e && *e != ',' && *e != ' ') e++;
        size_t n = (size_t)(e - p);
        if (n == 1 && *p == '*') return 1;
        if (n > 0) {
            const char* q = p; size_t qn = n;
            if (*q == '.') { q++; qn--; }
            if (qn > 0 && hl >= qn && hc_ieq_n(host + hl - qn, q, qn) && (hl == qn || host[hl - qn - 1] == '.' || n != qn)) return 1;
        }
        p = e;
    }
    return 0;
}

static void hc_pick_proxy(HttpC* c) {
    c->via_proxy = 0; c->tunnel = 0;
    xfree(c->pauth); c->pauth = NULL;
    if (hc_no_proxy(c->t.host)) return;
    const char* pv = c->t.scheme_https ? hc_env2("https_proxy", "HTTPS_PROXY") : hc_env2("http_proxy", "HTTP_PROXY");
    if (!pv) pv = hc_env2("all_proxy", "ALL_PROXY");
    if (!pv) return;
    char buf[1100];
    if (strstr(pv, "://") == NULL) snprintf(buf, sizeof buf, "http://%s", pv); else snprintf(buf, sizeof buf, "%s", pv);
    if (strncmp(buf, "http://", 7) != 0) return;   /* other proxy kinds are not supported: go direct */
    HcTarget pt;
    if (hc_parse_url(buf, &pt) != 0) return;
    snprintf(c->phost, sizeof c->phost, "%s", pt.host);
    c->pport = pt.port;
    if (pt.userinfo) { char* b = hc_b64(pt.userinfo); size_t n = strlen(b) + 8; c->pauth = (char*)xmalloc(n); snprintf(c->pauth, n, "Basic %s", b); xfree(b); }
    hc_target_free(&pt);
    c->via_proxy = 1;
    c->tunnel = c->t.scheme_https;
}

/* ---- sockets and buffers */
static void hc_close_sock(HttpC* c) {
    if (c->fd >= 0) { close(c->fd); c->fd = -1; }
}

static void hc_close_tls(HttpC* c) {
    if (c->tls) { g_tls.close(c->tls); c->tls = NULL; }
    c->tls_open = 0;
}

static void hc_reset_conn(HttpC* c) {
    hc_close_tls(c);
    hc_close_sock(c);
    if (c->ai0) { freeaddrinfo(c->ai0); c->ai0 = NULL; c->ai = NULL; }
    c->wlen = c->woff = 0; c->rlen = c->rpos = 0;
    c->eof = c->eof_clean = c->wfail = 0;
    c->req_queued = 0;
}

static void hc_free(HttpC* c) {
    if (!c) return;
    hc_reset_conn(c);
    hc_target_free(&c->t);
    xfree(c->method); xfree(c->body); xfree(c->hdrs); xfree(c->url0); xfree(c->pauth); xfree(c->loc);
    xfree(c->wbuf); xfree(c->rbuf); xfree(c->body_out.buf);
    free(c->head);
    xfree(c);
}

typedef struct { int64_t rc; int64_t code; char msg[240]; } HcTlsRes;

/* run one engine call: returns its result code; takes the failure text out of the HpCall */
static void hc_tls_res(HpCall* hc, int32_t rc, HcTlsRes* r) {
    r->rc = rc; r->code = hc->code; r->msg[0] = 0;
    if (hc->msg) { snprintf(r->msg, sizeof r->msg, "%s", hc->msg); }
    free(hc->msg); free(hc->data);
}

static void hc_tls_error(HttpC* c, const HcTlsRes* r) {
    const char* m = r->msg[0] ? r->msg : "TLS failed";
    if (r->code == 100) hc_fail(c, HCE_TLS, "%s", m);
    else if (r->code == 101) hc_fail(c, HCE_TLS, "TLS handshake failed: %s", m);
    else hc_fail(c, HCE_FAILED, "TLS: %s", m);
}

/* move what the engine wants sent into the write buffer */
static int hc_tls_take(HttpC* c) {
    HpCall hc; hua_hp_begin(&hc, "tls.take");
    int32_t rc = g_tls.take(&hc, c->tls);
    if (rc == 0 && hc.data_n > 0) hc_buf_add(&c->wbuf, &c->wlen, &c->wcap, hc.data, hc.data_n);
    HcTlsRes r; hc_tls_res(&hc, rc, &r);
    if (rc != 0) { hc_tls_error(c, &r); return -1; }
    return 0;
}

/* queue application bytes to send (plain: as they are; TLS: encrypted in records) */
static int hc_queue(HttpC* c, const char* d, size_t n) {
    if (!c->tls_open) { hc_buf_add(&c->wbuf, &c->wlen, &c->wcap, d, n); return 0; }
    size_t off = 0;
    while (off < n) {
        size_t k = n - off > 16384 ? 16384 : n - off;
        HpCall hc; hua_hp_begin(&hc, "tls.send");
        int64_t out = 0;
        int32_t rc = g_tls.send(&hc, c->tls, (const uint8_t*)d + off, (int64_t)k, &out);
        HcTlsRes r; hc_tls_res(&hc, rc, &r);
        if (rc != 0) { hc_tls_error(c, &r); return -1; }
        if (out <= 0) { hc_fail(c, HCE_FAILED, "TLS could not send the request"); return -1; }
        off += (size_t)out;
        if (hc_tls_take(c) != 0) return -1;
    }
    return 0;
}

/* send what is queued; HCW_NONE when all went, HCW_OUT when the socket is full, -1 on an error (c->wfail) */
static int hc_flush(HttpC* c) {
    while (c->woff < c->wlen) {
        ssize_t w = send(c->fd, c->wbuf + c->woff, c->wlen - c->woff, MSG_NOSIGNAL);
        if (w > 0) { c->woff += (size_t)w; c->idle_deadline = rt_mono_ms() + HC_IDLE_MS; continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return HCW_OUT;
        c->wfail = 1; c->wlen = c->woff = 0;
        return -1;
    }
    c->wlen = c->woff = 0;
    return HCW_NONE;
}

/* read from the socket into rbuf (decrypting): >0 plaintext bytes added, 0 = nothing yet (would block), -2 = the peer ended */
static int hc_read_more(HttpC* c) {
    if (c->eof) return -2;
    char tmp[16384];
    for (;;) {
        ssize_t n = recv(c->fd, tmp, sizeof tmp, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        if (n < 0) {
            if (errno == ECONNRESET || errno == EPIPE) { c->eof = 1; return -2; }
            hc_fail(c, HCE_FAILED, "receive failed: %s", strerror(errno));
            return -3;
        }
        if (n == 0) { c->eof = 1; if (!c->tls_open) c->eof_clean = 1; return -2; }
        c->idle_deadline = rt_mono_ms() + HC_IDLE_MS;
        if (!c->tls_open) { hc_buf_add(&c->rbuf, &c->rlen, &c->rcap, tmp, (size_t)n); return (int)n; }
        HpCall hc; hua_hp_begin(&hc, "tls.feed");
        int32_t rc = g_tls.feed(&hc, c->tls, (const uint8_t*)tmp, (int64_t)n);
        HcTlsRes r; hc_tls_res(&hc, rc, &r);
        if (rc != 0) { hc_tls_error(c, &r); return -3; }
        size_t before = c->rlen;
        for (;;) {
            HpCall h2; hua_hp_begin(&h2, "tls.recv");
            int32_t rc2 = g_tls.recv(&h2, c->tls, 16384);
            size_t got = h2.data_n;
            if (rc2 == 0 && got > 0) hc_buf_add(&c->rbuf, &c->rlen, &c->rcap, h2.data, got);
            HcTlsRes r2; hc_tls_res(&h2, rc2, &r2);
            if (rc2 != 0) { hc_tls_error(c, &r2); return -3; }
            if (got == 0) break;
        }
        {   /* alerts and key updates the engine queued; and a close_notify from the peer */
            HpCall h3; hua_hp_begin(&h3, "tls.state"); int64_t stt = 0;
            int32_t rc3 = g_tls.state(&h3, c->tls, &stt);
            HcTlsRes r3; hc_tls_res(&h3, rc3, &r3);
            if (rc3 == 0 && stt == 2) { c->eof = 1; c->eof_clean = 1; }
            if (hc_tls_take(c) != 0) return -3;
        }
        if (c->rlen > before) return (int)(c->rlen - before);
        if (c->eof) return -2;
        /* only handshake-level records: read again until the socket would block */
    }
}

/* the handshake reads raw bytes and hands them to the engine (nothing is decrypted yet) */
static int hc_read_more_hs(HttpC* c) {
    char tmp[16384];
    for (;;) {
        ssize_t n = recv(c->fd, tmp, sizeof tmp, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
        if (n < 0) { if (errno == ECONNRESET || errno == EPIPE) return -2; hc_fail(c, HCE_FAILED, "receive failed: %s", strerror(errno)); return -3; }
        if (n == 0) return -2;
        c->idle_deadline = rt_mono_ms() + HC_IDLE_MS;
        HpCall hc; hua_hp_begin(&hc, "tls.feed");
        int32_t rc = g_tls.feed(&hc, c->tls, (const uint8_t*)tmp, (int64_t)n);
        HcTlsRes r; hc_tls_res(&hc, rc, &r);
        if (rc != 0) { hc_tls_error(c, &r); return -3; }
        return (int)n;
    }
}

/* ---- the request text */
static void hc_build_request(HttpC* c, SB* out) {
    char auth[300];
    hc_authority(&c->t, auth, sizeof auth);
    const char* m = c->method;
    sb_str(out, m); sb_str(out, " ");
    if (c->via_proxy && !c->tunnel) {
        sb_str(out, "http://"); sb_str(out, auth);
    }
    sb_str(out, c->t.path);
    sb_str(out, " HTTP/1.1\r\n");
    if (!hc_has_header(c->hdrs, "Host")) { sb_str(out, "Host: "); sb_str(out, auth); sb_str(out, "\r\n"); }
    if (!hc_has_header(c->hdrs, "User-Agent")) sb_str(out, "User-Agent: hooah-http/1\r\n");
    if (!hc_has_header(c->hdrs, "Accept")) sb_str(out, "Accept: */*\r\n");
    c->ask_gz = 0;
    if (!c->stream && !hc_has_header(c->hdrs, "Accept-Encoding")) { sb_str(out, "Accept-Encoding: gzip\r\n"); c->ask_gz = 1; }
    sb_str(out, "Connection: close\r\n");
    if (c->t.userinfo && !hc_has_header(c->hdrs, "Authorization")) {
        char* b = hc_b64(c->t.userinfo);
        sb_str(out, "Authorization: Basic "); sb_str(out, b); sb_str(out, "\r\n");
        xfree(b);
    }
    if (c->via_proxy && !c->tunnel && c->pauth && !hc_has_header(c->hdrs, "Proxy-Authorization")) {
        sb_str(out, "Proxy-Authorization: "); sb_str(out, c->pauth); sb_str(out, "\r\n");
    }
    int has_body_m = c->blen > 0 || strcmp(m, "POST") == 0 || strcmp(m, "PUT") == 0 || strcmp(m, "PATCH") == 0;
    if (c->blen > 0 && !hc_has_header(c->hdrs, "Content-Type")) sb_str(out, "Content-Type: application/x-www-form-urlencoded\r\n");
    if (has_body_m) { char cl[64]; snprintf(cl, sizeof cl, "Content-Length: %zu\r\n", c->blen); sb_str(out, cl); }
    char* uh = hc_drop_headers(c->hdrs, "content-length,connection,transfer-encoding,proxy-connection");
    sb_str(out, uh);
    xfree(uh);
    sb_str(out, "\r\n");
}

/* ---- the answer */
static char* hc_find(const char* b, size_t n, const char* pat) {
    size_t pl = strlen(pat);
    if (pl == 0 || n < pl) return NULL;
    for (size_t i = 0; i + pl <= n; i++) if (b[i] == pat[0] && memcmp(b + i, pat, pl) == 0) return (char*)b + i;
    return NULL;
}

static void hc_set_loc(HttpC* c, const char* v, size_t n) { xfree(c->loc); c->loc = (char*)xmalloc(n + 1); memcpy(c->loc, v, n); c->loc[n] = 0; }

/* parse the response head at rbuf+rpos .. end (hl bytes incl. the blank line); 0 ok */
static int hc_parse_head(HttpC* c, const char* h, size_t hl) {
    const char* e = hc_find(h, hl, "\r\n");
    if (!e || hl < 12 || strncmp(h, "HTTP/1.", 7) != 0 || h[8] != ' ') { hc_fail(c, HCE_FAILED, "the reply is not HTTP"); return -1; }
    int st = 0;
    for (int i = 9; i < 12; i++) { if (h[i] < '0' || h[i] > '9') { hc_fail(c, HCE_FAILED, "the reply has a bad status line"); return -1; } st = st * 10 + (h[i] - '0'); }
    if (hl > 12 && h[12] != ' ' && h[12] != '\r') { hc_fail(c, HCE_FAILED, "the reply has a bad status line"); return -1; }
    c->status = st; c->clen = -1; c->chunked = 0; c->gz = 0;
    xfree(c->loc); c->loc = NULL;
    const char* p = e + 2;
    const char* end = h + hl;
    while (p < end) {
        const char* le = hc_find(p, (size_t)(end - p), "\r\n");
        if (!le) le = end;
        size_t ln = (size_t)(le - p);
        const char* colon = (const char*)memchr(p, ':', ln);
        if (colon && ln > 0) {
            size_t nl = (size_t)(colon - p);
            const char* v = colon + 1; size_t vl = ln - nl - 1;
            while (vl > 0 && (*v == ' ' || *v == '\t')) { v++; vl--; }
            while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\t')) vl--;
            if (nl == 14 && hc_ieq_n(p, "content-length", 14)) {
                int64_t cl = 0; int ok = vl > 0;
                for (size_t i = 0; i < vl; i++) { if (v[i] < '0' || v[i] > '9' || cl > (int64_t)1 << 50) { ok = 0; break; } cl = cl * 10 + (v[i] - '0'); }
                if (!ok || (c->clen >= 0 && c->clen != cl)) { hc_fail(c, HCE_FAILED, "the reply has a bad Content-Length"); return -1; }
                c->clen = cl;
            } else if (nl == 17 && hc_ieq_n(p, "transfer-encoding", 17)) {
                if (vl >= 7 && hc_find(v, vl, "chunked")) c->chunked = 1;
                else if (vl >= 7) { char* low = (char*)xmalloc(vl + 1); for (size_t i = 0; i < vl; i++) low[i] = (char)tolower((unsigned char)v[i]); low[vl] = 0; if (strstr(low, "chunked")) c->chunked = 1; xfree(low); }
            } else if (nl == 16 && hc_ieq_n(p, "content-encoding", 16)) {
                if ((vl == 4 && hc_ieq_n(v, "gzip", 4)) || (vl == 6 && hc_ieq_n(v, "x-gzip", 6))) c->gz = 1;
            } else if (nl == 8 && hc_ieq_n(p, "location", 8)) {
                if (!c->loc) hc_set_loc(c, v, vl > 8192 ? 8192 : vl);
            }
        }
        p = le + 2;
    }
    return 0;
}

static void hc_set_state_done(HttpC* c) {
    if (c->st != HCS_DONE) c->st = HCS_DONE;
}

/* a body byte run goes to its sink */
static int hc_sink(HttpC* c, const char* d, size_t n) {
    if (n == 0) return 0;
    if (c->most.most && n > c->most.most - c->got) {   /* a stream still gives what is under the limit */
        if (c->stream && c->most.most > c->got) c->sink_put(c->sink, d, (size_t)(c->most.most - c->got));
        hc_fail(c, HCE_FAILED, "%s", c->most.why);
        return -1;
    }
    c->got += n;
    if (c->stream) { c->sink_put(c->sink, d, n); return 0; }
    sb_append(&c->body_out, d, n);
    return 0;
}

/* take body bytes out of rbuf; returns 1 when the body is complete, 0 when it needs more, -1 failed */
static int hc_body_feed(HttpC* c) {
    for (;;) {
        size_t avail = c->rlen - c->rpos;
        const char* b = c->rbuf + c->rpos;
        if (c->nobody) return 1;
        if (c->chunked) {
            if (c->cst == 0) {   /* size line */
                const char* le = hc_find(b, avail, "\r\n");
                if (!le) { if (avail > 4096) { hc_fail(c, HCE_FAILED, "bad chunk size line"); return -1; } return 0; }
                uint64_t sz = 0; int digits = 0;
                for (const char* q = b; q < le && *q != ';' && *q != ' '; q++) {
                    int hv = hc_hexv(*q);
                    if (hv < 0 || sz > ((uint64_t)1 << 56)) { hc_fail(c, HCE_FAILED, "bad chunk size"); return -1; }
                    sz = sz * 16 + (uint64_t)hv; digits++;
                }
                if (!digits) { hc_fail(c, HCE_FAILED, "bad chunk size"); return -1; }
                c->rpos += (size_t)(le - b) + 2;
                if (sz == 0) { c->cst = 3; } else { c->cleft = sz; c->cst = 1; }
                continue;
            }
            if (c->cst == 1) {
                if (avail == 0) return 0;
                size_t take = avail < c->cleft ? avail : (size_t)c->cleft;
                if (hc_sink(c, b, take) != 0) return -1;
                c->rpos += take; c->cleft -= take;
                if (c->cleft == 0) c->cst = 2;
                continue;
            }
            if (c->cst == 2) {   /* the CRLF after the data */
                if (avail < 2) return 0;
                if (b[0] != '\r' || b[1] != '\n') { hc_fail(c, HCE_FAILED, "bad chunk end"); return -1; }
                c->rpos += 2; c->cst = 0;
                continue;
            }
            /* trailers: lines until an empty one */
            const char* le = hc_find(b, avail, "\r\n");
            if (!le) { if (avail > HC_HEAD_MAX) { hc_fail(c, HCE_FAILED, "trailers too large"); return -1; } return 0; }
            size_t ln = (size_t)(le - b);
            c->rpos += ln + 2;
            if (ln == 0) return 1;
            continue;
        }
        if (c->clen >= 0) {
            uint64_t want = (uint64_t)c->clen - c->got;
            if (want == 0) return 1;
            if (avail == 0) return 0;
            size_t take = avail < want ? avail : (size_t)want;
            if (hc_sink(c, b, take) != 0) return -1;
            c->rpos += take;
            if ((uint64_t)c->clen == c->got) return 1;
            continue;
        }
        /* until the peer closes */
        if (avail == 0) return 0;
        if (hc_sink(c, b, avail) != 0) return -1;
        c->rpos += avail;
    }
}

/* ---- redirects */
static int hc_start_hop(HttpC* c);

/* the status is 301/302/303/307/308 with a Location: go there; 1 = went, 0 = not a redirect to follow, -1 = failed */
static int hc_redirect(HttpC* c) {
    int s = c->status;
    if (c->stay || !http_sends_on(s) || !c->loc || !c->loc[0]) return 0;
    if (c->nred >= HTTP_MAX_REDIRECTS) { hc_fail(c, HCE_FAILED, "too many redirects (more than %d)", HTTP_MAX_REDIRECTS); return -1; }
    HcTarget nt;
    const char* no = hc_location(&c->t, c->loc, &nt);
    if (no) { hc_fail(c, HCE_FAILED, "%s", no); return -1; }
    int same = nt.scheme_https == c->t.scheme_https && nt.port == c->t.port && hc_ieq_n(nt.host, c->t.host, strlen(c->t.host) + 1);
    if (!same) {
        char* nh = hc_drop_headers(c->hdrs, "authorization,cookie,proxy-authorization");
        xfree(c->hdrs); c->hdrs = nh;
    } else if (!nt.userinfo && c->t.userinfo) { nt.userinfo = c->t.userinfo; c->t.userinfo = NULL; }
    if (s == 303 || ((s == 301 || s == 302) && strcmp(c->method, "POST") == 0)) {
        if (strcmp(c->method, "HEAD") != 0) { xfree(c->method); c->method = xstrdup("GET"); }
        xfree(c->body); c->body = NULL; c->blen = 0;
        char* nh = hc_drop_headers(c->hdrs, "content-type,content-length");
        xfree(c->hdrs); c->hdrs = nh;
    }
    hc_target_free(&c->t);
    c->t = nt;
    c->nred++;
    hc_reset_conn(c);
    c->got = 0; c->body_out.len = 0; if (c->body_out.buf) c->body_out.buf[0] = 0;
    if (c->stream) c->sink_reset(c->sink);
    return hc_start_hop(c) == 0 ? 1 : -1;
}

static int hc_start_hop(HttpC* c) {
    hc_pick_proxy(c);
    c->st = HCS_RESOLVE;
    c->conn_deadline = rt_mono_ms() + HC_CONNECT_MS;
    c->idle_deadline = c->conn_deadline;
    c->cst = 0; c->cleft = 0; c->status = 0; c->nobody = 0;
    return 0;
}

static HttpC* hc_new(const char* method, const char* url, const char* body, size_t blen, const char* hdrs, int stream, void* sink, void (*sink_put)(void*, const char*, size_t), void (*sink_reset)(void*)) {
    HttpC* c = (HttpC*)xmalloc(sizeof *c);
    memset(c, 0, sizeof *c);
    c->fd = -1;
    c->method = xstrdup(method);
    c->url0 = xstrdup(url);
    c->hdrs = xstrdup(hdrs ? hdrs : "");
    if (blen) { c->body = (char*)xmalloc(blen + 1); memcpy(c->body, body, blen); c->body[blen] = 0; c->blen = blen; }
    c->stream = stream; c->sink = sink; c->sink_put = sink_put; c->sink_reset = sink_reset;
    if (hc_parse_url(url, &c->t) != 0) { hc_free(c); return NULL; }
    hc_start_hop(c);
    return c;
}

/* the wait the caller should do: ms until the next deadline (at least 0) */
static int hc_wait_ms(HttpC* c) {
    int64_t now = rt_mono_ms();
    int64_t dl = (c->st == HCS_RESOLVE || c->st == HCS_TRY || c->st == HCS_CONNECTING) ? c->conn_deadline : c->idle_deadline;
    if (c->all_deadline && c->all_deadline < dl) dl = c->all_deadline;
    int64_t left = dl - now;
    if (left < 0) left = 0;
    if (left > 1000) left = 1000;
    return (int)left;
}

static int hc_deadline_hit(HttpC* c) {
    int64_t now = rt_mono_ms();
    if (c->st == HCS_RESOLVE || c->st == HCS_TRY || c->st == HCS_CONNECTING) return now >= c->conn_deadline;
    if (c->st == HCS_DONE) return 0;
    return now >= c->idle_deadline;
}

static void hc_note_connect_err(HttpC* c, int e) {
    const char* host = c->via_proxy ? c->phost : c->t.host;
    int port = c->via_proxy ? c->pport : c->t.port;
    snprintf(c->lasterr, sizeof c->lasterr, "Failed to connect to %s port %d: %s", host, port, e == ECONNREFUSED ? "Connection refused" : strerror(e));
}

/* Do all the work that needs no waiting. Returns HCW_IN / HCW_OUT when it needs the socket, or -1 when the request is over
   (c->failed says whether it worked). */
static int hc_pump(HttpC* c) {
    for (;;) {
        if (c->failed) return -1;
        if (c->all_deadline && c->st != HCS_DONE && rt_mono_ms() >= c->all_deadline) { hc_fail(c, HCE_TIMEOUT, "timed out"); return -1; }
        if (hc_deadline_hit(c)) {
            if (c->st == HCS_TRY || c->st == HCS_CONNECTING || c->st == HCS_RESOLVE) hc_fail(c, HCE_TIMEOUT, "connect timed out");
            else hc_fail(c, HCE_TIMEOUT, "no data for 30 seconds");
            return -1;
        }
        switch (c->st) {
        case HCS_RESOLVE: {
            const char* host = c->via_proxy ? c->phost : c->t.host;
            int port = c->via_proxy ? c->pport : c->t.port;
            char why[160];
            if (ns_resolve(host, port, SOCK_STREAM, false, &c->ai0, why, sizeof why) != 0) {
                hc_fail(c, HCE_UNREACH, "Could not resolve host: %s", host);
                return -1;
            }
            c->ai = c->ai0;
            c->st = HCS_TRY;
            break;
        }
        case HCS_TRY: {
            if (!c->ai) { hc_fail(c, HCE_UNREACH, "%s", c->lasterr[0] ? c->lasterr : "Failed to connect"); return -1; }
            struct addrinfo* ai = c->ai;
            c->ai = ai->ai_next;
            int fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
            if (fd < 0) { hc_note_connect_err(c, errno); break; }
            ns_tune(fd);
#ifdef TCP_NODELAY
            { int one = 1; setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one); }
#endif
            int r = connect(fd, ai->ai_addr, ai->ai_addrlen);
            if (r == 0) { c->fd = fd; c->st = HCS_CONNECTED; break; }
            if (errno == EINPROGRESS || errno == EINTR) { c->fd = fd; c->st = HCS_CONNECTING; break; }
            hc_note_connect_err(c, errno);
            close(fd);
            break;
        }
        case HCS_CONNECTING: {
            struct pollfd pf; pf.fd = c->fd; pf.events = POLLOUT; pf.revents = 0;
            int pr = poll(&pf, 1, 0);
            if (pr == 0) return HCW_OUT;
            if (pr < 0) { if (errno == EINTR) break; hc_fail(c, HCE_FAILED, "poll failed: %s", strerror(errno)); return -1; }
            int soerr = 0; socklen_t sl = sizeof soerr;
            getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &soerr, &sl);
            if (soerr == 0) { c->st = HCS_CONNECTED; break; }
            hc_note_connect_err(c, soerr);
            hc_close_sock(c);
            c->st = HCS_TRY;
            break;
        }
        case HCS_CONNECTED: {
            if (c->ai0) { freeaddrinfo(c->ai0); c->ai0 = NULL; c->ai = NULL; }
            c->idle_deadline = rt_mono_ms() + HC_IDLE_MS;
            if (c->tunnel) {
                char auth[300]; snprintf(auth, sizeof auth, "%s%s%s:%d", hc_is_ip6(c->t.host) ? "[" : "", c->t.host, hc_is_ip6(c->t.host) ? "]" : "", c->t.port);
                SB q = {0};
                sb_str(&q, "CONNECT "); sb_str(&q, auth); sb_str(&q, " HTTP/1.1\r\nHost: "); sb_str(&q, auth); sb_str(&q, "\r\n");
                if (c->pauth) { sb_str(&q, "Proxy-Authorization: "); sb_str(&q, c->pauth); sb_str(&q, "\r\n"); }
                sb_str(&q, "\r\n");
                hc_buf_add(&c->wbuf, &c->wlen, &c->wcap, q.buf, q.len);
                xfree(q.buf);
                c->st = HCS_PROXY;
            } else if (c->t.scheme_https) c->st = HCS_TLS_INIT;
            else c->st = HCS_SEND;
            break;
        }
        case HCS_PROXY: {
            int f = hc_flush(c);
            if (f == HCW_OUT) return HCW_OUT;
            if (f < 0) { hc_fail(c, HCE_FAILED, "cannot talk to the proxy"); return -1; }
            const char* b = c->rbuf + c->rpos; size_t av = c->rlen - c->rpos;
            const char* he = hc_find(b, av, "\r\n\r\n");
            if (!he) {
                if (av > HC_HEAD_MAX) { hc_fail(c, HCE_FAILED, "the proxy's answer is too large"); return -1; }
                int rr = hc_read_more(c);
                if (rr == 0) return HCW_IN;
                if (rr == -2) { hc_fail(c, HCE_FAILED, "the proxy closed the connection"); return -1; }
                if (rr < 0) return -1;
                break;
            }
            int code = (av >= 12 && strncmp(b, "HTTP/1.", 7) == 0) ? atoi(b + 9) : 0;
            if (code < 200 || code > 299) { hc_fail(c, HCE_FAILED, "the proxy refused the connection (CONNECT answered %d)", code); return -1; }
            c->rpos += (size_t)(he - b) + 4;
            c->rlen = c->rpos = 0;
            c->st = HCS_TLS_INIT;
            break;
        }
        case HCS_TLS_INIT: {
            if (!g_tls_on || !g_tls_roots || g_tls_roots->tag != HUA_BYTES || !g_tls_roots->as.y) { hc_fail(c, HCE_FAILED, HC_NO_TLS); return -1; }
            /* trusted roots: the bundled set, plus the PEM file named by SSL_CERT_FILE when that is set (the usual way to add a private CA) */
            const uint8_t* roots = g_tls_roots->as.y->data; size_t rootn = (size_t)g_tls_roots->as.y->len;
            char* extra = NULL;
            const char* cf = getenv("SSL_CERT_FILE");
            if (cf && cf[0]) {
                FILE* cfh = fopen(cf, "rb");
                if (!cfh) { hc_fail(c, HCE_FAILED, "SSL_CERT_FILE names a file that cannot be read"); return -1; }
                SB eb = {0};
                char tmpb[8192]; size_t got;
                while ((got = fread(tmpb, 1, sizeof tmpb, cfh)) > 0 && eb.len < 4u * 1024 * 1024) sb_append(&eb, tmpb, got);
                fclose(cfh);
                sb_append(&eb, "\n", 1);
                sb_append(&eb, (const char*)roots, rootn);
                extra = eb.buf; roots = (const uint8_t*)eb.buf; rootn = eb.len;
            }
            HpCall hc; hua_hp_begin(&hc, "tls.new_client");
            void* sess = NULL;
            int32_t rc = g_tls.new_client(&hc, c->t.host, (int64_t)strlen(c->t.host), roots, (int64_t)rootn, 0, &sess);
            xfree(extra);
            HcTlsRes r; hc_tls_res(&hc, rc, &r);
            if (rc != 0) { hc_fail(c, HCE_FAILED, "TLS: %s", r.msg[0] ? r.msg : "cannot start"); return -1; }
            c->tls = sess;
            c->st = HCS_TLS_HS;
            break;
        }
        case HCS_TLS_HS: {
            HpCall hc; hua_hp_begin(&hc, "tls.step");
            int64_t need = 0;
            int32_t rc = g_tls.step(&hc, c->tls, &need);
            HcTlsRes r; hc_tls_res(&hc, rc, &r);
            if (hc_tls_take(c) != 0) { /* flush what we can, then report */ }
            if (rc != 0) { (void)hc_flush(c); hc_tls_error(c, &r); return -1; }
            int f = hc_flush(c);
            if (f < 0) { hc_fail(c, HCE_FAILED, "the connection closed during the TLS handshake"); return -1; }
            if (need == 0) { c->tls_open = 1; if (f == HCW_OUT) return HCW_OUT; c->st = HCS_SEND; break; }
            if (f == HCW_OUT) return HCW_OUT;
            int rr = hc_read_more_hs(c);
            if (rr == 0) return HCW_IN;
            if (rr == -2) { hc_fail(c, HCE_FAILED, "the server closed the connection during the TLS handshake"); return -1; }
            if (rr < 0) return -1;
            break;
        }
        case HCS_SEND: {
            if (!c->req_queued) {
                SB q = {0};
                hc_build_request(c, &q);
                int ok = hc_queue(c, q.buf, q.len);
                xfree(q.buf);
                if (ok != 0) return -1;
                if (c->blen && hc_queue(c, c->body, c->blen) != 0) return -1;
                c->req_queued = 1;
            }
            int f = hc_flush(c);
            if (f == HCW_OUT) return HCW_OUT;
            c->st = HCS_HEAD;
            break;
        }
        case HCS_HEAD: {
            const char* b = c->rbuf + c->rpos; size_t av = c->rlen - c->rpos;
            const char* he = hc_find(b, av, "\r\n\r\n");
            if (!he) {
                if (av > HC_HEAD_MAX) { hc_fail(c, HCE_FAILED, "the reply head is too large"); return -1; }
                int rr = hc_read_more(c);
                if (rr == 0) return HCW_IN;
                if (rr == -2) { hc_fail(c, HCE_FAILED, c->wfail ? "the server closed the connection while the request was being sent" : "the server closed the connection without an answer"); return -1; }
                if (rr < 0) return -1;
                break;
            }
            size_t hl = (size_t)(he - b) + 4;
            if (hc_parse_head(c, b, hl) != 0) return -1;
            c->rpos += hl;
            if (c->status >= 100 && c->status < 200 && c->status != 101) break;   /* interim answer: read the next head */
            int red = hc_redirect(c);
            if (red < 0) return -1;
            if (red > 0) break;
            c->nobody = strcmp(c->method, "HEAD") == 0 || c->status == 204 || c->status == 304 || c->status == 101;
            c->until_close = !c->chunked && c->clen < 0;
            c->got = 0;
            {   /* the lines after the status line */
                size_t skip = (size_t)(hc_find(b, hl, "\r\n") - b) + 2;
                c->headn = hl - skip;
                c->head = (char*)malloc(c->headn + 1);
                if (!c->head) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
                memcpy(c->head, b + skip, c->headn);
            }
            c->st = HCS_BODY;
            break;
        }
        case HCS_BODY: {
            int d = hc_body_feed(c);
            if (d < 0) return -1;
            if (d > 0) { c->st = HCS_DONE; break; }
            if (c->rpos == c->rlen) { c->rpos = c->rlen = 0; }
            int rr = hc_read_more(c);
            if (rr > 0) break;
            if (rr == 0) return HCW_IN;
            if (rr == -2) {
                if (c->until_close && !c->chunked) {
                    if (c->tls_open && !c->eof_clean) { hc_fail(c, HCE_FAILED, "the connection ended without a TLS close_notify (the body may be cut off)"); return -1; }
                    (void)hc_body_feed(c);
                    c->st = HCS_DONE; break;
                }
                if (c->chunked) hc_fail(c, HCE_FAILED, "transfer closed before the last chunk");
                else hc_fail(c, HCE_FAILED, "transfer closed with %llu bytes remaining to read", (unsigned long long)((uint64_t)c->clen - c->got));
                return -1;
            }
            return -1;
        }
        case HCS_DONE:
        default:
            return -1;
        }
    }
}

/* the answer is complete: say goodbye to the peer, release the connection */
static void hc_finish_conn(HttpC* c) {
    if (c->tls && c->tls_open) {
        HpCall hc; hua_hp_begin(&hc, "tls.shutdown");
        int32_t rc = g_tls.shutdown(&hc, c->tls);
        HcTlsRes r; hc_tls_res(&hc, rc, &r);
        (void)hc_tls_take(c);
        if (c->fd >= 0) (void)hc_flush(c);
    }
    hc_reset_conn(c);
}

static HuaVal hc_error_val(HttpC* c, HuaVal url) {
    switch (c->ekind) {
        case HCE_BADURL: return HTTP_BAD_URL(url);
        case HCE_UNREACH: return HTTP_UNREACHABLE(url, c->ewhy);
        case HCE_TIMEOUT: return HTTP_TIMED_OUT(url);
        case HCE_TLS: return HTTP_TLS(url, c->ewhy);
        default: return HTTP_FAILED(url, c->ewhy);
    }
}

static HuaVal http_native_request(HuaVal cap, const char* mstr, HuaVal url, const char* body, size_t blen, HuaVal headers) {
    SB hb = {0};
    const char* no = http_refused(mstr, headers, &hb);
    if (no) { xfree(hb.buf); return HTTP_FAILED(url, no); }
    HttpC* c = hc_new(mstr, url.as.t, body, blen, hb.buf, 0, NULL, NULL, NULL);
    xfree(hb.buf);
    if (!c) return HTTP_BAD_URL(url);
    c->all_deadline = http_deadline(http_limit_of(cap));
    c->most = http_cap_of(http_max_of(cap), false);
    c->stay = !http_follows(cap);
    for (;;) {
        int w = hc_pump(c);
        if (w < 0) break;
        struct pollfd pf; pf.fd = c->fd; pf.events = (w == HCW_OUT) ? POLLOUT : POLLIN; pf.revents = 0;
        if (c->tls_open && w == HCW_OUT) pf.events = POLLOUT;
        int pr = poll(&pf, 1, hc_wait_ms(c));
        (void)pr;
    }
    HuaVal result;
    if (c->failed) { result = hc_error_val(c, url); hc_free(c); return result; }
    hc_finish_conn(c);
    const char* bp = c->body_out.buf ? c->body_out.buf : "";
    size_t bl = c->body_out.len;
    HuaVal ub = hua_nothing();
    const char* no_gz = c->gz && c->ask_gz && bl > 0 ? http_unpacked(bp, bl, &c->most, http_max_of(cap) > 0, &ub) : NULL;
    if (ub.tag == HUA_BYTES) { bp = (const char*)ub.as.y->data; bl = (size_t)ub.as.y->len; }
    if (no_gz) result = HTTP_FAILED(url, no_gz);
    else result = hua_pass(make_http_response(c->status, bp, bl, http_headers_of(c->head, c->headn), c->nred ? hc_target_text(&c->t) : http_url_shown(url.as.t)));
    hc_free(c);
    return result;
}
#endif

#ifdef _WIN32
/* Windows uses WinHTTP and its own certificate store: the TLS engine is not used for http. */
void hua_http_tls_install(const HuaTlsFns* f, const HuaVal* roots) { (void)f; (void)roots; }

/* One request over WinHTTP, for `request` (and so get and post) and for the worker thread of `stream`. It follows the same rules as the
   client of Linux and macOS: redirects are followed here and not by WinHTTP, so that Authorization and Cookie stay with the
   host they were meant for, and a reply that ends early is a failure. Plain malloc/free only: a stream's worker runs it. */
enum { WHF_NONE = 0, WHF_BADURL, WHF_WIN, WHF_TEXT };

typedef struct {
    const char* method; const char* url; const char* hdrs;   /* UTF-8; hdrs: "Name: value\r\n" lines */
    const char* body; size_t blen;
    int idle_ms;                 /* the longest wait for more of the reply */
    int64_t deadline;            /* with_timeout: the end of the whole request, 0 = none */
    HttpCap most;                /* the most bytes of a reply */
    int stay;                    /* no_redirects: a redirect is an answer like any other */
    void* sink; void (*put)(void*, const char*, size_t);
    void (*on_head)(void*, const char*, size_t, long);   /* NULL, or told the header lines and the status before the body is read */
    volatile int* cancel;        /* NULL, or set by another thread to give up */
    /* result */
    int fail; DWORD werr; char why[128]; DWORD status;
    int opened, in_body;         /* how far it came */
    int ask_gz, gz;              /* we asked for gzip; the reply says it is gzip */
    char* head; size_t headn;    /* the header lines of the final reply (malloc) */
    char* at;                    /* where the redirects led (malloc), NULL when none was followed */
} WhReq;

typedef struct { int https; INTERNET_PORT port; wchar_t* host; wchar_t* path; } WhTarget;

static void* wh_alloc(size_t n) {
    void* p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
    return p;
}

static wchar_t* wh_wide(const char* s, size_t len) {
    int n = len ? MultiByteToWideChar(CP_UTF8, 0, s, (int)len, NULL, 0) : 0;
    wchar_t* w = (wchar_t*)wh_alloc(((size_t)n + 1) * sizeof(wchar_t));
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s, (int)len, w, n);
    w[n > 0 ? n : 0] = 0;
    return w;
}

static void wh_put_sb(void* sp, const char* d, size_t n) { sb_append((SB*)sp, d, n); }

static void wh_fail_win(WhReq* q, DWORD e) { q->fail = WHF_WIN; q->werr = e; }
static void wh_fail_text(WhReq* q, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(q->why, sizeof q->why, fmt, ap);
    va_end(ap);
    q->fail = WHF_TEXT;
}

/* 0 ok, -1 not a usable address */
static int wh_target(const wchar_t* url, WhTarget* t) {
    URL_COMPONENTSW uc;
    memset(&uc, 0, sizeof(uc));
    memset(t, 0, sizeof(*t));
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url, 0, 0, &uc) || !uc.lpszHostName || uc.dwHostNameLength == 0) return -1;
    size_t hn = uc.dwHostNameLength, pn = uc.lpszUrlPath ? uc.dwUrlPathLength : 0, xn = uc.lpszExtraInfo ? uc.dwExtraInfoLength : 0, o = 0;
    t->host = (wchar_t*)wh_alloc((hn + 1) * sizeof(wchar_t));
    memcpy(t->host, uc.lpszHostName, hn * sizeof(wchar_t));
    t->host[hn] = 0;
    t->path = (wchar_t*)wh_alloc((pn + xn + 2) * sizeof(wchar_t));
    for (size_t i = 0; i < xn; i++) if (uc.lpszExtraInfo[i] == L'#') xn = i;   /* what follows `#` is not for the server */
    if (pn == 0) t->path[o++] = L'/';
    if (pn) { memcpy(t->path + o, uc.lpszUrlPath, pn * sizeof(wchar_t)); o += pn; }
    if (xn) { memcpy(t->path + o, uc.lpszExtraInfo, xn * sizeof(wchar_t)); o += xn; }
    t->path[o] = 0;
    t->port = uc.nPort;
    t->https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    return 0;
}

static void wh_target_free(WhTarget* t) { free(t->host); free(t->path); t->host = t->path = NULL; }

/* The `Authorization: Basic ...` line for the `user:password@` of a URL (percent-decoded), NULL when it has none. Plain malloc. */
static wchar_t* wh_login(const char* url) {
    const char* p = strstr(url, "://");
    if (!p) return NULL;
    p += 3;
    const char* end = p + strcspn(p, "/?#");
    const char* at = NULL;
    for (const char* q = p; q < end; q++) if (*q == '@') at = q;
    if (!at) return NULL;
    size_t n = (size_t)(at - p), o = 0;
    unsigned char* u = (unsigned char*)wh_alloc(n + 1);
    for (size_t i = 0; i < n; i++) {
        if (p[i] == '%' && i + 2 < n && isxdigit((unsigned char)p[i + 1]) && isxdigit((unsigned char)p[i + 2])) {
            char h[3] = { p[i + 1], p[i + 2], 0 };
            u[o++] = (unsigned char)strtol(h, NULL, 16);
            i += 2;
        } else u[o++] = (unsigned char)p[i];
    }
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const char* head = "Authorization: Basic ";
    size_t hn = strlen(head), k = hn;
    char* line = (char*)wh_alloc(hn + (o + 2) / 3 * 4 + 1);
    memcpy(line, head, hn);
    for (size_t i = 0; i < o; i += 3) {
        uint32_t v = (uint32_t)u[i] << 16 | (uint32_t)(i + 1 < o ? u[i + 1] : 0) << 8 | (uint32_t)(i + 2 < o ? u[i + 2] : 0);
        line[k++] = T[v >> 18]; line[k++] = T[v >> 12 & 63];
        line[k++] = i + 1 < o ? T[v >> 6 & 63] : '=';
        line[k++] = i + 2 < o ? T[v & 63] : '=';
    }
    line[k] = 0;
    wchar_t* w = wh_wide(line, k);
    free(line);
    free(u);
    return w;
}

/* take the `.` and `..` steps out of a path, up to its query */
static void wh_dots(wchar_t* path) {
    wchar_t* in = path; wchar_t* out = path;
    while (*in && *in != L'?') {   /* `in` is at a slash */
        wchar_t* e = in + 1;
        while (*e && *e != L'/' && *e != L'?') e++;
        size_t n = (size_t)(e - in);
        int last = *e != L'/';
        if (n == 2 && in[1] == L'.') { if (last) *out++ = L'/'; }
        else if (n == 3 && in[1] == L'.' && in[2] == L'.') {
            while (out > path && *--out != L'/') {}
            if (last) *out++ = L'/';
        } else { memmove(out, in, n * sizeof(wchar_t)); out += n; }
        in = e;
    }
    memmove(out, in, (wcslen(in) + 1) * sizeof(wchar_t));
}

/* The byte (or bytes) that WinHTTP read as this character of a header; how many go into b */
static int wh_bytes(wchar_t c, char b[4]) {
    if (c <= 0xff) { b[0] = (char)c; return 1; }
    return WideCharToMultiByte(CP_ACP, 0, &c, 1, b, 4, NULL, NULL);
}

/* The address a Location header names, seen from `t`: 0 ok, -1 not http or https. The header holds one wchar_t for each byte that was sent. */
static int wh_location(const WhTarget* t, const wchar_t* loc, WhTarget* nt) {
    size_t ln = wcslen(loc), cap = ln * 3 + wcslen(t->host) + wcslen(t->path) + 32, o = 0;
    wchar_t* u = (wchar_t*)wh_alloc(cap * sizeof(wchar_t));
    size_t sch = 0;
    while (loc[sch] && !wcschr(L":/?#", loc[sch])) sch++;
    int rel = 0;
    if (_wcsnicmp(loc, L"http://", 7) == 0 || _wcsnicmp(loc, L"https://", 8) == 0) u[0] = 0;
    else if (loc[sch] == L':') { free(u); return -1; }
    else if (loc[0] == L'/' && loc[1] == L'/') wcscpy(u, t->https ? L"https:" : L"http:");
    else {
        int v6 = wcschr(t->host, L':') != NULL && t->host[0] != L'[';
        swprintf(u, cap, L"%ls%ls%ls%ls:%u", t->https ? L"https://" : L"http://", v6 ? L"[" : L"", t->host, v6 ? L"]" : L"", (unsigned)t->port);
        rel = 1;
    }
    o = wcslen(u);
    if (rel && loc[0] != L'/') {
        size_t keep = wcscspn(t->path, loc[0] == L'#' ? L"#" : L"?#");
        if (loc[0] != L'?' && loc[0] != L'#') while (keep > 0 && t->path[keep - 1] != L'/') keep--;
        memcpy(u + o, t->path, keep * sizeof(wchar_t));
        o += keep;
    }
    for (const wchar_t* p = loc; *p && *p != L'#'; p++) {
        char b[4]; int bn = wh_bytes(*p, b);
        for (int i = 0; i < bn; i++) {
            unsigned char ch = (unsigned char)b[i];
            if (ch > 0x20 && ch < 0x7f) u[o++] = ch;
            else { static const wchar_t H[] = L"0123456789ABCDEF"; u[o++] = L'%'; u[o++] = H[ch >> 4]; u[o++] = H[ch & 15]; }
        }
    }
    u[o] = 0;
    int r = wh_target(u, nt);
    free(u);
    if (r == 0) wh_dots(nt->path);
    return r;
}

static int wh_named(const char* line, size_t n, const char* names) {   /* is the header line one of `names` (lower case, each ended by a comma) */
    while (*names) {
        size_t k = strcspn(names, ",");
        if (n > k && line[k] == ':' && _strnicmp(line, names, k) == 0) return 1;
        names += k + 1;
    }
    return 0;
}

/* Give the request its headers, one at a time: WinHTTP refuses a whole list for one line that it does not take, and the rest would be lost. */
static int wh_headers(WhReq* q, HINTERNET r, const char* drop1, const char* drop2) {
    for (const char* p = q->hdrs; p && *p; ) {
        const char* e = strstr(p, "\r\n");
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (!wh_named(p, n, drop1) && !wh_named(p, n, drop2)) {
            const char* v = (const char*)memchr(p, ':', n);
            size_t nl = v ? (size_t)(v - p) : n, k = nl + 1;
            while (k < n && (p[k] == ' ' || p[k] == '\t')) k++;
            wchar_t* w = wh_wide(p, n);
            /* with REPLACE an empty value means "take the header away" */
            BOOL ok = WinHttpAddRequestHeaders(r, w, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD | (k < n ? WINHTTP_ADDREQ_FLAG_REPLACE : 0));
            free(w);
            if (!ok) { wh_fail_text(q, "Windows does not accept the header %.*s", (int)(nl > 60 ? 60 : nl), p); return -1; }
        }
        p += n + (e ? 2 : 0);
    }
    return 0;
}

/* a header of the reply as malloc'ed text, NULL when it is not there */
static wchar_t* wh_reply_header(HINTERNET r, DWORD which) {
    DWORD n = 0;
    if (WinHttpQueryHeaders(r, which, WINHTTP_HEADER_NAME_BY_INDEX, WINHTTP_NO_OUTPUT_BUFFER, &n, WINHTTP_NO_HEADER_INDEX)
        || GetLastError() != ERROR_INSUFFICIENT_BUFFER) return NULL;
    wchar_t* w = (wchar_t*)wh_alloc((size_t)n + sizeof(wchar_t));
    if (!WinHttpQueryHeaders(r, which, WINHTTP_HEADER_NAME_BY_INDEX, w, &n, WINHTTP_NO_HEADER_INDEX)) { free(w); return NULL; }
    w[n / sizeof(wchar_t)] = 0;
    return w;
}

/* The reply is the final one: keep its header lines as they were sent, and where it came from. */
static void wh_final(WhReq* q, HINTERNET r, const WhTarget* t, int hops) {
    wchar_t* w = wh_reply_header(r, WINHTTP_QUERY_RAW_HEADERS_CRLF);
    const wchar_t* p = w ? wcsstr(w, L"\r\n") : NULL;   /* the status line */
    q->head = (char*)wh_alloc(p ? wcslen(p) * 4 + 1 : 1);
    if (p) for (p += 2; *p; p++) q->headn += (size_t)wh_bytes(*p, q->head + q->headn);
    free(w);
    if (hops > 0) {
        size_t cap = wcslen(t->host) + wcslen(t->path) + 32;
        wchar_t* u = (wchar_t*)wh_alloc(cap * sizeof(wchar_t));
        int v6 = wcschr(t->host, L':') != NULL && t->host[0] != L'[';
        int o = swprintf(u, cap, L"%ls%ls%ls%ls", t->https ? L"https://" : L"http://", v6 ? L"[" : L"", t->host, v6 ? L"]" : L"");
        if (t->port != (t->https ? 443 : 80)) o += swprintf(u + o, cap - (size_t)o, L":%u", (unsigned)t->port);
        wcscpy(u + o, t->path);
        q->at = rt_utf8_malloc(u);
        free(u);
    }
    if (q->on_head) q->on_head(q->sink, q->head, q->headn, (long)q->status);
}

/* The body of the reply. WinHTTP reports a chunked body that is cut off or has a bad size as an error of the read, but says nothing when
   a body is shorter than its Content-Length. */
static void wh_body(WhReq* q, HINTERNET r, int no_body) {
    char buf[16384];
    uint64_t got = 0;
    q->in_body = 1;
    for (;;) {
        DWORD avail = 0, n = 0;
        if (q->cancel && *q->cancel) return;
        if (q->deadline && rt_mono_ms() >= q->deadline) { wh_fail_win(q, ERROR_WINHTTP_TIMEOUT); return; }
        BOOL ok = WinHttpQueryDataAvailable(r, &avail);
        if (ok && avail > 0) ok = WinHttpReadData(r, buf, avail < sizeof buf ? avail : (DWORD)sizeof buf, &n);
        if (!ok) {
            DWORD e = GetLastError();
            wchar_t* te = wh_reply_header(r, WINHTTP_QUERY_TRANSFER_ENCODING);
            if (e == ERROR_WINHTTP_TIMEOUT || e == ERROR_WINHTTP_SECURE_FAILURE) wh_fail_win(q, e);
            else if (e == ERROR_WINHTTP_INVALID_SERVER_RESPONSE && te) wh_fail_text(q, "the chunked reply was cut off or has a bad chunk size");
            else wh_fail_text(q, "the connection failed before the whole reply arrived (Windows error %lu)", (unsigned long)e);
            free(te);
            return;
        }
        if (n == 0) break;
        if (q->most.most && n > q->most.most - got) {   /* a stream still gives what is under the limit */
            if (q->most.most > got) q->put(q->sink, buf, (size_t)(q->most.most - got));
            wh_fail_text(q, "%s", q->most.why);
            return;
        }
        got += n;
        q->put(q->sink, buf, n);
    }
    if (no_body) return;
    wchar_t* te = wh_reply_header(r, WINHTTP_QUERY_TRANSFER_ENCODING);
    wchar_t* cl = te ? NULL : wh_reply_header(r, WINHTTP_QUERY_CONTENT_LENGTH);
    if (cl) {
        uint64_t want = 0;
        const wchar_t* p = cl;
        while (*p >= L'0' && *p <= L'9' && want < ((uint64_t)1 << 50)) want = want * 10 + (uint64_t)(*p++ - L'0');
        if (got < want) wh_fail_text(q, "transfer closed with %llu bytes remaining to read", (unsigned long long)(want - got));
    }
    free(te); free(cl);
}

static void wh_exchange(WhReq* q) {
    WhTarget t;
    wchar_t* wurl = wh_wide(q->url, strlen(q->url));
    int bad = wh_target(wurl, &t);
    free(wurl);
    if (bad) { q->fail = WHF_BADURL; return; }
    const char* method = q->method;
    size_t blen = q->blen;
    const char* drop_host = "";   /* what no longer goes along after a redirect to another host */
    const char* drop_body = "";   /* and after a redirect that turned the request into a GET */
    wchar_t* login = wh_login(q->url);   /* from the URL; an Authorization header of the caller wins */
    for (const char* h = q->hdrs; login && h && *h; ) {
        const char* e = strstr(h, "\r\n");
        size_t n = e ? (size_t)(e - h) : strlen(h);
        if (wh_named(h, n, "authorization,")) { free(login); login = NULL; }
        h += n + (e ? 2 : 0);
    }
    HINTERNET s = WinHttpOpen(L"Hooah/3.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) wh_fail_win(q, GetLastError());
    for (int hop = 0; q->fail == WHF_NONE && !(q->cancel && *q->cancel); hop++) {
        wchar_t* wm = wh_wide(method, strlen(method));
        HINTERNET c = WinHttpConnect(s, t.host, t.port, 0);
        HINTERNET r = c ? WinHttpOpenRequest(c, wm, t.path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, t.https ? WINHTTP_FLAG_SECURE : 0) : NULL;
        DWORD off = WINHTTP_DISABLE_REDIRECTS, sl = sizeof(q->status);
        wchar_t* loc = NULL;
        int again = 0;
        q->opened = r != NULL;
        if (!r || !WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof off)) { wh_fail_win(q, GetLastError()); goto next; }
        {
            int t_conn = 10000, t_send = 15000, t_recv = q->idle_ms;
            if (q->deadline) {
                int64_t left = q->deadline - rt_mono_ms();
                if (left <= 0) { wh_fail_win(q, ERROR_WINHTTP_TIMEOUT); goto next; }
                if (left < t_conn) t_conn = (int)left;
                if (left < t_send) t_send = (int)left;
                if (left < t_recv) t_recv = (int)left;
            }
            WinHttpSetTimeouts(r, t_conn, t_conn, t_send, t_recv);
        }
        if (wh_headers(q, r, drop_host, drop_body) != 0) goto next;
        if (login && !WinHttpAddRequestHeaders(r, login, (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD)) { wh_fail_win(q, GetLastError()); goto next; }
        if (q->ask_gz && !WinHttpAddRequestHeaders(r, L"Accept-Encoding: gzip", (DWORD)-1, WINHTTP_ADDREQ_FLAG_ADD)) { wh_fail_win(q, GetLastError()); goto next; }
        if (!WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, blen ? (LPVOID)q->body : WINHTTP_NO_REQUEST_DATA, (DWORD)blen, (DWORD)blen, 0)
            || !WinHttpReceiveResponse(r, NULL)) { wh_fail_win(q, GetLastError()); goto next; }
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &q->status, &sl, WINHTTP_NO_HEADER_INDEX);
        DWORD st = q->status;
        if (!q->stay && http_sends_on((int64_t)st)) loc = wh_reply_header(r, WINHTTP_QUERY_LOCATION);
        if (loc && loc[0]) {
            WhTarget nt;
            if (hop >= HTTP_MAX_REDIRECTS) { wh_fail_text(q, "too many redirects (more than %d)", HTTP_MAX_REDIRECTS); goto next; }
            if (wh_location(&t, loc, &nt) != 0) { wh_fail_text(q, "the redirect goes to an address that is not http or https"); goto next; }
            if (t.https && !nt.https) { wh_target_free(&nt); wh_fail_text(q, "the redirect goes from https to http"); goto next; }
            int other = nt.https != t.https || nt.port != t.port || _wcsicmp(nt.host, t.host) != 0;
            if (other) { drop_host = "authorization,cookie,proxy-authorization,"; free(login); login = NULL; }
            if (st == 303 || ((st == 301 || st == 302) && strcmp(method, "POST") == 0)) {
                if (strcmp(method, "HEAD") != 0) method = "GET";
                blen = 0;
                drop_body = "content-type,content-length,";
            }
            wh_target_free(&t);
            t = nt;
            again = 1;
        } else {
            wchar_t* ce = q->ask_gz ? wh_reply_header(r, WINHTTP_QUERY_CONTENT_ENCODING) : NULL;
            q->gz = ce && (_wcsicmp(ce, L"gzip") == 0 || _wcsicmp(ce, L"x-gzip") == 0);
            free(ce);
            wh_final(q, r, &t, hop);
            wh_body(q, r, strcmp(method, "HEAD") == 0 || st == 204 || st == 304);
        }
    next:
        free(loc);
        free(wm);
        if (r) WinHttpCloseHandle(r);
        if (c) WinHttpCloseHandle(c);
        if (!again) break;
    }
    if (s) WinHttpCloseHandle(s);
    free(login);
    wh_target_free(&t);
}
#endif

/* A client made from another one (with_timeout and the like): every setting of `cap`, and on a fake the very same routes, statuses and headers. */
static HuaVal http_client_like(HuaVal cap) {
    HuaVal v = make_cap(CAP_HTTP);
    if (cap.tag != HUA_CAP) return v;
    HuaCap* c = cap.as.cap;
    v.as.cap->fake_http = keep_cap_box(c->fake_http);
    v.as.cap->fake_codes = keep_cap_box(c->fake_codes);
    v.as.cap->fake_headers = keep_cap_box(c->fake_headers);
    v.as.cap->http_timeout_ms = c->http_timeout_ms;
    v.as.cap->http_max_bytes = c->http_max_bytes;
    v.as.cap->http_no_redirects = c->http_no_redirects;
    return v;
}

/* client.with_timeout(ms): the same client, but a whole request (redirects and all) may take at most ms; 0 or less = no limit. */
HuaVal hua_http_with_timeout(HuaVal cap, HuaVal ms) {
    HuaVal v = http_client_like(cap);
    v.as.cap->http_timeout_ms = (ms.tag == HUA_INT && ms.as.i > 0) ? ms.as.i : 0;
    return v;
}

/* client.no_redirects(): a 3xx reply is given back as it is and nothing else is contacted. */
HuaVal hua_http_no_redirects(HuaVal cap) {
    HuaVal v = http_client_like(cap);
    v.as.cap->http_no_redirects = true;
    return v;
}

/* client.with_max_bytes(n): a reply with a longer body (packed or unpacked) fails; 0 = the default again. */
HuaVal hua_http_with_max_bytes(HuaVal cap, HuaVal n) {
    if (n.tag == HUA_INT && n.as.i < 0) hua_fault("R814", "http: with_max_bytes needs 0 or more");
    HuaVal v = http_client_like(cap);
    v.as.cap->http_max_bytes = n.tag == HUA_INT ? n.as.i : 0;
    return v;
}

/* http.fake route lookup. A route whose value is a list gives its answers one per request, in order (the list shrinks); once they are
   all used the route answers "no fake answers left". Returns 0 no route, 1 answer in *out, 2 the list is used up. */
static int http_fake_take(HuaVal cap, HuaVal url, HuaVal* out) {
    HuaVal* routes = cap.as.cap->fake_http;
    HuaVal opt = hua_map_get(*routes, url);
    if (!opt.as.opt.has) return 0;
    HuaVal fv = *opt.as.opt.inner;
    if (fv.tag != HUA_LIST) { *out = fv; return 1; }
    if (!fv.as.l || fv.as.l->len == 0) return 2;
    HuaVal first = fv.as.l->items[0];
    HuaVal rest = hua_list_new();
    for (int64_t i = 1; i < fv.as.l->len; i++) hua_list_add(&rest, fv.as.l->items[i]);
    *out = hua_clone(first);
    hua_map_set(routes, url, rest);
    return 1;
}

/* What a fake answers to one request, its redirects followed as the real client does. fail: 0 answered, 1 http.Unreachable, 2 http.Failed. */
typedef struct { int fail; HuaVal why; HuaVal body; int64_t status; HuaVal headers; HuaVal url; } HttpFaked;

static HttpFaked http_fake_run(HuaVal cap, HuaVal url) {
    HttpFaked r = { 0, hua_nothing(), hua_nothing(), 0, hua_nothing(), http_url_shown(url.tag == HUA_TEXT ? url.as.t : "") };
    HcTarget t = {0};
    HuaVal at = url;   /* the route asked */
    for (int hop = 0; ; hop++) {
        int ft = http_fake_take(cap, at, &r.body);
        if (ft != 1) {
            r.fail = 1;
            r.why = hua_text(ft == 2 ? "no fake answers left" : hop == 0 ? "no fake route matched" : "no fake route matched the redirect to ");
            if (ft == 0 && hop > 0) r.why = hua_add(r.why, r.url);
            break;
        }
        r.status = http_fake_status(cap, at);
        r.headers = http_fake_headers(cap, at);
        HuaVal o = http_follows(cap) && http_sends_on(r.status) ? hua_map_get(r.headers, hua_text("location")) : hua_absent();
        const char* loc = o.as.opt.has ? o.as.opt.inner->as.l->items[0].as.t : "";
        if (!loc[0]) break;
        const char* no = NULL;
        HcTarget nt;
        if (hop >= HTTP_MAX_REDIRECTS) { r.fail = 2; r.why = hua_text("too many redirects (more than 10)"); break; }
        if (hop == 0 && hc_parse_url(url.as.t, &t) != 0) no = "the redirect comes from an address that is not http or https";
        if (!no) no = hc_location(&t, loc, &nt);
        if (no) { r.fail = 2; r.why = hua_text(no); break; }
        hc_target_free(&t);
        t = nt;
        at = r.url = hc_target_text(&t);
        if (!hua_map_contains(*cap.as.cap->fake_http, at)) {   /* the route may be written as the Location is, or without a last `/` */
            HuaVal as_sent = http_url_shown(loc);
            HuaVal bare = hua_text_n(at.as.t, strlen(at.as.t) - 1);
            if (hua_map_contains(*cap.as.cap->fake_http, as_sent)) at = as_sent;
            else if (strcmp(t.path, "/") == 0 && hua_map_contains(*cap.as.cap->fake_http, bare)) at = bare;
        }
    }
    hc_target_free(&t);
    if (!r.fail && r.body.tag != HUA_BYTES) r.body = hua_to_text(r.body);
    return r;
}

#ifdef _WIN32
/* A limited request runs on its own thread, so that a server sending a byte at a time cannot hold the program past the limit.
   Whoever lets go last (the caller or the thread) frees the job. */
typedef struct {
    WhReq q;
    volatile LONG refs;
    volatile int cancel;
    char* out; size_t len, size;
} WhJob;

static char* wh_copy(const char* s, size_t n) {
    char* p = (char*)wh_alloc(n + 1);
    if (n) memcpy(p, s, n);
    p[n] = 0;
    return p;
}

static void wh_job_put(void* sp, const char* d, size_t n) {
    WhJob* j = (WhJob*)sp;
    if (j->len + n + 1 > j->size) {
        size_t ns = j->size ? j->size * 2 : 4096;
        while (ns < j->len + n + 1) ns *= 2;
        char* nb = (char*)realloc(j->out, ns);
        if (!nb) { fprintf(stderr, "fault[R809]: out of memory\n"); exit(1); }
        j->out = nb; j->size = ns;
    }
    memcpy(j->out + j->len, d, n);
    j->len += n;
    j->out[j->len] = 0;
}

static void wh_job_drop(WhJob* j) {
    if (InterlockedDecrement(&j->refs) != 0) return;
    free(j->q.head); free(j->q.at);
    free((void*)j->q.method); free((void*)j->q.url); free((void*)j->q.hdrs); free((void*)j->q.body);
    free(j->out);
    free(j);
}

static DWORD WINAPI wh_job_run(LPVOID arg) {
    WhJob* j = (WhJob*)arg;
    wh_exchange(&j->q);
    wh_job_drop(j);
    return 0;
}

/* NULL: no thread. Otherwise the caller drops the job; *late says the limit ran out. */
static WhJob* wh_limited(const WhReq* q, int64_t limit, int* late) {
    WhJob* j = (WhJob*)wh_alloc(sizeof *j);
    memset(j, 0, sizeof *j);
    j->q = *q;
    j->q.method = wh_copy(q->method, strlen(q->method));
    j->q.url = wh_copy(q->url, strlen(q->url));
    j->q.hdrs = wh_copy(q->hdrs, strlen(q->hdrs));
    j->q.body = wh_copy(q->body, q->blen);
    j->q.sink = j; j->q.put = wh_job_put; j->q.cancel = &j->cancel;
    j->q.deadline = http_deadline(limit);
    j->refs = 2;
    HANDLE th = CreateThread(NULL, 0, wh_job_run, j, 0, NULL);
    if (!th) { j->refs = 1; wh_job_drop(j); return NULL; }
    *late = WaitForSingleObject(th, limit > 0x7FFFFFFF ? 0x7FFFFFFF : (DWORD)limit) != WAIT_OBJECT_0;
    if (*late) j->cancel = 1;
    CloseHandle(th);
    return j;
}
#endif

HuaVal hua_http_request(HuaVal cap, HuaVal method, HuaVal url, HuaVal body, HuaVal headers) {
    const char* bptr; size_t blen;
    http_body_of(body, &bptr, &blen);
    if (cap.tag == HUA_CAP && cap.as.cap->fake_http) {
        HttpFaked f = http_fake_run(cap, url);
        if (f.fail == 1) return HTTP_UNREACHABLE(url, f.why.as.t);
        if (f.fail == 2) return HTTP_FAILED(url, f.why.as.t);
        const char* fp; size_t fl;
        http_body_of(f.body, &fp, &fl);
        HttpCap most = http_cap_of(http_max_of(cap), false);
        if (fl > most.most) return HTTP_FAILED(url, most.why);
        return hua_pass(make_http_response(f.status, fp, fl, f.headers, f.url));
    }
    /* WinHTTP implementation (binary bodies and error mapping to http.Error). */
    const char* mstr = (method.tag == HUA_TEXT && method.as.t && method.as.t[0]) ? method.as.t : "GET";
    const char* ustr = (url.tag == HUA_TEXT && url.as.t) ? url.as.t : "";
    if (!ustr[0] || (strncmp(ustr, "http://", 7) != 0 && strncmp(ustr, "https://", 8) != 0)) return HTTP_BAD_URL(url);
#ifdef _WIN32
    SB hb = {0};
    const char* no = http_refused(mstr, headers, &hb);
    if (no) { xfree(hb.buf); return HTTP_FAILED(url, no); }
    SB resp = {0};
    WhReq q = {0};
    q.method = mstr; q.url = ustr; q.hdrs = hb.buf ? hb.buf : ""; q.body = bptr; q.blen = blen;
    q.idle_ms = 30000; q.most = http_cap_of(http_max_of(cap), false); q.stay = !http_follows(cap); q.sink = &resp; q.put = wh_put_sb;
    q.ask_gz = 1;
    for (const char* h = q.hdrs; *h; ) {
        const char* e = strstr(h, "\r\n");
        size_t n = e ? (size_t)(e - h) : strlen(h);
        if (wh_named(h, n, "accept-encoding,")) q.ask_gz = 0;   /* the caller asked: the bytes come back as sent */
        h += n + (e ? 2 : 0);
    }
    WhJob* job = NULL;
    int64_t limit = http_limit_of(cap);
    if (limit > 0) {
        int late = 0;
        job = wh_limited(&q, limit, &late);
        if (!job) { xfree(hb.buf); return HTTP_FAILED(url, "cannot start a thread for the request"); }
        if (late) { wh_job_drop(job); xfree(hb.buf); return HTTP_TIMED_OUT(url); }
        q = job->q;
    } else wh_exchange(&q);
    xfree(hb.buf);
    const char* rb = job ? job->out : resp.buf;
    size_t rn = job ? job->len : resp.len;
    HuaVal res;
    HuaVal ub = hua_nothing();
    const char* no_gz = q.fail == WHF_NONE && q.gz && rn > 0 ? http_unpacked(rb, rn, &q.most, http_max_of(cap) > 0, &ub) : NULL;
    if (ub.tag == HUA_BYTES) { rb = (const char*)ub.as.y->data; rn = (size_t)ub.as.y->len; }
    if (no_gz) res = HTTP_FAILED(url, no_gz);
    else if (q.fail == WHF_NONE) res = hua_pass(make_http_response((int64_t)q.status, rb ? rb : "", rn, http_headers_of(q.head, q.headn), q.at ? hua_text(q.at) : http_url_shown(ustr)));
    else if (q.fail == WHF_BADURL) res = HTTP_BAD_URL(url);
    else if (q.fail == WHF_TEXT) res = HTTP_FAILED(url, q.why);
    else res = http_win_error(url, q.werr);
    if (job) wh_job_drop(job);
    else { free(q.head); free(q.at); }
    xfree(resp.buf);
    return res;
#else
    return http_native_request(cap, mstr, url, bptr, blen, headers);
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
   non-blocking client (elsewhere) and returns at once with a small whole number to hold on to.
   client.read(id) hands back whatever has arrived since the last read; client.state(id) says
   "running", "done:<status>" or "failed:<why>"; client.status(id) and client.header(id, name) answer once the head of the final reply
   is here; client.close(id) lets go. The window loop never waits.
   The worker thread uses plain malloc/free only: the runtime's own allocator is not thread-safe. */

#define RT_STREAMS 8

typedef struct {
    volatile int used;
    volatile int state;        /* 0 running, 1 done, 2 failed */
    volatile int cancel;
    volatile int orphan;       /* closed while still running: the worker cleans up */
    int64_t seq;               /* grows with each stream opened (see rt_handles_close_new) */
    long status;
    int64_t deadline;          /* with_timeout: the end of the whole stream, 0 = none */
    HttpCap most;              /* with_max_bytes */
    int stay;                  /* no_redirects */
    char* buf;                 /* data that has arrived and not been read yet */
    size_t len, cap;
    char err[1024];
    char* head; size_t headn;  /* the header lines of the final reply (malloc), NULL until they are here; `status` is set with them */
    char* method; char* url; char* body; char* hdrs;
#ifdef _WIN32
    HANDLE th;
#else
    void* hc;                  /* the HttpC client of this stream (see the http client above) */
#endif
} RtStream;

static RtStream g_streams[RT_STREAMS];
static int64_t g_stream_seq = 0;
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
#ifndef _WIN32
    if (s->hc) { hc_free((HttpC*)s->hc); s->hc = NULL; }
#endif
    free(s->buf); free(s->method); free(s->url); free(s->body); free(s->hdrs); free(s->head);
    s->buf = s->head = NULL; s->method = s->url = s->body = s->hdrs = NULL;
    s->len = s->cap = 0;
    s->used = 0;
}

#ifdef _WIN32
static void rt_stream_finish(RtStream* s, int state, const char* why) {
    EnterCriticalSection(RT_CS(s));
    if (why) { strncpy(s->err, why, sizeof(s->err) - 1); s->err[sizeof(s->err) - 1] = '\0'; }
    s->state = state;
    if (s->orphan) rt_stream_free(s);
    LeaveCriticalSection(RT_CS(s));
}

static void rt_stream_put_locked(void* sp, const char* d, size_t n) {
    RtStream* s = (RtStream*)sp;
    EnterCriticalSection(RT_CS(s));
    if (!s->orphan) rt_stream_put(s, d, n);
    LeaveCriticalSection(RT_CS(s));
}

static void rt_stream_head_locked(void* sp, const char* h, size_t n, long status) {
    RtStream* s = (RtStream*)sp;
    char* own = (char*)wh_alloc(n);
    memcpy(own, h, n);
    EnterCriticalSection(RT_CS(s));
    s->head = own; s->headn = n; s->status = status;
    LeaveCriticalSection(RT_CS(s));
}

static DWORD WINAPI rt_stream_worker(LPVOID arg) {
    RtStream* s = (RtStream*)arg;
    WhReq q = {0};
    q.method = s->method; q.url = s->url; q.hdrs = s->hdrs; q.body = s->body; q.blen = strlen(s->body);
    q.idle_ms = 600000;   /* a reply can take minutes to be written: wait up to 10 minutes between chunks */
    q.sink = s; q.put = rt_stream_put_locked; q.on_head = rt_stream_head_locked; q.most = s->most; q.stay = s->stay; q.cancel = &s->cancel;
    q.deadline = s->deadline;
    wh_exchange(&q);
    free(q.head); free(q.at);
    if (q.fail == WHF_NONE) rt_stream_finish(s, 1, NULL);
    else rt_stream_finish(s, 2, q.fail == WHF_BADURL ? "invalid url" : q.fail == WHF_TEXT ? q.why
        : (q.in_body || q.deadline) && q.werr == 12002 ? "timed out" : q.opened ? "request failed" : "connection failed");
    return 0;
}
#else
/* Elsewhere the client of http_native_request is pumped a little each time the loop asks: it never waits (the sockets are
   non-blocking), so the program's own loop keeps running. */
static void hc_sink_put(void* sp, const char* d, size_t n) { rt_stream_put((RtStream*)sp, d, n); }
static void hc_sink_reset(void* sp) { RtStream* r = (RtStream*)sp; r->len = 0; if (r->buf) r->buf[0] = '\0'; }

static void rt_stream_pump(RtStream* s) {
    if (s->state != 0 || !s->hc) return;
    HttpC* c = (HttpC*)s->hc;
    int w = hc_pump(c);
    if (c->head) { s->head = c->head; s->headn = c->headn; s->status = c->status; c->head = NULL; }
    if (w >= 0) return;
    if (c->failed) { snprintf(s->err, sizeof(s->err), "%s", c->ewhy); s->state = 2; }
    else { hc_finish_conn(c); s->state = 1; }
    hc_free(c);
    s->hc = NULL;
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
    s->seq = ++g_stream_seq;
    s->most = http_cap_of(http_max_of(cap), true);
    s->stay = !http_follows(cap);
#ifdef _WIN32
    if (!g_stream_cs_ready[slot]) { InitializeCriticalSection(&g_stream_cs[slot]); g_stream_cs_ready[slot] = 1; }
#endif
    if (cap.tag == HUA_CAP && cap.as.cap->fake_http) {
        HttpFaked f = http_fake_run(cap, url);
        s->used = 1;
        s->state = f.fail ? 2 : 1;
        if (f.fail) snprintf(s->err, sizeof(s->err), "%s", f.why.as.t);
        else {
            const char* fp; size_t fl;
            http_body_of(f.body, &fp, &fl);
            if (s->most.most && fl > s->most.most) { fl = (size_t)s->most.most; s->state = 2; snprintf(s->err, sizeof(s->err), "%s", s->most.why); }
            if (fl) rt_stream_put(s, fp, fl);
            SB h = {0};   /* the header lines again, as a real reply has them */
            HuaVal names = hua_map_keys(f.headers);
            for (int64_t i = 0; i < names.as.l->len; i++) {
                HuaVal vals = hua_map_at(f.headers, names.as.l->items[i]);
                for (int64_t k = 0; k < vals.as.l->len; k++) { sb_str(&h, names.as.l->items[i].as.t); sb_str(&h, ": "); sb_str(&h, vals.as.l->items[k].as.t); sb_str(&h, "\r\n"); }
            }
            s->head = rt_dup(h.buf);
            s->headn = h.len;
            xfree(h.buf);
            s->status = (long)f.status;
        }
        return hua_int(slot + 1);
    }
    if (strncmp(ustr, "http://", 7) != 0 && strncmp(ustr, "https://", 8) != 0) return hua_int(0);
    SB hb = {0};
    const char* no = http_refused(mstr, headers, &hb);
    s->used = 1;
    if (no) {
        snprintf(s->err, sizeof(s->err), "%s", no);
        s->state = 2;
        xfree(hb.buf);
        return hua_int(slot + 1);
    }
#ifdef _WIN32
    s->method = rt_dup(mstr);
    s->url = rt_dup(ustr);
    s->body = rt_dup(bstr);
    s->hdrs = rt_dup(hb.buf);
    xfree(hb.buf);
    s->deadline = http_deadline(http_limit_of(cap));
    s->th = CreateThread(NULL, 0, rt_stream_worker, s, 0, NULL);
    if (!s->th) { rt_stream_free(s); return hua_int(0); }
    CloseHandle(s->th);
    s->th = NULL;
#else
    {
        HttpC* c = hc_new(mstr, ustr, bstr, strlen(bstr), hb.buf, 1, s, hc_sink_put, hc_sink_reset);
        if (!c) { snprintf(s->err, sizeof(s->err), "the url is not valid"); s->state = 2; }
        else { c->all_deadline = http_deadline(http_limit_of(cap)); c->most = s->most; c->stay = s->stay; s->hc = c; }
        xfree(hb.buf);
    }
#endif
    return hua_int(slot + 1);
}

static RtStream* rt_stream_get(HuaVal id) {
    if (id.tag != HUA_INT || id.as.i < 1 || id.as.i > RT_STREAMS) return NULL;
    RtStream* s = &g_streams[id.as.i - 1];
    return s->used && !s->orphan ? s : NULL;   /* a closed one may still wait for its thread */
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
    size_t hold = 0;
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
    char out[sizeof(s->err) + 8];
    if (s->state == 0) return hua_text("running");
    if (s->state == 1) { snprintf(out, sizeof(out), "done:%ld", s->status); return hua_text(out); }
    snprintf(out, sizeof(out), "failed:%s", s->err);
    return hua_text(out);
}

/* client.status(id): Absent until the head of the final reply is here */
HuaVal hua_http_status(HuaVal cap, HuaVal id) {
    (void)cap;
    RtStream* s = rt_stream_get(id);
    if (!s) return hua_absent();
#ifdef _WIN32
    EnterCriticalSection(RT_CS(s));
#else
    rt_stream_pump(s);
#endif
    bool here = s->head != NULL;
    long st = s->status;
#ifdef _WIN32
    LeaveCriticalSection(RT_CS(s));
#endif
    return here ? hua_hold(hua_int(st)) : hua_absent();
}

/* client.header(id, name): the same lookup as resp.header, on a stream. The head does not change once it is here. */
HuaVal hua_http_header(HuaVal cap, HuaVal id, HuaVal name) {
    if (!hua_http_status(cap, id).as.opt.has) return hua_absent();
    RtStream* s = rt_stream_get(id);
    return http_header_find(http_headers_of(s->head, s->headn), name);
}

static void rt_stream_close(RtStream* s) {
#ifdef _WIN32
    EnterCriticalSection(RT_CS(s));
    if (s->state != 0) rt_stream_free(s);
    else { s->cancel = 1; s->orphan = 1; }
    LeaveCriticalSection(RT_CS(s));
#else
    rt_stream_free(s);
#endif
}

HuaVal hua_http_close(HuaVal cap, HuaVal id) {
    (void)cap;
    RtStream* s = rt_stream_get(id);
    if (s) rt_stream_close(s);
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
    int64_t seq;               /* grows with each job started (see rt_handles_close_new) */
    int fake;
    int state;                 /* 0 running, 1 done, 2 failed */
    char err[200];
    char* out; size_t out_len, out_cap;   /* text not yet read */
    FILE* in; FILE* outf;
    char* dst; char* part; int own_part;   /* own_part: this job created the .part file, so only it may remove it */
    int64_t total, done; int mark;
    char** chunks; int nchunks, next_chunk;
} RtJob;

static RtJob g_jobs[RT_JOBS];
static int64_t g_job_seq = 0;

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

static FILE* job_fopen(const char* path, const char* mode) { return rt_fopen(path, mode); }

/* create a file that must not exist yet (never through a link, never over something else); NULL with errno EEXIST if taken */
static FILE* job_fopen_new(const char* path, int mode) {
#ifdef _WIN32
    wchar_t* w = path_wide(path);
    FILE* f = _wfopen(w, L"wbx");
    xfree(w);
    return f;
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, (mode_t)mode);
    if (fd < 0) return NULL;
    FILE* f = fdopen(fd, "wb");
    if (!f) { close(fd); (void)unlink(path); }
    return f;
#endif
}

static void job_close_files(RtJob* j) {
    if (j->in) { fclose(j->in); j->in = NULL; }
    if (j->outf) { fclose(j->outf); j->outf = NULL; }
}

static void job_fail(RtJob* j, const char* why) {
    job_close_files(j);
    if (j->part && j->own_part) { (void)remove(j->part); j->own_part = 0; }
    j->state = 2;
    snprintf(j->err, sizeof(j->err), "%s", why);
}

static void job_release(RtJob* j) {
    job_close_files(j);
    if (j->state == 0 && j->part && j->own_part) (void)remove(j->part);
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
            g_jobs[i].seq = ++g_job_seq;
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
        free(j->part); j->part = NULL; j->own_part = 0;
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
    size_t pl = strlen(d) + 32;
    j->part = (char*)malloc(pl);
    if (!j->part) { job_fail(j, "out of memory"); return job_id_of(j, slot); }
    snprintf(j->part, pl, "%s.part", d);
    if (!fs_path_exists(s)) { free(j->part); j->part = NULL; job_fail(j, "source not found"); return job_id_of(j, slot); }
    if (fs_dir_exists(s)) { free(j->part); j->part = NULL; job_fail(j, "copy needs a file, not a folder"); return job_id_of(j, slot); }
    if (fs_path_exists(d)) { free(j->part); j->part = NULL; job_fail(j, "the destination already exists"); return job_id_of(j, slot); }
    j->in = job_fopen(s, "rb");
    if (!j->in) { free(j->part); j->part = NULL; job_fail(j, "cannot read the source"); return job_id_of(j, slot); }
    /* dst.part if it is free, else dst.<random>.part: always created exclusively, so a file that was already there is never touched */
    j->outf = job_fopen_new(j->part, copy_mode(j->in));
    for (int attempt = 0; !j->outf && errno == EEXIST && attempt < 50; attempt++) {
        uint32_t r = 0;
        if (!os_random_bytes(&r, sizeof r)) r = (uint32_t)(attempt * 2654435761u) ^ (uint32_t)time(NULL);
        snprintf(j->part, pl, "%s.%08x.part", d, (unsigned)r);
        j->outf = job_fopen_new(j->part, copy_mode(j->in));
    }
    if (!j->outf) { free(j->part); j->part = NULL; job_fail(j, "cannot create the destination (is the folder there?)"); return job_id_of(j, slot); }
    j->own_part = j->outf ? 1 : 0;   /* only a file this job really created may be removed by it */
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
static bool dlg_fake_unavailable(HuaVal cap) {
    return hua_map_get(*cap.as.cap->fake_dialogs, hua_text("unavailable")).as.opt.has;
}

static HuaVal dlg_fake_next(HuaVal cap, const char* key, int kind) {
    if (dlg_fake_unavailable(cap)) return hua_absent();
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
    ofn.hwndOwner = ui_active_window();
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


#ifndef _WIN32
/* ---- Linux and macOS: the dialogs come from a helper program, started WITHOUT a shell (argument by argument), so a
   title or a name with quotes or spaces is never re-read. Linux: zenity, else kdialog (only when DISPLAY or
   WAYLAND_DISPLAY says there is a screen); macOS: osascript (AppleScript choose file / choose folder / choose file
   name, the texts handed over as script arguments, never pasted into the script). No helper = "unavailable": every
   call answers cancelled and d.available() says false. A helper that exits non-zero or prints nothing = cancelled. */
enum { DLG_NONE = 0, DLG_ZENITY, DLG_KDIALOG, DLG_OSA };

static bool dlg_have(const char* name) {
    const char* path = getenv("PATH");
    if (!path || !*path) return false;
    size_t nl = strlen(name);
    const char* p = path;
    for (;;) {
        const char* e = strchr(p, ':');
        size_t dl = e ? (size_t)(e - p) : strlen(p);
        char* cand = (char*)xmalloc(dl + nl + 3);
        if (dl == 0) { memcpy(cand, "./", 2); memcpy(cand + 2, name, nl + 1); }
        else { memcpy(cand, p, dl); cand[dl] = '/'; memcpy(cand + dl + 1, name, nl + 1); }
        bool ok = access(cand, X_OK) == 0;
        xfree(cand);
        if (ok) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

static int dlg_backend(void) {
#ifdef __APPLE__
    return dlg_have("osascript") ? DLG_OSA : DLG_NONE;
#else
    const char* d = getenv("DISPLAY");
    const char* w = getenv("WAYLAND_DISPLAY");
    if ((!d || !*d) && (!w || !*w)) return DLG_NONE;
    if (dlg_have("zenity")) return DLG_ZENITY;
    if (dlg_have("kdialog")) return DLG_KDIALOG;
    return DLG_NONE;
#endif
}

#define DLG_MAXARGS 96
typedef struct { char* v[DLG_MAXARGS + 1]; int n; } DlgArgs;
static void da_add(DlgArgs* a, const char* s) {
    if (a->n >= DLG_MAXARGS) return;
    a->v[a->n++] = xstrdup(s ? s : "");
    a->v[a->n] = NULL;
}
static void da_addf(DlgArgs* a, const char* pre, const char* s) {
    size_t n = strlen(pre) + strlen(s ? s : "") + 1;
    char* t = (char*)xmalloc(n);
    snprintf(t, n, "%s%s", pre, s ? s : "");
    da_add(a, t);
    xfree(t);
}
static void da_free(DlgArgs* a) { for (int i = 0; i < a->n; i++) xfree(a->v[i]); a->n = 0; a->v[0] = NULL; }

/* the extensions of a Hooah list, reduced to letters, digits, '_', '+' and '-' (nothing that could change a filter) */
static int dlg_exts(HuaVal exts, char out[][24], int max) {
    int n = 0;
    if (exts.tag != HUA_LIST) return 0;
    for (int64_t i = 0; i < exts.as.l->len && n < max; i++) {
        HuaVal e = exts.as.l->items[i];
        if (e.tag != HUA_TEXT || !e.as.t) continue;
        const char* t = e.as.t;
        while (*t == '.' || *t == '*') t++;
        int k = 0;
        for (; *t && k < 20; t++) {
            if (hua_isalnum_a((unsigned char)*t) || *t == '_' || *t == '+' || *t == '-') out[n][k++] = *t;
        }
        out[n][k] = 0;
        if (k > 0) n++;
    }
    return n;
}

/* "*.png *.PNG *.jpg *.JPG" and "png, jpg": globs are case sensitive in zenity and kdialog */
static void dlg_globs(char (*ex)[24], int n, SB* globs, SB* names) {
    for (int i = 0; i < n; i++) {
        char up[24];
        size_t k = strlen(ex[i]);
        for (size_t j = 0; j <= k; j++) up[j] = (char)hua_toupper_a((unsigned char)ex[i][j]);
        if (i > 0) { sb_append(globs, " ", 1); sb_append(names, ", ", 2); }
        sb_append(globs, "*.", 2); sb_append(globs, ex[i], k);
        if (strcmp(up, ex[i]) != 0) { sb_append(globs, " *.", 3); sb_append(globs, up, k); }
        sb_append(names, ex[i], k);
    }
}

static void dlg_sb_str(SB* sb, const char* s) { if (s) sb_append(sb, s, strlen(s)); }

/* Run argv (no shell), keep its standard output, drop its error output. Returns the exit code, -1 when it could not
   start or was killed. */
static int dlg_spawn(char* const argv[], SB* out) {
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(pfd[0]); close(pfd[1]); return -1; }
    if (pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 2); if (nul > 2) close(nul); }
        dup2(pfd[1], 1);
        close(pfd[0]); close(pfd[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    char buf[4096];
    for (;;) {
        ssize_t r = read(pfd[0], buf, sizeof(buf));
        if (r > 0) sb_append(out, buf, (size_t)r);
        else if (r < 0 && errno == EINTR) continue;
        else break;
    }
    close(pfd[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static const char* DLG_OSA_FILE_ONE =
    "on run argv\n set t to item 1 of argv\n set ex to {}\n repeat with i from 3 to (count of argv)\n set end of ex to item i of argv\n end repeat\n"
    " if (count of ex) is 0 then\n return POSIX path of (choose file with prompt t)\n else\n return POSIX path of (choose file with prompt t of type ex)\n end if\nend run\n";
static const char* DLG_OSA_FILE_MANY =
    "on run argv\n set t to item 1 of argv\n set ex to {}\n repeat with i from 3 to (count of argv)\n set end of ex to item i of argv\n end repeat\n"
    " if (count of ex) is 0 then\n set fs to (choose file with prompt t with multiple selections allowed)\n else\n set fs to (choose file with prompt t of type ex with multiple selections allowed)\n end if\n"
    " set out to \"\"\n repeat with f in fs\n set out to out & (POSIX path of f) & linefeed\n end repeat\n return out\nend run\n";
static const char* DLG_OSA_SAVE =
    "on run argv\n set t to item 1 of argv\n set d to item 2 of argv\n if d is \"\" then\n return POSIX path of (choose file name with prompt t)\n else\n return POSIX path of (choose file name with prompt t default name d)\n end if\nend run\n";
static const char* DLG_OSA_FOLDER =
    "on run argv\n set t to item 1 of argv\n return POSIX path of (choose folder with prompt t)\nend run\n";

/* what = 0 open one, 1 open many, 2 save, 3 folder. Fills `out` (one path per line); false = cancelled or no helper. */
static bool dlg_posix(int what, HuaVal title, HuaVal deflt, HuaVal exts, SB* out) {
    int be = dlg_backend();
    if (be == DLG_NONE) return false;
    const char* t = (title.tag == HUA_TEXT && title.as.t) ? title.as.t : "";
    const char* d = (deflt.tag == HUA_TEXT && deflt.as.t) ? deflt.as.t : "";
    char ex[24][24];
    int n = what == 3 ? 0 : dlg_exts(exts, ex, 24);
    DlgArgs a;
    memset(&a, 0, sizeof(a));
    if (be == DLG_ZENITY) {
        da_add(&a, "zenity");
        da_add(&a, "--file-selection");
        da_addf(&a, "--title=", t);
        if (what == 1) { da_add(&a, "--multiple"); da_add(&a, "--separator=\n"); }
        if (what == 2) {
            da_add(&a, "--save"); da_add(&a, "--confirm-overwrite");
            if (d[0]) da_addf(&a, "--filename=", d);
        }
        if (what == 3) da_add(&a, "--directory");
        if (what != 3) {
            if (n > 0) {
                SB g = {0}, nm = {0}, f = {0};
                dlg_globs(ex, n, &g, &nm);
                dlg_sb_str(&f, "--file-filter=Files (");
                dlg_sb_str(&f, nm.buf);
                dlg_sb_str(&f, ") | ");
                dlg_sb_str(&f, g.buf);
                da_add(&a, f.buf);
                xfree(g.buf); xfree(nm.buf); xfree(f.buf);
            }
            da_add(&a, "--file-filter=All files | *");
        }
    } else if (be == DLG_KDIALOG) {
        da_add(&a, "kdialog");
        da_add(&a, "--title"); da_add(&a, t);
        if (what == 1) { da_add(&a, "--multiple"); da_add(&a, "--separate-output"); }
        da_add(&a, what == 2 ? "--getsavefilename" : (what == 3 ? "--getexistingdirectory" : "--getopenfilename"));
        if (what == 2 && d[0]) {
            if (d[0] == '/') da_add(&a, d); else da_addf(&a, "./", d);
        } else {
            da_add(&a, ".");
        }
        if (what != 3) {
            SB f = {0};
            if (n > 0) {
                SB g = {0}, nm = {0};
                dlg_globs(ex, n, &g, &nm);
                dlg_sb_str(&f, g.buf);
                dlg_sb_str(&f, "|Files (");
                dlg_sb_str(&f, nm.buf);
                dlg_sb_str(&f, ")\n");
                xfree(g.buf); xfree(nm.buf);
            }
            dlg_sb_str(&f, "*|All files");
            da_add(&a, f.buf);
            xfree(f.buf);
        }
    } else {
        const char* script = what == 0 ? DLG_OSA_FILE_ONE : (what == 1 ? DLG_OSA_FILE_MANY : (what == 2 ? DLG_OSA_SAVE : DLG_OSA_FOLDER));
        da_add(&a, "osascript");
        char* sc = xstrdup(script);
        char* line = sc;
        while (line && *line) {
            char* nl = strchr(line, '\n');
            if (nl) *nl = 0;
            if (*line) { da_add(&a, "-e"); da_add(&a, line); }
            line = nl ? nl + 1 : NULL;
        }
        xfree(sc);
        da_add(&a, t);
        da_add(&a, d);
        for (int i = 0; i < n; i++) da_add(&a, ex[i]);
    }
    int rc = dlg_spawn(a.v, out);
    da_free(&a);
    return rc == 0 && out->buf && out->buf[0];
}

/* one path per line, no empty lines, no trailing slash on a folder (macOS ends them with one) */
static void dlg_lines(SB* raw, HuaVal* list, bool folder) {
    const char* p = raw->buf ? raw->buf : "";
    while (*p) {
        const char* nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && p[len - 1] == '\r') len--;
        if (folder) while (len > 1 && p[len - 1] == '/') len--;
        if (len > 0) hua_list_add(list, hua_text_n(p, len));
        if (!nl) break;
        p = nl + 1;
    }
}

static HuaVal dlg_posix_one(int what, HuaVal title, HuaVal deflt, HuaVal exts) {
    SB out = {0};
    HuaVal res = hua_absent();
    if (dlg_posix(what, title, deflt, exts, &out)) {
        HuaVal list = hua_list_new();
        dlg_lines(&out, &list, what == 3);
        if (list.as.l->len > 0) res = hua_hold(list.as.l->items[0]);
    }
    xfree(out.buf);
    return res;
}
#endif

HuaVal hua_dialogs_available(HuaVal cap) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) return hua_bool(!dlg_fake_unavailable(cap));
#ifdef _WIN32
    return hua_bool(true);
#else
    return hua_bool(dlg_backend() != DLG_NONE);
#endif
}


HuaVal hua_dialogs_open_file(HuaVal cap, HuaVal title, HuaVal exts) {
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) return dlg_fake_next(cap, "open", 0);
#ifdef _WIN32
    wchar_t* file = (wchar_t*)xmalloc(DLG_BUF * sizeof(wchar_t));
    HuaVal out = hua_absent();
    if (dlg_run_file(title, exts, NULL, 0, 0, file)) out = hua_hold(dlg_text_from_wide(file));
    xfree(file);
    return out;
#else
    return dlg_posix_one(0, title, hua_nothing(), exts);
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
    return dlg_posix_one(2, title, deflt, exts);
#endif
}

HuaVal hua_dialogs_open_files(HuaVal cap, HuaVal title, HuaVal exts) {
    HuaVal list = hua_list_new();
    if (cap.tag == HUA_CAP && cap.as.cap->fake_dialogs) {
        HuaVal opt = hua_map_get(*cap.as.cap->fake_dialogs, hua_text("files"));
        if (dlg_fake_unavailable(cap)) return list;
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
    SB out = {0};
    if (dlg_posix(1, title, hua_nothing(), exts, &out)) dlg_lines(&out, &list, false);
    xfree(out.buf);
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
    bi.hwndOwner = ui_active_window();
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
    return dlg_posix_one(3, title, hua_nothing(), hua_nothing());
#endif
}

/* ---------------------------------------------------------------- regex */

/* Set when a match gave up at the depth limit: the answer is then unknown, so the call is a Fail, never "no match". */
#ifdef _MSC_VER
static __declspec(thread) bool rx_too_deep;
#else
static __thread bool rx_too_deep;
#endif
static bool rx_depth_spent(int depth) {
    if (depth <= 4096) return false;
    rx_too_deep = true;
    return true;
}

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

/* The regex engine works on UTF-8 code points: `.`, a class and a literal each take one whole character, so
   "é" is one match for `.` and not two bytes. A byte sequence that is not valid UTF-8 counts as one byte per character. */
static uint32_t rx_cp(const char* s, size_t* len) {
    unsigned char c = (unsigned char)s[0];
    size_t n = (size_t)utf8_cp_bytes(c);
    if (n > 1) {
        bool ok = true;
        for (size_t k = 1; k < n; k++) if ((((unsigned char)s[k]) & 0xC0) != 0x80) { ok = false; break; }
        if (ok) {
            uint32_t cp = n == 2 ? (uint32_t)(c & 0x1F) : n == 3 ? (uint32_t)(c & 0x0F) : (uint32_t)(c & 0x07);
            for (size_t k = 1; k < n; k++) cp = (cp << 6) | (uint32_t)(((unsigned char)s[k]) & 0x3F);
            *len = n;
            return cp;
        }
    }
    *len = 1;
    return (uint32_t)c;
}

static bool rx_match_esc(char ec, uint32_t ch) {
    bool ascii = ch < 0x80;
    switch (ec) {
        case 'd': return ascii && hua_isdigit_a((int)ch) != 0;
        case 'D': return !(ascii && hua_isdigit_a((int)ch) != 0);
        case 'w': return ascii && (hua_isalnum_a((int)ch) != 0 || ch == '_');
        case 'W': return !(ascii && (hua_isalnum_a((int)ch) != 0 || ch == '_'));
        case 's': return ascii && hua_isspace_a((int)ch) != 0;
        case 'S': return !(ascii && hua_isspace_a((int)ch) != 0);
        case 'n': return ch == '\n';
        case 'r': return ch == '\r';
        case 't': return ch == '\t';
        default: return false;
    }
}

static bool rx_match_class(const char* cls, const char* cls_end, uint32_t ch) {
    bool neg = false;
    const char* p = cls;
    if (p < cls_end && *p == '^') { neg = true; p++; }
    bool matched = false;
    while (p < cls_end) {
        uint32_t c1 = 0;
        size_t n = 1;
        if (*p == '\\' && p + 1 < cls_end) {
            char ec = p[1];
            if (ec == 'd' || ec == 'D' || ec == 'w' || ec == 'W' || ec == 's' || ec == 'S') {
                if (rx_match_esc(ec, ch)) matched = true;
                p += 2; continue;
            }
            if (ec == 'n') { c1 = '\n'; n = 1; }
            else if (ec == 'r') { c1 = '\r'; n = 1; }
            else if (ec == 't') { c1 = '\t'; n = 1; }
            else c1 = rx_cp(p + 1, &n);
            p += 1 + n;
        } else {
            c1 = rx_cp(p, &n);
            p += n;
        }
        if (p + 1 < cls_end && *p == '-' && p[1] != ']') {
            p++;
            uint32_t c2 = 0;
            if (*p == '\\' && p + 1 < cls_end) { c2 = rx_cp(p + 1, &n); p += 1 + n; }
            else { c2 = rx_cp(p, &n); p += n; }
            if (ch >= c1 && ch <= c2) matched = true;
        } else if (c1 == ch) {
            matched = true;
        }
    }
    return neg ? !matched : matched;
}

static bool rx_match_atom(const char* atom, const char* atom_end, const char* txt, const char* s, const char** out_end, int depth) {
    if (rx_depth_spent(depth) || atom >= atom_end) return false;
    if (*atom == '(') {
        const char* close = rx_find_close(atom + 1, atom_end, '(', ')');
        const char* inner = (atom[1] == '?' && atom[2] == ':') ? atom + 3 : atom + 1;   /* (?:...) groups like (...): there are no captures */
        return rx_match_seq(inner, close, txt, s, out_end, depth + 1);
    }
    if (!*s) return false;
    size_t sl = 1;
    uint32_t ch = rx_cp(s, &sl);
    if (*atom == '.') {
        if (ch == '\n') return false;
        *out_end = s + sl;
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
            *out_end = s + sl;
            return true;
        }
        return false;
    }
    if (*atom == '\\' && atom + 1 < atom_end) {
        char ec = atom[1];
        bool hit;
        if (ec == 'd' || ec == 'D' || ec == 'w' || ec == 'W' || ec == 's' || ec == 'S' || ec == 'n' || ec == 'r' || ec == 't') hit = rx_match_esc(ec, ch);
        else { size_t en = 1; hit = rx_cp(atom + 1, &en) == ch; }   /* an escaped literal, ASCII or not */
        if (hit) {
            *out_end = s + sl;
            return true;
        }
        return false;
    }
    {
        size_t an = 1;
        uint32_t ac = rx_cp(atom, &an);
        if (ac == ch) {
            *out_end = s + sl;
            return true;
        }
    }
    return false;
}

static bool rx_match_branch(const char* pat, const char* p_end, const char* txt, const char* s, const char** out_end, int depth) {
    if (rx_depth_spent(depth)) return false;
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
        size_t en = 1;
        (void)rx_cp(atom + 1, &en);
        next = atom + 1 + en;
        if (next > p_end) next = p_end;
    } else {
        size_t en = 1;
        (void)rx_cp(atom, &en);
        next = atom + en;
        if (next > p_end) next = p_end;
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
        size_t en = 1;
        (void)rx_cp(atom + 1, &en);
        atom_end = atom + 1 + en;
        if (atom_end > p_end) atom_end = p_end;
    } else {
        size_t en = 1;
        (void)rx_cp(atom, &en);
        atom_end = atom + en;
        if (atom_end > p_end) atom_end = p_end;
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

/* A pattern that cannot be a regex is `Fail(regex.BadPattern(pattern, reason))`, never a quiet "no match" and never a fault
   (R812 is retired for these calls): unbalanced ( or ), a [ without its ], a trailing backslash, a repeat (* + ?) with nothing
   before it, and {m,n} with m greater than n. `*why` names the first problem found. */
/* Escapes the engine knows: \d \D \w \W \s \S \n \r \t. Any other ASCII letter or digit after a backslash (\b, \A, \1, \p, \x, \u ...)
   belongs to another regex dialect; it used to match the bare letter, a silent mismatch, so it is a BadPattern that names it. */
static bool rx_esc_known(char ec) {
    if (!((ec >= 'a' && ec <= 'z') || (ec >= 'A' && ec <= 'Z') || (ec >= '0' && ec <= '9'))) return true;   /* an escaped symbol: literal */
    return ec == 'd' || ec == 'D' || ec == 'w' || ec == 'W' || ec == 's' || ec == 'S' || ec == 'n' || ec == 'r' || ec == 't';
}

static bool rx_valid(const char* pat, const char** why, char* what) {
    const char* dummy = NULL;
    if (!why) why = &dummy;
    int depth = 0;
    bool atom = false;   /* something that can be repeated stands just before */
    bool rep = false;    /* a repeat stands just before (so `a**`, `a++`, `a*+` repeat a repeat) */
    const char* p = pat;
    while (*p) {
        char c = *p;
        if (c != '*' && c != '+' && c != '?' && c != '{') rep = false;
        if (c == '\\') {
            if (!p[1]) { *why = "trailing backslash"; return false; }
            if (!rx_esc_known(p[1])) {
                *why = "unsupported escape";
                if (what) { what[0] = '\\'; what[1] = p[1]; what[2] = 0; }
                return false;
            }
            size_t en = 1;
            (void)rx_cp(p + 1, &en);
            p += 1 + en;
            atom = true;
        } else if (c == '[') {
            p++;
            if (*p == '^') p++;
            if (*p == ']') p++;
            while (*p && *p != ']') {
                if (*p == '\\' && p[1] && !rx_esc_known(p[1])) {
                    *why = "unsupported escape";
                    if (what) { what[0] = '\\'; what[1] = p[1]; what[2] = 0; }
                    return false;
                }
                if (*p == '[' && p[1] == ':') {
                    *why = "unsupported POSIX class";
                    if (what) { size_t k = 0; while (p[k] && p[k] != ']' && k < 20) { what[k] = p[k]; k++; } if (p[k] == ']') { what[k] = ']'; k++; } what[k] = 0; }
                    return false;
                }
                if (*p == '\\' && p[1]) p += 2;
                else p++;
            }
            if (!*p) { *why = "unclosed character class"; return false; }
            p++;
            atom = true;
        } else if (c == '(') {
            if (p[1] == '?') {
                if (p[2] != ':') { *why = "unsupported group syntax (only (?:...) is supported)"; return false; }
                p += 2;   /* (?: is a plain group: no captures exist */
            }
            depth++; p++; atom = false;
            /* the matcher gives up, without a word, far below this: refuse the pattern instead */
            if (depth > 200) { *why = "groups nested more than 200 deep"; return false; }
        } else if (c == ')') {
            if (depth == 0) { *why = "unmatched parenthesis"; return false; }
            depth--; p++; atom = true;
        } else if (c == '|') {
            p++; atom = false;
        } else if (c == '^') {
            p++; atom = false;
        } else if (c == '*' || c == '+' || c == '?') {
            if (rep) {
                *why = "a repeat of a repeat (possessive or doubled quantifier)";
                if (what) { what[0] = p[-1] == '}' ? '}' : p[-1]; what[1] = c; what[2] = 0; }
                return false;
            }
            if (!atom) { *why = "nothing to repeat"; return false; }
            p++;
            if (*p == '?') p++;   /* lazy */
            rep = true;
        } else if (c == '{' && atom) {
            char* ep = NULL;
            long long m1 = strtoll(p + 1, &ep, 10);
            if (ep > p + 1 && (*ep == '}' || *ep == ',')) {
                long long m2 = m1;
                const char* after = ep + 1;
                bool ok = true;
                if (*ep == ',') {
                    if (*after == '}') { m2 = -1; after++; }
                    else {
                        char* ep2 = NULL;
                        m2 = strtoll(after, &ep2, 10);
                        if (ep2 > after && *ep2 == '}') after = ep2 + 1; else ok = false;
                    }
                }
                if (ok) {
                    if (m2 >= 0 && m1 > m2) { *why = "repeat range is backwards"; return false; }
                    p = after;
                    if (*p == '?') p++;
                    rep = true;
                    continue;
                }
            }
            p++;   /* not a repeat: an ordinary { */
        } else {
            size_t en = 1;
            (void)rx_cp(p, &en);
            p += en;
            atom = true;
        }
    }
    if (depth != 0) { *why = "unmatched parenthesis"; return false; }
    return true;
}

/* true, with the `Fail(regex.BadPattern(pattern, reason))` value in *err, when the pattern is not a valid regex */
static bool rx_bad(const char* pat, HuaVal* err) {
    const char* why = NULL;
    char what[24] = {0};
    if (rx_valid(pat, &why, what)) return false;
    char reason[512];
    if (what[0]) snprintf(reason, sizeof reason, "%s `%s`; Hooah regex supports literals, . [...] [^...] ( ) (?:...) | ^ $ * + ? {m,n} (lazy *? +? ?\\?) and the escapes \\d \\D \\w \\W \\s \\S \\n \\r \\t or an escaped symbol (\\. \\( \\\\)", why ? why : "bad pattern", what);
    else snprintf(reason, sizeof reason, "%s", why ? why : "bad pattern");
    HuaVal fv[2] = { hua_text(pat), hua_text(reason) };
    const char* fn[2] = { "pattern", "reason" };
    *err = hua_fail(hua_data("regex.BadPattern", 0, 2, fn, fv, NULL));
    return true;
}

/* the length in bytes of the character at s (1 at the end of the text) */
static size_t rx_step(const char* s) {
    if (!*s) return 1;
    size_t n = 1;
    (void)rx_cp(s, &n);
    return n;
}

static bool rx_search(const char* pat, const char* txt, const char* start, const char** m_start, const char** m_end) {
    size_t plen = strlen(pat);
    const char* p_end = pat + plen;
    for (const char* s = start; ; s += rx_step(s)) {
        const char* end = NULL;
        bool hit = rx_match_seq(pat, p_end, txt, s, &end, 0);
        if (rx_too_deep) return false;
        if (hit) {
            *m_start = s;
            *m_end = end;
            return true;
        }
        if (*s == '\0') break;
    }
    return false;
}

static HuaVal rx_gave_up(const char* pat) {
    HuaVal fv[2] = { hua_text(pat), hua_text("the pattern is too long or too deeply repeated to match") };
    const char* fn[2] = { "pattern", "reason" };
    return hua_fail(hua_data("regex.BadPattern", 0, 2, fn, fv, NULL));
}

HuaVal hua_regex_matches(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal bad;
    if (rx_bad(ps, &bad)) return bad;
    rx_too_deep = false;
    const char* ms = NULL;
    const char* me = NULL;
    bool hit = rx_search(ps, ts, ts, &ms, &me);
    if (rx_too_deep) return rx_gave_up(ps);
    return hua_pass(hua_bool(hit));
}

HuaVal hua_regex_find(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal bad;
    if (rx_bad(ps, &bad)) return bad;
    rx_too_deep = false;
    const char* ms = NULL;
    const char* me = NULL;
    if (!rx_search(ps, ts, ts, &ms, &me)) return rx_too_deep ? rx_gave_up(ps) : hua_pass(hua_absent());
    return hua_pass(hua_hold(hua_text_n(ms, (size_t)(me - ms))));
}

HuaVal hua_regex_find_all(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal bad;
    if (rx_bad(ps, &bad)) return bad;
    rx_too_deep = false;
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
            cur = ms + rx_step(ms);
        }
    }
    if (rx_too_deep) return rx_gave_up(ps);
    return hua_pass(out);
}

HuaVal hua_regex_replace(HuaVal pat, HuaVal txt, HuaVal repl) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal bad;
    if (rx_bad(ps, &bad)) return bad;
    rx_too_deep = false;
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
            sb_append(&sb, ms, rx_step(ms));
            cur = ms + rx_step(ms);
        }
    }
    if (rx_too_deep) { xfree(sb.buf); return rx_gave_up(ps); }
    sb_str(&sb, cur);
    HuaVal out = hua_text(sb.buf ? sb.buf : "");
    xfree(sb.buf);
    if (rx_too_deep) return rx_gave_up(ps);
    return hua_pass(out);
}

HuaVal hua_regex_split(HuaVal pat, HuaVal txt) {
    const char* ps = (pat.tag == HUA_TEXT && pat.as.t) ? pat.as.t : "";
    const char* ts = (txt.tag == HUA_TEXT && txt.as.t) ? txt.as.t : "";
    HuaVal bad;
    if (rx_bad(ps, &bad)) return bad;
    rx_too_deep = false;
    HuaVal out = hua_list_new();
    const char* start = ts;   /* where the piece being built begins */
    const char* cur = ts;     /* where the next search begins */
    for (;;) {
        const char* ms = NULL;
        const char* me = NULL;
        if (!rx_search(ps, ts, cur, &ms, &me)) break;
        if (me == ms && (ms == start || *ms == '\0')) {
            /* an empty match at the start of a piece, or at the end of the text, cuts nothing: look further on */
            if (*ms == '\0') break;
            cur = ms + rx_step(ms);
            continue;
        }
        hua_list_add(&out, hua_text_n(start, (size_t)(ms - start)));
        start = me;
        cur = me;
    }
    hua_list_add(&out, hua_text(start));
    if (rx_too_deep) return rx_gave_up(ps);
    return hua_pass(out);
}

/* ---- Native plugin glue (finish plan D1, D2, G0) -------------------------------------------------------------------------
   The generated wrapper of every `native rule` builds an HpCall, lends the arguments to the plugin's C function and turns
   what comes back into a Hooah value. Lend in, copy out: C never holds a Hooah value and Hooah never holds C memory except
   through a handle (a CAP_PLUGIN capability whose close function runs once, when the last reference goes).
   Fences: every Text result and error message is checked for UTF-8 and NUL; a handle of the wrong kind is fault R820;
   a failure of a rule that is not `fails NativeError` is fault R821; a path goes through the same scope check as the
   fs capability, and a fake file system never reaches C. NativeError codes the runtime itself makes:
   -1 failed without a message, -2 text result is not valid text, -3 the plugin needs real files or the real secret store, -4 path outside scope. */
static bool hp_text_ok(const char* p, size_t n) {
    for (size_t i = 0; i < n; i++) if (p[i] == 0) return false;
    char* tmp = (char*)xmalloc(n + 1);
    memcpy(tmp, p, n);
    tmp[n] = 0;
    size_t bad = 0;
    bool ok = utf8_valid_at(tmp, &bad);
    xfree(tmp);
    return ok;
}

#ifdef _MSC_VER
static __declspec(thread) HpCall* g_hp_call;
#else
static __thread HpCall* g_hp_call;
#endif

void hua_hp_begin(HpCall* c, const char* where) {
    rt_stop_point();
    memset(c, 0, sizeof *c);
    c->where = where;
    g_hp_call = c;
}

int64_t hua_hp_int_arg(HuaVal v) { HUA_WANT_INT(v); return v.as.i; }
double hua_hp_float_arg(HuaVal v) { if (v.tag == HUA_INT) return (double)v.as.i; if (v.tag != HUA_FLOAT) hua_tag_fault("Float", v); return v.as.f; }
int32_t hua_hp_bool_arg(HuaVal v) { HUA_WANT_BOOL(v); return v.as.b ? 1 : 0; }

const char* hua_hp_text_arg(HuaVal v, int64_t* n) {
    HUA_WANT_TEXT(v);
    const char* s = v.as.t ? v.as.t : "";
    *n = (int64_t)strlen(s);
    return s;
}

const uint8_t* hua_hp_bytes_arg(HuaVal v, int64_t* n) {
    static const uint8_t none[1] = { 0 };
    HUA_WANT_BYTES(v);
    *n = v.as.y ? v.as.y->len : 0;
    return (v.as.y && v.as.y->len > 0) ? v.as.y->data : none;
}

/* the Buffer's own bytes, not a copy: what C writes there the program sees */
uint8_t* hua_hp_buffer_arg(HuaVal v, int64_t* n) {
    HUA_WANT_BUFFER(v);
    *n = v.as.y->len;
    return v.as.y->data;
}

void* hua_hp_handle_arg(HuaVal v, const char* type_name) {
    if (v.tag != HUA_CAP || !v.as.cap || v.as.cap->kind != CAP_PLUGIN || !v.as.cap->type_name || strcmp(v.as.cap->type_name, type_name) != 0) {
        char msg[200];
        snprintf(msg, sizeof msg, "a native handle of kind %s was expected", type_name);
        hua_fault("R820", msg);
    }
    return v.as.cap->ptr;
}

static HuaVal hp_native_error(int64_t code, const char* msg, size_t n) {
    const char* fn[2] = { "code", "msg" };
    HuaVal fv[2] = { hua_int(code), hua_text_n(msg, n) };
    return hua_fail(hua_data("NativeError", 0, 2, fn, fv, NULL));
}

static HuaVal hp_native_error_c(int64_t code, const char* msg) { return hp_native_error(code, msg, strlen(msg)); }

static void hp_unfailable(const char* where, const char* why) {
    char msg[400];
    snprintf(msg, sizeof msg, "native rule %s: %s", where ? where : "?", why);
    hua_fault("R821", msg);
}

/* ---- held folders (hp_pin_*): see hua_plugin.h. A limited path is walked like any core file call, and the folder it ends in
   is kept: a descriptor on Linux and macOS; on Windows a handle without delete sharing on every folder from the limit down,
   plus one on a file inside the last one (an EMPTY folder could still be turned into a junction). */
#define HP_PIN_MAX_HELD 64
struct HpPin {
    HpPin* next;       /* in the call's list, or a handle's */
    int taken;
    char* dir; char* name; char* path;
#ifdef _WIN32
    HANDLE held[HP_PIN_MAX_HELD];
    int nheld;
    HANDLE file;       /* the named file, or a file made to keep the folder non-empty */
    int made;          /* `file` is the made one */
#else
    int fd;
#endif
    char offered[40];  /* what the plugin is handed: a name that cannot be opened, so it has to take the pin */
};

static const char* hp_pin_offered(const HpPin* p) { return p->offered; }

static void hp_pin_drop(HpPin* p) {
#ifdef _WIN32
    if (p->file != INVALID_HANDLE_VALUE) CloseHandle(p->file);
    while (p->nheld > 0) CloseHandle(p->held[--p->nheld]);
#else
    if (p->fd >= 0) close(p->fd);
#endif
    free(p->dir); free(p->name); free(p->path); free(p);
}

static void hp_pins_drop(HpPin* p) {
    while (p) { HpPin* n = p->next; hp_pin_drop(p); p = n; }
}
static void rt_hp_pins_drop(void* p) { hp_pins_drop((HpPin*)p); }

static char* hp_join(const char* dir, const char* name) {
    size_t a = strlen(dir), b = strlen(name);
    char* s = (char*)malloc(a + b + 2);
    if (!s) hua_fault("R809", "out of memory");
    if (strcmp(name, ".") == 0) { memcpy(s, dir, a + 1); return s; }
    memcpy(s, dir, a);
    int sep = a > 0 && dir[a - 1] != '/' && dir[a - 1] != '\\';
#ifdef _WIN32
    if (sep) s[a++] = '\\';
#else
    if (sep) s[a++] = '/';
#endif
    memcpy(s + a, name, b + 1);
    return s;
}

#ifdef _WIN32
static wchar_t* hp_final_of(HANDLE h) {
    DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, VOLUME_NAME_DOS);
    if (!n) return NULL;
    wchar_t* w = (wchar_t*)malloc(((size_t)n + 2) * sizeof(wchar_t));
    if (w && !GetFinalPathNameByHandleW(h, w, n + 1, VOLUME_NAME_DOS)) { free(w); w = NULL; }
    return w;
}

static int hp_is_reparse(HANDLE h) {
    FILE_ATTRIBUTE_TAG_INFO t;
    return !GetFileInformationByHandleEx(h, FileAttributeTagInfo, &t, sizeof t) || (t.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

/* "\\?\C:\x" -> "C:\x", "\\?\UNC\srv\x" -> "\\srv\x" */
static char* hp_plain_utf8(const wchar_t* w) {
    if (wcsncmp(w, L"\\\\?\\UNC\\", 8) == 0) {
        char* rest = rt_utf8_malloc(w + 7);
        if (!rest) return NULL;
        char* s = hp_join("\\", rest);
        free(rest);
        return s;
    }
    return rt_utf8_malloc(wcsncmp(w, L"\\\\?\\", 4) == 0 ? w + 4 : w);
}

/* hold every folder from `top` (a prefix of `dir`) down to `dir`, then a file in `dir`. 0 when something on the way changed. */
static int hp_hold(HpPin* p, const wchar_t* top, const wchar_t* dir, const char* name, int writable) {
    size_t nt = wcslen(top), nd = wcslen(dir);
    if (nd < nt || _wcsnicmp(top, dir, nt) != 0) return 0;
    wchar_t* part = _wcsdup(dir);
    if (!part) return 0;
    size_t at = nt;
    for (;;) {
        wchar_t keep = part[at];
        part[at] = 0;
        HANDLE h = p->nheld < HP_PIN_MAX_HELD ? CreateFileW(part, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL) : INVALID_HANDLE_VALUE;
        part[at] = keep;
        if (h == INVALID_HANDLE_VALUE) { free(part); return 0; }
        p->held[p->nheld++] = h;
        if (at >= nd) break;
        at++;
        while (at < nd && part[at] != L'\\') at++;
    }
    free(part);
    char* full = hp_join(p->dir, name);
    wchar_t* wf = path_wide(full);
    free(full);
    if (strcmp(name, ".") != 0)
        p->file = CreateFileW(wf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    xfree(wf);
    if (p->file != INVALID_HANDLE_VALUE && hp_is_reparse(p->file)) return 0;
    if (p->file == INVALID_HANDLE_VALUE) {
        static volatile LONG n;
        char tmp[64];
        snprintf(tmp, sizeof tmp, ".hua-hold-%lu-%ld", (unsigned long)GetCurrentProcessId(), (long)InterlockedIncrement(&n));
        char* made = hp_join(p->dir, tmp);
        wchar_t* wm = path_wide(made);
        p->file = CreateFileW(wm, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW, FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, NULL);
        xfree(wm);
        free(made);
        p->made = p->file != INVALID_HANDLE_VALUE;
        if (!p->made) return 0;   /* nothing can be held in it (a read only disk): refuse */
        (void)writable;
    }
    for (int i = 0; i < p->nheld; i++) if (hp_is_reparse(p->held[i])) return 0;
    wchar_t* now = hp_final_of(p->held[p->nheld - 1]);
    int same = now && _wcsicmp(now, dir) == 0;
    free(now);
    return same;
}

/* the named file is there now (the plugin made it): hold it, and let the made one go */
static void hp_pin_settle(HpPin* p) {
    if (!p->made || strcmp(p->name, ".") == 0) return;
    wchar_t* wf = path_wide(p->path);
    HANDLE h = CreateFileW(wf, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    xfree(wf);
    if (h == INVALID_HANDLE_VALUE) return;
    if (hp_is_reparse(h)) { CloseHandle(h); return; }
    CloseHandle(p->file);
    p->file = h;
    p->made = 0;
}
#endif

/* The pin of one limited path; NULL when there is nothing to hold (a folder on the way is missing, or cannot be held): the
   plugin is then given a path that cannot be opened. *out: the path leaves the folder. */
static HpPin* hp_pin_make(HuaVal cap, const char* rel, int writable, int* out) {
    *out = 0;
    CfAt at;
    int rc = cf_find(cap, rel, CF_FOLLOW, &at);
    if (rc != 0) { *out = rc == CF_OUT; cf_done(&at); return NULL; }
    HpPin* p = (HpPin*)calloc(1, sizeof *p);
    if (!p) hua_fault("R809", "out of memory");
    size_t nn = strlen(at.name);
    p->name = (char*)malloc(nn + 2);
    if (!p->name) hua_fault("R809", "out of memory");
    memcpy(p->name, at.name, nn + 1);
    if (at.slash && strcmp(at.name, ".") != 0) { p->name[nn] = '/'; p->name[nn + 1] = 0; }
    int ok = 0;
#ifdef _WIN32
    p->file = INVALID_HANDLE_VALUE;
    Dh base;
    wchar_t* top = NULL;
    wchar_t* dir = hp_final_of(at.dir);
    cf_done(&at);
    if (cf_base(cap, false, &base) == 0) { top = hp_final_of(base); dh_close(base); }
    if (top && dir && (p->dir = hp_plain_utf8(dir)) != NULL) {
        p->path = hp_join(p->dir, p->name);
        ok = hp_hold(p, top, dir, p->name, writable);
        static int limited;
        snprintf(p->offered, sizeof p->offered, "hua|limited/%d", ++limited);
    }
    free(top); free(dir);
#else
    (void)writable;
    static int n;
    p->fd = at.dir;
    at.dir = DH_NONE;
    cf_done(&at);
    snprintf(p->offered, sizeof p->offered, "/dev/null/hua-limited/%d", ++n);
    char buf[PATH_MAX + 1];
#ifdef __APPLE__
    ok = fcntl(p->fd, F_GETPATH, buf) == 0;
#else
    char link[40];
    snprintf(link, sizeof link, "/proc/self/fd/%d", p->fd);
    ssize_t got = readlink(link, buf, PATH_MAX);
    ok = got > 0;
    if (ok) buf[got] = 0;
#endif
    if (ok) {
        p->dir = hp_join(buf, ".");
        p->path = hp_join(p->dir, p->name);
    }
#endif
    if (!ok) { hp_pin_drop(p); return NULL; }
    return p;
}

HpPin* hp_pin_take(HpCall* c, const char* path) {
    if (!c || !path) return NULL;
    for (HpPin* p = c->pins; p; p = p->next)
        if (!p->taken && strcmp(hp_pin_offered(p), path) == 0) { p->taken = 1; return p; }
    return NULL;
}
const char* hp_pin_path(const HpPin* p) { return p ? p->path : ""; }
const char* hp_pin_dir(const HpPin* p) { return p ? p->dir : ""; }
const char* hp_pin_name(const HpPin* p) { return p ? p->name : ""; }
int hp_pin_dirfd(const HpPin* p) {
#ifdef _WIN32
    (void)p;
    return -1;
#else
    return p ? p->fd : -1;
#endif
}
void hp_pin_free(HpPin* p) {
    if (!p) return;
    if (g_hp_call)
        for (HpPin** q = &g_hp_call->pins; *q; q = &(*q)->next)
            if (*q == p) { *q = p->next; break; }   /* freed inside the call that took it */
    hp_pin_drop(p);
}

/* The end of a call. Taken pins are the plugin's now. The rest: on Windows they stay with the handle the call made; else
   they are dropped. A taken pin is unlinked, never freed here. */
static void hp_pins_settle(HpCall* c, HpPin** handle_pins) {
    HpPin* p = c->pins;
    c->pins = NULL;
    g_hp_call = NULL;
    while (p) {
        HpPin* n = p->next;
        p->next = NULL;
        (void)handle_pins;
#ifdef _WIN32
        if (p->taken) hp_pin_settle(p);
#endif
        if (!p->taken) { c->refused = 1; hp_pin_drop(p); }
        p = n;
    }
}

/* keyring.Keyring: 1 for the real one (sys.secrets), and the plugin's C runs; a fake is a failure and it does not */
int hua_hp_keyring_arg(HuaVal cap, int fails, HuaVal* fail_out) {
    if (cap.tag != HUA_CAP || !cap.as.cap || cap.as.cap->kind != CAP_KEYRING) hua_tag_fault("the secret store capability", cap);
    if (!cap.as.cap->is_fake) return 1;
    if (!fails) hp_unfailable(NULL, "this plugin needs the real secret store; use its fake");
    *fail_out = hp_native_error_c(-3, "this plugin needs the real secret store; use its fake");
    return 0;
}

/* fs.Files / fs.Read plus the Text after it: one scope-checked path. Returns 1 with *path and *writable set; returns 0 with the
   failure to hand back in *fail_out (a rule that is not `fails` faults instead). */
int hua_hp_path_arg(HuaVal cap, HuaVal rel, int fails, const char** path, int32_t* writable, HuaVal* fail_out) {
    HUA_WANT_TEXT(rel);
    bool den = false;
    if (cap.tag != HUA_CAP || !cap.as.cap) hua_tag_fault("a file capability", cap);
    if (cap.as.cap->fake_files) {
        if (!fails) hp_unfailable(NULL, "this plugin needs real files; use its fake");
        *fail_out = hp_native_error_c(-3, "this plugin needs real files; use its fake");
        return 0;
    }
    if (fs_bad_name(cap, rel)) {
        if (g_hp_call) { hp_pins_drop(g_hp_call->pins); g_hp_call->pins = NULL; }
        if (!fails) hp_unfailable(NULL, "not a file name on Windows");
        *fail_out = hp_native_error_c(-4, "access denied: not a file name on Windows");
        return 0;
    }
    HuaVal full = cap_join(cap, rel.as.t ? rel.as.t : "", &den);
    HpPin* pin = NULL;
    int held = !den && cap_confined(cap);
    if (held) {
        int out = 0;
        pin = hp_pin_make(cap, rel.as.t ? rel.as.t : "", cap.as.cap->read_only ? 0 : 1, &out);
        den = out != 0;   /* also out of the folders this one was narrowed from */
    }
    if (den) {
        if (g_hp_call) { hp_pins_drop(g_hp_call->pins); g_hp_call->pins = NULL; }
        if (!fails) hp_unfailable(NULL, "the path is outside the folder this capability is limited to");
        *fail_out = hp_native_error_c(-4, "access denied: the path is outside the folder this capability is limited to");
        return 0;
    }
    *path = full.as.t;
    if (pin && g_hp_call) {
        pin->next = g_hp_call->pins;
        g_hp_call->pins = pin;
        *path = hp_pin_offered(pin);
    } else if (held) {
        if (pin) hp_pin_drop(pin);
#ifdef _WIN32
        *path = "hua|no such place";   /* cannot be opened: the plugin reports it as its own "cannot open" */
#else
        *path = "/dev/null/hua-limited/none";
#endif
    }
    *writable = cap.as.cap->read_only ? 0 : 1;
    return 1;
}

/* ---- the host API the plugin sees ---- */
void hp_fail(HpCall* c, int64_t code, const char* msg, int64_t n) {
    if (!c) return;
    c->failed = 1;
    c->code = code;
    free(c->msg);
    c->msg = NULL;
    if (!msg) msg = "";
    size_t len = n < 0 ? strlen(msg) : (size_t)n;
    if (len > 1048576) len = 1048576;
    c->msg = (char*)malloc(len + 1);
    if (!c->msg) return;
    memcpy(c->msg, msg, len);
    c->msg[len] = 0;
}

static void hp_set_data(HpCall* c, const void* p, int64_t n) {
    free(c->data);
    c->data = NULL;
    c->data_n = 0;
    if (n < 0) n = p ? (int64_t)strlen((const char*)p) : 0;
    if (n > 0 && p) {
        c->data = (char*)malloc((size_t)n);
        if (!c->data) hua_fault("R809", "out of memory");
        memcpy(c->data, p, (size_t)n);
        c->data_n = (size_t)n;
    }
}

void hp_text(HpCall* c, const char* p, int64_t n) { if (!c) return; hp_set_data(c, p, n); c->has_text = 1; }
void hp_bytes(HpCall* c, const void* p, int64_t n) { if (!c) return; hp_set_data(c, p, n); c->has_bytes = 1; }
void hp_absent(HpCall* c) { if (c) c->absent = 1; }

static void hp_start_list(HpCall* c) { if (c->list.tag != HUA_LIST) c->list = hua_list_new(); }
void hp_push_int(HpCall* c, int64_t v) { if (!c) return; hp_start_list(c); hua_list_add(&c->list, hua_int(v)); }
void hp_push_float(HpCall* c, double v) { if (!c) return; hp_start_list(c); hua_list_add(&c->list, hua_float(v)); }
void hp_push_text(HpCall* c, const char* p, int64_t n) {
    if (!c) return;
    if (!p) p = "";
    size_t len = n < 0 ? strlen(p) : (size_t)n;
    if (!hp_text_ok(p, len)) { c->bad_text = 1; return; }
    hp_start_list(c);
    hua_list_add(&c->list, hua_text_n(p, len));
}

int64_t hp_list_len(const HpList* l) { return (l && l->v.tag == HUA_LIST && l->v.as.l) ? l->v.as.l->len : 0; }
int64_t hp_list_int(const HpList* l, int64_t i) {
    if (!l || i < 0 || i >= hp_list_len(l)) return 0;
    HuaVal it = l->v.as.l->items[i];
    return it.tag == HUA_INT ? it.as.i : 0;
}
double hp_list_float(const HpList* l, int64_t i) {
    if (!l || i < 0 || i >= hp_list_len(l)) return 0.0;
    HuaVal it = l->v.as.l->items[i];
    return it.tag == HUA_FLOAT ? it.as.f : (it.tag == HUA_INT ? (double)it.as.i : 0.0);
}
const char* hp_list_text(const HpList* l, int64_t i, int64_t* n) {
    if (n) *n = 0;
    if (!l || i < 0 || i >= hp_list_len(l)) return "";
    HuaVal it = l->v.as.l->items[i];
    if (it.tag != HUA_TEXT || !it.as.t) return "";
    if (n) *n = (int64_t)strlen(it.as.t);
    return it.as.t;
}

/* ---- the result ---- */
static void hp_call_free(HpCall* c) { free(c->data); free(c->msg); c->data = NULL; c->msg = NULL; }

/* ---- C interface 2: event sources, queues and threads that belong to a handle (see hua_plugin.h)
   What a plugin's thread shares with the program is the count of a source, the two counters of a queue and the wake of the event loop,
   nothing else: no value, no reference count and no allocation is ever touched there. Every open handle of such a plugin is in a list,
   newest first; it leaves it when its last reference goes, and what is left is closed when the program ends. */
#if defined(_MSC_VER) && !defined(__clang__)
static int64_t hp_get(const volatile int64_t* p) { return ReadAcquire64((const volatile LONG64*)p); }
static void hp_set(volatile int64_t* p, int64_t v) { WriteRelease64((volatile LONG64*)p, v); }
static int64_t hp_add(volatile int64_t* p, int64_t v) { return InterlockedExchangeAdd64((volatile LONG64*)p, v); }
static int64_t hp_swap(volatile int64_t* p, int64_t v) { return InterlockedExchange64((volatile LONG64*)p, v); }
#else
static int64_t hp_get(const volatile int64_t* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void hp_set(volatile int64_t* p, int64_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static int64_t hp_add(volatile int64_t* p, int64_t v) { return __atomic_fetch_add(p, v, __ATOMIC_ACQ_REL); }
static int64_t hp_swap(volatile int64_t* p, int64_t v) { return __atomic_exchange_n(p, v, __ATOMIC_ACQ_REL); }
#endif

struct HpSource { volatile int64_t count; int64_t id; HpSource* next; };
struct HpQueue {
    HpQueue* next; int64_t size;
    char apart1[64]; volatile int64_t wrote;   /* bytes ever written: only the writer changes it */
    char apart2[64]; volatile int64_t took;    /* bytes ever read: only the reader changes it */
    char apart3[64]; uint8_t data[1];
};
typedef struct HpOwn { HpSource* src; HpQueue* q; HuaCap* cap; const char* where; struct HpOwn* newer; struct HpOwn* older; } HpOwn;
static HpOwn* g_hp_newest = NULL;
static volatile int64_t g_hp_open = 0;     /* how many are in the list */
static volatile int64_t g_hp_stop = 0;     /* a stop signal the program did not ask to handle itself */
static volatile int64_t g_hp_busy = 0;     /* the name (a string literal) of the handle being closed, for the message */

static HpOwn* hp_own(HpCall* c) {
    if (!c->own) c->own = (HpOwn*)calloc(1, sizeof(HpOwn));
    return c->own;
}

static void hp_own_free(HpOwn* o) {
    if (!o) return;
    while (o->src) { HpSource* n = o->src->next; free(o->src); o->src = n; }
    while (o->q) { HpQueue* n = o->q->next; free(o->q); o->q = n; }
    free(o);
}

HpSource* hp_source_new(HpCall* c) {
    static int64_t ids = 0;
    HpOwn* o = c ? hp_own(c) : NULL;
    HpSource* s = o ? (HpSource*)calloc(1, sizeof *s) : NULL;
    if (!s) return NULL;
    ev_wake_make();
    s->id = ++ids;
    s->next = o->src;
    o->src = s;
    return s;
}
int64_t hp_source_id(const HpSource* s) { return s ? s->id : 0; }
void hp_source_post(HpSource* s, int64_t n) {
    if (s && n > 0 && hp_add(&s->count, n) == 0) ev_wake();   /* the first since the program looked: a count that waits already has woken it */
}

static HpSource* hp_source_of(int64_t id) {
    for (HpOwn* o = g_hp_newest; o; o = o->older)
        for (HpSource* s = o->src; s; s = s->next) if (s->id == id) return s;
    return NULL;
}
static int64_t hp_source_count(HpSource* s, bool take) { return !s ? 0 : take ? hp_swap(&s->count, 0) : hp_get(&s->count); }

HpQueue* hp_queue_new(HpCall* c, int64_t bytes) {
    if (!c || bytes < 1 || bytes > 1073741824) return NULL;
    HpOwn* o = hp_own(c);
    HpQueue* q = o ? (HpQueue*)calloc(1, sizeof *q + (size_t)bytes) : NULL;
    if (!q) return NULL;
    q->size = bytes;
    q->next = o->q;
    o->q = q;
    return q;
}

int64_t hp_queue_write(HpQueue* q, const void* p, int64_t n) {
    if (!q || !p) return 0;
    int64_t w = q->wrote, room = q->size - (w - hp_get(&q->took));
    if (n > room) n = room;
    if (n <= 0) return 0;
    int64_t at = w % q->size, one = n < q->size - at ? n : q->size - at;
    memcpy(q->data + at, p, (size_t)one);
    if (n > one) memcpy(q->data, (const uint8_t*)p + one, (size_t)(n - one));
    hp_set(&q->wrote, w + n);
    return n;
}

int64_t hp_queue_read(HpQueue* q, void* p, int64_t n) {
    if (!q || !p) return 0;
    int64_t r = q->took, have = hp_get(&q->wrote) - r;
    if (n > have) n = have;
    if (n <= 0) return 0;
    int64_t at = r % q->size, one = n < q->size - at ? n : q->size - at;
    memcpy(p, q->data + at, (size_t)one);
    if (n > one) memcpy((uint8_t*)p + one, q->data, (size_t)(n - one));
    hp_set(&q->took, r + n);
    return n;
}

/* ---- closing. A guard thread ends the program when closing takes over 2 seconds; one guard covers all the handles closed at the end. */
#define HP_CLOSE_MS 2000
static size_t hp_late_line(char* buf, size_t room) {   /* no stdio: it also runs in a signal handler */
    const char* part[3] = { "hua: a thread of the native plugin did not stop within 2 seconds (the handle of ", (const char*)(intptr_t)hp_get(&g_hp_busy), "); the program ends without it\n" };
    size_t n = 0;
    if (!part[1]) part[1] = "a native rule";
    for (int i = 0; i < 3; i++) for (const char* s = part[i]; *s && n < room; s++) buf[n++] = *s;
    return n;
}
#ifdef _WIN32
static HANDLE g_hp_closed = NULL, g_hp_guard = NULL;
static void hp_say_late(void) {
    char line[300];
    DWORD put;
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), line, (DWORD)hp_late_line(line, sizeof line), &put, NULL);
}
static DWORD WINAPI hp_guard(LPVOID arg) {
    (void)arg;
    if (WaitForSingleObject(g_hp_closed, HP_CLOSE_MS) == WAIT_TIMEOUT) { hp_say_late(); TerminateProcess(GetCurrentProcess(), (UINT)g_end_code); }
    return 0;
}
static bool hp_guard_on(void) {
    if (g_hp_guard) return false;
    if (!g_hp_closed) g_hp_closed = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (g_hp_closed) g_hp_guard = CreateThread(NULL, 0, hp_guard, NULL, 0, NULL);
    return g_hp_guard != NULL;
}
static void hp_guard_off(void) {
    SetEvent(g_hp_closed);
    WaitForSingleObject(g_hp_guard, INFINITE);
    CloseHandle(g_hp_guard);
    g_hp_guard = NULL;
}
#else
static int g_hp_closed[2];
static pthread_t g_hp_guard;
static bool g_hp_guarded = false;
static void hp_say_late(void) {
    char line[300];
    if (write(2, line, hp_late_line(line, sizeof line)) < 0) {}
}
static void* hp_guard(void* arg) {
    (void)arg;
    struct pollfd p = { g_hp_closed[0], POLLIN, 0 };
    if (poll(&p, 1, HP_CLOSE_MS) == 0) { hp_say_late(); _exit(g_end_code); }
    return NULL;
}
static bool hp_guard_on(void) {
    sigset_t all, was;
    if (g_hp_guarded || pipe(g_hp_closed) != 0) return false;
    fcntl(g_hp_closed[0], F_SETFD, FD_CLOEXEC);
    fcntl(g_hp_closed[1], F_SETFD, FD_CLOEXEC);
    sigfillset(&all);   /* signals stay with the program's own thread */
    pthread_sigmask(SIG_SETMASK, &all, &was);
    g_hp_guarded = pthread_create(&g_hp_guard, NULL, hp_guard, NULL) == 0;
    pthread_sigmask(SIG_SETMASK, &was, NULL);
    if (!g_hp_guarded) { close(g_hp_closed[0]); close(g_hp_closed[1]); }
    return g_hp_guarded;
}
static void hp_guard_off(void) {
    close(g_hp_closed[1]);   /* the guard sees the end of the pipe */
    pthread_join(g_hp_guard, NULL);
    close(g_hp_closed[0]);
    g_hp_guarded = false;
}
#endif

static void hp_handle_close(HuaCap* c) {
    void* p = c->ptr;
    HpOwn* o = c->own;
    c->ptr = NULL;
    c->own = NULL;
    if (!o) { c->close_fn(p); return; }
    if (o->newer) o->newer->older = o->older; else g_hp_newest = o->older;
    if (o->older) o->older->newer = o->newer;
    hp_set(&g_hp_busy, (int64_t)(intptr_t)o->where);
    bool mine = hp_guard_on();
    c->close_fn(p);
    if (mine) hp_guard_off();
    hp_add(&g_hp_open, -1);
    hp_own_free(o);
}

static void hp_close_all(void) {
    if (!g_hp_newest) return;
    fflush(stdout);   /* the guard may end the program without the usual flush */
    hp_set(&g_hp_busy, (int64_t)(intptr_t)g_hp_newest->where);
    bool mine = hp_guard_on();
    while (g_hp_newest) hp_handle_close(g_hp_newest->cap);
    if (mine) hp_guard_off();
}

/* ---- the first stop signal of a program that does not use sys.signals: it only sets a flag, the program closes its handles at its next
   call that may wait or that goes to a plugin (rt_stop_point), and then it ends by the signal as it always did. 2 seconds in all. */
#ifdef _WIN32
static HANDLE g_hp_stopped = NULL;
static BOOL WINAPI hp_on_stop(DWORD t) {
    (void)t;
    if (hp_get(&g_hp_open) == 0 || hp_swap(&g_hp_stop, 1)) return FALSE;
    ev_wake();
    if (WaitForSingleObject(g_hp_stopped, HP_CLOSE_MS) == WAIT_TIMEOUT) hp_say_late();
    return FALSE;   /* the default action ends the program */
}
static void hp_stop_install(void) {
    if (g_sig_installed) return;
    g_hp_stopped = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (g_hp_stopped) SetConsoleCtrlHandler(hp_on_stop, TRUE);
}
static void rt_stop_point(void) {
    if (!hp_get(&g_hp_stop)) return;
    hp_close_all();
    fflush(stdout);
    SetEvent(g_hp_stopped);
    Sleep(INFINITE);
}
#else
static void hp_die(int sig) {
    signal(sig, SIG_DFL);
    raise(sig);
}
static void hp_on_alarm(int sig) { (void)sig; hp_say_late(); hp_die((int)hp_get(&g_hp_stop)); _exit(1); }
static void hp_on_stop(int sig) {
    if (hp_get(&g_hp_open) == 0 || hp_swap(&g_hp_stop, sig)) { hp_die(sig); return; }
    ev_wake();
    signal(SIGALRM, hp_on_alarm);
    alarm(HP_CLOSE_MS / 1000);
}
static void hp_stop_install(void) {
    if (g_sig_installed) return;
    for (int i = 0; i < 2; i++) {
        struct sigaction sa;
        int sig = i ? SIGTERM : SIGINT;
        if (sigaction(sig, NULL, &sa) != 0 || sa.sa_handler != SIG_DFL) continue;   /* ignored (nohup) stays ignored */
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = hp_on_stop;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(sig, &sa, NULL);
    }
}
static void rt_stop_point(void) {
    int sig = (int)hp_get(&g_hp_stop);
    if (!sig) return;
    hp_close_all();
    fflush(stdout);
    hp_die(sig);
}
#endif

/* clock.sleep while a plugin's handle is open: a stop signal, which may come to another thread, must end it. False: sleep as usual. */
static bool rt_nap(int64_t ms) {
    if (hp_get(&g_hp_open) == 0) return false;
    int64_t end = rt_mono_ms() + ms;
    if (end < ms) end = INT64_MAX;
    for (;;) {
        rt_stop_point();
        int64_t left = end - rt_mono_ms();
        if (left <= 0) return true;
        if (left > 1000000000) left = 1000000000;
#ifdef _WIN32
        WaitForSingleObject(g_ev_wake, (DWORD)left);
#else
        struct pollfd p = { g_ev_wake[0], POLLIN, 0 };
        char junk[64];
        poll(&p, 1, (int)left);
        while (read(g_ev_wake[0], junk, sizeof junk) > 0) {}
#endif
    }
}

static void hp_handle_open(HuaCap* cap, HpCall* c) {
    static bool first = true;
    HpOwn* o = hp_own(c);
    if (!o) hua_fault("R809", "out of memory");
    c->own = NULL;
    if (first) { first = false; ev_wake_make(); atexit(hp_close_all); hp_stop_install(); }
    o->cap = cap;
    o->where = c->where;
    o->older = g_hp_newest;
    if (g_hp_newest) g_hp_newest->newer = o;
    g_hp_newest = o;
    cap->own = o;
    hp_add(&g_hp_open, 1);
}

HuaVal hua_hp_finish(HpCall* c, int32_t rc, int fails, int rkind, int opt, HuaVal scalar, const char* type_name, void (*close_fn)(void*), void* hptr) {
    HuaVal out;
    const char* why = NULL;
    int64_t code = 0;
    char* msg = NULL;
    int made = rc == 0 && !c->failed;
    HpPin* kept = NULL;
    hp_pins_settle(c, made && rkind == HP_R_HANDLE && hptr ? &kept : NULL);
    if (c->abi >= 2) {
        if (rkind != HP_R_HANDLE && c->own) { hp_own_free(c->own); hp_unfailable(c->where, "made an event source or a queue, but gives no handle that could own it"); }
        if (!made || !hptr) {
            if (hptr && close_fn) close_fn(hptr);
            hptr = NULL;
            hp_own_free(c->own);
            c->own = NULL;
        }
    }
    if (c->refused && !made) {
        static const char no[] = "access denied: this native plugin cannot open files in a folder limited by within() or read_only()";
        const char* wh = c->where;
        hp_call_free(c);
        if (!fails) hp_unfailable(wh, no);
        return hp_native_error_c(-4, no);
    }
    if (rc != 0 || c->failed) {
        if (c->failed) {
            code = c->code;
            size_t n = c->msg ? strlen(c->msg) : 0;
            if (c->msg && hp_text_ok(c->msg, n)) msg = c->msg; else why = "plugin error message is not valid text";
        } else {
            code = -1;
            why = "plugin failed without a message";
        }
        if (!fails) {
            char buf[600];
            snprintf(buf, sizeof buf, "failed (code %lld): %s", (long long)code, msg ? msg : (why ? why : ""));
            const char* wh = c->where;
            hp_call_free(c);
            hp_unfailable(wh, buf);
        }
        out = hp_native_error(code, msg ? msg : why, strlen(msg ? msg : why));
        if (rkind == HP_R_HANDLE && hptr && close_fn) close_fn(hptr);   /* a handle made before the failure is not leaked */
        hp_call_free(c);
        return out;
    }
    HuaVal val = hua_nothing();
    int is_absent = c->absent;
    switch (rkind) {
        case HP_R_NOTHING: break;
        case HP_R_INT: case HP_R_FLOAT: case HP_R_BOOL: val = scalar; break;
        case HP_R_TEXT:
            if (!is_absent) {
                if (c->data_n > 0 && !hp_text_ok(c->data, c->data_n)) { why = "text result is not valid text"; break; }
                val = hua_text_n(c->data ? c->data : "", c->data_n);
            }
            break;
        case HP_R_BYTES:
            if (!is_absent) val = hua_bytes_n(c->data, c->data_n);
            break;
        case HP_R_LIST_INT: case HP_R_LIST_FLOAT: case HP_R_LIST_TEXT:
            if (!is_absent) {
                if (c->bad_text) { why = "text result is not valid text"; break; }
                hp_start_list(c);
                val = c->list;
            }
            break;
        case HP_R_HANDLE:
            if (!hptr) { why = "plugin returned no handle"; code = -1; break; }
            val = make_cap(CAP_PLUGIN);
            val.as.cap->ptr = hptr;
            val.as.cap->close_fn = close_fn;
            case_cap(val.as.cap);
            val.as.cap->type_name = type_name;
            val.as.cap->pins = kept;
            if (c->abi >= 2) hp_handle_open(val.as.cap, c);
            break;
    }
    if (why) {
        const char* wh = c->where;
        hp_call_free(c);
        if (!fails) hp_unfailable(wh, why);
        return hp_native_error(code ? code : -2, why, strlen(why));
    }
    hp_call_free(c);
    if (opt) val = is_absent ? hua_absent() : hua_hold(val);
    return fails ? hua_pass(val) : val;
}

/* ---------------------------------------------------------------- handles left open by a faulted example (L1)
   hua_test_begin and hua_fuzz_begin note how many handles of each kind were ever opened; after a caught fault everything opened since is
   closed. Handles opened before the example stay as they are. */
static struct { int64_t fr, ps, ns, stream, job, resets; int wid; } g_hmark;

static void rt_handles_mark(void) {
    g_hmark.fr = g_fr_gen;
    g_hmark.ps = g_ps_gen;
    g_hmark.ns = g_ns_gen;
    g_hmark.stream = g_stream_seq;
    g_hmark.job = g_job_seq;
    g_hmark.resets = g_px_resets;
    g_hmark.wid = g_px_wid_next;
}

static void rt_handles_close_new(void) {
    for (int i = 0; i < g_fr_cap; i++) if (g_fr[i].used && g_fr[i].gen > g_hmark.fr) fr_release(&g_fr[i]);
    for (int i = 0; i < g_ps_cap; i++) if (g_ps[i]->used && g_ps[i]->gen > g_hmark.ps) ps_release(g_ps[i]);
    for (int i = 0; i < NS_SLOTS; i++) if (g_ns[i].used && g_ns[i].gen > g_hmark.ns) ns_release(i);
    for (int i = 0; i < RT_STREAMS; i++) if (g_streams[i].used && !g_streams[i].orphan && g_streams[i].seq > g_hmark.stream) rt_stream_close(&g_streams[i]);
    for (int i = 0; i < RT_JOBS; i++) if (g_jobs[i].used && g_jobs[i].seq > g_hmark.job) job_release(&g_jobs[i]);
    /* a ui.fake since the mark cleared every older window and started the ids again */
    int first = g_px_resets != g_hmark.resets ? 1 : g_hmark.wid;
    for (int i = 0; i < PX_MAXWIN; i++) if (g_px_wslot[i] >= first) hua_ui_win_close(g_px_wslot[i]);
}
