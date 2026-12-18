@echo off
rem Builds colab.exe (cover lab) with the same compiler helper the interval lab used.
rem Run from anywhere; outputs go to this directory.
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT colab.cpp /Fe:colab.exe /Fo:colab.obj /link /INCREMENTAL:NO
