@echo off
rem Build the sub_E267C3 test harness — standalone, no full project build.
set "V90=D:\Program Files (x86)\Microsoft Visual Studio 9.0"
set "V90BIN=%V90%\VC\bin"
set "SDK=C:\Program Files\Microsoft SDKs\Windows\v7.1"
set "INCLUDE=%V90%\VC\INCLUDE;%SDK%\Include"
set "LIB=%V90%\VC\LIB;%SDK%\Lib"
set "PATH=%V90BIN%;%PATH%"
set "CLFLAGS=/nologo /c /I ..\.. /O2 /Ob2 /Oi /DNDEBUG /DWIN32 /D_WINDOWS /W3 /EHsc /GS /MT /Z7 /Fds"
set "LNKFLAGS=/nologo /subsystem:console /machine:x86 /base:0x400000 /DYNAMICBASE /NXCOMPAT"
cd "%~dp0"
echo === compile _e267c3_impl.cpp ===
cl %CLFLAGS% _e267c3_impl.cpp
if errorlevel 1 (echo COMPILE FAILED & exit /b 1)
echo === compile _e267c3_test.cpp ===
cl %CLFLAGS% _e267c3_test.cpp
if errorlevel 1 (echo COMPILE FAILED & exit /b 1)
echo === link ===
link %LNKFLAGS% /out:test_e267c3.exe _e267c3_test.obj _e267c3_impl.obj
if errorlevel 1 (echo LINK FAILED & exit /b 1)
echo === TEST BUILD OK ===
