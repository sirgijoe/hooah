/* shim.c: the C half of dns: which name servers this computer uses, best first, as address texts without a port. It reads settings
   and sends nothing; every packet goes through the program's net.Net (dns.hua).
     Windows       GetAdaptersAddresses (iphlpapi): the servers of the adapters that are up, lowest metric first
     Linux, macOS  the `nameserver` lines of /etc/resolv.conf
   Left out: an address with a zone (fe80::1%eth0) and the placeholders fec0:0:0:ffff::1 to 3 that Windows lists when there is none. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define E_READ (-201)   /* the settings cannot be read */

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2ipdef.h>
#include <windows.h>
#include <iphlpapi.h>
#include "hua_plugin.h"

typedef struct { ULONG metric; ULONG order; char text[48]; } Server;

static int by_metric(const void* a, const void* b) {
    const Server* x = (const Server*)a; const Server* y = (const Server*)b;
    if (x->metric != y->metric) return x->metric < y->metric ? -1 : 1;
    return x->order < y->order ? -1 : x->order > y->order;
}
/* 1: `out` holds the address; 0: it is one that is left out */
static int address(const struct sockaddr* sa, char* out, size_t cap) {
    if (sa->sa_family == AF_INET) {
        const unsigned char* b = (const unsigned char*)&((const struct sockaddr_in*)sa)->sin_addr;
        snprintf(out, cap, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
        return 1;
    }
    if (sa->sa_family == AF_INET6) {
        const unsigned char* b = (const unsigned char*)&((const struct sockaddr_in6*)sa)->sin6_addr;
        int i;
        size_t n = 0;
        if (b[0] == 0xfe && b[1] >= 0x80) return 0;   /* link-local needs its zone; fec0:: are the placeholders */
        for (i = 0; i < 16; i += 2) n += (size_t)snprintf(out + n, cap - n, i ? ":%x" : "%x", b[i] << 8 | b[i + 1]);
        return 1;
    }
    return 0;
}
int32_t hp_dns_servers(HpCall* c) {
    const ULONG flags = GAA_FLAG_SKIP_UNICAST | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_FRIENDLY_NAME;
    ULONG size = 32768, r = ERROR_BUFFER_OVERFLOW;
    IP_ADAPTER_ADDRESSES *all = NULL, *a;
    Server list[64];
    size_t n = 0, i;
    int tries;
    for (tries = 0; tries < 4 && r == ERROR_BUFFER_OVERFLOW; tries++) {   /* the list can grow between two calls */
        free(all);
        all = (IP_ADAPTER_ADDRESSES*)malloc(size);
        if (!all) { hp_fail(c, 1, "out of memory", -1); return 1; }
        r = GetAdaptersAddresses(AF_UNSPEC, flags, NULL, all, &size);
    }
    if (r != NO_ERROR && r != ERROR_NO_DATA) {
        char m[96];
        snprintf(m, sizeof m, "Windows does not give its network settings (error %lu)", (unsigned long)r);
        free(all);
        hp_fail(c, E_READ, m, -1);
        return 1;
    }
    for (a = r == NO_ERROR ? all : NULL; a; a = a->Next) {
        IP_ADAPTER_DNS_SERVER_ADDRESS* d;
        if (a->OperStatus != IfOperStatusUp) continue;
        for (d = a->FirstDnsServerAddress; d && n < sizeof list / sizeof *list; d = d->Next) {
            if (!address(d->Address.lpSockaddr, list[n].text, sizeof list[n].text)) continue;
            list[n].metric = d->Address.lpSockaddr->sa_family == AF_INET ? a->Ipv4Metric : a->Ipv6Metric;
            list[n].order = (ULONG)n;
            n++;
        }
    }
    qsort(list, n, sizeof *list, by_metric);
    for (i = 0; i < n; i++) hp_push_text(c, list[i].text, -1);
    free(all);
    return 0;
}

#else
#include "hua_plugin.h"

int32_t hp_dns_servers(HpCall* c) {
    char line[512];
    int whole = 1;   /* the last piece ended a line, so this one starts one */
    FILE* f = fopen("/etc/resolv.conf", "r");
    if (!f) return 0;   /* no such file: no servers */
    while (fgets(line, sizeof line, f)) {
        int start = whole;
        char *p = line, *e;
        whole = strchr(line, '\n') != NULL;
        if (!start || strncmp(p, "nameserver", 10) != 0) continue;
        p += 10;
        if (*p != ' ' && *p != '\t') continue;
        while (*p == ' ' || *p == '\t') p++;
        for (e = p; (*e >= '0' && *e <= '9') || (*e >= 'a' && *e <= 'f') || (*e >= 'A' && *e <= 'F') || *e == '.' || *e == ':'; e++) { }
        if (e == p || *e == '%') continue;
        hp_push_text(c, p, (int64_t)(e - p));
    }
    fclose(f);
    return 0;
}
#endif
