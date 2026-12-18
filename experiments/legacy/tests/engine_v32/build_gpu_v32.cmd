@echo off
rem Builds the v3.2 CUDA engine CLI (src\gpu\v32_cuda_engine.cu with its main) into build\gpu_engine_v32_<arch>.exe. Usage: build_gpu_v32.cmd [sm_89]. CUDA_PATH must point at the toolkit.
setlocal
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=sm_89"
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
if defined CUDA_PATH set "PATH=%CUDA_PATH%\bin;%PATH%"
pushd "%~dp0..\.."
if not exist build mkdir build
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996" src\gpu\v32_cuda_engine.cu -o build\gpu_engine_v32_%ARCH%.exe || (popd & exit /b 1)
popd
echo BUILD_OK gpu_engine_v32_%ARCH%
