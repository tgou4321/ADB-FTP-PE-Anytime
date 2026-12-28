@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 重启服务 by土狗
setlocal EnableExtensions EnableDelayedExpansion
if /i "%~1"=="--no-pause" set "ADBFP_NONINTERACTIVE=1"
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
    echo 未找到 bin\anytime_daemon.exe，无法启动服务喵~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
if not exist "%CTL%" (
    echo 未找到 bin\anytime_ctl.exe，无法启动服务喵~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo 正在检查 WinFsp 驱动...喵~
powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\ensure_winfsp.ps1" -BaseDir "%BASE%"
if errorlevel 1 (
    echo 警告：WinFsp 不可用，手机盘挂载可能失败；FTP 仍会尝试启动喵~
)
echo.
echo 正在停止旧服务与旧进程...喵~
powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\stop_all.ps1" -BaseDir "%BASE%" >nul
if errorlevel 1 (
    echo 警告：停止旧服务时出现问题，将继续尝试重启喵~
)
echo.
echo 正在注册并启动守护任务...喵~
powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\install_guard.ps1" -BaseDir "%BASE%" -Start
if errorlevel 1 (
    echo 错误：守护任务注册或启动失败喵~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo.
if exist "%BASE%\scripts\ensure_firewall.ps1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\ensure_firewall.ps1" -BaseDir "%BASE%"
)

echo 等待守护程序就绪...喵~
"%CTL%" --wait-ready 25
if errorlevel 1 (
    echo 错误：守护程序未在限定时间内就绪，请查看 logs\daemon.log喵~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo.
echo 等待电脑端 FTP 就绪...喵~
set "FTP_OK=0"
for /L %%I in (1,1,15) do (
    if "!FTP_OK!"=="0" (
        "%CTL%" --check-port !FTP_PORT! >nul 2>nul
        if not errorlevel 1 set "FTP_OK=1"
    )
    if "!FTP_OK!"=="0" ping -n 2 127.0.0.1 >nul
)
echo.
if "%FTP_OK%"=="1" (
    echo 电脑端 FTP 已就绪：端口 %FTP_PORT%喵~
) else (
    echo 警告：电脑端 FTP 端口 %FTP_PORT% 暂未就绪，请查看 logs\daemon.log喵~
)
echo.
if exist "%BASE%\scripts\refresh_ftp_info.ps1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\refresh_ftp_info.ps1" -BaseDir "%BASE%" >nul 2>nul
)

echo 等待手机盘挂载...喵~
set "MNT_OK=0"
for /L %%I in (1,1,10) do (
    if "!MNT_OK!"=="0" (
        if exist "%BASE%\data\mounts_status.txt" (
            findstr /C:"|mounted" "%BASE%\data\mounts_status.txt" >nul 2>nul
            if not errorlevel 1 set "MNT_OK=1"
        )
    )
    if "!MNT_OK!"=="0" ping -n 2 127.0.0.1 >nul
)
echo.
if "%MNT_OK%"=="1" (
    echo 手机盘已挂载，盘符和名称可在资源管理器“此电脑”中查看喵~
) else (
    echo 当前暂无已挂载设备，连接后会自动加入并挂载喵~
)
echo.
if exist "%BASE%\scripts\push_legacy_module.ps1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\push_legacy_module.ps1" -BaseDir "%BASE%" -AdbPath "%BASE%\tools\platform-tools\adb.exe"
)
echo.
echo 服务已启动喵~
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0