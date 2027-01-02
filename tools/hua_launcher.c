/* tools/hua_launcher.c: Native Windows launcher for Hooah (`hua.exe`).
 * Replaces `hua.cmd` to eliminate cmd.exe metacharacter parsing (BatBadBut),
 * pass every argument losslessly to `hua.ps1` (including empty strings, quotes,
 * backslashes, Unicode, and shell metacharacters), and bypass PowerShell
 * startup latency (~250-470 ms) for direct compiler tools.
 * Build (MSVC): cl /nologo /O2 /W3 /D_CRT_SECURE_NO_WARNINGS tools\hua_launcher.c /Fe:hua.exe
 */
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <wchar.h>
#include <stdlib.h>
#include <stdio.h>

typedef struct {
    wchar_t* data;
    size_t len;
    size_t cap;
} WBuf;

static void wb_reserve(WBuf* b, size_t add) {
    if (b->len + add + 1 <= b->cap) return;
    size_t ncap = b->cap ? b->cap * 2 : 512;
    while (ncap < b->len + add + 1) ncap *= 2;
    b->data = (wchar_t*)realloc(b->data, ncap * sizeof(wchar_t));
    if (!b->data) ExitProcess(1);
    b->cap = ncap;
}

static void wb_push(WBuf* b, wchar_t c) {
    wb_reserve(b, 1);
    b->data[b->len++] = c;
    b->data[b->len] = L'\0';
}

static void wb_str(WBuf* b, const wchar_t* s) {
    size_t n = wcslen(s);
    wb_reserve(b, n);
    memcpy(b->data + b->len, s, n * sizeof(wchar_t));
    b->len += n;
    b->data[b->len] = L'\0';
}

static void wb_arg(WBuf* b, const wchar_t* arg) {
    if (b->len > 0) wb_push(b, L' ');
    int need_quotes = (arg[0] == L'\0');
    for (const wchar_t* p = arg; *p; p++) {
        if (*p == L' ' || *p == L'\t' || *p == L'\n' || *p == L'\v' || *p == L'"') {
            need_quotes = 1;
            break;
        }
    }
    if (!need_quotes) {
        wb_str(b, arg);
        return;
    }
    wb_push(b, L'"');
    for (const wchar_t* p = arg; ; p++) {
        size_t bs = 0;
        while (*p == L'\\') { bs++; p++; }
        if (*p == L'\0') {
            for (size_t i = 0; i < bs * 2; i++) wb_push(b, L'\\');
            break;
        } else if (*p == L'"') {
            for (size_t i = 0; i < bs * 2 + 1; i++) wb_push(b, L'\\');
            wb_push(b, L'"');
        } else {
            for (size_t i = 0; i < bs; i++) wb_push(b, L'\\');
            wb_push(b, *p);
        }
    }
    wb_push(b, L'"');
}

/* Encode argv[1..argc-1] as "N:hex0;hex1;..." (UTF-8 hex) so PowerShell -File never mangles quotes or empty args */
static void encode_args_hex(WBuf* out, int argc, wchar_t** argv) {
    static const wchar_t hex[] = L"0123456789ABCDEF";
    wchar_t hdr[32];
    swprintf(hdr, 32, L"%d:", argc > 1 ? argc - 1 : 0);
    wb_str(out, hdr);
    for (int i = 1; i < argc; i++) {
        if (i > 1) wb_push(out, L';');
        int need = WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, NULL, 0, NULL, NULL);
        if (need <= 1) continue;
        char* u8 = (char*)malloc((size_t)need);
        if (!u8) ExitProcess(1);
        WideCharToMultiByte(CP_UTF8, 0, argv[i], -1, u8, need, NULL, NULL);
        for (int j = 0; j < need - 1; j++) {
            unsigned char c = (unsigned char)u8[j];
            wb_push(out, hex[c >> 4]);
            wb_push(out, hex[c & 0xF]);
        }
        free(u8);
    }
}

static int is_direct_cmd(const wchar_t* cmd) {
    static const wchar_t* const direct[] = {
        L"outline", L"context", L"slice", L"impact", L"deps", L"search",
        L"rename", L"fm", L"fmt", L"lsp", L"mcp", L"new",
        L"diagnose", L"version", L"--version", L"-V", L"flag-usage", NULL
    };
    for (int i = 0; direct[i]; i++) {
        if (wcscmp(cmd, direct[i]) == 0) return 1;
    }
    return 0;
}

/* `app` is a full path, so nothing is searched for. */
static int run_child(const wchar_t* app, wchar_t* cmdline) {
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessW(app, cmdline, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        fwprintf(stderr, L"hua: failed to launch %ls (error %lu)\n",
                 app, (unsigned long)GetLastError());
        return 1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

int wmain(int argc, wchar_t** argv) {
    wchar_t self[32768];
    DWORD n = GetModuleFileNameW(NULL, self, 32768);
    if (n == 0 || n >= 32768) {
        fwprintf(stderr, L"hua: cannot determine executable path\n");
        return 1;
    }
    wchar_t* slash = wcsrchr(self, L'\\');
    if (slash) *slash = L'\0';

    wchar_t bin_exe[32768];
    swprintf(bin_exe, 32768, L"%ls\\bin\\hua.exe", self);

    /* Direct fast path: zero PowerShell startup overhead (<5 ms) */
    if (argc >= 2 && is_direct_cmd(argv[1]) && GetFileAttributesW(bin_exe) != INVALID_FILE_ATTRIBUTES) {
        WBuf cmd = {0};
        wb_arg(&cmd, bin_exe);
        for (int i = 1; i < argc; i++) wb_arg(&cmd, argv[i]);
        int rc = run_child(bin_exe, cmd.data);
        free(cmd.data);
        return rc;
    }

    /* PowerShell delegation path: lossless UTF-8 hex env var, zero cmd.exe */
    wchar_t ps1[32768];
    swprintf(ps1, 32768, L"%ls\\hua.ps1", self);

    WBuf enc = {0};
    encode_args_hex(&enc, argc, argv);
    SetEnvironmentVariableW(L"HUA_LAUNCHER_ARGS", enc.data);
    free(enc.data);

    /* the system's own PowerShell by its full path: a bare name is looked for in the current folder too */
    wchar_t sys[MAX_PATH + 1];
    UINT sl = GetSystemDirectoryW(sys, MAX_PATH);
    if (sl == 0 || sl >= MAX_PATH) {
        fwprintf(stderr, L"hua: cannot find the system folder\n");
        return 1;
    }
    wchar_t ps_exe[MAX_PATH + 64];
    swprintf(ps_exe, MAX_PATH + 64, L"%ls\\WindowsPowerShell\\v1.0\\powershell.exe", sys);

    WBuf cmd = {0};
    wb_arg(&cmd, ps_exe);
    wb_arg(&cmd, L"-NoProfile");
    wb_arg(&cmd, L"-ExecutionPolicy");
    wb_arg(&cmd, L"Bypass");
    wb_arg(&cmd, L"-File");
    wb_arg(&cmd, ps1);

    int rc = run_child(ps_exe, cmd.data);
    free(cmd.data);
    return rc;
}
