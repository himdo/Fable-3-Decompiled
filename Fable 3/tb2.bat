@echo off
setlocal EnableExtensions
set "V90=D:\Program Files (x86)\Microsoft Visual Studio 9.0"
set "SDK=C:\Program Files\Microsoft SDKs\Windows\v7.1"
set "INCLUDE=%V90%\VC\INCLUDE;%SDK%\Include"
set "LIB=%V90%\VC\LIB;%SDK%\Lib"
set "PATH=%V90%\VC\bin;%PATH%"
if not exist test_out mkdir test_out
pushd test_out
cl /nologo /c /DF3_DTOR_PROBE /I .. /O2 /Ob2 /DNDEBUG /DWIN32 /D_WINDOWS /W3 /EHsc /GS /MT /Z7 ..\test_engine.cpp ..\engine\engine.cpp ..\engine\worker.cpp ..\engine\manager.cpp ..\engine\object_registry.cpp ..\engine\xlo_device.cpp ..\engine\gameengine.cpp ..\engine\gamethread.cpp ..\engine\gamemain.cpp ..\engine\gamemain_xml.cpp ..\engine\gamemain_videopts.cpp ..\engine\gamemain_sharedslot.cpp ..\engine\gamemain_path.cpp ..\engine\gamemain_accessibility.cpp ..\engine\gamemain_graphics.cpp ..\engine\gamemain_banks.cpp ..\engine\gamemain_filesys.cpp ..\engine\gamemain_videos.cpp ..\engine\gamemain_gui.cpp ..\engine\gamemain_vfs.cpp ..\engine\gamemain_audio.cpp ..\engine\gamemain_manager.cpp ..\engine\gamemain_package.cpp ..\engine\gamemain_mastering.cpp ..\engine\gamemain_net.cpp ..\engine\gamemain_disk.cpp ..\engine\luavm.cpp ..\engine\XLip.cpp ..\engine\netinit.cpp ..\engine\thread.cpp ..\engine\banktree.cpp ..\engine\namemap.cpp ..\engine\subnode.cpp ..\common\common.cpp ..\save\save.cpp ..\framework\framework.cpp
if errorlevel 1 (echo COMPILE FAILED & popd & exit /b 1)
rem Assemble the MASM routines (KoreForEachAllocNode) the C inline assembler cannot emit byte-exactly.
ml /nologo /c /coff ..\engine\luavm_asm.asm
if errorlevel 1 (echo ASM FAILED & popd & exit /b 1)
rem Build the xlive.dll import library from the module-definition file.
lib /nologo /machine:x86 /def:..\engine\xlive.def /out:xlive.lib
if errorlevel 1 (echo LIB FAILED & popd & exit /b 1)
rem The ClearCsurface path imports D3DXFloat32To16Array: build the d3dx9_42
rem import lib too (the DLL itself ships in System32/SysWOW64).
lib /nologo /machine:x86 /def:..\engine\d3dx9_42.def /out:d3dx9_42.lib
if errorlevel 1 (echo LIB FAILED & popd & exit /b 1)
rem AudioSystemInitialize (0x14931C0) imports X3DAudioInitialize: build the
rem x3daudio1_7 import lib too (the DLL ships in System32/SysWOW64).
lib /nologo /machine:x86 /def:..\engine\x3daudio1_7.def /out:x3daudio1_7.lib
if errorlevel 1 (echo LIB FAILED & popd & exit /b 1)
rem CreateD3D9DisplayObject imports Direct3DCreate9: link the Win SDK d3d9.lib
rem (the stock IDirect3D9 import), just like the main Fable3 build.
rem CreateVirtualFilesystem imports the real COM API: link ole32 (CoInitializeEx
rem / CoCreateInstance over the LHVFS CLSID) just like the main Fable3 build.
link /nologo /subsystem:console /machine:x86 /out:test_engine.exe test_engine.obj engine.obj worker.obj manager.obj object_registry.obj xlo_device.obj gameengine.obj gamethread.obj gamemain.obj gamemain_xml.obj gamemain_videopts.obj gamemain_sharedslot.obj gamemain_path.obj gamemain_accessibility.obj gamemain_graphics.obj gamemain_banks.obj gamemain_filesys.obj gamemain_videos.obj gamemain_gui.obj gamemain_vfs.obj gamemain_audio.obj gamemain_manager.obj gamemain_package.obj gamemain_mastering.obj gamemain_net.obj gamemain_disk.obj luavm.obj luavm_asm.obj XLip.obj netinit.obj thread.obj banktree.obj namemap.obj subnode.obj common.obj save.obj framework.obj xlive.lib d3dx9_42.lib x3daudio1_7.lib "%SDK%\Lib\d3d9.lib" user32.lib kernel32.lib gdi32.lib ws2_32.lib ole32.lib
if errorlevel 1 (echo LINK FAILED & popd & exit /b 1)
rem The exe now really imports from the bundled XLiveAPI shim: copy
rem xlive.dll (game dir = three levels up) next to it so the loader binds.
if exist ..\..\..\xlive.dll copy /y ..\..\..\xlive.dll . >nul
echo === BUILD OK ===
test_engine.exe
echo exit=%ERRORLEVEL%
popd
