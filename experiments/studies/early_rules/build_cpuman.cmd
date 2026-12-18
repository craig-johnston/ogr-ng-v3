@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT cpu_manifest32.cpp /Fe:cpu_manifest32.exe /Fo:cpu_manifest32.obj /link /INCREMENTAL:NO
