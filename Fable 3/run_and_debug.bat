@echo off
rem ============================================================
rem  Crash-hunt helper used by the debug-fable3 loop.
rem
rem  run_debug.bat has to be the thing that builds and spawns the
rem  game, but its own `start` + 15 s wait leaves a window in which a
rem  separately-launched cdb can pick a stale pid (the game can be
rem  gone by the time DebugActiveProcess runs -> "Win32 error 0n87").
rem
rem  This script therefore:
rem    1. calls run_debug.bat (build + launch, unchanged entry point)
rem    2. waits for Fable3.exe to actually appear
rem    3. attaches x86 cdb to that exact pid, feeding it CDB_CMDS
rem       and logging to CDB_LOG
rem
rem  Usage:  run_and_debug.bat [cmdsFile] [logFile]
rem          (defaults: cdb_cmds2.txt / cdb_session.log, next to this
rem           script -- i.e. in the Fable 3 folder)
rem ============================================================
rem EnableDelayedExpansion: the pid is discovered inside a `for` block and
rem consumed with !PID! below.
setlocal EnableExtensions EnableDelayedExpansion
pushd "%~dp0" || exit /b 1

set "CMDS=%~1"
if "%CMDS%"=="" set "CMDS=cdb_cmds2.txt"
set "LOG=%~2"
if "%LOG%"=="" set "LOG=cdb_session.log"

set "CDB=C:\Program Files (x86)\Windows Kits\10\Debuggers\x86\cdb.exe"
set "SYMPATH=%~dp0Debug\Win32"

rem ---- keep the long debugger-wait budget for this loop ----
rem run_debug.bat / main.cpp default Fable3.exe's startup debugger wait to 10 s,
rem which is right for a play launch but too short here: this script needs the
rem game parked at the top of WinMain while it discovers the pid and attaches
rem cdb, otherwise the game is already running (and may already have crashed)
rem by the time the debugger gets there.  Inherited through the launcher chain.
if not defined FABLE3_WAIT_DEBUGGER_MS set FABLE3_WAIT_DEBUGGER_MS=60000

call run_debug.bat
if errorlevel 1 (
    echo BUILD FAILED - not attaching.
    popd
    exit /b 1
)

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