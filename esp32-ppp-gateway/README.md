# ESP32-C3 PPPoS + NAT Gateway Firmware

基于 **ESP-IDF v6.1** 的 ESP32-C3 Wi-Fi 转 UART PPPoS（带 NAPT NAT 转发）网关固件，适配 **ESP32-C3FH4 + 0.42" SSD1306 OLED (72×40)** 开发板。

## 特性

- **被动静默模式 (`ppp_passive = true`)**：上电后在 `UART1` 保持完全静默，等待对端（Miyoo Mini 或 PC `pppd`）主动发起 LCP 握手，避免打断 Miyoo Mini 的 U-Boot。
- **独立日志通道**：调试日志走原生 USB-Serial/JTAG (`GPIO18/19`)，PPP 数据走 `UART1` (`TX=GPIO3`, `RX=GPIO4`)，完全避开上电 ROM 日志对 `TXD0 (GPIO21)` 的污染。
- **自动 DNS 透传 + NAPT**：连上 Wi-Fi STA 后自动把路由器下发的主 DNS 透传给 PPP 对端（IPCP），PPP 链路 UP 后自动 `esp_netif_napt_enable`。
- **断线自动重监听**：对端挂断 `pppd` 或重启后自动复位 PPP 状态机并重新进入 `ppp_listen`。
- **0.42" OLED 状态屏 + BOOT 按键**：实时显示 Wi-Fi RSSI / IP / PPP+NAT 状态 / 波特率 / 收发流量，短按 BOOT 键切换引脚与 IP 速查页，**长按 BOOT 键 ≥ 1.5 秒进入 AP 网页配网模式**（热点 `Miyoo-WiFi-Setup`，打开 `http://192.168.4.1` 扫描 2.4GHz Wi-Fi、修改密码与 UART 波特率，保存至 NVS 自动重启），60 秒无操作且无流量自动熄屏防烧屏。
- **陶瓷天线射频优化**：针对 0.42" OLED ESP32-C3 紧凑陶瓷天线小板，Wi-Fi 启动时自动将发射功率限制在 `8.5 dBm`（`esp_wifi_set_max_tx_power(34)`），解决默认 20 dBm 导致的 `AUTH_EXPIRE` 问题。

## 硬件引脚

| 信号             | ESP32-C3 引脚     | 连接目标                             |
| ---------------- | ----------------- | ------------------------------------ |
| `UART1 TX`       | `GPIO3` (`JP1-8`) | Miyoo Mini `RXD`（或 USB-TTL `RXD`） |
| `UART1 RX`       | `GPIO4` (`JP1-7`) | Miyoo Mini `TXD`（或 USB-TTL `TXD`） |
| `GND`            | `GND` (`JP2-2`)   | 共地                                 |
| `OLED SDA / SCL` | `GPIO5 / GPIO6`   | 板载 0.42" OLED (`0x3C`)             |
| `LED2 / BOOT`    | `GPIO8 / GPIO9`   | 板载蓝色 LED / BOOT 按键             |

## 配置与烧录

```bash
source ~/.espressif/tools/activate_idf_v6.1.sh
cd esp32-ppp-gateway

# 配置 Wi-Fi SSID / 密码 / 波特率 (Miyoo PPP Gateway Configuration)
idf.py menuconfig

# 编译并烧录（USB-C 原生串口通常为 /dev/ttyACM0）
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

## 在 PC Linux 上先用 `pppd` 验证（无需拆机）

将一根 USB 转 TTL 模块接到 `GPIO3 (TX)`、`GPIO4 (RX)` 和 `GND`（交叉接线），假设 USB-TTL 设备为 `/dev/ttyUSB0`：

```bash
sudo pppd /dev/ttyUSB0 921600 \
  noauth nocrtscts local nodetach debug novj \
  noipdefault nodefaultroute usepeerdns
```

看到 `local IP address 192.168.77.2` / `remote IP address 192.168.77.1` 后，新开终端测试：

```bash
ping -I ppp0 223.5.5.5
curl --interface ppp0 -I https://www.baidu.com
```
