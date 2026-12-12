@echo off
rem Builds bin\hua.exe on Windows from the committed C seed (compiler\bootstrap\hua.c) plus the C runtime.
rem Needs MSVC (Visual Studio or Build Tools with the C++ workload). Run it from any prompt: it uses an
rem already-set developer shell if cl.exe is on PATH, otherwise finds Visual Studio with vswhere.
rem No PowerShell, so no execution-policy setting is involved.
rem After this, compiler\rebuild.cmd checks that the compiler reproduces its own output.
setlocal
set "ROOT=%~dp0"
if "%ROOT:~-1%"=="\" set "ROOT=%ROOT:~0,-1%"
set "RT=%ROOT%\compiler\runtime"
set "SEED=%ROOT%\compiler\bootstrap\hua.c"
set "OUT=%ROOT%\build\bootstrap"

if not exist "%SEED%" goto :no_seed
where cl >nul 2>nul
if not errorlevel 1 goto :have_cl

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto :no_seed
echo bootstrap: missing compiler\bootstrap\hua.c >&2
exit /b 1

:no_msvc
set "VSDIR="
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR goto :no_seed
echo bootstrap: missing compiler\bootstrap\hua.c >&2
exit /b 1

:no_msvc
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" goto :no_seed
echo bootstrap: missing compiler\bootstrap\hua.c >&2
exit /b 1

:no_msvc
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 goto :no_seed
echo bootstrap: missing compiler\bootstrap\hua.c >&2
exit /b 1

:no_msvc
where cl >nul 2>nul
if errorlevel 1 goto :no_seed
echo bootstrap: missing compiler\bootstrap\hua.c >&2
exit /b 1

:no_msvc

:have_cl
if not exist "%OUT%" mkdir "%OUT%"
if not exist "%ROOT%\bin" mkdir "%ROOT%\bin"
echo Building bin\hua.exe from the C seed...
cl /nologo /W3 /O2 /std:c11 /I "%RT%" "%SEED%" "%RT%\hua_rt.c" /Fe:"%OUT%\hua_seed.exe" /Fo:"%OUT%\\" /link /STACK:268435456
if errorlevel 1 exit /b 1
copy /y "%OUT%\hua_seed.exe" "%ROOT%\bin\hua.exe" >nul
if errorlevel 1 exit /b 1
echo Installed bin\hua.exe
echo Next: compiler\rebuild.cmd checks that the compiler reproduces its own output.
exit /b 0

:no_seed
echo bootstrap: missing compiler\bootstrap\hua.c >&2
exit /b 1

:no_msvc
echo bootstrap: MSVC not found. Install Visual Studio Build Tools with the "Desktop development with C++" workload, >&2
echo or open "x64 Native Tools Command Prompt for VS" and run bootstrap.cmd again. >&2
exit /b 1
