/* shim.c: the C half of serial: serial ports through the system's own calls.
     Linux    termios2 (any speed) and the tty ioctls; the ports from /sys/class/tty
     macOS    termios and IOSSIOSPEED; the ports from IOKit, loaded with dlopen (it is not on Hooah's list of libraries)
     Windows  the comm calls, overlapped; the ports from the registry
   Each open port has one thread, asleep until `watch` asks for an event: it waits until there is something to read, posts once
   and sleeps again until the program has read. It never touches the port's bytes. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <signal.h>
#include <pthread.h>
#ifdef __APPLE__
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/serial/IOSerialKeys.h>
#include <IOKit/serial/ioss.h>
#include <dlfcn.h>
#else
#include <sys/ioctl.h>
#include <asm/ioctls.h>   /* TCGETS2: musl's sys/ioctl.h does not bring it */
#include <asm/termbits.h>
#include <poll.h>
#include <dirent.h>
#include <limits.h>
#endif
#endif
#include "hua_plugin.h"

#define E_NOPORT (-301)
#define E_BUSY (-302)
#define E_DENIED (-303)
#define E_CONFIG (-304)
#define E_GONE (-305)
#define E_CLOSED (-306)
#define E_UNSUPPORTED (-307)
#define E_SYSTEM (-308)
#define CLOSE_MS 1000          /* what `close` waits for bytes still to be sent */
#define MAX_READ 1048576

typedef struct {
#ifdef _WIN32
    HANDLE h, rev, wev;        /* the port; the events of a read and of a write */
    HANDLE arm, quit, thread;
    int dtr, rts, rtscts;
#else
    int fd;
    int wake[2];               /* to the thread: 'a' wait for bytes, 'q' end */
    pthread_t thread;
    int rtscts;
#endif
    HpSource* src;
    int running, watched, gone, closed;
} Device;

static int32_t fail(HpCall* c, int64_t code, const char* msg) { hp_fail(c, code, msg, -1); return 1; }

/* a Text from bytes the system gave: what is not UTF-8 becomes '?' */
static void push_clean(HpCall* c, const char* s) {
    char out[512];
    const unsigned char* p = (const unsigned char*)s;
    size_t o = 0;
    while (*p && o + 4 < sizeof out) {
        size_t k = *p < 0x80 ? 1 : *p >= 0xc2 && *p < 0xe0 ? 2 : *p >= 0xe0 && *p < 0xf0 ? 3 : *p >= 0xf0 && *p < 0xf5 ? 4 : 0, j;
        for (j = 1; j < k && (p[j] & 0xc0) == 0x80; j++) { }
        if (!k || j < k || (*p == 0xe0 && p[1] < 0xa0) || (*p == 0xed && p[1] > 0x9f) || (*p == 0xf0 && p[1] < 0x90) || (*p == 0xf4 && p[1] > 0x8f)) { out[o++] = '?'; p++; }
        else { memcpy(out + o, p, k); o += k; p += k; }
    }
    while (o && (out[o - 1] == '\n' || out[o - 1] == ' ')) o--;
    hp_push_text(c, out, (int64_t)o);
}
static void push_port(HpCall* c, const char* path, const char* what, const char* maker, const char* serial, long vid, long pid) {
    char n[24];
    push_clean(c, path); push_clean(c, what); push_clean(c, maker); push_clean(c, serial);
    if (vid < 0) n[0] = 0; else snprintf(n, sizeof n, "%ld", vid);
    hp_push_text(c, n, -1);
    if (pid < 0) n[0] = 0; else snprintf(n, sizeof n, "%ld", pid);
    hp_push_text(c, n, -1);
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
static void nap(int ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec t = { 0, (long)ms * 1000000 };
    nanosleep(&t, NULL);
#endif
}
/* the end of a wait of `ms` (-1: none) and what is left of it */
static int64_t deadline(int64_t ms) { return ms < 0 ? -1 : now_ms() + (ms > 0x7fffffff ? 0x7fffffff : ms); }
static int left_of(int64_t end) {
    int64_t l;
    if (end < 0) return -1;
    l = end - now_ms();
    return l < 0 ? 0 : l > 0x7fffffff ? 0x7fffffff : (int)l;
}

#ifndef _WIN32
/* ---- Linux and macOS ---- */

static int32_t gone(HpCall* c, Device* d) { d->gone = 1; return fail(c, E_GONE, "the device is gone"); }
static int lost(int e) { return e == EIO || e == ENXIO || e == ENODEV; }

/* waits until `fd` can be read (or written) or `other` can be read; bit 1: fd, bit 2: other; -1: a signal or an error */
static int wait_for(int fd, int writing, int other, int ms) {
#ifdef __APPLE__
    /* poll() of macOS does not serve devices */
    fd_set r, w;
    struct timeval t;
    int top = fd > other ? fd : other;
    FD_ZERO(&r); FD_ZERO(&w);
    if (fd >= 0) FD_SET(fd, writing ? &w : &r);
    if (other >= 0) FD_SET(other, &r);
    t.tv_sec = ms / 1000; t.tv_usec = (ms % 1000) * 1000;
    if (select(top + 1, &r, &w, NULL, ms < 0 ? NULL : &t) < 0) return -1;
    return (fd >= 0 && (FD_ISSET(fd, &r) || FD_ISSET(fd, &w)) ? 1 : 0) | (other >= 0 && FD_ISSET(other, &r) ? 2 : 0);
#else
    struct pollfd p[2];
    p[0].fd = fd; p[0].events = writing ? POLLOUT : POLLIN; p[0].revents = 0;
    p[1].fd = other; p[1].events = POLLIN; p[1].revents = 0;
    if (poll(p, 2, ms) < 0) return -1;
    return (p[0].revents ? 1 : 0) | (p[1].revents ? 2 : 0);
#endif
}

static void* events(void* arg) {
    Device* d = (Device*)arg;
    int armed = 0;
    for (;;) {
        int r = wait_for(armed ? d->fd : -1, 0, d->wake[0], -1);
        if (r < 0) { if (errno == EINTR) continue; return NULL; }
        if (r & 2) {
            char b[64];
            ssize_t n = read(d->wake[0], b, sizeof b), i;
            if (n == 0) return NULL;
            for (i = 0; i < n; i++) { if (b[i] == 'q') return NULL; armed = 1; }
        }
        if (armed && (r & 1)) { armed = 0; hp_source_post(d->src, 1); }
    }
}
static void tell(Device* d, char what) { while (write(d->wake[1], &what, 1) < 0 && errno == EINTR) { } }

static int start_thread(Device* d) {
    sigset_t all, old;
    int ok;
    if (pipe(d->wake) != 0) { d->wake[0] = d->wake[1] = -1; return 0; }
    fcntl(d->wake[0], F_SETFD, FD_CLOEXEC); fcntl(d->wake[1], F_SETFD, FD_CLOEXEC);
    fcntl(d->wake[1], F_SETFL, O_NONBLOCK);
#ifdef __APPLE__
    if (d->wake[0] >= FD_SETSIZE) return 0;
#endif
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, &old);   /* signals are for the program's own thread */
    ok = pthread_create(&d->thread, NULL, events, d) == 0;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    return ok;
}

