@echo off

rem g.bat -- MinGW build of coder0i.  MOD\ is generated from IDX\ on every
rem build (needs perl); remove the colon of ":goto skip" to use MOD\ as it is.
rem No floating-point options: the coder has no floating point, and every build
rem writes the same stream.

:goto skip

for %%a in (IDX\*.idx) do ( 
  if %%~pna.idx==%%~pnxa (
    set IDX_NOCONST=1
    perl IDX/idx2inc.pl %%a 0 >nul
    move /y "%%~pna_*.inc" MOD/
  )
)

:skip

set gcc=C:\MinGWG20x\bin\g++.exe -march=haswell
set path=%gcc%\..\

del coder0i.exe

%gcc% -s -std=gnu++26 -O3 -DNDEBUG -fomit-frame-pointer -fno-stack-protector -fno-rtti -fno-exceptions -static coder0i.cpp -o coder0i.exe
