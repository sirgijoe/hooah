/* win_keys.c: the keyboard messages of the real Windows window against the key table of docs/FM.md (chunk ui). It takes in the
   runtime itself, opens a window that never takes the focus, and posts messages to that window only: no input is sent to
   the desktop. The modifier keys come from the window thread's own key state (SetKeyboardState), so that is
   set there; the messages of a step wait here until the step is taken, then that thread gets them all at once.
   usage: win_keys [layouts]     layouts also loads the German, Polish and Russian keyboards for this run (used in CI;
   it changes the user's keyboard list while it runs). Built and run by run.ps1. Prints "ok   win_keys" or FAIL lines. */
#include "hua_rt.c"

static int bad = 0;
static HWND mainw, wnd;
static BYTE st[256];

static LRESULT CALLBACK no_activate(int code, WPARAM wp, LPARAM lp) { return code == HCBT_ACTIVATE || code == HCBT_SETFOCUS ? 1 : CallNextHookEx(NULL, code, wp, lp); }
static BOOL CALLBACK find(HWND h, LPARAM cls) { char n[64]; GetClassNameA(h, n, sizeof(n)); if (!strcmp(n, (const char*)cls)) { wnd = h; return FALSE; } return TRUE; }
static HWND window(const char* cls) { wnd = NULL; EnumThreadWindows(g_px_tid, find, (LPARAM)cls); return wnd; }

/* ---- work on the window thread */
static struct { HWND h; UINT m; WPARAM w; LPARAM l; } q[64];
static int qn = 0;
static void post(HWND h, UINT m, WPARAM w, LPARAM l) { if (qn < 64) { q[qn].h = h; q[qn].m = m; q[qn].w = w; q[qn].l = l; qn++; } }
static LRESULT done(void* ev) { SetEvent((HANDLE)ev); return 0; }
static LRESULT send_all(void* ev) {
    for (int i = 0; i < qn; i++) PostMessageW(q[i].h, q[i].m, q[i].w, q[i].l);
    qn = 0;
    PostMessageW(g_px_helper, WM_HUA_CALL, (WPARAM)done, (LPARAM)ev);       /* comes after them */
    return 0;
}
static void flush_posts(void) {
    static HANDLE ev = NULL;
    if (!ev) ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    win_call(send_all, ev);
    if (WaitForSingleObject(ev, 20000) != WAIT_OBJECT_0) { printf("FAIL the window thread does not answer\n"); bad = 1; }
}
static LRESULT set_keys(void* p) { return SetKeyboardState((BYTE*)p); }
static LRESULT set_layout(void* k) { return ActivateKeyboardLayout((HKL)k, 0) != NULL; }

/* every waiting event as "<event>/<mods>", separated by blanks (a typed blank shows as _) */
static void take(char* out, size_t cap) {
    out[0] = 0;
    flush_posts();
    for (;;) {
        HuaVal v = hua_ui_step(0);
        const char* e = v.tag == HUA_TEXT && v.as.t ? v.as.t : "";
        if (!*e) return;
        if (strncmp(e, "key", 3) && strncmp(e, "text:", 5) && strncmp(e, "paste:", 6) && e[0] != 'w' && strcmp(e, "quit")) continue;
        size_t n = strlen(out);
        snprintf(out + n, cap - n, "%s%s/%d", n ? " " : "", !strcmp(e, "text: ") ? "text:_" : e, (int)hua_ui_mods());
        if (!strcmp(e, "quit")) return;
    }
}
static void want(const char* what, const char* w) {
    char g[1024];
    take(g, sizeof(g));
    if (strcmp(g, w)) { printf("FAIL %s: got  %s\n     want %s\n", what, g, w); bad = 1; }
}
static void hold(int vk, int down) { st[vk] = down ? 0x80 : 0; win_call(set_keys, st); }
static LPARAM lparam(int vk, int up) {
    UINT sc = MapVirtualKeyW((UINT)vk, 0);
    int ext = (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE;
    return (LPARAM)(1u | (sc << 16) | (ext ? 1u << 24 : 0) | ((st[VK_MENU] & 0x80) ? 1u << 29 : 0) | (up ? 3u << 30 : 0));
}
static HWND to;
static void down(int vk) {
    int sys = vk == VK_F10 || ((st[VK_MENU] & 0x80) && !(st[VK_CONTROL] & 0x80)) || vk == VK_MENU;
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) hold(vk, 1);
    post(to, sys ? WM_SYSKEYDOWN : WM_KEYDOWN, (WPARAM)vk, lparam(vk, 0));
}
static void up(int vk) {
    int sys = vk == VK_F10 || ((st[VK_MENU] & 0x80) && !(st[VK_CONTROL] & 0x80));
    LPARAM lp = lparam(vk, 1);
    if (vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU) hold(vk, 0);
    post(to, sys ? WM_SYSKEYUP : WM_KEYUP, (WPARAM)vk, lp);
}
/* one key pressed and released */
static void key(int vk, const char* w) { char what[32]; char g[1024]; snprintf(what, sizeof(what), "key 0x%02X", vk); down(vk); take(g, sizeof(g)); up(vk); { char h[512]; take(h, sizeof(h)); size_t n = strlen(g); snprintf(g + n, sizeof(g) - n, "%s%s", n && h[0] ? " " : "", h); } if (strcmp(g, w)) { printf("FAIL %s: got  %s\n     want %s\n", what, g, w); bad = 1; } }

