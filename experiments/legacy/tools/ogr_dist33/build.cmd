@echo off
rem Builds bin\ogr_dist33.exe (MSVC): the v3.3 campaign tool (plan / ranges / chunks / gaps / merge). Needs no external data.
setlocal
cd /d %~dp0
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
cl /nologo /O2 /EHsc /std:c++17 /MT /W3 /wd4996 /DOGR_DIST_SPEC_CHECK /Foobj\ ogr_dist33.cpp spec_check.cpp /link /OUT:bin\ogr_dist33.exe || exit /b 1
echo BUILD_OK ogr_dist33
exit /b 0
