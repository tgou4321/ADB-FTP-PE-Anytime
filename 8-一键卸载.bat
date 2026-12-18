@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 一键卸载 by土狗
setlocal EnableExtensions EnableDelayedExpansion
set "BASE=%~dp0"
if "%BASE:~-1%"=="\" set "BASE=%BASE:~0,-1%"
cls
echo.
echo ============================================================
echo.
echo   ADB-FTP PE Anytime - 一键卸载 by土狗
echo.
echo ============================================================
echo.
echo   将会停止全部服务、移除守护任务，并卸载本项目安装的 WinFsp 驱动喵~
echo.
echo   项目文件夹、配置和所有文件都会完整保留，不会自动删除喵~
echo.
echo   卸载后电脑环境会恢复到安装前状态（系统原本已有的 WinFsp 会保留）喵~
echo.
echo   以后想继续使用，直接运行 0-一键使用.bat 即可重新安装驱动并恢复，无需重新配置喵~
echo.
echo   如果需要卸载 WinFsp，会弹出管理员确认框，请点“是”喵~
echo.
echo   手机里的 APK/模块不会被自动卸载，需要时请在手机上自行处理喵~
echo.
echo   输入 Y 确认卸载，直接回车或其他内容取消喵~
echo.
set /p "CONFIRM=确认执行请输入 Y（回车取消）："
echo.
if /i not "%CONFIRM%"=="Y" (
    echo 已取消，未做任何修改喵~
    echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 0
)
if not exist "%BASE%\scripts\uninstall.ps1" (
    echo 未找到 scripts\uninstall.ps1，无法继续喵~
    echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo 正在执行一键卸载，请稍候喵~
echo.
powershell -NoProfile -ExecutionPolicy Bypass -File "%BASE%\scripts\uninstall.ps1" -BaseDir "%BASE%"
if errorlevel 1 (
    echo.
    echo 卸载失败，项目文件和配置已保留，请查看上方提示喵~
    echo.
    if /i not "%~1"=="--no-pause" pause >nul
    exit /b 1
)
echo.
echo 一键卸载已完成，服务与守护任务已停止，驱动已按安装标记处理喵~
echo.
echo 项目文件夹、配置和全部工具已完整保留喵~
echo.
echo 以后直接运行 0-一键使用.bat 即可重新安装驱动并恢复使用喵~
echo.
if /i not "%~1"=="--no-pause" (
    echo 按任意键关闭窗口喵~
    echo.
    pause >nul
)
exit /b 0
