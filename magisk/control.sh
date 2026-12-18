#!/system/bin/sh
# ADB-FTP PE Anytime by土狗 - 无线 ADB 开关 / 状态控制
# 用法：sh control.sh on | off | restart | status | toggle
MODDIR=${0%/*}
PORT=5555
OFF="$MODDIR/adb_off"
PIDF="$MODDIR/watchdog.pid"

port_open() {
  if command -v ss >/dev/null 2>&1; then
    ss -ltn 2>/dev/null | grep -q ":$PORT "
  else
    netstat -ltn 2>/dev/null | grep -q ":$PORT "
  fi
}

restart_adbd() {
  setprop ctl.stop adbd 2>/dev/null
  sleep 1
  setprop ctl.start adbd 2>/dev/null
}

watchdog_alive() {
  [ -f "$PIDF" ] || return 1
  pid=$(cat "$PIDF" 2>/dev/null)
  [ -n "$pid" ] || return 1
  kill -0 "$pid" 2>/dev/null
}

start_watchdog() {
  watchdog_alive && return 0
  rm -f "$PIDF"
  nohup sh "$MODDIR/watchdog.sh" >/dev/null 2>&1 &
}

stop_watchdog() {
  if [ -f "$PIDF" ]; then
    pid=$(cat "$PIDF" 2>/dev/null)
    [ -n "$pid" ] && kill "$pid" 2>/dev/null
    sleep 1
    rm -f "$PIDF"
  fi
}

do_on() {
  rm -f "$OFF"
  setprop persist.adb.tcp.port "$PORT"
  setprop service.adb.tcp.port "$PORT"
  if ! port_open; then
    restart_adbd
    i=0
    while [ $i -lt 10 ]; do
      port_open && break
      sleep 0.5
      i=$((i + 1))
    done
  fi
  start_watchdog
}

do_off() {
  touch "$OFF"
  stop_watchdog
  if command -v resetprop >/dev/null 2>&1; then
    resetprop --delete persist.adb.tcp.port 2>/dev/null
  else
    setprop persist.adb.tcp.port "" 2>/dev/null
  fi
  setprop service.adb.tcp.port "" 2>/dev/null
  sleep 0.5
  if port_open; then
    restart_adbd
  fi
}

phone_ip() {
  # 注意：Android 7.x 的 root shell 里没有 awk，这里全部用纯 sh + grep/cut 解析
  ipv4=""
  if command -v ip >/dev/null 2>&1; then
    set -- $(ip -4 addr show wlan0 2>/dev/null | grep 'inet ' | head -n 1)
    if [ "$1" = "inet" ] && [ -n "$2" ]; then
      ipv4=${2%%/*}
    fi
  fi
  if [ -z "$ipv4" ] && command -v ifconfig >/dev/null 2>&1; then
    want=""
    for tok in $(ifconfig wlan0 2>/dev/null); do
      case "$tok" in
        addr:*) ipv4=${tok#addr:}; break ;;
        inet) want=1 ;;
        *)
          if [ -n "$want" ]; then ipv4=${tok%%/*}; break; fi
          ;;
      esac
    done
  fi
  if [ -z "$ipv4" ]; then
    set -- $(ip -4 route get 8.8.8.8 2>/dev/null)
    while [ $# -gt 0 ]; do
      if [ "$1" = "src" ] && [ -n "$2" ]; then ipv4=$2; break; fi
      shift
    done
  fi
  if [ -z "$ipv4" ]; then
    ipv4=$(getprop dhcp.wlan0.ipaddress 2>/dev/null | tr -d '\r\n')
  fi
  echo "$ipv4" | tr -d ' \r\n'
}

pc_info() {
  # 读取电脑端同步过来的连接信息（pc_info.ini），不存在则返回空
  [ -f "$MODDIR/pc_info.ini" ] || return 0
  grep -m1 "^$1=" "$MODDIR/pc_info.ini" 2>/dev/null | tr -d '\r' | cut -d= -f2-
}

do_status() {
  echo "PORT=$PORT"
  if port_open; then echo "PORT_OPEN=1"; else echo "PORT_OPEN=0"; fi
  echo "SERVICE_PORT=$(getprop service.adb.tcp.port)"
  echo "PERSIST_PORT=$(getprop persist.adb.tcp.port)"
  if [ -f "$OFF" ]; then echo "DISABLED=1"; else echo "DISABLED=0"; fi
  if watchdog_alive; then
    echo "WATCHDOG=1"
    echo "WATCHDOG_PID=$(cat "$PIDF" 2>/dev/null)"
  else
    echo "WATCHDOG=0"
    echo "WATCHDOG_PID="
  fi
  echo "ANDROID_RELEASE=$(getprop ro.build.version.release)"
  echo "ANDROID_SDK=$(getprop ro.build.version.sdk)"
  ver=$(grep '^version=' "$MODDIR/module.prop" 2>/dev/null | head -n 1 | cut -d= -f2-)
  echo "MODULE_VERSION=$ver"
  pip=$(phone_ip)
  echo "PHONE_IP=$pip"
  if [ -n "$pip" ]; then echo "PHONE_ADB_ADDR=$pip:$PORT"; else echo "PHONE_ADB_ADDR="; fi
  echo "PC_IP=$(pc_info PC_IP)"
  echo "FTP_PORT=$(pc_info FTP_PORT)"
  echo "FTP_USER=$(pc_info FTP_USER)"
  echo "FTP_PASSWORD=$(pc_info FTP_PASSWORD)"
  echo "PC_INFO_UPDATED=$(pc_info UPDATED)"
}

case "$1" in
  on) do_on ;;
  off) do_off ;;
  restart)
    do_off
    sleep 1
    do_on
    ;;
  toggle)
    if [ -f "$OFF" ]; then do_on; else do_off; fi
    ;;
  status) do_status ;;
  *)
    echo "用法: sh control.sh on|off|restart|status|toggle"
    exit 1
    ;;
esac
exit 0