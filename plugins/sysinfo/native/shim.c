/* shim.c: the C half of sysinfo. One call gives eleven texts: system, version, processor kind, processors, memory in all, memory free,
   disk in all, disk free, host name, cores, whether the graphics cards are known; then two for each card: name and video memory. The
   sizes are bytes; what the system does not tell is "" or "0", never a guess. Nothing is changed or kept. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define COBJMACROS
#include <dxgi.h>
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
#include <dirent.h>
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
    int64_t cores;            /* 0: not known */
    int gpus_known, gpus;     /* known and 0: there is none */
    struct { char name[400]; int has_memory; uint64_t memory; } gpu[16];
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
static void cores(Facts* f) {
    DWORD len = 0, at = 0;
    char* b;
    GetLogicalProcessorInformationEx(RelationProcessorCore, NULL, &len);
    b = len ? (char*)malloc(len) : NULL;
    if (b && GetLogicalProcessorInformationEx(RelationProcessorCore, (PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)b, &len))
        for (; at < len; at += ((PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX)(b + at))->Size) f->cores++;
    free(b);
}
/* DXGI, the part of Windows that knows the graphics cards; Windows' own drawing in software is left out */
static void cards(Facts* f) {
    static const GUID factory1 = {0x770aae78, 0xf26f, 0x4dba, {0xa8, 0x29, 0x25, 0x3c, 0x83, 0xd1, 0xb3, 0x87}};
    IDXGIFactory1* fac = NULL;
    IDXGIAdapter1* a;
    UINT i;
    if (FAILED(CreateDXGIFactory1(&factory1, (void**)&fac))) return;
    f->gpus_known = 1;
    for (i = 0; f->gpus < 16 && IDXGIFactory1_EnumAdapters1(fac, i, &a) == S_OK; i++) {
        DXGI_ADAPTER_DESC1 d;
        if (SUCCEEDED(IDXGIAdapter1_GetDesc1(a, &d)) && !(d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) && !(d.VendorId == 0x1414 && d.DeviceId == 0x8c)) {
            d.Description[127] = 0;
            if (!WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, f->gpu[f->gpus].name, sizeof f->gpu[0].name, NULL, NULL)) f->gpu[f->gpus].name[0] = 0;
            f->gpu[f->gpus].has_memory = 1;
            f->gpu[f->gpus++].memory = d.DedicatedVideoMemory;
        }
        IDXGIAdapter1_Release(a);
    }
    IDXGIFactory1_Release(fac);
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
    cores(f);
    cards(f);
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
    int cpus = 0, arm = 0;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_statistics64_data_t vm;
    mach_port_t host = mach_host_self();
    if (sysctlbyname("kern.osproductversion", f->version, &n, NULL, 0) != 0) f->version[0] = 0;
    n = sizeof cpus;
    if (sysctlbyname("hw.logicalcpu", &cpus, &n, NULL, 0) == 0) f->cpus = cpus;
    n = sizeof cpus;
    if (sysctlbyname("hw.physicalcpu", &cpus, &n, NULL, 0) == 0) f->cores = cpus;
    /* Apple's own processors hold the graphics part, which has their name and uses the main memory. Other Macs: not known. */
    n = sizeof arm;
    if (sysctlbyname("hw.optional.arm64", &arm, &n, NULL, 0) == 0 && arm) {
        n = sizeof f->gpu[0].name - 1;
        if (sysctlbyname("machdep.cpu.brand_string", f->gpu[0].name, &n, NULL, 0) == 0) f->gpus_known = f->gpus = 1;
        else f->gpu[0].name[0] = 0;
    }
    n = sizeof f->mem_all;
    if (sysctlbyname("hw.memsize", &f->mem_all, &n, NULL, 0) != 0) f->mem_all = 0;
    /* what a program can get without another being written to the disk */
    if (host_statistics64(host, HOST_VM_INFO64, (host_info64_t)&vm, &count) == KERN_SUCCESS)
        f->mem_free = ((uint64_t)vm.free_count + vm.inactive_count + vm.purgeable_count) * (uint64_t)getpagesize();
    mach_port_deallocate(mach_task_self(), host);
}
#else
#define SYSTEM "linux"
#ifndef SYSINFO_ROOT
#define SYSINFO_ROOT ""       /* a test puts a made-up /sys, /proc and /usr below a folder */
#endif
/* the first line of a small file that starts with `key` (after which blanks are skipped), without its end; 0 when there is none */
static int line_of(const char* path, const char* key, char* out, size_t cap) {
    char line[512], *v;
    FILE* p = fopen(path, "r");
    int found = 0;
    while (p && !found && fgets(line, sizeof line, p))
        if (strncmp(line, key, strlen(key)) == 0) {
            for (v = line + strlen(key); *v == ' ' || *v == '\t'; ) v++;
            v[strcspn(v, "\r\n")] = 0;
            snprintf(out, cap, "%s", v);
            found = 1;
        }
    if (p) fclose(p);
    return found;
}
static void cores(Facts* f, const cpu_set_t* set) {
    static const char* const part[2] = {"physical_package_id", "core_id"};
    long* seen = (long*)malloc(CPU_SETSIZE * 2 * sizeof(long));
    int64_t n = 0, k;
    int i, j;
    for (i = 0; seen && i < CPU_SETSIZE; i++) {
        long id[2];
        if (!CPU_ISSET(i, set)) continue;
        for (j = 0; j < 2; j++) {
            char path[128], v[32];
            snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/topology/%s", i, part[j]);
            if (!line_of(path, "", v, sizeof v)) { free(seen); return; }
            id[j] = strtol(v, NULL, 10);
        }
        for (k = 0; k < n && (seen[2 * k] != id[0] || seen[2 * k + 1] != id[1]); ) k++;
        if (k == n) { seen[2 * n] = id[0]; seen[2 * n + 1] = id[1]; n++; }
    }
    free(seen);
    f->cores = n;
}
/* the names of maker and card in the list that most systems keep of them */
static int pci_name(unsigned maker, unsigned card, char* out, size_t cap) {
    static const char* const lists[2] = {SYSINFO_ROOT "/usr/share/hwdata/pci.ids", SYSINFO_ROOT "/usr/share/misc/pci.ids"};
    char line[512], who[180] = "", m[8], c[8];
    int i, found = 0;
    snprintf(m, sizeof m, "%04x ", maker & 0xffff);
    snprintf(c, sizeof c, "\t%04x ", card & 0xffff);
    for (i = 0; i < 2 && !found; i++) {
        FILE* p = fopen(lists[i], "r");
        who[0] = 0;
        while (p && !found && fgets(line, sizeof line, p)) {
            line[strcspn(line, "\r\n")] = 0;
            if (*who && strncmp(line, c, 6) == 0) { snprintf(out, cap, "%s %.200s", who, line + 7); found = 1; }
            else if (*who && *line != '\t' && *line != '#' && *line) break;
            else if (strncmp(line, m, 5) == 0) snprintf(who, sizeof who, "%.170s", line + 6);
        }
        if (p) fclose(p);
    }
    return found;
}
static int by_name(const void* a, const void* b) { return strcmp((const char*)a, (const char*)b); }
/* the display devices on the PCI bus. The driver of AMD tells the video memory; those of NVIDIA and Intel only through libraries of their own. */
static void cards(Facts* f) {
    char at[16][64], path[400], v[64];
    struct dirent* e;
    int n = 0, i;
    DIR* d = opendir(SYSINFO_ROOT "/sys/bus/pci/devices");
    if (!d) return;
    while (n < 16 && (e = readdir(d))) {
        snprintf(path, sizeof path, SYSINFO_ROOT "/sys/bus/pci/devices/%.60s/class", e->d_name);
        if (e->d_name[0] != '.' && strlen(e->d_name) < 60 && line_of(path, "0x03", v, sizeof v)) snprintf(at[n++], sizeof at[0], "%.60s", e->d_name);
    }
    closedir(d);
    qsort(at, (size_t)n, sizeof at[0], by_name);
    if (n == 0) {        /* none on this bus; one that is part of the processor would still be a drm card */
        if ((d = opendir(SYSINFO_ROOT "/sys/class/drm"))) {
            while ((e = readdir(d))) if (strncmp(e->d_name, "card", 4) == 0) { closedir(d); return; }
            closedir(d);
        }
    }
    for (i = 0; i < n; i++) {
        unsigned maker = 0, card = 0;
        char* name = f->gpu[i].name;
        size_t cap = sizeof f->gpu[i].name;
        snprintf(path, sizeof path, SYSINFO_ROOT "/sys/bus/pci/devices/%s/vendor", at[i]);
        if (line_of(path, "0x", v, sizeof v)) maker = (unsigned)strtol(v, NULL, 16);
        snprintf(path, sizeof path, SYSINFO_ROOT "/sys/bus/pci/devices/%s/device", at[i]);
        if (line_of(path, "0x", v, sizeof v)) card = (unsigned)strtol(v, NULL, 16);
        if (maker == 0x1414) return;      /* Microsoft's stand-in in WSL and Hyper-V, which hides the card behind it */
        snprintf(path, sizeof path, SYSINFO_ROOT "/proc/driver/nvidia/gpus/%s/information", at[i]);
        if (!line_of(path, "Model:", name, cap) && !pci_name(maker, card, name, cap)) snprintf(name, cap, "PCI device %04x:%04x", maker, card);
        snprintf(path, sizeof path, SYSINFO_ROOT "/sys/bus/pci/devices/%s/mem_info_vram_total", at[i]);
        if (line_of(path, "", v, sizeof v)) { f->gpu[i].has_memory = 1; f->gpu[i].memory = (uint64_t)strtoll(v, NULL, 10); }
    }
    f->gpus = n;
    f->gpus_known = 1;
}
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
    if (sched_getaffinity(0, sizeof set, &set) == 0) { f->cpus = CPU_COUNT(&set); cores(f, &set); }
    else f->cpus = (int64_t)sysconf(_SC_NPROCESSORS_ONLN);
    cards(f);
}
#endif
static void posix_facts(Facts* f) {
    struct utsname u;
    if (uname(&u) == 0) snprintf(f->arch, sizeof f->arch, "%.64s", strcmp(u.machine, "aarch64") == 0 ? "arm64" : u.machine);
    if (gethostname(f->host, sizeof f->host - 1) != 0) f->host[0] = 0;
}
#endif

