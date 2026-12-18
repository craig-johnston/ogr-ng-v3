@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT refnodes.cpp /Fe:refnodes.exe /Fo:refnodes.obj /link /INCREMENTAL:NO
