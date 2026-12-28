@echo off
chcp 936 >nul
color 0A
setlocal EnableExtensions
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"

echo.
echo ============================================================
echo.
echo   ADB-FTP PE Anytime - 电脑端桌面控制台 by土狗
echo.
echo   原生窗口 · 不打开浏览器 · 状态/连接信息/设备/日志一屏看完喵~
echo.
echo ============================================================
echo.

if not exist "%BASE%\bin\anytime_console.exe" (
    echo 未找到 bin\anytime_console.exe，无法启动控制台喵~
    echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)

echo 正在打开桌面控制台喵~
start "" "%BASE%\bin\anytime_console.exe"
timeout /t 2 /nobreak >nul
echo 控制台是独立窗口，关掉窗口只会退出控制台，不影响 FTP 服务喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0