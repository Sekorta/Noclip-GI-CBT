@echo off
rem usage: build.bat source.cpp outname.dll
rem Locates Visual Studio through vswhere, so no install path is hardcoded.
setlocal
set "PF86=%ProgramFiles(x86)%"
set "VSWHERE=%PF86%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="
if exist "%VSWHERE%" for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS if exist "%PF86%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%PF86%\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not defined VCVARS (
  echo vcvars64.bat not found - install Visual Studio Build Tools with the C++ workload
  exit /b 1
)
call "%VCVARS%" >nul
cd /d "%~dp0"
rem /utf-8 keeps Russian overlay strings intact regardless of a BOM
cl /nologo /LD /O2 /EHsc /utf-8 /D_CRT_SECURE_NO_WARNINGS %1 /link /out:%2
