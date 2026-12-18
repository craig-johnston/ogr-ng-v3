@echo off
rem Builds bin\ogr_search.exe (MSVC build tools, x64).
rem   build.cmd              CPU engine only
rem   build.cmd gpu [arch]   CPU + CUDA engine (nvcc; arch default sm_89, e.g. sm_90). CUDA_PATH must point at the toolkit. UNTESTED on a GPU.
rem   build.cmd gpu compile [arch]   only compiles the CUDA engine (no link), for machines without a GPU
rem No external data needed: tables come from the table cache (tools\ogr_tables, or --choose16 FILE on the first run).
setlocal
cd /d %~dp0
where cl >nul 2>nul || call :vc || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996 /I..\ogr_dist
if /i "%~1"=="gpu" goto gpu
cl %CLF% /Foobj\ ogr_search_main.cpp ogr_search.cpp ogr_search_v32.cpp work_select.cpp /link /OUT:bin\ogr_search.exe || exit /b 1
echo BUILD_OK ogr_search (cpu)
exit /b 0
:gpu
if defined CUDA_PATH set "PATH=%CUDA_PATH%\bin;%PATH%"
set "ARCH=%~2"
set "COMPILE=0"
if /i "%~2"=="compile" (set "COMPILE=1" & set "ARCH=%~3")
if "%ARCH%"=="" set "ARCH=sm_89"
set XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996
cl %CLF% /DOGR_SEARCH_GPU /c /Foobj\ ogr_search.cpp || exit /b 1
cl %CLF% /DOGR_SEARCH_GPU /c /Foobj\ ogr_search_v32.cpp || exit /b 1
cl %CLF% /c /Foobj\ ogr_search_main.cpp || exit /b 1
cl %CLF% /c /Foobj\ work_select.cpp || exit /b 1
if "%COMPILE%"=="1" (
  nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" -c ..\..\src\gpu\v31_gpu_search.cu -o obj\v31_gpu_search_%ARCH%.obj || exit /b 1
  nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" -c ..\..\src\gpu\v32_gpu_search.cu -o obj\v32_gpu_search_%ARCH%.obj || exit /b 1
  echo COMPILE_OK ogr_search gpu %ARCH%
  exit /b 0
)
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" ..\..\src\gpu\v31_gpu_search.cu ..\..\src\gpu\v32_gpu_search.cu obj\ogr_search_main.obj obj\ogr_search.obj obj\ogr_search_v32.obj obj\work_select.obj -o bin\ogr_search.exe || exit /b 1
echo BUILD_OK ogr_search (cpu+gpu %ARCH%)
exit /b 0
:vc
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSW%" for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
exit /b 1