static int unsent(Device* d) {
    int n = 0;
    return ioctl(d->fd, TIOCOUTQ, &n) == 0 ? n : 0;
}

static void shut(Device* d) {
    if (d->closed) return;
    d->closed = 1;
    if (d->running) { tell(d, 'q'); pthread_join(d->thread, NULL); d->running = 0; }
    if (d->wake[0] >= 0) close(d->wake[0]);
    if (d->wake[1] >= 0) close(d->wake[1]);
    if (d->fd >= 0) {
        if (!d->gone) {
            int64_t end = now_ms() + CLOSE_MS;
            while (unsent(d) > 0 && now_ms() < end) nap(5);
            if (unsent(d) > 0) {   /* or close() could wait half a minute for a device that takes nothing */
#ifdef __APPLE__
                tcflush(d->fd, TCOFLUSH);
#else
                ioctl(d->fd, TCFLSH, TCOFLUSH);
#endif
            }
            ioctl(d->fd, TIOCNXCL);
        }
        close(d->fd);
    }
}

#ifdef __APPLE__
/* 0, or the error code; *why says it */
static int setup(int fd, int64_t baud, int64_t bits, int64_t parity, int64_t stop, int64_t flow, const char** why) {
    static const long rates[] = { 50, 75, 110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 7200, 9600, 14400, 19200, 28800, 38400, 57600, 76800, 115200, 230400 };
    struct termios old, t, got;
    const tcflag_t shape = CSIZE | PARENB | CSTOPB | CCTS_OFLOW | CRTS_IFLOW;
    size_t i;
    int own = 1;
    if (tcgetattr(fd, &old) != 0) { *why = "it is not a serial port"; return E_NOPORT; }
    if (parity > 2) { *why = "macOS has no mark or space parity"; return E_CONFIG; }
    t = old;
    t.c_iflag = IGNBRK | (parity ? INPCK : 0) | (flow == 2 ? IXON | IXOFF : 0);
    t.c_oflag = 0; t.c_lflag = 0;
    t.c_cflag = (old.c_cflag & HUPCL) | CREAD | CLOCAL | (bits == 5 ? CS5 : bits == 6 ? CS6 : bits == 7 ? CS7 : CS8)
              | (stop == 2 ? CSTOPB : 0) | (parity ? PARENB : 0) | (parity == 2 ? PARODD : 0) | (flow == 1 ? CCTS_OFLOW | CRTS_IFLOW : 0);
    t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0; t.c_cc[VSTART] = 0x11; t.c_cc[VSTOP] = 0x13;
    for (i = 0; i < sizeof rates / sizeof *rates; i++) if (rates[i] == baud) own = 0;
    cfsetispeed(&t, own ? B9600 : (speed_t)baud); cfsetospeed(&t, own ? B9600 : (speed_t)baud);
    if (tcsetattr(fd, TCSANOW, &t) != 0) { *why = "the port does not take these settings"; return E_CONFIG; }
    if (own) { speed_t s = (speed_t)baud; if (ioctl(fd, IOSSIOSPEED, &s) != 0) { tcsetattr(fd, TCSANOW, &old); *why = "the port does not take this speed"; return E_CONFIG; } }
    if (tcgetattr(fd, &got) != 0 || (got.c_cflag & shape) != (t.c_cflag & shape) || (parity && (got.c_cflag & PARODD) != (t.c_cflag & PARODD))) {
        tcsetattr(fd, TCSANOW, &old); *why = "the port does not take these settings"; return E_CONFIG;
    }
    return 0;
}
static void drop_input(int fd) { tcflush(fd, TCIFLUSH); }
#else
static int setup(int fd, int64_t baud, int64_t bits, int64_t parity, int64_t stop, int64_t flow, const char** why) {
    struct termios2 old, t, got;
    const tcflag_t shape = CSIZE | PARENB | CSTOPB | CRTSCTS, kind = PARODD | CMSPAR;
    int64_t off;
    if (ioctl(fd, TCGETS2, &old) != 0) { *why = "it is not a serial port"; return E_NOPORT; }
    t = old;
    t.c_iflag = IGNBRK | (parity ? INPCK : 0) | (flow == 2 ? IXON | IXOFF : 0);
    t.c_oflag = 0; t.c_lflag = 0;
    t.c_cflag = (old.c_cflag & HUPCL) | CREAD | CLOCAL | BOTHER | (bits == 5 ? CS5 : bits == 6 ? CS6 : bits == 7 ? CS7 : CS8)
              | (stop == 2 ? CSTOPB : 0) | (parity ? PARENB : 0) | (parity == 2 || parity == 3 ? PARODD : 0) | (parity > 2 ? CMSPAR : 0) | (flow == 1 ? CRTSCTS : 0);
    t.c_ispeed = t.c_ospeed = (speed_t)baud;
    t.c_cc[VMIN] = 1; t.c_cc[VTIME] = 0; t.c_cc[VSTART] = 0x11; t.c_cc[VSTOP] = 0x13;
    if (ioctl(fd, TCSETS2, &t) != 0) { *why = "the port does not take these settings"; return E_CONFIG; }
    /* a driver keeps what it cannot do as it was and says nothing, so ask; it may round the speed */
    if (ioctl(fd, TCGETS2, &got) != 0) got = old;
    off = (int64_t)got.c_ospeed - baud;
    if ((got.c_cflag & shape) != (t.c_cflag & shape) || (parity && (got.c_cflag & kind) != (t.c_cflag & kind)) || off * off * 1000 > baud * baud) {
        ioctl(fd, TCSETS2, &old); *why = "the port does not take these settings"; return E_CONFIG;
    }
    return 0;
}
static void drop_input(int fd) { ioctl(fd, TCFLSH, TCIFLUSH); }
#endif

