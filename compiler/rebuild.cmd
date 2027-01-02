@echo off
rem Windows entry point for the self-hosting check. Needs bin\hua.exe: if it is missing, run bootstrap.cmd first.
rem Pass -Install to replace bin\hua.exe with the freshly built compiler.
setlocal
set "ROOT=%~dp0.."
if not exist "%ROOT%\bin\hua.exe" (
  echo bin\hua.exe is missing. Building it from the C seed with bootstrap.cmd first... >&2
  call "%ROOT%\bootstrap.cmd" || exit /b 1
)
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0rebuild.ps1" %*
exit /b %ERRORLEVEL%
