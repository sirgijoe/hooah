/* shim.c: the C half of sysinfo. One call gives nine texts: system, version, processor kind, processors, memory in all, memory free,
   disk in all, disk free, host name. The numbers are bytes; what the system does not tell is "" or "0". Nothing is changed or kept. */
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
#include <sys/utsname.h>
#ifdef __APPLE__
#include <sys/param.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <mach/mach.h>
#else
#include <sched.h>
#include <sys/statvfs.h>
#endif
#endif
#include "hua_plugin.h"

#define E_NOPATH (-201)   /* the path is not there */
#define E_DENIED (-202)

typedef struct {
    char version[160], arch[70], host[300];
    int64_t cpus;
    uint64_t mem_all, mem_free, disk_all, disk_free;
} Facts;

static int32_t fail(HpCall* c, int64_t code, const char* msg) { hp_fail(c, code, msg, -1); return 1; }
static void push_num(HpCall* c, uint64_t n) {
    char t[32];
    snprintf(t, sizeof t, "%llu", (unsigned long long)(n > INT64_MAX ? INT64_MAX : n));
    hp_push_text(c, t, -1);
}

#if defined(_WIN32)
#define SYSTEM "windows"
/* a text value of the key that describes the installed Windows; "" when it is not there */
static void reg_text(const WCHAR* name, char* out, int cap) {
    WCHAR w[128];
    DWORD n = sizeof w;
    *out = 0;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", name, RRF_RT_REG_SZ, NULL, w, &n) == ERROR_SUCCESS
        && !WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL)) *out = 0;
}
static int32_t disk(HpCall* c, const char* path, HpPin* pin, Facts* f) {
    WCHAR *w, *vol;
    ULARGE_INTEGER mine, all, left;
    int n, ok;
    DWORD e;
    if (pin) path = hp_pin_path(pin);
    n = MultiByteToWideChar(CP_UTF8, 0, path, -1, NULL, 0);
    w = (WCHAR*)malloc(((size_t)n + 1) * sizeof(WCHAR));
    vol = (WCHAR*)malloc(32768 * sizeof(WCHAR));
    if (!w || !vol) { free(w); free(vol); return fail(c, 1, "out of memory"); }
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w, n);
    if (GetFileAttributesW(w) == INVALID_FILE_ATTRIBUTES) {
        e = GetLastError();
        free(w); free(vol);
        return e == ERROR_ACCESS_DENIED ? fail(c, E_DENIED, "Windows does not let this program look at the path") : fail(c, E_NOPATH, "there is no such file or folder");
    }
    ok = GetVolumePathNameW(w, vol, 32768) && GetDiskFreeSpaceExW(vol, &mine, &all, &left);   /* of a file too */
    if (ok) { f->disk_all = all.QuadPart; f->disk_free = mine.QuadPart; }
    free(w); free(vol);
    return 0;
}
static void facts(Facts* f) {
    char build[32], shown[32], kind[32];
    SYSTEM_INFO si;
    MEMORYSTATUSEX m;
    WCHAR h[256];
    DWORD n = 256;
    reg_text(L"CurrentBuildNumber", build, sizeof build);
    reg_text(L"DisplayVersion", shown, sizeof shown);
    reg_text(L"InstallationType", kind, sizeof kind);   /* the ProductName there still says Windows 10 on 11 */
    snprintf(f->version, sizeof f->version, "%s%s%s (build %s)", strncmp(kind, "Server", 6) == 0 ? "Server" : strtol(build, NULL, 10) >= 22000 ? "11" : "10", *shown ? " " : "", shown, build);
    GetNativeSystemInfo(&si);
    strcpy(f->arch, si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ? "x86_64" : si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? "arm64" : "x86");
    f->cpus = (int64_t)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    m.dwLength = sizeof m;
    if (GlobalMemoryStatusEx(&m)) { f->mem_all = m.ullTotalPhys; f->mem_free = m.ullAvailPhys; }
    if (GetComputerNameExW(ComputerNamePhysicalDnsHostname, h, &n) && !WideCharToMultiByte(CP_UTF8, 0, h, -1, f->host, sizeof f->host, NULL, NULL)) f->host[0] = 0;
}