static int open_port(HpCall* c, Device* d, const char* name, int64_t baud, int64_t bits, int64_t parity, int64_t stop, int64_t flow) {
    const char* why = "";
    int r;
    if (name[0] != '/') return fail(c, E_NOPORT, "the path of a port starts with /");
    d->fd = open(name, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (d->fd < 0) {
        if (errno == EACCES || errno == EPERM) return fail(c, E_DENIED, "no right to open the port (Linux: add the user to the group dialout or uucp)");
        if (errno == EBUSY) return fail(c, E_BUSY, "another program has the port");
        if (errno == ENOENT || errno == ENOTDIR || errno == EISDIR || errno == ENODEV || errno == ENXIO) return fail(c, E_NOPORT, "there is no such port");
        return fail(c, E_SYSTEM, "the port cannot be opened");
    }
#ifdef __APPLE__
    if (d->fd >= FD_SETSIZE) return fail(c, E_SYSTEM, "too many open files to open a port");
#endif
    r = setup(d->fd, baud, bits, parity, stop, flow, &why);
    if (r) return fail(c, r, why);
    ioctl(d->fd, TIOCEXCL);
    drop_input(d->fd);
    d->rtscts = flow == 1;
    return 0;
}

static int32_t do_read(HpCall* c, Device* d, uint8_t* buf, int64_t max, int64_t ms) {
    int64_t end = deadline(ms);
    for (;;) {
        ssize_t n = read(d->fd, buf, (size_t)max);
        int left;
        if (n > 0) { hp_bytes(c, buf, n); return 0; }
        if (n == 0 || lost(errno)) return gone(c, d);
        if (errno != EAGAIN && errno != EINTR) return fail(c, E_SYSTEM, "reading the port failed");
        left = left_of(end);
        if (left == 0 || (wait_for(d->fd, 0, -1, left) < 0 && errno == EINTR)) break;   /* a signal ends the wait */
    }
    hp_bytes(c, buf, 0);
    return 0;
}

static int32_t do_write(HpCall* c, Device* d, const uint8_t* p, int64_t n, int64_t ms, int64_t* out) {
    int64_t end = deadline(ms), at = 0;
    while (at < n) {
        ssize_t k = write(d->fd, p + at, (size_t)(n - at));
        int left, r;
        if (k > 0) { at += k; continue; }
        if (k < 0 && lost(errno)) return gone(c, d);
        if (k < 0 && errno != EAGAIN && errno != EINTR) return fail(c, E_SYSTEM, "writing the port failed");
        left = left_of(end);
        if (left == 0) break;
        r = wait_for(d->fd, 1, -1, left);
        if (r < 0 && errno == EINTR) break;
        if (r > 0) nap(2);   /* said writable, took nothing: do not spin */
    }
    *out = at;
    return 0;
}

static int32_t do_set(HpCall* c, Device* d, int rts, int on) {
    int bit = rts ? TIOCM_RTS : TIOCM_DTR;
    if (ioctl(d->fd, on ? TIOCMBIS : TIOCMBIC, &bit) == 0) return 0;
    if (lost(errno)) return gone(c, d);
    return fail(c, E_UNSUPPORTED, "this port has no control lines");
}
static int32_t do_lines(HpCall* c, Device* d) {
    static const int bits[] = { TIOCM_DTR, TIOCM_RTS, TIOCM_CTS, TIOCM_DSR, TIOCM_RNG, TIOCM_CAR };
    int have = 0, i;
    if (ioctl(d->fd, TIOCMGET, &have) != 0) return lost(errno) ? gone(c, d) : fail(c, E_UNSUPPORTED, "this port has no control lines");
    for (i = 0; i < 6; i++) hp_push_int(c, have & bits[i] ? 1 : 0);
    return 0;
}

/* ---- the ports ---- */
#ifdef __APPLE__
typedef struct {
    __typeof__(&IOServiceMatching) matching;
    __typeof__(&IOServiceGetMatchingServices) services;
    __typeof__(&IOIteratorNext) next;
    __typeof__(&IOObjectRelease) release;
    __typeof__(&IORegistryEntrySearchCFProperty) search;
} Kit;
static void text_of(const Kit* k, io_object_t s, CFStringRef key, char* out, size_t n) {
    CFTypeRef v = k->search(s, kIOServicePlane, key, NULL, kIORegistryIterateRecursively | kIORegistryIterateParents);
    out[0] = 0;
    if (v && CFGetTypeID(v) == CFStringGetTypeID() && !CFStringGetCString((CFStringRef)v, out, (CFIndex)n, kCFStringEncodingUTF8)) out[0] = 0;
    if (v) CFRelease(v);
}
static long number_of(const Kit* k, io_object_t s, CFStringRef key) {
    CFTypeRef v = k->search(s, kIOServicePlane, key, NULL, kIORegistryIterateRecursively | kIORegistryIterateParents);
    int x = -1;
    if (v && CFGetTypeID(v) == CFNumberGetTypeID() && !CFNumberGetValue((CFNumberRef)v, kCFNumberIntType, &x)) x = -1;
    if (v) CFRelease(v);
    return x;
}
static int32_t list_ports(HpCall* c) {
    void* lib = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_NOW | RTLD_LOCAL);
    Kit k;
    CFMutableDictionaryRef match = NULL;
    io_iterator_t it = 0;
    io_object_t s;
    memset(&k, 0, sizeof k);
    if (lib) {
        *(void**)&k.matching = dlsym(lib, "IOServiceMatching");
        *(void**)&k.services = dlsym(lib, "IOServiceGetMatchingServices");
        *(void**)&k.next = dlsym(lib, "IOIteratorNext");
        *(void**)&k.release = dlsym(lib, "IOObjectRelease");
        *(void**)&k.search = dlsym(lib, "IORegistryEntrySearchCFProperty");
    }
    if (k.matching && k.services && k.next && k.release && k.search) match = k.matching(kIOSerialBSDServiceValue);
    if (match) CFDictionarySetValue(match, CFSTR(kIOSerialBSDTypeKey), CFSTR(kIOSerialBSDAllTypes));
    if (!match || k.services(0, match, &it) != KERN_SUCCESS) {   /* services takes the dictionary */
        if (lib) dlclose(lib);
        return fail(c, E_SYSTEM, "macOS does not list its ports");
    }
    while ((s = k.next(it))) {
        char path[256], what[256], maker[256], serial[256];
        text_of(&k, s, CFSTR(kIOCalloutDeviceKey), path, sizeof path);
        if (path[0]) {
            text_of(&k, s, CFSTR("USB Product Name"), what, sizeof what);
            text_of(&k, s, CFSTR("USB Vendor Name"), maker, sizeof maker);
            text_of(&k, s, CFSTR("USB Serial Number"), serial, sizeof serial);
            push_port(c, path, what, maker, serial, number_of(&k, s, CFSTR("idVendor")), number_of(&k, s, CFSTR("idProduct")));
        }
        k.release(s);
    }
    k.release(it);
    dlclose(lib);
    return 0;
}
#else
#ifndef SERIAL_ROOT
#define SERIAL_ROOT ""   /* the tests put a made-up /sys here */
#endif
static int slurp(const char* dir, const char* name, char* out, size_t n) {
    char path[PATH_MAX + 64];
    FILE* f;
    size_t k;
    out[0] = 0;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    f = fopen(path, "rb");
    if (!f) return 0;
    k = fread(out, 1, n - 1, f);
    fclose(f);
    while (k && (out[k - 1] == '\n' || out[k - 1] == ' ')) k--;
    out[k] = 0;
    return 1;
}
static int32_t list_ports(HpCall* c) {
    DIR* dir = opendir(SERIAL_ROOT "/sys/class/tty");
    struct dirent* e;
    if (!dir) return 0;   /* no /sys: no ports to tell of */
    while ((e = readdir(dir))) {
        char at[PATH_MAX], real[PATH_MAX], port[PATH_MAX], type[16], what[256], maker[256], serial[256], id[16];
        long vid = -1, pid = -1;
        int up;
        if (e->d_name[0] == '.' || strlen(e->d_name) > 64) continue;
        snprintf(at, sizeof at, SERIAL_ROOT "/sys/class/tty/%s", e->d_name);
        if (slurp(at, "type", type, sizeof type) && strcmp(type, "0") == 0) continue;   /* a place for a port that is not there */
        snprintf(port, sizeof port, "/dev/%s", e->d_name);
        snprintf(at, sizeof at, SERIAL_ROOT "/sys/class/tty/%s/device", e->d_name);
        if (!realpath(at, real)) continue;   /* consoles and pseudo-terminals have no device */
        what[0] = maker[0] = serial[0] = 0;
        for (up = 0; up < 5; up++) {   /* the USB device is this folder or one above it */
            char* cut;
            if (slurp(real, "idVendor", id, sizeof id)) {
                vid = strtol(id, NULL, 16);
                if (slurp(real, "idProduct", id, sizeof id)) pid = strtol(id, NULL, 16);
                slurp(real, "product", what, sizeof what);
                slurp(real, "manufacturer", maker, sizeof maker);
                slurp(real, "serial", serial, sizeof serial);
                break;
            }
            cut = strrchr(real, '/');
            if (!cut || cut == real) break;
            *cut = 0;
        }
        push_port(c, port, what, maker, serial, vid, pid);
    }
    closedir(dir);
    return 0;
}
#endif

