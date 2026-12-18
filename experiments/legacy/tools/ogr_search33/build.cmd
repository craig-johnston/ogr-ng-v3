@echo off
rem Builds bin\ogr_search33.exe (MSVC build tools, x64): the v3.3 cores (orders 1..30; the final cores are 29 and 30).
rem   build.cmd                CPU engine only
rem   build.cmd gpu [arch]     CPU + CUDA engine (nvcc; arch default sm_89, e.g. sm_90). CUDA_PATH must point at the toolkit.
rem No external data needed: tables come from the v3.2 table cache (tools\ogr_tables --profile v3.2, or --choose16 FILE on the first run).
setlocal
cd /d %~dp0
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996 /I..\ogr_dist
if /i "%~1"=="gpu" goto gpu
cl %CLF% /Foobj\ ogr_search33.cpp ..\ogr_search\work_select.cpp /link /OUT:bin\ogr_search33.exe || exit /b 1
echo BUILD_OK ogr_search33 (cpu)
exit /b 0
:gpu
if defined CUDA_PATH set "PATH=%CUDA_PATH%\bin;%PATH%"
set "ARCH=%~2"
if "%ARCH%"=="" set "ARCH=sm_89"
set XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996
cl %CLF% /DOGR_SEARCH_GPU /c /Foobj\ ogr_search33.cpp || exit /b 1
cl %CLF% /c /Foobj\ ..\ogr_search\work_select.cpp || exit /b 1
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" ..\..\src\gpu\v33_gpu_search.cu obj\ogr_search33.obj obj\work_select.obj -o bin\ogr_search33.exe || exit /b 1
echo BUILD_OK ogr_search33 (cpu+gpu %ARCH%)
exit /b 0
