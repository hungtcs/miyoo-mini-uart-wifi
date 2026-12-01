#!/bin/sh
OUT="/mnt/SDCARD/miyoo_probe_report.txt"

{
  echo "=== Miyoo Mini Probe Report ==="
  date
  echo ""

  echo "=== 1. uname & OS ==="
  uname -a
  cat /proc/version 2>/dev/null
  cat /etc/miyoo_version 2>/dev/null
  cat /mnt/SDCARD/.tmp_update/onionVersion/version.txt 2>/dev/null
  echo ""

  echo "=== 2. cmdline ==="
  cat /proc/cmdline 2>/dev/null
  echo ""

  echo "=== 3. Kernel config / symbols ==="
  if [ -f /proc/config.gz ]; then
    echo "/proc/config.gz EXISTS"
    zcat /proc/config.gz | grep -E "CONFIG_(PPP|SLIP|TUN|NETDEVICES|SERIAL)" | head -n 80
  else
    echo "/proc/config.gz NOT FOUND"
  fi
  echo "--- /proc/kallsyms check ---"
  if [ -r /proc/kallsyms ]; then
    grep -E " (ppp_register|sl_open|tun_chr_open|n_tty_ops)" /proc/kallsyms 2>/dev/null | head -n 20
  fi
  echo ""

  echo "=== 4. Loaded modules & vermagic ==="
  lsmod 2>/dev/null
  echo "--- Module dirs ---"
  find /lib/modules /config/modules /customer/modules /mnt/SDCARD -maxdepth 4 -name "*.ko" 2>/dev/null | head -n 60
  SAMPLE_KO=$(find /config/modules /lib/modules /customer/modules -name "*.ko" 2>/dev/null | head -n 1)
  if [ -n "$SAMPLE_KO" ]; then
    echo "--- Sample KO strings ($SAMPLE_KO) ---"
    strings "$SAMPLE_KO" | grep -E "^(vermagic=|srcversion=)" | head -n 10
  fi
  echo ""

  echo "=== 5. Serial / UART devices ==="
  ls -la /dev/ttyS* /dev/ttySAC* /dev/ttyAMA* /dev/ttyUSB* /dev/net/tun 2>/dev/null
  echo "--- /proc/tty/drivers ---"
  cat /proc/tty/drivers 2>/dev/null
  echo "--- /etc/inittab ---"
  cat /etc/inittab 2>/dev/null
  echo "--- processes using tty ---"
  ps | grep -E "getty|tty|sh|pppd"
  echo ""

  echo "=== 6. Existing network tools ==="
  for bin in pppd slattach ip ifconfig route udhcpc iptables busybox insmod modprobe; do
    which "$bin" 2>/dev/null || echo "$bin: not found"
  done
  echo "--- busybox applets (net/serial) ---"
  busybox --list 2>/dev/null | grep -E "^(slattach|stty|ifconfig|route|ip|nc|wget|telnet|microcom|insmod|modprobe)$"
  echo ""

  echo "=== 7. Current network interfaces ==="
  ifconfig -a 2>/dev/null
} > "$OUT" 2>&1

sync
