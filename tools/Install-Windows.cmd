@echo off
setlocal
cd /d "%~dp0"
py -3 install.py --package "%~dp0."
if errorlevel 1 (
  echo.
  echo Installation failed. Python 3.9+ is required. See the error above.
  pause
  exit /b 1
)
echo.
pause
