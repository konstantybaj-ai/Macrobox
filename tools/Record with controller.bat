@echo off
REM ===================================================================
REM  Double-click this to record with a real controller.
REM
REM  Why it is needed: browsers only allow the Gamepad API on a secure
REM  page. The board serves plain http://192.168.4.1, so an Xbox pad is
REM  invisible there. localhost counts as secure, so we serve the same
REM  editor from this PC instead.
REM
REM  Before you start:
REM    1. connect this PC to the wifi "SwitchRemote"  (pass switch1234)
REM    2. plug in or pair your controller
REM    3. double-click this file
REM    4. press a button on the controller so the browser notices it
REM ===================================================================
setlocal

cd /d "%~dp0\.."

set "PY="
for %%P in (
  "%LOCALAPPDATA%\Programs\Python\Python312\python.exe"
  "%LOCALAPPDATA%\Programs\Python\Python311\python.exe"
) do if exist %%P set "PY=%%~P"

if not defined PY (
  where py >nul 2>nul && set "PY=py"
)
if not defined PY (
  where python >nul 2>nul && set "PY=python"
)

if not defined PY (
  echo.
  echo   Python was not found.
  echo   Install it from https://www.python.org/downloads/ and try again.
  echo.
  pause
  exit /b 1
)

echo.
echo   Starting the editor on http://localhost:8000
echo   Close this window when you are done.
echo.

"%PY%" "tools\serve.py" %*

pause
