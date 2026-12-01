#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
BUILD_DIR="$ROOT_DIR/miyoo-build"
DL_DIR="$BUILD_DIR/downloads"
OPT_DIR="$BUILD_DIR/opt"
SRC_DIR="$BUILD_DIR/src"
OUT_DIR="$ROOT_DIR/miyoo/NetTest/bin"
MOD_OUT_DIR="$ROOT_DIR/miyoo/NetTest/modules"

EXPECTED_VERMAGIC="4.9.84 SMP preempt mod_unload ARMv7 thumb2 p2v8 "

mkdir -p "$OPT_DIR" "$SRC_DIR" "$OUT_DIR" "$MOD_OUT_DIR"

export CCACHE_DISABLE=1

echo "=== [1/4] Checking toolchain ==="
if [ ! -d "$OPT_DIR/prebuilt" ]; then
  echo "Extracting toolchain.tar.gz..."
  tar -xf "$DL_DIR/toolchain.tar.gz" -C "$OPT_DIR"
fi

# Locate arm-linux-gnueabihf-gcc inside extracted toolchain
GCC_BIN="$(find "$OPT_DIR" -type f -name 'arm-linux-gnueabihf-gcc' | head -n 1)"
if [ -z "$GCC_BIN" ]; then
  echo "ERROR: arm-linux-gnueabihf-gcc not found under $OPT_DIR" >&2
  exit 1
fi
TOOLCHAIN_BIN_DIR="$(dirname "$GCC_BIN")"
export PATH="$TOOLCHAIN_BIN_DIR:$PATH"
echo "Using compiler: $GCC_BIN"
arm-linux-gnueabihf-gcc --version | head -n 1

echo "=== [2/4] Extracting kernel & ppp sources ==="
if [ ! -d "$SRC_DIR/kernel" ]; then
  tar -xf "$DL_DIR/src_kernel-4.9.84.tar.gz" -C "$SRC_DIR"
fi
if [ ! -d "$SRC_DIR/ppp-2.4.9" ]; then
  tar -xf "$DL_DIR/ppp-2.4.9.tar.gz" -C "$SRC_DIR"
fi

echo "=== [3/4] Building Miyoo Mini 4.9.84 PPP/SLIP/TUN kernel modules ==="
cd "$SRC_DIR/kernel"
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- mmp_defconfig

# Enable PPP, SLIP, and TUN as loadable modules without touching vermagic options
./scripts/config --module CONFIG_PPP
./scripts/config --module CONFIG_PPP_ASYNC
./scripts/config --module CONFIG_PPP_DEFLATE
./scripts/config --module CONFIG_PPP_BSDCOMP
./scripts/config --enable CONFIG_PPP_FILTER
./scripts/config --module CONFIG_SLHC
./scripts/config --module CONFIG_SLIP
./scripts/config --enable CONFIG_SLIP_COMPRESSED
./scripts/config --enable CONFIG_SLIP_SMART
./scripts/config --module CONFIG_TUN
./scripts/config --module CONFIG_CRC_CCITT

make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- HOSTCFLAGS="-fcommon" olddefconfig
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- HOSTCFLAGS="-fcommon" modules_prepare -j"$(nproc)"
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- HOSTCFLAGS="-fcommon" M=lib modules -j"$(nproc)"
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- HOSTCFLAGS="-fcommon" M=drivers/net/ppp modules -j"$(nproc)"
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- HOSTCFLAGS="-fcommon" M=drivers/net/slip modules -j"$(nproc)"
make ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- HOSTCFLAGS="-fcommon" drivers/net/tun.ko -j"$(nproc)"

echo "Copying & verifying vermagic of built modules..."
for ko in \
  lib/crc-ccitt.ko \
  drivers/net/slip/slhc.ko \
  drivers/net/slip/slip.ko \
  drivers/net/ppp/ppp_generic.ko \
  drivers/net/ppp/ppp_async.ko \
  drivers/net/ppp/ppp_deflate.ko \
  drivers/net/ppp/bsd_comp.ko \
  drivers/net/tun.ko; do
  if [ -f "$ko" ]; then
    cp -v "$ko" "$MOD_OUT_DIR/"
    vm="$(strings "$ko" | grep '^vermagic=' | head -n 1)"
    echo "  -> $vm"
    if [ "$vm" != "vermagic=$EXPECTED_VERMAGIC" ]; then
      echo "WARNING: vermagic mismatch on $ko (expected 'vermagic=$EXPECTED_VERMAGIC')" >&2
    fi
  fi
done

echo "=== [4/4] Cross-compiling static ARM pppd (ppp-2.4.9) ==="
cd "$SRC_DIR/ppp-2.4.9"
./configure --prefix=/usr
make -C pppd clean >/dev/null 2>&1 || true
make -C pppd \
  CC="arm-linux-gnueabihf-gcc" \
  COPTS="-O2 -pipe -Wall" \
  LDFLAGS="-static" \
  USE_PAM= \
  USE_SHADOW= \
  USE_SRP= \
  CBCP= \
  USE_CRYPT=y \
  HAVE_MULTILINK= \
  FILTER= \
  PLUGIN= \
  CHAPMS= \
  MPPE= \
  USE_EAPTLS= \
  -j"$(nproc)" \
  pppd

arm-linux-gnueabihf-strip -s pppd/pppd
cp -v pppd/pppd "$OUT_DIR/pppd"
file "$OUT_DIR/pppd"

echo "=== [5/5] Cross-compiling Miyoo Mini native GUI app (espwifi_ui) ==="
ESPWIFI_DIR="$ROOT_DIR/miyoo/EspWiFi"
mkdir -p "$ESPWIFI_DIR/bin" "$ESPWIFI_DIR/modules"
cp -v "$OUT_DIR/pppd" "$ESPWIFI_DIR/bin/pppd"
for ko in crc-ccitt.ko slhc.ko ppp_generic.ko ppp_async.ko; do
  cp -v "$MOD_OUT_DIR/$ko" "$ESPWIFI_DIR/modules/$ko"
done
arm-linux-gnueabihf-gcc -O2 -Wall -Wextra -static \
  -o "$ESPWIFI_DIR/bin/espwifi_ui" \
  "$ESPWIFI_DIR/src/espwifi_ui.c"
arm-linux-gnueabihf-strip -s "$ESPWIFI_DIR/bin/espwifi_ui"
chmod +x "$ESPWIFI_DIR/bin/espwifi_ui" "$ESPWIFI_DIR/bin/pppd" "$ESPWIFI_DIR/launch.sh" "$ESPWIFI_DIR/ppp_ctl.sh" "$ESPWIFI_DIR/ip-up"
file "$ESPWIFI_DIR/bin/espwifi_ui"

echo "=== DONE ==="
echo "NetTest App: $ROOT_DIR/miyoo/NetTest"
echo "EspWiFi App: $ESPWIFI_DIR"
