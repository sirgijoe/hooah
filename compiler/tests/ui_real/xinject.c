/* xinject.c: plays the keyboard and mouse for compiler/tests/ui_real/app.hua on a real X server, and reads the window's
   pixels back (XGetImage) to compare them with what the program drew.  It is also the drag source for file drops (XDND).  Built and run by run.sh (needs the X11 headers
   and libX11; run.sh skips the whole test when they are not there).   usage: xinject <expected-pixels-file>
   Prints "ok <what>" or "FAIL <what>" per check; exit status 1 when anything failed. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>

static Display* d;
static Window root, cw;
static int fails = 0;
static char* offer = NULL;                 /* the clipboard text this program offers */
static Atom A_CLIP, A_UTF8, A_TARGETS, A_PROT, A_DEL, A_INJ;

#define CHECK(cond, ...) do { if (cond) { printf("ok   "); printf(__VA_ARGS__); printf("\n"); } else { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static long now_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000L + t.tv_nsec / 1000000L; }

/* drag-source mode: this program drags onto the window as a file manager does (XDND version 5) */
static Atom A_DSEL, A_URIS, A_ENTER, A_POS, A_STATUS, A_DROP, A_LEAVE, A_FINISHED, A_COPY, A_AWARE, A_TYPELIST;
static const char* drag_data = "";
static int st_seen = 0, st_accept = 0, fin_seen = 0, fin_ok = 0;

static void answer_request(XSelectionRequestEvent* r) {
    XSelectionEvent a;
    memset(&a, 0, sizeof(a));
    a.type = SelectionNotify; a.requestor = r->requestor; a.selection = r->selection; a.target = r->target; a.time = r->time; a.property = None;
    if (r->selection == A_DSEL && r->target == A_URIS) {
        XChangeProperty(d, r->requestor, r->property, A_URIS, 8, PropModeReplace, (const unsigned char*)drag_data, (int)strlen(drag_data));
        a.property = r->property;
    } else if (offer && r->selection == A_CLIP) {
        if (r->target == A_TARGETS) { Atom l[2] = { A_TARGETS, A_UTF8 }; XChangeProperty(d, r->requestor, r->property, XA_ATOM, 32, PropModeReplace, (unsigned char*)l, 2); a.property = r->property; }
        else if (r->target == A_UTF8) { XChangeProperty(d, r->requestor, r->property, A_UTF8, 8, PropModeReplace, (unsigned char*)offer, (int)strlen(offer)); a.property = r->property; }
    }
    XSendEvent(d, r->requestor, False, 0, (XEvent*)&a);
    XFlush(d);
}

static int got_notify = 0;
static void pump(int ms) {
    long end = now_ms() + ms;
    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == SelectionRequest) answer_request(&e.xselectionrequest);
            else if (e.type == ClientMessage && e.xclient.message_type == A_STATUS) { st_seen = 1; st_accept = (int)(e.xclient.data.l[1] & 1); }
            else if (e.type == ClientMessage && e.xclient.message_type == A_FINISHED) { fin_seen = 1; fin_ok = (int)(e.xclient.data.l[1] & 1); }
            else if (e.type == SelectionNotify) got_notify = e.xselection.property != None ? 1 : 2;
        }
        long left = end - now_ms();
        if (left <= 0) break;
        struct pollfd p = { ConnectionNumber(d), POLLIN, 0 };
        poll(&p, 1, (int)(left > 20 ? 20 : left));
    }
}

static Window find_window(const char* name, int ms) {
    long end = now_ms() + ms;
    do {
        Window r, p, *kids = NULL;
        unsigned n = 0;
        if (XQueryTree(d, root, &r, &p, &kids, &n)) {
            for (unsigned i = 0; i < n; i++) {
                char* nm = NULL;
                if (XFetchName(d, kids[i], &nm) && nm) {
                    int same = strcmp(nm, name) == 0;
                    XFree(nm);
                    if (same) { Window w = kids[i]; XFree(kids); return w; }
                }
            }
            if (kids) XFree(kids);
        }
        pump(30);
    } while (now_ms() < end);
    return 0;
}

static unsigned long pixel(Window w, int x, int y) {
    XImage* im = XGetImage(d, w, x, y, 1, 1, AllPlanes, ZPixmap);
    if (!im) return 0xFFFFFFFFUL;
    unsigned long v = XGetPixel(im, 0, 0);
    XDestroyImage(im);
    return v & 0xFFFFFF;
}