#ifndef _WIN32
/* the bytes of the UTF-8 character at s; 0 when there is none (the 0 at the end of the text stops the reading) */
static size_t utf8_len(const unsigned char* s) {
    unsigned b = s[0];
    size_t k = b >= 0xc2 && b < 0xe0 ? 2 : b >= 0xe0 && b < 0xf0 ? 3 : b >= 0xf0 && b < 0xf5 ? 4 : 0, j;
    for (j = 1; j < k; j++) if ((s[j] & 0xc0) != 0x80) return 0;
    if ((b == 0xe0 && s[1] < 0xa0) || (b == 0xed && s[1] > 0x9f) || (b == 0xf0 && s[1] < 0x90) || (b == 0xf4 && s[1] > 0x8f)) return 0;
    return k;
}
#endif

/* a text of the system that is not UTF-8 would fail the whole call: such a byte, and a control byte, becomes `?` */
static void push_plain(HpCall* c, char* s) {
#ifndef _WIN32
    unsigned char* p = (unsigned char*)s;
    while (*p) {
        size_t k = utf8_len(p);
        if (k) p += k;
        else { if (*p < 32 || *p > 126) *p = '?'; p++; }
    }
#endif
    hp_push_text(c, s, -1);
}

int32_t hp_sysinfo_read(HpCall* c, const char* path, int32_t writable) {
    Facts f;
    HpPin* pin = hp_pin_take(c, path);
    int32_t r;
    int i;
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
    push_num(c, f.cores < 1 ? 0 : (uint64_t)f.cores);
    push_num(c, f.gpus_known ? 1 : 0);
    for (i = 0; f.gpus_known && i < f.gpus; i++) {
        push_plain(c, f.gpu[i].name);
        if (f.gpu[i].has_memory) push_num(c, f.gpu[i].memory);
        else hp_push_text(c, "", -1);
    }
    return 0;
}
