#!/bin/sh
APP_DIR="$(cd "$(dirname "$0")" && pwd)"
chmod +x "$APP_DIR/bin/espwifi_ui" "$APP_DIR/bin/pppd" "$APP_DIR/ppp_ctl.sh" "$APP_DIR/ip-up" 2>/dev/null || true
exec "$APP_DIR/bin/espwifi_ui" "$APP_DIR"
