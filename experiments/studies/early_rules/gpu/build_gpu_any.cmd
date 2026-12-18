@echo off
rem Usage: build_gpu_any.cmd SRC.cu OUTNAME [nvcc flags]   (-Xptxas -v always on)
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=<cuda-toolkit>\bin;%PATH%"
set "SRC=%~1"
set "OUT=%~2"
shift
shift
set "FLAGS=%EXTRA%"
set "XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996"
nvcc -O3 -arch=sm_89 -std=c++20 -Xcompiler "%XF%" -Xptxas -v %FLAGS% %SRC% -o gpu_%OUT%.exe
