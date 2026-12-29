/* Presses k in the window "hooah-events", or closes it, from outside: for live_ui.hua. usage: send key|close   Exit 1 when there is no such window.
   Windows only: drag <ms> holds the window in the system's own move loop (what a hand on the title bar starts) and moves it about;
   exit 3 when it was not in that loop all the time. flood <ms> sends sizes, pointer moves and 2000 numbered characters. */
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
int main(int argc, char** argv) {
    HWND w = NULL;
    for (int i = 0; i < 200 && !w; i++) { w = FindWindowW(NULL, L"hooah-events"); if (!w) Sleep(25); }
    if (!w || argc < 2) return 1;
    if (!strcmp(argv[1], "close")) return !PostMessageW(w, WM_CLOSE, 0, 0);
    int ms = argc > 2 ? atoi(argv[2]) : 1000;
    DWORD t0 = GetTickCount(), tid = GetWindowThreadProcessId(w, NULL);
    RECT r;
    GetWindowRect(w, &r);
    if (!strcmp(argv[1], "drag")) {
        int in = 0, out = 0;
        PostMessageW(w, WM_SYSCOMMAND, 0xF010 /* SC_MOVE */, 0);
        Sleep(200);
        for (int i = 0; GetTickCount() - t0 < (DWORD)ms; i++) {
            GUITHREADINFO gi;
            memset(&gi, 0, sizeof gi);
            gi.cbSize = sizeof gi;
            if (GetGUIThreadInfo(tid, &gi) && (gi.flags & GUI_INMOVESIZE)) in++; else out++;
            SetWindowPos(w, NULL, r.left + i % 100, r.top + i % 60, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
            Sleep(16);
        }
        PostMessageW(w, WM_KEYDOWN, VK_ESCAPE, 1);
        PostMessageW(w, WM_KEYUP, VK_ESCAPE, (LPARAM)0xC0000001u);
        return in > 0 && out == 0 ? 0 : 3;
    }
    if (!strcmp(argv[1], "flood")) {
        for (int i = 0; i < 2000; i++) {
            PostMessageW(w, WM_MOUSEMOVE, 0, MAKELPARAM(i % 180, i % 100));
            while (!PostMessageW(w, WM_CHAR, 0x4E00 + i, 1)) Sleep(1);
            if (i % 5 == 0) SetWindowPos(w, NULL, 0, 0, 260 + i % 400, 200 + i % 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (i % 8 == 0) Sleep((DWORD)(ms / 250));
        }
        return 0;
    }
    PostMessageW(w, WM_KEYDOWN, 'K', 1 | (0x25 << 16));
    return !PostMessageW(w, WM_KEYUP, 'K', (LPARAM)(1 | (0x25 << 16) | 0xC0000000u));
}
#else
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <unistd.h>
int main(int argc, char** argv) {
    Display* d = XOpenDisplay(NULL);
    Window root, r, p, *kids, w = 0;
    unsigned n;
    if (!d || argc < 2) return 1;
    root = DefaultRootWindow(d);
    for (int t = 0; t < 200 && !w; t++) {
        if (XQueryTree(d, root, &r, &p, &kids, &n)) {
            for (unsigned i = 0; i < n; i++) {
                char* nm = NULL;
                if (XFetchName(d, kids[i], &nm) && nm) { if (!strcmp(nm, "hooah-events")) w = kids[i]; XFree(nm); }
            }
            if (kids) XFree(kids);
        }
        if (!w) usleep(25000);
    }
    if (!w) return 1;
    XEvent e;
    memset(&e, 0, sizeof e);
    if (!strcmp(argv[1], "close")) {
        e.xclient.type = ClientMessage; e.xclient.window = w; e.xclient.format = 32;
        e.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
        e.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
    } else {
        e.xkey.type = KeyPress; e.xkey.display = d; e.xkey.window = w; e.xkey.root = root; e.xkey.same_screen = True;
        e.xkey.keycode = XKeysymToKeycode(d, XK_k);
        XSendEvent(d, w, False, 0, &e);
        e.xkey.type = KeyRelease;
    }
    XSendEvent(d, w, False, 0, &e);
    XSync(d, False);
    return 0;
}
#endif
