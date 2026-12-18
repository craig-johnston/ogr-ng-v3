@echo off
setlocal
rem Quick end-to-end verification: build ogr_verify and ogr_survey, run the quick frozen-profile suite,
rem the quick WT oracle, the FLEGE-counter selfcheck and an exact small-order survey check. Exit code 0 = all passed.
rem Tables come from the table cache: OGR_CACHE_DIR (default <repo>\build\cache) must hold the cache files (ogr_v31_b16.tables ...) or the
rem seed choose16.bin, or set OGR_CHOOSE16=<seed file>; missing caches are built on the first run and reused afterwards.
set "ROOT=%~dp0..\.."
if not defined OGR_CACHE_DIR set "OGR_CACHE_DIR=%ROOT%\build\cache"
call "%ROOT%\tools\ogr_verify\build.cmd" || goto :fail
call "%ROOT%\tools\ogr_survey\build.cmd" || goto :fail
"%ROOT%\tools\ogr_verify\bin\ogr_verify.exe" all --quick || goto :fail
"%ROOT%\tools\ogr_survey\bin\ogr_survey.exe" --selfcheck --quick || goto :fail
"%ROOT%\tools\ogr_survey\bin\ogr_survey.exe" --order 12 --exact --split 4 --threads 2 > "%TEMP%\ogr_survey_o12.txt" || goto :fail
findstr /C:"EXACT order=12 flege_nodes=640467 v31_nodes=488583" "%TEMP%\ogr_survey_o12.txt" >nul || (echo FAIL: order-12 exact counts differ & goto :fail)
echo TESTS VERIFY: PASS
exit /b 0
:fail
echo TESTS VERIFY: FAIL
exit /b 1
