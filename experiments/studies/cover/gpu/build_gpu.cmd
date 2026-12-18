@echo off
rem Builds a GPU panel runner. Usage: build_gpu.cmd OUTNAME [nvcc -D flags...]
rem   OUTNAME 'orig'  -> engine = frozen src/gpu/v31_cuda_engine.cu (compiled via the copy of the queue entry, USE_ORIG_ENGINE)
rem   other           -> engine = research copy v31_cuda_cover.cu with the given -DCOVER_* flags (COVER_KMAX=0 compiles out the rule)
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=<cuda-toolkit>\bin;%PATH%"
set "OUT=%~1"
shift
set "FLAGS=%EXTRA%"
:loop
if "%~1"=="" goto go
set "FLAGS=%FLAGS% %~1"
shift
goto loop
:go
if "%OUT%"=="orig" set "FLAGS=%FLAGS% -DUSE_ORIG_ENGINE"
set "XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996"
nvcc -O3 -arch=sm_89 -std=c++20 -Xcompiler "%XF%" %FLAGS% gpu_panel.cu -o gpu_%OUT%.exe
