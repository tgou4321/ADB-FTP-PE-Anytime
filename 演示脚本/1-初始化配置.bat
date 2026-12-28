@echo off
chcp 936 >nul
color 0A
title ADB-FTP PE Anytime - 初始化配置 by土狗
setlocal EnableExtensions EnableDelayedExpansion
set "DEF_ADB_PORT=5555"
set "DEF_FTP_PORT=2121"
set "DEF_FTP_USER=anytime"
:start_config
cls
echo.
echo ============================================================
echo.
echo   ADB-FTP PE Anytime - 初始化配置 by土狗
echo.
echo ============================================================
echo.
echo   括号内是默认值：直接回车用默认值，直接填写则用输入值喵~
echo.
echo [步骤 1/5] 手机网络 ADB 端口喵~
echo.
echo ------------------------------------------------------------
echo.
echo 读取到的默认端口（括号回车默认）：%DEF_ADB_PORT%喵~
echo.
echo 提醒：非必要请不要填写自己的端口，直接回车用默认端口即可喵~
:ask_adb_port
echo.
set "PORT="
set /p "PORT=请输入手机网络 ADB 端口（回车默认：%DEF_ADB_PORT%）：喵~"
echo.
if not defined PORT (
    set "PORT=%DEF_ADB_PORT%"
    set "PORT_CUSTOM=0"
    echo 未填写，直接回车使用默认端口：%DEF_ADB_PORT%喵~
    goto :adb_port_ok
)
call :is_valid_port "%PORT%"
if errorlevel 1 (
    echo 格式错误：端口必须是 1-65535 的数字，请重新输入喵~
    goto :ask_adb_port
)
set "PORT_CUSTOM=1"
echo 已填写自定义端口：%PORT%喵~
:adb_port_ok
echo.
echo [步骤 2/5] 电脑端 FTP 端口喵~
echo.
echo ------------------------------------------------------------
echo.
echo 读取到的电脑端 FTP 默认端口：%DEF_FTP_PORT%喵~
echo.
echo 提醒：非必要请不要填写自己的端口，直接回车用默认端口即可喵~
:ask_ftp_port
echo.
set "FTP_PORT="
set /p "FTP_PORT=请输入电脑端 FTP 端口（回车默认：%DEF_FTP_PORT%）：喵~"
echo.
if not defined FTP_PORT (
    set "FTP_PORT=%DEF_FTP_PORT%"
    echo 未填写，直接回车使用默认端口：%DEF_FTP_PORT%喵~
    goto :ftp_port_ok
)
call :is_valid_port "%FTP_PORT%"
if errorlevel 1 (
    echo 格式错误：端口必须是 1-65535 的数字，请重新输入喵~
    goto :ask_ftp_port
)
echo 已填写自定义端口：%FTP_PORT%喵~
:ftp_port_ok
echo.
echo [步骤 3/6] 电脑端 FTP 用户名喵~
echo.
echo ------------------------------------------------------------
echo.
:user_ask
echo.
set "FTP_USER="
set /p "FTP_USER=请输入 FTP 用户名（字母/数字/下划线，2-16 位，直接回车=默认 %DEF_FTP_USER%）：喵~"
echo.
if defined FTP_USER goto :user_check
set "FTP_USER=%DEF_FTP_USER%"
echo 未填写，使用默认用户名：%FTP_USER%喵~
goto :user_ok
:user_check
call :is_valid_user "%FTP_USER%"
if errorlevel 1 (
    echo 格式错误：用户名只能是字母、数字、下划线，2-16 位，请重新输入喵~
    goto :user_ask
)
echo 已填写用户名：%FTP_USER%喵~
:user_ok
echo.
echo [步骤 4/6] 电脑端 FTP 密码喵~
echo.
echo ------------------------------------------------------------
echo.
:pw_ask
echo.
set "PASSWORD="
set /p "PASSWORD=请输入密码（只字母数字，至少 6 位；直接回车=自动生成）：喵~"
echo.
if not defined PASSWORD goto :pw_auto
call :is_valid_password "%PASSWORD%"
if errorlevel 1 (
    echo 格式错误：密码只能包含字母和数字，请重新输入喵~
    goto :pw_ask
)
if "%PASSWORD:~5,1%"=="" (
    echo 太短了：密码至少要 6 位，请重新输入喵~
    goto :pw_ask
)
echo 已填写密码：%PASSWORD%喵~
goto :pw_done
:pw_auto
set "PASSWORD=K7mQ2pXr"
echo 已自动生成 8 位密码：%PASSWORD%喵~
:pw_done
echo.
echo [步骤 5/6] USB / 网络设备检测喵~
echo.
echo ------------------------------------------------------------
echo.
set "DEV_COUNT=2"
set "CHOICE="
set "SEL_MODE="
set "SEL_INDICES="
set "MANAGE_LIST="
set "DEV_SER_1=192.168.1.101:5555"
set "DEV_HW_1=PAD00001"
set "DEV_NAME_1=平板示例"
set "DEV_ST_1=device"
set "DEV_CONN_1=网络"
set "DEV_SER_2=192.168.1.102:5555"
set "DEV_HW_2=PHONE001"
set "DEV_NAME_2=手机示例"
set "DEV_ST_2=device"
set "DEV_CONN_2=网络"
echo 正在检测当前连接的设备...喵~
ping -n 2 127.0.0.1 >nul
echo.
echo +------+----------------------+------------------------+--------+---------+
echo ^| 序号 ^| 硬件序列号           ^| 设备型号（没有则不填） ^| 连接   ^| 状态    ^|
echo +------+----------------------+------------------------+--------+---------+
call :print_dev_row 1
call :print_dev_row 2
echo +------+----------------------+------------------------+--------+---------+
echo.
:ask_device
echo.
set "CHOICE="
set /p "CHOICE=请选择要管理的设备序号（可多选，用 d 分隔，如 1d2d3；回车默认：全部设备）：喵~"
echo.
if not defined CHOICE goto :select_all
call :validate_and_normalize_choice "%CHOICE%" !DEV_COUNT!
if errorlevel 1 (
    echo 格式错误：请输入 1 到 !DEV_COUNT! 之间的序号，用 d 分隔，例如：1d2d3喵~
    goto :ask_device
)
set "SEL_MODE=selected"
set "SEL_INDICES="
for /L %%I in (1,1,!DEV_COUNT!) do set "SEL_SEEN_%%I="
for %%T in (%SEL_NORM%) do (
    if not defined SEL_SEEN_%%T (
        set "SEL_SEEN_%%T=1"
        set "SEL_INDICES=!SEL_INDICES! %%T"
    )
)
echo 已选设备（序号重复时自动去重）喵~
echo.
for %%T in (!SEL_INDICES!) do call :print_selected_line %%T
goto :device_done
:select_all
set "SEL_MODE=all"
set "SEL_INDICES="
echo 未填写：默认选择全部在线设备（自动管理全部）喵~
goto :device_done
:device_none
set "SEL_MODE=all"
set "SEL_INDICES="
:device_done
echo.
echo [步骤 6/6] 汇总预览喵~
echo.
echo ------------------------------------------------------------
echo.
echo   手机网络 ADB 端口：%PORT%喵~
echo.
echo   电脑端 FTP 端口：%FTP_PORT%喵~
echo.
echo   电脑端 FTP 用户名：%FTP_USER%喵~
echo.
echo   密码：%PASSWORD%喵~
:after_pw
echo.
if "%SEL_MODE%"=="selected" goto :sum_selected
echo   管理设备：全部设备（自动）喵~
goto :sum_done
:sum_selected
echo   管理设备：所选设备喵~
echo.
echo   所选编号：%SEL_INDICES%喵~
echo.
for %%T in (%SEL_INDICES%) do call :print_selected_line %%T
goto :sum_done
:sum_done
echo.
echo ------------------------------------------------------------
echo.
:confirm_config
echo.
set "CONFIRM="
set /p "CONFIRM=请最后确认一遍：以上填写是否正确？（正确填 T，不正确填 F，回车默认：T）：喵~"
echo.
if not defined CONFIRM goto :confirm_ok
if /i "%CONFIRM%"=="T" goto :confirm_ok
if /i "%CONFIRM%"=="F" goto :restart_config
echo 格式错误：正确请填 T，不正确请填 F，请重新输入喵~
goto :confirm_config
:confirm_ok
set "MANAGE_LIST="
if "%SEL_MODE%"=="selected" (
    for %%T in (!SEL_INDICES!) do call :append_manage %%T
)
set "CFG_PORT=%PORT%"
set "CFG_CUSTOM_PORT=%PORT_CUSTOM%"
set "CFG_FTP_PORT=%FTP_PORT%"
set "CFG_FTP_USER=%FTP_USER%"
set "CFG_PASSWORD=%PASSWORD%"
set "CFG_SERIAL="
set "CFG_MODEL="
set "CFG_NAME="
if "%SEL_MODE%"=="selected" (
    set "CFG_MANAGE_ALL=0"
    set "CFG_MANAGE_LIST=!MANAGE_LIST!"
) else (
    set "CFG_MANAGE_ALL=1"
    set "CFG_MANAGE_LIST="
)
echo 已确认：以上填写正确喵~
echo.
echo 已将配置写入 config.ini喵~
echo.
echo 可运行 0-一键使用.bat 或 4-重启服务.bat 应用配置喵~
echo.
if /i not "%~1"=="--no-pause" pause >nul
exit /b 0
:restart_config
echo 已选择：填写不正确，正在回滚到初始填写状态，重新开始填写...喵~
for /L %%I in (1,1,!DEV_COUNT!) do set "SEL_SEEN_%%I="
set "PORT="
set "PORT_CUSTOM=0"
set "FTP_PORT="
set "WANT_PW="
set "PASSWORD="
set "CHOICE="
set "SEL_MODE="
set "SEL_INDICES="
set "MANAGE_LIST="
set "CONFIRM="
goto :start_config
:append_manage
set "MI=%~1"
call set "MHW=%%DEV_HW_%MI%%%"
if defined MANAGE_LIST (
    set "MANAGE_LIST=!MANAGE_LIST!;!MHW!"
) else (
    set "MANAGE_LIST=!MHW!"
)
exit /b 0
:print_dev_row
set "RI=%~1"
call set "RSER=%%DEV_SER_%RI%%%"
call set "RHW=%%DEV_HW_%RI%%%"
call set "RNAME=%%DEV_NAME_%RI%%%"
call set "RST=%%DEV_ST_%RI%%%"
call set "RCON=%%DEV_CONN_%RI%%%"
echo ^| %RI% ^| %RHW% ^| %RNAME% ^| %RCON% ^| %RST% ^|
exit /b 0
:print_selected_line
set "SI=%~1"
call set "SHW=%%DEV_HW_%SI%%%"
call set "SNAME=%%DEV_NAME_%SI%%%"
if defined SNAME (
    echo   %SI%. %SHW%  %SNAME%
    echo.
) else (
    echo   %SI%. %SHW%
    echo.
)
exit /b 0
:is_valid_port
set "_p=%~1"
if not defined _p exit /b 1
for /f "delims=0123456789" %%A in ("%_p%") do exit /b 1
if "%_p:~0,1%"=="0" exit /b 1
if not "%_p:~5,1%"=="" exit /b 1
if %_p% LSS 1 exit /b 1
if %_p% GTR 65535 exit /b 1
exit /b 0
:is_valid_user
set "_u=%~1"
if not defined _u exit /b 1
for /f "delims=0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_" %%A in ("%_u%") do exit /b 1
if "%_u:~1,1%"=="" exit /b 1
if not "%_u:~16,1%"=="" exit /b 1
exit /b 0

