/* shim.c: the C half of watch: says what was created, changed, renamed and deleted below one folder.

   A Watch keeps a picture of the tree (name, id, size and time of every entry). The operating system only says WHERE something
   happened; those folders are then read again and compared with the picture. So the answer is the same on every system, a lost or
   doubled system event does no harm, and many writes to one file are one change.
     Windows  ReadDirectoryChangesW on the folder, always one request open (it collects between two calls)
     Linux    inotify, one watch for each folder of the tree
     macOS    FSEvents on a private mode of the calling thread's run loop
   No thread is started and nothing runs between two calls. What the system waits on (the event of `io`, the descriptor `ino`, the
   run loop source) lives in the Watch, so an event loop can wait on it later and then call hp_watch_wait(.., 0, ..).

   Links are entries of their own and are never followed, except the watched folder itself. Every folder is opened below the open
   handle of the watched one, so a link swapped in during a scan does not lead out of a folder limited by within() or read_only(). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <time.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <limits.h>
#include <CoreServices/CoreServices.h>
#else
#include <poll.h>
#include <sys/inotify.h>
#endif
#endif
#include "hua_plugin.h"

#define E_NOFOLDER (-201)   /* not there, or not a folder */
#define E_DENIED (-202)
#define E_GONE (-203)       /* the watched folder was deleted */
#define E_LIMIT (-204)      /* too many entries, or the system's own limit */
#define E_SYSTEM (-205)
#define MAX_NODES 2000000
#define QUIET_MS 40         /* after the first news, wait until it is quiet this long .. */
#define SETTLE_MS 400       /* .. but no longer than this, so a busy folder still answers */
#define BUCKETS 4096
#define MAX_WAIT_MS ((int64_t)1 << 50)   /* a longer wait is no limit: added to the clock it would overflow */

typedef struct Node {
    struct Node* parent;
    char* name;                       /* the bytes the system uses (UTF-8 on Windows) */
    struct Node** kids; int nk;       /* sorted by name */
    uint64_t dev, id; int64_t birth;  /* what stays the same in a rename; id 0: the disk has none */
    int64_t size, mtime;
    struct Node* was;                 /* a new node: the entry of the same name that it took the place of */
    struct Node* from;                /* a new node: the removed node it is, renamed */
    struct Node* to;                  /* a removed node: the new node it became */
    struct Node* hnext;               /* the removed nodes, by id */
    char* old_path;                   /* a renamed node: where it was */
    int wd;                           /* Linux: its inotify watch, -1 when none */
    char dir, dirty, removed, claimed, changed, wrote, moved, hashed, told;   /* moved: its name now means something else. wrote: the system said its contents changed */
} Node;

typedef struct { Node** a; int n, cap; } List;

typedef struct {
    Node* root;
    int nodes, all_dirty, news, gone, oom, limit, broken;
    List marked;                           /* the folders to read again */
    List added, removed, changed, dead;    /* of one scan */
    Node* bucket[BUCKETS];
#if defined(_WIN32)
    HANDLE h;
    HANDLE ev;
    OVERLAPPED io;
    int armed;
    DWORD buf[16384];                      /* 64 KB: the most a network drive takes */
#else
    int fd;
#if defined(__APPLE__)
    FSEventStreamRef stream;
    char path[PATH_MAX];
#else
    int ino;
    struct { int wd; Node* n; }* wds;      /* sorted: the kernel counts up */
    int nw, capw;
#endif
#endif
} Watch;

static int32_t fail(HpCall* c, int64_t code, const char* msg) { hp_fail(c, code, msg, -1); return 1; }

static int push(Watch* w, List* l, Node* n) {
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        Node** a = (Node**)realloc(l->a, (size_t)cap * sizeof *a);
        if (!a) { w->oom = 1; return 0; }
        l->a = a; l->cap = cap;
    }
    l->a[l->n++] = n;
    return 1;
}

static int by_name(const void* a, const void* b) { return strcmp((*(Node* const*)a)->name, (*(Node* const*)b)->name); }

static Node* new_node(Watch* w, const char* name, size_t n) {
    Node* x;
    if (w->nodes >= MAX_NODES) { w->limit = 1; return NULL; }
    x = (Node*)calloc(1, sizeof *x);
    if (x) x->name = (char*)malloc(n + 1);
    if (!x || !x->name) { free(x); w->oom = 1; return NULL; }
    memcpy(x->name, name, n); x->name[n] = 0;
    x->wd = -1;
    w->nodes++;
    return x;
}
static void unwatch(Watch* w, Node* n);
static void free_one(Watch* w, Node* n) { unwatch(w, n); free(n->name); free(n->old_path); free(n->kids); free(n); w->nodes--; }
/* trees can be deep, so this walks without calling itself: the last kid is taken off and becomes the place */
static void free_tree(Watch* w, Node* n) {
    Node* top = n->parent;
    while (n) {
        if (n->nk) { Node* k = n->kids[--n->nk]; k->parent = n; n = k; continue; }
        { Node* up = n->parent; free_one(w, n); n = up == top ? NULL : up; }
    }
}
static int kid_index(const Node* p, const Node* k) {
    int lo = 0, hi = p->nk;
    while (lo < hi) { int m = (lo + hi) / 2; if (strcmp(p->kids[m]->name, k->name) < 0) lo = m + 1; else hi = m; }
    return lo;
}
/* the next node of the tree below `top`, parents before kids */
static Node* next_node(Node* top, Node* n) {
    if (n->nk) return n->kids[0];
    while (n != top) {
        Node* p = n->parent;
        int i = kid_index(p, n) + 1;
        if (i < p->nk) return p->kids[i];
        n = p;
    }
    return NULL;
}

