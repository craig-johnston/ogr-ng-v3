@echo off
rem Builds the v3.2 GPU panel runner (production queue entry + persistent kernel of src\gpu\v32_cuda_engine.cu). Usage: build_gpu32.cmd OUTNAME [nvcc flags]
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=<cuda-toolkit>\bin;%PATH%"
set "OUT=%~1"
shift
set "FLAGS=%1 %2 %3 %4 %5 %6 %7 %8 %9"
set "XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996"
nvcc -O3 -arch=sm_89 -std=c++20 -Xcompiler "%XF%" -Xptxas -v %FLAGS% gpu_panel32.cu -o gpu_%OUT%.exe
