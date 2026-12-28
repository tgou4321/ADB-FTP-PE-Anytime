@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 一键使用 by土狗
setlocal EnableExtensions EnableDelayedExpansion
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"
set "CONFIG=%BASE%\config.ini"
cls
echo.
echo ============================================================
echo.
echo   ADB-FTP PE Anytime - 一键使用 by土狗
echo.
echo   安卓 10-17 通用 · ADB / FTP / 多设备手机盘互通喵~
echo.
echo ============================================================
echo.
set "NEED_CONFIG=0"
if not exist "%CONFIG%" set "NEED_CONFIG=1"
if "%NEED_CONFIG%"=="0" (
    findstr /B /C:"CONFIGURED=1" "%CONFIG%" >nul 2>nul || set "NEED_CONFIG=1"
)
if "%NEED_CONFIG%"=="1" (
    echo 首次使用：先完成端口、密码和设备配置喵~
    call "%BASE%\1-初始化配置.bat" --no-pause
    if errorlevel 1 (
        echo 初始化配置失败喵~
        if /i not "%~1"=="--no-pause" pause >nul
        exit /b 1
    )
    cls
echo.
    echo ============================================================
echo.
    echo   ADB-FTP PE Anytime - 一键启动 by土狗
echo.
    echo ============================================================
echo.
)
call "%BASE%\4-重启服务.bat" --no-pause
if errorlevel 1 (
    echo 启动失败喵~
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
set "FTP_PORT=2121"
set "FTP_USER=anytime"
set "FTP_PASSWORD="
set "ADB_PORT=5555"
if exist "%CONFIG%" (
    for /f "usebackq tokens=1,* delims==" %%A in ("%CONFIG%") do (
        if /i "%%A"=="FTP_PORT" if not "%%B"=="" set "FTP_PORT=%%B"
        if /i "%%A"=="FTP_USER" if not "%%B"=="" set "FTP_USER=%%B"
        if /i "%%A"=="FTP_PASSWORD" set "FTP_PASSWORD=%%B"
        if /i "%%A"=="PORT" if not "%%B"=="" set "ADB_PORT=%%B"
    )
)
set "PC_IP="
if exist "%BASE%\data\ftp_info.txt" (
    for /f "usebackq tokens=1,* delims==" %%A in ("%BASE%\data\ftp_info.txt") do (
        if /i "%%A"=="IP" set "PC_IP=%%B"
    )
)
if not defined PC_IP set "PC_IP=电脑局域网IP"
if "%PC_IP%"=="127.0.0.1" set "PC_IP=未取到局域网IP（请重跑一次或检查网络）"
echo.
echo ============================================================
echo.
echo   启动完成喵~
echo.
echo   电脑端 FTP：%PC_IP%  端口 %FTP_PORT%  用户名 %FTP_USER%喵~
echo.
if defined FTP_PASSWORD (
    echo   FTP 密码：%FTP_PASSWORD%（手机 WebUI 里也能看）喵~
) else (
    echo   FTP 密码：未设置，建议运行 1-初始化配置.bat 设一个喵~
)
echo.
echo   手机访问电脑：MT 管理器添加 FTP，地址 ftp://%PC_IP%:%FTP_PORT%/喵~
echo.
echo   电脑访问手机：资源管理器“此电脑”查看对应设备名称的盘符喵~
echo.
echo   无线 ADB 端口：%ADB_PORT%喵~
echo.
echo   当前挂载状态喵~
echo.
if exist "%BASE%\data\mounts_status.txt" (
    for /f "usebackq delims=" %%L in ("%BASE%\data\mounts_status.txt") do (echo   %%L & echo.)
) else (
    echo   暂无状态记录喵~
)
echo.
echo ============================================================
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0