static Node* find_kid(const Node* d, const char* name, size_t n) {
    int lo = 0, hi = d->nk;
    while (lo < hi) {
        int m = (lo + hi) / 2, r = strncmp(d->kids[m]->name, name, n);
        if (r == 0 && d->kids[m]->name[n]) r = 1;
        if (r == 0) return d->kids[m];
        if (r < 0) lo = m + 1; else hi = m;
    }
    return NULL;
}

/* `n` is read again in the next look */
static void mark(Watch* w, Node* n) { w->news = 1; if (!n->dirty) { n->dirty = 1; push(w, &w->marked, n); } }
static void mark_tree(Watch* w, Node* top) {
    Node* n;
    for (n = top; n; n = next_node(top, n)) if (n->dir) mark(w, n);
}
#if defined(_WIN32) || defined(__APPLE__)
/* something happened in the folder `rel` ('/' between names, "" the watched one). A folder the picture does not have yet: the last
   one it has is read again, which finds it; with `deep` also everything below that one. */
static void mark_path(Watch* w, const char* rel, int deep) {
    Node* d = w->root;
    while (*rel) {
        size_t n = strcspn(rel, "/");
        Node* k = find_kid(d, rel, n);
        if (!k || !k->dir) { if (deep) mark_tree(w, d); break; }
        d = k; rel += n;
        while (*rel == '/') rel++;
    }
    mark(w, d);
}
#endif

/* the path below the watched folder, '/' between the names; NULL: out of memory */
static const Node* up(const Node* p, int before) { p = p->parent; while (before && p->from) p = p->from; return p; }
/* `before`: as it was called before the renames of this scan */
static char* path_at(const Node* n, int before) {
    size_t len = 0;
    const Node* p;
    char *s, *e;
    for (p = n; p->parent; p = up(p, before)) len += strlen(p->name) + 1;
    s = (char*)malloc(len + 1);
    if (!s) return NULL;
    if (!len) { *s = 0; return s; }
    e = s + len - 1; *e = 0;
    for (p = n; p->parent; p = up(p, before)) {
        size_t k = strlen(p->name);
        e -= k; memcpy(e, p->name, k);
        if (e > s) *--e = '/';
    }
    return s;
}
static char* path_of(const Node* n) { return path_at(n, 0); }

/* ---- the operating system: read_folder, sys_start, sys_wait, sys_stop, unwatch ---- */
static int add_entry(Watch* w, List* out, const char* name, size_t n, int dir, uint64_t dev, uint64_t id, int64_t birth, int64_t size, int64_t mtime) {
    Node* x = new_node(w, name, n);
    if (!x) return 0;
    x->dir = (char)dir; x->dev = dev; x->id = id; x->birth = birth;
    x->size = dir ? 0 : size; x->mtime = mtime;
    if (!push(w, out, x)) { free_one(w, x); return 0; }
    return 1;
}
static int64_t now_ms(void) {
#ifdef _WIN32
    return (int64_t)GetTickCount64();
#else
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
#endif
}

#if defined(_WIN32)
static void unwatch(Watch* w, Node* n) { (void)w; (void)n; }