static void layouts(void) {
    HKL had = GetKeyboardLayout(0), old[64];
    int nold = GetKeyboardLayoutList(64, old);
    static const wchar_t* const names[3] = { L"00000415", L"00000407", L"00000419" };
    for (int i = 0; i < 3; i++) {
        HKL k = LoadKeyboardLayoutW(names[i], KLF_NOTELLSHELL);
        if (!k || !win_call(set_layout, k)) { printf("FAIL the layout %ls did not load\n", names[i]); bad = 1; continue; }
        if (i == 0) {                                     /* Polish: AltGr+a types a-ogonek and is not Ctrl+A */
            hold(VK_CONTROL, 1); hold(VK_LCONTROL, 1); hold(VK_MENU, 1); hold(VK_RMENU, 1);
            key('A', "key:a/0 text:\xc4\x85/0 keyup:a/6");
            key('T', "key:CTRL_ALT_T/6 keyup:t/6");
            hold(VK_CONTROL, 0); hold(VK_LCONTROL, 0); hold(VK_MENU, 0); hold(VK_RMENU, 0);
        } else if (i == 1) {                              /* German: names follow the layout, dead keys and umlauts have none */
            key(VK_OEM_MINUS, "key:-/0 text:-/0 keyup:-/0");
            key(VK_OEM_PLUS, "key:+/0 text:+/0 keyup:+/0");
            key(VK_OEM_3, "text:\xc3\xb6/0");
            key(VK_OEM_5, "");
            key(VK_SPACE, "key:SPACE/0 text:^/0 keyup:SPACE/0");
            key(VK_DECIMAL, "key:,/0 text:,/0 keyup:,/0");
        } else {                                          /* Russian: letters by position */
            key('A', "key:a/0 text:\xd1\x84/0 keyup:a/0");
            key(VK_OEM_COMMA, "text:\xd0\xb1/0");
        }
        win_call(set_layout, had);
        int mine = 1;
        for (int j = 0; j < nold; j++) if (old[j] == k) mine = 0;
        if (mine) UnloadKeyboardLayout(k);
    }
}

