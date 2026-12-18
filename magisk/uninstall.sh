#!/system/bin/sh
# ADB-FTP PE Anytime by土狗 - 卸载清理
MODDIR=${0%/*}
PIDF="$MODDIR/watchdog.pid"
if [ -f "$PIDF" ]; then
  kill "$(cat "$PIDF" 2>/dev/null)" 2>/dev/null
  rm -f "$PIDF"
fi
rm -f "$MODDIR/adb_off" "$MODDIR/watchdog.pid"
setprop persist.adb.tcp.port "" 2>/dev/null
exit 0