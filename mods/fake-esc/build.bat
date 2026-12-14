@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo  Building FakeESC.asi by moduri.ro (32-bit x86 Release)
echo ====================================================

set VCVARS="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat"
if not exist %VCVARS% (
    echo [ERROR] Visual Studio Build Tools not found at %VCVARS%
    exit /b 1
)

call %VCVARS% x86

if not exist build mkdir build

echo [1/3] Compiling resource script...
rc /fo build\resource.res src\resource.rc
if errorlevel 1 goto error

echo [2/3] Compiling C++ source and linking FakeESC.asi...
cl.exe /nologo /O2 /Oi /Oy /GL /MT /LD /W3 /EHsc /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" src\FakeESC.cpp build\resource.res /Fe:build\FakeESC.asi /link user32.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 goto error

echo [3/3] Copying FakeESC.asi to root directory...
copy /Y build\FakeESC.asi FakeESC.asi

echo.
echo ====================================================
echo  [SUCCESS] FakeESC.asi compiled successfully!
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
