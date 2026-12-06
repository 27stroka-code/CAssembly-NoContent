@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "FA_VS=%%I"
if not defined FA_VS (
    echo Visual Studio C++ build tools with x86 support are required.
    exit /b 1
)
call "%FA_VS%\VC\Auxiliary\Build\vcvarsall.bat" x86 >nul
if errorlevel 1 exit /b 1
if not exist build mkdir build
if not exist dist\mods mkdir dist\mods
if not exist dist\maps mkdir dist\maps
python tools/engine_flags.py --msvc build/wamr-msvc.rsp
if errorlevel 1 exit /b 1
python tools/engine_flags.py --objects build/wamr-objects.rsp
if errorlevel 1 exit /b 1
python tools/bundle_mods.py dist
if errorlevel 1 exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /Fh build\gpu_cs.h /Vn fa_gpu_cs src\gpu.hlsl
if errorlevel 1 exit /b 1
fxc /nologo /T cs_5_0 /E main /O3 /Fh build\gpu_resolve_cs.h /Vn fa_gpu_resolve_cs src\gpu_resolve.hlsl
if errorlevel 1 exit /b 1
ml /nologo /c /coff /Fobuild\x86.obj src\x86.asm
if errorlevel 1 exit /b 1
cl /nologo /c /std:c11 /W4 /MT /O2 /GL /Ibuild /arch:SSE2 /fp:precise /D_WIN32_WINNT=0x0A00 /D_CRT_SECURE_NO_WARNINGS /Fobuild\ %FA_EXTRA% src\win32.c src\gpu_win.c src\launcher.c src\world.c src\render.c src\cmod.c @build/wamr-msvc.rsp
if errorlevel 1 exit /b 1
link /nologo /machine:x86 /subsystem:console,6.00 /LTCG /incremental:no /opt:ref /opt:icf /out:dist\CAssembly.exe build\win32.obj build\gpu_win.obj build\launcher.obj build\world.obj build\render.obj build\cmod.obj @build/wamr-objects.rsp /STACK:4194304 build\x86.obj user32.lib gdi32.lib kernel32.lib shell32.lib
if errorlevel 1 exit /b 1
echo Built dist\CAssembly.exe