static WCHAR* final_path(HANDLE h, size_t extra) {
    DWORD n = GetFinalPathNameByHandleW(h, NULL, 0, VOLUME_NAME_DOS);
    WCHAR* p = n ? (WCHAR*)malloc(((size_t)n + extra + 2) * sizeof(WCHAR)) : NULL;
    if (p && !GetFinalPathNameByHandleW(h, p, n + 1, VOLUME_NAME_DOS)) { free(p); p = NULL; }
    return p;
}
static HANDLE open_dir(const WCHAR* p, DWORD more) {
    return CreateFileW(p, FILE_LIST_DIRECTORY | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | more, NULL);
}
/* The folder `d` opened for reading: below the watched one as it is now called, and really there (not through a link put on the way). */
static HANDLE open_node(Watch* w, const Node* d) {
    HANDLE h = INVALID_HANDLE_VALUE;
    char* rel = path_of(d);
    int rn = rel ? MultiByteToWideChar(CP_UTF8, 0, rel, -1, NULL, 0) : 0;
    WCHAR* p = rn ? final_path(w->h, (size_t)rn + 1) : NULL;
    if (p) {
        size_t n = wcslen(p), i;
        WCHAR* real;
        if (*rel) {
            if (p[n - 1] != L'\\') p[n++] = L'\\';
            MultiByteToWideChar(CP_UTF8, 0, rel, -1, p + n, rn);
            for (i = n; p[i]; i++) if (p[i] == L'/') p[i] = L'\\';
        }
        h = open_dir(p, FILE_FLAG_OPEN_REPARSE_POINT);
        if (h != INVALID_HANDLE_VALUE) {
            real = final_path(h, 0);
            if (!real || _wcsicmp(real, p) != 0) { CloseHandle(h); h = INVALID_HANDLE_VALUE; }
            free(real);
        }
    }
    free(p); free(rel);
    return h;
}
/* 1: read; 0: it cannot be read now (the picture of it stays as it is) */
static int read_folder(Watch* w, Node* d, List* out) {
    union { FILE_ID_BOTH_DIR_INFO i; char b[65536]; }* u;
    FILE_INFO_BY_HANDLE_CLASS what = FileIdBothDirectoryRestartInfo;
    HANDLE h = open_node(w, d);
    int ok = 1;
    if (h == INVALID_HANDLE_VALUE) return 0;
    u = malloc(sizeof *u);
    if (!u) { w->oom = 1; CloseHandle(h); return 0; }
    while (ok) {
        const char* p = u->b;
        if (!GetFileInformationByHandleEx(h, what, u, sizeof *u)) { ok = GetLastError() == ERROR_NO_MORE_FILES; break; }
        what = FileIdBothDirectoryInfo;
        for (;;) {
            const FILE_ID_BOTH_DIR_INFO* e = (const FILE_ID_BOTH_DIR_INFO*)p;
            int wn = (int)(e->FileNameLength / sizeof(WCHAR));
            if (!(wn == 1 && e->FileName[0] == '.') && !(wn == 2 && e->FileName[0] == '.' && e->FileName[1] == '.')) {
                char name[1024];
                int n = WideCharToMultiByte(CP_UTF8, 0, e->FileName, wn, name, sizeof name, NULL, NULL);
                /* of a link (a name for something elsewhere) EaSize holds the reparse tag */
                int link = (e->FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && (e->EaSize & 0x20000000);
                int dir = (e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !link;
                if (n > 0 && !add_entry(w, out, name, (size_t)n, dir, 0, (uint64_t)e->FileId.QuadPart, 0, e->EndOfFile.QuadPart, e->LastWriteTime.QuadPart)) { ok = 0; break; }
            }
            if (!e->NextEntryOffset) break;
            p += e->NextEntryOffset;
        }
    }
    free(u);
    CloseHandle(h);
    return ok;
}
static int arm(Watch* w) {
    const DWORD what = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
    memset(&w->io, 0, sizeof w->io);
    w->io.hEvent = w->ev;
    ResetEvent(w->ev);
    w->armed = ReadDirectoryChangesW(w->h, w->buf, sizeof w->buf, TRUE, what, NULL, &w->io, NULL) != 0;
    return w->armed;
}
static int32_t sys_start(HpCall* c, Watch* w, const char* path, HpPin* pin) {
    BY_HANDLE_FILE_INFORMATION info;
    DWORD e;
    int n;
    WCHAR* p;
    if (pin) path = hp_pin_path(pin);
    n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    p = (WCHAR*)malloc(((size_t)n + 1) * sizeof(WCHAR));
    if (!p) return fail(c, 1, "out of memory");
    MultiByteToWideChar(CP_UTF8, 0, path, -1, p, n);
    w->h = open_dir(p, FILE_FLAG_OVERLAPPED | (pin ? FILE_FLAG_OPEN_REPARSE_POINT : 0));
    e = GetLastError();
    free(p);
    if (w->h == INVALID_HANDLE_VALUE) return e == ERROR_ACCESS_DENIED ? fail(c, E_DENIED, "Windows does not let this program read the folder") : fail(c, E_NOFOLDER, "there is no such folder");
    if (!GetFileInformationByHandle(w->h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        || (pin && (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))) return fail(c, E_NOFOLDER, "it is not a folder");
    w->ev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!w->ev || !arm(w)) return fail(c, E_SYSTEM, "this disk does not report changes");
    return 0;
}
static void sys_stop(Watch* w) {
    DWORD n;
    if (w->armed) { CancelIoEx(w->h, &w->io); GetOverlappedResult(w->h, &w->io, &n, TRUE); }
    if (w->ev) CloseHandle(w->ev);
    if (w->h != INVALID_HANDLE_VALUE) CloseHandle(w->h);
}
/* waits up to `ms` (-1: no limit) for news and marks the folders; 1: news, 0: none, -1: a signal came */
static int sys_wait(Watch* w, int64_t ms) {
    DWORD n = 0, e;
    const char* p = (const char*)w->buf;
    if (!w->armed) return 0;
    e = WaitForSingleObject(w->ev, ms < 0 ? INFINITE : ms > 0x7ffffffe ? 0x7ffffffe : (DWORD)ms);
    if (e != WAIT_OBJECT_0) return 0;
    w->armed = 0;
    if (!GetOverlappedResult(w->h, &w->io, &n, FALSE)) {
        if (GetLastError() == ERROR_NOTIFY_ENUM_DIR) n = 0; else { w->gone = 1; w->all_dirty = 1; return 1; }
    }
    if (!n) w->all_dirty = 1;   /* more happened than the buffer holds */
    while (n) {
        const FILE_NOTIFY_INFORMATION* i = (const FILE_NOTIFY_INFORMATION*)p;
        char rel[4096];
        int k = WideCharToMultiByte(CP_UTF8, 0, i->FileName, (int)(i->FileNameLength / sizeof(WCHAR)), rel, sizeof rel - 1, NULL, NULL);
        char *s, *cut = NULL;
        if (k <= 0) w->all_dirty = 1;
        else {
            rel[k] = 0;
            for (s = rel; *s; s++) if (*s == '\\') { *s = '/'; cut = s; }
            if (cut) *cut = 0; else *rel = 0;
            mark_path(w, rel, strchr(rel, '~') != NULL);   /* a ~ can be a short name (PROGRA~1), which the picture does not know */
        }
        if (!i->NextEntryOffset) break;
        p += i->NextEntryOffset;
    }
    if (!arm(w)) { w->gone = 1; w->all_dirty = 1; }
    return 1;
}

#else   /* Linux and macOS */

#define DIR_FLAGS (O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NONBLOCK)
/* the folder `d`, one name after the other from the watched one, no link followed; -1 when it cannot be opened now */
static int open_node(Watch* w, const Node* d) {
    int fd, depth = 0, i;
    const Node* p;
    const Node** way;
    for (p = d; p->parent; p = p->parent) depth++;
    if (!depth) return openat(w->fd, ".", DIR_FLAGS);
    way = (const Node**)malloc((size_t)depth * sizeof *way);
    if (!way) { w->oom = 1; return -1; }
    for (p = d, i = depth; i > 0; p = p->parent) way[--i] = p;
    fd = w->fd;
    for (i = 0; i < depth; i++) {
        int next = openat(fd, way[i]->name, DIR_FLAGS | O_NOFOLLOW);
        if (fd != w->fd) close(fd);
        fd = next;
        if (fd < 0) break;
    }
    free(way);
    return fd;
}

#if defined(__APPLE__)
static void unwatch(Watch* w, Node* n) { (void)w; (void)n; }
static int watch_dir(Watch* w, Node* d, int fd) { (void)w; (void)d; (void)fd; return 1; }
#else
static int wd_at(const Watch* w, int wd) {
    int lo = 0, hi = w->nw;
    while (lo < hi) { int m = (lo + hi) / 2; if (w->wds[m].wd < wd) lo = m + 1; else hi = m; }
    return lo;
}
static void wd_set(Watch* w, int wd, Node* n) {
    int i = wd_at(w, wd);
    if (i < w->nw && w->wds[i].wd == wd) w->wds[i].n = n;
}
static void unwatch(Watch* w, Node* n) {
    if (n->wd < 0) return;
    wd_set(w, n->wd, NULL);
    inotify_rm_watch(w->ino, n->wd);   /* fails when the folder is deleted: the kernel has done it */
    n->wd = -1;
}
/* the watch must be there before the folder is read, or what happens in between is missed */
static int watch_dir(Watch* w, Node* d, int fd) {
    const uint32_t what = IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO | IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | IN_ONLYDIR;
    char link[40];
    int wd, i;
    if (d->wd >= 0) return 1;
    snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
    wd = inotify_add_watch(w->ino, link, what);
    if (wd < 0) {   /* a folder below the watched one that refuses is read all the same */
        if (errno == ENOSPC || errno == ENOMEM) w->limit = 1; else if (!d->parent) w->broken = 1;
        return !w->limit && !w->broken;
    }
    i = wd_at(w, wd);
    if (i < w->nw && w->wds[i].wd == wd) {   /* the same folder at its old place: the picture is corrected in this scan */
        if (w->wds[i].n) w->wds[i].n->wd = -1;
        w->wds[i].n = d;
        d->wd = wd;
        return 1;
    }
    if (w->nw == w->capw) {
        int from, to = 0;
        for (from = 0; from < w->nw; from++) if (w->wds[from].n) w->wds[to++] = w->wds[from];
        w->nw = to;
        if (to * 2 >= w->capw) {
            int cap = w->capw ? w->capw * 2 : 64;
            void* a = realloc(w->wds, (size_t)cap * sizeof *w->wds);
            if (!a) { w->oom = 1; inotify_rm_watch(w->ino, wd); return 0; }
            w->wds = a; w->capw = cap;
        }
        i = wd_at(w, wd);
    }
    memmove(w->wds + i + 1, w->wds + i, (size_t)(w->nw - i) * sizeof *w->wds);
    w->wds[i].wd = wd; w->wds[i].n = d; w->nw++;
    d->wd = wd;
    return 1;
}
#endif

static int entry_facts(Watch* w, List* out, int fd, const char* name) {
#if defined(__APPLE__)
    struct stat s;
    if (fstatat(fd, name, &s, AT_SYMLINK_NOFOLLOW) != 0) return 1;   /* gone again */
    return add_entry(w, out, name, strlen(name), S_ISDIR(s.st_mode), (uint64_t)s.st_dev, (uint64_t)s.st_ino, 0, (int64_t)s.st_size,
                     (int64_t)s.st_mtimespec.tv_sec * 1000000000 + s.st_mtimespec.tv_nsec);
#else
    struct statx s;
    int64_t birth;
    if (statx(fd, name, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT, STATX_BASIC_STATS | STATX_BTIME, &s) != 0) return 1;
    birth = s.stx_mask & STATX_BTIME ? (int64_t)s.stx_btime.tv_sec * 1000000000 + s.stx_btime.tv_nsec : 0;
    return add_entry(w, out, name, strlen(name), S_ISDIR(s.stx_mode), (uint64_t)s.stx_dev_major << 32 | s.stx_dev_minor, (uint64_t)s.stx_ino, birth,
                     (int64_t)s.stx_size, (int64_t)s.stx_mtime.tv_sec * 1000000000 + s.stx_mtime.tv_nsec);
#endif
}
static int read_folder(Watch* w, Node* d, List* out) {
    int fd = open_node(w, d), ok = 1;
    DIR* dir;
    struct dirent* e;
    if (fd < 0) return 0;
    if (!watch_dir(w, d, fd)) { close(fd); return 0; }
    dir = fdopendir(fd);
    if (!dir) { close(fd); return 0; }
    while (ok) {
        errno = 0;
        e = readdir(dir);
        if (!e) { ok = errno == 0; break; }
        if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0) continue;
        ok = entry_facts(w, out, fd, e->d_name);
    }
    closedir(dir);
    return ok;
}
static int32_t open_root(HpCall* c, Watch* w, const char* path, HpPin* pin) {
    w->fd = pin ? openat(hp_pin_dirfd(pin), hp_pin_name(pin), DIR_FLAGS | O_NOFOLLOW) : open(path, DIR_FLAGS);
    if (w->fd >= 0) return 0;
    if (errno == EACCES || errno == EPERM) return fail(c, E_DENIED, "the system does not let this program read the folder");
    if (errno == ENOENT) return fail(c, E_NOFOLDER, "there is no such folder");
    if (errno == ENOTDIR || errno == ELOOP) return fail(c, E_NOFOLDER, "it is not a folder");
    return fail(c, E_SYSTEM, "the folder cannot be opened");
}

#if defined(__APPLE__)
static void on_events(ConstFSEventStreamRef s, void* info, size_t n, void* paths, const FSEventStreamEventFlags* flags, const FSEventStreamEventId* ids) {
    Watch* w = (Watch*)info;
    char** p = (char**)paths;
    size_t i, k = strlen(w->path);
    (void)s; (void)ids;
    if (k == 1) k = 0;   /* the watched folder is / */
    for (i = 0; i < n; i++) {
        char rel[PATH_MAX];
        size_t m = strlen(p[i]);
        while (m > k && p[i][m - 1] == '/') m--;
        if (m < k || strncmp(p[i], w->path, k) != 0 || (m > k && p[i][k] != '/') || m - k >= sizeof rel) { w->all_dirty = w->news = 1; continue; }
        if (m > k) { memcpy(rel, p[i] + k + 1, m - k - 1); rel[m - k - 1] = 0; } else *rel = 0;
        if (flags[i] & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagRootChanged | kFSEventStreamEventFlagMount | kFSEventStreamEventFlagUnmount)) w->all_dirty = 1;
        mark_path(w, rel, 1);
    }
}
#define MODE CFSTR("hooah.watch")
static int32_t sys_start(HpCall* c, Watch* w, const char* path, HpPin* pin) {
    FSEventStreamContext ctx;
    CFStringRef s;
    CFArrayRef a;
    int32_t r = open_root(c, w, path, pin);
    if (r) return r;
    if (fcntl(w->fd, F_GETPATH, w->path) != 0) return fail(c, E_SYSTEM, "macOS does not say where the folder is");
    memset(&ctx, 0, sizeof ctx);
    ctx.info = w;
    s = CFStringCreateWithFileSystemRepresentation(NULL, w->path);
    a = s ? CFArrayCreate(NULL, (const void**)&s, 1, &kCFTypeArrayCallBacks) : NULL;
    if (a) w->stream = FSEventStreamCreate(NULL, on_events, &ctx, a, kFSEventStreamEventIdSinceNow, 0.02, kFSEventStreamCreateFlagNoDefer | kFSEventStreamCreateFlagWatchRoot);
    if (a) CFRelease(a);
    if (s) CFRelease(s);
    if (!w->stream) return fail(c, E_SYSTEM, "macOS does not report changes of this folder");
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    FSEventStreamScheduleWithRunLoop(w->stream, CFRunLoopGetCurrent(), MODE);   /* the successor needs a dispatch queue: a thread */
#pragma clang diagnostic pop
    if (!FSEventStreamStart(w->stream)) { FSEventStreamInvalidate(w->stream); FSEventStreamRelease(w->stream); w->stream = NULL; return fail(c, E_SYSTEM, "macOS does not report changes of this folder"); }
    return 0;
}
static void sys_stop(Watch* w) {
    if (w->stream) { FSEventStreamStop(w->stream); FSEventStreamInvalidate(w->stream); FSEventStreamRelease(w->stream); }
    if (w->fd >= 0) close(w->fd);
}
static int root_gone(const Watch* w) {
    struct stat a, b;
    return fstat(w->fd, &a) != 0 || lstat(w->path, &b) != 0 || a.st_ino != b.st_ino || a.st_dev != b.st_dev;
}
/* All watchers of a thread share the mode, so this can take in the events of another one: that one's `news` stays set until it waits
   itself. One run handles one source; at the end of the time what is ready is still taken, or another watcher's events would hide ours. */
