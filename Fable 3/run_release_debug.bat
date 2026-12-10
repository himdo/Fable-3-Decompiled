@echo off
rem ============================================================
rem  Same as run_and_debug.bat but for the RELEASE build:
rem  builds via build_vs2008.bat (Release\Win32), launches
rem  Release\Win32\FableLauncher.exe, then attaches x86 cdb to
rem  the Fable3.exe it spawns.
rem
rem  Usage:  run_release_debug.bat [cmdsFile] [logFile]
rem ============================================================
setlocal EnableExtensions EnableDelayedExpansion
pushd "%~dp0" || exit /b 1

set "CMDS=%~1"
if "%CMDS%"=="" set "CMDS=cdb_cmds65.txt"
set "LOG=%~2"
if "%LOG%"=="" set "LOG=cdb_session66.log"

set "CDB=C:\Program Files (x86)\Windows Kits\10\Debuggers\x86\cdb.exe"
set "SYMPATH=%~dp0Release\Win32"

call build_vs2008.bat
if errorlevel 1 (
    echo BUILD FAILED - not attaching.
    popd
    exit /b 1
)

pushd "%~dp0Release\Win32" || exit /b 1
start "" "FableLauncher.exe"
popd

rem ---- wait (up to ~40 s) for Fable3.exe to show up ----
set "PID="
for /l %%i in (1,1,40) do (
    if not defined PID (
        for /f "tokens=2" %%p in ('tasklist /fi "imagename eq Fable3.exe" /nh 2^>nul ^| findstr /i "Fable3.exe"') do set "PID=%%p"
        if not defined PID ping -n 2 -w 1000 127.0.0.1 >nul
    )
)

if not defined PID (
    echo NO Fable3.exe PROCESS - the game never came up.
    popd
    exit /b 1
)

echo === Attaching cdb to Fable3.exe pid !PID! ===
"%CDB%" -p !PID! -y "%SYMPATH%" -logo "%LOG%" < "%CMDS%"

popd
exit /b 0