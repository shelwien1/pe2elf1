@echo off
rem c.bat file [archive]: compresses a file (archive: 3), on OpenCL device 0 with
rem statistics.  Other options: set GSTT2_OPT=-t 8 -H 32,16
rem The gstt2.exe beside this file runs, never another one in the path.
setlocal
if "%~1"=="" echo usage: c.bat file [archive]& exit /b 1
set "arc=%~2"
if not defined arc set "arc=3"
if not defined GSTT2_OPT set "GSTT2_OPT=-d 0 -v"
"%~dp0gstt2.exe" c %GSTT2_OPT% "%~1" "%arc%"
