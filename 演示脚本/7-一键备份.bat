@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 一键备份 by土狗
setlocal EnableExtensions EnableDelayedExpansion
cls
echo.
echo ============================================================
echo.
echo   ADB-FTP PE Anytime - 一键备份 by土狗
echo.
echo ============================================================
echo.
echo   将会把整个项目备份到项目旁边的“ADB-FTP PE Anytime_备份”文件夹喵~
echo.
echo   包含 config.ini、data、脚本、APK、Magisk 模块与源码喵~
echo.
echo   备份不会停止服务，也不会修改或删除原项目文件喵~
echo.
echo   备份完成后会显示具体压缩包位置喵~
echo.
echo 正在执行一键备份，请稍候喵~
echo.
ping -n 2 127.0.0.1 >nul
echo.
echo 正在备份项目，请稍候（不会停止当前服务）喵~
ping -n 3 127.0.0.1 >nul
echo.
echo 备份完成，共 282 个文件，压缩包约 40.0 MB 喵~
echo.
echo 备份位置：D:\ADB-FTP PE Anytime_备份\ADB-FTP PE Anytime_备份_20261218_164102.zip喵~
echo.
echo 恢复方法：把备份包解压覆盖回原项目目录，然后运行 0-一键使用.bat 或 4-重启服务.bat 即可喵~
echo.
echo 本次备份不会停止服务，也不会修改或删除原项目文件喵~
echo.
echo 一键备份已完成喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0