@echo off
rem  Replaces the .jpg files in out\ that can be made of others there by .dif files.
rem  How is in out\dedup.bat, which jpgfp makes.  d.bat needs it to undo this.
setlocal
set errorlevel=

if not exist out\*.jpg goto none
if exist out\dedup.bat goto again

jpgfp s -bat out\*.jpg >out\dedup.bat
rem  1 is when it cannot use some of the files, which are left as they are.
if %errorlevel%==0 goto run
if %errorlevel%==1 goto run
del out\dedup.bat
echo c.bat: jpgfp failed
exit /b 2

:run
call out\dedup.bat c
@echo off
if %errorlevel%==0 exit /b 0
echo c.bat: there were errors, see above.  Files with errors are still there.
exit /b 1

:none
echo c.bat: there are no .jpg files in out\
exit /b 2

:again
echo c.bat: there is an out\dedup.bat already, run d.bat first
exit /b 2
