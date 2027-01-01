@echo off

set path=C:\VC\link64
rem C:\VC2019\bin\amd64;
set LIB=C:\VC2019\lib\amd64;C:\VC2019\sdk\Lib\x64;C:\VC2019\ucrt\x64
set INCLUDE=

set incs=-DSTRICT -DNDEBUG -DWIN32 -D_WIN32 -I../Lib3 ^
-D_CRT_SECURE_NO_WARNINGS ^
-D_CRT_SECURE_NO_DEPRECATE ^
-D_CRT_DISABLE_PERFCRIT_LOCKS ^
-D_CRT_NONSTDC_NO_DEPRECATE ^
-D_SECURE_SCL=0 ^
-D_ITERATOR_DEBUG_LEVEL=0 ^
-D_SECURE_SCL_THROWS=0 ^
-D_HAS_ITERATOR_DEBUGGING=0 ^
-DCOMMON_SKIP_BSF ^
-DWIN32_LEAN_AND_MEAN ^
-nostdlibinc -nostdinc++ ^
-isystem "C:/clangN10x/lib/clang/23/include" ^
-isystem "C:/VC2019/include" -isystem "C:/VC2019/sdk/include" -isystem "C:/VC2019/ucrt/include"

set opts=-fomit-frame-pointer -fno-stack-protector -fno-stack-check -fgnu-keywords -fstrict-aliasing ^
-Wmsvc-not-found -Wno-nonportable-include-path -Wno-pragma-pack -Wno-ignored-pragma-intrinsic ^
-Wno-ignored-attributes -Wno-expansion-to-defined

set targ=skylake
set arch=-march=%targ% -mtune=%targ% -fms-compatibility -fms-compatibility-version=19 -fms-extensions -Wno-ignored-attributes -m64

set gcc=C:\clangM10x\bin\clang++.exe
set gcc=C:\clangN10x\bin\clang++.exe

del *.exe *.o

set VS2017INSTALLDIR=
set VS140COMNTOOLS=

copy /b C:\VC2019\bin\amd64\link.exe .

rem ---------------------------------------------------------------------------
rem One translation unit: gstt2.cpp includes the .inc files.
rem No -Ofast/-ffast-math: the trainer simulates the weights' integer grid,
rem and IEEE rounding keeps it close to the host's.  The coded stream does not depend
rem on the compiler (inference is exact integer arithmetic), so archives made
rem by this build and by gc.sh decode on either.
rem OpenCL (gstt2 l, -d N): add the Khronos headers' directory (the one holding
rem CL\cl.h) to incs, e.g. -IC:/OpenCL-Headers; OpenCL.dll is loaded at run
rem time.  Without the headers the build is host-only.
rem ---------------------------------------------------------------------------

%gcc% -std=c++17 -O3 -fno-math-errno -ffp-contract=off -fpermissive -Wno-format ^
  %arch% %incs% %opts% -static gstt2.cpp -o gstt2.exe

rem the decoder alone: one thread, no OpenCL
%gcc% -std=c++17 -O3 -Wno-format %arch% %incs% %opts% -static gstt2dec.cpp -o gstt2dec.exe

rem tensor cores from OpenCL: what builds, whether it is right, its speed
%gcc% -std=c++17 -O2 -Wno-format %arch% %incs% %opts% -static tools/mmabench.cpp -o mmabench.exe

del link.exe

if exist *.o del *.o
