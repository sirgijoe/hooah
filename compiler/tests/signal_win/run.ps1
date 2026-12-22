$ErrorActionPreference = "Continue"
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
Set-Location -LiteralPath $root

New-Item -ItemType Directory -Force -Path build\signal_win | Out-Null
$exe = Join-Path $root "build\signal_win\sig_child.exe"
$b = @(& .\hua.cmd build compiler\tests\signal_win\sig_child.hua -o $exe 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0) {
    Write-Output "FAIL signal_win: build failed"
    $b | ForEach-Object { Write-Output $_ }
    exit 1
}

# Small C helper to launch sig_child.exe in CREATE_NEW_PROCESS_GROUP and send CTRL_BREAK_EVENT
$helperC = Join-Path $root "build\signal_win\send_break.c"
$helperExe = Join-Path $root "build\signal_win\send_break.exe"
@'
#include <windows.h>
#include <stdio.h>
int main(int argc, char** argv) {
    if (argc < 4) return 2;
    const char* exe = argv[1];
    const char* mode = argv[2];
    const char* ready = argv[3];
    DeleteFileA(ready);
    char cmd[2048];
    snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\"", exe, mode, ready);
    STARTUPINFOA si; PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si); si.cb = sizeof si;
    ZeroMemory(&pi, sizeof pi);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_PROCESS_GROUP, NULL, NULL, &si, &pi)) {
        printf("CreateProcess failed %lu\n", GetLastError());
        return 1;
    }
    for (int i = 0; i < 100; i++) {
        if (GetFileAttributesA(ready) != INVALID_FILE_ATTRIBUTES) break;
        Sleep(50);
    }
    Sleep(100);
    if (!GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pi.dwProcessId)) {
        printf("GenerateConsoleCtrlEvent failed %lu\n", GetLastError());
        TerminateProcess(pi.hProcess, 1);
        return 1;
    }
    if (strcmp(mode, "clean") == 0) {
        DWORD w = WaitForSingleObject(pi.hProcess, 5000);
        if (w != WAIT_OBJECT_0) { printf("FAIL clean did not exit\n"); TerminateProcess(pi.hProcess, 1); return 1; }
        DWORD code = 99; GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        if (code != 0) { printf("FAIL clean exit code %lu\n", code); return 1; }
        printf("OK clean\n");
        return 0;
    } else {
        DWORD w1 = WaitForSingleObject(pi.hProcess, 400);
        if (w1 == WAIT_OBJECT_0) { printf("FAIL first signal killed stuck child\n"); return 1; }
        GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pi.dwProcessId);
        DWORD w2 = WaitForSingleObject(pi.hProcess, 5000);
        if (w2 != WAIT_OBJECT_0) { printf("FAIL second signal did not kill stuck child\n"); TerminateProcess(pi.hProcess, 1); return 1; }
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
        printf("OK stuck\n");
        return 0;
    }
}
'@ | Set-Content -LiteralPath $helperC

# Compile send_break.c using cl (or zig cc if cl isn't on PATH)
if (Get-Command cl -ErrorAction SilentlyContinue) {
    & cl /nologo /Fe:$helperExe $helperC 2>&1 | Out-Null
} else {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $vc = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    $bat = Join-Path $vc "VC\Auxiliary\Build\vcvars64.bat"
    cmd /c "call `"$bat`" >nul && cl /nologo /Fe:`"$helperExe`" `"$helperC`"" 2>&1 | Out-Null
}
if (-not (Test-Path -LiteralPath $helperExe)) {
    Write-Output "FAIL signal_win: could not build send_break.exe"
    exit 1
}

$ready1 = Join-Path $root "build\signal_win\ready1.txt"
$r1 = @(& $helperExe $exe clean $ready1 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($r1 -contains "OK clean")) {
    Write-Output "FAIL signal_win clean (exit $LASTEXITCODE)"
    $r1 | ForEach-Object { Write-Output $_ }
    exit 1
}

$ready2 = Join-Path $root "build\signal_win\ready2.txt"
$r2 = @(& $helperExe $exe stuck $ready2 2>&1 | ForEach-Object { "$_" })
if ($LASTEXITCODE -ne 0 -or -not ($r2 -contains "OK stuck")) {
    Write-Output "FAIL signal_win stuck (exit $LASTEXITCODE)"
    $r2 | ForEach-Object { Write-Output $_ }
    exit 1
}

Write-Output "PASS signal_win"
exit 0
