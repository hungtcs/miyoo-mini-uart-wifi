#!/bin/sh
APP_DIR="$(cd "$(dirname "$0")" && pwd)"
MOD_DIR="$APP_DIR/modules"
BIN_DIR="$APP_DIR/bin"
CONF_FILE="$APP_DIR/espwifi.conf"
LOG_FILE="/mnt/SDCARD/espwifi.log"
PID_FILE="/tmp/espwifi_pppd.pid"
SH_PID_FILE="/tmp/espwifi_tty_sh.pid"

UART_DEV="/dev/ttyS0"
BAUD_RATE="921600"
FALLBACK_DNS="223.5.5.5"
[ -f "$CONF_FILE" ] && . "$CONF_FILE"

stop_ppp() {
  if [ -f "$PID_FILE" ]; then
    PPID_NUM="$(cat "$PID_FILE" 2>/dev/null)"
    [ -n "$PPID_NUM" ] && kill "$PPID_NUM" 2>/dev/null || true
    rm -f "$PID_FILE"
  fi
  killall pppd 2>/dev/null || true
  sleep 1

  if [ -f "$SH_PID_FILE" ]; then
    SH_PID="$(cat "$SH_PID_FILE" 2>/dev/null)"
    [ -n "$SH_PID" ] && kill -CONT "$SH_PID" 2>/dev/null || true
    rm -f "$SH_PID_FILE"
  fi
  echo "[$(date)] PPP stopped" >> "$LOG_FILE"
}

start_ppp() {
  if pidof pppd >/dev/null 2>&1; then
    if ifconfig ppp0 2>/dev/null | grep -q "inet addr:"; then
      exit 0
    fi
    # Stale pppd without IP: restart it cleanly
    killall pppd 2>/dev/null || true
    sleep 1
  fi

  echo "=== Starting ESP Wi-Fi PPP ($(date)) ===" > "$LOG_FILE"

  for mod in crc-ccitt.ko slhc.ko ppp_generic.ko ppp_async.ko; do
    MOD_NAME="$(echo "${mod%.ko}" | tr '-' '_')"
    if ! lsmod | grep -q "^${MOD_NAME} "; then
      insmod "$MOD_DIR/$mod" >> "$LOG_FILE" 2>&1 || exit 1
    fi
  done

  if [ ! -e /dev/ppp ]; then
    mknod /dev/ppp c 108 0 >> "$LOG_FILE" 2>&1 || true
  fi

  if [ "$UART_DEV" = "/dev/ttyS0" ]; then
    dmesg -n 1 2>/dev/null || true
    CONSOLE_SH="$(ps | awk '$4 == "-/bin/sh" || $5 == "-/bin/sh" {print $1; exit}')"
    if [ -n "$CONSOLE_SH" ]; then
      echo "$CONSOLE_SH" > "$SH_PID_FILE"
      kill -STOP "$CONSOLE_SH" 2>/dev/null || true
    fi
  fi

  mkdir -p /var/run 2>/dev/null || true
  chmod +x "$BIN_DIR/pppd" "$APP_DIR/ip-up" 2>/dev/null || true

  "$BIN_DIR/pppd" "$UART_DEV" "$BAUD_RATE" \
    nolock noauth nocrtscts local novj debug \
    noipdefault defaultroute replacedefaultroute usepeerdns \
    lcp-echo-interval 10 lcp-echo-failure 3 \
    persist maxfail 0 \
    ip-up-script "$APP_DIR/ip-up" \
    logfile /tmp/espwifi_pppd.log >> "$LOG_FILE" 2>&1 &

  i=0
  while [ "$i" -lt 8 ]; do
    if ifconfig ppp0 2>/dev/null | grep -q "inet addr:"; then
      pidof pppd > "$PID_FILE" 2>/dev/null || true
      if [ ! -s /tmp/resolv.conf ]; then
        {
          echo "nameserver $FALLBACK_DNS"
          echo "nameserver 8.8.8.8"
        } > /tmp/resolv.conf
      fi
      if [ -w /etc/resolv.conf ] 2>/dev/null; then
        cp /tmp/resolv.conf /etc/resolv.conf 2>/dev/null || true
      else
        mount -o bind /tmp/resolv.conf /etc/resolv.conf 2>/dev/null || \
        mount --bind /tmp/resolv.conf /etc/resolv.conf 2>/dev/null || true
      fi
      exit 0
    fi
    i=$((i + 1))
    sleep 1
  done

  pidof pppd > "$PID_FILE" 2>/dev/null || true
  cat /tmp/espwifi_pppd.log >> "$LOG_FILE" 2>/dev/null || true
  exit 1
}

case "$1" in
  start) start_ppp ;;
  stop)  stop_ppp ;;
  *)     echo "Usage: $0 {start|stop}" >&2; exit 2 ;;
esac