static int sys_wait(Watch* w, int64_t ms) {
    int64_t end = now_ms() + ms;
    for (;;) {
        int64_t left = w->news ? 0 : ms < 0 ? 3600000 : end - now_ms();
        SInt32 r = CFRunLoopRunInMode(MODE, left > 0 ? (double)left / 1000.0 : 0.0, true);
        if (w->news) { w->news = 0; if (root_gone(w)) { w->gone = 1; w->all_dirty = 1; } return 1; }
        if (ms >= 0 && now_ms() >= end && r != kCFRunLoopRunHandledSource) return 0;
    }
}
#else
static int32_t sys_start(HpCall* c, Watch* w, const char* path, HpPin* pin) {
    int32_t r = open_root(c, w, path, pin);
    if (r) return r;
    w->ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (w->ino < 0) return fail(c, E_LIMIT, "Linux allows no more watchers for this user (fs.inotify.max_user_instances)");
    if (access("/proc/self/fd", F_OK) != 0) return fail(c, E_SYSTEM, "watching a folder needs /proc");
    return 0;
}
static void sys_stop(Watch* w) {
    if (w->ino >= 0) close(w->ino);
    if (w->fd >= 0) close(w->fd);
    free(w->wds);
}
static int take_events(Watch* w, int ms) {
    union { struct inotify_event e; char b[65536]; } u;
    struct pollfd p;
    ssize_t n;
    int r, any = 0;
    p.fd = w->ino; p.events = POLLIN; p.revents = 0;
    r = poll(&p, 1, ms);
    if (r < 0) return errno == EINTR ? -1 : 0;
    while (r > 0 && (n = read(w->ino, &u, sizeof u)) > 0) {
        const char* at = u.b;
        while (at < u.b + n) {
            const struct inotify_event* e = (const struct inotify_event*)at;
            at += sizeof *e + e->len;
            any = 1;
            if (e->mask & IN_Q_OVERFLOW) { w->all_dirty = 1; continue; }
            {
                int i = wd_at(w, e->wd);
                Node* d = i < w->nw && w->wds[i].wd == e->wd ? w->wds[i].n : NULL;
                if (!d) continue;
                if (e->mask & IN_UNMOUNT && !d->parent) { w->gone = 1; w->all_dirty = 1; }
                if (e->mask & IN_IGNORED) { d->wd = -1; w->wds[i].n = NULL; continue; }
                mark(w, d);
                if (e->len) {   /* two writes can fall into one tick of the file's clock, so a write is noted here */
                    Node* k = find_kid(d, e->name, strlen(e->name));
                    if (k && e->mask & (IN_MOVED_FROM | IN_MOVED_TO | IN_CREATE | IN_DELETE)) k->moved = 1;
                    if (k && e->mask & IN_MODIFY && !k->moved) k->wrote = 1;
                }
            }
        }
        if (n < (ssize_t)sizeof u / 2) break;
    }
    return any;
}
/* The open descriptor keeps a deleted folder alive, so inotify never says that it was deleted: that is asked, once a second. */
static int sys_wait(Watch* w, int64_t ms) {
    int64_t end = now_ms() + ms;
    for (;;) {
        int64_t left = ms < 0 ? 1000 : end - now_ms();
        struct stat s;
        int r = take_events(w, left > 1000 ? 1000 : left < 0 ? 0 : (int)left);
        if (!w->gone && (fstat(w->fd, &s) != 0 || s.st_nlink == 0)) { w->gone = 1; w->all_dirty = 1; r = 1; }
        if (r || (ms >= 0 && now_ms() >= end)) return r;
    }
}
#endif
#endif

