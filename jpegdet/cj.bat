@echo off
rem  As c.bat, but the .dif files are JPEG files with the differences (jpegdiff's -j).
rem  They are larger, for a JPEG recompressor to pack.
rem  How is in out\dedup.bat, which jpgfp makes.  dj.bat needs it to undo this.
setlocal
set errorlevel=

if not exist out\*.jpg goto none
if exist out\dedup.bat goto again

jpgfp s -bat -j out\*.jpg >out\dedup.bat
rem  1 is when it cannot use some of the files, which are left as they are.
if %errorlevel%==0 goto run
if %errorlevel%==1 goto run
del out\dedup.bat
echo cj.bat: jpgfp failed
exit /b 2

:run
call out\dedup.bat c
@echo off
if %errorlevel%==0 exit /b 0
echo cj.bat: there were errors, see above.  Files with errors are still there.
exit /b 1

:none
echo cj.bat: there are no .jpg files in out\
exit /b 2

:again
echo cj.bat: there is an out\dedup.bat already, run dj.bat first
exit /b 2
