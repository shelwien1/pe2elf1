@echo off
rem  Makes the files again that cj.bat has replaced, so that out\ is as it was.  The
rem  .dif files have to be as cj.bat left them: unpack them first.
setlocal
set errorlevel=

if not exist out\dedup.bat goto none
call out\dedup.bat d
@echo off
set r=%errorlevel%
if exist out\*.dif goto left
del out\dedup.bat
if %r%==0 exit /b 0
echo dj.bat: some .dif files are missing, see above.  Either cj.bat did not get to
echo make them, and the files are still there, or they are lost.
exit /b 1

:left
echo dj.bat: there were errors, see above.  These .dif files and out\dedup.bat are kept.
exit /b 1

:none
echo dj.bat: there is no out\dedup.bat, so there is nothing to undo
exit /b 2