#else
/* ---- Windows ---- */

static int32_t gone(HpCall* c, Device* d) { d->gone = 1; return fail(c, E_GONE, "the device is gone"); }

static DWORD WINAPI events(LPVOID arg) {
    Device* d = (Device*)arg;
    HANDLE both[2];
    both[0] = d->quit; both[1] = d->arm;
    for (;;) {
        if (WaitForMultipleObjects(2, both, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) return 0;
        for (;;) {
            COMSTAT st;
            DWORD bad = 0;
            if (!ClearCommError(d->h, &bad, &st) || st.cbInQue > 0) break;
            if (WaitForSingleObject(d->quit, 10) == WAIT_OBJECT_0) return 0;
        }
        ResetEvent(d->arm);
        hp_source_post(d->src, 1);
    }
}
static void tell(Device* d, char what) { SetEvent(what == 'q' ? d->quit : d->arm); }
static int start_thread(Device* d) {
    d->arm = CreateEventW(NULL, FALSE, FALSE, NULL);
    d->quit = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!d->arm || !d->quit) return 0;
    d->thread = CreateThread(NULL, 0, events, d, 0, NULL);
    return d->thread != NULL;
}
static int unsent(Device* d) {
    COMSTAT st;
    DWORD bad = 0;
    return ClearCommError(d->h, &bad, &st) ? (int)st.cbOutQue : 0;
}
static void shut(Device* d) {
    if (d->closed) return;
    d->closed = 1;
    if (d->running) { tell(d, 'q'); WaitForSingleObject(d->thread, INFINITE); CloseHandle(d->thread); d->running = 0; }
    if (d->arm) CloseHandle(d->arm);
    if (d->quit) CloseHandle(d->quit);
    if (d->h != INVALID_HANDLE_VALUE) {
        int64_t end = now_ms() + CLOSE_MS;
        while (!d->gone && unsent(d) > 0 && now_ms() < end) nap(5);
        PurgeComm(d->h, PURGE_TXABORT | PURGE_TXCLEAR);
        CloseHandle(d->h);
    }
    if (d->rev) CloseHandle(d->rev);
    if (d->wev) CloseHandle(d->wev);
}

