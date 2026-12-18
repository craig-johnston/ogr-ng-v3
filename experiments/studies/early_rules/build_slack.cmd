@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT slack_exp.cpp /Fe:slack_exp.exe /Fo:slack_exp.obj /link /INCREMENTAL:NO
