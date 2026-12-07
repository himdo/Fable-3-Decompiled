@echo off
rem ============================================================
rem  0) If a Fable3.exe instance is already running, close it
rem  1) Run the debug build (build_vs2008_debug.bat)
rem  2) Launch Debug\Win32\FableLauncher.exe once the build finishes
rem     (F3Secu.exe detects being run from a script, so the launcher is
rem     used instead to start the game)
rem  3) Wait 15 seconds, then end the script
rem ============================================================
setlocal EnableExtensions
pushd "%~dp0" || exit /b 1

rem ---- close any already-running instance of the game first ----
rem (a stale Fable3.exe can lock the Debug\Win32 outputs during the build)
echo === Checking for a running Fable3.exe ===
tasklist /fi "imagename eq Fable3.exe" /nh 2>nul | findstr /i "Fable3.exe" >nul
if not errorlevel 1 (
    echo Fable3.exe is running - closing it...
    taskkill /f /im Fable3.exe >nul 2>nul
)

echo === BUILD: build_vs2008_debug.bat ===
call build_vs2008_debug.bat
if errorlevel 1 (
    echo BUILD FAILED - aborting.
    popd
    exit /b 1
)

echo.
echo === RUN: Debug\Win32\FableLauncher.exe ===
rem FableLauncher launches "F3Secu.exe" by relative name via CreateProcess,
rem so the working directory MUST be Debug\Win32 or the launch fails.
pushd "%~dp0Debug\Win32" || exit /b 1
start "" "FableLauncher.exe"
popd

echo.
echo === Waiting 15 seconds... ===
rem 15 s wait. `timeout` fails when stdin is redirected, so fall back to
rem ping (16 pings = ~15 s) which always works.
timeout /t 15 /nobreak >nul 2>nul
if errorlevel 1 ping -n 16 -w 1000 127.0.0.1 >nul

popd
exit /b 0