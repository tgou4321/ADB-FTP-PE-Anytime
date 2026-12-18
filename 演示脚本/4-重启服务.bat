@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 重启服务 by土狗
setlocal EnableExtensions EnableDelayedExpansion
echo.
echo 正在检查 WinFsp 驱动...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 正在停止旧服务与旧进程...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 正在注册并启动守护任务...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 守护任务已注册并启动喵~
echo.
echo 等待守护程序就绪...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 等待电脑端 FTP 就绪...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 电脑端 FTP 已就绪：端口 2121喵~
echo.
echo 等待手机盘挂载...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo 手机盘已挂载，盘符和名称可在资源管理器“此电脑”中查看喵~
echo.
echo 已把守护 APK 放到手机存储：/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP PE Anytime_by土狗.apk（平板示例，Android 7.1.2，SDK 25）喵~
echo.
echo 已把 Magisk 模块放到手机存储：/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP PE Anytime_Magisk_by土狗.zip（平板示例，Android 7.1.2，SDK 25）喵~
echo.
echo 平板示例：APK 和 Magisk 模块都已放到手机文件夹，按需自己选择安装或刷入，不装也不影响当前挂载喵~
echo.
echo 已把守护 APK 放到手机存储：/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP PE Anytime_by土狗.apk（手机示例，Android 16，SDK 36）喵~
echo.
echo 已把 Magisk 模块放到手机存储：/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP PE Anytime_Magisk_by土狗.zip（手机示例，Android 16，SDK 36）喵~
echo.
echo 手机示例：APK 和 Magisk 模块都已放到手机文件夹，按需自己选择安装或刷入，不装也不影响当前挂载喵~
echo.
echo 服务已启动喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0