/* ---- the picture compared with the disk ---- */
static unsigned bucket_of(const Node* n) { return (unsigned)((n->id * 0x9E3779B97F4A7C15u ^ n->dev) >> 40) % BUCKETS; }

/* is `d` still in the picture, no folder above it taken out? */
static int in_place(const Node* d) { for (; d; d = d->parent) if (d->removed) return 0; return 1; }

/* `n` and everything below it is no longer where it was */
static void take_out(Watch* w, Node* n) {
    Node* k;
    n->removed = 1;
    if (!push(w, &w->removed, n)) return;
    for (k = n; k; k = next_node(n, k))
        if (k->id && !k->hashed) { unsigned b = bucket_of(k); k->hnext = w->bucket[b]; w->bucket[b] = k; k->hashed = 1; }
}
/* the removed node that `n` is, under a new name */
static Node* find_removed(Watch* w, const Node* n) {
    Node* k;
    if (!n->id) return NULL;
    for (k = w->bucket[bucket_of(n)]; k; k = k->hnext) {
        if (k->claimed || k->id != n->id || k->dev != n->dev || k->dir != n->dir) continue;
        if (in_place(k)) continue;   /* it moved along with a renamed folder, so `n` is another name for the same file */
#if !defined(_WIN32) && !defined(__APPLE__)
        /* Linux gives the number of a deleted file to the next new one, so the time it was made must agree too; a disk that does
           not keep that time: the size and the time of the last write */
        if (k->birth != n->birth || (!k->birth && (k->size != n->size || k->mtime != n->mtime))) continue;
#endif
        return k;
    }
    return NULL;
}

