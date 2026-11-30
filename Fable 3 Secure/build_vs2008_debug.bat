@echo off
rem ============================================================
rem  Fable 3 Secure (F3Secu.exe) - build with the genuine VS2008 SP1 x86
rem  toolchain (cl 15.00.30729.01 / link 9.00.30729.01) + Win SDK 7.1
rem  to match the original F3Secu.exe.
rem
rem  Templated from the Fable 3 Launcher build (same toolchain + flags).
rem  The original is a GUI app: PE32, image base 0x400000, subsystem
rem  windows, DYNAMICBASE | NXCOMPAT.
rem
rem  Resources (icons, version info, manifest) are embedded to match the
rem  original's .rsrc byte-for-byte. The resource + patch steps run only
rem  once their inputs are in place; until then the build compiles + links
rem  main.cpp only.
rem ============================================================
setlocal EnableExtensions

rem ---- toolchain locations ----
set "V90=D:\Program Files (x86)\Microsoft Visual Studio 9.0"
set "V90BIN=%V90%\VC\bin"
set "SDK=C:\Program Files\Microsoft SDKs\Windows\v7.1"
set "RC=%SDK%\Bin\RC.Exe"
set "ORIG=%~dp0orig\F3Secu.exe"

rem ---- configuration ----
rem  DEBUG build: outputs to Debug\Win32 (separate from the release build in
rem  Release\Win32, so a debug build never overwrites the non-pausing release
rem  exe). It defines F3SEC_WAIT_FOR_DEBUGGER=1, so WinMain pauses for up to
rem  60 s waiting for a debugger to attach (see WaitForDebuggerOrTimeout in
rem  main.cpp). The release build (build_vs2008.bat) omits that define and has
rem  no such pause.
set "CFG=Debug"
set "ARCH=Win32"

rem ---- VS2008 environment (x86 host/compiler + SDK 7.1) ----
rem VCINSTALLDIR is required for /Zi: without it cl emits C1902
rem ("Program database manager mismatch").
set "VCINSTALLDIR=%V90%\VC\"
set "INCLUDE=%V90%\VC\INCLUDE;%SDK%\Include"
set "LIB=%V90%\VC\LIB;%SDK%\Lib"
rem NOTE: /Zi requires mspdbsrv.exe + mspdbcore.dll next to cl.exe.
rem This machine's x86 VC\bin install shipped without them (C1902 on /Zi);
rem they were copied in from Common7\IDE (same version 9.00.30729.01).
set "PATH=%V90BIN%;%PATH%"

rem ---- compiler flags: Debug x86, static CRT, LTCG, C++ ----
rem /I ..\..  adds the project root so modules include each other root-relative
rem /Zi (not /Z7): with /GL LTCG, /Z7 silently drops the PDB at link time.
rem NOTE: /Fds cannot be used here: VS2008's cl parses it as /Fd s
rem (PDB output "s.pdb") instead of the suppress-disambiguation flag.
set "CLFLAGS=/nologo /c /I ..\.. /O2 /Ob2 /Oi /DNDEBUG /DWIN32 /D_WINDOWS /DF3SEC_WAIT_FOR_DEBUGGER=1 /W3 /EHsc /GS /MT /GL /Zi"
rem ---- linker flags: LTCG, GUI, x86, base 0x400000 ----
rem /DEBUG is required: without it the VS2008 linker strips all debug
rem info and silently ignores /pdb: (no PDB is ever produced).
set "LNKFLAGS=/nologo /LTCG /DEBUG /subsystem:windows /machine:x86 /base:0x400000 /DYNAMICBASE /NXCOMPAT"

set "OUTREL=%CFG%\%ARCH%"
set "RES=..\\..\\res"
set "RRES="
pushd "%~dp0" || exit /b 1
if not exist "%OUTREL%" mkdir "%OUTREL%"

rem ---- resources: run only when the .rc assets are present ----
if not exist "res\icons.rc" goto :skip_res
if not exist "res\man.rc" (set "HAVE_MAN=0") else (set "HAVE_MAN=1")

if exist "%~dp0extract_icons.py" (
    echo.
    echo === extract icons from original ===
    python "%~dp0extract_icons.py" "%ORIG%" "%~dp0res"
    if errorlevel 1 (echo EXTRACT ICONS FAILED & popd & exit /b 1)
)

echo.
echo === rc: icons, lang 0x0809 ===
pushd "res" || exit /b 1
"%RC%" /l 0x0809 /nologo /fo icons.res icons.rc
if errorlevel 1 (echo RC ICONS FAILED & popd & popd & exit /b 1)
popd
set "RRES=%RES%\icons.res"

if defined HAVE_MAN (
    echo.
    echo === rc: manifest, lang 0x0409 ===
    pushd "res" || exit /b 1
    "%RC%" /l 0x0409 /nologo /fo man.res man.rc
    if errorlevel 1 (echo RC MANIFEST FAILED & popd & popd & exit /b 1)
    popd
    set "RRES=%RRES% %RES%\man.res"
)
goto :compile
:skip_res

:compile
pushd "%OUTREL%" || exit /b 1

rem Application sources: the entry point plus one file per module folder.
rem Add a new module by listing its .cpp in SRCS (paths are relative to the
rem project root; each .obj is produced in the Debug\Win32 output dir and
rem then linked below by name).
set "SRCS=..\..\main.cpp ..\..\stubs.cpp ..\..\security.cpp ..\..\_e267c3_impl.cpp"

for %%F in (%SRCS%) do (
    echo.
    echo === cl, x86: %%F ===
    cl %CLFLAGS% "%%F"
    if errorlevel 1 (echo COMPILE FAILED & popd & popd & exit /b 1)
)

echo.
echo === link, x86 ===
link %LNKFLAGS% /out:F3Secu.exe /pdb:F3Secu.pdb main.obj stubs.obj security.obj _e267c3_impl.obj %RRES%
if errorlevel 1 (echo LINK FAILED & popd & popd & exit /b 1)

if exist ..\..\patch_rsrc.py (
    echo.
    echo === patch .rsrc section to match original ===
    python ..\..\patch_rsrc.py F3Secu.exe "%ORIG%"
    if errorlevel 1 (echo PATCH FAILED & popd & popd & exit /b 1)
)

popd
popd
echo.
echo === BUILD OK: %~dp0%OUTREL%\F3Secu.exe ===
exit /b 0
