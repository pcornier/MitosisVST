@echo off
setlocal
set "PS1=%~dp0build-win-msvc.ps1"
powershell -NoProfile -ExecutionPolicy Bypass -File "%PS1%"
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%
