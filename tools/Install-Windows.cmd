@echo off
setlocal
cd /d "%~dp0"
if exist "%~dp0Install-IntelOIDN.exe" (
  "%~dp0Install-IntelOIDN.exe" --package "%~dp0."
) else (
  py -3 install.py --package "%~dp0."
)
if errorlevel 1 (
  echo.
  echo Installation failed. See the error above. Source-only packages require Python 3.9+.
  pause
  exit /b 1
)
echo.
pause