/* reads folder `d` again: new entries go to w->added, missing ones to w->removed, others are brought up to date */
static void scan(Watch* w, Node* d) {
    List now = { NULL, 0, 0 };
    Node** old = d->kids;
    int no = d->nk, i = 0, j = 0;
    d->dirty = 0;
    if (!read_folder(w, d, &now) || w->oom || w->limit) {
        for (i = 0; i < now.n; i++) free_one(w, now.a[i]);
        free(now.a);
        return;
    }
    if (now.n) qsort(now.a, (size_t)now.n, sizeof *now.a, by_name);
    d->kids = now.a; d->nk = now.n;
    /* the old kids leave one by one; until the end `d` already has the new list, so a node taken out keeps only its parent pointer */
    while (i < no || j < now.n) {
        int r = i >= no ? 1 : j >= now.n ? -1 : strcmp(old[i]->name, now.a[j]->name);
        Node* o = r <= 0 ? old[i++] : NULL;
        Node* n = r >= 0 ? now.a[j] : NULL;
        if (n) n->parent = d;
        if (o && n && o->dir == n->dir && o->id == n->id && o->dev == n->dev) {   /* the same one */
            if (!o->dir && !o->changed && (o->wrote || o->size != n->size || o->mtime != n->mtime)) { o->changed = 1; push(w, &w->changed, o); }
            o->size = n->size; o->mtime = n->mtime; o->wrote = o->moved = 0;
            o->birth = n->birth;
            now.a[j++] = o;
            free_one(w, n);
            continue;
        }
        if (o) take_out(w, o);
        if (n) { n->was = o; push(w, &w->added, n); j++; }
    }
    free(old);
}