#else
/* the path opened only to ask its disk */
static int open_path(const char* path, HpPin* pin) {
#ifdef __APPLE__
    const int flags = O_RDONLY | O_NONBLOCK | O_CLOEXEC;
#else
    const int flags = O_PATH | O_CLOEXEC;
#endif
    return pin ? openat(hp_pin_dirfd(pin), hp_pin_name(pin), flags | O_NOFOLLOW) : open(path, flags);
}
static int32_t disk(HpCall* c, const char* path, HpPin* pin, Facts* f) {
    int fd = open_path(path, pin);
    if (fd < 0) return errno == EACCES || errno == EPERM ? fail(c, E_DENIED, "the system does not let this program look at the path") : fail(c, E_NOPATH, "there is no such file or folder");
#ifdef __APPLE__
    {
        struct statfs s;
        if (fstatfs(fd, &s) == 0) { f->disk_all = (uint64_t)s.f_blocks * s.f_bsize; f->disk_free = (uint64_t)s.f_bavail * s.f_bsize; }
    }
#else
    {
        struct statvfs s;
        if (fstatvfs(fd, &s) == 0) { f->disk_all = (uint64_t)s.f_blocks * s.f_frsize; f->disk_free = (uint64_t)s.f_bavail * s.f_frsize; }
    }
#endif
    close(fd);
    return 0;
}

#ifdef __APPLE__
#define SYSTEM "macos"
static void facts(Facts* f) {
    size_t n = sizeof f->version - 1;
    int cpus = 0;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_statistics64_data_t vm;
    mach_port_t host = mach_host_self();
    if (sysctlbyname("kern.osproductversion", f->version, &n, NULL, 0) != 0) f->version[0] = 0;
    n = sizeof cpus;
    if (sysctlbyname("hw.logicalcpu", &cpus, &n, NULL, 0) == 0) f->cpus = cpus;
    n = sizeof f->mem_all;
    if (sysctlbyname("hw.memsize", &f->mem_all, &n, NULL, 0) != 0) f->mem_all = 0;
    /* what a program can get without another being written to the disk */
    if (host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS)
        f->mem_free = ((uint64_t)vm.free_count + vm.inactive_count + vm.purgeable_count) * (uint64_t)getpagesize();
    mach_port_deallocate(mach_task_self(), host);
}
#else
#define SYSTEM "linux"
static void facts(Facts* f) {
    char line[512];
    cpu_set_t set;
    FILE* p = fopen("/etc/os-release", "r");
    if (!p) p = fopen("/usr/lib/os-release", "r");
    while (p && fgets(line, sizeof line, p)) {
        if (strncmp(line, "PRETTY_NAME=", 12) == 0) {
            char *v = line + 12, *e;
            if (*v == '"' || *v == '\'') v++;
            for (e = v + strlen(v); e > v && (e[-1] == '\n' || e[-1] == '"' || e[-1] == '\''); ) e--;
            *e = 0;
            snprintf(f->version, sizeof f->version, "%.150s", v);
        }
    }
    if (p) fclose(p);
    p = fopen("/proc/meminfo", "r");
    while (p && fgets(line, sizeof line, p)) {
        if (strncmp(line, "MemTotal:", 9) == 0) f->mem_all = (uint64_t)strtoll(line + 9, NULL, 10) * 1024;
        if (strncmp(line, "MemAvailable:", 13) == 0) f->mem_free = (uint64_t)strtoll(line + 13, NULL, 10) * 1024;
    }
    if (p) fclose(p);
    /* the processors this program may run on, which in a container can be fewer than there are */
    if (sched_getaffinity(0, sizeof set, &set) == 0) f->cpus = CPU_COUNT(&set);
    else f->cpus = (int64_t)sysconf(_SC_NPROCESSORS_ONLN);
}
#endif
static void posix_facts(Facts* f) {
    struct utsname u;
    if (uname(&u) == 0) snprintf(f->arch, sizeof f->arch, "%.64s", strcmp(u.machine, "aarch64") == 0 ? "arm64" : u.machine);
    if (gethostname(f->host, sizeof f->host - 1) != 0) f->host[0] = 0;
}
#endif

/* a text of the system that is not plain ASCII and not UTF-8 would fail the whole call */
static void push_plain(HpCall* c, char* s) {
#ifndef _WIN32
    char* p;
    for (p = s; *p; p++) if ((unsigned char)*p < 32 || (unsigned char)*p > 126) *p = '?';
#endif
    hp_push_text(c, s, -1);
}

int32_t hp_sysinfo_read(HpCall* c, const char* path, int32_t writable) {
    Facts f;
    HpPin* pin = hp_pin_take(c, path);
    int32_t r;
    (void)writable;
    memset(&f, 0, sizeof f);
    r = disk(c, path, pin, &f);
    hp_pin_free(pin);
    if (r) return r;
    facts(&f);
#ifndef _WIN32
    posix_facts(&f);
#endif
    hp_push_text(c, SYSTEM, -1);
    push_plain(c, f.version);
    push_plain(c, f.arch);
    push_num(c, f.cpus < 1 ? 1 : (uint64_t)f.cpus);
    push_num(c, f.mem_all); push_num(c, f.mem_free); push_num(c, f.disk_all); push_num(c, f.disk_free);
    push_plain(c, f.host);
    return 0;
}
