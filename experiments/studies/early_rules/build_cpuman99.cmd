@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT /DOGR32_WT_KMIN=99 cpu_manifest32.cpp /Fe:cpu_manifest32_wt99.exe /Fo:cpu_manifest32_wt99.obj /link /INCREMENTAL:NO
