@echo off
setlocal
echo ====================================================
echo  Building Vehicle2.asi by moduri.ro (32-bit x86 Release)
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

echo [2/3] Compiling C++ source and linking Vehicle2.asi...
cl.exe /nologo /O2 /Oi /Oy /GL /MT /LD /W3 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" src\vehicle2.cpp build\resource.res /Fe:build\Vehicle2.asi /link /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 goto error

echo [3/3] Copying Vehicle2.asi to root directory...
copy /Y build\Vehicle2.asi Vehicle2.asi

echo.
echo ====================================================
echo  [SUCCESS] Vehicle2.asi compiled successfully!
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
