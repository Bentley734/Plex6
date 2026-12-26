@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0TV-Setup.ps1" -Action Install
set "rc=%errorlevel%"
echo.
pause
exit /b %rc%
