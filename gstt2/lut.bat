@echo off
rem lut.bat archive: decodes the archive on OpenCL device 0 with bk_code's ways
rem to read its tables (GSTT2_CL_OPT), which all decode the same bytes:
rem   base  as it is
rem   LSQ   the first layer's outputs squashed only on the way the bits took
rem   SQH   squash from half its table
rem   NQC   a node's row computed, not read
rem   TBC   the tables in constant memory
rem   ALL   the four together
rem Each decodes twice, in turn; the logs are lut_base1.txt, lut_base2.txt, ...
rem Run it in the directory of the archive (and of the kernel cache, -K cl).
rem Settings: GSTT2_EXE (default: gstt2.exe beside this file), GSTT2_OPT (-K cl).
rem With set GSTT2_CL_PROF=1 the logs have the kernel's clocks by phase.
setlocal
if "%~1"=="" echo usage: lut.bat archive& exit /b 1
set "arc=%~1"
if not exist "%arc%" echo lut.bat: no %arc%& exit /b 1
if not defined GSTT2_EXE set "GSTT2_EXE=%~dp0gstt2.exe"
if not exist "%GSTT2_EXE%" echo lut.bat: no %GSTT2_EXE%& exit /b 1
if not defined GSTT2_OPT set "GSTT2_OPT=-K cl"
set "ways=base LSQ SQH NQC TBC ALL"
for %%i in (1 2) do for %%w in (%ways%) do call :decode %%w %%i
echo.
for %%w in (%ways%) do (
  echo == %%w
  findstr /c:"MB/s" /c:"bk_code W=" lut_%%w1.txt lut_%%w2.txt
)
exit /b 0

rem way %1, round %2
:decode
set "GSTT2_CL_OPT=-D%1"
if "%1"=="base" set "GSTT2_CL_OPT="
if "%1"=="ALL" set "GSTT2_CL_OPT=-DLSQ -DSQH -DNQC -DTBC"
"%GSTT2_EXE%" d -d 0 -v %GSTT2_OPT% "%arc%" lut_%1.out >lut_%1%2.txt 2>&1
if errorlevel 1 echo %1: FAILED, see lut_%1%2.txt& exit /b 0
if "%1"=="base" exit /b 0
fc /b lut_base.out lut_%1.out >nul
if errorlevel 1 (echo %1: the output DIFFERS) else echo %1 %2: done
del lut_%1.out
exit /b 0
