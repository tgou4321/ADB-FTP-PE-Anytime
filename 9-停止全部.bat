@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 停止全部 by土狗
setlocal EnableExtensions
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"
echo 正在停止守护程序、电脑端 FTP、手机盘挂载与后台任务...喵~
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\stop_all.ps1" -BaseDir "%BASE%"
echo.
if errorlevel 1 (
    echo 警告：停止过程中出现问题，请查看任务管理器确认残留进程喵~
) else (
    echo 已停止全部服务，并暂停后台守护任务喵~
echo.
    echo 再次运行 0-一键使用.bat 或 4-重启服务.bat 会重新启动喵~
)
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0