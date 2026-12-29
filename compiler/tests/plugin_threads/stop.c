/* stop.c (Windows): starts a program in its own process group, waits for its line "open", sends Ctrl-Break and says how it ended */
#include <windows.h>
#include <stdio.h>
#include <string.h>
int main(int argc, char** argv) {
    char cmd[1024], buf[2048];
    DWORD got, n = 0, code = 0;
    HANDLE rd, wr;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    STARTUPINFOA si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (argc < 3 || !CreatePipe(&rd, &wr, &sa, 0)) return 2;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    snprintf(cmd, sizeof cmd, "\"%s\" %s", argv[1], argv[2]);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NEW_PROCESS_GROUP, NULL, NULL, &si, &pi)) return 2;
    CloseHandle(wr);
    buf[0] = 0;
    while (!strstr(buf, "open") && ReadFile(rd, buf + n, sizeof buf - 1 - n, &got, NULL) && got) { n += got; buf[n] = 0; }
    Sleep(200);
    ULONGLONG t0 = GetTickCount64();
    GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pi.dwProcessId);
    if (WaitForSingleObject(pi.hProcess, 10000) != WAIT_OBJECT_0) { TerminateProcess(pi.hProcess, 1); printf("still running\n"); }
    int ms = (int)(GetTickCount64() - t0);
    while (n < sizeof buf - 1 && ReadFile(rd, buf + n, sizeof buf - 1 - n, &got, NULL) && got) n += got;
    buf[n] = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    printf("%s\nended %lX %s\n", buf, code, ms < 1500 ? "soon" : ms < 4000 ? "late" : "never");
    return 0;
}