static int setup(Device* d, int64_t baud, int64_t bits, int64_t parity, int64_t stop, int64_t flow, const char** why) {
    static const BYTE kinds[] = { NOPARITY, EVENPARITY, ODDPARITY, MARKPARITY, SPACEPARITY };
    DCB b;
    memset(&b, 0, sizeof b);
    b.DCBlength = sizeof b;
    if (!GetCommState(d->h, &b)) { *why = "it is not a serial port"; return E_NOPORT; }
    b.BaudRate = (DWORD)baud; b.ByteSize = (BYTE)bits; b.Parity = kinds[parity]; b.StopBits = stop == 2 ? TWOSTOPBITS : ONESTOPBIT;
    b.fBinary = 1; b.fParity = parity != 0; b.fNull = 0; b.fErrorChar = 0; b.fAbortOnError = 0;
    b.fOutxCtsFlow = flow == 1; b.fOutxDsrFlow = 0; b.fDsrSensitivity = 0;
    b.fDtrControl = d->dtr ? DTR_CONTROL_ENABLE : DTR_CONTROL_DISABLE;
    b.fRtsControl = flow == 1 ? RTS_CONTROL_HANDSHAKE : d->rts ? RTS_CONTROL_ENABLE : RTS_CONTROL_DISABLE;
    b.fOutX = b.fInX = flow == 2; b.fTXContinueOnXoff = 0;
    b.XonChar = 0x11; b.XoffChar = 0x13; b.XonLim = 2048; b.XoffLim = 512;
    if (!SetCommState(d->h, &b)) { *why = "the port does not take these settings"; return E_CONFIG; }
    d->rtscts = flow == 1;
    return 0;
}

