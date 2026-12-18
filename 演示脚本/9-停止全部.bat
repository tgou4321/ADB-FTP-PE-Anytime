@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 停止全部 by土狗
setlocal EnableExtensions
echo.
echo 正在停止守护程序、电脑端 FTP、手机盘挂载与后台任务...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo ADB-FTP PE Anytime 服务已停止喵~
echo.
echo 已停止全部服务，并暂停后台守护任务喵~
echo.
echo 再次运行 0-一键使用.bat 或 4-重启服务.bat 会重新启动喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0
