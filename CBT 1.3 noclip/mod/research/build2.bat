@echo off
rem build probe2: wrapper around ..\build.bat
call "%~dp0..\build.bat" "%~dp0probe2.cpp" "%~dp0probe2.dll"