static void claim(Watch* w, Node* n, Node* from) {
    int i;
    Node* k;
    from->claimed = 1; from->to = n;
    n->from = from;
    n->old_path = path_of(from);
    if (!n->old_path) w->oom = 1;
    if (!n->dir) return;
    /* the picture of what is in the folder moves with it */
    for (i = 0; i < n->nk; i++) free_tree(w, n->kids[i]);
    free(n->kids);
    n->kids = from->kids; n->nk = from->nk;
    from->kids = NULL; from->nk = 0;
    for (i = 0; i < n->nk; i++) n->kids[i]->parent = n;
#if !defined(_WIN32) && !defined(__APPLE__)
    if (from->wd >= 0) { n->wd = from->wd; wd_set(w, n->wd, n); from->wd = -1; }
#endif
    scan(w, n);
    for (k = n; k; k = next_node(n, k)) if (k->dir && k->dirty) scan(w, k);
}

static void send_path(HpCall* c, const char* p) {
    /* a name on Linux can hold any bytes: each one that is not UTF-8 goes out as U+FFFD */
    const unsigned char* s = (const unsigned char*)p;
    size_t n = strlen(p), i = 0, o = 0;
    char* out = (char*)malloc(n * 3 + 1);
    if (!out) { hp_push_text(c, "", 0); return; }
    while (i < n) {
        unsigned b = s[i];
        size_t k = b < 0x80 ? 1 : b >= 0xc2 && b < 0xe0 ? 2 : b >= 0xe0 && b < 0xf0 ? 3 : b >= 0xf0 && b < 0xf5 ? 4 : 0, j;
        for (j = 1; j < k && i + j < n && (s[i + j] & 0xc0) == 0x80; j++) { }
        if (!k || j < k || (b == 0xe0 && s[i + 1] < 0xa0) || (b == 0xed && s[i + 1] > 0x9f) || (b == 0xf0 && s[i + 1] < 0x90) || (b == 0xf4 && s[i + 1] > 0x8f)) {
            memcpy(out + o, "\xef\xbf\xbd", 3); o += 3; i++;
        } else { memcpy(out + o, s + i, k); o += k; i += k; }
    }
    hp_push_text(c, out, (int64_t)o);
    free(out);
}
/* one event: three texts, its kind, the path, and the old path of a rename ("" else) */
static void send(HpCall* c, Watch* w, const char* kind, const Node* n, const char* old) {
    char* p = path_at(n, *kind == 'd');
    if (!p) { w->oom = 1; return; }
    hp_push_text(c, kind, 1);
    send_path(c, p);
    send_path(c, old ? old : "");
    free(p);
}

/* deleted things, the contents of a folder before the folder */
static int send_deleted(HpCall* c, Watch* w, Node* top) {
    int i, n;
    Node* k;
    for (k = top; k; k = next_node(top, k)) if (!k->claimed && !push(w, &w->dead, k)) return 0;
    n = w->dead.n;
    for (i = n - 1; i >= 0; i--) send(c, w, "d", w->dead.a[i], NULL);
    w->dead.n = 0;
    return n;
}

/* A rename is sent after the one that made its new name free, so the list can be followed from the start to the end. In a ring (two
   files that swapped names) no order does that: each name then has new contents. */
static int send_renamed(HpCall* c, Watch* w, Node* n) {
    int ring = 0;
    if (n->told == 1) return 1;
    if (n->told) return 0;
    n->told = 1;
    if (n->was && n->was->to) ring = send_renamed(c, w, n->was->to);
    n->told = 2;
    if (ring && !n->dir) { send(c, w, "m", n, NULL); return 1; }
    send(c, w, "r", n, n->old_path);
    if (!n->dir && (n->from->wrote || n->size != n->from->size || n->mtime != n->from->mtime)) send(c, w, "m", n, NULL);
    return 0;
}

