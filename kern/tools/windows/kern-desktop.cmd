@echo off
setlocal
rem Starts the KERN desktop simulator in WSL2 from Windows: double-click this file.
rem It expects the WSL clone of kern/DESKTOP.md step 2 (~/kern), built once with
rem tools/desktop-setup.sh. Another folder: set KERN_WSL_DIR=/home/you/other/kern before starting;
rem another WSL distribution than the default: set KERN_WSL_DISTRO=Ubuntu-24.04.
rem The window closes when KERN quits; on an error it stays open so the message can be read.
if "%KERN_WSL_DIR%"=="" set KERN_WSL_DIR=~/kern
set KERN_WSL_D=
if not "%KERN_WSL_DISTRO%"=="" set KERN_WSL_D=-d %KERN_WSL_DISTRO%
wsl.exe %KERN_WSL_D% -e bash -lc "cd %KERN_WSL_DIR%/kern && make -s run"
if errorlevel 1 pause
