#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>

static int eq_rgb(COLORREF c, int r, int g, int b) {
    return GetRValue(c) == r && GetGValue(c) == g && GetBValue(c) == b;
}

int main(void) {
    USEROBJECTFLAGS uoif;
    DWORD need = 0;
    HWINSTA ws = GetProcessWindowStation();
    if (!ws || !GetUserObjectInformationA(ws, UOI_FLAGS, &uoif, sizeof(uoif), &need) || !(uoif.dwFlags & WSF_VISIBLE)) {
        printf("SKIP ui_real: no interactive desktop session\n");
        return 0;
    }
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
        HDC hdc = GetDC(hwnd);
        if (hdc) {
            p00 = GetPixel(hdc, 20, 20);
            p10 = GetPixel(hdc, 21, 20);
            p01 = GetPixel(hdc, 20, 21);
            p11 = GetPixel(hdc, 21, 21);
            p_short = GetPixel(hdc, 30, 20);
            ReleaseDC(hwnd, hdc);
            if (p00 != CLR_INVALID && eq_rgb(p00, 255, 0, 0)) break;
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
