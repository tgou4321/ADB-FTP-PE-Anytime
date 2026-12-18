@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 一键备份 by土狗
setlocal EnableExtensions EnableDelayedExpansion
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"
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
if not exist "%BASE%\scripts\backup_project.ps1" (
    echo 未找到 scripts\backup_project.ps1，无法备份喵~
    echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo 正在执行一键备份，请稍候喵~
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\backup_project.ps1" -BaseDir "%BASE%"
if errorlevel 1 (
    echo.
    echo 备份失败，原项目文件未被修改，请查看上方提示喵~
    echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo.
echo 一键备份已完成喵~
echo.
if /i not "%~1"=="--no-pause" (
    echo 按任意键关闭窗口喵~
    echo.
    pause >nul
)
exit /b 0