@echo off
rem Builds bin\ogr_dist.exe (MSVC). Usage: build.cmd [legacy]. "legacy" also builds the legacy canon probe (not needed with ogr_search; needs no external data, see legacy\README.md)
setlocal
cd /d %~dp0
where cl >nul 2>nul || call :vc || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
cl /nologo /O2 /EHsc /std:c++17 /MT /W3 /wd4996 /DOGR_DIST_SPEC_CHECK /Foobj\ ogr_dist.cpp spec_check.cpp /link /OUT:bin\ogr_dist.exe || exit /b 1
if /i "%~1"=="legacy" cl /nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996 /Foobj\probe_ legacy\probe\probe_children.cpp /link /OUT:bin\probe_children.exe || exit /b 1
echo BUILD_OK ogr_dist
exit /b 0
:vc
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSW%" for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
exit /b 1