static int open_port(HpCall* c, Device* d, const char* name, int64_t baud, int64_t bits, int64_t parity, int64_t stop, int64_t flow) {
    WCHAR full[80] = L"\\\\.\\";
    const char* why = "";
    size_t n, i;
    int r;
    if (strncmp(name, "\\\\.\\", 4) == 0) name += 4;
    n = strlen(name);
    if (n == 0 || n > 64) return fail(c, E_NOPORT, "a port is named like COM3");
    for (i = 0; i < n; i++) {   /* letters and digits only: nothing that leads to a file or another device's path */
        char ch = name[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))) return fail(c, E_NOPORT, "a port is named like COM3");
        full[4 + i] = (WCHAR)ch;
    }
    full[4 + n] = 0;
    d->h = CreateFileW(full, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, NULL);
    if (d->h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION) return fail(c, E_BUSY, "another program has the port, or Windows refuses it");
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return fail(c, E_NOPORT, "there is no such port");
        return fail(c, E_SYSTEM, "the port cannot be opened");
    }
    d->dtr = d->rts = 1;
    r = setup(d, baud, bits, parity, stop, flow, &why);
    if (r) return fail(c, r, why);
    d->rev = CreateEventW(NULL, TRUE, FALSE, NULL);
    d->wev = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!d->rev || !d->wev) return fail(c, E_SYSTEM, "Windows gives no event");
    PurgeComm(d->h, PURGE_RXCLEAR);
    return 0;
}

static int32_t do_read(HpCall* c, Device* d, uint8_t* buf, int64_t max, int64_t ms) {
    int64_t end = deadline(ms);
    for (;;) {
        int left = left_of(end);
        COMMTIMEOUTS t;
        OVERLAPPED o;
        COMSTAT st;
        DWORD n = 0, bad = 0;
        memset(&t, 0, sizeof t);
        /* these three mean: give what is there at once; else wait this long for the first byte */
        t.ReadIntervalTimeout = MAXDWORD;
        if (left != 0) { t.ReadTotalTimeoutMultiplier = MAXDWORD; t.ReadTotalTimeoutConstant = left < 0 || left > 1000 ? 1000 : (DWORD)left; }
        if (!ClearCommError(d->h, &bad, &st) || !SetCommTimeouts(d->h, &t)) return gone(c, d);
        memset(&o, 0, sizeof o);
        o.hEvent = d->rev;
        if (!ReadFile(d->h, buf, (DWORD)max, NULL, &o) && GetLastError() != ERROR_IO_PENDING) return gone(c, d);
        if (!GetOverlappedResult(d->h, &o, &n, TRUE)) return gone(c, d);
        if (n > 0 || left_of(end) == 0) { hp_bytes(c, buf, n); return 0; }
    }
}

static int32_t do_write(HpCall* c, Device* d, const uint8_t* p, int64_t n, int64_t ms, int64_t* out) {
    int64_t end = deadline(ms < 0 ? ms : ms < 20 ? 20 : ms), at = 0;   /* a write cancelled at once would send nothing */
    while (at < n) {
        OVERLAPPED o;
        DWORD k = 0, part = n - at > 65536 ? 65536 : (DWORD)(n - at);
        int left = left_of(end);
        memset(&o, 0, sizeof o);
        o.hEvent = d->wev;
        if (!WriteFile(d->h, p + at, part, NULL, &o)) {
            if (GetLastError() != ERROR_IO_PENDING) return gone(c, d);
            if (WaitForSingleObject(d->wev, left < 0 ? INFINITE : (DWORD)left) != WAIT_OBJECT_0) CancelIo(d->h);
        }
        if (!GetOverlappedResult(d->h, &o, &k, TRUE) && GetLastError() != ERROR_OPERATION_ABORTED) return gone(c, d);
        at += k;
        if (k < part) break;
    }
    *out = at;
    return 0;
}

static int32_t do_set(HpCall* c, Device* d, int rts, int on) {
    if (!EscapeCommFunction(d->h, rts ? (on ? SETRTS : CLRRTS) : (on ? SETDTR : CLRDTR))) return fail(c, E_UNSUPPORTED, "the port does not set this line");
    if (rts) d->rts = on; else d->dtr = on;
    return 0;
}
static int32_t do_lines(HpCall* c, Device* d) {
    DWORD have = 0;
    if (!GetCommModemStatus(d->h, &have)) return fail(c, E_UNSUPPORTED, "this port has no control lines");
    hp_push_int(c, d->dtr);
    hp_push_int(c, d->rtscts ? 1 : d->rts);   /* the driver's own with RTS/CTS: Windows does not tell it */
    hp_push_int(c, have & MS_CTS_ON ? 1 : 0);
    hp_push_int(c, have & MS_DSR_ON ? 1 : 0);
    hp_push_int(c, have & MS_RING_ON ? 1 : 0);
    hp_push_int(c, have & MS_RLSD_ON ? 1 : 0);
    return 0;
}

