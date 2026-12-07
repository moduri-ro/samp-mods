@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo  Building Borderless.asi v2.0 by moduri.ro (32-bit x86 Release)
echo ====================================================

set "DX_INC="
set "DX_LIB="
if defined PLUGIN_SDK_DIR (
    if exist "%PLUGIN_SDK_DIR%\shared\dxsdk\d3dx9.h" (
        set "DX_INC=%PLUGIN_SDK_DIR%\shared\dxsdk"
        set "DX_LIB=%PLUGIN_SDK_DIR%\shared\dxsdk"
    )
)
if not defined DX_INC (
    if exist "..\..\plugin-sdk\shared\dxsdk\d3dx9.h" (
        set "DX_INC=..\..\plugin-sdk\shared\dxsdk"
        set "DX_LIB=..\..\plugin-sdk\shared\dxsdk"
    ) else if defined DXSDK_DIR (
        if exist "%DXSDK_DIR%Include\d3dx9.h" (
            set "DX_INC=%DXSDK_DIR%Include"
            set "DX_LIB=%DXSDK_DIR%Lib\x86"
        )
    )
)
if not defined DX_INC (
    echo [ERROR] DirectX 9 SDK headers not found. Set PLUGIN_SDK_DIR or DXSDK_DIR.
    exit /b 1
)

where cl.exe >nul 2>&1
if %errorlevel%==0 goto :env_ready

set "VCVARS="
for %%E in (BuildTools Community Professional Enterprise) do (
    if exist "C:\Program Files (x86)\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat" (
        set "VCVARS=C:\Program Files (x86)\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat"
        goto :found_vcvars
    )
    if exist "C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat" (
        set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\%%E\VC\Auxiliary\Build\vcvarsall.bat"
        goto :found_vcvars
    )
)

echo [ERROR] Visual Studio 2022 C++ Build Tools (vcvarsall.bat) not found.
exit /b 1

:found_vcvars
call "%VCVARS%" x86

:env_ready
if exist build\obj rmdir /s /q build\obj
if not exist build mkdir build
if not exist build\obj mkdir build\obj
if not exist build\obj\mh mkdir build\obj\mh
if not exist build\obj\bm mkdir build\obj\bm

echo [1/4] Compiling resource script...
rc /nologo /fo build\resource.res src\resource.rc
if errorlevel 1 goto error

echo [2/4] Compiling MinHook (C)...
cl.exe /nologo /c /O2 /Oi /Oy /GL /MT /W3 /TC /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /I "vendor\minhook\include" /I "vendor\minhook\src" /Fo"build\obj\mh\\" vendor\minhook\src\buffer.c vendor\minhook\src\hook.c vendor\minhook\src\trampoline.c vendor\minhook\src\hde\hde32.c
if errorlevel 1 goto error

echo [3/4] Compiling Borderless and sa-borderless-mode engine (C++17)...
cl.exe /nologo /c /O2 /Oi /Oy /GL /MT /W3 /EHsc /TP /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" /I "src\bm" /I "vendor\minhook\include" /I "%DX_INC%" /Fo"build\obj\\" src\Borderless.cpp src\Config.cpp src\SampUtils.cpp src\SettingsMenu.cpp
if errorlevel 1 goto error
cl.exe /nologo /c /O2 /Oi /Oy /GL /MT /W3 /EHsc /TP /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" /I "src\bm" /I "vendor\minhook\include" /I "%DX_INC%" /Fo"build\obj\bm\\" src\bm\core\hook.cpp src\bm\core\memory.cpp src\bm\core\module.cpp src\bm\d3d9\device_hooks.cpp src\bm\d3d9\present_params.cpp src\bm\game\patches.cpp src\bm\input\cursor.cpp src\bm\input\key_filter.cpp src\bm\input\message_pump.cpp src\bm\window\borderless.cpp src\bm\window\display_mode.cpp src\bm\window\window_proc.cpp
if errorlevel 1 goto error

echo [4/4] Linking Borderless.asi...
link.exe /nologo /DLL /OUT:build\Borderless.asi /LIBPATH:"%DX_LIB%" build\obj\*.obj build\obj\mh\*.obj build\obj\bm\*.obj build\resource.res d3dx9.lib d3d9.lib user32.lib gdi32.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 goto error

copy /Y build\Borderless.asi Borderless.asi >nul
echo  [SUCCESS] Borderless.asi compiled successfully!
goto end

:error
echo  [ERROR] Build failed!
exit /b 1

:end
endlocal
