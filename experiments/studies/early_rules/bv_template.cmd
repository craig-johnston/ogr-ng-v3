@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT @DEFS@ colab.cpp /Fe:lab32_@NAME@.exe /Fo:lab32_@NAME@.obj /link /INCREMENTAL:NO
