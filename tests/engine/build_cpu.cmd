@echo off
rem Builds the OGR-NG v3 CPU engine tests into <repo>\build (MSVC build tools, x64).
setlocal
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
pushd "%~dp0..\.."
if not exist build mkdir build
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996
cl %CLF% /Fo"build\e_" tests\engine\engine_tests.cpp /link /OUT:build\engine_tests.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\r_" tests\engine\rule_tests.cpp /link /OUT:build\rule_tests.exe || (popd & exit /b 1)
popd
echo BUILD_OK
