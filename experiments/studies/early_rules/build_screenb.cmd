@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT screen32b.cpp /Fe:screen32b.exe /Fo:screen32b.obj /link /INCREMENTAL:NO
