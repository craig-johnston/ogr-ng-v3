@echo off
rem Builds bin\ogr_search.exe (MSVC build tools, x64): the final cores of OGR-NG v3 (orders 1..30; the final cores are 29 and 30).
rem   build.cmd                auto: CPU + CUDA engine when nvcc is found (PATH or CUDA_PATH), otherwise CPU only
rem   build.cmd cpu            CPU engine only
rem   build.cmd gpu [arch]     CPU + CUDA engine (nvcc; arch default sm_89, e.g. sm_90 for Hopper)
rem No external data needed to build: the tables come from the table cache at run time (tools\ogr_tables build, or --choose16 FILE on the first run).
setlocal
cd /d %~dp0
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996 /I..\ogr_dist
if /i "%~1"=="gpu" goto gpu
if /i "%~1"=="cpu" goto cpu
if defined CUDA_PATH if exist "%CUDA_PATH%\bin\nvcc.exe" goto gpu
where nvcc >nul 2>nul && goto gpu
:cpu
cl %CLF% /Foobj\ ogr_search.cpp work_select.cpp /link /OUT:bin\ogr_search.exe || exit /b 1
echo BUILD_OK ogr_search (cpu)
exit /b 0
:gpu
if defined CUDA_PATH set "PATH=%CUDA_PATH%\bin;%PATH%"
set "ARCH=%~2"
if "%ARCH%"=="" set "ARCH=sm_89"
set XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996
cl %CLF% /DOGR_SEARCH_GPU /c /Foobj\ ogr_search.cpp || exit /b 1
cl %CLF% /c /Foobj\ work_select.cpp || exit /b 1
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" ..\..\src\gpu\gpu_search.cu obj\ogr_search.obj obj\work_select.obj -o bin\ogr_search.exe || exit /b 1
echo BUILD_OK ogr_search (cpu+gpu %ARCH%)
exit /b 0
