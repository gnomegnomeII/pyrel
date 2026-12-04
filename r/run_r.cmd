@echo off
setlocal
set "K_PATH=%~dp0src\main"
set "KEXE=%~dp0..\build\k.exe"
if not exist "%KEXE%" set "KEXE=%~dp0..\..\build\k.exe"
"%KEXE%" run "%~dp0src\main\R.k" %* --backend=interp
exit /b %ERRORLEVEL%
