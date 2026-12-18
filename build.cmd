@echo off
rem Usage: build.cmd [tool ...]     tools: ogr_tables ogr_verify ogr_survey ogr_search ogr_search_asm ogr_ranges ogr_dist ogr_bench   (default: all)
setlocal enabledelayedexpansion
set TOOLS=%*
if "%TOOLS%"=="" set TOOLS=ogr_tables ogr_verify ogr_survey ogr_search ogr_search_asm ogr_ranges ogr_dist ogr_bench
if /i "%TOOLS%"=="all" set TOOLS=ogr_tables ogr_verify ogr_survey ogr_search ogr_search_asm ogr_ranges ogr_dist ogr_bench
set FAILED=
for %%T in (%TOOLS%) do (
  if not exist "%~dp0tools\%%T\build.cmd" (
    echo unknown tool %%T
    set FAILED=!FAILED! %%T
  ) else (
    echo === building %%T
    pushd "%~dp0tools\%%T"
    call build.cmd
    if errorlevel 1 set FAILED=!FAILED! %%T
    popd
  )
)
if defined FAILED (
  echo FAILED:%FAILED%
  exit /b 1
)
echo ALL BUILDS OK
exit /b 0
