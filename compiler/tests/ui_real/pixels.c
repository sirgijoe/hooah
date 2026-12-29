/* Reads the window "hua pixels" back and compares it with the picture in a file (rows of rrggbb), then closes it. usage: pixels <file> */
#include <stdio.h>
#include <string.h>
#define PW 320
#define PH 200
static unsigned want[PH][PW], got[PH][PW];
#ifdef _WIN32
#include <windows.h>
static HWND w;
static int find(void) { w = FindWindowW(NULL, L"hua pixels"); return w && IsWindowVisible(w); }
static void nap(void) { Sleep(50); }
static int grab(void) {
    HDC wdc = GetDC(w), mem = CreateCompatibleDC(wdc);
    BITMAPINFO bi = { { sizeof(BITMAPINFOHEADER), PW, -PH, 1, 32, BI_RGB } };
    void* bits = NULL;
    HBITMAP bm = CreateDIBSection(wdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    HGDIOBJ old = SelectObject(mem, bm);
    int ok = PrintWindow(w, mem, 1 | 2);     /* the client area, as it is on the screen */
    GdiFlush();
    if (ok) memcpy(got, bits, sizeof got);
    SelectObject(mem, old); DeleteObject(bm); DeleteDC(mem); ReleaseDC(w, wdc);
    return ok;
}
static void shut(void) { PostMessageW(w, WM_CLOSE, 0, 0); }
#else
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <unistd.h>
static Display* d;
static Window w;
static int find(void) {
    Window r, p, *kids;
    unsigned n;
    if (!d && !(d = XOpenDisplay(NULL))) return 0;
    if (!XQueryTree(d, DefaultRootWindow(d), &r, &p, &kids, &n)) return 0;
    for (unsigned i = 0; i < n; i++) {
        char* nm = NULL;
        if (XFetchName(d, kids[i], &nm) && nm && !strcmp(nm, "hua pixels")) w = kids[i];
    }
    return w != 0;
}
static void nap(void) { usleep(50000); }
static int grab(void) {
    XWindowAttributes a;
    if (!XGetWindowAttributes(d, w, &a) || a.map_state != IsViewable) return 0;
    XImage* im = XGetImage(d, w, 0, 0, PW, PH, AllPlanes, ZPixmap);
    if (!im) return 0;
    for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) got[y][x] = (unsigned)XGetPixel(im, x, y);
    XDestroyImage(im);
    return 1;
}
static void shut(void) {
    XEvent e;
    memset(&e, 0, sizeof e);
    e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.format = 32;
    e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
    e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSendEvent(d, w, False, 0, &e);
    XSync(d, False);
}
#endif
int main(int argc, char** argv) {
    FILE* f = argc > 1 ? fopen(argv[1], "r") : NULL;
    int bad = PW * PH, t;
    if (!f) return 2;
    for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) if (fscanf(f, "%x", &want[y][x]) != 1) { printf("FAIL pixels: short picture file\n"); return 2; }
    fclose(f);
    for (t = 0; t < 200 && !find(); t++) nap();
    if (t == 200) { printf("FAIL pixels: no window\n"); return 1; }
    for (t = 0; t < 60 && bad; t++) {
        nap();
        if (!grab()) continue;
        bad = 0;
        for (int y = 0; y < PH; y++) for (int x = 0; x < PW; x++) if ((got[y][x] & 0xFFFFFF) != want[y][x]) bad++;
    }
    for (int y = 0, k = 0; y < PH && bad; y++) for (int x = 0; x < PW && k < 6; x++)
        if ((got[y][x] & 0xFFFFFF) != want[y][x]) { printf("     %d,%d is %06x, not %06x\n", x, y, got[y][x] & 0xFFFFFF, want[y][x]); k++; }
    shut();
    if (bad) printf("FAIL pixels: %d of %d differ\n", bad, PW * PH); else printf("ok   pixels: all %d are the same\n", PW * PH);
    return bad != 0;
}
