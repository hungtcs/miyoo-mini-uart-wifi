#!/bin/sh
APP_DIR="$(cd "$(dirname "$0")" && pwd)"
MOD_DIR="$APP_DIR/modules"
BIN_DIR="$APP_DIR/bin"
OUT="/mnt/SDCARD/miyoo_nettest_report.txt"

{
  echo "=== Miyoo Mini NetTest Report ==="
  date
  uname -a
  echo ""

  echo "=== 1. Loading kernel modules ==="
  for mod in crc-ccitt.ko slhc.ko ppp_generic.ko ppp_async.ko slip.ko tun.ko; do
    if [ -f "$MOD_DIR/$mod" ]; then
      echo -n "insmod $mod ... "
      if insmod "$MOD_DIR/$mod" 2>&1; then
        echo "OK"
      else
        echo "FAILED (rc=$?)"
      fi
    else
      echo "SKIP $mod (not found)"
    fi
  done
  echo ""

  echo "=== 2. lsmod check ==="
  lsmod | grep -E "crc_ccitt|slhc|ppp|slip|tun"
  echo ""

  echo "=== 3. Device nodes check ==="
  ls -la /dev/ppp /dev/net/tun 2>&1
  if [ ! -e /dev/ppp ]; then
    echo "Creating /dev/ppp (c 108 0)..."
    mknod /dev/ppp c 108 0 2>&1 && ls -la /dev/ppp
  fi
  echo ""

  echo "=== 4. Static pppd check ==="
  if [ -x "$BIN_DIR/pppd" ]; then
    "$BIN_DIR/pppd" --version 2>&1
  else
    chmod +x "$BIN_DIR/pppd" 2>/dev/null
    "$BIN_DIR/pppd" --version 2>&1
  fi
  echo ""

  echo "=== 5. Unloading test modules ==="
  for mod in tun slip ppp_async ppp_generic slhc crc_ccitt; do
    rmmod "$mod" 2>/dev/null && echo "rmmod $mod: OK" || true
  done
  echo ""

  echo "=== 6. dmesg tail ==="
  dmesg | tail -n 35
} > "$OUT" 2>&1

sync
