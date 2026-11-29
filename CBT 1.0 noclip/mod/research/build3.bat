@echo off
rem build probe3: wrapper around ..\build.bat
call "%~dp0..\build.bat" "%~dp0probe3.cpp" "%~dp0probe3.dll"
