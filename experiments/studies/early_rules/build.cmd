@echo off
rem Builds lab32.exe: the cover lab (colab.cpp, itself built on intervals/lab.cpp) relocated under v32 so panels land in v32/lab.
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT colab.cpp /Fe:lab32.exe /Fo:lab32.obj /link /INCREMENTAL:NO
