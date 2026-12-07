@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo  Building FakeESC.asi by moduri.ro (32-bit x86 Release)
echo ====================================================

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

echo [2/3] Compiling C++ source and linking FakeESC.asi...
cl.exe /nologo /O2 /Oi /Oy /GL /MT /LD /W3 /EHsc /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /I "src" src\FakeESC.cpp build\resource.res /Fe:build\FakeESC.asi /link user32.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 goto error

echo [3/3] Copying FakeESC.asi to module directory...
copy /Y build\FakeESC.asi FakeESC.asi >nul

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
