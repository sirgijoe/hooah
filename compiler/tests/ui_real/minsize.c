/* minsize: reads WM_NORMAL_HINTS of the window named argv[1] until it is argv[2] x argv[3], for compiler/tests/ui_real/minsize.hua.
   Xvfb has no window manager, so the hint is what can be checked: a window manager is what holds a drag to it. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char** argv) {
    Display* d = XOpenDisplay(NULL);
    long got_w = -1, got_h = -1, flags = 0;
    if (argc < 4 || !d) return 2;
    for (int t = 0; t < 100; t++) {
        Window r, p, *kids = NULL, w = 0;
        unsigned n = 0;
        if (XQueryTree(d, DefaultRootWindow(d), &r, &p, &kids, &n)) {
            for (unsigned i = 0; i < n; i++) {
                char* nm = NULL;
                if (XFetchName(d, kids[i], &nm) && nm) { if (!strcmp(nm, argv[1])) w = kids[i]; XFree(nm); }
            }
            if (kids) XFree(kids);
        }
        XSizeHints h;
        long given = 0;
        if (w && XGetWMNormalHints(d, w, &h, &given)) {
            got_w = h.min_width; got_h = h.min_height; flags = h.flags;
            if ((flags & PMinSize) && got_w == atol(argv[2]) && got_h == atol(argv[3])) { printf("ok\n"); return 0; }
        }
        usleep(50000);
    }
    printf("%s: minimum is %ld x %ld, not %s x %s\n", argv[1], got_w, got_h, argv[2], argv[3]);
    return 1;
}
