@echo off
rem build probe4: wrapper around ..\build.bat
call "%~dp0..\build.bat" "%~dp0probe4.cpp" "%~dp0probe4.dll"
