#!/system/bin/sh
# ADB-FTP PE Anytime by土狗 - 无线 ADB 轻量守护进程
# 每 20 秒检查一次；WebUI 关闭后自动停止，不占用资源
MODDIR=${0%/*}
PORT=5555
OFF="$MODDIR/adb_off"
PIDF="$MODDIR/watchdog.pid"

if [ -f "$PIDF" ]; then
  old=$(cat "$PIDF" 2>/dev/null)
  if [ -n "$old" ] && [ "$old" != "$$" ] && kill -0 "$old" 2>/dev/null; then
    exit 0
  fi
fi
echo $$ > "$PIDF"

cleanup() {
  [ "$(cat "$PIDF" 2>/dev/null)" = "$$" ] && rm -f "$PIDF"
  exit 0
}
trap cleanup TERM INT HUP

port_open() {
  if command -v ss >/dev/null 2>&1; then
    ss -ltn 2>/dev/null | grep -q ":$PORT "
  else
    netstat -ltn 2>/dev/null | grep -q ":$PORT "
  fi
}

while true; do
  if [ -f "$OFF" ]; then
    sleep 30
    continue
  fi

  need=0
  if [ "$(getprop persist.adb.tcp.port)" != "$PORT" ]; then
    setprop persist.adb.tcp.port "$PORT"
  fi
  if [ "$(getprop service.adb.tcp.port)" != "$PORT" ]; then
    setprop service.adb.tcp.port "$PORT"
    need=1
  fi
  if ! port_open || [ "$(getprop init.svc.adbd)" != "running" ]; then
    need=1
  fi
  if [ "$need" = "1" ]; then
    setprop service.adb.tcp.port "$PORT"
    setprop ctl.stop adbd 2>/dev/null
    sleep 1
    setprop ctl.start adbd 2>/dev/null
    sleep 2
  fi
  sleep 20
done