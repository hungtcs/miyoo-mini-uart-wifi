# Miyoo Mini (Non-Plus) ESP32-C3 Wi-Fi Mod

为老版 **Miyoo Mini（无内置 Wi-Fi）** 通过主板 UART 串口连接 **ESP32-C3** 增加 Wi-Fi 联网能力的研究与复现项目。

## 总体架构

```text
+-------------------------------+        UART (3.3V)        +-------------------------------------+
|   Miyoo Mini (OnionOS v4.3)   |   TX <-> RX, RX <-> TX    |  ESP32-C3FH4 + 0.42" OLED (72x40)   |
|  SigmaStar SSD202D, Linux     | <=======================> |  ESP-IDF v6.1                       |
|  4.9.84 + ppp_async.ko + pppd |   GND <-> GND (no VCC!)   |  UART1 (GPIO3/4) PPPoS Server + NAT |
|  -> 标准内核网卡 ppp0          |                           |  Wi-Fi STA <-> 路由器 / 互联网       |
+-------------------------------+                           +-------------------------------------+
```

### 为什么不直接用官方 ESP-AT？

- 官方标准 **ESP-AT** 固件面向单片机 AT 指令透传，不包含把 Wi-Fi 桥接成 PPP Server（含 NAT）供 Linux `pppd` 拨号的功能。
- 使用 **ESP-IDF lwIP PPPoS Server + NAPT（NAT）**，Miyoo Mini 侧直接获得标准 Linux 网卡 `ppp0`（或备选 SLIP `sl0`），所有网络应用（RetroArch RetroAchievements、NTP 对时、SSH、wget 等）无需任何修改即可透明联网。

---

## 项目目录

| 路径                                               | 说明                                                                            |
| -------------------------------------------------- | ------------------------------------------------------------------------------- |
| [docs/miyoo-mini-side.md](docs/miyoo-mini-side.md) | Miyoo Mini 侧完整研究与复现指南（拆机/UART 图、内核摸底、`.ko` 与 `pppd` 编译） |
| [docs/images/miyoo-v4/](docs/images/miyoo-v4/)     | 本地归档的 Miyoo Mini V4 拆机 PCB 与 UART 引脚图                                |
| [miyoo/NetProbe/](miyoo/NetProbe/)                 | OnionOS 一键环境探测 App（只读，输出 `miyoo_probe_report.txt`）                 |
| [miyoo/NetTest/](miyoo/NetTest/)                   | OnionOS 实机 `insmod` 与 `pppd` 验证 App（输出 `miyoo_nettest_report.txt`）     |
| [miyoo/EspWiFi/](miyoo/EspWiFi/)                   | OnionOS 一键开关 Wi-Fi 拨号 App（拷到 SD 卡 `/App/` 即用，默认 `921600 bps`）   |
| [esp32-ppp-gateway/](esp32-ppp-gateway/)           | ESP32-C3 PPPoS Server + NAPT + 0.42" OLED + AP 网页配网固件（ESP-IDF v6.1）     |
| [scripts/build-miyoo-net.sh](scripts/build-miyoo-net.sh) | 一键交叉编译 Miyoo Mini `4.9.84` 内核模块与静态 ARM `pppd`                |
| [miyoo_probe_report.txt](miyoo_probe_report.txt)   | 实机探测采集的内核、`vermagic`、串口与工具报告                                  |
| [miyoo_nettest_report.txt](miyoo_nettest_report.txt) | 实机 `insmod` 与静态 `pppd` 验证通过报告                                      |

---

## 核心资源与下载清单（可复现）

所有大文件统一放在 `miyoo-build/downloads/`（已加入 `.gitignore`），推荐使用多线程工具 `axel -n 10` 下载：

| 资源                               | 用途                                  | 大小       | 来源 URL                                                                                           |
| ---------------------------------- | ------------------------------------- | ---------- | -------------------------------------------------------------------------------------------------- |
| Miyoo Mini Toolchain (`gcc 8.2.1`) | 交叉编译内核模块与静态 `pppd`         | ~718 MB    | `https://github.com/steward-fu/website/releases/download/miyoo-mini/toolchain.tar.gz`              |
| Linux `4.9.84` 内核源码            | 编译匹配 `vermagic` 的 `.ko` 模块     | ~142 MB    | `https://github.com/steward-fu/website/releases/download/miyoo-mini-plus/src_kernel-4.9.84.tar.gz` |
| `ppp-2.4.9` 源码                   | 静态交叉编译 ARM 版 `pppd`            | ~700 KB    | `https://download.samba.org/pub/ppp/ppp-2.4.9.tar.gz`                                              |
| ESP-IDF `v6.1`                     | 编译 ESP32-C3 PPPoS + NAT + OLED 固件 | 本地已安装 | `source ~/.espressif/tools/activate_idf_v6.1.sh`                                                   |

一键下载命令：

```bash
mkdir -p miyoo-build/downloads

axel -n 10 -o miyoo-build/downloads/toolchain.tar.gz \
  https://github.com/steward-fu/website/releases/download/miyoo-mini/toolchain.tar.gz

axel -n 10 -o miyoo-build/downloads/src_kernel-4.9.84.tar.gz \
  https://github.com/steward-fu/website/releases/download/miyoo-mini-plus/src_kernel-4.9.84.tar.gz

curl -fL -o miyoo-build/downloads/ppp-2.4.9.tar.gz \
  https://download.samba.org/pub/ppp/ppp-2.4.9.tar.gz
```

---

## 参考资料

- Steward Fu Miyoo Mini 总索引：<https://steward-fu.github.io/website/index.htm#miyoomini>
- Miyoo Mini V4 拆机图解：<https://steward-fu.github.io/website/handheld/miyoo_mini_teardown_v4.htm>
- Miyoo Mini UART 焊接与日志：<https://steward-fu.github.io/website/handheld/miyoo_mini_uart.htm>
- Miyoo Mini 耳机孔引出 UART：<https://steward-fu.github.io/website/handheld/miyoo_mini_uart_jack.htm>
- Miyoo Mini 蓝牙模块（`ttyS1`）：<https://steward-fu.github.io/website/handheld/miyoo_mini_mod_bluetooth.htm>

---

## 当前进度

- [x] Miyoo Mini (OnionOS v4.3.1-1) 实机内核与串口摸底（[miyoo_probe_report.txt](miyoo_probe_report.txt)）
- [x] 整理硬件拆机图、UART 引脚定义与可复现文档
- [x] 编译 `4.9.84` `ppp` / `slip` / `tun` `.ko` 模块与静态 ARM `pppd`（[scripts/build-miyoo-net.sh](scripts/build-miyoo-net.sh)）
- [x] Miyoo Mini 实机验证 `insmod` 与 `pppd` 100% 通过（[miyoo_nettest_report.txt](miyoo_nettest_report.txt)）
- [x] 搭建 ESP32-C3 PPPoS Server + NAPT + OLED + AP 网页配网固件并完成 PC `pppd` 公网 ICMP/TCP/HTTP 实测
- [x] 打包 OnionOS 一键联网/断开 App（[miyoo/EspWiFi/](miyoo/EspWiFi/)）
- [x] Miyoo Mini 主板 UART 焊线与 ESP32-C3 实机合体联调（实机 `ping 8.8.8.8` 公网验证通过）
