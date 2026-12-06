@echo off
rem Builds MegaDebloater and runs the unit tests.
rem Usage: build.cmd [release|debug]   (default: release)
rem Works from any terminal: it loads the MSVC x64 environment of the Build Tools by itself.

setlocal
set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=release"

if defined VCToolsInstallDir goto :build

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo [build] vswhere.exe non trovato: installa i Build Tools for Visual Studio.
    exit /b 1
)
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSINSTALL=%%i"
if not defined VSINSTALL (
    echo [build] MSVC x64 non trovato nei Build Tools.
    exit /b 1
)
call "%VSINSTALL%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo
if errorlevel 1 exit /b 1

:build
cd /d "%~dp0"
cmake --preset %PRESET% || exit /b 1
cmake --build --preset %PRESET% || exit /b 1
ctest --preset %PRESET% || exit /b 1
echo.
echo [build] Pronto: build\%PRESET%\MegaDebloater.exe