/* The names that are there now come from the device map; what a USB one is, from its entry under Enum. Both are read through
   advapi32: SetupAPI is not on Hooah's list of system libraries. */
static void narrow(const WCHAR* w, char* out, int n) {
    out[0] = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, w, -1, out, n, NULL, NULL)) out[0] = 0;
    out[n - 1] = 0;
}
static int reg_text(HKEY key, const WCHAR* sub, const WCHAR* value, WCHAR* out, DWORD chars) {
    DWORD size = (chars - 1) * sizeof(WCHAR), type = 0;
    HKEY k;
    LONG r;
    memset(out, 0, chars * sizeof(WCHAR));
    if (RegOpenKeyExW(key, sub, 0, KEY_READ, &k) != ERROR_SUCCESS) return 0;
    r = RegQueryValueExW(k, value, NULL, &type, (BYTE*)out, &size);
    RegCloseKey(k);
    if (r != ERROR_SUCCESS || type != REG_SZ) { out[0] = 0; return 0; }
    return 1;
}
/* "@oem1.inf,%x%;Arduino (COM3)" as the registry keeps a name: the part after the last ';' */
static void plain_name(const WCHAR* w, char* out, int n) {
    const WCHAR* s = wcsrchr(w, L';');
    narrow(s ? s + 1 : w, out, n);
}
/* USB\VID_2341&PID_0043 then the serial; FTDIBUS\VID_0403+PID_6001+serial; a serial with & is Windows's own number, none */
static void usb_ids(const WCHAR* device, const WCHAR* instance, int ftdi, long* vid, long* pid, char* serial, int n) {
    const WCHAR* v = wcsstr(device, L"VID_");
    const WCHAR* p = wcsstr(device, L"PID_");
    const WCHAR* s = NULL;
    *vid = *pid = -1;
    serial[0] = 0;
    if (!v || !p) return;
    *vid = wcstol(v + 4, NULL, 16);
    *pid = wcstol(p + 4, NULL, 16);
    if (ftdi) { s = wcschr(p, L'+'); if (s) s++; }
    else if (!wcschr(instance, L'&')) s = instance;
    if (s) narrow(s, serial, n);
}
/* the entry under Enum\<bus> whose PortName is `port` */
static int find_usb(const WCHAR* bus, const WCHAR* port, char* what, char* maker, char* serial, long* vid, long* pid, int n) {
    HKEY top, dev;
    DWORD i, j;
    int found = 0;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, bus, 0, KEY_READ, &top) != ERROR_SUCCESS) return 0;
    for (i = 0; !found; i++) {
        WCHAR device[256], instance[256], w[256], sub[300];
        DWORD len = 255;
        if (RegEnumKeyExW(top, i, device, &len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
        if (RegOpenKeyExW(top, device, 0, KEY_READ, &dev) != ERROR_SUCCESS) continue;
        for (j = 0; !found; j++) {
            len = 255;
            if (RegEnumKeyExW(dev, j, instance, &len, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) break;
            _snwprintf(sub, 299, L"%ls\\Device Parameters", instance);
            sub[299] = 0;
            if (!reg_text(dev, sub, L"PortName", w, 256) || _wcsicmp(w, port) != 0) continue;
            found = 1;
            if (reg_text(dev, instance, L"FriendlyName", w, 256)) plain_name(w, what, n);
            if (reg_text(dev, instance, L"Mfg", w, 256)) plain_name(w, maker, n);
            usb_ids(device, instance, wcsncmp(bus + wcslen(bus) - 7, L"FTDIBUS", 7) == 0, vid, pid, serial, n);
        }
        RegCloseKey(dev);
    }
    RegCloseKey(top);
    return found;
}
static int32_t list_ports(HpCall* c) {
    HKEY map;
    DWORD i;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &map) != ERROR_SUCCESS) return 0;   /* no port at all */
    for (i = 0;; i++) {
        WCHAR name[256], port[64];
        DWORD len = 255, size = sizeof port - sizeof(WCHAR), type = 0;
        char path[128], what[256], maker[256], serial[256];
        long vid = -1, pid = -1;
        memset(port, 0, sizeof port);
        if (RegEnumValueW(map, i, name, &len, NULL, &type, (BYTE*)port, &size) != ERROR_SUCCESS) break;
        if (type != REG_SZ) continue;
        narrow(port, path, sizeof path);
        what[0] = maker[0] = serial[0] = 0;
        if (!find_usb(L"SYSTEM\\CurrentControlSet\\Enum\\USB", port, what, maker, serial, &vid, &pid, 256))
            find_usb(L"SYSTEM\\CurrentControlSet\\Enum\\FTDIBUS", port, what, maker, serial, &vid, &pid, 256);
        push_port(c, path, what, maker, serial, vid, pid);
    }
    RegCloseKey(map);
    return 0;
}
#endif