static void send_key(Window w, KeySym ks, unsigned state) {
    XKeyEvent e;
    memset(&e, 0, sizeof(e));
    e.type = KeyPress; e.display = d; e.window = w; e.root = root; e.time = CurrentTime; e.x = 5; e.y = 5; e.state = state;
    e.keycode = XKeysymToKeycode(d, ks); e.same_screen = True;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
    pump(110);
    e.type = KeyRelease;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
}

static void send_button(Window w, int type, unsigned button, int x, int y, unsigned state) {
    XButtonEvent e;
    memset(&e, 0, sizeof(e));
    e.type = type; e.display = d; e.window = w; e.root = root; e.time = CurrentTime; e.x = x; e.y = y; e.state = state; e.button = button; e.same_screen = True;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
    pump(60);
}

static void send_motion(Window w, int x, int y, unsigned state) {
    XMotionEvent e;
    memset(&e, 0, sizeof(e));
    e.type = MotionNotify; e.display = d; e.window = w; e.root = root; e.time = CurrentTime; e.x = x; e.y = y; e.state = state; e.same_screen = True;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
    pump(60);
}

static void send_leave(Window w) {
    XCrossingEvent e;
    memset(&e, 0, sizeof(e));
    e.type = LeaveNotify; e.display = d; e.window = w; e.root = root; e.time = CurrentTime; e.mode = NotifyNormal; e.detail = NotifyAncestor; e.same_screen = True;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
    pump(60);
}

static void send_close(Window w) {
    XClientMessageEvent e;
    memset(&e, 0, sizeof(e));
    e.type = ClientMessage; e.display = d; e.window = w; e.message_type = A_PROT; e.format = 32; e.data.l[0] = (long)A_DEL; e.data.l[1] = CurrentTime;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
    pump(200);
}

static void dnd_send(Window w, Atom type, long l1, long l2, long l3, long l4) {
    XClientMessageEvent e;
    memset(&e, 0, sizeof(e));
    e.type = ClientMessage; e.display = d; e.window = w; e.message_type = type; e.format = 32;
    e.data.l[0] = (long)cw; e.data.l[1] = l1; e.data.l[2] = l2; e.data.l[3] = l3; e.data.l[4] = l4;
    XSendEvent(d, w, False, 0, (XEvent*)&e);
    XFlush(d);
}

static int dnd_aware(Window w) {
    Atom type; int fmt; unsigned long n = 0, after; unsigned char* data = NULL;
    int v = 0;
    if (XGetWindowProperty(d, w, A_AWARE, 0, 1, False, XA_ATOM, &type, &fmt, &n, &after, &data) == Success && data) {
        if (type == XA_ATOM && fmt == 32 && n == 1) v = (int)*(unsigned long*)data;
        XFree(data);
    }
    return v;
}

/* one whole drag of `types` onto w.  many: more than three types, listed in XdndTypeList.  leave: the drag goes away
   without a drop.  force: drop even when refused (a source that ignores the answer) */
static void drag(Window w, const char* what, const Atom* types, int nt, const char* data, int leave, int force, int want_accept, int want_ok) {
    drag_data = data;
    st_seen = st_accept = fin_seen = fin_ok = 0;
    XSetSelectionOwner(d, A_DSEL, cw, CurrentTime);
    long flags = 5L << 24, t[3] = { 0, 0, 0 };
    if (nt > 3) { XChangeProperty(d, cw, A_TYPELIST, XA_ATOM, 32, PropModeReplace, (const unsigned char*)types, nt); flags |= 1; }
    for (int i = 0; i < nt && i < 3; i++) t[i] = (long)types[i];
    dnd_send(w, A_ENTER, flags, t[0], t[1], t[2]);
    dnd_send(w, A_POS, 0, (40L << 16) | 40, CurrentTime, (long)A_COPY);
    for (int i = 0; i < 80 && !st_seen; i++) pump(25);
    CHECK(st_seen && st_accept == want_accept, "drag of %s: the window %s it (status %d, accept %d)", what, want_accept ? "accepts" : "refuses", st_seen, st_accept);
    if (leave) dnd_send(w, A_LEAVE, 0, 0, 0, 0);
    else if (st_accept || force) {
        dnd_send(w, A_DROP, 0, CurrentTime, 0, 0);
        for (int i = 0; i < 80 && !fin_seen; i++) pump(25);
        CHECK(fin_seen && fin_ok == want_ok, "drag of %s: finished, %s (finished %d, ok %d)", what, want_ok ? "taken" : "not taken", fin_seen, fin_ok);
    } else dnd_send(w, A_LEAVE, 0, 0, 0, 0);
    pump(150);
}

