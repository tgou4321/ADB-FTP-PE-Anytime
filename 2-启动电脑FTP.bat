@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 启动电脑FTP by土狗
setlocal EnableExtensions EnableDelayedExpansion
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"
set "EXE=%BASE%\bin\anytime_daemon.exe"
set "CTL=%BASE%\bin\anytime_ctl.exe"
set "CONFIG=%BASE%\config.ini"
set "FTP_PORT=2121"
if exist "%CONFIG%" (
    for /f "usebackq tokens=1,* delims==" %%A in ("%CONFIG%") do (
        if /i "%%A"=="FTP_PORT" if not "%%B"=="" set "FTP_PORT=%%B"
    )
)
if not exist "%EXE%" (
    echo 未找到 bin\anytime_daemon.exe喵~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
if not exist "%CTL%" (
    echo 未找到 bin\anytime_ctl.exe喵~
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
"%CTL%" --ping >nul 2>nul
if errorlevel 1 (
echo.
    echo 守护程序未运行，正在启动全部服务...喵~
    call "%BASE%\4-重启服务.bat" --no-pause
    if errorlevel 1 (
        if /i not "%~1"=="--no-pause" pause >nul
        exit /b 1
    )
echo.
    echo 电脑端 FTP 与手机盘服务已启动喵~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 0
)
echo.
echo 正在启动电脑端 FTP...喵~
"%CTL%" --start-ftp >nul 2>nul
if errorlevel 1 (
echo.
    echo 错误：电脑端 FTP 启动失败，请查看 logs\daemon.log喵~
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
set "FTP_OK=0"
for /L %%I in (1,1,10) do (
    if "!FTP_OK!"=="0" (
        "%CTL%" --check-port !FTP_PORT! >nul 2>nul
        if not errorlevel 1 set "FTP_OK=1"
    )
    if "!FTP_OK!"=="0" ping -n 2 127.0.0.1 >nul
)
echo.
if "%FTP_OK%"=="1" (
    echo 电脑端 FTP 已启动：端口 %FTP_PORT%喵~
) else (
    echo 警告：FTP 端口 %FTP_PORT% 暂未就绪，请查看 logs\daemon.log喵~
)
if exist "%BASE%\scripts\refresh_ftp_info.ps1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\refresh_ftp_info.ps1" -BaseDir "%BASE%" >nul 2>nul
)

if /i not "%~1"=="--no-pause" pause >nul
exit /b 0