int main(int argc, char** argv) {
    if (!win_thread_start()) { printf("FAIL no window thread\n"); return 1; }
    HHOOK hook = SetWindowsHookExW(WH_CBT, no_activate, NULL, g_px_tid);
    if (hua_ui_open(hua_text("hua win_keys"), 200, 100).as.b != true) { printf("FAIL the window did not open\n"); return 1; }
    to = mainw = window("HooahUIClass");
    int us = LOWORD((UINT_PTR)GetKeyboardLayout(0)) == 0x0409;
    char skip[1024];
    take(skip, sizeof(skip));
    win_call(set_keys, st);
    key('A', "key:a/0 text:a/0 keyup:a/0");
    key('5', "key:5/0 text:5/0 keyup:5/0");
    static const struct { int vk; const char* n; } nk[] = { { VK_TAB, "TAB" }, { VK_RETURN, "ENTER" }, { VK_ESCAPE, "ESC" }, { VK_BACK, "BACKSPACE" }, { VK_DELETE, "DELETE" },
        { VK_INSERT, "INSERT" }, { VK_UP, "UP" }, { VK_DOWN, "DOWN" }, { VK_LEFT, "LEFT" }, { VK_RIGHT, "RIGHT" }, { VK_HOME, "HOME" }, { VK_END, "END" }, { VK_PRIOR, "PGUP" }, { VK_NEXT, "PGDN" },
        { VK_F1, "F1" }, { VK_F2, "F2" }, { VK_F3, "F3" }, { VK_F4, "F4" }, { VK_F5, "F5" }, { VK_F6, "F6" }, { VK_F7, "F7" }, { VK_F8, "F8" }, { VK_F9, "F9" }, { VK_F10, "F10" }, { VK_F11, "F11" }, { VK_F12, "F12" } };
    for (size_t i = 0; i < sizeof(nk) / sizeof(nk[0]); i++) { char w[64]; snprintf(w, sizeof(w), "key:%s/0 keyup:%s/0", nk[i].n, nk[i].n); key(nk[i].vk, w); }
    key(VK_SPACE, "key:SPACE/0 text:_/0 keyup:SPACE/0");
    /* never sent: caps lock, the menu key, F13, pad 5 without NumLock */
    key(VK_CAPITAL, ""); key(VK_APPS, ""); key(VK_F13, ""); key(VK_CLEAR, "");
    if (us) {
        static const struct { int vk; char c; } pk[] = { { VK_OEM_MINUS, '-' }, { VK_OEM_PLUS, '=' }, { VK_OEM_4, '[' }, { VK_OEM_6, ']' }, { VK_OEM_5, '\\' }, { VK_OEM_1, ';' }, { VK_OEM_7, '\'' },
            { VK_OEM_COMMA, ',' }, { VK_OEM_PERIOD, '.' }, { VK_OEM_2, '/' }, { VK_OEM_3, '`' } };
        for (size_t i = 0; i < sizeof(pk) / sizeof(pk[0]); i++) { char w[64], c = pk[i].c; snprintf(w, sizeof(w), "key:%c/0 text:%c/0 keyup:%c/0", c, c, c); key(pk[i].vk, w); }
    } else printf("note win_keys: the punctuation row needs the US keyboard, skipped\n");
    /* the number pad */
    key(VK_NUMPAD5, "key:5/0 text:5/0 keyup:5/0");
    key(VK_ADD, "key:+/0 text:+/0 keyup:+/0"); key(VK_SUBTRACT, "key:-/0 text:-/0 keyup:-/0"); key(VK_MULTIPLY, "key:*/0 text:*/0 keyup:*/0"); key(VK_DIVIDE, "key:/" "/0 text:/" "/0 keyup:/" "/0");
    /* Shift */
    down(VK_SHIFT); down(VK_SHIFT); want("Shift goes down once", "key:SHIFT/1");
    key('A', "key:a/1 text:A/1 keyup:a/1");
    key(VK_TAB, "key:SHIFT_TAB/1 keyup:TAB/1"); key(VK_RETURN, "key:SHIFT_ENTER/1 keyup:ENTER/1");
    up(VK_SHIFT); want("Shift up", "keyup:SHIFT/0");
    /* Ctrl */
    down(VK_CONTROL); want("Ctrl", "key:CTRL/2");
    key('S', "key:CTRL_S/2 keyup:s/2"); key('A', "key:CTRL_A/2 keyup:a/2"); key('1', "key:CTRL_1/2 keyup:1/2"); key(VK_SPACE, "key:SPACE/2 keyup:SPACE/2");
    key(VK_LEFT, "key:LEFT/2 keyup:LEFT/2"); key(VK_RETURN, "key:CTRL_ENTER/2 keyup:ENTER/2");
    if (us) { key(VK_OEM_PLUS, "key:CTRL_=/2 keyup:=/2"); key(VK_OEM_4, "key:CTRL_[/2 keyup:[/2"); }
    down('S'); down('S'); want("a held key repeats", "key:CTRL_S/2 key:CTRL_S/2");
    up(VK_CONTROL); up('S'); want("Ctrl released first", "keyup:CTRL/0 keyup:s/0");
    /* Alt: no menu, no beep */
    down(VK_MENU); want("Alt", "key:ALT/4");
    key('F', "key:ALT_F/4 keyup:f/4"); key(VK_RETURN, "key:ENTER/4 keyup:ENTER/4"); key(VK_F10, "key:F10/4 keyup:F10/4");
    down(VK_CONTROL); want("Ctrl after Alt", "key:CTRL/6");
    /* AltGr as Windows shows it: Ctrl+Alt down and a character of the press waiting. The Polish a-ogonek is not Ctrl+A. */
    down('A'); post(to, WM_CHAR, 0x105, lparam('A', 0)); want("AltGr+a types", "key:a/0 text:\xc4\x85/0");
    up('A'); want("AltGr+a up", "keyup:a/6");
    key('T', "key:CTRL_ALT_T/6 keyup:t/6");
    up(VK_CONTROL); want("Ctrl up", "keyup:CTRL/4"); up(VK_MENU); want("Alt up starts no menu", "keyup:ALT/0");
    down(VK_MENU); want("Alt alone", "key:ALT/4"); up(VK_MENU); key('B', "keyup:ALT/0 key:b/0 text:b/0 keyup:b/0");
    /* a character with no key of its own (input methods, Alt+0233), one of them outside the first 65536 */
    post(to, WM_CHAR, 0xE9, 1); post(to, WM_CHAR, 0xD83D, 1); post(to, WM_CHAR, 0xDE00, 1); want("typed without a key", "text:\xc3\xa9/0 text:\xf0\x9f\x98\x80/0");
    /* the keyboard goes away with keys held */
    down(VK_SHIFT); down('W'); want("two held", "key:SHIFT/1 key:w/1 text:W/1");
    SendMessageW(to, WM_KILLFOCUS, 0, 0); hold(VK_SHIFT, 0); want("focus lost", "keyup:w/1 keyup:SHIFT/0");
    up('W'); want("no second keyup", "");
    /* a second window: the same, with text and paste */
    int id = (int)hua_ui_win_open(hua_text("hua win_keys 2"), 120, 60).as.i;
    to = window("HooahUIClass2");
    if (id != 1 || !to) { printf("FAIL the second window did not open\n"); bad = 1; }
    else {
        key('A', "w1:key:a/0 w1:text:a/0 w1:keyup:a/0");
        down(VK_CONTROL); key('S', "w1:key:CTRL/2 w1:key:CTRL_S/2 w1:keyup:s/2"); up(VK_CONTROL); want("w1 Ctrl up", "w1:keyup:CTRL/0");
        down('A'); want("held in w1", "w1:key:a/0 w1:text:a/0");
        post(to, WM_CLOSE, 0, 0); want("w1 closes", "w1:keyup:a/0 w1:close/0");
    }
    to = mainw;
    if (argc > 1 && !strcmp(argv[1], "layouts")) layouts();
    /* Ctrl+V: the clipboard is only read; whether it holds text is the user's business, so just the key is checked */
    down(VK_CONTROL); down('V');
    { char g[1024]; take(g, sizeof(g)); const char* w = "key:CTRL/2 key:CTRL_V/2"; if (strncmp(g, w, strlen(w)) || (g[strlen(w)] && strncmp(g + strlen(w), " paste:", 7))) { printf("FAIL Ctrl+V does not start with %s\n", w); bad = 1; } }
    up('V'); up(VK_CONTROL); { char g[1024]; take(g, sizeof(g)); }
    /* Alt+F4 belongs to Windows: no key:F4. Windows closes the active window only, and this one never is, so the close is posted. */
    down(VK_MENU); down(VK_F4); want("Alt+F4", "key:ALT/4");
    post(to, WM_CLOSE, 0, 0); want("closed with Alt held", "keyup:ALT/0 quit/4");
    UnhookWindowsHookEx(hook);
    if (!bad) printf("ok   win_keys\n");
    return bad;
}
