@echo off
rem pjpg's build on Windows with clang (PLAN.md section 3), in the order of
rem jpegdet's gc.bat. pjpg0j.inc and MOD\ are kept in the tree: a plain build
rem needs only the compile step.
rem
rem   gc.bat          compile pjpg.exe
rem   gc.bat fsm      regenerate pjpg0j.inc (needs perl), then compile
rem   gc.bat mod      regenerate MOD\l3 from IDX\ (needs perl), then compile

set CXX=clang++
set FLAGS=-O2 -march=x86-64-v3 -std=c++20 -fwrapv -fno-exceptions -fno-rtti -nostdinc++ -Wno-format -ILib3
set LIBS=-nostdlib++ -static -Wl,--stack,8388608

if "%1"=="mod" (
  for %%f in (nz ne sd bin ctl) do call :gen l3 %%f
  for %%f in (ac ed dc ls ah eh dh) do call :gen l3v %%f
)
if "%1"=="fsm" (
  del pjpg0i.inc pjpg0j.inc 2>nul
  %CXX% -x c++ -std=c++20 -E -P pjpg0.inc -o pjpg0i.inc
  perl coro_fsm.pl
  del pjpg0i.inc
)
%CXX% %FLAGS% -o pjpg.exe pjpg.cpp %LIBS%
goto :eof

rem one family: %1 its IDX directory, %2 the family (shipping form: Const 1)
:gen
perl -pe "s/^Const 0/Const 1/" IDX\%1\%2.idx > IDX\%1\%2-const.idx
pushd IDX\%1
set IDX_NOCONST=0
perl ..\idx2inc.pl %2-const.idx 0 >nul
popd
move /y IDX\%1\%2-const_h.inc MOD\l3\%2_h.inc >nul
move /y IDX\%1\%2-const_p.inc MOD\l3\%2_p.inc >nul
del IDX\%1\%2-const.idx
goto :eof
