@echo off
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT ext_experiment.cpp /Fe:ext_experiment.exe /Fo:ext_experiment.obj /link /INCREMENTAL:NO
