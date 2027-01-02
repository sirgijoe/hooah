/* Reads the two windows of place_target.hua from the X server, closes the pop-out, checks the main window stayed, closes it. */
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
static Display* d;

static Window find(const char* name) {
    Window r, p, *kids = NULL, w = 0;
    unsigned n = 0;
    if (!XQueryTree(d, DefaultRootWindow(d), &r, &p, &kids, &n)) return 0;
    for (unsigned i = 0; i < n; i++) {
        char* nm = NULL;
        if (XFetchName(d, kids[i], &nm) && nm) { if (!strcmp(nm, name)) w = kids[i]; XFree(nm); }
    }
    if (kids) XFree(kids);
    return w;
}

static int is_at(const char* name, int x, int y, int w, int h, XWindowAttributes* a) {
    Window win = find(name);
    memset(a, 0, sizeof(*a));
    return win && XGetWindowAttributes(d, win, a) && a->x == x && a->y == y && a->width == w && a->height == h;
}

static int expect(const char* name, int x, int y, int w, int h, int tries) {
    XWindowAttributes a;
    for (int i = 0; i < tries; i++) {
        if (is_at(name, x, y, w, h, &a)) return 1;
        usleep(50000);
    }
    printf("FAIL place: \"%s\" is %d,%d,%d,%d, not %d,%d,%d,%d\n", name, a.x, a.y, a.width, a.height, x, y, w, h);
    return 0;
}

static void shut(const char* name) {
    XEvent e;
    Window w = find(name);
    if (!w) return;
    memset(&e, 0, sizeof(e));
    e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.format = 32;
    e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
    e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSendEvent(d, w, False, 0, &e);
    XSync(d, False);
}

int main(void) {
    if (!(d = XOpenDisplay(NULL))) return 2;
    int ok = expect("hua place pop", 20, 30, 600, 450, 400);
    ok &= expect("hua place main", 200, 150, 420, 330, 20);
    shut("hua place pop");
    sleep(1);
    ok &= expect("hua place main", 200, 150, 420, 330, 1);
    shut("hua place main");
    if (ok) printf("ok   place: each window is where it was put\n");
    return !ok;
}
