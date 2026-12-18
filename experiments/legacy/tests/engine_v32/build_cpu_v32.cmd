@echo off
rem Builds the v3.2 CPU engine test tools and stub queue into <repo>\build (MSVC build tools, x64). Same flags as tests\engine\build_cpu.cmd.
setlocal
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
pushd "%~dp0..\.."
if not exist build mkdir build
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996
cl %CLF% /Fo"build\v32_" tests\engine_v32\engine_tests_v32.cpp /link /OUT:build\engine_tests_v32.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\v32r_" tests\engine_v32\rule_tests_v32.cpp /link /OUT:build\rule_tests_v32.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\v32s_" tests\engine_v32\screen_tests_v32.cpp /link /OUT:build\screen_tests_v32.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\v32f_" tests\engine_v32\fuzz_tests_v32.cpp /link /OUT:build\fuzz_tests_v32.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\v32q_" src\cpu\stub_queue_v32.cpp /link /OUT:build\stub_queue_v32.exe || (popd & exit /b 1)
popd
echo BUILD_OK
