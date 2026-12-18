@echo off
rem Builds a GPU panel runner (round 3). Usage: build_gpu.cmd gp32 [extra nvcc flags]   -> gp32.exe, ptxas log gp32.log
rem Extends v32\studies/gpu\build_gpu32.cmd, which can only write into its own folder.
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=<cuda-toolkit>\bin;%PATH%"
set "SRC=%~1"
shift
set "FLAGS=%1 %2 %3 %4 %5 %6 %7 %8 %9"
set "XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996"
nvcc -O3 -arch=sm_89 -std=c++20 -Xcompiler "%XF%" -Xptxas -v %FLAGS% %SRC%.cu -o %SRC%.exe > %SRC%.log 2>&1
