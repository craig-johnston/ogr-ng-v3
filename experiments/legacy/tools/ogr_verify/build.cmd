@echo off
setlocal
rem Builds bin\ogr_verify.exe with MSVC (no external data needed: tables come from the table cache at run time, see README).
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
pushd "%~dp0"
if not exist bin mkdir bin
if not exist obj mkdir obj
cl /nologo /O2 /EHsc /std:c++17 /W3 /wd4996 ogr_verify_main.cpp ogr_verify.cpp ogr_verify_v32.cpp /Fo"obj\\" /Fe:bin\ogr_verify.exe || (popd & exit /b 1)
popd
echo built tools\ogr_verify\bin\ogr_verify.exe
