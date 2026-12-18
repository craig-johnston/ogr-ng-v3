@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT /DOGR32_WT_KMIN=99 colab.cpp /Fe:lab32_wt99.exe /Fo:lab32_wt99.obj /link /INCREMENTAL:NO
