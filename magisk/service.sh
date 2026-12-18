#!/system/bin/sh
# ADB-FTP PE Anytime by土狗 - 开机启动无线 ADB 5555 并拉起守护进程
MODDIR=${0%/*}

# 清理之前临时放在 service.d 里的单次脚本，避免和本模块重复启动 adbd
rm -f /data/adb/service.d/anytime_adb_5555.sh 2>/dev/null

(
  i=0
  while [ "$(getprop sys.boot_completed)" != "1" ] && [ $i -lt 120 ]; do
    sleep 1
    i=$((i + 1))
  done
  sleep 15
  # WebUI 里关闭过无线 ADB 时，开机不自动打开，并确保端口保持关闭
  if [ -f "$MODDIR/adb_off" ]; then
    sh "$MODDIR/control.sh" off >/dev/null 2>&1
    exit 0
  fi
  sh "$MODDIR/control.sh" on >/dev/null 2>&1
) >/dev/null 2>&1 &
exit 0