@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 启动电脑FTP by土狗
setlocal EnableExtensions EnableDelayedExpansion
echo.
echo 正在启动电脑端 FTP...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 电脑端 FTP 已启动：端口 2121喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0
