@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - Í£Ö¹µçÄÔFTP byÍÁ¹·
setlocal EnableExtensions
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"
set "EXE=%BASE%\bin\anytime_daemon.exe"
set "CTL=%BASE%\bin\anytime_ctl.exe"
if not exist "%EXE%" (
    echo Î´ÕÒµ½ bin\anytime_daemon.exeß÷~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
if not exist "%CTL%" (
    echo Î´ÕÒµ½ bin\anytime_ctl.exeß÷~
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
"%CTL%" --ping >nul 2>nul
if errorlevel 1 (
echo.
    echo ÊØ»¤³ÌÐòÎ´ÔËÐÐ£¬ÎÞÐèÍ£Ö¹ FTPß÷~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 0
)
echo.
echo ÕýÔÚÍ£Ö¹µçÄÔ¶Ë FTP...ß÷~
"%CTL%" --stop-ftp >nul 2>nul
if errorlevel 1 (
echo.
    echo ´íÎó£ºÍ£Ö¹µçÄÔ¶Ë FTP Ê§°Üß÷~
echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo.
echo µçÄÔ¶Ë FTP ÒÑÍ£Ö¹£»ÊÖ»úÅÌ¹ÒÔØÓëÊØ»¤³ÌÐò¼ÌÐøÔËÐÐß÷~
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0