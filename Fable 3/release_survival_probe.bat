@echo off
rem Post-fix probe: launch the release chain with NO debugger, poll every ~2 s,
rem append the timeline to probe_timeline.log.  Stops 30 s after Fable3 first
rem disappears (or after 5 minutes if it never dies).
setlocal EnableExtensions EnableDelayedExpansion
pushd "%~dp0Release\Win32" || exit /b 1

set "LOG=%~dp0probe_timeline.log"
echo ==== probe start %date% %time% ==== >> "%LOG%"

taskkill /f /im Fable3.exe >nul 2>nul
taskkill /f /im F3Secu.exe >nul 2>nul
taskkill /f /im FableLauncher.exe >nul 2>nul
ping -n 3 -w 1000 127.0.0.1 >nul

start "" "FableLauncher.exe"

set "SEEN=0"
set "MISS=0"
for /l %%i in (1,1,150) do (
    ping -n 3 -w 1000 127.0.0.1 >nul
    set "A=0"
    tasklist /fi "imagename eq Fable3.exe" /nh 2>nul | findstr /i "Fable3.exe" >nul && set "A=1"
    if "!A!"=="1" (
        set "SEEN=1"
        set "MISS=0"
        if %%i EQU 1 echo tick %%i %%time__: Fable3 APPEARED >> "%LOG%"
    ) else (
        if "!SEEN!"=="1" (
            set /a MISS+=1
            if !MISS! EQU 1 echo tick %%i %%time__: Fable3 GONE after !MISS! miss >> "%LOG%"
            if !MISS! GEQ 15 goto :end
        )
    )
)
:end
echo ==== probe end %time% (SEEN=!SEEN! MISS=!MISS!) ==== >> "%LOG%"
tasklist | findstr /i "Fable3 F3Secu FableLauncher WerFault" >> "%LOG%"
popd
exit /b 0