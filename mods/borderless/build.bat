@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo  Building Borderless.asi v2.0 by moduri.ro (32-bit x86 Release)
echo ====================================================

set VCVARS="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not exist %VCVARS% (
    echo [ERROR] Visual Studio Build Tools not found at %VCVARS%
    exit /b 1
)

call %VCVARS% x86

if exist build\obj rmdir /s /q build\obj
if not exist build mkdir build
if not exist build\obj mkdir build\obj
if not exist build\obj\mh mkdir build\obj\mh
if not exist build\obj\bm mkdir build\obj\bm

echo [1/4] Compiling resource script...
rc /fo build\resource.res src\resource.rc
if errorlevel 1 goto error

echo [2/4] Compiling MinHook (C)...
cl.exe /nologo /c /O2 /Oi /Oy /GL /MT /W3 /TC /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /I "vendor\minhook\include" /I "vendor\minhook\src" /Fo"build\obj\mh\\" vendor\minhook\src\buffer.c vendor\minhook\src\hook.c vendor\minhook\src\trampoline.c vendor\minhook\src\hde\hde32.c
if errorlevel 1 goto error

echo [3/4] Compiling Borderless and sa-borderless-mode engine (C++17)...
cl.exe /nologo /c /O2 /Oi /Oy /GL /MT /W3 /EHsc /TP /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" /I "src\bm" /I "vendor\minhook\include" /I "..\plugin-sdk\shared\dxsdk" /Fo"build\obj\\" src\Borderless.cpp src\Config.cpp src\SampUtils.cpp src\SettingsMenu.cpp
if errorlevel 1 goto error
cl.exe /nologo /c /O2 /Oi /Oy /GL /MT /W3 /EHsc /TP /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" /I "src\bm" /I "vendor\minhook\include" /I "..\plugin-sdk\shared\dxsdk" /Fo"build\obj\bm\\" src\bm\core\hook.cpp src\bm\core\memory.cpp src\bm\core\module.cpp src\bm\d3d9\device_hooks.cpp src\bm\d3d9\present_params.cpp src\bm\game\patches.cpp src\bm\input\cursor.cpp src\bm\input\key_filter.cpp src\bm\input\message_pump.cpp src\bm\window\borderless.cpp src\bm\window\display_mode.cpp src\bm\window\window_proc.cpp
if errorlevel 1 goto error

echo [4/4] Linking Borderless.asi...
link.exe /nologo /DLL /OUT:build\Borderless.asi /LIBPATH:"..\plugin-sdk\shared\dxsdk" build\obj\*.obj build\obj\mh\*.obj build\obj\bm\*.obj build\resource.res d3dx9.lib d3d9.lib user32.lib gdi32.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 goto error

copy /Y build\Borderless.asi Borderless.asi >nul

echo.
echo ====================================================
echo  [SUCCESS] Borderless.asi compiled successfully!
echo ====================================================
goto end

:error
echo.
echo ====================================================
echo  [ERROR] Build failed!
echo ====================================================
exit /b 1

:end
endlocal
