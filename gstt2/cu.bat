@echo off
rem cu.bat archive [way ...]: decodes the archive on OpenCL device 0 with
rem bk_code as NVIDIA's driver builds it, then as other compilers build it
rem from the same source, and compares their speed and output.  Ways:
rem   nvcc     nvcc (its device code is always fully optimized; -O is the host's)
rem   clang    clang -O3
rem   clangnu  clang -O3 -fno-unroll-loops (the source's own unroll pragmas only)
rem   clang2   clang -O2
rem default: nvcc clang clangnu; "both": nvcc clang.  NVCC_OPT and CLANG_OPT
rem add options to every nvcc or clang build.  Run it in the directory of
rem the archive (and of the kernel cache, -K cl); its files go there.  gstt2
rem writes each bk_code it builds to cu_src\SHAPE.cl (GSTT2_CL_EXT); each way
rem makes cu_WAY\SHAPE.ptx of it (nvcc with tools\clcuda.h, clang with
rem tools\clnvptx.h), which gstt2 loads in place of the driver's.  Each way
rem decodes twice; the logs are cu_drv1.txt, cu_drv2.txt, cu_nvcc1.txt and
rem so on.  Settings, with their defaults: GSTT2_EXE (gstt2.exe beside this
rem file, else gstt.exe there), GSTT2_OPT (-K cl), CUDA (C:\CUDA_13_0), VS
rem (C:\VS2022, nvcc's host compiler), CLANG (gc.bat's:
rem C:\clangN10x\bin\clang.exe, else clang++.exe there), ARCH (sm_86).
rem With set GSTT2_CL_PROF=1 the logs have each kernel's profile.
setlocal
if "%~1"=="" echo usage: cu.bat archive [nvcc clang clangnu clang2]& exit /b 1
set "arc=%~1"
set "ways="
:args
shift
if "%~1"=="" goto argsdone
set "ways=%ways% %~1"
goto args
:argsdone
if not defined ways set "ways= nvcc clang clangnu"
if /i "%ways%"==" both" set "ways= nvcc clang"
if not defined GSTT2_EXE set "GSTT2_EXE=%~dp0gstt2.exe"
if not exist "%GSTT2_EXE%" if exist "%~dp0gstt.exe" set "GSTT2_EXE=%~dp0gstt.exe"
if not defined GSTT2_OPT set "GSTT2_OPT=-K cl"
if not defined CUDA set "CUDA=C:\CUDA_13_0"
if not defined VS set "VS=C:\VS2022"
if not defined CLANG set "CLANG=C:\clangN10x\bin\clang.exe"
if not exist "%CLANG%" if exist "C:\clangN10x\bin\clang++.exe" set "CLANG=C:\clangN10x\bin\clang++.exe"
if not defined ARCH set "ARCH=sm_86"
set "tools=%~dp0tools"
if not exist "%GSTT2_EXE%" echo cu.bat: no %GSTT2_EXE%& exit /b 1
if not exist "%arc%" echo cu.bat: no %arc%& exit /b 1
echo cu.bat: %GSTT2_EXE% d -d 0 -v %GSTT2_OPT% %arc%; ways:%ways%
for %%r in (drv%ways%) do del /q cu_%%r1.txt cu_%%r2.txt cu_%%r.out 2>nul

rem the driver's kernels; gstt2 writes their sources
if not exist cu_src mkdir cu_src
del /q cu_src\*.ptx 2>nul
set "GSTT2_CL_EXT=cu_src"
call :decode drv
if not exist cu_src\*.cl echo cu.bat: gstt2 wrote no source to cu_src (not NVIDIA's OpenCL, or an old gstt2)& exit /b 1
for %%w in (%ways%) do call :way %%w

echo.
for %%r in (drv%ways%) do if exist cu_%%r1.txt (
  echo == %%r
  findstr /c:"MB/s" /c:"bk_code W" /c:"GSTT2_CL_EXT" /c:"from cu_" /c:"host runs" cu_%%r1.txt cu_%%r2.txt
)
exit /b 0

rem one way (%1): its PTX, then its decodes
:way
set "w=%1"
set "cc="
if not exist cu_%w% mkdir cu_%w%
del /q cu_%w%\*.ptx cu_%w%\*.cl 2>nul
if /i "%w%"=="nvcc" call :nvcc
if /i "%w%"=="clang" set "copt=-O3"& call :clang
if /i "%w%"=="clangnu" set "copt=-O3 -fno-unroll-loops"& call :clang
if /i "%w%"=="clang2" set "copt=-O2"& call :clang
if not defined cc echo cu.bat: %w%: not a way (nvcc, clang, clangnu, clang2)& exit /b 0
if not exist cu_%w%\*.ptx echo %w%: no PTX, nothing to time& exit /b 0
set "GSTT2_CL_EXT=cu_%w%"
call :decode %w%
exit /b 0

:nvcc
set "cc=nvcc"
if not exist "%CUDA%\bin\nvcc.exe" echo cu.bat: no %CUDA%\bin\nvcc.exe& exit /b 0
where cl.exe >nul 2>nul || call :vs || exit /b 0
for %%f in (cu_src\*.cl) do (
  echo %w%: %%~nf
  "%CUDA%\bin\nvcc.exe" -arch=%ARCH% -ptx %NVCC_OPT% -x cu -include "%tools%\clcuda.h" -o "cu_%w%\%%~nf.ptx" "%%f"
)
exit /b 0

:clang
set "cc=clang"
if not exist "%CLANG%" echo cu.bat: no %CLANG%& exit /b 0
for %%f in (cu_src\*.cl) do (
  echo %w%: %%~nf
  "%CLANG%" -target nvptx64-nvidia-nvcl -Xclang -target-cpu -Xclang %ARCH% -Xclang -cl-ext=+cl_khr_int64_base_atomics -x cl -cl-std=CL1.2 %copt% %CLANG_OPT% -S -include "%tools%\clnvptx.h" -o "cu_%w%\%%~nf.ptx" "%%f"
)
exit /b 0

rem two decodes (%1: drv or a way), compared with the driver's output
rem (the log says "from cu_..." for each kernel that came from a PTX)
:decode
for %%i in (1 2) do "%GSTT2_EXE%" d -d 0 -v %GSTT2_OPT% "%arc%" cu_%1.out >cu_%1%%i.txt 2>&1
findstr /c:"the host runs the bank instead" cu_%1?.txt >nul && echo %1: the HOST decoded (the device failed or decoded wrong; cu_%11.txt says)
findstr /c:"does not build" cu_%1?.txt >nul && echo %1: a PTX did NOT BUILD, the driver built that kernel (cu_%11.txt says)
if "%1"=="drv" exit /b 0
fc /b cu_drv.out cu_%1.out >nul
if errorlevel 1 (echo %1: the output DIFFERS from the driver's) else echo %1: the same output as the driver's
exit /b 0

rem nvcc's host compiler: the environment of Visual Studio's vcvars64.bat
:vs
for %%v in ("%VS%\VC\Auxiliary\Build\vcvars64.bat" "%VS%\Community\VC\Auxiliary\Build\vcvars64.bat" "%VS%\Professional\VC\Auxiliary\Build\vcvars64.bat" "%VS%\Enterprise\VC\Auxiliary\Build\vcvars64.bat" "%VS%\BuildTools\VC\Auxiliary\Build\vcvars64.bat") do if exist %%v (call %%v >nul& exit /b 0)
echo cu.bat: no vcvars64.bat under %VS% (nvcc needs cl.exe); set VS=...
exit /b 1
