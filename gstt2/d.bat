@echo off
rem d.bat [archive [output [original]]]: decompresses (3 to 4) on OpenCL device 0
rem with statistics and, with the original's name, compares.  Other options: set
rem GSTT2_OPT=-t 8.  The gstt2.exe beside this file runs, never another one in
rem the path.
setlocal
set "arc=%~1"
set "out=%~2"
if not defined arc set "arc=3"
if not defined out set "out=4"
if not defined GSTT2_OPT set "GSTT2_OPT=-d 0 -v"
"%~dp0gstt2.exe" d %GSTT2_OPT% "%arc%" "%out%"
if errorlevel 1 exit /b 1
if "%~3"=="" exit /b 0
fc /b "%~3" "%out%" >nul
if errorlevel 1 echo %out% DIFFERS from %~3& exit /b 1
echo %out% is the same as %~3
