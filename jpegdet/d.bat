@echo off
rem  Makes the files again that c.bat has replaced, so that out\ is as it was.
setlocal
set errorlevel=

if not exist out\dedup.bat goto none
call out\dedup.bat d
@echo off
set r=%errorlevel%
if exist out\*.dif goto left
del out\dedup.bat
if %r%==0 exit /b 0
echo d.bat: some .dif files are missing, see above.  Either c.bat did not get to
echo make them, and the files are still there, or they are lost.
exit /b 1

:left
echo d.bat: there were errors, see above.  These .dif files and out\dedup.bat are kept.
exit /b 1

:none
echo d.bat: there is no out\dedup.bat, so there is nothing to undo
exit /b 2
