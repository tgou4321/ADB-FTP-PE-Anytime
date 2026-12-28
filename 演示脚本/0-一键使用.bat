@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 一键使用 by土狗
setlocal EnableExtensions EnableDelayedExpansion
cls
echo.
echo ============================================================
echo.
echo   ADB-FTP PE Anytime - 一键使用 by土狗
echo.
echo   安卓 10-17 通用 · ADB / FTP / 多设备手机盘互通喵~
echo.
echo ============================================================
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
echo ============================================================
echo.
echo   启动完成喵~
echo.
echo   电脑端 FTP：192.168.1.100  端口 2121  用户名 anytime喵~
echo.
echo   FTP 密码：K7mQ2pXr（手机 WebUI 里也能看）喵~
echo.
echo   手机访问电脑：MT 管理器添加 FTP，地址 ftp://192.168.1.100:2121/喵~
echo.
echo   电脑访问手机：资源管理器“此电脑”查看对应设备名称的盘符喵~
echo.
echo   无线 ADB 端口：5555喵~
echo.
echo   当前挂载状态喵~
echo.
echo   PAD00001^|P:^|PAD_SAMPLE^|mounted
echo.
echo   PHONE001^|Q:^|SAMPLE01^|mounted
echo.
echo ============================================================
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0
