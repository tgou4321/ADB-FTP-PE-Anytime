@echo off
setlocal EnableExtensions
cd /d "%~dp0"

set "EXTRA="
set "NOPAUSE=0"
:parse
if "%~1"=="" goto run
if /i "%~1"=="--stop" (
    set "EXTRA=%EXTRA% -StopRunning"
    shift
    goto parse
)
if /i "%~1"=="--package" (
    set "EXTRA=%EXTRA% -Package"
    shift
    goto parse
)
if /i "%~1"=="--all" (
    set "EXTRA=%EXTRA% -StopRunning -Package"
    shift
    goto parse
)
if /i "%~1"=="--release" (
    set "EXTRA=%EXTRA% -Release"
    shift
    goto parse
)
if /i "%~1"=="--no-pause" (
    set "NOPAUSE=1"
    shift
    goto parse
)
echo Unknown option: %~1
exit /b 2

:run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\build_program.ps1"%EXTRA%
set "RC=%ERRORLEVEL%"
echo.
if "%RC%"=="0" (
    echo Build finished.
) else (
    echo Build failed with exit code %RC%.
)
if "%NOPAUSE%"=="0" pause
exit /b %RC%