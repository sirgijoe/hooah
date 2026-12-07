@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0hua.ps1" %*
exit /b %ERRORLEVEL%
