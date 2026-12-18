@echo off
rem Builds the CUDA engine into <repo>\build\gpu_engine_<arch>.exe (default sm_89), or only compiles it with "compile".
rem   build_gpu.cmd [sm_89|sm_90] [compile]
rem CUDA_PATH must point at the CUDA toolkit. No external data needed (tables come from the table cache).
setlocal
set "ARCH=%~1"
if "%ARCH%"=="" set "ARCH=sm_89"
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
if defined CUDA_PATH set "PATH=%CUDA_PATH%\bin;%PATH%"
pushd "%~dp0..\.."
if not exist build mkdir build
set XF=/O2 /Oi /Ot /arch:AVX2 /EHsc /MT /wd4996
if /i "%~2"=="compile" (
  nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" -c src\gpu\v31_cuda_engine.cu -o build\gpu_engine_%ARCH%.obj || (popd & exit /b 1)
  popd & echo COMPILE_OK %ARCH% & exit /b 0
)
nvcc -O3 -arch=%ARCH% -std=c++20 -Xcompiler "%XF%" src\gpu\v31_cuda_engine.cu -o build\gpu_engine_%ARCH%.exe || (popd & exit /b 1)
popd
echo BUILD_OK %ARCH%
