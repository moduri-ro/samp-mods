@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo  Building DamageInformer.asi by moduri.ro (32-bit x86 Release)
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
    echo [ERROR] DirectX 9 SDK headers not found.
    echo         Clone plugin-sdk into repo root, or set PLUGIN_SDK_DIR or DXSDK_DIR.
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
echo         Run from a Developer Command Prompt for VS 2022 (x86) or install VS 2022 C++ workload.
exit /b 1

:found_vcvars
call "%VCVARS%" x86

:env_ready
if not exist build mkdir build

echo [1/3] Compiling resource script...
rc /nologo /fo build\resource.res src\resource.rc
if errorlevel 1 goto error

echo [2/3] Compiling C++ source and linking DamageInformer.asi...
cl.exe /nologo /O2 /Oi /Oy /GL /MT /LD /W3 /EHsc /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" /I "%DX_INC%" /Fo:build\ src\DamageInformer.cpp src\SampUtils.cpp build\resource.res /Fe:build\DamageInformer.asi /link /LIBPATH:"%DX_LIB%" d3d9.lib d3dx9.lib user32.lib gdi32.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 goto error

echo [3/3] Copying DamageInformer.asi to module directory...
copy /Y build\DamageInformer.asi DamageInformer.asi >nul

echo.
echo ====================================================
echo  [SUCCESS] DamageInformer.asi compiled successfully!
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
