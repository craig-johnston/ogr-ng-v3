@echo off
rem Builds ph0.exe (round-3 phase 0 driver) from ph0.cpp + generated colab_inc.cpp (colab.cpp with main renamed). Uses gpu_poc\build_cpp.cmd.
cd /d "%~dp0"
set "TMP=%CD%"
set "TEMP=%CD%"
node gen_colab_inc.js
call "<dnetc-client-base>\ogr\gpu_poc\build_cpp.cmd" /W3 /wd4996 /MT /I..\..\v32\lab ph0.cpp /Fe:ph0%1.exe /Fo:ph0%1.obj /link /INCREMENTAL:NO /OPT:NOICF
