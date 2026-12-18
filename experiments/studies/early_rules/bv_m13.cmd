@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT /DOGR32_WT_KMIN=99 /DOGR32_LATE_KMAX=13 colab.cpp /Fe:lab32_m13.exe /Fo:lab32_m13.obj /link /INCREMENTAL:NO