static void drag_files(Window w) {
    Atom uris[1] = { A_URIS }, text[2] = { A_UTF8, XA_STRING };
    Atom many[5] = { A_UTF8, XA_STRING, A_TARGETS, XInternAtom(d, "text/plain", False), A_URIS };
    CHECK(dnd_aware(w) == 5, "the window says it takes drops (XdndAware %d)", dnd_aware(w));
    drag(w, "one file", uris, 1, "file:///tmp/one.txt\r\n", 0, 0, 1, 1);
    drag(w, "three files", uris, 1, "# a comment\r\nfile:///tmp/a\r\nfile://localhost/tmp/b\r\nfile:/tmp/c\r\n", 0, 0, 1, 1);
    drag(w, "spaces and UTF-8", uris, 1, "file:///tmp/my%20dir/h%C3%A9llo%20%E2%98%83%23%25.txt\r\n", 0, 0, 1, 1);
    drag(w, "a raw UTF-8 path, no final newline", uris, 1, "file:///tmp/\xc3\xbcn/100%", 0, 0, 1, 1);
    drag(w, "five types", many, 5, "file:///tmp/many\n", 0, 0, 1, 1);
    {   /* more files than the event ring has slots, and a path longer than one of its slots */
        static char big[200000];
        size_t k = 0;
        for (int i = 0; i < 3000; i++) k += (size_t)snprintf(big + k, sizeof(big) - k, "file:///tmp/all/f%d.txt\r\n", i);
        drag(w, "3000 files", uris, 1, big, 0, 0, 1, 1);
        k = (size_t)snprintf(big, sizeof(big), "file:///tmp/long");
        for (int i = 0; i < 40; i++) k += (size_t)snprintf(big + k, sizeof(big) - k, "/%0100d", i);
        drag(w, "a path of 4000 bytes", uris, 1, big, 0, 0, 1, 1);
    }
    drag(w, "text only", text, 2, "file:///tmp/NO1", 0, 0, 0, 0);
    drag(w, "text only, dropped anyway", text, 2, "file:///tmp/NO2", 0, 1, 0, 0);
    drag(w, "a web link", uris, 1, "https://example.com/x\r\nfile://elsewhere.invalid/NO3\r\nfile:///tmp/NO%00\r\n", 0, 0, 1, 0);
    drag(w, "a file that leaves again", uris, 1, "file:///tmp/NO4", 1, 0, 1, 0);
}

/* the clipboard text as the program offers it, "" when nobody does */
static char* read_clipboard(void) {
    for (int tries = 0; tries < 20; tries++) {
        if (XGetSelectionOwner(d, A_CLIP) == None) { pump(100); continue; }
        got_notify = 0;
        XConvertSelection(d, A_CLIP, A_UTF8, A_INJ, cw, CurrentTime);
        XFlush(d);
        for (int i = 0; i < 40 && !got_notify; i++) pump(25);
        if (got_notify == 1) {
            Atom type; int fmt; unsigned long n, after; unsigned char* data = NULL;
            if (XGetWindowProperty(d, cw, A_INJ, 0, 1 << 16, True, AnyPropertyType, &type, &fmt, &n, &after, &data) == Success && data) {
                char* r = (char*)malloc(n + 1);
                memcpy(r, data, n); r[n] = 0;
                XFree(data);
                return r;
            }
        }
        pump(100);
    }
    return strdup("");
}

static unsigned want(unsigned char r, unsigned char g, unsigned char b) { return ((unsigned)r << 16) | ((unsigned)g << 8) | b; }

