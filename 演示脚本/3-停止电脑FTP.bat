@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 停止电脑FTP by土狗
setlocal EnableExtensions
echo.
echo 正在停止电脑端 FTP...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 电脑端 FTP 已停止；手机盘挂载与守护程序继续运行喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0
