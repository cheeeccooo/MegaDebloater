@echo off
rem Configura (la prima volta) e compila MegaDebloater, da qualsiasi terminale: carica da se' l'ambiente di MSVC a 64 bit.
rem   build.cmd [release^|debug]                    compila (se non dici quale: release)
rem   build.cmd [release^|debug] prove              compila e lancia le prove
rem   build.cmd [release^|debug] avvia [opzioni]    compila e apre il programma
rem   build.cmd setup                              compila e crea build\MegaDebloater-Setup.exe (vuole Inno Setup)
rem Il programma finisce in build\Release o build\Debug, le cartelle di lavoro di CMake in build\cmake.
setlocal
set "ROOT=%~dp0"
set "CONFIG=Release"
if /i "%~1"=="release" (
  shift /1
) else if /i "%~1"=="debug" (
  set "CONFIG=Debug"
  shift /1
)
set "TREE=%ROOT%build\cmake\%CONFIG%"
set "OUT=%ROOT%build\%CONFIG%"
set "WHAT=%~1"
if not defined WHAT goto :build
for %%w in (prove avvia setup) do if /i "%WHAT%"=="%%w" goto :known
echo Non conosco "%WHAT%": build.cmd [release^|debug] [prove^|avvia^|setup]
exit /b 1
:known
if /i "%WHAT%%CONFIG%"=="setupDebug" (
  echo Il Setup si fa solo in release: build.cmd setup
  exit /b 1
)

:build
if defined VCToolsInstallDir goto :compile
set "VSINSTALL="
for /f "usebackq delims=" %%v in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2^>nul`) do set "VSINSTALL=%%v"
if not defined VSINSTALL (
  echo Manca il compilatore C++: installa i Build Tools for Visual Studio, con MSVC x64 e CMake
  exit /b 1
)
call "%VSINSTALL%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 -no_logo || exit /b 1

:compile
pushd "%ROOT%"
if not exist "%TREE%\CMakeCache.txt" cmake --preset %CONFIG% || exit /b 1
rem Al massimo 4 processi, per non rallentare il PC
if not defined MEGADEBLOATER_JOBS set "MEGADEBLOATER_JOBS=4"
cmake --build "%TREE%" --parallel %MEGADEBLOATER_JOBS% || exit /b 1
popd

if not defined WHAT exit /b 0
if /i "%WHAT%"=="setup" goto :setup
if /i "%WHAT%"=="prove" ctest --test-dir "%TREE%" --output-on-failure
if /i "%WHAT%"=="avvia" start "" "%OUT%\MegaDebloater.exe" %2 %3 %4 %5 %6 %7 %8 %9
exit /b %errorlevel%

:setup
set "ISCC="
for %%d in ("%ProgramFiles(x86)%" "%ProgramFiles%" "%LOCALAPPDATA%\Programs") do if exist "%%~d\Inno Setup 6\ISCC.exe" set "ISCC=%%~d\Inno Setup 6\ISCC.exe"
if not defined ISCC (
  echo Manca Inno Setup: winget install JRSoftware.InnoSetup
  exit /b 1
)
rem La versione sta solo in CMakeLists.txt
for /f "tokens=2" %%v in ('findstr /r /c:"^    VERSION " "%ROOT%CMakeLists.txt"') do set "VERSION=%%v"
"%ISCC%" /Qp "/DVersion=%VERSION%" "%ROOT%installer\MegaDebloater.iss"
exit /b %errorlevel%