static void check_pixels(Window w, const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { CHECK(0, "open the expected pixels %s", path); return; }
    XWindowAttributes at;
    XGetWindowAttributes(d, w, &at);
    XImage* im = XGetImage(d, w, 0, 0, at.width, at.height, AllPlanes, ZPixmap);
    int x, y, bad = 0, n = 0;
    unsigned v;
    while (fscanf(f, "%d %d %x", &x, &y, &v) == 3) {
        n++;
        if (!im || x >= at.width || y >= at.height || (XGetPixel(im, x, y) & 0xFFFFFF) != v) { if (bad < 5) printf("     pixel %d,%d is %06lx, expected %06x\n", x, y, im ? XGetPixel(im, x, y) & 0xFFFFFF : 0UL, v); bad++; }
    }
    fclose(f);
    CHECK(n > 4000 && bad == 0, "text and image pixels equal the fake window's (%d compared, %d differ)", n, bad);
    /* ui.text: transparent background, cyan on the dark blue: some pixels are clearly cyan, none outside the box */
    int cyan = 0, outside = 0;
    for (y = 140; y < 175; y++) for (x = 20; x < 200; x++) {
        unsigned long p = im ? XGetPixel(im, x, y) & 0xFFFFFF : 0;
        if ((p >> 8 & 255) > 0x80 && (p & 255) > 0x80) cyan++;
    }
    for (x = 0; x < 320; x++) { unsigned long p = im ? XGetPixel(im, x, 135) & 0xFFFFFF : 0; if (p != 0x102030) outside++; }
    CHECK(cyan > 40 && outside == 0, "ui.text drew semibold text (%d cyan pixels, %d stray above it)", cyan, outside);
    if (im) XDestroyImage(im);
}

