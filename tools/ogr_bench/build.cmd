@echo off
setlocal
rem Builds bin\ogr_bench.exe (MSVC). ogr_bench only drives the other tools: build tools\ogr_search (with "gpu" for the CUDA engine) and tools\ogr_search_asm first.
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
pushd "%~dp0"
if not exist bin mkdir bin
if not exist obj mkdir obj
cl /nologo /O2 /EHsc /std:c++17 /W3 /wd4996 ogr_bench.cpp /Fo"obj\\" /Fe:bin\ogr_bench.exe || (popd & exit /b 1)
popd
echo built tools\ogr_bench\bin\ogr_bench.exe
