@echo off
rem cu.bat archive [nvcc, clang or both]: decodes the archive on OpenCL device 0
rem with bk_code as NVIDIA's driver builds it, then as nvcc and as clang build
rem it from the same source, and compares their speed and output.  Run it in
rem the directory of the archive (and of the kernel cache, -K cl); its files
rem go there.  gstt2 writes each bk_code it builds to cu_src\SHAPE.cl
rem (GSTT2_CL_EXT); nvcc, with tools\clcuda.h, and clang, with tools\clnvptx.h,
rem make cu_nvcc\SHAPE.ptx and cu_clang\SHAPE.ptx of it, which gstt2 loads
rem in place of the driver's.  Each way decodes twice; the logs are
rem cu_drv1.txt, cu_drv2.txt, cu_nvcc1.txt and so on.  Settings, with their
rem defaults: GSTT2_EXE (gstt2.exe beside this file, else gstt.exe there),
rem GSTT2_OPT (-K cl), CUDA (C:\CUDA_13_0), VS (C:\VS2022, nvcc's host
rem compiler), CLANG (gc.bat's: C:\clangN10x\bin\clang.exe, else clang++.exe
rem there), ARCH (sm_86).
rem With set GSTT2_CL_PROF=1 the logs have each kernel's profile.
setlocal
if "%~1"=="" echo usage: cu.bat archive [nvcc^|clang^|both]& exit /b 1
set "arc=%~1"
set "which=%~2"
if not defined which set "which=both"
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
echo cu.bat: %GSTT2_EXE% d -d 0 -v %GSTT2_OPT% %arc%
del /q cu_drv?.txt cu_nvcc?.txt cu_clang?.txt cu_drv.out cu_nvcc.out cu_clang.out 2>nul

rem the driver's kernels; gstt2 writes their sources
if not exist cu_src mkdir cu_src
del /q cu_src\*.ptx 2>nul
set "GSTT2_CL_EXT=cu_src"
call :decode drv
if not exist cu_src\*.cl echo cu.bat: gstt2 wrote no source to cu_src (not NVIDIA's OpenCL, or an old gstt2)& exit /b 1

if /i "%which%"=="clang" goto clang
if not exist "%CUDA%\bin\nvcc.exe" echo cu.bat: no %CUDA%\bin\nvcc.exe& goto clang
where cl.exe >nul 2>nul || call :vs || goto clang
if not exist cu_nvcc mkdir cu_nvcc
del /q cu_nvcc\*.ptx cu_nvcc\*.cl 2>nul
for %%f in (cu_src\*.cl) do (
  echo nvcc: %%~nf
  "%CUDA%\bin\nvcc.exe" -arch=%ARCH% -ptx -O3 -x cu -include "%tools%\clcuda.h" -o "cu_nvcc\%%~nf.ptx" "%%f"
)
if not exist cu_nvcc\*.ptx echo nvcc: no PTX, nothing to time& goto clang
set "GSTT2_CL_EXT=cu_nvcc"
call :decode nvcc

:clang
if /i "%which%"=="nvcc" goto report
if not exist "%CLANG%" echo cu.bat: no %CLANG%& goto report
if not exist cu_clang mkdir cu_clang
del /q cu_clang\*.ptx cu_clang\*.cl 2>nul
for %%f in (cu_src\*.cl) do (
  echo clang: %%~nf
  "%CLANG%" -target nvptx64-nvidia-nvcl -Xclang -target-cpu -Xclang %ARCH% -Xclang -cl-ext=+cl_khr_int64_base_atomics -x cl -cl-std=CL1.2 -O3 -S -include "%tools%\clnvptx.h" -o "cu_clang\%%~nf.ptx" "%%f"
)
if not exist cu_clang\*.ptx echo clang: no PTX, nothing to time& goto report
set "GSTT2_CL_EXT=cu_clang"
call :decode clang

:report
echo.
for %%r in (drv nvcc clang) do if exist cu_%%r1.txt (
  echo == %%r
  findstr /c:"MB/s" /c:"bk_code W" /c:"GSTT2_CL_EXT" /c:"from cu_" /c:"host runs" cu_%%r1.txt cu_%%r2.txt
)
exit /b 0

rem two decodes (%1: drv, nvcc or clang), compared with the driver's output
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
