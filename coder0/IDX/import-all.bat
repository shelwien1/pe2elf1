@echo off

rar a -m5 -mdg -s -r- -ag idx_ *.idx

rem opt.pl/optv.pl write export.!!! where they run (the coder0 directory);
rem the export.!!! in this directory is an old one
set f=%1
if (%f%)==() set f=..\export.!!!
if not exist %f% (echo no export file %f%& exit /b 1)

for %%a in (*.idx) do (
  perl import.pl %%a %f% > %%a.tmp
  move /y %%a.tmp %%a
)
