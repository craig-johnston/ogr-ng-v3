@echo off
rem Builds bin\ogr_search_asm.exe: MSVC build tools (x64) + NASM 2.x (NOT 3.x). NASM is taken from %NASM% or PATH.
rem The assembly cores (src\asm) are assembled to obj\, work selection is shared with tools\ogr_search.
setlocal
cd /d %~dp0
where cl >nul 2>nul || call :vc || (echo cl.exe not found: run from a VS developer prompt & exit /b 1)
if not defined NASM set "NASM=nasm"
for /f "delims=" %%v in ('"%NASM%" -v 2^>^&1') do set "NV=%%v"
echo %NV% | findstr /c:"version 2." >nul || (echo NASM 2.x required, found: %NV% ^(set NASM=path\to\nasm.exe^) & exit /b 1)
if not exist bin mkdir bin
if not exist obj mkdir obj
set ASM=..\..\src\asm
for %%c in (generic sse2 sse2-lzcnt) do (
  "%NASM%" -O5 -f win64 -D_WINDOWS -I %ASM%\ -o obj\cj1_%%c.obj %ASM%\ogrng64-cj1-%%c-asm.asm || exit /b 1
)
set CLF=/nologo /O2 /Oi /Ot /EHsc /std:c++17 /MT /W3 /wd4996 /I..\ogr_dist
cl %CLF% /Foobj\ ogr_search_asm.cpp ..\ogr_search\work_select.cpp obj\cj1_generic.obj obj\cj1_sse2.obj obj\cj1_sse2-lzcnt.obj /link /OUT:bin\ogr_search_asm.exe || exit /b 1
echo BUILD_OK ogr_search_asm
exit /b 0
:vc
set "VSW=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSW%" for /f "usebackq delims=" %%i in (`"%VSW%" -latest -products * -property installationPath`) do if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" (call "%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul & exit /b 0)
exit /b 1
