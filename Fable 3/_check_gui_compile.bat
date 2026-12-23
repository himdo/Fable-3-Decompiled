@echo off
setlocal
set "V90=D:\Program Files (x86)\Microsoft Visual Studio 9.0"
set "SDK=C:\Program Files\Microsoft SDKs\Windows\v7.1"
set "VCINSTALLDIR=%V90%\VC\"
set "INCLUDE=%V90%\VC\INCLUDE;%SDK%\Include"
set "LIB=%V90%\VC\LIB;%SDK%\Lib"
set "PATH=%V90%\VC\bin;%PATH%"
pushd "%~dp0Release\Win32"
cl /nologo /c /I ..\.. /O2 /Ob2 /Oi /DNDEBUG /DWIN32 /D_WINDOWS /W3 /EHsc /GS /MT ..\..\engine\gamemain_gui.cpp
echo EXITCODE=%ERRORLEVEL%
popd