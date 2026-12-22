#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

#ifndef PW_CLIENTONLY
#define PW_CLIENTONLY 0x00000001
#endif
#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

static int eq_rgb(COLORREF c, int r, int g, int b) {
    return GetRValue(c) == r && GetGValue(c) == g && GetBValue(c) == b;
}

int main(void) {
    HWND hwnd = NULL;
    for (int i = 0; i < 100; i++) {
        hwnd = FindWindowA(NULL, "hua win draw_image test");
        if (hwnd && IsWindowVisible(hwnd)) break;
        Sleep(50);
    }
    if (!hwnd) {
        fprintf(stderr, "FAIL win_draw_image: window did not appear\n");
        return 1;
    }

    COLORREF p00 = CLR_INVALID, p10 = CLR_INVALID, p01 = CLR_INVALID, p11 = CLR_INVALID, p_short = CLR_INVALID;
    for (int i = 0; i < 40; i++) {
        RECT rc = {0};
        if (GetClientRect(hwnd, &rc) && rc.right > 30 && rc.bottom > 21) {
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;
            HDC wdc = GetDC(hwnd);
            if (wdc) {
                HDC mem = CreateCompatibleDC(wdc);
                HBITMAP bmp = mem ? CreateCompatibleBitmap(wdc, w, h) : NULL;
                if (mem && bmp) {
                    HGDIOBJ old = SelectObject(mem, bmp);
                    if (!PrintWindow(hwnd, mem, PW_CLIENTONLY | PW_RENDERFULLCONTENT)) {
                        SendMessageA(hwnd, WM_PRINTCLIENT, (WPARAM)mem, PRF_CLIENT | PRF_ERASEBKGND);
                    }
                    p00 = GetPixel(mem, 20, 20);
                    p10 = GetPixel(mem, 21, 20);
                    p01 = GetPixel(mem, 20, 21);
                    p11 = GetPixel(mem, 21, 21);
                    p_short = GetPixel(mem, 30, 20);
                    SelectObject(mem, old);
                }
                if (bmp) DeleteObject(bmp);
                if (mem) DeleteDC(mem);
                ReleaseDC(hwnd, wdc);
                if (p00 != CLR_INVALID && eq_rgb(p00, 255, 0, 0)) break;
            }
        }
        Sleep(50);
    }

    PostMessageA(hwnd, WM_CLOSE, 0, 0);

    int ok = 1;
    if (!eq_rgb(p00, 255, 0, 0)) {
        fprintf(stderr, "FAIL (20,20): got (%d,%d,%d), expected (255,0,0)\n", GetRValue(p00), GetGValue(p00), GetBValue(p00));
        ok = 0;
    }
    if (!eq_rgb(p10, 0, 0, 255)) {
        fprintf(stderr, "FAIL (21,20): got (%d,%d,%d), expected (0,0,255)\n", GetRValue(p10), GetGValue(p10), GetBValue(p10));
        ok = 0;
    }
    if (!eq_rgb(p01, 16, 32, 48)) {
        fprintf(stderr, "FAIL (20,21): got (%d,%d,%d), expected (16,32,48)\n", GetRValue(p01), GetGValue(p01), GetBValue(p01));
        ok = 0;
    }
    if (!eq_rgb(p11, 136, 144, 152)) {
        fprintf(stderr, "FAIL (21,21): got (%d,%d,%d), expected (136,144,152)\n", GetRValue(p11), GetGValue(p11), GetBValue(p11));
        ok = 0;
    }
    if (!eq_rgb(p_short, 16, 32, 48)) {
        fprintf(stderr, "FAIL (30,20): got (%d,%d,%d), expected (16,32,48)\n", GetRValue(p_short), GetGValue(p_short), GetBValue(p_short));
        ok = 0;
    }
    if (!ok) return 1;
    printf("PASS win_draw_image\n");
    return 0;
}
