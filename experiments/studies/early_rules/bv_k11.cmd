@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT /DOGR32_WT_KMIN=99 /DOGR32_LATE_KMIN=11 colab.cpp /Fe:lab32_k11.exe /Fo:lab32_k11.obj /link /INCREMENTAL:NO
