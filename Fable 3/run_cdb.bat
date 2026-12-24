@echo off
setlocal EnableExtensions
rem Wait for Fable3.exe to appear, then attach cdb by PID.
set /a tries=0
:wait
set /a tries+=1
if %tries% gtr 480 goto notfound
tasklist /fi "imagename eq Fable3.exe" /nh 2>nul | findstr /i "Fable3.exe" >nul
if errorlevel 1 (
    ping -n 2 -w 1000 127.0.0.1 >nul
    goto wait
)
for /f "tokens=2 delims=," %%p in ('tasklist /fi "imagename eq Fable3.exe" /nh /fo csv') do set "PID=%%~p"
echo Attaching to PID %PID%
"C:\Program Files (x86)\Windows Kits\10\Debuggers\x86\cdb.exe" -p %PID% -y "D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\Fable 3\Debug\Win32" -logo "D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\Fable 3\cdb_session.log" < "D:\projects\hacking\Windows\Fable 3\Fable 3 Decomp Project\Fable 3\cdb_cmds.txt"
exit /b %ERRORLEVEL%
:notfound
echo Fable3.exe never appeared within 480s
exit /b 1