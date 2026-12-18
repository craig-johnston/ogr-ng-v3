@echo off
rem Builds bin\ogr_bench.exe (MSVC build tools, x64). One command, optional parts are detected:
rem   build.cmd                 CPU engine (v3.1) + FLEGE assembly cores if NASM 2.x is found (%NASM% or PATH) + CUDA engine if nvcc is found
rem   build.cmd noasm           without the FLEGE assembly cores          build.cmd nogpu     without the CUDA engine
rem   build.cmd sm_90           CUDA architecture (default sm_89; CUDA_PATH may point at the toolkit)
rem   build.cmd compile         only compile the CUDA part (no link; for machines without a GPU)
rem Without nvcc or NASM the missing engine is simply left out ("no GPU" / "no flege-asm" build); nothing else changes.
rem NASM must be 2.x (NASM 3.x does not work with the assembly cores).
setlocal enabledelayedexpansion
cd /d %~dp0
where cl >nul 2>nul || call :vc || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
set "ARCH=sm_89"
set "USE_ASM=1"
set "USE_GPU=1"
set "COMPILE_ONLY=0"
:args
if "%~1"=="" goto args_done
if /i "%~1"=="noasm" set "USE_ASM=0"
if /i "%~1"=="nogpu" set "USE_GPU=0"
if /i "%~1"=="compile" set "COMPILE_ONLY=1"
set "ARG=%~1"
if /i "!ARG:~0,3!"=="sm_" set "ARCH=!ARG!"
shift
goto args
:args_done
set "DEFS="
set "ASMOBJ="
if "%USE_ASM%"=="1" call :nasm
set "NVCC="
if "%USE_GPU%"=="1" call :cuda
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996
set XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996
if not defined NVCC goto cpu_only
cl %CLF% %DEFS% /DOGR_BENCH_GPU /c /Foobj\ogr_bench.obj ogr_bench.cpp || exit /b 1
cl %CLF% %DEFS% /DOGR_BENCH_GPU /c /Foobj\ogr_bench_v32.obj ogr_bench_v32.cpp || exit /b 1
cl %CLF% /c /Foobj\ogr_bench_main.obj ogr_bench_main.cpp || exit /b 1
if "%COMPILE_ONLY%"=="1" goto compile_only
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" bench_gpu.cu bench_gpu_v32.cu obj\ogr_bench_main.obj obj\ogr_bench.obj obj\ogr_bench_v32.obj %ASMOBJ% -o bin\ogr_bench.exe
if not errorlevel 1 (
  echo BUILD_OK ogr_bench ^(v31-cpu%DEFS%, v31-gpu %ARCH%^)
  exit /b 0
)
echo [ogr_bench] CUDA build failed: building the CPU-only variant
:cpu_only
cl %CLF% %DEFS% /Foobj\ ogr_bench_main.cpp ogr_bench.cpp ogr_bench_v32.cpp %ASMOBJ% /link /OUT:bin\ogr_bench.exe || exit /b 1
echo BUILD_OK ogr_bench ^(v31-cpu%DEFS%, no GPU engine^)
exit /b 0
:compile_only
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" -c bench_gpu.cu -o obj\bench_gpu_%ARCH%.obj || exit /b 1
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" -c bench_gpu_v32.cu -o obj\bench_gpu_v32_%ARCH%.obj || exit /b 1
echo COMPILE_OK ogr_bench gpu %ARCH%
exit /b 0

:nasm
if not defined NASM set "NASM=nasm"
set "NV="
for /f "delims=" %%v in ('"%NASM%" -v 2^>^&1') do set "NV=%%v"
echo %NV% | findstr /c:"version 2." >nul
if errorlevel 1 (
  echo [ogr_bench] NASM 2.x not found ^(NASM=%NASM%^): building without the flege-asm engine
  exit /b 0
)
set "ASMDIR=..\..\src\asm"
for %%c in (generic sse2 sse2-lzcnt) do (
  "%NASM%" -O5 -w-number-overflow -f win64 -D_WINDOWS -I %ASMDIR%\ -o obj\cj1_%%c.obj %ASMDIR%\ogrng64-cj1-%%c-asm.asm
  if errorlevel 1 (echo [ogr_bench] assembling %%c failed: building without the flege-asm engine & exit /b 0)
)
set "DEFS= /DOGR_BENCH_ASM"
set "ASMOBJ=obj\cj1_generic.obj obj\cj1_sse2.obj obj\cj1_sse2-lzcnt.obj"
exit /b 0

:cuda
if defined CUDA_PATH set "PATH=%CUDA_PATH%\bin;%PATH%"
where nvcc >nul 2>nul
if errorlevel 1 (
  echo [ogr_bench] nvcc not found: building without the CUDA engine ^(no GPU^)
  exit /b 0
)
set "NVCC=nvcc"
exit /b 0

:vc
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSW%" for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
exit /b 1
