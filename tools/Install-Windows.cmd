@echo off
setlocal
powershell.exe -NoProfile -File "%~dp0Install-Windows.ps1"
set "result=%ERRORLEVEL%"
echo.
pause
exit /b %result%