/* reads every marked folder again and sends what is different; returns how many events */
static int look(HpCall* c, Watch* w, int quiet) {
    int i, sent = 0;
    Node* n;
    if (w->all_dirty) mark_tree(w, w->root);
    w->all_dirty = 0;
    /* a marked folder that was taken out is read when it turns up under another name (claim) */
    for (i = 0; i < w->marked.n && !w->oom && !w->limit; i++) if (w->marked.a[i]->dirty && in_place(w->marked.a[i])) scan(w, w->marked.a[i]);
    for (i = 0; i < w->added.n && !w->oom && !w->limit; i++) {   /* the list grows while it is read */
        Node* from;
        n = w->added.a[i];
        if (!in_place(n)) continue;
        from = quiet ? NULL : find_removed(w, n);
        if (from) claim(w, n, from);
        else if (n->dir) scan(w, n);
    }
    if (!quiet && !w->oom && !w->limit) {
        for (i = 0; i < w->added.n; i++) {   /* a file put in the place of another: the name has new contents */
            n = w->added.a[i];
            if (!n->from && n->was && !n->dir && !n->was->dir && !n->was->claimed) { n->was->claimed = 1; n->changed = 2; }
        }
        for (i = 0; i < w->removed.n; i++) sent += send_deleted(c, w, w->removed.a[i]);
        for (i = 0; i < w->added.n; i++) if (w->added.a[i]->from) { send_renamed(c, w, w->added.a[i]); sent++; }
        for (i = 0; i < w->added.n; i++) { n = w->added.a[i]; if (!n->from) { send(c, w, n->changed == 2 ? "m" : "c", n, NULL); sent++; } }
        for (i = 0; i < w->changed.n; i++) if (in_place(w->changed.a[i])) { send(c, w, "m", w->changed.a[i], NULL); sent++; }
    }
    for (i = 0; i < w->changed.n; i++) w->changed.a[i]->changed = 0;
    for (i = 0; i < w->added.n; i++) { n = w->added.a[i]; n->from = NULL; n->was = NULL; n->changed = n->told = 0; free(n->old_path); n->old_path = NULL; }
    for (i = 0; i < w->removed.n; i++) free_tree(w, w->removed.a[i]);
    w->marked.n = w->added.n = w->removed.n = w->changed.n = w->news = 0;
    memset(w->bucket, 0, sizeof w->bucket);
    return sent;
}

/* ---- the rules ---- */
void hp_watch_Folder_close(void* h) {
    Watch* w = (Watch*)h;
    if (w->root) free_tree(w, w->root);
    sys_stop(w);
    free(w->marked.a); free(w->added.a); free(w->removed.a); free(w->changed.a); free(w->dead.a);
    free(w);
}

static int32_t trouble(HpCall* c, Watch* w) {
    if (w->oom) return fail(c, 1, "out of memory");
    if (w->limit && w->nodes >= MAX_NODES) return fail(c, E_LIMIT, "there are more than 2000000 files and folders in it");
    if (w->limit) return fail(c, E_LIMIT, "Linux allows no more watched folders for this user (fs.inotify.max_user_watches)");
    if (w->broken) return fail(c, E_SYSTEM, "Linux does not report changes of this folder");
    return 0;
}

int32_t hp_watch_open(HpCall* c, const char* path, int32_t writable, void** out) {
    HpPin* pin = hp_pin_take(c, path);
    Watch* w = (Watch*)calloc(1, sizeof(Watch));
    int32_t r;
    (void)writable;
    if (!w) { hp_pin_free(pin); return fail(c, 1, "out of memory"); }
#if defined(_WIN32)
    w->h = INVALID_HANDLE_VALUE;
#else
    w->fd = -1;
#if !defined(__APPLE__)
    w->ino = -1;
#endif
#endif
    r = sys_start(c, w, path, pin);
    hp_pin_free(pin);   /* the open handle holds the folder from here on */
    if (!r) {
        w->root = new_node(w, "", 0);
        if (w->root) { w->root->dir = 1; mark(w, w->root); look(c, w, 1); }
        r = trouble(c, w);
    }
    if (r) { hp_watch_Folder_close(w); return 1; }
    *out = w;
    return 0;
}

int32_t hp_watch_wait(HpCall* c, void* h, int64_t ms) {
    Watch* w = (Watch*)h;
    int64_t end;
    if (ms > MAX_WAIT_MS) ms = -1;
    end = now_ms() + ms;
    for (;;) {
        int64_t left = ms < 0 ? -1 : end - now_ms(), until;
        int r;
        if (w->gone) return fail(c, E_GONE, "the watched folder is gone");
        if (ms >= 0 && left < 0) left = 0;
        r = sys_wait(w, left);
        if (r <= 0) return 0;
        until = now_ms() + SETTLE_MS;
        while (ms != 0 && now_ms() < until && sys_wait(w, QUIET_MS) > 0) { }
        r = look(c, w, 0);
        if (trouble(c, w)) return 1;
        if (r) return 0;
        if (ms >= 0 && now_ms() >= end && !w->gone) return 0;
    }
}