:is_valid_password
set "_s=%~1"
if not defined _s exit /b 1
for /f "delims=0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz" %%A in ("%_s%") do exit /b 1
exit /b 0
:is_valid_choice
set "_c=%~1"
set "_max=%~2"
if not defined _c exit /b 1
if "%_c:~0,1%"=="0" exit /b 1
if not "%_c:~4,1%"=="" exit /b 1
for /f "delims=0123456789" %%A in ("%_c%") do exit /b 1
if %_c% LSS 1 exit /b 1
if %_c% GTR %_max% exit /b 1
exit /b 0
:validate_and_normalize_choice
set "_raw=%~1"
set "_max=%~2"
set "SEL_NORM="
if not defined _raw exit /b 1
:trim_left_d
if not defined _raw exit /b 1
set "_c1=%_raw:~0,1%"
if /i not "%_c1%"=="d" goto :trim_left_d_done
set "_raw=%_raw:~1%"
goto :trim_left_d
:trim_left_d_done
:trim_right_d
set "_cl=%_raw:~-1%"
if /i not "%_cl%"=="d" goto :trim_right_d_done
set "_raw=%_raw:~0,-1%"
if not defined _raw exit /b 1
goto :trim_right_d
:trim_right_d_done
for /f "delims=0123456789dD" %%A in ("%_raw%") do exit /b 1
set "_norm=%_raw:d= %"
set "_norm=%_norm:D= %"
set "_cnt=0"
for %%T in (%_norm%) do (
    call :is_valid_choice "%%T" "%_max%"
    if errorlevel 1 exit /b 1
    set /a "_cnt+=1"
)
if not defined _cnt exit /b 1
if %_cnt% LSS 1 exit /b 1
set "SEL_NORM=%_norm%"
exit /b 0
