@echo off
rem Builds bin\ogr_ranges.exe (MSVC). Shares dist_common.h / dist_core.h with ..\ogr_dist.
setlocal
cd /d %~dp0
where cl >nul 2>nul || call :vc || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
cl /nologo /O2 /EHsc /std:c++17 /MT /W3 /wd4996 /I..\ogr_dist /Foobj\ ogr_ranges.cpp /link /OUT:bin\ogr_ranges.exe || exit /b 1
echo BUILD_OK ogr_ranges
exit /b 0
:vc
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSW%" for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
exit /b 1