int main(int argc, char** argv) {
    if (argc < 2) return 2;
    d = XOpenDisplay(NULL);
    if (!d) { printf("FAIL xinject cannot open the display\n"); return 2; }
    root = DefaultRootWindow(d);
    cw = XCreateSimpleWindow(d, root, -10, -10, 1, 1, 0, 0, 0);
    A_CLIP = XInternAtom(d, "CLIPBOARD", False); A_UTF8 = XInternAtom(d, "UTF8_STRING", False); A_TARGETS = XInternAtom(d, "TARGETS", False);
    A_PROT = XInternAtom(d, "WM_PROTOCOLS", False); A_DEL = XInternAtom(d, "WM_DELETE_WINDOW", False); A_INJ = XInternAtom(d, "INJ_CLIP", False);
    A_DSEL = XInternAtom(d, "XdndSelection", False); A_URIS = XInternAtom(d, "text/uri-list", False);
    A_ENTER = XInternAtom(d, "XdndEnter", False); A_POS = XInternAtom(d, "XdndPosition", False); A_STATUS = XInternAtom(d, "XdndStatus", False);
    A_DROP = XInternAtom(d, "XdndDrop", False); A_LEAVE = XInternAtom(d, "XdndLeave", False); A_FINISHED = XInternAtom(d, "XdndFinished", False);
    A_COPY = XInternAtom(d, "XdndActionCopy", False); A_AWARE = XInternAtom(d, "XdndAware", False); A_TYPELIST = XInternAtom(d, "XdndTypeList", False);
    Window w = find_window("hua ui test", 15000);
    CHECK(w != 0, "the program's window appeared");
    if (!w) return 1;
    for (int i = 0; i < 100 && pixel(w, 5, 5) != 0x102030; i++) pump(50);
    CHECK(pixel(w, 5, 5) == 0x102030, "ui.clear colour shows");
    CHECK(pixel(w, 20, 20) == 0xff0000 && pixel(w, 69, 49) == 0xff0000, "ui.rect fills its corners");
    CHECK(pixel(w, 70, 20) == 0x102030 && pixel(w, 19, 20) == 0x102030 && pixel(w, 20, 50) == 0x102030, "ui.rect stops at its edge");
    CHECK(pixel(w, 130, 40) == 0x00ff00 && pixel(w, 130, 20) == 0x00ff00 && pixel(w, 100, 20) == 0x102030 && pixel(w, 159, 59) == 0x102030, "ui.box is rounded");
    CHECK(pixel(w, 300, 20) == 0xffffff && pixel(w, 315, 20) == 0xffffff && pixel(w, 302, 24) == 0x102030 && pixel(w, 300, 48) == 0xffffff && pixel(w, 300, 52) == 0x102030, "ui.glyph draws its bitmap");
    {
        unsigned a = 128, r = (255 * a + 0x10 * (255 - a) + 127) / 255, g = (255 * a + 0x20 * (255 - a) + 127) / 255, b = (255 * a + 0x30 * (255 - a) + 127) / 255;
        CHECK(pixel(w, 200, 100) == 0xff0000 && pixel(w, 201, 100) == 0x0000ff && pixel(w, 200, 101) == 0x00ff00 && pixel(w, 201, 101) == want((unsigned char)r, (unsigned char)g, (unsigned char)b), "ui.draw_image shows opaque and half-clear pixels");
    }
    CHECK(pixel(w, 315, 195) == 0x0000ff, "a rectangle at the window's far corner");
    check_pixels(w, argv[1]);

    /* keys */
    send_key(w, XK_a, 0);
    send_key(w, XK_a, ShiftMask);
    send_key(w, XK_Tab, 0);
    send_key(w, XK_Tab, ShiftMask);
    send_key(w, XK_Return, 0);
    send_key(w, XK_Return, ControlMask);
    send_key(w, XK_Return, ShiftMask);
    send_key(w, XK_Escape, 0);
    send_key(w, XK_Left, 0);
    send_key(w, XK_BackSpace, 0);
    send_key(w, XK_Delete, 0);
    send_key(w, XK_Up, 0);
    send_key(w, XK_Down, 0);
    send_key(w, XK_Home, 0);
    send_key(w, XK_End, 0);
    send_key(w, XK_Prior, 0);
    send_key(w, XK_Next, 0);
    send_key(w, XK_space, 0);
    send_key(w, XK_c, ControlMask);
    send_key(w, XK_b, ControlMask);
    send_key(w, XK_z, ControlMask | ShiftMask);
    send_key(w, XK_q, Mod1Mask);
    send_key(w, XK_5, 0);
    /* mouse */
    send_motion(w, 30, 40, 0);
    send_button(w, ButtonPress, 1, 30, 40, 0);
    send_motion(w, 35, 45, Button1Mask);
    send_button(w, ButtonRelease, 1, 35, 45, Button1Mask);
    send_button(w, ButtonPress, 3, 10, 10, 0);
    send_button(w, ButtonRelease, 3, 10, 10, Button3Mask);
    send_button(w, ButtonPress, 4, 10, 10, 0);
    send_button(w, ButtonPress, 5, 10, 10, 0);
    send_leave(w);
    send_button(w, ButtonPress, 1, 50, 50, 0);
    send_button(w, ButtonRelease, 1, 50, 50, Button1Mask);
    send_button(w, ButtonPress, 1, 50, 50, 0);
    send_button(w, ButtonRelease, 1, 50, 50, Button1Mask);
    /* clipboard: the program offers it, then asks for ours */
    send_key(w, XK_c, 0);
    { char* t = read_clipboard(); CHECK(strcmp(t, "h\xc3\xa9llo w\xc3\xb6rld") == 0, "the clipboard the program set can be read by another client (got \"%s\")", t); free(t); }
    send_key(w, XK_v, ControlMask);
    offer = strdup("from outside \xc3\xbcn\xc3\xaf");
    XSetSelectionOwner(d, A_CLIP, cw, CurrentTime);
    XFlush(d);
    pump(100);
    send_key(w, XK_x, 0);
    pump(300);
    send_key(w, XK_v, ControlMask);
    pump(300);
    send_key(w, XK_w, 0);
    /* resize, geometry, place */
    XResizeWindow(d, w, 400, 300);
    XFlush(d);
    pump(400);
    CHECK(pixel(w, 395, 295) == 0x0000ff && pixel(w, 25, 25) == 0xff0000 && pixel(w, 5, 5) == 0x102030, "after a resize the program's redraw fills the new size");
    send_key(w, XK_g, 0);
    send_key(w, XK_p, 0);
    pump(300);
    { XWindowAttributes at; XGetWindowAttributes(d, w, &at); CHECK(at.width == 500 && at.height == 400, "ui.place resized the window (%dx%d)", at.width, at.height); }
    CHECK(pixel(w, 495, 395) == 0x0000ff, "the redraw after ui.place fills the window");
    /* a second window */
    send_key(w, XK_2, 0);
    Window w2 = find_window("second", 5000);
    CHECK(w2 != 0, "the second window appeared");
    if (w2) {
        for (int i = 0; i < 60 && pixel(w2, 5, 5) != 0x0000ff; i++) pump(50);
        CHECK(pixel(w2, 5, 5) == 0x0000ff && pixel(w2, 199, 119) == 0x0000ff, "the second window shows what was drawn on it");
        send_button(w2, ButtonPress, 1, 5, 5, 0);
        send_button(w2, ButtonRelease, 1, 5, 5, Button1Mask);
        send_key(w2, XK_z, 0);
        drag(w2, "a file onto the second window", &A_URIS, 1, "file:///tmp/second", 0, 0, 1, 1);
        send_close(w2);
    }
    drag_files(w);
    /* ticks, then close */
    send_key(w, XK_t, 0);
    pump(400);
    send_close(w);
    pump(300);
    printf(fails ? "xinject: FAILED\n" : "xinject: all checks passed\n");
    return fails ? 1 : 0;
}
