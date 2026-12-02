@echo off
rem Installs or updates the CarPlay arrows + map in the cluster and HUD on the head unit.
rem Runs ./install.sh in WSL (Windows Subsystem for Linux), as root there (so missing Linux tools install without a password).
rem WSL distro: "CarPlay" if it exists, else the default one; to choose: set WSL_DISTRO=<name> before running.
rem Without WSL or without a Linux distro it offers to install WSL with Ubuntu first.
setlocal
cd /d "%~dp0"
where wsl.exe >nul 2>&1 || goto nowsl
set "D="
if defined WSL_DISTRO (set "D=-d %WSL_DISTRO%") else (wsl.exe -d CarPlay -u root -- true >nul 2>&1 && set "D=-d CarPlay")
wsl.exe %D% -u root -- true >nul 2>&1 || goto nowsl
wsl.exe %D% -u root --cd "%~dp0." -- sh ./install.sh %*
set "RC=%ERRORLEVEL%"
echo.
pause
exit /b %RC%

:nowsl
echo This needs WSL (Windows Subsystem for Linux) with a Linux distro, and this computer does not have it yet.
choice /c YN /m "Install WSL with Ubuntu now (Windows asks for administrator approval)"
if errorlevel 2 (echo Nothing installed. & pause & exit /b 1)
powershell -NoProfile -Command "Start-Process wsl.exe -ArgumentList '--install','-d','Ubuntu' -Verb RunAs -Wait"
echo.
echo WSL with Ubuntu is being installed. When it has finished:
echo   1. restart Windows if it asks,
echo   2. let the Ubuntu window finish and choose a Linux user name and password,
echo   3. run %~nx0 again - it then installs the remaining tools by itself.
pause
exit /b 0
