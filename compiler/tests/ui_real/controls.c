/* controls.c: drives compiler/tests/ui_real/controls.hua on a real X server (no window manager). Built and run by run.sh.
   usage: controls <the program's output file>   Prints "FAIL <what>" per problem; exit status 1 when anything failed. */
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static Display* d;
static Window root, w;
static const char* out;
static int fails = 0;
static size_t seen = 0;

static void nap(int ms) { struct timespec t = { ms / 1000, (ms % 1000) * 1000000L }; nanosleep(&t, NULL); }

/* the program has printed this line since the last match */
static int expect(const char* line) {
    static char buf[65536];
    for (int tries = 0; tries < 300; tries++) {
        FILE* f = fopen(out, "r");
        size_t n = f ? fread(buf, 1, sizeof(buf) - 1, f) : 0;
        if (f) fclose(f);
        buf[n] = 0;
        for (char* p = buf + seen; p < buf + n;) {
            char* e = strchr(p, '\n');
            if (!e) break;
            if ((size_t)(e - p) == strlen(line) && strncmp(p, line, (size_t)(e - p)) == 0) { seen = (size_t)(e + 1 - buf); return 1; }
            p = e + 1;
        }
        nap(20);
    }
    printf("FAIL controls: no line \"%s\"; the program printed:\n%s", line, buf);
    fails++;
    return 0;
}

static void key(KeySym ks) {
    XEvent e;
    memset(&e, 0, sizeof(e));
    e.xkey.type = KeyPress; e.xkey.window = w; e.xkey.root = root; e.xkey.same_screen = True;
    e.xkey.keycode = XKeysymToKeycode(d, ks);
    XSendEvent(d, w, True, KeyPressMask, &e);
    e.xkey.type = KeyRelease;
    XSendEvent(d, w, True, KeyReleaseMask, &e);
    XFlush(d);
}

static Window find(const char* name) {
    for (int tries = 0; tries < 300; tries++) {
        Window r, p, *kids = NULL;
        unsigned n = 0;
        if (XQueryTree(d, root, &r, &p, &kids, &n)) {
            for (unsigned i = 0; i < n; i++) {
                char* s = NULL;
                XWindowAttributes a;
                if (XFetchName(d, kids[i], &s) && s && !strcmp(s, name) && XGetWindowAttributes(d, kids[i], &a) && a.map_state == IsViewable) {
                    Window found = kids[i];
                    XFree(s); XFree(kids);
                    return found;
                }
                if (s) XFree(s);
            }
            if (kids) XFree(kids);
        }
        nap(20);
    }
    return 0;
}

/* another client can take the pointer only while nobody holds it. (A refused try lifts the confinement in the X server, so
   the pointer is tried first.) */
static int grabbed(void) {
    int r = XGrabPointer(d, root, False, 0, GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    if (r == GrabSuccess) XUngrabPointer(d, CurrentTime);
    XSync(d, False);
    return r == AlreadyGrabbed;
}

static void pointer(int* x, int* y) {
    Window r, c;
    int rx, ry; unsigned m;
    *x = *y = -1;
    XQueryPointer(d, w, &r, &c, &rx, &ry, x, y, &m);
}

static void warp(int x, int y) { XWarpPointer(d, None, w, 0, 0, 0, 0, x, y); XSync(d, False); }

#define CHECK(c, what) do { if (!(c)) { printf("FAIL controls: %s\n", what); fails++; } } while (0)

int main(int argc, char** argv) {
    if (argc < 2 || !(d = XOpenDisplay(NULL))) { printf("FAIL controls: no display or no output file\n"); return 2; }
    out = argv[1];
    root = DefaultRootWindow(d);
    w = find("hua ui controls");
    if (!w) { printf("FAIL controls: no window\n"); return 1; }
    expect("open true");
    expect("scale:100");
    /* the desktop changes the dpi while the program runs; the same value again says nothing */
    const char* rm = "Xft.dpi:\t144\n";
    XChangeProperty(d, root, XA_RESOURCE_MANAGER, XA_STRING, 8, PropModeReplace, (const unsigned char*)rm, (int)strlen(rm));
    XFlush(d);
    expect("scale:150");
    XDeleteProperty(d, root, XA_RESOURCE_MANAGER);
    XFlush(d);
    expect("scale:100");
    /* the close button */
    XEvent e;
    memset(&e, 0, sizeof(e));
    e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.format = 32;
    e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
    e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSendEvent(d, w, False, 0, &e);
    XFlush(d);
    expect("close_request");
    nap(100);
    CHECK(find("hua ui controls") == w, "the window closed although it was asked to stay");
    key(XK_h); expect("cursor true");
    /* grab: held, and the pointer cannot leave */
    warp(50, 50);
    key(XK_g); expect("grab true");
    nap(200);
    warp(600, 500);
    int x, y;
    pointer(&x, &y);
    CHECK(x >= 0 && x < 320 && y >= 0 && y < 200, "a held pointer left the window");
    CHECK(grabbed(), "grab(true) holds no grab");
    key(XK_u); expect("ungrab true");
    nap(200);
    CHECK(!grabbed(), "grab(false) keeps the grab");
    /* relative: the pointer is put in the middle, moves are deltas */
    warp(30, 40);
    key(XK_r); expect("relative true");
    nap(200);
    pointer(&x, &y);
    CHECK(x == 160 && y == 100, "relative(true) does not centre the pointer");
    warp(170, 95);
    expect("rel:10,-5");
    nap(200);
    pointer(&x, &y);
    CHECK(x == 160 && y == 100, "the pointer is not put back after a move");
    warp(157, 102);
    expect("rel:-3,2");
    key(XK_s); expect("absolute true");
    nap(200);
    CHECK(!grabbed(), "relative(false) keeps the grab");
    warp(20, 25);
    expect("move:20,25");
    /* this program's own clipboard */
    key(XK_i); expect("image set true");
    key(XK_j); expect("image 40x30 same true text absent");
    key(XK_f); expect("files set true");
    key(XK_l); expect("files [/tmp/a b.txt;/tmp/caf\xc3\xa9 100%.png]");
    /* u.close() closes the window the close button may not */
    key(XK_q); expect("closed"); expect("quit");
    printf("ready %s\n", fails ? "bad" : "ok");
    return fails ? 1 : 0;
}
