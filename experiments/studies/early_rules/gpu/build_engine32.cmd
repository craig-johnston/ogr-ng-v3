@echo off
rem Builds the v3.2 CUDA engine CLI (src\gpu\v32_cuda_engine.cu with its main) as gpu_engine_v32.exe (sm_89) for the in-flight / ctrl-break / queue tests.
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
set "PATH=<cuda-toolkit>\bin;%PATH%"
set "XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996"
nvcc -O3 -arch=sm_89 -std=c++20 -Xcompiler "%XF%" ..\..\..\..\..\src\gpu\v32_cuda_engine.cu -o gpu_engine_v32.exe
