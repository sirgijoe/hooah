/* nowin.c (a copy of windemo.c): reads the title of the program's window, to show that hp_window gives the real one. The file is shared by two plugins:
   windemo, which needs `ui`, and nowin, which does not and gets no window. */
#include <stdint.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#define _GNU_SOURCE 1
#include <dlfcn.h>
#endif
#include "hua_plugin.h"

#ifndef PLUGIN
#define PLUGIN(name) hp_nowin_##name
#endif

int32_t PLUGIN(title)(HpCall* c) {
    HpWindow w;
    if (!hp_window(c, &w)) { hp_absent(c); return 0; }
#ifdef _WIN32
    wchar_t t[200];
    char u[800];
    int n = GetWindowTextW((HWND)w.window, t, 200);
    n = WideCharToMultiByte(CP_UTF8, 0, t, n, u, sizeof u, NULL, NULL);
    hp_text(c, u, n);
#elif defined(__APPLE__)
    /* UNTESTED-MAC: [[view window] title] */
    void* (*msg)(void*, void*) = (void* (*)(void*, void*))dlsym(RTLD_DEFAULT, "objc_msgSend");
    void* (*sel)(const char*) = (void* (*)(const char*))dlsym(RTLD_DEFAULT, "sel_registerName");
    if (!msg || !sel) { hp_fail(c, 1, "no Objective-C runtime", -1); return 1; }
    hp_text(c, (const char*)msg(msg(msg(w.window, sel("window")), sel("title")), sel("UTF8String")), -1);
#else
    void* x = dlopen("libX11.so.6", RTLD_NOW);
    int (*fetch)(void*, unsigned long, char**) = x ? (int (*)(void*, unsigned long, char**))dlsym(x, "XFetchName") : NULL;
    char* name = NULL;
    if (!fetch || !fetch(w.display, (unsigned long)w.window, &name) || !name) { hp_fail(c, 1, "the window has no name", -1); return 1; }
    hp_text(c, name, -1);
#endif
    return 0;
}
