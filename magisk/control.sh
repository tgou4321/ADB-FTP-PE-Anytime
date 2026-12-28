#!/system/bin/sh
# ADB-FTP PE Anytime by土狗 - 无线 ADB 开关 / 状态控制
# 用法：sh control.sh on | off | restart | status | toggle
MODDIR=${0%/*}
PORT=5555
OFF="$MODDIR/adb_off"
PIDF="$MODDIR/watchdog.pid"

# 多电脑档案：模块目录只放代码，电脑信息放这里，模块更新不会清掉
DATA_DIR=/data/adb/adbfp_pe_anytime
PCS_DIR="$DATA_DIR/pcs"
SELECTED="$DATA_DIR/selected_pc"
LEGACY_INFO="$MODDIR/pc_info.ini"
ONLINE_SECONDS=600
EXPIRE_SECONDS=1296000

# 0=标准版（adbd 以 shell 运行） 1=ADB Root 版（adbd 以 root 运行）
ADB_ROOT=0
[ -f "$MODDIR/mode.conf" ] && . "$MODDIR/mode.conf"
case "$ADB_ROOT" in
  1) ADB_ROOT=1 ;;
  *) ADB_ROOT=0 ;;
esac

port_open() {
  if command -v ss >/dev/null 2>&1; then
    ss -ltn 2>/dev/null | grep -q ":$PORT "
  else
    netstat -ltn 2>/dev/null | grep -q ":$PORT "
  fi
}

adbd_root_now() {
  line=$(ps 2>/dev/null | grep -w adbd | grep -v grep | head -n 1)
  case "$line" in
    root*) echo 1 ;;
    *) echo 0 ;;
  esac
}

set_root_mode() {
  if [ "$ADB_ROOT" = "1" ]; then
    setprop persist.adb.root 1 2>/dev/null
    setprop service.adb.root 1 2>/dev/null
  else
    if command -v resetprop >/dev/null 2>&1; then
      resetprop --delete persist.adb.root 2>/dev/null
      resetprop --delete service.adb.root 2>/dev/null
    else
      setprop persist.adb.root 0 2>/dev/null
      setprop service.adb.root 0 2>/dev/null
    fi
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

valid_pc_id() {
  # 只允许安全字符，防止 PC 端传上来的 ID 变成路径穿越
  case "$1" in
    ''|*[!A-Za-z0-9._-]*) return 1 ;;
    *) [ ${#1} -le 64 ] ;;
  esac
}

ensure_store() {
  umask 077
  mkdir -p "$PCS_DIR" 2>/dev/null
  chown root:root "$DATA_DIR" "$PCS_DIR" 2>/dev/null
  chmod 700 "$DATA_DIR" "$PCS_DIR" 2>/dev/null
  [ -f "$SELECTED" ] && chmod 600 "$SELECTED" 2>/dev/null
  for f in "$PCS_DIR"/*.ini "$PCS_DIR"/*.seen; do
    [ -f "$f" ] || continue
    chown root:root "$f" 2>/dev/null
    chmod 600 "$f" 2>/dev/null
  done
}

kv_file() {
  # kv_file 文件 键
  [ -f "$1" ] || return 0
  grep -m1 "^$2=" "$1" 2>/dev/null | tr -d '\r' | cut -d= -f2-
}

selected_pc_id() {
  [ -f "$SELECTED" ] || return 0
  id=$(cat "$SELECTED" 2>/dev/null | tr -d ' \r\n')
  valid_pc_id "$id" || return 0
  echo "$id"
}

migrate_legacy() {
  # 已有正式档案时，清掉之前生成的 legacy 重复项；旧 pc_info.ini 不在了也要清
  for f in "$PCS_DIR"/*.ini; do
    [ -f "$f" ] || continue
    id=${f##*/}
    id=${id%.ini}
    [ "$id" = "legacy" ] && continue
    valid_pc_id "$id" || continue
    [ -f "$PCS_DIR/legacy.ini" ] && rm -f "$PCS_DIR/legacy.ini" 2>/dev/null
    return 0
  done
  # 没有正式档案，才需要旧 pc_info.ini 迁移
  [ -f "$LEGACY_INFO" ] || return 0
  [ -f "$PCS_DIR/legacy.ini" ] && return 0
  cp -f "$LEGACY_INFO" "$PCS_DIR/legacy.ini" 2>/dev/null
  chmod 600 "$PCS_DIR/legacy.ini" 2>/dev/null
}

do_on() {
  ensure_store
  migrate_legacy
  rm -f "$OFF"
  set_root_mode
  setprop persist.adb.tcp.port "$PORT"
  setprop service.adb.tcp.port "$PORT"
  need_restart=0
  port_open || need_restart=1
  if [ "$ADB_ROOT" = "1" ] && [ "$(adbd_root_now)" != "1" ]; then
    need_restart=1
  fi
  if [ "$ADB_ROOT" = "0" ] && [ "$(adbd_root_now)" = "1" ]; then
    need_restart=1
  fi
  if [ "$need_restart" = "1" ]; then
    restart_adbd
    i=0
    while [ $i -lt 10 ]; do
      port_open && break
      sleep 0.5
      i=$((i + 1))
    done
  fi
  start_watchdog
  do_prune
}

