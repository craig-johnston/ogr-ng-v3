@echo off
rem Builds the v3.3 CPU engine tests into <repo>\build (MSVC build tools, x64). Same flags as tests\engine_v32\build_cpu_v32.cmd.
setlocal
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
pushd "%~dp0..\.."
if not exist build mkdir build
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996
cl %CLF% /Fo"build\v33_" tests\engine_v33\engine_tests_v33.cpp /link /OUT:build\engine_tests_v33.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\v33r_" tests\engine_v33\rule_tests_v33.cpp /link /OUT:build\rule_tests_v33.exe || (popd & exit /b 1)
popd
echo BUILD_OK
