/* x_keys.c: presses real keys (XTEST) on a private X server for compiler/tests/ui_keys/run.sh. Each argument is one step:
   +K press, -K release, K both (K is a key code such as 38, or a keysym name such as F1); @main @second @none give that
   window (no window) the keyboard; hold:MS waits; clip:TEXT offers TEXT as the clipboard; close asks the main window to
   close.  libXtst is loaded with dlopen, so only the libX11 headers are needed to build it. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <dlfcn.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static Display* d;
static Window cw;
static const char* offer = "";
static Atom CLIP, UTF8;
static int (*fake)(Display*, unsigned, int, unsigned long);

static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }
static void pump(int ms) {
    long end = now_ms() + ms;
    XFlush(d);
    do {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type != SelectionRequest) continue;
            XSelectionRequestEvent* r = &e.xselectionrequest;
            XSelectionEvent a;
            memset(&a, 0, sizeof(a));
            a.type = SelectionNotify; a.requestor = r->requestor; a.selection = r->selection; a.target = r->target; a.time = r->time;
            if (r->target == UTF8) { XChangeProperty(d, r->requestor, r->property, UTF8, 8, PropModeReplace, (const unsigned char*)offer, (int)strlen(offer)); a.property = r->property; }
            XSendEvent(d, r->requestor, False, 0, (XEvent*)&a);
            XFlush(d);
        }
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        poll(&p, 1, 5);
    } while (now_ms() < end);
}
static Window find(const char* name) {
    for (long end = now_ms() + 10000; now_ms() < end; pump(30)) {
        Window r, p, *kids = NULL, got = 0;
        unsigned n = 0;
        if (!XQueryTree(d, DefaultRootWindow(d), &r, &p, &kids, &n)) continue;
        for (unsigned i = 0; i < n; i++) {
            char* nm = NULL;
            XWindowAttributes at;
            if (XFetchName(d, kids[i], &nm) && nm) { if (!strcmp(nm, name) && XGetWindowAttributes(d, kids[i], &at) && at.map_state == IsViewable) got = kids[i]; XFree(nm); }
        }
        if (kids) XFree(kids);
        if (got) return got;
    }
    printf("FAIL no window \"%s\"\n", name);
    exit(1);
}
static void key(const char* k, int down) {
    char* end;
    long code = strtol(k, &end, 10);
    if (*end || code < 8) code = XKeysymToKeycode(d, XStringToKeysym(k));
    if (!code) { printf("FAIL no key %s\n", k); exit(1); }
    fake(d, (unsigned)code, down, 0);
    pump(25);
}

int main(int argc, char** argv) {
    void* h = dlopen("libXtst.so.6", RTLD_NOW);
    if (h) *(void**)&fake = dlsym(h, "XTestFakeKeyEvent");
    if (!fake) { printf("SKIP no libXtst.so.6\n"); return 77; }
    if (!(d = XOpenDisplay(NULL))) { printf("FAIL no display\n"); return 1; }
    CLIP = XInternAtom(d, "CLIPBOARD", False); UTF8 = XInternAtom(d, "UTF8_STRING", False);
    cw = XCreateSimpleWindow(d, DefaultRootWindow(d), -10, -10, 1, 1, 0, 0, 0);
    Window w = find("hua keys");
    pump(200);
    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (!strcmp(a, "@main")) XSetInputFocus(d, w, RevertToNone, CurrentTime);
        else if (!strcmp(a, "@second")) XSetInputFocus(d, find("hua keys 2"), RevertToNone, CurrentTime);
        else if (!strcmp(a, "@none")) XSetInputFocus(d, None, RevertToNone, CurrentTime);
        else if (!strncmp(a, "hold:", 5)) pump(atoi(a + 5));
        else if (!strncmp(a, "clip:", 5)) { offer = a + 5; XSetSelectionOwner(d, CLIP, cw, CurrentTime); }
        else if (!strcmp(a, "close")) {
            XEvent e;
            memset(&e, 0, sizeof(e));
            e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False); e.xclient.format = 32;
            e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
            XSendEvent(d, w, False, 0, &e);
        } else if (a[0] == '+' && a[1]) { key(a + 1, 1); continue; }
        else if (a[0] == '-' && a[1]) { key(a + 1, 0); continue; }
        else { key(a, 1); key(a, 0); continue; }
        pump(120);
    }
    return 0;
}