do_off() {
  touch "$OFF"
  stop_watchdog
  if command -v resetprop >/dev/null 2>&1; then
    resetprop --delete persist.adb.tcp.port 2>/dev/null
    resetprop --delete persist.adb.root 2>/dev/null
    resetprop --delete service.adb.root 2>/dev/null
  else
    setprop persist.adb.tcp.port "" 2>/dev/null
    setprop persist.adb.root 0 2>/dev/null
    setprop service.adb.root 0 2>/dev/null
  fi
  setprop service.adb.tcp.port "" 2>/dev/null
  sleep 0.5
  if port_open || [ "$(adbd_root_now)" = "1" ]; then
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
  # 当前选中电脑优先；没有选中时回退到旧 pc_info.ini
  key="$1"
  sel=$(selected_pc_id)
  if [ -z "$sel" ]; then
    for f in "$PCS_DIR"/*.ini; do
      [ -f "$f" ] || continue
      sel=${f##*/}
      sel=${sel%.ini}
      [ "$sel" = "legacy" ] && continue
      break
    done
  fi
  if [ -n "$sel" ] && [ -f "$PCS_DIR/$sel.ini" ]; then
    kv_file "$PCS_DIR/$sel.ini" "$key"
    return 0
  fi
  if [ -f "$PCS_DIR/legacy.ini" ]; then
    kv_file "$PCS_DIR/legacy.ini" "$key"
    return 0
  fi
  kv_file "$LEGACY_INFO" "$key"
}

do_pcs() {
  ensure_store
  migrate_legacy
  now=$(date +%s 2>/dev/null)
  [ -n "$now" ] || now=0
  sel=$(selected_pc_id)
  found=0
  for f in "$PCS_DIR"/*.ini; do
    [ -f "$f" ] || continue
    id=${f##*/}
    id=${id%.ini}
    valid_pc_id "$id" || continue
    found=1
    name=$(kv_file "$f" PC_NAME)
    ip=$(kv_file "$f" PC_IP)
    port=$(kv_file "$f" FTP_PORT)
    user=$(kv_file "$f" FTP_USER)
    pass=$(kv_file "$f" FTP_PASSWORD)
    updated=$(kv_file "$f" UPDATED)
    seen="$PCS_DIR/$id.seen"
    last=0
    seen_ip=""
    if [ -f "$seen" ]; then
      last=$(kv_file "$seen" LAST_SEEN_EPOCH)
      seen_ip=$(kv_file "$seen" PC_IP)
    fi
    case "$last" in ''|*[!0-9]*) last=0 ;; esac
    [ -n "$seen_ip" ] && ip="$seen_ip"
    age=0
    [ "$last" -gt 0 ] && age=$((now - last))
    online=0
    expired=0
    [ "$last" -gt 0 ] && [ "$age" -le "$ONLINE_SECONDS" ] && online=1
    [ "$last" -gt 0 ] && [ "$age" -gt "$EXPIRE_SECONDS" ] && expired=1
    echo "---PC---"
    echo "PC_ID=$id"
    echo "PC_NAME=$name"
    echo "PC_IP=$ip"
    echo "FTP_PORT=$port"
    echo "FTP_USER=$user"
    echo "FTP_PASSWORD=$pass"
    echo "UPDATED=$updated"
    echo "LAST_SEEN_EPOCH=$last"
    echo "AGE_SECONDS=$age"
    echo "ONLINE=$online"
    echo "EXPIRED=$expired"
    if [ "$id" = "$sel" ]; then echo "SELECTED=1"; else echo "SELECTED=0"; fi
  done
  if [ "$found" = "0" ]; then echo "PC_COUNT=0"; fi
}

do_select() {
  ensure_store
  id="$1"
  if ! valid_pc_id "$id" || [ ! -f "$PCS_DIR/$id.ini" ]; then
    echo "ERROR=invalid_pc"
    return 1
  fi
  tmp="$SELECTED.tmp.$$"
  echo "$id" > "$tmp" 2>/dev/null || return 1
  chmod 600 "$tmp" 2>/dev/null
  mv -f "$tmp" "$SELECTED" 2>/dev/null || return 1
  echo "OK=$id"
}

do_prune() {
  ensure_store
  now=$(date +%s 2>/dev/null)
  [ -n "$now" ] || return 0
  for f in "$PCS_DIR"/*.ini; do
    [ -f "$f" ] || continue
    id=${f##*/}
    id=${id%.ini}
    valid_pc_id "$id" || continue
    seen="$PCS_DIR/$id.seen"
    [ -f "$seen" ] || continue
    last=$(kv_file "$seen" LAST_SEEN_EPOCH)
    case "$last" in ''|*[!0-9]*) continue ;; esac
    if [ "$last" -gt 0 ] && [ $((now - last)) -gt "$EXPIRE_SECONDS" ]; then
      rm -f "$f" "$seen" 2>/dev/null
      if [ "$(selected_pc_id)" = "$id" ]; then rm -f "$SELECTED" 2>/dev/null; fi
      echo "PRUNED=$id"
    fi
  done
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
  echo "ADB_ROOT_MODE=$ADB_ROOT"
  echo "ADB_ROOT_ACTIVE=$(adbd_root_now)"
  echo "ADB_ROOT_PROP=$(getprop service.adb.root)"
  ver=$(grep '^version=' "$MODDIR/module.prop" 2>/dev/null | head -n 1 | cut -d= -f2-)
  echo "MODULE_VERSION=$ver"
  pip=$(phone_ip)
  echo "PHONE_IP=$pip"
  if [ -n "$pip" ]; then echo "PHONE_ADB_ADDR=$pip:$PORT"; else echo "PHONE_ADB_ADDR="; fi
  echo "PC_IP=$(pc_info PC_IP)"
  echo "PC_NAME=$(pc_info PC_NAME)"
  echo "PC_ID=$(pc_info PC_ID)"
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
  pcs) do_pcs ;;
  select) do_select "$2" || exit 1 ;;
  prune) do_prune ;;
  *)
    echo "用法: sh control.sh on|off|restart|status|toggle|pcs|select <PC_ID>|prune"
    exit 1
    ;;
esac
exit 0