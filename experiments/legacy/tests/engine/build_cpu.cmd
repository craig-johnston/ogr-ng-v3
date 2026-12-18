@echo off
rem Builds the CPU engine test tool and the stub queue into <repo>\build (MSVC build tools, x64). No external data needed:
rem tables come from the table cache (build it with tools\ogr_tables or pass --choose16 FILE on the first run).
setlocal
where cl >nul 2>nul || call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 2
pushd "%~dp0..\.."
if not exist build mkdir build
set CLF=/nologo /O2 /Oi /Ot /arch:AVX2 /EHsc /std:c++17 /MT /W3 /wd4996
cl %CLF% /Fo"build\\" tests\engine\engine_tests.cpp /link /OUT:build\engine_tests.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\\" src\cpu\stub_queue_v31.cpp /link /OUT:build\stub_queue_v31.exe || (popd & exit /b 1)
cl %CLF% /Fo"build\\" tests\engine\fuzz_tests.cpp /link /OUT:build\fuzz_tests.exe || (popd & exit /b 1)
popd
echo BUILD_OK