/* ---- the rules ---- */
/* opening or listing ports is for a program that has all files: a limited folder gets neither */
static int limited(HpCall* c, const char* place) {
    HpPin* pin = hp_pin_take(c, place);
    if (!pin) return 0;
    hp_pin_free(pin);
    return 1;
}
#define LIMITED "a limited folder opens no serial port; pass sys.files"

static int32_t usable(HpCall* c, const Device* d) {
    if (d->closed) return fail(c, E_CLOSED, "the port is closed");
    if (d->gone) return fail(c, E_GONE, "the device is gone");
    return 0;
}

void hp_serial_Device_close(void* h) {
    shut((Device*)h);
    free(h);
}

int32_t hp_serial_ports(HpCall* c, const char* place, int32_t writable) {
    (void)writable;
    if (limited(c, place)) return fail(c, E_DENIED, LIMITED);
    return list_ports(c);
}

int32_t hp_serial_open(HpCall* c, const char* place, int32_t writable, const char* name, int64_t name_n, int64_t baud, int64_t bits,
                       int64_t parity, int64_t stop, int64_t flow, void** out) {
    Device* d;
    (void)name_n;
    if (limited(c, place) || !writable) return fail(c, E_DENIED, LIMITED);
    if (parity < 0 || parity > 4) return fail(c, E_CONFIG, "no such parity");
    d = (Device*)calloc(1, sizeof *d);
    if (!d) return fail(c, E_SYSTEM, "out of memory");
#ifdef _WIN32
    d->h = INVALID_HANDLE_VALUE;
#else
    d->fd = d->wake[0] = d->wake[1] = -1;
#endif
    if (open_port(c, d, name, baud, bits, parity, stop, flow)) { hp_serial_Device_close(d); return 1; }
    d->src = hp_source_new(c);
    d->running = d->src && start_thread(d);
    if (!d->running) { hp_serial_Device_close(d); return fail(c, E_SYSTEM, "no thread or event source for the port"); }
    *out = d;
    return 0;
}

int32_t hp_serial_configure(HpCall* c, void* h, int64_t baud, int64_t bits, int64_t parity, int64_t stop, int64_t flow) {
    Device* d = (Device*)h;
    const char* why = "";
    int r;
    if (usable(c, d)) return 1;
    if (parity < 0 || parity > 4) return fail(c, E_CONFIG, "no such parity");
#ifdef _WIN32
    r = setup(d, baud, bits, parity, stop, flow, &why);
#else
    r = setup(d->fd, baud, bits, parity, stop, flow, &why);
    if (!r) d->rtscts = flow == 1;
#endif
    return r ? fail(c, r, why) : 0;
}

int32_t hp_serial_read(HpCall* c, void* h, int64_t max, int64_t ms) {
    Device* d = (Device*)h;
    uint8_t fixed[4096];
    uint8_t* buf = fixed;
    int32_t r;
    if (usable(c, d)) return 1;
    if (max < 1 || max > MAX_READ) return fail(c, E_CONFIG, "a read takes 1 to 1048576 bytes");
    if (max > (int64_t)sizeof fixed) buf = (uint8_t*)malloc((size_t)max);
    if (!buf) return fail(c, E_SYSTEM, "out of memory");
    r = do_read(c, d, buf, max, ms);
    if (buf != fixed) free(buf);
    if (!r && d->watched) tell(d, 'a');   /* the program has read: the next event may come */
    return r;
}

int32_t hp_serial_write(HpCall* c, void* h, const uint8_t* p, int64_t n, int64_t ms, int64_t* out) {
    Device* d = (Device*)h;
    if (usable(c, d)) return 1;
    return do_write(c, d, p, n, ms, out);
}

int32_t hp_serial_drain(HpCall* c, void* h, int64_t ms, int32_t* out) {
    Device* d = (Device*)h;
    int64_t end = deadline(ms);
    if (usable(c, d)) return 1;
    while (unsent(d) > 0 && left_of(end) != 0) nap(5);
    *out = unsent(d) <= 0;
    return 0;
}

int32_t hp_serial_set_line(HpCall* c, void* h, int32_t rts, int32_t on) {
    Device* d = (Device*)h;
    if (usable(c, d)) return 1;
    if (rts && d->rtscts) return fail(c, E_CONFIG, "with RTS/CTS flow control the driver sets RTS");
    return do_set(c, d, rts, on);
}

int32_t hp_serial_lines(HpCall* c, void* h) {
    Device* d = (Device*)h;
    if (usable(c, d)) return 1;
    return do_lines(c, d);
}

int32_t hp_serial_watch(HpCall* c, void* h, int64_t* out) {
    Device* d = (Device*)h;
    if (usable(c, d)) return 1;
    if (!d->watched) { d->watched = 1; tell(d, 'a'); }
    *out = hp_source_id(d->src);
    return 0;
}

int32_t hp_serial_close(HpCall* c, void* h) {
    (void)c;
    shut((Device*)h);
    return 0;
}
