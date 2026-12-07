@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo  Building weather_time.asi by moduri.ro (32-bit x86 Release)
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
exit /b 1

:found_vcvars
call "%VCVARS%" x86

:env_ready
if not exist build mkdir build

cl.exe /nologo /O2 /Oi /Oy /GL /MT /LD /W3 /EHsc /std:c++17 /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" src\WeatherTime.cpp /Fe:build\weather_time.asi /link user32.lib /INCREMENTAL:NO /OPT:REF /OPT:ICF /LTCG /MACHINE:X86 /SUBSYSTEM:WINDOWS
if errorlevel 1 exit /b 1

copy /Y build\weather_time.asi weather_time.asi >nul
echo [SUCCESS] weather_time.asi compiled successfully!
endlocal
